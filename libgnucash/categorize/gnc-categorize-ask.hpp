/********************************************************************\
 * gnc-categorize-ask.hpp -- Asking an outside program, such as an  *
 *                           AI assistant's command-line tool, to   *
 *                           suggest categories.                    *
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

#ifndef GNC_CATEGORIZE_ASK_HPP
#define GNC_CATEGORIZE_ASK_HPP

#include <cstddef>
#include <string>
#include <vector>

#include "gnc-categorize.hpp"
#include "gnc-categorize-settings.hpp"

namespace gnc::categorize
{

/** An account the program may choose. */
struct AskAccount
{
    /** The full name, such as "Expenses:Groceries". */
    std::string name;
    /** GnuCash's type, such as "EXPENSE". */
    std::string type;
    /** The settings' keywords for it, which describe it. */
    std::vector<std::string> keywords;
};

/** A past transaction like a row, with its category. */
struct AskExample
{
    std::string text;
    std::string account;
};

/** A transaction to suggest a category for. Texts are as the book has them; ask_prompt removes
 *  account-like numbers. */
struct AskRow
{
    /** The number the answer refers to. */
    int row = 0;
    std::string date;
    std::string amount;
    std::string description;
    std::string memo;
    /** The account it was imported into, which is never its category. */
    std::string imported_into;
    /** GnuCash's guess, if any, and how sure it was; a negative certainty if not known. */
    std::string guess;
    double guess_certainty = 0;
    /** The names of the items of the order it was matched to, if any. */
    std::vector<std::string> order_items;
    std::vector<AskExample> examples;
};

struct AskRequest
{
    std::vector<AskAccount> accounts;
    std::vector<AskRow> rows;
};

/** The text the program gets on its standard input: instructions, then the accounts and rows as
 *  JSON. Words that may be account or card numbers (see search_words) are left out of every text. */
std::string ask_prompt (const AskRequest& request);

/** The past transactions most like the entry: those sharing the most words (apart from numbers),
 *  at most `most`, each text and category once. */
std::vector<AskExample> similar_past (const std::vector<PastTransaction>& past, const Entry& entry,
                                      std::size_t most);

struct AskAnswer
{
    int row = 0;
    /** The full account name. */
    std::string account;
    /** From 0 to 1. */
    double certainty = 0;
    std::string reason;
};

struct AskAnswers
{
    std::vector<AskAnswer> answers;
    /** Why nothing could be read, translated; empty if the answer was read. */
    std::string problem;
    /** Answers left out: an account the book doesn't have, or no row or account. */
    int ignored = 0;
};

/** Reads the program's standard output: a JSON object {"suggestions": [{"row", "account",
 *  "certainty", "reason"}]}, which may be surrounded by other text or in a code block, or the
 *  result of Claude Code's --output-format json, whose "result" holds such text. Accounts may be
 *  written by their own name when no other account has it. */
AskAnswers read_answers (const std::string& output, const AccountNames& accounts);

} // namespace gnc::categorize

#endif
