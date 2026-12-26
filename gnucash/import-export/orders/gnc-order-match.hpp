/********************************************************************\
 * gnc-order-match.hpp -- Matching card charges to imported orders. *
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

/** @file gnc-order-match.hpp
 *  A card charge from a seller is matched to a payment of one of its imported orders: the same
 *  amount, from a few days before the charge to the same day. When two payments fit, the one on
 *  the same card wins, then the nearest date. Several charges may pay one payment together (an
 *  order shipped in parts). A credit from the seller is matched to an order's refund.
 *
 *  Which accounts a card number belongs to is learned from the charges already linked; a number
 *  may belong to several accounts, and an account to several numbers. A payment whose number is
 *  unknown may match a charge on any account; one whose number is known only for other accounts
 *  doesn't.
 *
 *  A matched charge and its order are linked both ways, in slots under "gnucash-shunk-ext":
 *
 *  - on the transaction, "order/pays" (the order's GUID), "order/payment" (which payment, counted
 *    from 0 in the order's payments; -1 for its refund) and "order/amount" (the charge, positive);
 *  - on the order, "paid-by/<the transaction's GUID>": which payment it paid, as above.
 *
 *  The order then suggests the charge's account: the accounts of its items, or, where they have
 *  none yet, the accounts that items of the same ASIN, name or Amazon category went to. When the
 *  user accepts a linked charge, its account is recorded on the order's items that have none. */

#ifndef GNC_ORDER_MATCH_HPP
#define GNC_ORDER_MATCH_HPP

#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "gnc-order-files.hpp"
#include "gnc-categorize-settings.hpp"

#include <Account.h>
#include <Split.h>
#include <Transaction.h>
#include <gncOrder.h>
#include <qofbook.h>

namespace gnc::orders
{

/** A payment, or refund, of an order that charges can still be matched to. */
struct OpenPayment
{
    GncOrder* order = nullptr;
    /** Which of the order's payments, from 0; -1 for its refund. */
    int index = 0;
    /** What is still to be matched: the payment less the charges already linked to it. */
    Cents amount = 0;
    time64 date = 0;
    /** The card's number as the order gives it, such as "1234"; empty if not given. */
    std::string card;
};

/** A transaction's charge, from the account that paid. */
struct Charge
{
    /** Paid to the seller; negative for a credit from it. */
    Cents amount = 0;
    time64 date = 0;
    /** Which account paid: its GUID as text. */
    std::string account;
};

struct MatchOptions
{
    /** A charge is matched to a payment from this many days before it to the same day. */
    int days = 5;
    /** A credit is matched to a refund up to this many days after the order. */
    int refund_days = 120;
};

/** For each card number, the accounts it was charged to. */
using CardAccounts = std::map<std::string, std::set<std::string>>;

struct ChargeMatch
{
    /** Index in the payments. */
    std::size_t payment = 0;
    /** One of several charges that pay the payment together. */
    bool shared = false;
    /** Another payment fitted just as well. */
    bool tied = false;
};

/** Matches the charges to the payments; each payment is matched at most once (or once by a group
 *  of charges). */
std::vector<std::optional<ChargeMatch>> match_charges (const std::vector<Charge>& charges,
                                                       const std::vector<OpenPayment>& payments,
                                                       const CardAccounts& cards,
                                                       const MatchOptions& options);

/** The number at the end of a card's name, such as "1234" from "Visa •••• 1234"; empty if none. */
std::string card_number (const std::string& card);

/** Whether a payment's card is a gift card, which no card charge pays. */
bool is_gift_card (const std::string& card);

/** The charge in this split, if it is in an account that pays (a bank, card, cash, asset or
 *  liability account). */
std::optional<Charge> charge_of (const Split* split);

/** Whether the split's description or memo has one of these words (as Settings::Seller has them). */
bool is_sellers (const Split* split, const std::vector<std::string>& words);

/** The order the transaction is linked to, or nullptr. */
GncOrder* linked_order (const Transaction* trans);

/** Links a transaction to the order payment its charge pays. */
void link_charge (Transaction* trans, const Charge& charge, const OpenPayment& payment);

/** Gives the account to the order's items that have none. */
void record_account (GncOrder* order, Account* account);

/** The rule whose words are found, as whole words, in an item's name; the longest if several are.
 *  Null if none is. */
const gnc::categorize::Rule* item_rule (const std::vector<gnc::categorize::Rule>& rules, const std::string& name);

/** The names of the order's items, in their order. */
std::vector<std::string> item_names (GncOrder* order);

struct OrderSuggestion
{
    Account* account = nullptr;
    double certainty = 0;
    /** The order's items go to several accounts; the account has the largest share. */
    bool mixed = false;
    /** Already translated. */
    std::string reason;
};

/** A seller's orders, as the matching and the suggestions need them. */
class OrderIndex
{
public:
    /** The orders of the vendor of this name; none if the book has no such vendor. */
    OrderIndex (QofBook* book, const std::string& seller);

    const std::vector<OpenPayment>& payments () const { return m_payments; }
    const CardAccounts& cards () const { return m_cards; }

    /** The account the order's items suggest for a charge that pays it, or for a refund, the
     *  account its purchase went to. */
    std::optional<OrderSuggestion> suggest (const OpenPayment& payment) const;

    /** The rules on items' names (the settings' order_items). An item with no account of its own
     *  goes to its rule's account, if one applies, before what was learned from earlier orders.
     *  Rules for accounts the book doesn't have are left out. */
    void set_item_rules (const std::vector<gnc::categorize::Rule>& rules);

private:
    struct Learned
    {
        std::map<std::string, std::map<Account*, int>> by_asin, by_name, by_category;
    };

    QofBook* m_book;
    std::string m_seller;
    std::vector<OpenPayment> m_payments;
    CardAccounts m_cards;
    Learned m_learned;
    std::vector<std::pair<gnc::categorize::Rule, Account*>> m_item_rules;

    std::optional<OrderSuggestion> suggest_refund (GncOrder* order) const;
};

/** A charge linked to an order. */
struct LinkedCharge
{
    Transaction* trans = nullptr;
    /** The split in the account that paid. */
    const Split* split = nullptr;
    /** Which payment it paid (from 0), or -1 for the refund. */
    int payment = 0;
    /** Paid; negative for a credit. */
    Cents amount = 0;
};

/** The charges linked to the order, by date. */
std::vector<LinkedCharge> linked_charges (GncOrder* order);

/** An item of an order, as kept. */
struct ItemDetails
{
    std::string name;
    std::int64_t quantity = 1;
    std::optional<Cents> unit_price;
    std::optional<Cents> total_price;
    std::string category;
    std::string url;
    std::string asin;
    bool subscribe = false;
    Account* account = nullptr;
};

/** Everything kept about an imported order. */
struct OrderDetails
{
    GncOrder* order = nullptr;
    std::string seller;
    std::string id;
    std::string url;
    time64 date = 0;
    std::optional<Cents> total, shipping, shipping_refund, gift, tax, refund;
    std::vector<Payment> payments;
    std::vector<ItemDetails> items;
    std::vector<LinkedCharge> charges;
    /** Which tables it was imported from. */
    bool from_orders_table = false;
    bool from_items_table = false;
};

OrderDetails order_details (GncOrder* order);

/** The book's imported orders (vendor orders imported from an order file), newest first. */
std::vector<GncOrder*> imported_orders (QofBook* book);

/** Links the seller's orders to matching charges already in the book that aren't linked yet, and
 *  records each linked charge's category on its order's items. Returns how many were linked. If
 *  given, tick is called now and then, so that a window can show that it is still going. */
int link_existing (QofBook* book, const std::string& seller, const std::vector<std::string>& words,
                   const MatchOptions& options, const std::function<void ()>& tick = {});

} // namespace gnc::orders

#endif // GNC_ORDER_MATCH_HPP
