/********************************************************************\
 * gtest-order-match.cpp -- Tests of matching card charges to       *
 *                          imported orders.                        *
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
#include <iostream>
#include <map>

#include <glib.h>

#include "Account.h"
#include "Split.h"
#include "Transaction.h"
#include "gnc-engine.h"
#include "qofsession.h"
#include "gnc-commodity.h"
#include "gnc-date.h"
#include "gncEntry.h"
#include "gncOrder.h"
#include "qofinstance-p.h"

#include "gnc-order-book.hpp"
#include "gnc-order-files.hpp"
#include "gnc-order-match.hpp"

#include "gnc-categorize-book.hpp"
#include "gnc-categorize-settings.hpp"
#include "gnc-local-categorizer.hpp"

using namespace gnc::orders;

namespace
{

time64
day (int d, int m = 3)
{
    return gnc_dmy2time64_neutral (d, m, 2026);
}

OpenPayment
payment (Cents amount, int d, std::string card = {}, int index = 0)
{
    OpenPayment p;
    p.index = index;
    p.amount = amount;
    p.date = day (d);
    p.card = std::move (card);
    return p;
}

Charge
charge (Cents amount, int d, std::string account = "card-a")
{
    return {amount, day (d), std::move (account)};
}

} // namespace

// Matching, without a book

TEST (OrderMatch, a_charge_matches_a_payment_of_its_amount_a_few_days_before)
{
    std::vector<OpenPayment> payments {payment (5120, 1)};
    auto on = [&payments](int d) { return match_charges ({charge (5120, d)}, payments, {}, {})[0]; };
    EXPECT_TRUE (on (1));
    EXPECT_TRUE (on (6));
    EXPECT_FALSE (on (7)); // more than 5 days after
    EXPECT_FALSE (match_charges ({charge (5120, 1)}, {payment (5120, 2)}, {}, {})[0]); // before the order
    EXPECT_FALSE (match_charges ({charge (5121, 2)}, payments, {}, {})[0]);            // another amount

    MatchOptions wider;
    wider.days = 10;
    EXPECT_TRUE (match_charges ({charge (5120, 9)}, payments, {}, wider)[0]);
}

TEST (OrderMatch, a_payment_is_matched_once)
{
    auto matches = match_charges ({charge (5120, 2), charge (5120, 3)}, {payment (5120, 1)}, {}, {});
    EXPECT_TRUE (matches[0]);
    EXPECT_FALSE (matches[1]);
}

TEST (OrderMatch, the_same_card_wins_then_the_nearest_date)
{
    std::vector<OpenPayment> payments {payment (2500, 3, "1111"), payment (2500, 1, "0000")};
    CardAccounts cards {{"0000", {"card-a"}}, {"1111", {"card-b"}}};

    // On card A: the payment by card 0000 wins, though the other is nearer.
    auto on_a = match_charges ({charge (2500, 4, "card-a")}, payments, cards, {})[0];
    ASSERT_TRUE (on_a);
    EXPECT_EQ (on_a->payment, 1u);
    EXPECT_FALSE (on_a->tied);

    // With the cards unknown, the nearest date wins.
    auto unknown = match_charges ({charge (2500, 4, "card-a")}, payments, {}, {})[0];
    ASSERT_TRUE (unknown);
    EXPECT_EQ (unknown->payment, 0u);

    // Two payments just as good: matched, but marked.
    auto tied = match_charges ({charge (2500, 4)}, {payment (2500, 2), payment (2500, 2)}, {}, {})[0];
    ASSERT_TRUE (tied);
    EXPECT_TRUE (tied->tied);
}

TEST (OrderMatch, a_card_of_another_account_doesnt_match_and_an_unknown_one_does)
{
    CardAccounts cards {{"0000", {"card-a"}}};
    EXPECT_FALSE (match_charges ({charge (900, 2, "card-b")}, {payment (900, 1, "0000")}, cards, {})[0]);
    EXPECT_TRUE (match_charges ({charge (900, 2, "card-b")}, {payment (900, 1, "2222")}, cards, {})[0]);
    EXPECT_TRUE (match_charges ({charge (900, 2, "card-b")}, {payment (900, 1)}, cards, {})[0]);
}

TEST (OrderMatch, several_numbers_may_belong_to_one_account)
{
    // A card replaced after fraud: a new number, the same account.
    CardAccounts cards {{"0000", {"card-a"}}, {"5678", {"card-a"}}};
    EXPECT_TRUE (match_charges ({charge (900, 2, "card-a")}, {payment (900, 1, "0000")}, cards, {})[0]);
    EXPECT_TRUE (match_charges ({charge (900, 2, "card-a")}, {payment (900, 1, "5678")}, cards, {})[0]);
}

TEST (OrderMatch, charges_that_add_up_to_a_payment_share_it)
{
    std::vector<Charge> charges {charge (3000, 2), charge (1000, 3), charge (2120, 4), charge (700, 4)};
    auto matches = match_charges (charges, {payment (5120, 1)}, {}, {});
    ASSERT_TRUE (matches[0]);
    ASSERT_TRUE (matches[2]);
    EXPECT_TRUE (matches[0]->shared);
    EXPECT_TRUE (matches[2]->shared);
    EXPECT_FALSE (matches[1]);
    EXPECT_FALSE (matches[3]);

    // Three parts.
    auto three = match_charges ({charge (1000, 2), charge (2000, 3), charge (2120, 4)}, {payment (5120, 1)}, {}, {});
    EXPECT_TRUE (three[0] && three[1] && three[2]);

    // A whole payment is matched before parts are tried.
    auto whole = match_charges ({charge (3000, 2), charge (2120, 2), charge (5120, 3)}, {payment (5120, 1)}, {}, {});
    EXPECT_FALSE (whole[0]);
    EXPECT_TRUE (whole[2]);
}

TEST (OrderMatch, a_credit_matches_a_refund_weeks_later)
{
    std::vector<OpenPayment> payments {payment (4000, 1), payment (1200, 1, {}, -1)};
    auto matches = match_charges ({charge (-1200, 25, "card-a")}, payments, {}, {});
    ASSERT_TRUE (matches[0]);
    EXPECT_EQ (matches[0]->payment, 1u);
    // A credit doesn't match a payment, nor a charge a refund.
    EXPECT_FALSE (match_charges ({charge (-4000, 2)}, payments, {}, {})[0]);
    EXPECT_FALSE (match_charges ({charge (1200, 2)}, payments, {}, {})[0]);
}

TEST (OrderMatch, card_numbers)
{
    EXPECT_EQ (card_number ("Visa \xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2 1234"), "1234");
    EXPECT_EQ (card_number ("Mastercard ending in 0000"), "0000");
    EXPECT_EQ (card_number (""), "");
    EXPECT_EQ (card_number ("Amazon Gift Card"), "");
    EXPECT_TRUE (is_gift_card ("Amazon Gift Card"));
    EXPECT_FALSE (is_gift_card ("Visa 1234"));
}

// In a book

namespace
{

const std::string ORDERS =
    "order id,order url,items,to,date,total,shipping,shipping_refund,gift,tax,refund,payments,invoice\n"
    "000-0000001-0000001,https://example.com/o/1,Dog Food; Squeaky Toy; ,A. Person,2026-03-01,51.20,0,,,3.70,,"
    "\"Visa \xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2 0000: 2026-03-01: $51.20; \",\n"
    "000-0000002-0000002,https://example.com/o/2,Lamp; ,A. Person,2026-03-05,40.00,0,,,2.00,12.00,"
    "\"Amazon Gift Card: 2026-03-05: $10.00; Visa \xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2 0000: 2026-03-05: $30.00; \",\n"
    "000-0000003-0000003,https://example.com/o/3,Dog Food; ,A. Person,2026-04-01,30.00,0,,,,,"
    "\"Visa \xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2 5678: 2026-04-01: $30.00; \",\n";

const std::vector<std::string> AMAZON {"amazon", "amzn"};

class OrderLinks : public testing::Test
{
protected:
    OrderLinks () : m_book {qof_book_new ()}
    {
        m_usd = gnc_commodity_table_lookup (gnc_commodity_table_get_table (m_book), GNC_COMMODITY_NS_CURRENCY, "USD");
        m_card = account ("Maple Card", ACCT_TYPE_CREDIT);
        m_pets = account ("Pets", ACCT_TYPE_EXPENSE);
        m_home = account ("Household", ACCT_TYPE_EXPENSE);
        m_imbalance = account ("Imbalance-USD", ACCT_TYPE_BANK);
        import_orders (m_book, read_order_text (ORDERS), m_usd);
    }
    ~OrderLinks () override { qof_book_destroy (m_book); }

    Account* account (const char* name, GNCAccountType type)
    {
        auto account = xaccMallocAccount (m_book);
        xaccAccountBeginEdit (account);
        xaccAccountSetName (account, name);
        xaccAccountSetType (account, type);
        xaccAccountSetCommodity (account, m_usd);
        gnc_account_append_child (gnc_book_get_root_account (m_book), account);
        xaccAccountCommitEdit (account);
        return account;
    }

    /** A charge to the card (a credit from the seller if negative), with its category. */
    Transaction* charge (const char* description, Cents amount, time64 date, Account* category)
    {
        auto trans = xaccMallocTransaction (m_book);
        xaccTransBeginEdit (trans);
        xaccTransSetCurrency (trans, m_usd);
        xaccTransSetDatePostedSecsNormalized (trans, date);
        xaccTransSetDescription (trans, description);
        auto add = [&](Account* account, Cents cents) {
            auto split = xaccMallocSplit (m_book);
            xaccSplitSetParent (split, trans);
            xaccSplitSetAccount (split, account);
            xaccSplitSetValue (split, gnc_numeric_create (cents, 100));
            xaccSplitSetAmount (split, gnc_numeric_create (cents, 100));
        };
        add (m_card, -amount);
        add (category, amount);
        xaccTransCommitEdit (trans);
        return trans;
    }

    GncOrder* order (const std::string& id) { return find_order (m_book, find_vendor (m_book, "Amazon"), id); }
    int link () { return link_existing (m_book, "Amazon", AMAZON, {}); }

    std::vector<Account*> accounts_of (GncOrder* order)
    {
        std::vector<Account*> result;
        for (auto node = gncOrderGetEntries (order); node; node = node->next)
            result.push_back (gncEntryGetBillAccount (GNC_ENTRY (node->data)));
        return result;
    }
    const OpenPayment* open_payment (const OrderIndex& index, GncOrder* order, int number)
    {
        for (auto& p : index.payments ())
            if (p.order == order && p.index == number)
                return &p;
        return nullptr;
    }
    static std::string guid (const Account* account)
    {
        char text[GUID_ENCODING_LENGTH + 1];
        guid_to_string_buff (xaccAccountGetGUID (account), text);
        return text;
    }

    QofBook* m_book;
    gnc_commodity* m_usd;
    Account* m_card;
    Account* m_pets;
    Account* m_home;
    Account* m_imbalance;
};

} // namespace

TEST_F (OrderLinks, charges_in_the_book_are_linked_both_ways_and_teach_the_items_accounts)
{
    auto trans = charge ("AMZN Mktp US*AB12CD", 5120, day (3), m_pets);
    charge ("Corner Market", 3000, day (6), m_home); // the same amount as a payment, but not Amazon's
    EXPECT_EQ (link (), 1);

    auto first = order ("000-0000001-0000001");
    EXPECT_EQ (linked_order (trans), first);
    auto pays = qof_instance_get_path_kvp<int64_t> (QOF_INSTANCE (trans), {"gnucash-shunk-ext", "order", "payment"});
    ASSERT_TRUE (pays);
    EXPECT_EQ (*pays, 0);
    char text[GUID_ENCODING_LENGTH + 1];
    guid_to_string_buff (xaccTransGetGUID (trans), text);
    EXPECT_TRUE (qof_instance_get_path_kvp<int64_t> (QOF_INSTANCE (first), {"gnucash-shunk-ext", "paid-by", text}));
    EXPECT_EQ (accounts_of (first), (std::vector<Account*> {m_pets, m_pets}));

    // Linking again changes nothing.
    EXPECT_EQ (link (), 0);
}

TEST_F (OrderLinks, a_linked_payment_is_no_longer_open_and_its_card_is_learned)
{
    charge ("AMAZON.COM*XY12", 5120, day (2), m_pets);
    link ();
    OrderIndex index {m_book, "Amazon"};
    EXPECT_FALSE (open_payment (index, order ("000-0000001-0000001"), 0));
    // The gift card isn't a payment a charge can match; the card is.
    EXPECT_FALSE (open_payment (index, order ("000-0000002-0000002"), 0));
    EXPECT_TRUE (open_payment (index, order ("000-0000002-0000002"), 1));
    ASSERT_TRUE (index.cards ().contains ("0000"));
    EXPECT_TRUE (index.cards ().at ("0000").contains (guid (m_card)));
}

TEST_F (OrderLinks, an_uncategorized_charge_is_linked_but_teaches_nothing)
{
    charge ("AMZN Mktp US", 5120, day (2), m_imbalance);
    EXPECT_EQ (link (), 1);
    EXPECT_EQ (accounts_of (order ("000-0000001-0000001")), (std::vector<Account*> {nullptr, nullptr}));
}

TEST_F (OrderLinks, an_order_suggests_its_items_account)
{
    charge ("AMZN Mktp US", 5120, day (2), m_pets);
    link ();
    OrderIndex index {m_book, "Amazon"};

    OpenPayment paid;
    paid.order = order ("000-0000001-0000001");
    auto own = index.suggest (paid);
    ASSERT_TRUE (own);
    EXPECT_EQ (own->account, m_pets);
    EXPECT_DOUBLE_EQ (own->certainty, 1.0);
    EXPECT_FALSE (own->mixed);
    EXPECT_NE (own->reason.find ("000-0000001-0000001"), std::string::npos);

    // An order of the same item, without accounts yet, learns from the first.
    auto learned = index.suggest (*open_payment (index, order ("000-0000003-0000003"), 0));
    ASSERT_TRUE (learned);
    EXPECT_EQ (learned->account, m_pets);
    EXPECT_LT (learned->certainty, 1.0);
    EXPECT_GT (learned->certainty, 0.9);

    // An order with nothing to learn from suggests nothing.
    EXPECT_FALSE (index.suggest (*open_payment (index, order ("000-0000002-0000002"), 1)));
}

TEST_F (OrderLinks, an_item_rule_comes_before_what_was_learned)
{
    charge ("AMZN Mktp US", 5120, day (2), m_pets);
    link ();
    OrderIndex index {m_book, "Amazon"};
    index.set_item_rules ({{"Dog Food", "dogfood", "Household"}, {"Food", "food", "Pets"},
                           {"Cat Toy", "cattoy", "Expenses:Nothing"}});

    // The longest rule found wins, and the rule's words appear in the reason.
    auto ruled = index.suggest (*open_payment (index, order ("000-0000003-0000003"), 0));
    ASSERT_TRUE (ruled);
    EXPECT_EQ (ruled->account, m_home);
    EXPECT_DOUBLE_EQ (ruled->certainty, 1.0);
    EXPECT_NE (ruled->reason.find ("Dog Food"), std::string::npos) << ruled->reason;

    // An item that already has its account keeps it.
    OpenPayment paid;
    paid.order = order ("000-0000001-0000001");
    EXPECT_EQ (index.suggest (paid)->account, m_pets);

    // Rules that apply to none of an item's words change nothing.
    index.set_item_rules ({{"Cat Toy", "cattoy", "Household"}});
    EXPECT_EQ (index.suggest (*open_payment (index, order ("000-0000003-0000003"), 0))->account, m_pets);

    std::vector<gnc::categorize::Rule> rules {{"Food", "food", "Pets"}, {"Dog Food", "dogfood", "Household"}};
    EXPECT_EQ (item_rule (rules, "Example Dog Food, 5 kg")->account, "Household");
    EXPECT_FALSE (item_rule (rules, "Dogfoodbowl"));
    EXPECT_EQ (item_names (order ("000-0000001-0000001")), (std::vector<std::string> {"Dog Food", "Squeaky Toy"}));
}

TEST_F (OrderLinks, importing_and_linking_say_they_are_still_going)
{
    int ticks = 0;
    auto tick = [&ticks] { ++ticks; };
    import_orders (m_book, read_order_text (ORDERS), m_usd, tick);
    EXPECT_EQ (ticks, static_cast<int> (read_order_text (ORDERS).orders.size ()));
    charge ("AMZN Mktp US", 5120, day (2), m_pets);
    ticks = 0;
    EXPECT_EQ (link_existing (m_book, "Amazon", AMAZON, {}, tick), 1);
    EXPECT_GT (ticks, 0);
}

TEST_F (OrderLinks, an_item_learns_from_amazons_category_and_its_parents)
{
    auto set_category = [](GncOrder* order, const char* category) {
        for (auto node = gncOrderGetEntries (order); node; node = node->next)
            qof_instance_set_path_kvp<const char*> (QOF_INSTANCE (node->data), g_strdup (category),
                                                    {"gnucash-shunk-ext", "item", "category"});
    };
    set_category (order ("000-0000001-0000001"), "Pet Supplies\xE2\x80\xBA" "Dogs\xE2\x80\xBA" "Food");
    charge ("AMZN Mktp US", 5120, day (2), m_pets);
    link ();

    auto second = order ("000-0000002-0000002");
    // The same category, written with spaces around the separator.
    set_category (second, "Pet Supplies \xE2\x80\xBA Dogs \xE2\x80\xBA Food");
    OrderIndex same {m_book, "Amazon"};
    auto exact = same.suggest (*open_payment (same, second, 1));
    ASSERT_TRUE (exact);
    EXPECT_EQ (exact->account, m_pets);
    EXPECT_DOUBLE_EQ (exact->certainty, 0.85);

    // Only a parent category in common: less sure.
    set_category (second, "Pet Supplies\xE2\x80\xBA" "Cats");
    OrderIndex parent {m_book, "Amazon"};
    auto guess = parent.suggest (*open_payment (parent, second, 1));
    ASSERT_TRUE (guess);
    EXPECT_EQ (guess->account, m_pets);
    EXPECT_DOUBLE_EQ (guess->certainty, 0.6);
}

TEST_F (OrderLinks, an_orders_details_are_all_it_keeps)
{
    auto trans = charge ("AMZN Mktp US", 3000, day (7), m_home);
    link ();
    auto d = order_details (order ("000-0000002-0000002"));
    EXPECT_EQ (d.seller, "Amazon");
    EXPECT_EQ (d.id, "000-0000002-0000002");
    EXPECT_EQ (d.url, "https://example.com/o/2");
    EXPECT_EQ (d.total, 4000);
    EXPECT_EQ (d.tax, 200);
    EXPECT_EQ (d.refund, 1200);
    EXPECT_TRUE (d.from_orders_table);
    EXPECT_FALSE (d.from_items_table);
    ASSERT_EQ (d.payments.size (), 2u);
    ASSERT_EQ (d.items.size (), 1u);
    EXPECT_EQ (d.items[0].name, "Lamp");
    EXPECT_EQ (d.items[0].account, m_home);
    ASSERT_EQ (d.charges.size (), 1u);
    EXPECT_EQ (d.charges[0].trans, trans);
    EXPECT_EQ (d.charges[0].payment, 1);
    EXPECT_EQ (d.charges[0].amount, 3000);
    ASSERT_TRUE (d.charges[0].split);
    EXPECT_EQ (xaccSplitGetAccount (d.charges[0].split), m_card);
}

TEST_F (OrderLinks, imported_orders_are_listed_newest_first)
{
    auto orders = imported_orders (m_book);
    ASSERT_EQ (orders.size (), 3u);
    EXPECT_STREQ (gncOrderGetID (orders[0]), "000-0000003-0000003");
    EXPECT_STREQ (gncOrderGetID (orders[2]), "000-0000001-0000001");
}

TEST_F (OrderLinks, a_deleted_charge_is_no_longer_linked)
{
    auto trans = charge ("AMZN Mktp US", 5120, day (2), m_pets);
    link ();
    auto first = order ("000-0000001-0000001");
    ASSERT_EQ (linked_charges (first).size (), 1u);
    xaccTransBeginEdit (trans);
    xaccTransDestroy (trans);
    xaccTransCommitEdit (trans);
    EXPECT_TRUE (linked_charges (first).empty ());
    // Its payment is open again.
    OrderIndex index {m_book, "Amazon"};
    EXPECT_TRUE (open_payment (index, first, 0));
}

TEST_F (OrderLinks, a_mixed_order_suggests_the_largest_share_as_doubtful)
{
    auto first = order ("000-0000001-0000001");
    auto node = gncOrderGetEntries (first);
    ASSERT_TRUE (node && node->next);
    auto give = [](GncEntry* entry, Account* account) {
        gncEntryBeginEdit (entry);
        gncEntrySetBillAccount (entry, account);
        gncEntryCommitEdit (entry);
    };
    give (GNC_ENTRY (node->data), m_pets);
    give (GNC_ENTRY (node->next->data), m_home);

    OrderIndex index {m_book, "Amazon"};
    auto mixed = index.suggest (*open_payment (index, first, 0));
    ASSERT_TRUE (mixed);
    EXPECT_TRUE (mixed->mixed);
    EXPECT_DOUBLE_EQ (mixed->certainty, 0.5);
}

TEST_F (OrderLinks, a_credit_is_linked_to_the_refund_and_suggests_the_purchases_account)
{
    auto second = order ("000-0000002-0000002");
    charge ("AMZN Mktp US", 3000, day (7), m_home);
    EXPECT_EQ (link (), 1);

    OrderIndex index {m_book, "Amazon"};
    auto refund = open_payment (index, second, -1);
    ASSERT_TRUE (refund);
    EXPECT_EQ (refund->amount, 1200);
    auto suggestion = index.suggest (*refund);
    ASSERT_TRUE (suggestion);
    EXPECT_EQ (suggestion->account, m_home);

    auto credit = charge ("AMZN Mktp US refund", -1200, day (2, 4), m_home);
    EXPECT_EQ (link (), 1);
    EXPECT_EQ (linked_order (credit), second);
    OrderIndex after {m_book, "Amazon"};
    EXPECT_FALSE (open_payment (after, second, -1));
}

namespace
{

/** The category of a charge in the book: its largest split in an income or expense account. */
Account*
category (const Transaction* trans)
{
    Account* best = nullptr;
    gnc_numeric largest = gnc_numeric_zero ();
    for (auto node = xaccTransGetSplitList (trans); node; node = node->next)
    {
        auto split = static_cast<Split*> (node->data);
        auto account = xaccSplitGetAccount (split);
        auto type = account ? xaccAccountGetType (account) : ACCT_TYPE_NONE;
        if (type != ACCT_TYPE_EXPENSE && type != ACCT_TYPE_INCOME)
            continue;
        auto value = gnc_numeric_abs (xaccSplitGetValue (split));
        if (!best || gnc_numeric_compare (value, largest) > 0)
            best = account, largest = value;
    }
    return best;
}

} // namespace

/** Measures matching and suggesting on a copy of a real book and real order files, printing only
 *  counts: GNC_ORDER_TEST_BOOK names the book (XML), GNC_ORDER_TEST_FILES the order files,
 *  separated by ";". The book isn't saved. Charges are taken in date order, and each is suggested
 *  an account before its own is recorded, as an import would. */
TEST (OrderMeasure, real_book_if_given)
{
    auto book_file = g_getenv ("GNC_ORDER_TEST_BOOK");
    auto files = g_getenv ("GNC_ORDER_TEST_FILES");
    if (!book_file || !files)
        GTEST_SKIP () << "GNC_ORDER_TEST_BOOK and GNC_ORDER_TEST_FILES not set";
    auto session = qof_session_new (qof_book_new ());
    qof_session_begin (session, (std::string {"xml://"} + book_file).c_str (), SESSION_READ_ONLY);
    ASSERT_EQ (qof_session_get_error (session), ERR_BACKEND_NO_ERR) << qof_session_get_error_message (session);
    qof_session_load (session, nullptr);
    auto book = qof_session_get_book (session);
    auto usd = gnc_commodity_table_lookup (gnc_commodity_table_get_table (book), GNC_COMMODITY_NS_CURRENCY, "USD");
    auto names = g_strsplit (files, ";", -1);
    for (auto name = names; *name; ++name)
        import_orders (book, read_order_file (*name), usd);
    g_strfreev (names);

    OrderIndex index {book, "Amazon"};
    ASSERT_FALSE (index.payments ().empty ());
    auto first = index.payments ().front ().date, last = first;
    for (auto& p : index.payments ())
        first = std::min (first, p.date), last = std::max (last, p.date);
    MatchOptions options;
    last += options.refund_days * 24 * 60 * 60;

    struct Found { time64 first, last; std::vector<std::pair<Transaction*, Charge>> list; } found {first, last, {}};
    qof_collection_foreach (qof_book_get_collection (book, GNC_ID_TRANS),
                            [](QofInstance* inst, gpointer data) {
                                auto f = static_cast<Found*> (data);
                                auto trans = GNC_TRANSACTION (inst);
                                auto date = xaccTransGetDate (trans);
                                if (date < f->first || date > f->last)
                                    return;
                                for (auto node = xaccTransGetSplitList (trans); node; node = node->next)
                                {
                                    auto split = static_cast<Split*> (node->data);
                                    auto charge = charge_of (split);
                                    if (charge && is_sellers (split, AMAZON))
                                    {
                                        f->list.emplace_back (trans, *charge);
                                        return;
                                    }
                                }
                            },
                            &found);
    std::stable_sort (found.list.begin (), found.list.end (),
                      [](auto& a, auto& b) { return a.second.date < b.second.date; });
    std::vector<Charge> charges;
    for (auto& [trans, charge] : found.list)
        charges.push_back (charge);
    auto matches = match_charges (charges, index.payments (), index.cards (), options);

    int purchases = 0, credits = 0, matched = 0, shared = 0, tied = 0, refunds = 0;
    int suggested = 0, right = 0, sure = 0, sure_right = 0, categorized = 0;
    std::map<Account*, int> accounts;
    // The local categorizer's answer, from the transactions before each charge, to compare with;
    // and both, the order's when it is at least this sure, else the local one.
    namespace cat = gnc::categorize;
    cat::AccountNames account_names {cat::account_names (book), cat::account_separator ()};
    cat::Settings settings;
    if (auto file = g_getenv ("GNC_ORDER_TEST_SETTINGS"))
        settings = cat::load_settings (file, account_names).settings;
    cat::RememberedEntries remembered;
    const double levels[] {0.0, 0.5, 0.6, 0.7, 0.8};
    int local_right = 0, local_suggested = 0, both_right[5] {};
    // By certainty, from 0.9 up, 0.7, 0.5 and below: how many, and how many right.
    int bucket_count[4] {}, bucket_right[4] {};
    for (std::size_t i = 0; i < charges.size (); ++i)
    {
        (charges[i].amount > 0 ? purchases : credits)++;
        if (!matches[i])
            continue;
        ++matched;
        shared += matches[i]->shared;
        tied += matches[i]->tied;
        auto& payment = index.payments ()[matches[i]->payment];
        refunds += payment.index < 0;
        auto trans = found.list[i].first;
        auto actual = category (trans);
        if (actual)
        {
            ++categorized;
            ++accounts[actual];
            OrderIndex now {book, "Amazon"};
            Account* local_account = nullptr;
            {
                Split* card_split = nullptr;
                for (auto node = xaccTransGetSplitList (trans); node && !card_split; node = node->next)
                    if (charge_of (static_cast<Split*> (node->data)))
                        card_split = static_cast<Split*> (node->data);
                auto into = xaccSplitGetAccount (card_split);
                cat::LocalOptions local_options;
                auto into_name = gnc_account_get_full_name (into);
                local_options.importing_into = into_name;
                g_free (into_name);
                cat::LocalCategorizer local {settings, account_names,
                                             cat::past_transactions (book, into, charges[i].date), remembered,
                                             local_options};
                if (auto answer = local.suggest_one (cat::entry_of (card_split)))
                    local_account = gnc_account_lookup_by_full_name (gnc_book_get_root_account (book),
                                                                     answer->account.c_str ());
                local_suggested += local_account != nullptr;
                local_right += local_account == actual;
            }
            auto order_suggestion = now.suggest (payment);
            for (int l = 0; l < 5; ++l)
            {
                auto pick = order_suggestion && order_suggestion->certainty >= levels[l] ? order_suggestion->account
                                                                                         : local_account;
                both_right[l] += pick == actual;
            }
            if (auto suggestion = order_suggestion)
            {
                ++suggested;
                right += suggestion->account == actual;
                auto c = suggestion->certainty;
                auto b = c >= 0.9 ? 0 : c >= 0.7 ? 1 : c >= 0.5 ? 2 : 3;
                ++bucket_count[b];
                bucket_right[b] += suggestion->account == actual;
                if (suggestion->certainty >= 0.9 && !suggestion->mixed && !matches[i]->tied
                    && !matches[i]->shared)
                {
                    ++sure;
                    sure_right += suggestion->account == actual;
                }
            }
        }
        link_charge (trans, charges[i], payment);
        if (actual && payment.index >= 0)
            record_account (payment.order, actual);
    }
    int most = 0;
    for (auto& [account, count] : accounts)
        most = std::max (most, count);
    std::cout << "Amazon charges in the orders' dates: " << purchases << " charges, " << credits << " credits\n"
              << "matched: " << matched << " (shared " << shared << ", tied " << tied << ", refunds " << refunds << ")\n"
              << "matched with a category in the book: " << categorized << ", in " << accounts.size ()
              << " accounts; the most common has " << most << "\n"
              << "suggested: " << suggested << ", right " << right << "\n"
              << "suggested as sure: " << sure << ", right " << sure_right << "\n"
              << "suggested by certainty (0.9+, 0.7+, 0.5+, less): ";
    for (int b = 0; b < 4; ++b)
        std::cout << bucket_right[b] << "/" << bucket_count[b] << " ";
    std::cout << "right\n"
              << "local categorizer: suggested " << local_suggested << ", right " << local_right << "\n"
              << "order if at least (0, 0.5, 0.6, 0.7, 0.8), else local: right ";
    for (int l = 0; l < 5; ++l)
        std::cout << both_right[l] << " ";
    std::cout << "\n";
    qof_session_end (session);
    qof_session_destroy (session);
}

/** The engine, with its back ends, must be ready before any book is made. */
class Engine : public testing::Environment
{
    void SetUp () override
    {
        auto folder = g_dir_make_tmp ("gnc-order-match-home-XXXXXX", nullptr);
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

static auto engine = testing::AddGlobalTestEnvironment (new Engine);
