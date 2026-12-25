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

} // namespace gnc::categorize

#endif
