/********************************************************************\
 * gnc-order-files.cpp -- Reading order files, such as the order    *
 *                        tables of Amazon Order History Reporter.  *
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
 *                                                                  *
 * Modified 2026-12-26: keep an order's item names while reading.   *
\********************************************************************/

#include <config.h>

#include "gnc-order-files.hpp"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>

#include <glib.h>
#include <glib/gi18n.h>

namespace gnc::orders
{

namespace
{

std::string
message (const char* format, const std::string& value)
{
    auto text = g_strdup_printf (format, value.c_str ());
    std::string result {text};
    g_free (text);
    return result;
}

std::string_view
trimmed (std::string_view text)
{
    auto first = text.find_first_not_of (" \t\r\n");
    if (first == std::string_view::npos)
        return {};
    return text.substr (first, text.find_last_not_of (" \t\r\n") - first + 1);
}

bool
is_date (std::string_view text)
{
    if (text.size () != 10 || text[4] != '-' || text[7] != '-')
        return false;
    for (auto i : {0, 1, 2, 3, 5, 6, 8, 9})
        if (!g_ascii_isdigit (text[i]))
            return false;
    return true;
}

/** The cells of a row by column name. */
class Columns
{
public:
    explicit Columns (const std::vector<std::string>& names)
    {
        for (std::size_t i = 0; i < names.size (); ++i)
            m_index.emplace (std::string {trimmed (names[i])}, i);
    }
    bool has (const std::string& name) const { return m_index.count (name) != 0; }
    std::string operator() (const std::vector<std::string>& row, const std::string& name) const
    {
        auto it = m_index.find (name);
        if (it == m_index.end () || it->second >= row.size ())
            return {};
        return std::string {trimmed (row[it->second])};
    }

private:
    std::map<std::string, std::size_t> m_index;
};

bool
has_all (const std::vector<std::string>& names, std::initializer_list<const char*> wanted)
{
    Columns columns {names};
    return std::all_of (wanted.begin (), wanted.end (), [&](auto name) { return columns.has (name); });
}

/** Rows to skip: empty ones, and the summary of spreadsheet formulas the extension adds at the
 *  end. */
bool
skipped (const std::string& id)
{
    return id.empty () || id.front () == '=';
}

/* The extension's file names are amazon_order_history.csv and amazon_order_history_items.csv. */
constexpr auto AZAD = "Amazon Order History Reporter";
constexpr auto AMAZON = "Amazon";

class AzadOrders : public OrderReader
{
public:
    std::string format () const override { return std::string {AZAD} + ": " + _("orders"); }
    bool reads (const std::vector<std::string>& columns) const override
    {
        return has_all (columns, {"order id", "order url", "items", "date", "total", "payments"});
    }
    OrderFile read (const Table& table) const override
    {
        OrderFile file {format (), AMAZON, Contents::orders, {}, {}};
        Columns cell {table.front ()};
        for (std::size_t r = 1; r < table.size (); ++r)
        {
            auto& row = table[r];
            auto id = cell (row, "order id");
            if (skipped (id))
                continue;
            Order order;
            order.id = id;
            order.url = cell (row, "order url");
            order.date = cell (row, "date");
            if (!is_date (order.date))
            {
                file.problems.push_back (message (_("Order %s has no date that can be read, so it was skipped."), id));
                continue;
            }
            order.total = parse_amount (cell (row, "total"));
            order.shipping = parse_amount (cell (row, "shipping"));
            order.shipping_refund = parse_amount (cell (row, "shipping_refund"));
            order.gift = parse_amount (cell (row, "gift"));
            order.tax = parse_amount (cell (row, "tax"));
            order.refund = parse_amount (cell (row, "refund"));
            order.payments = parse_payments (cell (row, "payments"));
            auto items = cell (row, "items"); // Kept here, since names only points into it.
            std::string_view names {items};
            while (!names.empty ())
            {
                auto end = names.find (';');
                auto name = trimmed (names.substr (0, end));
                if (!name.empty ())
                    order.items.push_back (Item {std::string {name}});
                names = end == std::string_view::npos ? std::string_view {} : names.substr (end + 1);
            }
            file.orders.push_back (std::move (order));
        }
        return file;
    }

    /** "Visa •••• 1234: 2026-01-02: $12.34; 2026-01-03: $1.00; " */
    static std::vector<Payment> parse_payments (std::string_view text)
    {
        std::vector<Payment> result;
        while (!text.empty ())
        {
            auto end = text.find (';');
            auto part = trimmed (text.substr (0, end));
            text = end == std::string_view::npos ? std::string_view {} : text.substr (end + 1);
            auto amount_at = part.rfind (": ");
            if (amount_at == std::string_view::npos)
                continue;
            auto amount = parse_amount (part.substr (amount_at + 2));
            auto rest = part.substr (0, amount_at);
            auto date_at = rest.rfind (": ");
            auto date = trimmed (date_at == std::string_view::npos ? rest : rest.substr (date_at + 2));
            auto card = date_at == std::string_view::npos ? std::string_view {} : trimmed (rest.substr (0, date_at));
            if (amount && is_date (date))
                result.push_back ({std::string {card}, std::string {date}, *amount});
        }
        return result;
    }
};

class AzadItems : public OrderReader
{
public:
    std::string format () const override { return std::string {AZAD} + ": " + _("items"); }
    bool reads (const std::vector<std::string>& columns) const override
    {
        return has_all (columns, {"order id", "order date", "quantity", "description", "unit price"});
    }
    OrderFile read (const Table& table) const override
    {
        OrderFile file {format (), AMAZON, Contents::items, {}, {}};
        Columns cell {table.front ()};
        std::map<std::string, std::size_t> index;
        for (std::size_t r = 1; r < table.size (); ++r)
        {
            auto& row = table[r];
            auto id = cell (row, "order id");
            if (skipped (id))
                continue;
            auto date = cell (row, "order date");
            if (!is_date (date))
            {
                file.problems.push_back (message (_("An item of order %s has no date that can be read, so it was skipped."), id));
                continue;
            }
            auto [it, added] = index.emplace (id, file.orders.size ());
            if (added)
            {
                Order order;
                order.id = id;
                order.url = cell (row, "order url");
                order.date = date;
                file.orders.push_back (std::move (order));
            }
            Item item;
            item.name = cell (row, "description");
            std::int64_t quantity = 0;
            auto q = cell (row, "quantity");
            if (auto [end, error] = std::from_chars (q.data (), q.data () + q.size (), quantity);
                error == std::errc {} && end == q.data () + q.size () && quantity > 0)
                item.quantity = quantity;
            item.unit_price = parse_amount (cell (row, "unit price"));
            item.total_price = parse_amount (cell (row, "total price"));
            item.url = cell (row, "item url");
            item.asin = cell (row, "ASIN");
            item.category = cell (row, "category");
            auto subscribe = cell (row, "subscribe & save");
            item.subscribe = !subscribe.empty () && subscribe != "0";
            file.orders[it->second].items.push_back (std::move (item));
        }
        return file;
    }
};

} // namespace

const std::vector<std::unique_ptr<OrderReader>>&
order_readers ()
{
    static const auto readers = [] {
        std::vector<std::unique_ptr<OrderReader>> list;
        list.push_back (std::make_unique<AzadOrders> ());
        list.push_back (std::make_unique<AzadItems> ());
        return list;
    }();
    return readers;
}

Table
parse_csv (std::string_view text)
{
    if (text.substr (0, 3) == "\xEF\xBB\xBF")
        text.remove_prefix (3);
    Table table;
    std::vector<std::string> row;
    std::string cell;
    bool quoted = false, any = false;
    auto end_row = [&] {
        if (any || !cell.empty () || !row.empty ())
        {
            row.push_back (std::move (cell));
            table.push_back (std::move (row));
        }
        cell.clear (), row.clear (), any = false;
    };
    for (std::size_t i = 0; i < text.size (); ++i)
    {
        auto c = text[i];
        if (quoted)
        {
            if (c == '"' && i + 1 < text.size () && text[i + 1] == '"')
                cell += '"', ++i;
            else if (c == '"')
                quoted = false;
            else
                cell += c;
        }
        else if (c == '"')
            quoted = any = true;
        else if (c == ',')
            row.push_back (std::move (cell)), cell.clear (), any = true;
        else if (c == '\n' || c == '\r')
        {
            if (c == '\r' && i + 1 < text.size () && text[i + 1] == '\n')
                ++i;
            end_row ();
        }
        else
            cell += c, any = true;
    }
    end_row ();
    return table;
}

OrderFile
read_order_text (std::string_view text)
{
    auto table = parse_csv (text);
    if (table.empty ())
        throw std::runtime_error {_("The file is empty.")};
    for (auto& reader : order_readers ())
        if (reader->reads (table.front ()))
            return reader->read (table);
    throw std::runtime_error {_("The file isn't an order file of a kind GnuCash can read. It can read the orders "
                                "and items tables of Amazon Order History Reporter.")};
}

OrderFile
read_order_file (const std::filesystem::path& file)
{
    std::ifstream in {file, std::ios::binary};
    if (!in)
    {
        auto name = file.u8string ();
        throw std::runtime_error {message (_("The file %s couldn't be opened."), std::string {name.begin (), name.end ()})};
    }
    std::stringstream text;
    text << in.rdbuf ();
    return read_order_text (text.str ());
}

std::optional<Cents>
parse_amount (std::string_view text)
{
    text = trimmed (text);
    bool negative = false;
    if (!text.empty () && (text.front () == '-' || text.front () == '(' ))
    {
        negative = true;
        text.remove_prefix (1);
        if (!text.empty () && text.back () == ')')
            text.remove_suffix (1);
    }
    if (!text.empty () && text.front () == '$')
        text.remove_prefix (1);
    if (!text.empty () && text.front () == '-')
        negative = true, text.remove_prefix (1);
    if (text.empty ())
        return std::nullopt;
    Cents whole = 0, cents = 0;
    std::size_t i = 0, digits = 0;
    for (; i < text.size () && text[i] != '.'; ++i)
    {
        if (text[i] == ',')
            continue;
        if (!g_ascii_isdigit (text[i]))
            return std::nullopt;
        whole = whole * 10 + (text[i] - '0');
        ++digits;
    }
    if (digits == 0)
        return std::nullopt;
    if (i < text.size ())
    {
        auto fraction = text.substr (i + 1);
        if (fraction.size () > 2 || !std::all_of (fraction.begin (), fraction.end (), [](char c) { return g_ascii_isdigit (c); }))
            return std::nullopt;
        for (std::size_t k = 0; k < 2; ++k)
            cents = cents * 10 + (k < fraction.size () ? fraction[k] - '0' : 0);
    }
    auto amount = whole * 100 + cents;
    return negative ? -amount : amount;
}

std::string
payments_text (const std::vector<Payment>& payments)
{
    std::string text;
    for (auto& payment : payments)
    {
        auto amount = payment.amount < 0 ? -payment.amount : payment.amount;
        char cents[8];
        g_snprintf (cents, sizeof cents, "%02d", static_cast<int> (amount % 100));
        text += payment.date + '\t' + (payment.amount < 0 ? "-" : "") + std::to_string (amount / 100) + '.' + cents
              + '\t' + payment.card + '\n';
    }
    return text;
}

std::vector<Payment>
parse_payments_text (std::string_view text)
{
    std::vector<Payment> result;
    while (!text.empty ())
    {
        auto end = text.find ('\n');
        auto line = text.substr (0, end);
        text = end == std::string_view::npos ? std::string_view {} : text.substr (end + 1);
        auto tab1 = line.find ('\t');
        auto tab2 = tab1 == std::string_view::npos ? tab1 : line.find ('\t', tab1 + 1);
        if (tab2 == std::string_view::npos)
            continue;
        auto amount = parse_amount (line.substr (tab1 + 1, tab2 - tab1 - 1));
        if (amount)
            result.push_back ({std::string {line.substr (tab2 + 1)}, std::string {line.substr (0, tab1)}, *amount});
    }
    return result;
}

} // namespace gnc::orders
