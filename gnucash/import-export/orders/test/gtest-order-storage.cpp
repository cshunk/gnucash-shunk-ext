/********************************************************************\
 * gtest-order-storage.cpp -- Checks that vendor orders of the kind  *
 *                            imported from order files are saved    *
 *                            and read back by both back ends.      *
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

#include <config.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include <glib.h>

#include "Account.h"
#include "Transaction.h"
#include "gnc-commodity.h"
#include "gnc-engine.h"
#include "gncEntry.h"
#include "gncOrder.h"
#include "gncOwner.h"
#include "gncVendor.h"
#include "qofinstance-p.h"
#include "qofsession.h"

// Made-up data only.

namespace
{

constexpr auto ITEMS = 40;
const Path TOTAL {"gnucash-shunk-ext", "order", "total"};
const Path PAYMENTS {"gnucash-shunk-ext", "order", "payments"};
const Path PAID_BY {"gnucash-shunk-ext", "order", "paid-by"};
const Path PAYS {"gnucash-shunk-ext", "order", "pays"};
const Path CATEGORY {"gnucash-shunk-ext", "item", "category"};
const time64 OPENED = 1766000000;

Account*
account (QofBook* book, gnc_commodity* usd, const char* name, GNCAccountType type)
{
    auto acc = xaccMallocAccount (book);
    xaccAccountBeginEdit (acc);
    xaccAccountSetName (acc, name);
    xaccAccountSetType (acc, type);
    xaccAccountSetCommodity (acc, usd);
    gnc_account_append_child (gnc_book_get_root_account (book), acc);
    xaccAccountCommitEdit (acc);
    return acc;
}

/** A vendor order like an imported one: half its items have only a name, as the orders table
 *  gives them; the other half have a price, an account and Amazon's category, as the items table
 *  adds. The order keeps its own total and payments, and is linked with the card charge. */
void
make_order (QofBook* book)
{
    auto usd = gnc_commodity_table_lookup (gnc_commodity_table_get_table (book), GNC_COMMODITY_NS_CURRENCY, "USD");
    auto card = account (book, usd, "Card", ACCT_TYPE_CREDIT);
    auto shopping = account (book, usd, "Shopping", ACCT_TYPE_EXPENSE);

    auto vendor = gncVendorCreate (book);
    gncVendorBeginEdit (vendor);
    gncVendorSetID (vendor, "000001");
    gncVendorSetName (vendor, "Example Store");
    gncVendorSetCurrency (vendor, usd);
    gncVendorCommitEdit (vendor);
    GncOwner owner;
    gncOwnerInitVendor (&owner, vendor);

    auto charge = xaccMallocTransaction (book);
    xaccTransBeginEdit (charge);
    xaccTransSetCurrency (charge, usd);
    xaccTransSetDatePostedSecsNormalized (charge, OPENED + 2 * 86400);
    xaccTransSetDescription (charge, "EXAMPLE STORE MKTPL");
    auto amount = gnc_numeric_create (12345, 100);
    for (auto [acc, value] : {std::pair {card, gnc_numeric_neg (amount)}, std::pair {shopping, amount}})
    {
        auto split = xaccMallocSplit (book);
        xaccSplitSetParent (split, charge);
        xaccSplitSetAccount (split, acc);
        xaccSplitSetValue (split, value);
        xaccSplitSetAmount (split, value);
    }
    xaccTransCommitEdit (charge);

    auto order = gncOrderCreate (book);
    gncOrderBeginEdit (order);
    gncOrderSetID (order, "000-0000000-0000001");
    gncOrderSetOwner (order, &owner);
    gncOrderSetDateOpened (order, OPENED);
    gncOrderSetReference (order, "https://example.com/order/000-0000000-0000001");
    gncOrderSetNotes (order, "Imported from a made-up file");
    qof_instance_set_path_kvp<gnc_numeric> (QOF_INSTANCE (order), amount, TOTAL);
    qof_instance_set_path_kvp<const char*> (QOF_INSTANCE (order), g_strdup ("Visa ending in 0000: $123.45"), PAYMENTS);
    qof_instance_set_path_kvp<GncGUID*> (QOF_INSTANCE (order), guid_copy (xaccTransGetGUID (charge)), PAID_BY);
    for (auto i = 0; i < ITEMS; ++i)
    {
        auto entry = gncEntryCreate (book);
        gncEntryBeginEdit (entry);
        gncEntrySetDate (entry, OPENED);
        gncEntrySetDescription (entry, ("Item " + std::to_string (i)).c_str ());
        gncEntrySetQuantity (entry, gnc_numeric_create (1 + i % 3, 1));
        if (i % 2)
        {
            gncEntrySetBillPrice (entry, gnc_numeric_create (100 + i, 100));
            gncEntrySetBillAccount (entry, shopping);
            qof_instance_set_path_kvp<const char*> (QOF_INSTANCE (entry), g_strdup ("Home › Kitchen"), CATEGORY);
        }
        gncOrderAddEntry (order, entry);
        gncEntryCommitEdit (entry);
    }
    gncOrderCommitEdit (order);

    xaccTransBeginEdit (charge);
    qof_instance_set_path_kvp<GncGUID*> (QOF_INSTANCE (charge), guid_copy (qof_instance_get_guid (order)), PAYS);
    xaccTransCommitEdit (charge);
}

std::vector<GncOrder*>
orders_of (QofBook* book)
{
    std::vector<GncOrder*> result;
    qof_collection_foreach (qof_book_get_collection (book, GNC_ID_ORDER),
                            [](QofInstance* order, gpointer data) {
                                static_cast<std::vector<GncOrder*>*> (data)->push_back (GNC_ORDER (order));
                            },
                            &result);
    return result;
}

void
check_order (QofBook* book)
{
    auto orders = orders_of (book);
    ASSERT_EQ (orders.size (), 1u);
    auto order = orders.front ();
    EXPECT_STREQ (gncOrderGetID (order), "000-0000000-0000001");
    EXPECT_EQ (gncOwnerGetType (gncOrderGetOwner (order)), GNC_OWNER_VENDOR);
    EXPECT_STREQ (gncOwnerGetName (gncOrderGetOwner (order)), "Example Store");
    EXPECT_EQ (gncOrderGetDateOpened (order), OPENED);
    // Still open.
    EXPECT_TRUE (gncOrderGetActive (order));
    EXPECT_FALSE (gncOrderIsClosed (order));
    EXPECT_STREQ (gncOrderGetReference (order), "https://example.com/order/000-0000000-0000001");
    EXPECT_STREQ (gncOrderGetNotes (order), "Imported from a made-up file");
    auto total = qof_instance_get_path_kvp<gnc_numeric> (QOF_INSTANCE (order), TOTAL);
    ASSERT_TRUE (total);
    EXPECT_TRUE (gnc_numeric_equal (*total, gnc_numeric_create (12345, 100)));
    auto payments = qof_instance_get_path_kvp<const char*> (QOF_INSTANCE (order), PAYMENTS);
    ASSERT_TRUE (payments);
    EXPECT_STREQ (*payments, "Visa ending in 0000: $123.45");

    // The links both ways.
    auto paid_by = qof_instance_get_path_kvp<GncGUID*> (QOF_INSTANCE (order), PAID_BY);
    ASSERT_TRUE (paid_by);
    auto charge = xaccTransLookup (*paid_by, book);
    ASSERT_TRUE (charge);
    EXPECT_STREQ (xaccTransGetDescription (charge), "EXAMPLE STORE MKTPL");
    auto pays = qof_instance_get_path_kvp<GncGUID*> (QOF_INSTANCE (charge), PAYS);
    ASSERT_TRUE (pays);
    EXPECT_EQ (gncOrderLookup (book, *pays), order);

    std::map<std::string, GncEntry*> entries;
    for (auto node = gncOrderGetEntries (order); node; node = node->next)
        entries[gncEntryGetDescription (GNC_ENTRY (node->data))] = GNC_ENTRY (node->data);
    ASSERT_EQ (entries.size (), static_cast<std::size_t> (ITEMS));
    for (auto i = 0; i < ITEMS; ++i)
    {
        auto entry = entries["Item " + std::to_string (i)];
        ASSERT_TRUE (entry) << i;
        EXPECT_EQ (gncEntryGetOrder (entry), order);
        EXPECT_TRUE (gnc_numeric_equal (gncEntryGetQuantity (entry), gnc_numeric_create (1 + i % 3, 1))) << i;
        auto category = qof_instance_get_path_kvp<const char*> (QOF_INSTANCE (entry), CATEGORY);
        if (i % 2)
        {
            EXPECT_TRUE (gnc_numeric_equal (gncEntryGetBillPrice (entry), gnc_numeric_create (100 + i, 100))) << i;
            ASSERT_TRUE (gncEntryGetBillAccount (entry)) << i;
            EXPECT_STREQ (xaccAccountGetName (gncEntryGetBillAccount (entry)), "Shopping");
            ASSERT_TRUE (category) << i;
            EXPECT_STREQ (*category, "Home › Kitchen");
        }
        else
        {
            // An item with only a name: no price, no account.
            EXPECT_TRUE (gnc_numeric_zero_p (gncEntryGetBillPrice (entry))) << i;
            EXPECT_FALSE (gncEntryGetBillAccount (entry)) << i;
            EXPECT_FALSE (category) << i;
        }
    }
}

class OrderStorage : public testing::TestWithParam<const char*>
{
protected:
    void SetUp () override
    {
        auto folder = g_dir_make_tmp ("gnc-order-storage-XXXXXX", nullptr);
        m_folder = folder;
        g_free (folder);
    }
    void TearDown () override
    {
        std::error_code error;
        std::filesystem::remove_all (m_folder, error);
    }
    std::string uri () const
    {
        auto path = (m_folder / "orders.gnucash").generic_string ();
        return std::string {GetParam ()} + "://" + path;
    }
    std::filesystem::path m_folder;
};

TEST_P (OrderStorage, an_imported_order_is_saved_and_read_back)
{
    {
        auto session = qof_session_new (qof_book_new ());
        qof_session_begin (session, uri ().c_str (), SESSION_NEW_OVERWRITE);
        ASSERT_EQ (qof_session_get_error (session), ERR_BACKEND_NO_ERR) << qof_session_get_error_message (session);
        make_order (qof_session_get_book (session));
        check_order (qof_session_get_book (session));
        qof_session_save (session, nullptr);
        EXPECT_EQ (qof_session_get_error (session), ERR_BACKEND_NO_ERR) << qof_session_get_error_message (session);
        qof_session_end (session);
        qof_session_destroy (session);
    }
    auto session = qof_session_new (qof_book_new ());
    qof_session_begin (session, uri ().c_str (), SESSION_READ_ONLY);
    ASSERT_EQ (qof_session_get_error (session), ERR_BACKEND_NO_ERR) << qof_session_get_error_message (session);
    qof_session_load (session, nullptr);
    EXPECT_EQ (qof_session_get_error (session), ERR_BACKEND_NO_ERR) << qof_session_get_error_message (session);
    check_order (qof_session_get_book (session));
    qof_session_end (session);
    qof_session_destroy (session);
}

#ifdef HAVE_DBI_DBI_H
INSTANTIATE_TEST_SUITE_P (BackEnds, OrderStorage, testing::Values ("xml", "sqlite3"));
#else
INSTANTIATE_TEST_SUITE_P (BackEnds, OrderStorage, testing::Values ("xml"));
#endif

/** The engine, with its back ends, must be ready before any book is made. */
class Engine : public testing::Environment
{
    void SetUp () override
    {
        auto folder = g_dir_make_tmp ("gnc-order-storage-home-XXXXXX", nullptr);
        g_setenv ("GNC_DATA_HOME", folder, TRUE);
        m_folder = folder;
        g_free (folder);
        gnc_engine_init (0, nullptr);
    }
    void TearDown () override
    {
        gnc_engine_shutdown ();
        std::error_code error;
        std::filesystem::remove_all (m_folder, error);
    }
    std::filesystem::path m_folder;
};

auto engine = testing::AddGlobalTestEnvironment (new Engine);

} // namespace
