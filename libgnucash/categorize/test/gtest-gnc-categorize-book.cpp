/********************************************************************\
 * gtest-gnc-categorize-book.cpp -- Tests of reading what the       *
 *                                  categorizers need from a book.  *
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

// Every transaction, business and number here is made up.

#include <config.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>

#include <cashobjects.h>
#include <gnc-commodity.h>
#include <qof.h>

#include "gnc-categorize-book.hpp"

using namespace gnc::categorize;

namespace
{

class BookTest : public testing::Test
{
protected:
    void SetUp () override
    {
        m_book = qof_book_new ();
        m_root = gnc_book_get_root_account (m_book);
        m_usd = gnc_commodity_new (m_book, "US Dollar", "CURRENCY", "USD", "", 100);
        m_checking = account (m_root, "Checking", ACCT_TYPE_BANK);
        m_card = account (m_root, "Card", ACCT_TYPE_CREDIT);
        auto expenses = account (m_root, "Expenses", ACCT_TYPE_EXPENSE);
        m_food = account (expenses, "Food", ACCT_TYPE_EXPENSE);
        m_salary = account (m_root, "Salary", ACCT_TYPE_INCOME);
        m_equity = account (m_root, "Opening Balances", ACCT_TYPE_EQUITY);
        m_imbalance = account (m_root, "Imbalance-USD", ACCT_TYPE_BANK);
    }

    void TearDown () override
    {
        qof_book_destroy (m_book);
    }

    Account* account (Account* parent, const char* name, GNCAccountType type)
    {
        auto account = xaccMallocAccount (m_book);
        xaccAccountBeginEdit (account);
        xaccAccountSetName (account, name);
        xaccAccountSetType (account, type);
        xaccAccountSetCommodity (account, m_usd);
        xaccAccountCommitEdit (account);
        gnc_account_append_child (parent, account);
        return account;
    }

    /** A transaction from account from to account to, on day (days since 2026-01-01). */
    Transaction* transaction (const char* description, Account* from, Account* to, int day = 1,
                              const char* notes = nullptr, const char* memo = nullptr)
    {
        auto trans = xaccMallocTransaction (m_book);
        xaccTransBeginEdit (trans);
        xaccTransSetCurrency (trans, m_usd);
        xaccTransSetDescription (trans, description);
        xaccTransSetDatePostedSecsNormalized (trans, 1767268800 + day * 86400);
        if (notes)
            xaccTransSetNotes (trans, notes);
        auto amount = gnc_numeric_create (1234, 100);
        for (auto [account, value] : {std::pair {from, gnc_numeric_neg (amount)}, std::pair {to, amount}})
        {
            auto split = xaccMallocSplit (m_book);
            xaccSplitSetParent (split, trans);
            xaccSplitSetAccount (split, account);
            xaccSplitSetValue (split, value);
            xaccSplitSetAmount (split, value);
            if (memo && account == from)
                xaccSplitSetMemo (split, memo);
        }
        xaccTransCommitEdit (trans);
        return trans;
    }

    QofBook* m_book {};
    Account* m_root {};
    gnc_commodity* m_usd {};
    Account *m_checking {}, *m_card {}, *m_food {}, *m_salary {}, *m_equity {}, *m_imbalance {};
};

/** A full account name, with the book's separator. */
std::string
name (const std::string& parent, const std::string& child)
{
    return parent + account_separator () + child;
}

std::vector<std::string>
categories (const std::vector<PastTransaction>& past)
{
    std::vector<std::string> result;
    for (auto& p : past)
        result.push_back (p.entry.description + " -> " + p.account);
    std::sort (result.begin (), result.end ());
    return result;
}

} // namespace

TEST (CategorizeBook, ofx_memo_is_taken_from_the_notes)
{
    EXPECT_EQ (ofx_memo ("OFX ext. info: |Trans type:Debit|Memo: SHOP 123 ANYTOWN |Server trans ID (conf. number):99887"),
               "SHOP 123 ANYTOWN");
    EXPECT_EQ (ofx_memo ("OFX ext. info: |Memo:A|B"), "A|B"); // a bar inside the memo
    EXPECT_EQ (ofx_memo ("OFX ext. info: |Trans type:Debit|Payee ID:12"), "");
    EXPECT_EQ (ofx_memo ("Paid in cash"), "");
    EXPECT_EQ (ofx_memo (nullptr), "");
}

TEST_F (BookTest, account_names_are_full_names)
{
    auto names = account_names (m_book);
    EXPECT_NE (std::find (names.begin (), names.end (), name ("Expenses", "Food")), names.end ());
    EXPECT_EQ (names.size (), 7u);
}

TEST_F (BookTest, the_entry_uses_the_ofx_memo_or_the_split_memo)
{
    auto imported = transaction ("CORNER SHOP", m_checking, m_food, 1,
                                 "OFX ext. info: |Memo:POS 4455|Server trans ID (conf. number):1", "CORNER SHOP");
    auto entry = entry_of (xaccTransFindSplitByAccount (imported, m_checking));
    EXPECT_EQ (entry.description, "CORNER SHOP");
    EXPECT_EQ (entry.memo, "POS 4455");

    auto by_hand = transaction ("Lunch", m_checking, m_food, 1, nullptr, "with a friend");
    EXPECT_EQ (entry_of (xaccTransFindSplitByAccount (by_hand, m_checking)).memo, "with a friend");

    // GnuCash's OFX import also copies the name into the bank split's memo: not counted twice.
    auto copied = transaction ("CAFE", m_checking, m_food, 1, nullptr, "CAFE");
    EXPECT_EQ (entry_of (xaccTransFindSplitByAccount (copied, m_checking)).memo, "");
}

TEST_F (BookTest, past_transactions_are_seen_from_the_bank_side)
{
    transaction ("GROCER", m_checking, m_food, 1);
    transaction ("GROCER", m_card, m_food, 2);
    transaction ("PAYROLL", m_salary, m_checking, 3);
    transaction ("CARD PAYMENT", m_checking, m_card, 4);
    transaction ("OPENING", m_equity, m_checking, 5);        // equity: never
    transaction ("UNSORTED", m_checking, m_imbalance, 6);    // Imbalance: never
    xaccTransVoid (transaction ("VOIDED", m_checking, m_food, 7), "mistake");
    transaction ("LATER", m_checking, m_food, 100);

    EXPECT_EQ (categories (past_transactions (m_book, nullptr, 1767268800 + 50 * 86400)),
               (std::vector<std::string> {"GROCER -> " + name ("Expenses", "Food"), "GROCER -> " + name ("Expenses", "Food"),
                                          "PAYROLL -> Salary"}));

    // Importing into the card, the payment from checking counts, with checking as its category.
    auto card = categories (past_transactions (m_book, m_card));
    EXPECT_NE (std::find (card.begin (), card.end (), "CARD PAYMENT -> Checking"), card.end ());
    EXPECT_EQ (card.size (), 5u);
    auto checking = categories (past_transactions (m_book, m_checking));
    EXPECT_NE (std::find (checking.begin (), checking.end (), "CARD PAYMENT -> Card"), checking.end ());
}

TEST_F (BookTest, several_splits_are_left_out)
{
    auto trans = transaction ("SPLIT UP", m_checking, m_food, 1);
    xaccTransBeginEdit (trans);
    auto extra = xaccMallocSplit (m_book);
    xaccSplitSetParent (extra, trans);
    xaccSplitSetAccount (extra, m_salary);
    xaccTransCommitEdit (trans);
    EXPECT_TRUE (past_transactions (m_book, nullptr).empty ());
}

TEST_F (BookTest, the_settings_are_kept_in_the_book)
{
    EXPECT_FALSE (book_settings (m_book));
    set_book_settings (m_book, R"({"threshold": 0.8})");
    EXPECT_EQ (book_settings (m_book), R"({"threshold": 0.8})");
    EXPECT_TRUE (qof_book_session_not_saved (m_book));
}

namespace
{
std::string
read (const std::filesystem::path& file)
{
    std::ifstream in {file, std::ios::binary};
    return {std::istreambuf_iterator<char> {in}, {}};
}
void
write (const std::filesystem::path& file, const std::string& text)
{
    std::ofstream {file, std::ios::binary} << text;
}
}

TEST_F (BookTest, sync_settings_moves_them_between_file_and_book)
{
    auto folder = std::filesystem::path {g_getenv ("GNC_DATA_HOME")} / "sync-test";
    std::filesystem::create_directories (folder);
    auto file = folder / "rules.json";

    // The file goes into the book.
    write (file, "one");
    auto result = sync_settings (m_book, file);
    EXPECT_EQ (result.settings, "one");
    EXPECT_EQ (book_settings (m_book), "one");
    EXPECT_FALSE (result.warning);

    // Another computer changed the book: the file follows.
    set_book_settings (m_book, "two");
    result = sync_settings (m_book, file);
    EXPECT_EQ (result.settings, "two");
    EXPECT_EQ (read (file), "two");

    // Both changed: the file wins, the book's version is kept beside it.
    write (file, "mine");
    set_book_settings (m_book, "theirs");
    result = sync_settings (m_book, file);
    EXPECT_TRUE (result.warning);
    EXPECT_EQ (book_settings (m_book), "mine");
    auto copy = file;
    copy += ".from-book.json";
    EXPECT_EQ (read (copy), "theirs");

    // No file on this computer: written from the book.
    std::filesystem::remove (file);
    EXPECT_EQ (sync_settings (m_book, file).settings, "mine");
    EXPECT_EQ (read (file), "mine");

    // No path: the book's copy, and nothing written.
    EXPECT_EQ (sync_settings (m_book, {}).settings, "mine");
}

TEST_F (BookTest, a_rule_goes_into_the_file_and_the_book)
{
    auto folder = std::filesystem::path {g_getenv ("GNC_DATA_HOME")} / "rule-test";
    std::filesystem::create_directories (folder);
    auto file = folder / "rules.json";
    write (file, R"({"version": 1, "businesses": {"Food": ["Corner Market"]}})");

    auto food = name ("Expenses", "Food");
    auto result = add_business_rule (m_book, file, "Maple Plaza", food);
    EXPECT_FALSE (result.failed) << result.message;
    ASSERT_TRUE (result.settings);
    EXPECT_NE (read (file).find (R"("Food": ["Corner Market", "Maple Plaza"])"), std::string::npos) << read (file);
    EXPECT_EQ (book_settings (m_book), read (file));

    // Already there: nothing changes, and the user is told.
    result = add_business_rule (m_book, file, "MAPLE PLAZA", food);
    EXPECT_FALSE (result.failed);
    EXPECT_FALSE (result.message.empty ());

    // A file that isn't valid JSON is left alone.
    write (file, "{oops");
    result = add_business_rule (m_book, file, "Shell Oil", food);
    EXPECT_TRUE (result.failed);
    EXPECT_EQ (read (file), "{oops");
}

TEST_F (BookTest, without_a_file_a_rule_goes_into_the_book)
{
    auto result = add_business_rule (m_book, {}, "Maple Plaza", name ("Expenses", "Food"));
    EXPECT_FALSE (result.failed) << result.message;
    ASSERT_TRUE (book_settings (m_book));
    EXPECT_NE (book_settings (m_book)->find ("Maple Plaza"), std::string::npos);
}

TEST_F (BookTest, edited_settings_are_saved_unless_changed_meanwhile)
{
    auto folder = std::filesystem::path {g_getenv ("GNC_DATA_HOME")} / "save-test";
    std::filesystem::create_directories (folder);
    auto file = folder / "rules.json";
    write (file, R"({"version": 1, "threshold": 0.9})");
    auto loaded = sync_settings (m_book, file).settings.value_or ("");

    auto edited = std::string {R"({"version": 1, "threshold": 0.8})"} + "\n";
    auto result = save_settings (m_book, file, loaded, edited);
    EXPECT_TRUE (result.saved) << result.message;
    EXPECT_EQ (read (file), edited);
    EXPECT_EQ (book_settings (m_book), edited);

    // Someone changed the file after it was loaded: nothing is overwritten.
    write (file, R"({"version": 1, "threshold": 0.7})");
    result = save_settings (m_book, file, edited, R"({"version": 1, "threshold": 0.6})");
    EXPECT_FALSE (result.saved);
    EXPECT_FALSE (result.message.empty ());
    EXPECT_EQ (read (file), R"({"version": 1, "threshold": 0.7})");

    // Without a file, into the book.
    auto in_book = save_settings (m_book, {}, *book_settings (m_book), "{}\n");
    EXPECT_TRUE (in_book.saved) << in_book.message;
    EXPECT_EQ (book_settings (m_book), "{}\n");
}

TEST_F (BookTest, the_remembered_file_is_named_for_the_book)
{
    auto file = remembered_file (m_book);
    EXPECT_EQ (file.parent_path ().filename (), "categorize");
    EXPECT_EQ (file.extension (), ".json");
    EXPECT_EQ (file.stem ().string ().size (), 32u);
}

/** The engine's object types must be registered before any book is made. */
class Engine : public testing::Environment
{
    void SetUp () override
    {
        // Keep the test's files out of the user's own GnuCash folder.
        auto folder = g_dir_make_tmp ("gnc-categorize-book-XXXXXX", nullptr);
        g_setenv ("GNC_DATA_HOME", folder, TRUE);
        m_folder = folder;
        g_free (folder);
        qof_init ();
        cashobjects_register ();
    }
    void TearDown () override
    {
        qof_close ();
        std::error_code error;
        std::filesystem::remove_all (m_folder, error);
    }
    std::filesystem::path m_folder;
};

static auto engine = testing::AddGlobalTestEnvironment (new Engine);
