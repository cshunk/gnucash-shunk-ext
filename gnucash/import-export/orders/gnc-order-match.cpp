/********************************************************************\
 * gnc-order-match.cpp -- Matching card charges to imported orders. *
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

#include "gnc-order-match.hpp"
#include "gnc-order-book.hpp"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdlib>
#include <tuple>

#include <glib.h>
#include <glib/gi18n.h>

#include <gncEntry.h>
#include <gncOwner.h>
#include <gncVendor.h>
#include <qofinstance-p.h>

#include "gnc-categorize-book.hpp"
#include "gnc-categorize-text.hpp"

namespace cat = gnc::categorize;

namespace gnc::orders
{

namespace
{

const std::string ROOT {"gnucash-shunk-ext"};
const Path PAYS {ROOT, "order", "pays"};
const Path PAYMENT {ROOT, "order", "payment"};
const Path AMOUNT {ROOT, "order", "amount"};

Path
order_path (const char* key)
{
    return {ROOT, "order", key};
}

Path
item_path (const char* key)
{
    return {ROOT, "item", key};
}

Path
paid_by_path (const GncGUID* trans)
{
    char text[GUID_ENCODING_LENGTH + 1];
    guid_to_string_buff (trans, text);
    return {ROOT, "paid-by", text};
}

std::string
text_of (QofInstance* inst, const Path& path)
{
    auto value = qof_instance_get_path_kvp<const char*> (inst, path);
    return value && *value ? *value : "";
}

Cents
cents (gnc_numeric value)
{
    return gnc_numeric_num (gnc_numeric_convert (value, 100, GNC_HOW_RND_ROUND));
}

std::optional<Cents>
amount_of (QofInstance* inst, const Path& path)
{
    auto value = qof_instance_get_path_kvp<gnc_numeric> (inst, path);
    return value ? std::optional<Cents> {cents (*value)} : std::nullopt;
}

std::string
guid_text (const GncGUID* guid)
{
    char text[GUID_ENCODING_LENGTH + 1];
    guid_to_string_buff (guid, text);
    return text;
}

/** Whole days from one date to another. */
long
days_between (time64 from, time64 to)
{
    return std::lround (static_cast<double> (to - from) / (24 * 60 * 60));
}

/** GnuCash's own accounts for what doesn't balance, which are neither a payer nor a category. */
bool
imbalance (const Account* account)
{
    std::string name = xaccAccountGetName (account) ? xaccAccountGetName (account) : "";
    auto starts = [&name](const std::string& prefix) { return name.rfind (prefix + "-", 0) == 0; };
    return starts ("Imbalance") || starts ("Orphan") || starts (_("Imbalance")) || starts (_("Orphan"));
}

bool
pays (const Account* account)
{
    if (imbalance (account))
        return false;
    switch (xaccAccountGetType (account))
    {
    case ACCT_TYPE_BANK:
    case ACCT_TYPE_CASH:
    case ACCT_TYPE_CREDIT:
    case ACCT_TYPE_ASSET:
    case ACCT_TYPE_LIABILITY:
        return true;
    default:
        return false;
    }
}

std::vector<GncEntry*>
entries_of (GncOrder* order)
{
    std::vector<GncEntry*> result;
    for (auto node = gncOrderGetEntries (order); node; node = node->next)
        result.push_back (GNC_ENTRY (node->data));
    return result;
}

/** The transaction's charge: its split in an account that pays, of this amount if there is one. */
const Split*
charge_split (const Transaction* trans, std::optional<Cents> amount = std::nullopt)
{
    const Split* first = nullptr;
    for (auto node = xaccTransGetSplitList (trans); node; node = node->next)
    {
        auto split = static_cast<const Split*> (node->data);
        auto charge = charge_of (split);
        if (!charge)
            continue;
        if (!amount || std::abs (charge->amount) == *amount)
            return split;
        if (!first)
            first = split;
    }
    return first;
}

/** The category of a charge: the transaction's largest split in an account that doesn't pay. */
Account*
category_of (const Transaction* trans)
{
    Account* best = nullptr;
    gnc_numeric largest = gnc_numeric_zero ();
    for (auto node = xaccTransGetSplitList (trans); node; node = node->next)
    {
        auto split = static_cast<const Split*> (node->data);
        auto account = xaccSplitGetAccount (split);
        if (!account || pays (account) || imbalance (account))
            continue;
        auto value = gnc_numeric_abs (xaccSplitGetValue (split));
        if (!best || gnc_numeric_compare (value, largest) > 0)
            best = account, largest = value;
    }
    return best;
}

/** What each transaction linked to the order paid: (transaction, payment index). */
std::vector<std::pair<Transaction*, int>>
linked_to (QofBook* book, GncOrder* order)
{
    struct Found { QofBook* book; GncOrder* order; std::vector<std::pair<Transaction*, int>> list; } found {book, order, {}};
    qof_instance_foreach_slot (QOF_INSTANCE (order), ROOT.c_str (), "paid-by",
                               [](const char* key, const GValue* value, void* data) {
                                   auto f = static_cast<Found*> (data);
                                   GncGUID guid;
                                   if (!key || !string_to_guid (key, &guid) || !G_VALUE_HOLDS_INT64 (value))
                                       return;
                                   // A transaction deleted since is left out.
                                   auto trans = xaccTransLookup (&guid, f->book);
                                   if (trans && linked_order (trans) == f->order)
                                       f->list.emplace_back (trans, static_cast<int> (g_value_get_int64 (value)));
                               },
                               &found);
    return found.list;
}

std::string
leaf_name (const Account* account)
{
    auto name = xaccAccountGetName (account);
    return name ? name : "";
}

std::string
shortened (const std::string& text, std::size_t most = 40)
{
    if (g_utf8_strlen (text.c_str (), -1) <= static_cast<glong> (most))
        return text;
    auto end = g_utf8_offset_to_pointer (text.c_str (), most - 1);
    return std::string (text.c_str (), static_cast<std::size_t> (end - text.c_str ())) + "…";
}

std::string
format (const char* fmt, ...) G_GNUC_PRINTF (1, 2);

std::string
format (const char* fmt, ...)
{
    va_list args;
    va_start (args, fmt);
    auto text = g_strdup_vprintf (fmt, args);
    va_end (args);
    std::string result {text};
    g_free (text);
    return result;
}

/** The category path and its shorter parents, longest first, with its levels joined by "›" without
 *  spaces: "A › B › C" (or "A›B›C") gives "A›B›C", "A›B" and "A". */
std::vector<std::string>
category_levels (const std::string& category)
{
    const std::string separator {"\u203a"};
    std::vector<std::string> levels;
    std::string::size_type start = 0;
    while (true)
    {
        auto end = category.find (separator, start);
        auto part = category.substr (start, end == std::string::npos ? std::string::npos : end - start);
        auto first = part.find_first_not_of (" \t");
        auto last = part.find_last_not_of (" \t");
        if (first != std::string::npos)
            levels.push_back (part.substr (first, last - first + 1));
        if (end == std::string::npos)
            break;
        start = end + separator.size ();
    }
    std::vector<std::string> result;
    for (auto n = levels.size (); n > 0; --n)
    {
        std::string path;
        for (std::size_t i = 0; i < n; ++i)
            path += (i ? separator : "") + levels[i];
        result.push_back (path);
    }
    return result;
}

/** The most common account, and its share of the count. */
std::optional<std::pair<Account*, double>>
most_common (const std::map<Account*, int>& counts)
{
    Account* best = nullptr;
    int best_count = 0, total = 0;
    for (auto& [account, count] : counts)
    {
        total += count;
        if (count > best_count)
            best = account, best_count = count;
    }
    if (!best)
        return std::nullopt;
    return std::make_pair (best, static_cast<double> (best_count) / total);
}

} // namespace

std::vector<std::optional<ChargeMatch>>
match_charges (const std::vector<Charge>& charges, const std::vector<OpenPayment>& payments,
               const CardAccounts& cards, const MatchOptions& options)
{
    std::vector<std::optional<ChargeMatch>> result (charges.size ());
    std::vector<bool> used (payments.size (), false);

    // 0: the payment's card is known for the charge's account; 1: the card is unknown; 2: it is
    // known only for other accounts, so it can't be this charge.
    auto fit = [&cards](const OpenPayment& payment, const Charge& charge) {
        if (payment.card.empty ())
            return 1;
        auto it = cards.find (payment.card);
        if (it == cards.end ())
            return 1;
        return it->second.contains (charge.account) ? 0 : 2;
    };
    auto in_window = [&options](const OpenPayment& payment, const Charge& charge, long& days) {
        days = days_between (payment.date, charge.date);
        auto most = payment.index < 0 ? options.refund_days : options.days;
        return days >= 0 && days <= most;
    };

    // One charge for one payment.
    struct Candidate { int fit; long days; std::size_t charge, payment; };
    std::vector<Candidate> candidates;
    for (std::size_t c = 0; c < charges.size (); ++c)
    {
        auto& charge = charges[c];
        if (charge.amount == 0)
            continue;
        for (std::size_t p = 0; p < payments.size (); ++p)
        {
            auto& payment = payments[p];
            auto refund = payment.index < 0;
            if (refund != (charge.amount < 0) || std::abs (charge.amount) != payment.amount)
                continue;
            long days;
            auto f = fit (payment, charge);
            if (f < 2 && in_window (payment, charge, days))
                candidates.push_back ({f, days, c, p});
        }
    }
    auto key = [](const Candidate& c) { return std::tie (c.fit, c.days); };
    std::stable_sort (candidates.begin (), candidates.end (),
                      [&key](auto& a, auto& b) { return key (a) < key (b); });
    for (auto& candidate : candidates)
    {
        if (result[candidate.charge] || used[candidate.payment])
            continue;
        auto ties = std::count_if (candidates.begin (), candidates.end (), [&](auto& other) {
            return other.charge == candidate.charge && key (other) == key (candidate);
        });
        result[candidate.charge] = ChargeMatch {candidate.payment, false, ties > 1};
        used[candidate.payment] = true;
    }

    // Two or three charges for one payment: an order shipped in parts.
    for (std::size_t p = 0; p < payments.size (); ++p)
    {
        auto& payment = payments[p];
        if (used[p] || payment.index < 0 || payment.amount <= 0)
            continue;
        struct Part { std::size_t charge; int fit; long days; };
        std::vector<Part> parts;
        for (std::size_t c = 0; c < charges.size (); ++c)
        {
            auto& charge = charges[c];
            long days;
            auto f = fit (payment, charge);
            if (!result[c] && charge.amount > 0 && charge.amount < payment.amount && f < 2
                && in_window (payment, charge, days))
                parts.push_back ({c, f, days});
        }
        // The nearest few, to keep the search small.
        std::stable_sort (parts.begin (), parts.end (), [](auto& a, auto& b) { return a.days < b.days; });
        if (parts.size () > 12)
            parts.resize (12);

        std::vector<std::size_t> best;
        std::tuple<int, long> best_key;
        auto consider = [&](std::vector<std::size_t> group) {
            Cents sum = 0;
            int fits = 0;
            long farthest = 0;
            for (auto i : group)
            {
                sum += charges[parts[i].charge].amount;
                fits += parts[i].fit;
                farthest = std::max (farthest, parts[i].days);
            }
            std::tuple<int, long> k {fits, farthest};
            if (sum == payment.amount && (best.empty () || k < best_key))
                best = group, best_key = k;
        };
        for (std::size_t a = 0; a < parts.size (); ++a)
            for (auto b = a + 1; b < parts.size (); ++b)
                consider ({a, b});
        if (best.empty ())
            for (std::size_t a = 0; a < parts.size (); ++a)
                for (auto b = a + 1; b < parts.size (); ++b)
                    for (auto c = b + 1; c < parts.size (); ++c)
                        consider ({a, b, c});
        if (best.empty ())
            continue;
        for (auto i : best)
            result[parts[i].charge] = ChargeMatch {p, true, false};
        used[p] = true;
    }
    return result;
}

std::string
card_number (const std::string& card)
{
    auto end = card.find_last_of ("0123456789");
    if (end == std::string::npos)
        return {};
    auto start = card.find_last_not_of ("0123456789", end);
    start = start == std::string::npos ? 0 : start + 1;
    return card.substr (start, end - start + 1);
}

bool
is_gift_card (const std::string& card)
{
    auto words = cat::joined (card);
    return words.find ("giftcard") != std::string::npos;
}

std::optional<Charge>
charge_of (const Split* split)
{
    auto account = xaccSplitGetAccount (split);
    if (!account || !pays (account))
        return std::nullopt;
    Charge charge;
    charge.amount = -cents (xaccSplitGetAmount (split));
    charge.date = xaccTransGetDate (xaccSplitGetParent (split));
    charge.account = guid_text (xaccAccountGetGUID (account));
    return charge;
}

bool
is_sellers (const Split* split, const std::vector<std::string>& words)
{
    auto tokens = cat::tokens (cat::entry_text (cat::entry_of (split)));
    return std::any_of (words.begin (), words.end (),
                        [&tokens](auto& word) { return cat::has_words (tokens, word); });
}

GncOrder*
linked_order (const Transaction* trans)
{
    auto inst = QOF_INSTANCE (const_cast<Transaction*> (trans));
    auto guid = qof_instance_get_path_kvp<GncGUID*> (inst, PAYS);
    if (!guid || !*guid)
        return nullptr;
    return gncOrderLookup (qof_instance_get_book (inst), *guid);
}

void
link_charge (Transaction* trans, const Charge& charge, const OpenPayment& payment)
{
    auto inst = QOF_INSTANCE (trans);
    xaccTransBeginEdit (trans);
    qof_instance_set_path_kvp<GncGUID*> (inst, guid_copy (qof_instance_get_guid (QOF_INSTANCE (payment.order))), PAYS);
    qof_instance_set_path_kvp<int64_t> (inst, payment.index, PAYMENT);
    qof_instance_set_path_kvp<gnc_numeric> (inst, gnc_numeric_create (std::abs (charge.amount), 100), AMOUNT);
    xaccTransCommitEdit (trans);

    gncOrderBeginEdit (payment.order);
    qof_instance_set_path_kvp<int64_t> (QOF_INSTANCE (payment.order), payment.index,
                                        paid_by_path (xaccTransGetGUID (trans)));
    gncOrderCommitEdit (payment.order);
}

void
record_account (GncOrder* order, Account* account)
{
    if (!order || !account)
        return;
    for (auto entry : entries_of (order))
    {
        if (gncEntryGetBillAccount (entry))
            continue;
        gncEntryBeginEdit (entry);
        gncEntrySetBillAccount (entry, account);
        gncEntryCommitEdit (entry);
    }
}

const cat::Rule*
item_rule (const std::vector<cat::Rule>& rules, const std::string& name)
{
    if (rules.empty () || name.empty ())
        return nullptr;
    auto words = cat::tokens (name);
    const cat::Rule* best = nullptr;
    for (auto& rule : rules)
        if (cat::has_words (words, rule.joined) && (!best || rule.joined.size () > best->joined.size ()))
            best = &rule;
    return best;
}

std::vector<std::string>
item_names (GncOrder* order)
{
    std::vector<std::string> names;
    for (auto entry : entries_of (order))
        if (auto name = gncEntryGetDescription (entry); name && *name)
            names.emplace_back (name);
    return names;
}

void
OrderIndex::set_item_rules (const std::vector<cat::Rule>& rules)
{
    m_item_rules.clear ();
    auto root = gnc_book_get_root_account (m_book);
    for (auto& rule : rules)
        if (auto account = gnc_account_lookup_by_full_name (root, rule.account.c_str ()))
            m_item_rules.emplace_back (rule, account);
}

OrderIndex::OrderIndex (QofBook* book, const std::string& seller) : m_book {book}, m_seller {seller}
{
    auto vendor = find_vendor (book, seller);
    if (!vendor)
        return;
    std::vector<GncOrder*> orders;
    struct Search { GncVendor* vendor; std::vector<GncOrder*>* orders; } search {vendor, &orders};
    qof_collection_foreach (qof_book_get_collection (book, GNC_ID_ORDER),
                            [](QofInstance* inst, gpointer data) {
                                auto s = static_cast<Search*> (data);
                                auto order = GNC_ORDER (inst);
                                auto owner = gncOwnerGetEndOwner (gncOrderGetOwner (order));
                                if (gncOwnerGetType (owner) == GNC_OWNER_VENDOR
                                    && gncOwnerGetVendor (owner) == s->vendor)
                                    s->orders->push_back (order);
                            },
                            &search);
    // In a fixed order, so that matching doesn't depend on how the book was loaded.
    std::sort (orders.begin (), orders.end (), [](GncOrder* a, GncOrder* b) {
        return std::make_tuple (gncOrderGetDateOpened (a), std::string {gncOrderGetID (a) ? gncOrderGetID (a) : ""})
            < std::make_tuple (gncOrderGetDateOpened (b), std::string {gncOrderGetID (b) ? gncOrderGetID (b) : ""});
    });

    for (auto order : orders)
    {
        auto inst = QOF_INSTANCE (order);
        for (auto entry : entries_of (order))
        {
            auto account = gncEntryGetBillAccount (entry);
            if (!account)
                continue;
            auto einst = QOF_INSTANCE (entry);
            if (auto asin = text_of (einst, item_path ("asin")); !asin.empty ())
                ++m_learned.by_asin[asin][account];
            if (auto name = gncEntryGetDescription (entry); name && *name)
                ++m_learned.by_name[cat::joined (name)][account];
            for (auto& level : category_levels (text_of (einst, item_path ("category"))))
                ++m_learned.by_category[level][account];
        }

        if (!qof_instance_get_path_kvp<int64_t> (inst, order_path ("orders-table")))
            continue;
        auto payments = parse_payments_text (text_of (inst, order_path ("payments")));
        std::map<int, Cents> linked;
        for (auto& [trans, index] : linked_to (book, order))
        {
            auto amount = amount_of (QOF_INSTANCE (trans), AMOUNT).value_or (0);
            linked[index] += amount;
            // What this charge says about the card's accounts.
            if (index >= 0 && index < static_cast<int> (payments.size ()))
                if (auto number = card_number (payments[index].card); !number.empty ())
                    if (auto split = charge_split (trans, amount))
                        if (auto charge = charge_of (split))
                            m_cards[number].insert (charge->account);
        }
        auto opened = gncOrderGetDateOpened (order);
        for (std::size_t i = 0; i < payments.size (); ++i)
        {
            auto& payment = payments[i];
            if (is_gift_card (payment.card))
                continue;
            OpenPayment open {order, static_cast<int> (i), payment.amount - linked[i], opened,
                              card_number (payment.card)};
            if (payment.date.size () == 10)
                open.date = gnc_dmy2time64_neutral (std::stoi (payment.date.substr (8, 2)),
                                                    std::stoi (payment.date.substr (5, 2)),
                                                    std::stoi (payment.date.substr (0, 4)));
            if (open.amount > 0)
                m_payments.push_back (open);
        }
        if (auto refund = amount_of (inst, order_path ("refund")); refund && *refund > 0)
            if (auto left = *refund - linked[-1]; left > 0)
                m_payments.push_back ({order, -1, left, opened, {}});
    }
}

std::optional<OrderSuggestion>
OrderIndex::suggest_refund (GncOrder* order) const
{
    std::map<Account*, int> accounts;
    for (auto& [trans, index] : linked_to (m_book, order))
        if (index >= 0)
            if (auto account = category_of (trans))
                ++accounts[account];
    auto best = most_common (accounts);
    if (!best)
        return std::nullopt;
    OrderSuggestion suggestion;
    suggestion.account = best->first;
    suggestion.certainty = 0.95 * best->second;
    suggestion.mixed = accounts.size () > 1;
    suggestion.reason = format (_("Refund for %s order %s, whose purchase went to %s"), m_seller.c_str (),
                                gncOrderGetID (order), leaf_name (best->first).c_str ());
    return suggestion;
}

std::optional<OrderSuggestion>
OrderIndex::suggest (const OpenPayment& payment) const
{
    if (!payment.order)
        return std::nullopt;
    if (payment.index < 0)
        if (auto refund = suggest_refund (payment.order))
            return refund;

    // Each item's account, how sure, and its weight: its price if every item has one, else 1.
    struct Guess { std::string name; Account* account; double certainty; double weight; std::string rule; };
    std::vector<Guess> guesses;
    auto all_priced = true;
    // The item rules, as Rules, and the account of each.
    std::vector<cat::Rule> rules;
    for (auto& [rule, account] : m_item_rules)
        rules.push_back (rule);
    for (auto entry : entries_of (payment.order))
    {
        auto inst = QOF_INSTANCE (entry);
        Guess guess {gncEntryGetDescription (entry) ? gncEntryGetDescription (entry) : "", nullptr, 0, 0, {}};
        if (auto total = amount_of (inst, item_path ("total-price")); total && *total > 0)
            guess.weight = *total;
        else if (auto price = gncEntryGetBillPrice (entry); !gnc_numeric_zero_p (price))
            guess.weight = cents (gnc_numeric_mul (price, gncEntryGetQuantity (entry), 100, GNC_HOW_RND_ROUND));
        else
            all_priced = false;

        if (auto account = gncEntryGetBillAccount (entry))
            guess.account = account, guess.certainty = 1;
        else if (auto rule = item_rule (rules, guess.name))
        {
            guess.account = m_item_rules[rule - rules.data ()].second;
            guess.certainty = 1;
            guess.rule = rule->text;
        }
        else
        {
            auto learned = [&guess](const std::map<std::string, std::map<Account*, int>>& table,
                                    const std::string& key, double most) {
                if (guess.account || key.empty ())
                    return;
                if (auto it = table.find (key); it != table.end ())
                    if (auto best = most_common (it->second))
                        guess.account = best->first, guess.certainty = most * best->second;
            };
            learned (m_learned.by_asin, text_of (inst, item_path ("asin")), 0.95);
            learned (m_learned.by_name, cat::joined (guess.name), 0.95);
            auto levels = category_levels (text_of (inst, item_path ("category")));
            for (std::size_t i = 0; i < levels.size (); ++i)
                learned (m_learned.by_category, levels[i], i == 0 ? 0.85 : 0.6);
        }
        guesses.push_back (guess);
    }
    if (guesses.empty ())
        return std::nullopt;
    double total_weight = 0;
    std::map<Account*, double> scores;
    std::map<Account*, std::vector<std::string>> names;
    std::map<Account*, std::string> rule_of;
    for (auto& guess : guesses)
    {
        auto weight = all_priced ? guess.weight : 1.0;
        total_weight += weight;
        if (guess.account)
        {
            scores[guess.account] += weight * guess.certainty;
            names[guess.account].push_back (guess.name);
            if (!guess.rule.empty ())
                rule_of.emplace (guess.account, guess.rule);
        }
    }
    if (scores.empty () || total_weight <= 0)
        return std::nullopt;
    auto best = std::max_element (scores.begin (), scores.end (),
                                  [](auto& a, auto& b) { return a.second < b.second; });

    OrderSuggestion suggestion;
    suggestion.account = best->first;
    suggestion.certainty = best->second / total_weight;
    suggestion.mixed = scores.size () > 1;
    std::string items;
    auto& listed = names[best->first];
    for (std::size_t i = 0; i < listed.size () && i < 2; ++i)
        items += (i ? "; " : "") + shortened (listed[i]);
    if (listed.size () > 2)
        items += format (_("; and %d more"), static_cast<int> (listed.size () - 2));
    if (suggestion.mixed)
        suggestion.reason = format (_("%s order %s, whose items go to %d accounts; most to %s: %s"),
                                    m_seller.c_str (), gncOrderGetID (payment.order),
                                    static_cast<int> (scores.size ()), leaf_name (best->first).c_str (),
                                    items.c_str ());
    else
        suggestion.reason = format (_("%s order %s: %s"), m_seller.c_str (), gncOrderGetID (payment.order),
                                    items.c_str ());
    if (auto rule = rule_of.find (best->first); rule != rule_of.end ())
        suggestion.reason += format (_(" (by the order item rule “%s”)"), rule->second.c_str ());
    return suggestion;
}

std::vector<LinkedCharge>
linked_charges (GncOrder* order)
{
    std::vector<LinkedCharge> result;
    auto book = qof_instance_get_book (QOF_INSTANCE (order));
    for (auto& [trans, index] : linked_to (book, order))
    {
        LinkedCharge charge;
        charge.trans = trans;
        charge.payment = index;
        auto amount = amount_of (QOF_INSTANCE (trans), AMOUNT).value_or (0);
        charge.split = charge_split (trans, amount);
        if (auto c = charge.split ? charge_of (charge.split) : std::nullopt)
            charge.amount = c->amount;
        result.push_back (charge);
    }
    std::stable_sort (result.begin (), result.end (), [](auto& a, auto& b) {
        return xaccTransGetDate (a.trans) < xaccTransGetDate (b.trans);
    });
    return result;
}

OrderDetails
order_details (GncOrder* order)
{
    OrderDetails d;
    d.order = order;
    auto inst = QOF_INSTANCE (order);
    auto owner = gncOwnerGetEndOwner (gncOrderGetOwner (order));
    if (gncOwnerGetType (owner) == GNC_OWNER_VENDOR && gncVendorGetName (gncOwnerGetVendor (owner)))
        d.seller = gncVendorGetName (gncOwnerGetVendor (owner));
    d.id = gncOrderGetID (order) ? gncOrderGetID (order) : "";
    d.url = gncOrderGetReference (order) ? gncOrderGetReference (order) : "";
    d.date = gncOrderGetDateOpened (order);
    d.total = amount_of (inst, order_path ("total"));
    d.shipping = amount_of (inst, order_path ("shipping"));
    d.shipping_refund = amount_of (inst, order_path ("shipping-refund"));
    d.gift = amount_of (inst, order_path ("gift"));
    d.tax = amount_of (inst, order_path ("tax"));
    d.refund = amount_of (inst, order_path ("refund"));
    d.payments = parse_payments_text (text_of (inst, order_path ("payments")));
    d.from_orders_table = qof_instance_get_path_kvp<int64_t> (inst, order_path ("orders-table")).has_value ();
    d.from_items_table = qof_instance_get_path_kvp<int64_t> (inst, order_path ("items-table")).has_value ();
    for (auto entry : entries_of (order))
    {
        auto einst = QOF_INSTANCE (entry);
        ItemDetails item;
        item.name = gncEntryGetDescription (entry) ? gncEntryGetDescription (entry) : "";
        auto quantity = gncEntryGetQuantity (entry);
        if (!gnc_numeric_zero_p (quantity))
            item.quantity = gnc_numeric_num (gnc_numeric_convert (quantity, 1, GNC_HOW_RND_ROUND));
        if (auto price = gncEntryGetBillPrice (entry); !gnc_numeric_zero_p (price))
            item.unit_price = cents (price);
        item.total_price = amount_of (einst, item_path ("total-price"));
        item.category = text_of (einst, item_path ("category"));
        item.url = text_of (einst, item_path ("url"));
        item.asin = text_of (einst, item_path ("asin"));
        auto subscribe = qof_instance_get_path_kvp<int64_t> (einst, item_path ("subscribe"));
        item.subscribe = subscribe && *subscribe;
        item.account = gncEntryGetBillAccount (entry);
        d.items.push_back (std::move (item));
    }
    d.charges = linked_charges (order);
    return d;
}

std::vector<GncOrder*>
imported_orders (QofBook* book)
{
    std::vector<GncOrder*> orders;
    qof_collection_foreach (qof_book_get_collection (book, GNC_ID_ORDER),
                            [](QofInstance* inst, gpointer data) {
                                auto list = static_cast<std::vector<GncOrder*>*> (data);
                                auto order = GNC_ORDER (inst);
                                auto owner = gncOwnerGetEndOwner (gncOrderGetOwner (order));
                                if (gncOwnerGetType (owner) != GNC_OWNER_VENDOR)
                                    return;
                                if (qof_instance_get_path_kvp<int64_t> (inst, order_path ("orders-table"))
                                    || qof_instance_get_path_kvp<int64_t> (inst, order_path ("items-table")))
                                    list->push_back (order);
                            },
                            &orders);
    std::sort (orders.begin (), orders.end (), [](GncOrder* a, GncOrder* b) {
        auto da = gncOrderGetDateOpened (a), db = gncOrderGetDateOpened (b);
        if (da != db)
            return da > db;
        return std::string {gncOrderGetID (a) ? gncOrderGetID (a) : ""} > std::string {gncOrderGetID (b) ? gncOrderGetID (b) : ""};
    });
    return orders;
}

int
link_existing (QofBook* book, const std::string& seller, const std::vector<std::string>& words,
               const MatchOptions& options, const std::function<void ()>& tick)
{
    auto tick_now = [&tick] { if (tick) tick (); };
    OrderIndex index {book, seller};
    tick_now ();
    if (index.payments ().empty ())
        return 0;
    auto first = index.payments ().front ().date, last = first;
    for (auto& payment : index.payments ())
        first = std::min (first, payment.date), last = std::max (last, payment.date);
    auto latest = last + static_cast<time64> (std::max (options.days, options.refund_days)) * 24 * 60 * 60;

    struct Found
    {
        const std::vector<std::string>* words;
        time64 first, latest;
        std::vector<Transaction*> trans;
        std::vector<Charge> charges;
        const std::function<void ()>* tick;
        int seen = 0;
    } found {&words, first, latest, {}, {}, &tick};
    qof_collection_foreach (qof_book_get_collection (book, GNC_ID_TRANS),
                            [](QofInstance* inst, gpointer data) {
                                auto f = static_cast<Found*> (data);
                                if (++f->seen % 500 == 0 && *f->tick)
                                    (*f->tick) ();
                                auto trans = GNC_TRANSACTION (inst);
                                auto date = xaccTransGetDate (trans);
                                if (date < f->first || date > f->latest || linked_order (trans))
                                    return;
                                auto split = charge_split (trans);
                                if (!split || !is_sellers (split, *f->words))
                                    return;
                                if (auto charge = charge_of (split))
                                {
                                    f->trans.push_back (trans);
                                    f->charges.push_back (*charge);
                                }
                            },
                            &found);
    // In date order, so that the result doesn't depend on how the book was loaded.
    std::vector<std::size_t> order (found.trans.size ());
    for (std::size_t i = 0; i < order.size (); ++i)
        order[i] = i;
    std::stable_sort (order.begin (), order.end (), [&found](auto a, auto b) {
        return std::make_tuple (found.charges[a].date, guid_text (xaccTransGetGUID (found.trans[a])))
            < std::make_tuple (found.charges[b].date, guid_text (xaccTransGetGUID (found.trans[b])));
    });
    std::vector<Transaction*> trans;
    std::vector<Charge> charges;
    for (auto i : order)
        trans.push_back (found.trans[i]), charges.push_back (found.charges[i]);

    tick_now ();
    auto matches = match_charges (charges, index.payments (), index.cards (), options);
    tick_now ();
    int linked = 0;
    for (std::size_t i = 0; i < matches.size (); ++i)
    {
        if (!matches[i])
            continue;
        tick_now ();
        auto& payment = index.payments ()[matches[i]->payment];
        link_charge (trans[i], charges[i], payment);
        if (payment.index >= 0)
            record_account (payment.order, category_of (trans[i]));
        ++linked;
    }
    return linked;
}

} // namespace gnc::orders
