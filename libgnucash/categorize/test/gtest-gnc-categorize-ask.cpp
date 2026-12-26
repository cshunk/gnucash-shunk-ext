/********************************************************************\
 * gtest-gnc-categorize-ask.cpp -- Tests of asking an outside       *
 *                                 program for categories.          *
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

#include <gtest/gtest.h>

#include "gnc-categorize-ask.hpp"

using namespace gnc::categorize;

namespace
{

AccountNames
book_accounts ()
{
    return AccountNames {{"Assets:Checking", "Liabilities:Maple Card", "Expenses:Groceries",
                          "Expenses:Subscriptions", "Expenses:Auto:Fuel", "Expenses:Home:Fuel"}};
}

AskRequest
one_row ()
{
    AskRequest request;
    request.accounts = {{"Expenses:Groceries", "EXPENSE", {"Example Store"}},
                        {"Expenses:Subscriptions", "EXPENSE", {}}};
    AskRow row;
    row.row = 1;
    row.date = "2026-12-20";
    row.amount = "-42.10";
    row.description = "EXAMPLE STORE 0457 ANYTOWN ****1234";
    row.memo = "CARD 4111222233334444";
    row.imported_into = "Liabilities:Maple Card";
    row.guess = "Expenses:Groceries";
    row.guess_certainty = 0.5;
    row.order_items = {"Example Protect plan"};
    row.examples = {{"EXAMPLE STORE 0457 ANYTOWN", "Expenses:Groceries"}};
    request.rows.push_back (row);
    return request;
}

} // namespace

TEST (AskPrompt, says_what_to_answer_and_gives_the_data)
{
    auto prompt = ask_prompt (one_row ());
    EXPECT_NE (prompt.find ("\"suggestions\""), std::string::npos);
    EXPECT_NE (prompt.find ("\"Expenses:Groceries\""), std::string::npos);
    EXPECT_NE (prompt.find ("\"keywords\":[\"Example Store\"]"), std::string::npos);
    EXPECT_NE (prompt.find ("\"amount\":\"-42.10\""), std::string::npos);
    EXPECT_NE (prompt.find ("\"imported into\":\"Liabilities:Maple Card\""), std::string::npos);
    EXPECT_NE (prompt.find ("\"certainty\":\"0.50\""), std::string::npos) << prompt;
    EXPECT_NE (prompt.find ("Example Protect plan"), std::string::npos);
    EXPECT_NE (prompt.find ("EXAMPLE STORE ANYTOWN"), std::string::npos);
}

TEST (AskPrompt, leaves_out_what_may_be_account_or_card_numbers)
{
    auto prompt = ask_prompt (one_row ());
    EXPECT_EQ (prompt.find ("1234"), std::string::npos);
    EXPECT_EQ (prompt.find ("4111222233334444"), std::string::npos);
    EXPECT_EQ (prompt.find ("0457"), std::string::npos);
}

TEST (AskPrompt, a_guess_of_unknown_certainty_has_none)
{
    auto request = one_row ();
    request.rows[0].guess_certainty = -1;
    auto prompt = ask_prompt (request);
    EXPECT_NE (prompt.find ("\"GnuCash's guess\":{\"account\":\"Expenses:Groceries\"}"), std::string::npos)
        << prompt;
}

TEST (ReadAnswers, reads_the_suggestions)
{
    auto read = read_answers (R"({"suggestions": [{"row": 1, "account": "Expenses:Groceries",
        "certainty": 0.8, "reason": "Same store"}, {"row": 2, "account": "Expenses:Subscriptions",
        "certainty": 0.95, "reason": "Purchase protection"}]})", book_accounts ());
    EXPECT_TRUE (read.problem.empty ());
    ASSERT_EQ (read.answers.size (), 2u);
    EXPECT_EQ (read.answers[0].row, 1);
    EXPECT_EQ (read.answers[0].account, "Expenses:Groceries");
    EXPECT_DOUBLE_EQ (read.answers[0].certainty, 0.8);
    EXPECT_EQ (read.answers[0].reason, "Same store");
    EXPECT_EQ (read.answers[1].account, "Expenses:Subscriptions");
    EXPECT_EQ (read.ignored, 0);
}

TEST (ReadAnswers, finds_the_object_among_other_text_or_in_a_code_block)
{
    auto read = read_answers ("Here are my suggestions:\n```json\n{\"suggestions\": [{\"row\": 3, "
                              "\"account\": \"Expenses:Groceries\", \"certainty\": 0.7}]}\n```\nHope this helps.",
                              book_accounts ());
    EXPECT_TRUE (read.problem.empty ());
    ASSERT_EQ (read.answers.size (), 1u);
    EXPECT_EQ (read.answers[0].row, 3);
}

TEST (ReadAnswers, unwraps_a_json_result_holding_the_answer_as_text)
{
    auto read = read_answers (R"({"type": "result", "is_error": false, "result":
        "{\"suggestions\": [{\"row\": 1, \"account\": \"Expenses:Subscriptions\", \"certainty\": 0.9}]}"})",
                              book_accounts ());
    EXPECT_TRUE (read.problem.empty ());
    ASSERT_EQ (read.answers.size (), 1u);
    EXPECT_EQ (read.answers[0].account, "Expenses:Subscriptions");
}

TEST (ReadAnswers, reads_percentages_and_numbers_as_text)
{
    auto read = read_answers (R"({"suggestions": [
        {"row": "1", "account": "Expenses:Groceries", "certainty": 85},
        {"row": 2, "account": "Expenses:Groceries", "certainty": "60%"},
        {"row": 3, "account": "Expenses:Groceries", "certainty": 7},
        {"row": 4, "account": "Expenses:Groceries", "certainty": 250},
        {"row": 5, "account": "Expenses:Groceries"}]})", book_accounts ());
    ASSERT_EQ (read.answers.size (), 5u);
    EXPECT_EQ (read.answers[0].row, 1);
    EXPECT_DOUBLE_EQ (read.answers[0].certainty, 0.85);
    EXPECT_DOUBLE_EQ (read.answers[1].certainty, 0.6);
    EXPECT_DOUBLE_EQ (read.answers[2].certainty, 0.07);
    EXPECT_DOUBLE_EQ (read.answers[3].certainty, 1.0);
    EXPECT_DOUBLE_EQ (read.answers[4].certainty, 0.0);
}

TEST (ReadAnswers, takes_an_accounts_own_name_when_just_one_has_it)
{
    auto read = read_answers (R"({"suggestions": [{"row": 1, "account": "Groceries"},
        {"row": 2, "account": "Fuel"}, {"row": 3, "account": "Expenses:Dining"},
        {"account": "Expenses:Groceries"}, "nonsense"]})", book_accounts ());
    ASSERT_EQ (read.answers.size (), 1u);
    EXPECT_EQ (read.answers[0].account, "Expenses:Groceries");
    // "Fuel" is two accounts' name; Dining isn't the book's; one has no row; one isn't an object.
    EXPECT_EQ (read.ignored, 4);
}

TEST (ReadAnswers, says_when_there_is_nothing_to_read)
{
    EXPECT_FALSE (read_answers ("I can't help with that.", book_accounts ()).problem.empty ());
    EXPECT_FALSE (read_answers (R"({"answers": []})", book_accounts ()).problem.empty ());
    auto empty = read_answers (R"({"suggestions": []})", book_accounts ());
    EXPECT_TRUE (empty.problem.empty ());
    EXPECT_TRUE (empty.answers.empty ());
}

TEST (SimilarPast, ranks_by_shared_words_and_gives_each_once)
{
    std::vector<PastTransaction> past {
        {{"EXAMPLE STORE 0001 ANYTOWN", ""}, "Expenses:Groceries"},
        {{"FUEL STOP 12", ""}, "Expenses:Auto:Fuel"},
        {{"EXAMPLE STORE 0002 ANYTOWN", ""}, "Expenses:Groceries"},
        {{"EXAMPLE STORE 0002 ANYTOWN", ""}, "Expenses:Groceries"},
        {{"EXAMPLE PLACE", ""}, "Expenses:Subscriptions"},
    };
    auto similar = similar_past (past, {"EXAMPLE STORE 0457 ANYTOWN", ""}, 8);
    ASSERT_EQ (similar.size (), 3u);
    // The latest of the closest first.
    EXPECT_EQ (similar[0].text, "EXAMPLE STORE 0002 ANYTOWN");
    EXPECT_EQ (similar[1].text, "EXAMPLE STORE 0001 ANYTOWN");
    EXPECT_EQ (similar[2].account, "Expenses:Subscriptions");

    EXPECT_EQ (similar_past (past, {"EXAMPLE STORE", ""}, 1).size (), 1u);
    EXPECT_TRUE (similar_past (past, {"1234 5678", ""}, 8).empty ());
}
