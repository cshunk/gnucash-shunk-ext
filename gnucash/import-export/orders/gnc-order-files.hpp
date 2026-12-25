/********************************************************************\
 * gnc-order-files.hpp -- Reading order files, such as the order    *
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
\********************************************************************/

/** @file gnc-order-files.hpp
 *  Order files are read into plain records, with no GnuCash objects, one reader per format, so that
 *  formats can be added. Amounts are in hundredths of the currency (cents). */

#ifndef GNC_ORDER_FILES_HPP
#define GNC_ORDER_FILES_HPP

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace gnc::orders
{

using Cents = std::int64_t;

/** One payment of an order, as the seller lists it. The card is empty when not given. */
struct Payment
{
    std::string card;
    std::string date; // YYYY-MM-DD
    Cents amount = 0;

    bool operator== (const Payment&) const = default;
};

struct Item
{
    std::string name;
    std::optional<std::int64_t> quantity;
    std::optional<Cents> unit_price;
    std::optional<Cents> total_price;
    std::string url;
    std::string asin;
    /** The seller's category, levels separated by " › ". */
    std::string category;
    bool subscribe = false;

    bool operator== (const Item&) const = default;
};

/** What a file says about one order. Each kind of file says only part of it (see Contents). */
struct Order
{
    std::string id;
    std::string url;
    std::string date; // YYYY-MM-DD
    std::optional<Cents> total, shipping, shipping_refund, gift, tax, refund;
    std::vector<Payment> payments;
    std::vector<Item> items;
};

enum class Contents
{
    /** One row per order: the amounts and payments, and the items' names only. */
    orders,
    /** One row per item: prices, quantities, links and categories, but no amounts of the order. */
    items,
};

struct OrderFile
{
    /** The reader's name, such as "Amazon Order History Reporter: orders". */
    std::string format;
    /** Who the orders are from, such as "Amazon". */
    std::string seller;
    Contents contents = Contents::orders;
    std::vector<Order> orders;
    /** Rows that couldn't be read, as messages for the user. */
    std::vector<std::string> problems;
};

/** A table: rows of cells, the first row being the column names. */
using Table = std::vector<std::vector<std::string>>;

class OrderReader
{
public:
    virtual ~OrderReader () = default;
    virtual std::string format () const = 0;
    /** Whether this reader reads a table with these column names. */
    virtual bool reads (const std::vector<std::string>& columns) const = 0;
    virtual OrderFile read (const Table& table) const = 0;
};

/** The readers there are. */
const std::vector<std::unique_ptr<OrderReader>>& order_readers ();

/** Splits CSV text into rows of cells (RFC 4180: quoted cells may hold commas, quotes and line
 *  breaks). A byte-order mark at the start is dropped. */
Table parse_csv (std::string_view text);

/** Reads a file with whichever reader knows its columns. Throws std::runtime_error, with a
 *  translated message, if the file can't be read or no reader knows it. */
OrderFile read_order_file (const std::filesystem::path& file);

/** Reads text, as read_order_file does. */
OrderFile read_order_text (std::string_view text);

/** An amount such as "12.34", "$1,234.50" or "-5", in cents; nothing if it isn't one. An empty
 *  cell is nothing too. */
std::optional<Cents> parse_amount (std::string_view text);

/** The payments, written one per line as "date<TAB>amount<TAB>card", for keeping with an order. */
std::string payments_text (const std::vector<Payment>& payments);
std::vector<Payment> parse_payments_text (std::string_view text);

} // namespace gnc::orders

#endif // GNC_ORDER_FILES_HPP
