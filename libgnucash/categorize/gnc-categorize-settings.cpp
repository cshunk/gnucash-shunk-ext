/********************************************************************\
 * gnc-categorize-settings.cpp -- The local categorizer's settings  *
 *                                file.                             *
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
 *                                                                  *
 * Modified 2026-12-25: the "orders" and "search" settings.         *
 * Modified 2026-12-26: "%s" for messages, as clang asks.           *
 * Modified 2026-12-26: rules on the items of imported orders.      *
\********************************************************************/

#include "gnc-categorize-settings.hpp"
#include "gnc-categorize-messages.hpp"

#include <fstream>
#include <iterator>
#include <memory>
#include <sstream>

#include <boost/property_tree/json_parser.hpp>
#include <boost/property_tree/ptree.hpp>
#include <glib.h>
#include <glib/gi18n.h>

namespace pt = boost::property_tree;

namespace gnc::categorize
{

AccountNames::AccountNames (const std::vector<std::string>& full_names, std::string separator)
{
    for (auto& name : full_names)
    {
        m_full.emplace (name, name);
        auto pos = separator.empty () ? std::string::npos : name.rfind (separator);
        auto own = pos == std::string::npos ? name : name.substr (pos + separator.size ());
        auto [it, added] = m_short.emplace (own, name);
        if (!added && it->second != name)
            it->second.clear ();
    }
}

std::optional<std::string>
AccountNames::find (const std::string& name) const
{
    if (auto it = m_full.find (name); it != m_full.end ())
        return it->second;
    if (auto it = m_short.find (name); it != m_short.end () && !it->second.empty ())
        return it->second;
    return std::nullopt;
}

bool
AccountNames::contains (const std::string& full_name) const
{
    return m_full.contains (full_name);
}

namespace
{

constexpr int newest_version = 1;

std::string
trimmed (const std::string& text)
{
    auto first = text.find_first_not_of (" \t\r\n");
    if (first == std::string::npos)
        return {};
    auto last = text.find_last_not_of (" \t\r\n");
    return text.substr (first, last - first + 1);
}

class Reader
{
public:
    Reader (const AccountNames& accounts, LoadedSettings& result)
        : m_accounts {accounts}, m_result {result} {}

    void read (const pt::ptree& tree)
    {
        for (auto& [key, value] : tree)
        {
            if (key == "version")
                read_version (value);
            else if (key == "threshold")
                read_threshold (value);
            else if (key == "keywords")
                read_texts (key, value, m_result.settings.keywords);
            else if (key == "businesses")
                read_texts (key, value, m_result.settings.businesses);
            else if (key == "patterns")
                read_patterns (value);
            else if (key == "orders")
                read_orders (value);
            else if (key == "search")
                read_search (value);
            else
                problem (_("The setting “%s” isn't known, so it is ignored."), key.c_str ());
        }
    }

private:
    const AccountNames& m_accounts;
    LoadedSettings& m_result;

    void problem (const char* format, ...) G_GNUC_PRINTF (2, 3)
    {
        va_list args;
        va_start (args, format);
        m_result.problems.push_back (vmessage (format, args));
        va_end (args);
    }

    void read_version (const pt::ptree& value)
    {
        auto version = g_ascii_strtoll (value.data ().c_str (), nullptr, 10);
        if (version > newest_version)
            problem (_("The settings file is for a newer version of GnuCash (version %s), so some of it may be ignored."),
                     value.data ().c_str ());
    }

    void read_threshold (const pt::ptree& value)
    {
        auto text = value.data ();
        char* end = nullptr;
        auto threshold = g_ascii_strtod (text.c_str (), &end);
        if (!value.empty () || text.empty () || *end || !(threshold > 0 && threshold <= 1))
        {
            problem (_("The threshold must be a number above 0 and no more than 1, not “%s”. Using %.2f."),
                     text.c_str (), m_result.settings.threshold);
            return;
        }
        m_result.settings.threshold = threshold;
    }

    std::optional<std::string> account (const std::string& name)
    {
        if (auto full = m_accounts.find (name))
            return full;
        problem (_("No account is called “%s”, or several are; give the account's full name."), name.c_str ());
        return std::nullopt;
    }

    /** { account: "a,b" } or { account: ["a", "b"] } */
    void read_texts (const std::string& setting, const pt::ptree& value, std::vector<Rule>& rules)
    {
        if (value.empty () && !trimmed (value.data ()).empty ())
        {
            problem (_("“%s” should list accounts, each with its texts."), setting.c_str ());
            return;
        }
        for (auto& [name, texts] : value)
        {
            auto full = account (name);
            if (!full)
                continue;
            std::vector<std::string> parts;
            if (texts.empty ())
            {
                std::istringstream list {texts.data ()};
                for (std::string part; std::getline (list, part, ',');)
                    parts.push_back (part);
            }
            else
            {
                for (auto& [key, item] : texts)
                {
                    if (!key.empty () || !item.empty ())
                    {
                        problem (_("The texts for “%s” in “%s” should be a list, or text separated by commas."),
                                 name.c_str (), setting.c_str ());
                        parts.clear ();
                        break;
                    }
                    parts.push_back (item.data ());
                }
            }
            for (auto& part : parts)
            {
                auto text = trimmed (part);
                auto words = joined (text);
                if (!words.empty ())
                    rules.push_back ({text, words, *full});
            }
        }
    }

    /** "https://…%s…" */
    void read_search (const pt::ptree& value)
    {
        auto text = trimmed (value.data ());
        auto web = text.rfind ("https://", 0) == 0 || text.rfind ("http://", 0) == 0;
        if (!value.empty () || !web || text.find ("%s") == std::string::npos)
        {
            problem (_("“search” must be a web address starting with https:// and holding %%s where the "
                       "words go, not “%s”. Using %s."),
                     text.c_str (), m_result.settings.search.c_str ());
            return;
        }
        m_result.settings.search = text;
    }

    /** { "days": n, "sellers": { name: ["word", …] or "word,…" }, "items": { account: [...] } } */
    void read_orders (const pt::ptree& value)
    {
        if (value.empty () && !trimmed (value.data ()).empty ())
        {
            problem ("%s", _("“orders” should hold “days”, “sellers” and “items”."));
            return;
        }
        for (auto& [key, item] : value)
        {
            if (key == "days")
            {
                auto text = item.data ();
                char* end = nullptr;
                auto days = g_ascii_strtoll (text.c_str (), &end, 10);
                if (!item.empty () || text.empty () || *end || days < 0 || days > 60)
                    problem (_("The days for orders must be a whole number from 0 to 60, not “%s”. Using %d."),
                             text.c_str (), m_result.settings.order_days);
                else
                    m_result.settings.order_days = static_cast<int> (days);
            }
            else if (key == "sellers")
                read_sellers (item);
            else if (key == "items")
                read_texts ("orders.items", item, m_result.settings.order_items);
            else
                problem (_("The setting “%s” isn't known, so it is ignored."), ("orders." + key).c_str ());
        }
    }

    void read_sellers (const pt::ptree& value)
    {
        if (value.empty () && !trimmed (value.data ()).empty ())
        {
            problem ("%s", _("“sellers” should list sellers, each with the words of its charges."));
            return;
        }
        std::vector<Seller> sellers;
        for (auto& [name, texts] : value)
        {
            Seller seller {trimmed (name), {}};
            std::vector<std::string> parts;
            if (texts.empty ())
            {
                std::istringstream list {texts.data ()};
                for (std::string part; std::getline (list, part, ',');)
                    parts.push_back (part);
            }
            else
                for (auto& [key, item] : texts)
                    parts.push_back (item.data ());
            for (auto& part : parts)
                if (auto words = joined (trimmed (part)); !words.empty ())
                    seller.words.push_back (words);
            if (seller.name.empty () || seller.words.empty ())
                problem (_("The seller “%s” needs a name and the words of its charges."), name.c_str ());
            else
                sellers.push_back (std::move (seller));
        }
        m_result.settings.sellers = std::move (sellers);
    }

    /** { pattern: account } */
    void read_patterns (const pt::ptree& value)
    {
        if (value.empty () && !trimmed (value.data ()).empty ())
        {
            problem ("%s", _("“patterns” should list patterns, each with its account."));
            return;
        }
        for (auto& [text, name] : value)
        {
            if (!name.empty ())
            {
                problem (_("The account for the pattern “%s” should be text."), text.c_str ());
                continue;
            }
            auto full = account (name.data ());
            if (!full)
                continue;
            Pattern pattern {text};
            if (pattern.empty ())
            {
                problem (_("The pattern “%s” would match everything, so it is ignored."), text.c_str ());
                continue;
            }
            m_result.settings.patterns.push_back ({text, std::move (pattern), *full});
        }
    }
};

std::string
checksum (const std::string& text)
{
    std::unique_ptr<char, decltype (&g_free)>
        sum {g_compute_checksum_for_string (G_CHECKSUM_SHA256, text.data (), text.size ()), g_free};
    return sum.get ();
}

} // namespace

LoadedSettings
read_settings (const std::string& json, const AccountNames& accounts)
{
    LoadedSettings result;
    result.settings.fingerprint = checksum (json);
    pt::ptree tree;
    try
    {
        std::istringstream in {json};
        pt::read_json (in, tree);
    }
    catch (const pt::json_parser_error& error)
    {
        result.problems.push_back (message (_("The settings file isn't valid JSON: %s, at line %lu."),
                                            error.message ().c_str (), (unsigned long) error.line ()));
        return result;
    }
    if (tree.empty () && !trimmed (tree.data ()).empty ())
    {
        result.problems.push_back (_("The settings file should hold one JSON object, in braces."));
        return result;
    }
    Reader {accounts, result}.read (tree);
    return result;
}

LoadedSettings
load_settings (const std::filesystem::path& file, const AccountNames& accounts)
{
    std::ifstream in {file, std::ios::binary};
    if (!in)
    {
        LoadedSettings result;
        result.problems.push_back (message (_("The settings file “%s” can't be read."), reinterpret_cast<const char*> (file.u8string ().c_str ())));
        return result;
    }
    std::string json {std::istreambuf_iterator<char> {in}, {}};
    return read_settings (json, accounts);
}

} // namespace gnc::categorize
