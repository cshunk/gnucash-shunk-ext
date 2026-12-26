/********************************************************************\
 * gnc-categorize-settings.hpp -- The local categorizer's settings  *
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
 * Modified 2026-12-25: the "orders" settings, for matching card    *
 * charges to imported orders; the "search" setting.                *
 * Modified 2026-12-26: rules on the items of imported orders.      *
\********************************************************************/

#ifndef GNC_CATEGORIZE_SETTINGS_HPP
#define GNC_CATEGORIZE_SETTINGS_HPP

#include <filesystem>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "gnc-categorize-text.hpp"

namespace gnc::categorize
{

/** The book's accounts, for finding the one a settings file means. */
class AccountNames
{
public:
    /** full_names are names such as "Expenses:Groceries"; separator is the book's, ":" by default. */
    AccountNames (const std::vector<std::string>& full_names, std::string separator = ":");

    /** The full name of the account called name: its full name, or its own name (after the last
     *  separator) if just one account has that. */
    std::optional<std::string> find (const std::string& name) const;

    /** Whether the full name is one of the book's accounts. */
    bool contains (const std::string& full_name) const;

private:
    std::unordered_map<std::string, std::string> m_full;
    /** An account's own name, mapped to its full name, or to "" if several accounts have it. */
    std::unordered_map<std::string, std::string> m_short;
};

/** A text from the settings file that always means one account. */
struct Rule
{
    /** As written in the file, for the reason shown to the user. */
    std::string text;
    /** Its words joined, for comparing with whole words of an entry (has_words). */
    std::string joined;
    /** The full account name. */
    std::string account;
};

struct PatternRule
{
    std::string text;
    Pattern pattern;
    std::string account;
};

/** A seller whose orders are imported, and the words of its card charges' payee. */
struct Seller
{
    /** The vendor's name in the book, such as "Amazon". */
    std::string name;
    /** Each text's words joined (see joined); a charge whose text has any of them is the seller's. */
    std::vector<std::string> words;
};

/** What the settings file says.
 *
 *  The file is JSON, such as
 *
 *      {
 *        "version": 1,
 *        "threshold": 0.9,
 *        "keywords": { "Expenses:Weekly Expenses": "Walmart,Groceries" },
 *        "businesses": { "Expenses:Auto:Fuel": ["Shell Oil", "Exxon"] },
 *        "patterns": { "*AMZN*MKTP*": "Expenses:Shopping" },
 *        "orders": { "days": 5, "sellers": { "Amazon": ["Amazon", "AMZN"] },
 *                    "items": { "Expenses:Subscriptions": ["Example Protect"] } },
 *        "search": "https://duckduckgo.com/?q=%s"
 *      }
 *
 *  Keywords and business names may be a list, or one text separated by commas. Every part is optional.
 */
struct Settings
{
    /** The certainty at which a local answer is used without asking Claude. */
    double threshold = 0.9;
    std::vector<Rule> keywords;
    std::vector<Rule> businesses;
    std::vector<PatternRule> patterns;
    /** A card charge is matched to an order payment from this many days before it to the same day. */
    int order_days = 5;
    /** The sellers whose charges are matched to orders; by default Amazon. */
    std::vector<Seller> sellers {{"Amazon", {"amazon", "amzn"}}};
    /** Words in the name of an imported order's item, each with the account the item goes to. */
    std::vector<Rule> order_items;
    /** The web address that searches for a payee's words, with "%s" where they go. */
    std::string search = "https://www.google.com/search?q=%s";
    /** A checksum of the file, to tell when it has changed. Empty if there was no file. */
    std::string fingerprint;
};

struct LoadedSettings
{
    Settings settings;
    /** Mistakes found, already translated. What could be used is still in settings. */
    std::vector<std::string> problems;
};

/** Reads settings from JSON text. */
LoadedSettings read_settings (const std::string& json, const AccountNames& accounts);

/** Reads the settings file. If it can't be read, the problem says so and the settings are the
 *  defaults. */
LoadedSettings load_settings (const std::filesystem::path& file, const AccountNames& accounts);

} // namespace gnc::categorize

#endif
