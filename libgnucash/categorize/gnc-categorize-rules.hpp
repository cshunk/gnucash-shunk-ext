/********************************************************************\
 * gnc-categorize-rules.hpp -- Adding rules to the local            *
 *                             categorizer's settings.              *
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
 * Modified 2026-12-26: rules on the items of imported orders.      *
\********************************************************************/

#ifndef GNC_CATEGORIZE_RULES_HPP
#define GNC_CATEGORIZE_RULES_HPP

#include <string>
#include <vector>

#include "gnc-categorize-settings.hpp"

namespace gnc::categorize
{

/** The text to offer for a business-name rule made from these descriptions: the longest run of
 *  whole words that all of them share, as written in the first, measured by letters and digits.
 *  Words with digits (store numbers, dates, references) are left out and end a run, so the text
 *  always matches the descriptions it came from. Kept are masked account numbers, such as
 *  ****1234 or x1234, and, with several descriptions, plain numbers. Empty if there is nothing to
 *  offer. */
std::string rule_text_for (const std::vector<std::string>& descriptions);

/** What adding a business-name rule did. */
struct RuleChange
{
    /** The whole new settings text, as JSON. */
    std::string json;
    /** Already there for the same account: nothing changed. */
    bool already = false;
    /** The account keys (as written in the settings) the same name was taken away from, because a
     *  name can mean only one account. */
    std::vector<std::string> moved_from;
};

/** Adds name to the business names of account (a full account name) in the settings text json,
 *  which may be empty. The rest of the settings is kept, in the same order, but the text is laid
 *  out afresh. Throws std::invalid_argument, with a translated message, if the text isn't valid
 *  settings JSON or the name has no letter or digit. */
RuleChange add_business (const std::string& json, const std::string& name, const std::string& account,
                         const AccountNames& accounts);

enum class RuleKind
{
    business,
    keyword,
    pattern,
    /** Words in the name of an imported order's item ("orders": {"items": …}). */
    item,
};

/** As add_business, for a business name or for words in an order item's name (kind business or
 *  item; the words of an item rule also mean only one account). */
RuleChange add_rule_words (const std::string& json, RuleKind kind, const std::string& name,
                           const std::string& account, const AccountNames& accounts);

/* Editing all the rules at once, as the Categorizer Rules window does. */

struct EditRule
{
    RuleKind kind = RuleKind::business;
    std::string text;
    /** The full account name, or the name as written if no account has it. */
    std::string account;

    bool operator== (const EditRule&) const = default;
};

struct EditSettings
{
    double threshold = 0.9;
    /** Business names, keywords, patterns and order items, in the order of the settings. */
    std::vector<EditRule> rules;

    bool operator== (const EditSettings&) const = default;
};

/** The settings text json (which may be empty) as rules to edit. Throws std::invalid_argument,
 *  with a translated message, if it isn't valid settings JSON. Parts that can't be read as rules
 *  are left out here, and kept by settings_json. */
EditSettings edit_settings (const std::string& json, const AccountNames& accounts);

/** The mistakes that should stop the settings being saved, translated: a rule without a letter or
 *  digit, a pattern that would match everything, an account the book doesn't have, a business
 *  name or pattern listed twice, a threshold outside (0, 1]. Empty if there are none. */
std::vector<std::string> check_settings (const EditSettings& settings, const AccountNames& accounts);

/** The settings text json with its threshold, business names, keywords, patterns and order item
 *  rules replaced by these; everything else in it is kept. Accounts are written by their full names, and texts as
 *  lists. Throws std::invalid_argument as edit_settings does. */
std::string settings_json (const std::string& json, const EditSettings& settings);

} // namespace gnc::categorize

#endif
