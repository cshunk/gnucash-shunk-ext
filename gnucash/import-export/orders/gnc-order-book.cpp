/********************************************************************\
 * gnc-order-book.cpp -- Keeping imported orders in the book.       *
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

#include "gnc-order-book.hpp"

#include <cstring>
#include <map>
#include <optional>
#include <tuple>
#include <algorithm>

#include <glib.h>
#include <glib/gi18n.h>

#include <Account.h>
#include <gncEntry.h>
#include <gncOwner.h>
#include <qofinstance-p.h>

namespace gnc::orders
{

namespace
{

const std::string ROOT {"gnucash-shunk-ext"};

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

gnc_numeric
numeric (Cents cents)
{
    return gnc_numeric_create (cents, 100);
}

/** Changes to one order or entry, made only when the value differs, so that importing a file
 *  again changes nothing. */
class Slots
{
public:
    explicit Slots (QofInstance* inst) : m_inst {inst} {}
    bool changed () const { return m_changed; }

    void text (const Path& path, const std::string& value)
    {
        auto now = qof_instance_get_path_kvp<const char*> (m_inst, path);
        if (value.empty ())
        {
            if (now)
                qof_instance_set_path_kvp<const char*> (m_inst, std::nullopt, path), m_changed = true;
        }
        else if (!now || value != *now)
            qof_instance_set_path_kvp<const char*> (m_inst, g_strdup (value.c_str ()), path), m_changed = true;
    }
    void amount (const Path& path, std::optional<Cents> value)
    {
        auto now = qof_instance_get_path_kvp<gnc_numeric> (m_inst, path);
        if (!value)
        {
            if (now)
                qof_instance_set_path_kvp<gnc_numeric> (m_inst, std::nullopt, path), m_changed = true;
        }
        else if (!now || !gnc_numeric_equal (*now, numeric (*value)))
            qof_instance_set_path_kvp<gnc_numeric> (m_inst, numeric (*value), path), m_changed = true;
    }
    void flag (const Path& path, bool value)
    {
        auto now = qof_instance_get_path_kvp<int64_t> (m_inst, path);
        if (value != (now && *now))
        {
            qof_instance_set_path_kvp<int64_t> (m_inst, value ? std::optional<int64_t> {1} : std::nullopt, path);
            m_changed = true;
        }
    }
    void note (bool changed) { m_changed = m_changed || changed; }

private:
    QofInstance* m_inst;
    bool m_changed = false;
};

std::string
text_of (QofInstance* inst, const Path& path)
{
    auto value = qof_instance_get_path_kvp<const char*> (inst, path);
    return value && *value ? *value : "";
}

time64
time_of (const std::string& date)
{
    return gnc_dmy2time64_neutral (std::stoi (date.substr (8, 2)), std::stoi (date.substr (5, 2)),
                                   std::stoi (date.substr (0, 4)));
}

std::vector<GncEntry*>
entries_of (GncOrder* order)
{
    std::vector<GncEntry*> result;
    for (auto node = gncOrderGetEntries (order); node; node = node->next)
        result.push_back (GNC_ENTRY (node->data));
    return result;
}

/** What an entry says, as an Item and its source, to compare with a file's. */
Item
item_of (GncEntry* entry)
{
    auto inst = QOF_INSTANCE (entry);
    Item item;
    item.name = gncEntryGetDescription (entry) ? gncEntryGetDescription (entry) : "";
    auto quantity = gncEntryGetQuantity (entry);
    if (!gnc_numeric_zero_p (quantity))
        item.quantity = gnc_numeric_num (gnc_numeric_convert (quantity, 1, GNC_HOW_RND_ROUND));
    // A price of 0 is kept as no price.
    auto price = gncEntryGetBillPrice (entry);
    if (!gnc_numeric_zero_p (price))
        item.unit_price = gnc_numeric_num (gnc_numeric_convert (price, 100, GNC_HOW_RND_ROUND));
    if (auto total = qof_instance_get_path_kvp<gnc_numeric> (inst, item_path ("total-price")))
        item.total_price = gnc_numeric_num (gnc_numeric_convert (*total, 100, GNC_HOW_RND_ROUND));
    item.url = text_of (inst, item_path ("url"));
    item.asin = text_of (inst, item_path ("asin"));
    item.category = text_of (inst, item_path ("category"));
    auto subscribe = qof_instance_get_path_kvp<int64_t> (inst, item_path ("subscribe"));
    item.subscribe = subscribe && *subscribe;
    return item;
}

/** An entry's account, by what identifies the item: its ASIN, else its name. */
std::string
item_key (const Item& item)
{
    return item.asin.empty () ? "name:" + item.name : "asin:" + item.asin;
}

void
add_entry (QofBook* book, GncOrder* order, const Item& item, const char* source, time64 date, Account* account)
{
    auto entry = gncEntryCreate (book);
    gncEntryBeginEdit (entry);
    gncEntrySetDate (entry, date);
    gncEntrySetDateEntered (entry, gnc_time (nullptr));
    gncEntrySetDescription (entry, item.name.c_str ());
    // An item listed without a quantity is one item.
    gncEntrySetQuantity (entry, gnc_numeric_create (item.quantity.value_or (1), 1));
    if (item.unit_price)
        gncEntrySetBillPrice (entry, numeric (*item.unit_price));
    if (account)
        gncEntrySetBillAccount (entry, account);
    Slots slots {QOF_INSTANCE (entry)};
    slots.text (item_path ("source"), source);
    slots.text (item_path ("url"), item.url);
    slots.text (item_path ("asin"), item.asin);
    slots.text (item_path ("category"), item.category);
    slots.amount (item_path ("total-price"), item.total_price);
    slots.flag (item_path ("subscribe"), item.subscribe);
    gncOrderAddEntry (order, entry);
    gncEntryCommitEdit (entry);
}

/** Replaces the order's entries with these items, keeping the accounts already given to them. */
void
replace_entries (QofBook* book, GncOrder* order, const std::vector<Item>& items, const char* source, time64 date)
{
    std::map<std::string, Account*> accounts;
    for (auto entry : entries_of (order))
    {
        if (auto account = gncEntryGetBillAccount (entry))
        {
            auto item = item_of (entry);
            accounts.emplace (item_key (item), account);
            accounts.emplace ("name:" + item.name, account);
        }
        gncOrderRemoveEntry (order, entry);
        gncEntryBeginEdit (entry);
        gncEntryDestroy (entry);
    }
    for (auto& item : items)
    {
        auto it = accounts.find (item_key (item));
        if (it == accounts.end ())
            it = accounts.find ("name:" + item.name);
        add_entry (book, order, item, source, date, it == accounts.end () ? nullptr : it->second);
    }
}

/** An Item as it is kept: without a quantity, one; a price of 0, no price. */
Item
as_kept (Item item)
{
    if (!item.quantity)
        item.quantity = 1;
    if (item.unit_price == 0)
        item.unit_price.reset ();
    return item;
}

bool
before (const Item& a, const Item& b)
{
    auto key = [](const Item& i) {
        return std::tie (i.name, i.asin, i.url, i.category, i.quantity, i.unit_price, i.total_price, i.subscribe);
    };
    return key (a) < key (b);
}

/** Whether the order's entries are these items, all from this source, in any order. */
bool
same_entries (GncOrder* order, std::vector<Item> items, const char* source)
{
    std::vector<Item> kept;
    for (auto entry : entries_of (order))
    {
        if (text_of (QOF_INSTANCE (entry), item_path ("source")) != source)
            return false;
        kept.push_back (item_of (entry));
    }
    std::sort (kept.begin (), kept.end (), before);
    std::sort (items.begin (), items.end (), before);
    return kept == items;
}

} // namespace

ImportSummary&
ImportSummary::operator+= (const ImportSummary& other)
{
    added += other.added;
    updated += other.updated;
    unchanged += other.unchanged;
    linked += other.linked;
    orders.insert (other.orders.begin (), other.orders.end ());
    problems.insert (problems.end (), other.problems.begin (), other.problems.end ());
    return *this;
}

int
ImportSummary::without_payments () const
{
    return std::count_if (orders.begin (), orders.end (), [](GncOrder* order) {
        return !qof_instance_get_path_kvp<int64_t> (QOF_INSTANCE (order), order_path ("orders-table"));
    });
}

std::string
ImportSummary::text () const
{
    std::string result;
    auto line = [&result](const char* singular, const char* plural, int n) {
        if (n == 0)
            return;
        auto text = g_strdup_printf (ngettext (singular, plural, n), n);
        result += text;
        result += '\n';
        g_free (text);
    };
    line (N_("%d order added."), N_("%d orders added."), added);
    line (N_("%d order updated."), N_("%d orders updated."), updated);
    line (N_("%d order already up to date."), N_("%d orders already up to date."), unchanged);
    line (N_("%d charge already in the book was linked to its order."),
          N_("%d charges already in the book were linked to their orders."), linked);
    line (N_("%d order is known only from an items table. Import the orders table too, so that its "
             "payments can be matched to card charges."),
          N_("%d orders are known only from an items table. Import the orders table too, so that their "
             "payments can be matched to card charges."),
          without_payments ());
    for (auto& problem : problems)
        result += problem + '\n';
    if (result.empty ())
        result = _("The file has no orders.");
    return result;
}

GncVendor*
find_vendor (QofBook* book, const std::string& name)
{
    GncVendor* found = nullptr;
    struct Search { const std::string* name; GncVendor** found; } search {&name, &found};
    qof_collection_foreach (qof_book_get_collection (book, GNC_ID_VENDOR),
                            [](QofInstance* inst, gpointer data) {
                                auto s = static_cast<Search*> (data);
                                auto vendor = GNC_VENDOR (inst);
                                if (!*s->found && gncVendorGetName (vendor) && *s->name == gncVendorGetName (vendor))
                                    *s->found = vendor;
                            },
                            &search);
    return found;
}

GncOrder*
find_order (QofBook* book, GncVendor* vendor, const std::string& id)
{
    GncOrder* found = nullptr;
    struct Search { GncVendor* vendor; const std::string* id; GncOrder** found; } search {vendor, &id, &found};
    qof_collection_foreach (qof_book_get_collection (book, GNC_ID_ORDER),
                            [](QofInstance* inst, gpointer data) {
                                auto s = static_cast<Search*> (data);
                                auto order = GNC_ORDER (inst);
                                auto owner = gncOwnerGetEndOwner (gncOrderGetOwner (order));
                                if (!*s->found && gncOwnerGetType (owner) == GNC_OWNER_VENDOR
                                    && gncOwnerGetVendor (owner) == s->vendor && gncOrderGetID (order)
                                    && *s->id == gncOrderGetID (order))
                                    *s->found = order;
                            },
                            &search);
    return found;
}

ImportSummary
import_orders (QofBook* book, const OrderFile& file, gnc_commodity* currency,
               const std::function<void ()>& tick)
{
    ImportSummary summary;
    summary.problems = file.problems;

    auto vendor = find_vendor (book, file.seller);
    if (!vendor)
    {
        vendor = gncVendorCreate (book);
        gncVendorBeginEdit (vendor);
        gncVendorSetID (vendor, file.seller.c_str ());
        gncVendorSetName (vendor, file.seller.c_str ());
        gncVendorSetCurrency (vendor, currency);
        gncVendorCommitEdit (vendor);
    }
    GncOwner owner;
    gncOwnerInitVendor (&owner, vendor);

    // An index of the vendor's orders, for files of many orders.
    std::map<std::string, GncOrder*> orders;
    struct Index { GncVendor* vendor; std::map<std::string, GncOrder*>* orders; } index {vendor, &orders};
    qof_collection_foreach (qof_book_get_collection (book, GNC_ID_ORDER),
                            [](QofInstance* inst, gpointer data) {
                                auto s = static_cast<Index*> (data);
                                auto order = GNC_ORDER (inst);
                                auto owner = gncOwnerGetEndOwner (gncOrderGetOwner (order));
                                if (gncOwnerGetType (owner) == GNC_OWNER_VENDOR && gncOwnerGetVendor (owner) == s->vendor
                                    && gncOrderGetID (order))
                                    s->orders->emplace (gncOrderGetID (order), order);
                            },
                            &index);

    auto from_orders = file.contents == Contents::orders;
    for (auto& found : file.orders)
    {
        auto& kept = orders[found.id];
        auto added = kept == nullptr;
        if (added)
        {
            kept = gncOrderCreate (book);
            gncOrderBeginEdit (kept);
            gncOrderSetID (kept, found.id.c_str ());
            gncOrderSetOwner (kept, &owner);
            gncOrderCommitEdit (kept);
        }
        auto order = kept;
        auto date = time_of (found.date);
        gncOrderBeginEdit (order);
        Slots slots {QOF_INSTANCE (order)};
        if (gncOrderGetDateOpened (order) != date)
            gncOrderSetDateOpened (order, date), slots.note (true);
        if (!found.url.empty () && found.url != (gncOrderGetReference (order) ? gncOrderGetReference (order) : ""))
            gncOrderSetReference (order, found.url.c_str ()), slots.note (true);

        if (from_orders)
        {
            slots.flag (order_path ("orders-table"), true);
            slots.amount (order_path ("total"), found.total);
            slots.amount (order_path ("shipping"), found.shipping);
            slots.amount (order_path ("shipping-refund"), found.shipping_refund);
            slots.amount (order_path ("gift"), found.gift);
            slots.amount (order_path ("tax"), found.tax);
            slots.amount (order_path ("refund"), found.refund);
            slots.text (order_path ("payments"), payments_text (found.payments));
            // The items' names, unless an items table has already given the items in full.
            auto entries = entries_of (order);
            auto from_items = std::any_of (entries.begin (), entries.end (), [](auto entry) {
                return text_of (QOF_INSTANCE (entry), item_path ("source")) == "items";
            });
            if (!from_items)
            {
                std::vector<Item> names;
                for (auto& item : found.items)
                    names.push_back (as_kept (Item {item.name}));
                if (!same_entries (order, names, "orders"))
                    replace_entries (book, order, names, "orders", date), slots.note (true);
            }
        }
        else
        {
            slots.flag (order_path ("items-table"), true);
            std::vector<Item> items;
            for (auto& item : found.items)
                items.push_back (as_kept (item));
            if (!same_entries (order, items, "items"))
                replace_entries (book, order, items, "items", date), slots.note (true);
        }

        summary.orders.insert (order);
        gncOrderCommitEdit (order);
        if (added)
            ++summary.added;
        else if (slots.changed ())
            ++summary.updated;
        else
            ++summary.unchanged;
        if (tick)
            tick ();
    }
    return summary;
}

} // namespace gnc::orders
