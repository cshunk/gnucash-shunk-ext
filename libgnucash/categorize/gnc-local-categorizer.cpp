/********************************************************************\
 * gnc-local-categorizer.cpp -- Suggesting categories on this       *
 *                              computer, before asking Claude.     *
 *                                                                  *
 * Copyright (C) 2026 the gnucash-shunk-ext authors                 *
 *                                                                  *
 * This program is free software; you can redistribute it and/or    *
 * modify it under the terms of the GNU General Public License as   *
 * published by the Free Software Foundation; either version 2 of   *
 * the License, or (at your option) any later version.              *
 *                                                                  *
 * This program is distributed in the hope that it will be useful,  *
 * but WITHOUT ANY WARRANTY; without even the implied warranty of   *
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the    *
 * GNU General Public License for more details.                     *
 *                                                                  *
 * You should have received a copy of the GNU General Public License*
 * along with this program; if not, see                             *
 * <https://www.gnu.org/licenses/>                                  *
\********************************************************************/

#include "gnc-local-categorizer.hpp"
#include "gnc-categorize-messages.hpp"

#include <algorithm>
#include <fstream>
#include <set>
#include <stdexcept>

#include <boost/property_tree/json_parser.hpp>
#include <boost/property_tree/ptree.hpp>
#include <glib.h>
#include <glib/gi18n.h>

namespace fs = std::filesystem;
namespace pt = boost::property_tree;

namespace gnc::categorize
{

// The remembered entries' file:
//   { "version": "1", "settings": "<checksum of the settings file>",
//     "entries": [ { "entry": "...", "account": "...", "certainty": "1", "reason": "..." } ] }
// Entries go in a list, not as keys, because property_tree takes dots in keys for paths.

RememberedEntries::RememberedEntries (fs::path file) : m_file {std::move (file)}
{
    if (m_file.empty () || !fs::exists (m_file))
        return;
    try
    {
        pt::ptree tree;
        std::ifstream in {m_file, std::ios::binary};
        pt::read_json (in, tree);
        m_fingerprint = tree.get<std::string> ("settings", "");
        auto list = tree.get_child_optional ("entries");
        for (auto& [key, item] : list ? *list : pt::ptree {})
        {
            Answer answer {item.get<std::string> ("account", ""),
                           g_ascii_strtod (item.get<std::string> ("certainty", "0").c_str (), nullptr),
                           item.get<std::string> ("reason", "")};
            auto entry = item.get<std::string> ("entry", "");
            if (!entry.empty () && !answer.account.empty ())
                m_entries.insert_or_assign (entry, std::move (answer));
        }
    }
    catch (const pt::ptree_error&)
    {
        m_entries.clear ();
        m_changed = true;
    }
}

const RememberedEntries::Answer*
RememberedEntries::find (const std::string& stripped) const
{
    auto it = m_entries.find (stripped);
    return it == m_entries.end () ? nullptr : &it->second;
}

void
RememberedEntries::remember (const std::string& stripped, Answer answer)
{
    m_entries.insert_or_assign (stripped, std::move (answer));
    m_changed = true;
}

void
RememberedEntries::forget (const std::string& stripped)
{
    m_changed |= m_entries.erase (stripped) > 0;
}

void
RememberedEntries::use_settings (const std::string& fingerprint)
{
    if (fingerprint == m_fingerprint)
        return;
    m_entries.clear ();
    m_fingerprint = fingerprint;
    m_changed = true;
}

void
RememberedEntries::save ()
{
    if (!m_changed || m_file.empty ())
        return;

    pt::ptree tree, entries;
    tree.put ("version", 1);
    tree.put ("settings", m_fingerprint);
    for (auto& [entry, answer] : m_entries)
    {
        pt::ptree item;
        item.put ("entry", entry);
        item.put ("account", answer.account);
        char number[G_ASCII_DTOSTR_BUF_SIZE];
        item.put ("certainty", g_ascii_dtostr (number, sizeof number, answer.certainty));
        item.put ("reason", answer.reason);
        entries.push_back ({"", item});
    }
    tree.add_child ("entries", entries);

    // Write beside it, then replace it, so that a crash never leaves half a file.
    std::error_code error;
    fs::create_directories (m_file.parent_path (), error);
    auto temporary = m_file;
    temporary += ".new";
    {
        std::ofstream out {temporary, std::ios::binary | std::ios::trunc};
        pt::write_json (out, tree, false);
        if (!out.flush ())
            throw std::runtime_error {"can't write the categorizer's remembered entries"};
    }
    fs::rename (temporary, m_file, error);
    if (error)
        throw std::runtime_error {"can't replace the categorizer's remembered entries: " + error.message ()};
    m_changed = false;
}

namespace
{

std::set<std::string>
long_tokens (const std::string& text, std::size_t min_length)
{
    std::set<std::string> result;
    for (auto& token : tokens (text))
        if (length (token) >= min_length)
            result.insert (std::move (token));
    return result;
}

/** The rule's account if every matching rule agrees on one; nothing if none match or they disagree. */
template <typename Rules, typename Matches> const typename Rules::value_type*
agreed (const Rules& rules, Matches matches)
{
    const typename Rules::value_type* found = nullptr;
    for (auto& rule : rules)
    {
        if (!matches (rule))
            continue;
        if (found && found->account != rule.account)
            return nullptr;
        if (!found)
            found = &rule;
    }
    return found;
}

} // namespace

LocalCategorizer::LocalCategorizer (Settings settings, const AccountNames& accounts,
                                    const std::vector<PastTransaction>& history,
                                    RememberedEntries& remembered, LocalOptions options)
    : m_settings {std::move (settings)}, m_accounts {accounts}, m_remembered {remembered},
      m_options {options}
{
    if (!m_options.importing_into.empty ())
    {
        auto own = [this] (auto& rule) { return rule.account == m_options.importing_into; };
        std::erase_if (m_settings.businesses, own);
        std::erase_if (m_settings.patterns, own);
        std::erase_if (m_settings.keywords, own);
    }

    for (auto& past : history)
        count (prepare (past.entry), past.account);

    m_remembered.use_settings (m_settings.fingerprint);
    m_remembered.forget_if ([this] (const std::string& stripped, const RememberedEntries::Answer& answer) {
        if (!m_accounts.contains (answer.account))
            return true;
        auto past = m_by_entry.find (stripped);
        return past != m_by_entry.end ()
            && (past->second.size () > 1 || !past->second.contains (answer.account));
    });
}

std::vector<std::optional<Suggestion>>
LocalCategorizer::suggest (const std::vector<Entry>& entries)
{
    std::vector<std::optional<Suggestion>> result;
    result.reserve (entries.size ());
    for (auto& entry : entries)
        result.push_back (suggest_one (entry));
    return result;
}

bool
LocalCategorizer::known_method (const std::string& name)
{
    static const std::vector<std::string> all {"remembered", "same-text", "same-description", "same-words",
                                               "business", "pattern", "long-token", "keyword"};
    return std::find (all.begin (), all.end (), name) != all.end ();
}

LocalCategorizer::Prepared
LocalCategorizer::prepare (const Entry& entry)
{
    auto text = entry_text (entry);
    auto stripped = strip (text);
    auto entry_tokens = tokens (text);
    return {std::move (text), std::move (stripped), strip (entry.description), words (entry.description),
            std::move (entry_tokens)};
}

void
LocalCategorizer::count (const Prepared& prepared, const std::string& account)
{
    if (prepared.stripped.empty () || account.empty ())
        return;
    ++m_by_entry[prepared.stripped][account];
    if (!prepared.description.empty ())
        ++m_by_description[prepared.description][account];
    if (!prepared.words.empty ())
        ++m_by_words[prepared.words][account];
    for (auto& token : long_tokens (prepared.text, m_options.token_length))
        ++m_by_token[token][account];
}

std::optional<Suggestion>
LocalCategorizer::run (const std::string& method, const Prepared& p) const
{
    if (method == "remembered")
        return remembered (p.stripped);
    if (method == "same-text")
        return same_entry (p.stripped);
    if (method == "same-description")
        return same_description (p.description);
    if (method == "same-words")
        return same_words (p.words);
    if (method == "business")
        return business (p.tokens);
    if (method == "pattern")
        return pattern (p.stripped);
    if (method == "long-token")
        return long_token (p.text);
    if (method == "keyword")
        return keyword (p.tokens);
    return std::nullopt;
}

std::optional<Suggestion>
LocalCategorizer::suggest_one (const Entry& entry)
{
    auto prepared = prepare (entry);
    if (prepared.stripped.empty ())
        return std::nullopt;

    // In the order given, fastest first. Stop at the first answer that reaches the threshold.
    std::optional<Suggestion> best;
    for (auto& method : m_options.methods)
    {
        auto answer = run (method, prepared);
        if (answer && (!best || answer->certainty > best->certainty))
            best = std::move (answer);
        if (best && best->certainty >= threshold ())
        {
            if (best->method != "remembered")
                m_remembered.remember (prepared.stripped, {best->account, best->certainty, best->reason});
            break;
        }
    }
    return best;
}

void
LocalCategorizer::chosen (const Entry& entry, const std::string& account)
{
    auto prepared = prepare (entry);
    auto& stripped = prepared.stripped;
    if (stripped.empty () || account.empty ())
        return;

    // Count it as a past transaction, for the rest of this import.
    count (prepared, account);

    auto old = m_remembered.find (stripped);
    if (old && old->account != account)
        m_remembered.remember (stripped, {account, 1.0, _("You chose this category for the same text")});
}

std::optional<Suggestion>
LocalCategorizer::remembered (const std::string& stripped) const
{
    auto answer = m_remembered.find (stripped);
    if (!answer || !m_accounts.contains (answer->account))
        return std::nullopt;
    return Suggestion {answer->account, answer->certainty, answer->reason, "remembered"};
}

std::optional<Suggestion>
LocalCategorizer::same_entry (const std::string& stripped) const
{
    auto past = m_by_entry.find (stripped);
    if (past == m_by_entry.end () || past->second.size () != 1)
        return std::nullopt;
    auto& [account, count] = *past->second.begin ();
    return Suggestion {account, 1.0,
                       message (ngettext ("The same text as %lu earlier transaction",
                                          "The same text as %lu earlier transactions", count),
                                (unsigned long) count),
                       "same-text"};
}

std::optional<Suggestion>
LocalCategorizer::same_description (const std::string& description) const
{
    auto past = m_by_description.find (description);
    if (past == m_by_description.end () || past->second.size () != 1)
        return std::nullopt;
    auto& [account, count] = *past->second.begin ();
    return Suggestion {account, m_options.description_certainty,
                       message (ngettext ("The same description as %lu earlier transaction",
                                          "The same description as %lu earlier transactions", count),
                                (unsigned long) count),
                       "same-description"};
}

std::optional<Suggestion>
LocalCategorizer::same_words (const std::string& words) const
{
    auto past = m_by_words.find (words);
    if (past == m_by_words.end () || past->second.size () != 1)
        return std::nullopt;
    auto& [account, count] = *past->second.begin ();
    return Suggestion {account, m_options.words_certainty,
                       message (ngettext ("The same words as %lu earlier transaction, apart from numbers",
                                          "The same words as %lu earlier transactions, apart from numbers", count),
                                (unsigned long) count),
                       "same-words"};
}

std::optional<Suggestion>
LocalCategorizer::business (const std::vector<std::string>& tokens) const
{
    // The longest name found wins: "Corner Market Fuel" over "Corner Market". Names of the same
    // length that disagree give no answer.
    const Rule* rule = nullptr;
    bool tied = false;
    for (auto& candidate : m_settings.businesses)
    {
        if (!has_words (tokens, candidate.joined))
            continue;
        if (!rule || candidate.joined.size () > rule->joined.size ())
            rule = &candidate, tied = false;
        else if (candidate.joined.size () == rule->joined.size () && candidate.account != rule->account)
            tied = true;
    }
    if (tied)
        return std::nullopt;
    if (!rule)
        return std::nullopt;
    return Suggestion {rule->account, 1.0, message (_("Contains the business name “%s”"), rule->text.c_str ()),
                       "business"};
}

std::optional<Suggestion>
LocalCategorizer::pattern (const std::string& stripped) const
{
    if (m_settings.patterns.empty ())
        return std::nullopt;
    auto text = to_u32 (stripped);
    auto rule = agreed (m_settings.patterns, [&] (const PatternRule& rule) {
        return rule.pattern.found_in (text);
    });
    if (!rule)
        return std::nullopt;
    return Suggestion {rule->account, 1.0, message (_("Matches the pattern “%s”"), rule->text.c_str ()),
                       "pattern"};
}

std::optional<Suggestion>
LocalCategorizer::long_token (const std::string& text) const
{
    const std::string* account = nullptr;
    const std::string* shown = nullptr;
    std::size_t seen = 0;
    for (auto& token : long_tokens (text, m_options.token_length))
    {
        auto past = m_by_token.find (token);
        if (past == m_by_token.end () || past->second.size () != 1)
            continue;
        auto& [token_account, count] = *past->second.begin ();
        if (count < m_options.token_seen)
            continue;
        if (account && *account != token_account)
            return std::nullopt;
        account = &token_account;
        if (count > seen)
            shown = &past->first, seen = count;
    }
    if (!account)
        return std::nullopt;
    return Suggestion {*account, m_options.token_certainty,
                       message (ngettext ("Contains “%s”, which %lu earlier transaction had, with this category",
                                          "Contains “%s”, which %lu earlier transactions had, all with this category",
                                          seen),
                                shown->c_str (), (unsigned long) seen),
                       "long-token"};
}

std::optional<Suggestion>
LocalCategorizer::keyword (const std::vector<std::string>& tokens) const
{
    auto rule = agreed (m_settings.keywords, [&] (const Rule& rule) {
        return has_words (tokens, rule.joined);
    });
    if (!rule)
        return std::nullopt;
    return Suggestion {rule->account, m_options.keyword_certainty,
                       message (_("Contains the keyword “%s”"), rule->text.c_str ()),
                       "keyword"};
}

} // namespace gnc::categorize
