/********************************************************************\
 * gnc-local-categorizer.hpp -- Suggesting categories on this       *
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

#ifndef GNC_LOCAL_CATEGORIZER_HPP
#define GNC_LOCAL_CATEGORIZER_HPP

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "gnc-categorize.hpp"
#include "gnc-categorize-settings.hpp"

namespace gnc::categorize
{

/** Entries that reached the threshold before, so that they are answered at once next time.
 *
 *  Kept in a file for each book on this computer. It holds bank text, so it never belongs in a repo or
 *  the cloud store. It is emptied when the settings file changes, so that new rules aren't hidden by
 *  old answers.
 */
class RememberedEntries
{
public:
    struct Answer
    {
        std::string account;
        double certainty = 0;
        std::string reason;
    };

    /** Reads the file, if there is one. With an empty path nothing is kept between runs. A file that
     *  can't be read is treated as empty, and replaced at the next save. */
    explicit RememberedEntries (std::filesystem::path file = {});

    /** The answer for a stripped entry, if there is one. */
    const Answer* find (const std::string& stripped) const;

    void remember (const std::string& stripped, Answer answer);
    void forget (const std::string& stripped);

    /** Empties the list if it was made with other settings. */
    void use_settings (const std::string& fingerprint);

    /** Writes the file if anything changed. Throws std::runtime_error if it can't. */
    void save ();

    std::size_t size () const { return m_entries.size (); }

    /** Calls drop (stripped, answer) for each entry, and forgets those for which it returns true. */
    template <typename F> void forget_if (F drop)
    {
        std::erase_if (m_entries, [&] (auto& entry) {
            auto gone = drop (entry.first, entry.second);
            m_changed |= gone;
            return gone;
        });
    }

private:
    std::filesystem::path m_file;
    std::string m_fingerprint;
    std::unordered_map<std::string, Answer> m_entries;
    bool m_changed = false;
};

/** Numbers that may be tuned once measured. The defaults are the owner's (2026-12-24). */
struct LocalOptions
{
    /** The full name of the account being imported into, if known. Rules in the settings file for
     *  that account are ignored, since a transaction's category is never its own account. So a
     *  transfer's text can be listed under both its accounts, and from each side it means the other. */
    std::string importing_into;
    /** The methods to try, in order: "remembered", "same-text", "same-words", "business", "pattern",
     *  "long-token" and "keyword". "same-description" is also known, but not used: measured on a real
     *  book, it added about as many wrong answers as right ones (2026-12-24). */
    std::vector<std::string> methods {"remembered", "same-text", "same-words", "business", "pattern",
                                      "long-token", "keyword"};
    /** The same description, whatever the memo says. Often wrong when measured, so below the
     *  threshold. */
    double description_certainty = 0.75;
    /** The same words in the description, apart from those with digits. Seldom wrong when measured. */
    double words_certainty = 0.95;
    /** Tokens this long or longer, in characters, are looked up in past transactions. */
    std::size_t token_length = 7;
    /** How often a token must have been seen before it counts. */
    std::size_t token_seen = 1;
    double token_certainty = 0.9;
    double keyword_certainty = 0.7;
};

/** Suggests categories from past transactions and the settings file, with no network.
 *
 *  Its methods are tried fastest first, and it stops at the first answer that reaches the threshold:
 *  remembered entries, the same entry, business names, patterns, long tokens, and keywords. A method
 *  that finds more than one account gives no answer, except that the longest matching business name
 *  wins over shorter ones. Below the threshold, the most certain answer is
 *  still returned, so that it can be given to Claude as a hint.
 */
class LocalCategorizer : public Categorizer
{
public:
    /** Builds the index of past transactions. The remembered entries must outlast the categorizer;
     *  entries that the past transactions now contradict, or whose account is gone, are dropped. */
    LocalCategorizer (Settings settings, const AccountNames& accounts,
                      const std::vector<PastTransaction>& history, RememberedEntries& remembered,
                      LocalOptions options = {});

    std::vector<std::optional<Suggestion>> suggest (const std::vector<Entry>& entries) override;

    /** The best answer for one entry, which may be below the threshold. Answers that reach it are
     *  remembered. */
    std::optional<Suggestion> suggest_one (const Entry& entry);

    /** The user chose a category for an entry: when correcting a suggestion, or accepting an import.
     *  If it differs from a remembered one, the user's choice replaces it. */
    void chosen (const Entry& entry, const std::string& account);

    double threshold () const { return m_settings.threshold; }

    /** Whether a name is one of the methods in LocalOptions::methods. */
    static bool known_method (const std::string& name);

private:
    /** An entry's text, prepared once for every method. */
    struct Prepared
    {
        std::string text, stripped, description, words;
        std::vector<std::string> tokens;
    };

    /** Account full name → how many past transactions had it. */
    using Counts = std::map<std::string, std::size_t>;

    Settings m_settings;
    const AccountNames& m_accounts;
    RememberedEntries& m_remembered;
    LocalOptions m_options;
    std::unordered_map<std::string, Counts> m_by_entry;
    std::unordered_map<std::string, Counts> m_by_description;
    std::unordered_map<std::string, Counts> m_by_words;
    std::unordered_map<std::string, Counts> m_by_token;

    static Prepared prepare (const Entry& entry);
    void count (const Prepared& prepared, const std::string& account);
    std::optional<Suggestion> run (const std::string& method, const Prepared& prepared) const;

    std::optional<Suggestion> remembered (const std::string& stripped) const;
    std::optional<Suggestion> same_entry (const std::string& stripped) const;
    std::optional<Suggestion> same_description (const std::string& description) const;
    std::optional<Suggestion> same_words (const std::string& words) const;
    std::optional<Suggestion> business (const std::vector<std::string>& tokens) const;
    std::optional<Suggestion> pattern (const std::string& stripped) const;
    std::optional<Suggestion> long_token (const std::string& text) const;
    std::optional<Suggestion> keyword (const std::vector<std::string>& tokens) const;
};

} // namespace gnc::categorize

#endif
