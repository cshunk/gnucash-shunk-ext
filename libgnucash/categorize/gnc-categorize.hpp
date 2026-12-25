/********************************************************************\
 * gnc-categorize.hpp -- Suggesting categories for imported         *
 *                       transactions.                              *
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

#ifndef GNC_CATEGORIZE_HPP
#define GNC_CATEGORIZE_HPP

#include <optional>
#include <string>
#include <vector>

/** Suggesting a category for each imported transaction.
 *
 *  A transaction's category is the account on its other side, such as Expenses:Groceries. Nothing here
 *  uses GnuCash's engine: callers give plain text and account names, so that each way of choosing can
 *  be tested on its own and replaced by another.
 */
namespace gnc::categorize
{

/** The bank's text for one transaction. */
struct Entry
{
    std::string description;
    std::string memo;
};

/** A past transaction and the category the user gave it. */
struct PastTransaction
{
    Entry entry;
    /** The category's full account name, such as "Expenses:Groceries". */
    std::string account;
};

/** A suggested category. */
struct Suggestion
{
    /** The full account name. */
    std::string account;
    /** From 0 to 1. */
    double certainty = 0;
    /** A short explanation for the user, already translated. */
    std::string reason;
    /** Which method gave it, untranslated, for counting: "remembered", "same-text", "business",
     *  "pattern", "long-token", "keyword", and later "claude". */
    std::string method;
};

/** A way of choosing categories. The local categorizer is one; Claude will be another. */
class Categorizer
{
public:
    virtual ~Categorizer () = default;

    /** One answer per entry, in the same order; nothing where there is too little to go on. */
    virtual std::vector<std::optional<Suggestion>> suggest (const std::vector<Entry>& entries) = 0;
};

} // namespace gnc::categorize

#endif
