/********************************************************************\
 * gnc-order-book.hpp -- Keeping imported orders in the book.       *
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

/** @file gnc-order-book.hpp
 *  Imported orders are GnuCash vendor orders (GncOrder), one vendor per seller, with the seller's
 *  order number as the ID and the order's link as the reference. Each item is an entry (GncEntry)
 *  with its name, quantity and price; its account is left for the categorizer to learn. What
 *  GnuCash's records have no place for is kept in slots under "gnucash-shunk-ext":
 *
 *  - on the order, "order/…": total, shipping, shipping-refund, gift, tax and refund (numbers),
 *    payments (text, see payments_text), and orders-table and items-table (1 once that kind of
 *    file has been imported);
 *  - on an entry, "item/…": source ("orders" if only its name is known, from an orders table;
 *    "items" from an items table), url, asin, category (text), total-price (number) and
 *    subscribe (1).
 *
 *  Either kind of file may be imported first, and again: they are merged by order ID. */

#ifndef GNC_ORDER_BOOK_HPP
#define GNC_ORDER_BOOK_HPP

#include <functional>
#include <set>
#include <string>
#include <vector>

#include "gnc-order-files.hpp"

#include <gnc-commodity.h>
#include <gncOrder.h>
#include <gncVendor.h>
#include <qofbook.h>

namespace gnc::orders
{

struct ImportSummary
{
    int added = 0;
    int updated = 0;
    int unchanged = 0;
    /** Charges already in the book linked to their orders afterwards (see link_existing). */
    int linked = 0;
    std::vector<std::string> problems;
    /** The orders the files had. */
    std::set<GncOrder*> orders;

    /** How many of the orders are known only from an items table, so that they can't be matched to
     *  charges yet. */
    int without_payments () const;

    ImportSummary& operator+= (const ImportSummary& other);
    /** A translated summary for the user. */
    std::string text () const;
};

/** Puts a file's orders into the book, adding, updating or leaving each. The seller's vendor is
 *  made, with this currency, if the book has none of that name. If given, tick is called after each
 *  order, so that a window can show that the import is still going. */
ImportSummary import_orders (QofBook* book, const OrderFile& file, gnc_commodity* currency,
                             const std::function<void ()>& tick = {});

/** The vendor of this name, or nullptr. */
GncVendor* find_vendor (QofBook* book, const std::string& name);

/** The vendor's order with this ID, or nullptr. */
GncOrder* find_order (QofBook* book, GncVendor* vendor, const std::string& id);

} // namespace gnc::orders

#endif // GNC_ORDER_BOOK_HPP
