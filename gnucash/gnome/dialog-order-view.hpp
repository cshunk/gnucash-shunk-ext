/********************************************************************\
 * dialog-order-view.hpp -- A read-only view of imported orders.    *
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

#ifndef DIALOG_ORDER_VIEW_HPP
#define DIALOG_ORDER_VIEW_HPP

#include <gtk/gtk.h>

#include <gncOrder.h>
#include <qofbook.h>

/** Opens the window of the book's imported orders, or brings it to the front, and shows the order if
 *  one is given. Nothing in it can be changed. */
void gnc_order_view_open (GtkWindow* parent, QofBook* book, GncOrder* order);

#endif
