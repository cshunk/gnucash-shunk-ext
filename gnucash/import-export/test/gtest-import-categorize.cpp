/********************************************************************\
 * gtest-import-categorize.cpp -- Tests of the local categorizer in *
 *                                the import window's backend.      *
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

#include <filesystem>
#include <string>

#include <cashobjects.h>
#include <gnc-commodity.h>
#include <qof.h>

#include "gnc-categorize-book.hpp"
#include "import-categorize.hpp"

namespace cat = gnc::categorize;

namespace
{

class ImportCategorizeTest : public testing::Test
{
protected:
    void SetUp () override
    {
        m_book = qof_book_new ();
        m_root = gnc_book_get_root_account (m_book);
        m_usd = gnc_commodity_new (m_book, "US Dollar", "CURRENCY", "USD", "", 100);
        m_bank = account (m_root, "Bank", ACCT_TYPE_BANK);
        auto expenses = account (m_root, "Expenses", ACCT_TYPE_EXPENSE);
        m_food = account (expenses, "Food", ACCT_TYPE_EXPENSE);
        m_fuel = account (expenses, "Fuel", ACCT_TYPE_EXPENSE);
    }

    void TearDown () override
    {
        for (auto info : m_infos)
            gnc_import_TransInfo_delete (info);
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

    Transaction* new_transaction (const char* description, int day)
    {
        auto trans = xaccMallocTransaction (m_book);
        xaccTransBeginEdit (trans);
        xaccTransSetCurrency (trans, m_usd);
        xaccTransSetDescription (trans, description);
        xaccTransSetDatePostedSecsNormalized (trans, 1767268800 + day * 86400);
        auto split = xaccMallocSplit (m_book);
        xaccSplitSetParent (split, trans);
        xaccSplitSetAccount (split, m_bank);
        auto value = gnc_numeric_create (-1234, 100);
        xaccSplitSetValue (split, value);
        xaccSplitSetAmount (split, value);
        return trans;
    }

    /** A past transaction from the bank to an expense account. */
    void past (const char* description, Account* to, int day)
    {
        auto trans = new_transaction (description, day);
        auto split = xaccMallocSplit (m_book);
        xaccSplitSetParent (split, trans);
        xaccSplitSetAccount (split, to);
        auto value = gnc_numeric_create (1234, 100);
        xaccSplitSetValue (split, value);
        xaccSplitSetAmount (split, value);
        xaccTransCommitEdit (trans);
    }

    /** A transaction being imported into the bank: one split, open, as the importers make them. */
    GNCImportTransInfo* imported (const char* description, int day = 100)
    {
        auto info = gnc_import_TransInfo_new (new_transaction (description, day), nullptr);
        gnc_import_TransInfo_set_action (info, GNCImport_ADD);
        m_infos.push_back (info);
        return info;
    }

    cat::Settings settings (const std::string& json)
    {
        cat::AccountNames accounts {cat::account_names (m_book), cat::account_separator ()};
        auto loaded = cat::read_settings (json, accounts);
        EXPECT_TRUE (loaded.problems.empty ());
        return loaded.settings;
    }

    QofBook* m_book {};
    Account* m_root {};
    gnc_commodity* m_usd {};
    Account *m_bank {}, *m_food {}, *m_fuel {};
    std::vector<GNCImportTransInfo*> m_infos;
};

} // namespace

TEST_F (ImportCategorizeTest, the_same_text_as_before_is_suggested_with_certainty)
{
    past ("FRESH MARKET 0042", m_food, 1);
    past ("FRESH MARKET 0042", m_food, 8);
    ImportCategorizer categorizer {m_book, {}};
    auto info = imported ("FRESH MARKET 0042");
    categorizer.suggest (info);

    EXPECT_EQ (gnc_import_TransInfo_get_destacc (info), m_food);
    EXPECT_FALSE (gnc_import_TransInfo_get_destacc_selected_manually (info));
    double certainty = 0;
    const char* reason = nullptr;
    ASSERT_TRUE (gnc_import_TransInfo_get_destacc_suggested (info, &certainty, &reason));
    EXPECT_DOUBLE_EQ (certainty, 1.0);
    ASSERT_NE (reason, nullptr);
    EXPECT_STRNE (reason, "");
}

TEST_F (ImportCategorizeTest, a_doubtful_suggestion_is_marked_with_its_certainty)
{
    ImportCategorizer categorizer {m_book, settings (R"({"version": 1, "keywords": {"Fuel": "petrol"}})")};
    auto info = imported ("CORNER PETROL STOP");
    categorizer.suggest (info);

    EXPECT_EQ (gnc_import_TransInfo_get_destacc (info), m_fuel);
    double certainty = 0;
    ASSERT_TRUE (gnc_import_TransInfo_get_destacc_suggested (info, &certainty, nullptr));
    EXPECT_LT (certainty, categorizer.threshold ());
}

TEST_F (ImportCategorizeTest, nothing_is_suggested_without_anything_to_go_on)
{
    ImportCategorizer categorizer {m_book, {}};
    auto info = imported ("NEVER SEEN BEFORE");
    categorizer.suggest (info);
    EXPECT_EQ (gnc_import_TransInfo_get_destacc (info), nullptr);
    EXPECT_FALSE (gnc_import_TransInfo_get_destacc_suggested (info, nullptr, nullptr));
}

TEST_F (ImportCategorizeTest, a_category_the_user_chose_is_kept)
{
    past ("FRESH MARKET 0042", m_food, 1);
    ImportCategorizer categorizer {m_book, {}};
    auto info = imported ("FRESH MARKET 0042");
    gnc_import_TransInfo_set_destacc (info, m_fuel, true);
    categorizer.suggest (info);
    EXPECT_EQ (gnc_import_TransInfo_get_destacc (info), m_fuel);
    EXPECT_FALSE (gnc_import_TransInfo_get_destacc_suggested (info, nullptr, nullptr));
}

TEST_F (ImportCategorizeTest, choosing_another_account_clears_the_suggestion)
{
    past ("FRESH MARKET 0042", m_food, 1);
    ImportCategorizer categorizer {m_book, {}};
    auto info = imported ("FRESH MARKET 0042");
    categorizer.suggest (info);
    ASSERT_TRUE (gnc_import_TransInfo_get_destacc_suggested (info, nullptr, nullptr));
    gnc_import_TransInfo_set_destacc (info, m_fuel, true);
    EXPECT_FALSE (gnc_import_TransInfo_get_destacc_suggested (info, nullptr, nullptr));
}

TEST_F (ImportCategorizeTest, accepted_imports_are_learned)
{
    ImportCategorizer categorizer {m_book, {}};
    auto first = imported ("NEW BAKERY ON MAIN", 100);
    gnc_import_TransInfo_set_destacc (first, m_food, true);
    categorizer.accepted (first);

    auto second = imported ("NEW BAKERY ON MAIN", 101);
    categorizer.suggest (second);
    EXPECT_EQ (gnc_import_TransInfo_get_destacc (second), m_food);
    EXPECT_TRUE (gnc_import_TransInfo_get_destacc_suggested (second, nullptr, nullptr));
}

TEST_F (ImportCategorizeTest, what_was_learned_is_kept_for_the_next_import)
{
    {
        ImportCategorizer categorizer {m_book, {}};
        auto first = imported ("NEW BAKERY ON MAIN", 100);
        gnc_import_TransInfo_set_destacc (first, m_food, true);
        categorizer.accepted (first);
        categorizer.save ();
    }
    ImportCategorizer next {m_book, {}};
    auto second = imported ("NEW BAKERY ON MAIN", 101);
    next.suggest (second);
    EXPECT_EQ (gnc_import_TransInfo_get_destacc (second), m_food);
    std::error_code error;
    std::filesystem::remove (cat::remembered_file (m_book), error);
}

/** The engine's object types must be registered before any book is made. */
TEST_F (ImportCategorizeTest, a_rule_made_in_the_window_is_used_at_once)
{
    // Past transactions put this payee elsewhere; the rule says where it belongs now.
    past ("MAPLE PLAZA 0042", m_food, 1);
    ImportCategorizer categorizer {m_book, {}};
    auto row = imported ("ATM W/D 4411 MAPLE PLAZA 12/01");
    auto other = imported ("CORNER PETROL STOP");
    EXPECT_TRUE (ImportCategorizer::rule_applies ("Maple Plaza", row));
    EXPECT_FALSE (ImportCategorizer::rule_applies ("Maple Plaza", other));
    EXPECT_FALSE (ImportCategorizer::rule_applies ("Maple Plazas", row));

    // With no settings file in Preferences, the rule goes into the book's copy.
    auto result = categorizer.add_rule ("Maple Plaza", m_fuel);
    EXPECT_FALSE (result.failed) << result.message;
    auto kept = cat::book_settings (m_book);
    ASSERT_TRUE (kept);
    EXPECT_NE (kept->find ("Maple Plaza"), std::string::npos);

    auto next = imported ("MAPLE PLAZA KIOSK");
    categorizer.suggest (next);
    EXPECT_EQ (gnc_import_TransInfo_get_destacc (next), m_fuel);
}

class Engine : public testing::Environment
{
    void SetUp () override
    {
        // Keep the test's files out of the user's own GnuCash folder.
        auto folder = g_dir_make_tmp ("gnc-import-categorize-XXXXXX", nullptr);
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
