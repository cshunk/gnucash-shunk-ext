/********************************************************************\
 * gtest-order-import.cpp -- Tests of reading order files and       *
 *                           keeping their orders in the book.      *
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

#include <iostream>
#include <map>

#include <glib.h>

#include "Account.h"
#include "cashobjects.h"
#include "gnc-commodity.h"
#include "gncEntry.h"
#include "gncOrder.h"
#include "gncOwner.h"
#include "qofinstance-p.h"

#include "gnc-order-book.hpp"
#include "gnc-order-files.hpp"

using namespace gnc::orders;

// Made-up files in the extension's formats. Its tables end with a row of spreadsheet formulas.

namespace
{

const std::string ORDERS =
    "\xEF\xBB\xBF" "order id,order url,items,to,date,total,shipping,shipping_refund,gift,tax,refund,payments,invoice\n"
    "000-0000001-0000001,https://example.com/o/1,\"Dog Food, 30 lb; Squeaky Toy; \",A. Person,2026-03-01,51.20,0,,,3.70,,"
    "\"Visa \xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2 0000: 2026-03-01: $51.20; \",https://example.com/i/1\n"
    "D01-0000002-0000002,https://example.com/o/2,Some E-Book; ,A. Person,2026-03-02,9.99,,,,,,\"2026-03-02: $9.99; \",\n"
    "000-0000003-0000003,https://example.com/o/3,Lamp; ,A. Person,2026-03-05,40.00,0,,Gift Card:   ,2.00,12.00,"
    "\"Amazon Gift Card: 2026-03-05: $10.00; Mastercard \xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2 1111: 2026-03-05: $30.00; \",\n"
    "\"=SUBTOTAL(109, A2:A4) & \"\" orders\"\"\",,,,,=SUBTOTAL(109,F2:F4),=SUBTOTAL(109,G2:G4),,,,,,\n";

const std::string ITEMS =
    "order id,order url,order date,quantity,description,item url,unit price,total price,subscribe & save,ASIN,category\n"
    "000-0000001-0000001,https://example.com/o/1,2026-03-01,1,\"Dog Food, 30 lb\",https://example.com/p/1,$44.50,$44.50,1,B000000001,"
    "Pet Supplies \xE2\x80\xBA Dogs \xE2\x80\xBA Food\n"
    "000-0000001-0000001,https://example.com/o/1,2026-03-01,2,Squeaky Toy,https://example.com/p/2,$1.50,$3.00,0,B000000002,"
    "Pet Supplies \xE2\x80\xBA Dogs \xE2\x80\xBA Toys\n"
    "000-0000004-0000004,https://example.com/o/4,2026-03-09,1,Batteries,https://example.com/p/3,$7.00,,0,,\n"
    ",,,,,,,,=SUBTOTAL(109,I2:I4),,\n";

} // namespace

// Reading

TEST (OrderFiles, csv_cells_may_be_quoted)
{
    auto table = parse_csv ("a,\"b, c\",\"say \"\"hi\"\"\"\r\n\"two\nlines\",,x\n");
    ASSERT_EQ (table.size (), 2u);
    EXPECT_EQ (table[0], (std::vector<std::string> {"a", "b, c", "say \"hi\""}));
    EXPECT_EQ (table[1], (std::vector<std::string> {"two\nlines", "", "x"}));
}

TEST (OrderFiles, amounts)
{
    EXPECT_EQ (parse_amount ("12.34"), 1234);
    EXPECT_EQ (parse_amount ("$1,234.5"), 123450);
    EXPECT_EQ (parse_amount ("0"), 0);
    EXPECT_EQ (parse_amount ("-5"), -500);
    EXPECT_EQ (parse_amount ("$-2.00"), -200);
    EXPECT_FALSE (parse_amount (""));
    EXPECT_FALSE (parse_amount ("Gift Card:"));
    EXPECT_FALSE (parse_amount ("1.234"));
    EXPECT_FALSE (parse_amount ("=SUBTOTAL(109,F2:F4)"));
}

TEST (OrderFiles, the_orders_table)
{
    auto file = read_order_text (ORDERS);
    EXPECT_EQ (file.contents, Contents::orders);
    EXPECT_EQ (file.seller, "Amazon");
    ASSERT_EQ (file.orders.size (), 3u); // The formula row is skipped.
    EXPECT_TRUE (file.problems.empty ());

    auto& first = file.orders[0];
    EXPECT_EQ (first.id, "000-0000001-0000001");
    EXPECT_EQ (first.url, "https://example.com/o/1");
    EXPECT_EQ (first.date, "2026-03-01");
    EXPECT_EQ (first.total, 5120);
    EXPECT_EQ (first.shipping, 0);
    EXPECT_FALSE (first.shipping_refund);
    EXPECT_EQ (first.tax, 370);
    ASSERT_EQ (first.items.size (), 2u);
    EXPECT_EQ (first.items[0].name, "Dog Food, 30 lb");
    EXPECT_EQ (first.items[1].name, "Squeaky Toy");
    EXPECT_FALSE (first.items[0].unit_price);
    ASSERT_EQ (first.payments.size (), 1u);
    EXPECT_EQ (first.payments[0], (Payment {"Visa \xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2 0000", "2026-03-01", 5120}));

    // A payment needn't name a card.
    EXPECT_EQ (file.orders[1].payments, (std::vector<Payment> {{"", "2026-03-02", 999}}));

    // A gift card and a card; a refund; a gift cell that isn't an amount.
    auto& third = file.orders[2];
    ASSERT_EQ (third.payments.size (), 2u);
    EXPECT_EQ (third.payments[0], (Payment {"Amazon Gift Card", "2026-03-05", 1000}));
    EXPECT_EQ (third.payments[1].card, "Mastercard \xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2 1111");
    EXPECT_EQ (third.payments[1].amount, 3000);
    EXPECT_EQ (third.refund, 1200);
    EXPECT_FALSE (third.gift);
}

TEST (OrderFiles, the_items_table)
{
    auto file = read_order_text (ITEMS);
    EXPECT_EQ (file.contents, Contents::items);
    ASSERT_EQ (file.orders.size (), 2u);
    auto& first = file.orders[0];
    EXPECT_EQ (first.id, "000-0000001-0000001");
    EXPECT_TRUE (first.payments.empty ());
    EXPECT_FALSE (first.total);
    ASSERT_EQ (first.items.size (), 2u);
    auto& food = first.items[0];
    EXPECT_EQ (food.name, "Dog Food, 30 lb");
    EXPECT_EQ (food.quantity, 1);
    EXPECT_EQ (food.unit_price, 4450);
    EXPECT_EQ (food.total_price, 4450);
    EXPECT_EQ (food.asin, "B000000001");
    EXPECT_EQ (food.url, "https://example.com/p/1");
    EXPECT_EQ (food.category, "Pet Supplies \xE2\x80\xBA Dogs \xE2\x80\xBA Food");
    EXPECT_TRUE (food.subscribe);
    EXPECT_EQ (first.items[1].quantity, 2);
    EXPECT_FALSE (first.items[1].subscribe);
    EXPECT_FALSE (file.orders[1].items[0].total_price);
}

TEST (OrderFiles, other_files_are_refused)
{
    EXPECT_THROW (read_order_text ("date,amount,payee\n2026-01-01,1.00,Shop\n"), std::runtime_error);
    EXPECT_THROW (read_order_text (""), std::runtime_error);
}

TEST (OrderFiles, a_row_without_a_date_is_a_problem)
{
    auto file = read_order_text ("order id,order url,items,date,total,payments\n000-1,,Thing; ,someday,1.00,\n");
    EXPECT_TRUE (file.orders.empty ());
    ASSERT_EQ (file.problems.size (), 1u);
    EXPECT_NE (file.problems[0].find ("000-1"), std::string::npos);
}

TEST (OrderFiles, payments_are_kept_as_text)
{
    std::vector<Payment> payments {{"Visa 0000", "2026-03-01", 5120}, {"", "2026-03-02", -5}};
    auto text = payments_text (payments);
    EXPECT_EQ (text, "2026-03-01\t51.20\tVisa 0000\n2026-03-02\t-0.05\t\n");
    EXPECT_EQ (parse_payments_text (text), payments);
}

// Keeping orders in the book

namespace
{

class OrderBook : public testing::Test
{
protected:
    OrderBook () : m_book {qof_book_new ()}
    {
        m_usd = gnc_commodity_table_lookup (gnc_commodity_table_get_table (m_book), GNC_COMMODITY_NS_CURRENCY, "USD");
    }
    ~OrderBook () override { qof_book_destroy (m_book); }

    ImportSummary import (const std::string& text) { return import_orders (m_book, read_order_text (text), m_usd); }
    GncOrder* order (const std::string& id) { return find_order (m_book, find_vendor (m_book, "Amazon"), id); }
    std::map<std::string, GncEntry*> entries (const std::string& id)
    {
        std::map<std::string, GncEntry*> result;
        for (auto node = gncOrderGetEntries (order (id)); node; node = node->next)
            result[gncEntryGetDescription (GNC_ENTRY (node->data))] = GNC_ENTRY (node->data);
        return result;
    }
    static std::string text (QofInstance* inst, const Path& path)
    {
        auto value = qof_instance_get_path_kvp<const char*> (inst, path);
        return value ? *value : "";
    }

    QofBook* m_book;
    gnc_commodity* m_usd;
};

const Path TOTAL {"gnucash-shunk-ext", "order", "total"};
const Path PAYMENTS {"gnucash-shunk-ext", "order", "payments"};
const Path SOURCE {"gnucash-shunk-ext", "item", "source"};
const Path CATEGORY {"gnucash-shunk-ext", "item", "category"};

} // namespace

TEST_F (OrderBook, orders_are_added_to_a_new_vendor)
{
    auto summary = import (ORDERS);
    EXPECT_EQ (summary.added, 3);
    EXPECT_EQ (summary.without_payments (), 0);
    auto vendor = find_vendor (m_book, "Amazon");
    ASSERT_TRUE (vendor);
    EXPECT_EQ (gncVendorGetCurrency (vendor), m_usd);

    auto first = order ("000-0000001-0000001");
    ASSERT_TRUE (first);
    EXPECT_STREQ (gncOrderGetReference (first), "https://example.com/o/1");
    EXPECT_EQ (gncOrderGetDateOpened (first), gnc_dmy2time64_neutral (1, 3, 2026));
    EXPECT_FALSE (gncOrderIsClosed (first));
    auto total = qof_instance_get_path_kvp<gnc_numeric> (QOF_INSTANCE (first), TOTAL);
    ASSERT_TRUE (total);
    EXPECT_TRUE (gnc_numeric_equal (*total, gnc_numeric_create (5120, 100)));
    EXPECT_EQ (parse_payments_text (text (QOF_INSTANCE (first), PAYMENTS)).size (), 1u);

    // Only the items' names are known.
    auto items = entries ("000-0000001-0000001");
    ASSERT_EQ (items.size (), 2u);
    auto food = items["Dog Food, 30 lb"];
    ASSERT_TRUE (food);
    EXPECT_TRUE (gnc_numeric_zero_p (gncEntryGetBillPrice (food)));
    EXPECT_FALSE (gncEntryGetBillAccount (food));
    EXPECT_EQ (text (QOF_INSTANCE (food), SOURCE), "orders");
}

TEST_F (OrderBook, importing_again_changes_nothing)
{
    import (ORDERS);
    import (ITEMS);
    auto again = import (ORDERS);
    EXPECT_EQ (again.added, 0);
    EXPECT_EQ (again.updated, 0);
    EXPECT_EQ (again.unchanged, 3);
    again = import (ITEMS);
    EXPECT_EQ (again.added + again.updated, 0);
    EXPECT_EQ (again.unchanged, 2);
}

TEST_F (OrderBook, the_items_table_fills_in_the_items)
{
    import (ORDERS);
    auto summary = import (ITEMS);
    EXPECT_EQ (summary.updated, 1);
    EXPECT_EQ (summary.added, 1);
    // The new order is known only from the items table.
    EXPECT_EQ (summary.without_payments (), 1);

    auto items = entries ("000-0000001-0000001");
    ASSERT_EQ (items.size (), 2u);
    auto toy = items["Squeaky Toy"];
    ASSERT_TRUE (toy);
    EXPECT_TRUE (gnc_numeric_equal (gncEntryGetBillPrice (toy), gnc_numeric_create (150, 100)));
    EXPECT_TRUE (gnc_numeric_equal (gncEntryGetQuantity (toy), gnc_numeric_create (2, 1)));
    EXPECT_EQ (text (QOF_INSTANCE (toy), SOURCE), "items");
    EXPECT_EQ (text (QOF_INSTANCE (toy), CATEGORY), "Pet Supplies \xE2\x80\xBA Dogs \xE2\x80\xBA Toys");
    // The orders table's amounts stay.
    EXPECT_TRUE (qof_instance_get_path_kvp<gnc_numeric> (QOF_INSTANCE (order ("000-0000001-0000001")), TOTAL));

    // The orders table doesn't replace the items table's items with names again.
    import (ORDERS);
    EXPECT_EQ (text (QOF_INSTANCE (entries ("000-0000001-0000001")["Squeaky Toy"]), SOURCE), "items");
}

TEST_F (OrderBook, either_table_may_come_first)
{
    auto summary = import (ITEMS);
    EXPECT_EQ (summary.without_payments (), 2);
    auto second = import (ORDERS);
    EXPECT_EQ (second.added, 2);   // Orders 2 and 3.
    EXPECT_EQ (second.updated, 1); // Order 1 gets its amounts and payments; its items stay.
    // Both files together: only order 4 is still without payments.
    summary += second;
    EXPECT_EQ (summary.without_payments (), 1);
    auto items = entries ("000-0000001-0000001");
    EXPECT_EQ (text (QOF_INSTANCE (items["Dog Food, 30 lb"]), SOURCE), "items");
    EXPECT_TRUE (qof_instance_get_path_kvp<gnc_numeric> (QOF_INSTANCE (order ("000-0000001-0000001")), TOTAL));
}

TEST_F (OrderBook, an_items_account_is_kept_when_the_items_are_filled_in)
{
    import (ORDERS);
    auto acc = xaccMallocAccount (m_book);
    xaccAccountBeginEdit (acc);
    xaccAccountSetName (acc, "Pets");
    xaccAccountSetType (acc, ACCT_TYPE_EXPENSE);
    xaccAccountSetCommodity (acc, m_usd);
    gnc_account_append_child (gnc_book_get_root_account (m_book), acc);
    xaccAccountCommitEdit (acc);
    auto food = entries ("000-0000001-0000001")["Dog Food, 30 lb"];
    gncEntryBeginEdit (food);
    gncEntrySetBillAccount (food, acc);
    gncEntryCommitEdit (food);

    import (ITEMS);
    EXPECT_EQ (gncEntryGetBillAccount (entries ("000-0000001-0000001")["Dog Food, 30 lb"]), acc);
    EXPECT_FALSE (gncEntryGetBillAccount (entries ("000-0000001-0000001")["Squeaky Toy"]));
}

TEST_F (OrderBook, a_changed_order_is_updated)
{
    import (ORDERS);
    auto changed = ORDERS;
    changed.replace (changed.find ("51.20,0"), 7, "52.20,0");
    auto summary = import (changed);
    EXPECT_EQ (summary.updated, 1);
    EXPECT_EQ (summary.unchanged, 2);
    auto total = qof_instance_get_path_kvp<gnc_numeric> (QOF_INSTANCE (order ("000-0000001-0000001")), TOTAL);
    EXPECT_TRUE (gnc_numeric_equal (*total, gnc_numeric_create (5220, 100)));
}

TEST_F (OrderBook, the_summary_says_what_happened)
{
    auto summary = import (ITEMS);
    auto text = summary.text ();
    EXPECT_NE (text.find ("2 orders added"), std::string::npos) << text;
    EXPECT_NE (text.find ("orders table too"), std::string::npos) << text;
}

/** With GNC_ORDER_TEST_FILES set to order files (separated by ';'), imports them twice into an
 *  empty book and prints only the counts, so that real files can be tried without keeping them. */
TEST_F (OrderBook, real_files_if_given)
{
    auto files = g_getenv ("GNC_ORDER_TEST_FILES");
    if (!files)
        GTEST_SKIP () << "GNC_ORDER_TEST_FILES not set";
    auto names = g_strsplit (files, ";", -1);
    for (int pass = 1; pass <= 2; ++pass)
        for (auto name = names; *name; ++name)
        {
            auto file = read_order_file (*name);
            auto summary = import_orders (m_book, file, m_usd);
            std::cout << "pass " << pass << ": " << file.format << ": " << file.orders.size () << " orders, added "
                      << summary.added << ", updated " << summary.updated << ", unchanged " << summary.unchanged
                      << ", without payments " << summary.without_payments () << ", problems "
                      << summary.problems.size () << "\n";
            if (pass == 2)
            {
                EXPECT_EQ (summary.added + summary.updated, 0);
            }
        }
    g_strfreev (names);
}

/** The engine's object types must be registered before any book is made. */
class Engine : public testing::Environment
{
    void SetUp () override
    {
        qof_init ();
        cashobjects_register ();
    }
    void TearDown () override { qof_close (); }
};

static auto engine = testing::AddGlobalTestEnvironment (new Engine);
