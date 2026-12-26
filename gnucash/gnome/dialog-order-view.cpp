/********************************************************************\
 * dialog-order-view.cpp -- A read-only view of imported orders.    *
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

#include "dialog-order-view.hpp"

#include <cstdarg>
#include <string>
#include <vector>

#include <glib/gi18n.h>

#include "gnc-order-match.hpp"

#include "Account.h"
#include "gnc-component-manager.h"
#include "gnc-gnome-utils.h"
#include "gnc-main-window.h"
#include "gnc-plugin-page-register.h"
#include "gnc-session.h"
#include "gnc-split-reg.h"
#include "gnc-ui-util.h"

namespace ord = gnc::orders;

#define DIALOG_ORDER_VIEW_CM_CLASS "dialog-order-view"

namespace
{

enum { COL_DATE, COL_ID, COL_ITEMS, COL_TOTAL, COL_CHARGED, COL_ORDER, COL_SORT_DATE, N_COLS };
enum { ITEM_NAME, ITEM_QUANTITY, ITEM_PRICE, ITEM_CATEGORY, ITEM_ACCOUNT, ITEM_URL, N_ITEM_COLS };
enum { CHARGE_DATE, CHARGE_DESCRIPTION, CHARGE_ACCOUNT, CHARGE_AMOUNT, CHARGE_SPLIT, N_CHARGE_COLS };

std::string
printed (const char* format, ...) G_GNUC_PRINTF (1, 2);

std::string
printed (const char* format, ...)
{
    va_list args;
    va_start (args, format);
    auto text = g_strdup_vprintf (format, args);
    va_end (args);
    std::string result {text};
    g_free (text);
    return result;
}

std::string
date_text (time64 date)
{
    auto text = qof_print_date (date);
    std::string result {text ? text : ""};
    g_free (text);
    return result;
}

std::string
money (ord::Cents cents)
{
    return xaccPrintAmount (gnc_numeric_create (cents, 100), gnc_default_print_info (TRUE));
}

std::string
account_name (const Account* account)
{
    if (!account)
        return {};
    auto name = gnc_account_get_full_name (account);
    std::string result {name ? name : ""};
    g_free (name);
    return result;
}

std::string
folded (const std::string& text)
{
    auto fold = g_utf8_casefold (text.c_str (), -1);
    std::string result {fold};
    g_free (fold);
    return result;
}

/** Whether a payment is one that a card charge could pay. */
bool
by_card (const ord::Payment& payment)
{
    return !ord::is_gift_card (payment.card);
}

/** How the order was paid, for its line in the list. */
std::string
charged_text (const ord::OrderDetails& d)
{
    if (!d.from_orders_table)
        return _("No payments known");
    int card_payments = 0;
    for (auto& payment : d.payments)
        card_payments += by_card (payment);
    int paid = 0;
    for (int i = 0; i < static_cast<int> (d.payments.size ()); ++i)
        for (auto& charge : d.charges)
            if (charge.payment == i)
            {
                ++paid;
                break;
            }
    if (card_payments == 0)
        return _("Gift card");
    if (paid == 0)
        return _("Not matched");
    auto& first = d.charges.front ();
    auto text = date_text (xaccTransGetDate (first.trans)) + "  "
        + (first.split ? xaccAccountGetName (xaccSplitGetAccount (first.split)) : "");
    if (paid < card_payments)
        text += "  " + std::string {_("(partly)")};
    return text;
}

bool
unmatched (const ord::OrderDetails& d)
{
    if (!d.from_orders_table)
        return false;
    for (int i = 0; i < static_cast<int> (d.payments.size ()); ++i)
    {
        if (!by_card (d.payments[i]))
            continue;
        auto found = false;
        for (auto& charge : d.charges)
            found = found || charge.payment == i;
        if (!found)
            return true;
    }
    return false;
}

struct OrderView
{
    QofBook* book = nullptr;
    gint component = 0;
    GncOrder* shown = nullptr;

    GtkWidget* window = nullptr;
    GtkWidget* search = nullptr;
    GtkWidget* only_unmatched = nullptr;
    GtkWidget* count = nullptr;
    GtkListStore* store = nullptr;
    GtkWidget* list = nullptr;

    GtkWidget* title = nullptr;
    GtkWidget* open_page = nullptr;
    GtkWidget* amounts = nullptr;
    GtkWidget* payments = nullptr;
    GtkListStore* items = nullptr;
    GtkListStore* charges = nullptr;
    std::string url;

    void refill ();
    void show (GncOrder* order);
    void select (GncOrder* order);
};

OrderView* the_view = nullptr;

void
OrderView::refill ()
{
    auto wanted = folded (gtk_entry_get_text (GTK_ENTRY (search)));
    auto only = gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (only_unmatched));
    // Clearing the list unselects the order shown, so it is kept to be selected again.
    auto keep = shown;
    gtk_list_store_clear (store);
    int all = 0, listed = 0;
    for (auto order : ord::imported_orders (book))
    {
        ++all;
        auto d = ord::order_details (order);
        if (only && !unmatched (d))
            continue;
        std::string names, haystack = d.id + "\n";
        for (auto& item : d.items)
        {
            names += (names.empty () ? "" : "; ") + item.name;
            haystack += item.name + "\n" + item.category + "\n" + account_name (item.account) + "\n";
        }
        if (!wanted.empty () && folded (haystack).find (wanted) == std::string::npos)
            continue;
        ++listed;
        GtkTreeIter iter;
        gtk_list_store_insert_with_values (store, &iter, -1, COL_DATE, date_text (d.date).c_str (), COL_ID,
                                           d.id.c_str (), COL_ITEMS, names.c_str (), COL_TOTAL,
                                           d.total ? money (*d.total).c_str () : "", COL_CHARGED,
                                           charged_text (d).c_str (), COL_ORDER, order, COL_SORT_DATE,
                                           static_cast<gint64> (d.date), -1);
    }
    auto text = listed == all ? printed (ngettext ("%d order", "%d orders", all), all)
                              : printed (ngettext ("%d of %d order shown", "%d of %d orders shown", all), listed, all);
    gtk_label_set_text (GTK_LABEL (count), text.c_str ());
    select (keep);
}

void
OrderView::select (GncOrder* order)
{
    auto model = GTK_TREE_MODEL (store);
    GtkTreeIter iter;
    for (auto valid = gtk_tree_model_get_iter_first (model, &iter); valid; valid = gtk_tree_model_iter_next (model, &iter))
    {
        GncOrder* row = nullptr;
        gtk_tree_model_get (model, &iter, COL_ORDER, &row, -1);
        if (row == order)
        {
            auto selection = gtk_tree_view_get_selection (GTK_TREE_VIEW (list));
            gtk_tree_selection_select_iter (selection, &iter);
            auto path = gtk_tree_model_get_path (model, &iter);
            gtk_tree_view_scroll_to_cell (GTK_TREE_VIEW (list), path, nullptr, FALSE, 0, 0);
            gtk_tree_path_free (path);
            return;
        }
    }
    show (nullptr);
}

void
OrderView::show (GncOrder* order)
{
    shown = order;
    gtk_list_store_clear (items);
    gtk_list_store_clear (charges);
    url.clear ();
    if (!order)
    {
        gtk_label_set_text (GTK_LABEL (title), _("Choose an order above."));
        gtk_label_set_text (GTK_LABEL (amounts), "");
        gtk_label_set_text (GTK_LABEL (payments), "");
        gtk_widget_set_sensitive (open_page, FALSE);
        return;
    }
    auto d = ord::order_details (order);
    url = d.url;
    gtk_widget_set_sensitive (open_page, !url.empty ());
    auto heading = printed (_("%s order %s, %s"), d.seller.c_str (), d.id.c_str (), date_text (d.date).c_str ());
    auto markup = g_markup_printf_escaped ("<b>%s</b>", heading.c_str ());
    gtk_label_set_markup (GTK_LABEL (title), markup);
    g_free (markup);

    std::string line;
    auto add = [&line](const char* label, const std::optional<ord::Cents>& amount) {
        if (amount && *amount != 0)
            line += (line.empty () ? "" : "    ") + printed (label, money (*amount).c_str ());
    };
    add (_("Total %s"), d.total);
    add (_("Tax %s"), d.tax);
    add (_("Shipping %s"), d.shipping);
    add (_("Shipping refunded %s"), d.shipping_refund);
    add (_("Gift cards %s"), d.gift);
    add (_("Refunded %s"), d.refund);
    if (!d.from_orders_table)
        line = _("Only the items table has been imported, so the order's amounts and payments aren't known.");
    gtk_label_set_text (GTK_LABEL (amounts), line.c_str ());

    std::string paid;
    for (int i = 0; i < static_cast<int> (d.payments.size ()); ++i)
    {
        auto& payment = d.payments[i];
        auto text = printed (_("Paid %s on %s"), money (payment.amount).c_str (), payment.date.c_str ());
        if (!payment.card.empty ())
            text += printed (_(" with %s"), payment.card.c_str ());
        std::string by;
        for (auto& charge : d.charges)
            if (charge.payment == i)
                by += (by.empty () ? "" : ", ") + date_text (xaccTransGetDate (charge.trans));
        if (by_card (payment))
            text += ": " + (by.empty () ? std::string {_("no charge matched yet")} : printed (_("charged %s"), by.c_str ()));
        paid += (paid.empty () ? "" : "\n") + text;
    }
    for (auto& charge : d.charges)
        if (charge.payment < 0)
            paid += (paid.empty () ? "" : "\n")
                + printed (_("Refund credited %s"), date_text (xaccTransGetDate (charge.trans)).c_str ());
    gtk_label_set_text (GTK_LABEL (payments), paid.c_str ());

    for (auto& item : d.items)
    {
        auto price = item.total_price ? money (*item.total_price)
                   : item.unit_price  ? money (*item.unit_price * item.quantity) : std::string {};
        auto name = item.name + (item.subscribe ? "  " + std::string {_("(Subscribe & Save)")} : "");
        GtkTreeIter iter;
        gtk_list_store_insert_with_values (items, &iter, -1, ITEM_NAME, name.c_str (), ITEM_QUANTITY,
                                           static_cast<gint> (item.quantity), ITEM_PRICE, price.c_str (),
                                           ITEM_CATEGORY, item.category.c_str (), ITEM_ACCOUNT,
                                           account_name (item.account).c_str (), ITEM_URL, item.url.c_str (), -1);
    }
    for (auto& charge : d.charges)
    {
        auto split = charge.split;
        auto description = xaccTransGetDescription (charge.trans);
        GtkTreeIter iter;
        gtk_list_store_insert_with_values (charges, &iter, -1, CHARGE_DATE,
                                           date_text (xaccTransGetDate (charge.trans)).c_str (), CHARGE_DESCRIPTION,
                                           description ? description : "", CHARGE_ACCOUNT,
                                           split ? account_name (xaccSplitGetAccount (split)).c_str () : "",
                                           CHARGE_AMOUNT, money (charge.amount).c_str (), CHARGE_SPLIT, split, -1);
    }
}

void
selection_changed_cb (GtkTreeSelection* selection, gpointer data)
{
    auto view = static_cast<OrderView*> (data);
    GtkTreeModel* model;
    GtkTreeIter iter;
    GncOrder* order = nullptr;
    if (gtk_tree_selection_get_selected (selection, &model, &iter))
        gtk_tree_model_get (model, &iter, COL_ORDER, &order, -1);
    view->show (order);
}

void
filter_changed_cb (GtkWidget*, gpointer data)
{
    static_cast<OrderView*> (data)->refill ();
}

void
open_page_cb (GtkButton*, gpointer data)
{
    auto view = static_cast<OrderView*> (data);
    if (!view->url.empty ())
        gnc_launch_doclink (GTK_WINDOW (view->window), view->url.c_str ());
}

void
item_activated_cb (GtkTreeView* tree, GtkTreePath* path, GtkTreeViewColumn*, gpointer data)
{
    auto view = static_cast<OrderView*> (data);
    auto model = gtk_tree_view_get_model (tree);
    GtkTreeIter iter;
    if (!gtk_tree_model_get_iter (model, &iter, path))
        return;
    gchar* url = nullptr;
    gtk_tree_model_get (model, &iter, ITEM_URL, &url, -1);
    if (url && *url)
        gnc_launch_doclink (GTK_WINDOW (view->window), url);
    g_free (url);
}

void
charge_activated_cb (GtkTreeView* tree, GtkTreePath* path, GtkTreeViewColumn*, gpointer)
{
    auto model = gtk_tree_view_get_model (tree);
    GtkTreeIter iter;
    if (!gtk_tree_model_get_iter (model, &iter, path))
        return;
    Split* split = nullptr;
    gtk_tree_model_get (model, &iter, CHARGE_SPLIT, &split, -1);
    if (!split || !xaccSplitGetAccount (split))
        return;
    auto page = gnc_plugin_page_register_new (xaccSplitGetAccount (split), FALSE);
    gnc_main_window_open_page (nullptr, page);
    auto gsr = gnc_plugin_page_register_get_gsr (page);
    gnc_split_reg_raise (gsr);
    if (gnc_split_reg_clear_filter_for_split (gsr, split))
        gnc_plugin_page_register_clear_current_filter (GNC_PLUGIN_PAGE (page));
    gnc_split_reg_jump_to_split (gsr, split);
}

void
refresh_handler (GHashTable*, gpointer data)
{
    static_cast<OrderView*> (data)->refill ();
}

void
close_handler (gpointer data)
{
    gtk_widget_destroy (static_cast<OrderView*> (data)->window);
}

void
destroy_cb (GtkWidget*, gpointer data)
{
    auto view = static_cast<OrderView*> (data);
    gnc_unregister_gui_component (view->component);
    if (the_view == view)
        the_view = nullptr;
    delete view;
}

GtkWidget*
label (const char* text = "", bool wrap = true)
{
    auto widget = gtk_label_new (text);
    gtk_label_set_xalign (GTK_LABEL (widget), 0);
    gtk_label_set_line_wrap (GTK_LABEL (widget), wrap);
    gtk_label_set_selectable (GTK_LABEL (widget), TRUE);
    return widget;
}

struct Column
{
    const char* title;
    int col;
    bool expand;
};

GtkWidget*
tree (GtkListStore* store, std::initializer_list<Column> columns, int sort_date = -1)
{
    auto view = gtk_tree_view_new_with_model (GTK_TREE_MODEL (store));
    g_object_unref (store);
    for (auto& c : columns)
    {
        auto renderer = gtk_cell_renderer_text_new ();
        if (c.expand)
            g_object_set (renderer, "ellipsize", PANGO_ELLIPSIZE_END, nullptr);
        auto column = gtk_tree_view_column_new_with_attributes (c.title, renderer, "text", c.col, nullptr);
        gtk_tree_view_column_set_sort_column_id (column, c.col == 0 && sort_date >= 0 ? sort_date : c.col);
        gtk_tree_view_column_set_resizable (column, TRUE);
        gtk_tree_view_column_set_expand (column, c.expand);
        gtk_tree_view_append_column (GTK_TREE_VIEW (view), column);
    }
    return view;
}

GtkWidget*
scrolled (GtkWidget* child, int height)
{
    auto window = gtk_scrolled_window_new (nullptr, nullptr);
    gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (window), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type (GTK_SCROLLED_WINDOW (window), GTK_SHADOW_IN);
    gtk_scrolled_window_set_min_content_height (GTK_SCROLLED_WINDOW (window), height);
    gtk_container_add (GTK_CONTAINER (window), child);
    return window;
}

OrderView*
make_view (GtkWindow* parent, QofBook* book)
{
    auto v = new OrderView;
    v->book = book;
    v->window = gtk_window_new (GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title (GTK_WINDOW (v->window), _("Imported Orders"));
    gtk_window_set_transient_for (GTK_WINDOW (v->window), parent);
    gtk_window_set_default_size (GTK_WINDOW (v->window), 900, 680);

    auto box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width (GTK_CONTAINER (box), 12);
    gtk_container_add (GTK_CONTAINER (v->window), box);

    auto tools = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
    v->search = gtk_search_entry_new ();
    gtk_entry_set_placeholder_text (GTK_ENTRY (v->search), _("Search by order number, item, category or account"));
    gtk_box_pack_start (GTK_BOX (tools), v->search, TRUE, TRUE, 0);
    v->only_unmatched = gtk_check_button_new_with_mnemonic (_("Only orders _not matched to a charge"));
    gtk_box_pack_start (GTK_BOX (tools), v->only_unmatched, FALSE, FALSE, 0);
    gtk_box_pack_start (GTK_BOX (box), tools, FALSE, FALSE, 0);

    auto paned = gtk_paned_new (GTK_ORIENTATION_VERTICAL);
    gtk_box_pack_start (GTK_BOX (box), paned, TRUE, TRUE, 0);

    auto top = gtk_box_new (GTK_ORIENTATION_VERTICAL, 4);
    v->store = gtk_list_store_new (N_COLS, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                                   G_TYPE_STRING, G_TYPE_POINTER, G_TYPE_INT64);
    v->list = tree (v->store, {{_("Date"), COL_DATE, false}, {_("Order"), COL_ID, false}, {_("Items"), COL_ITEMS, true},
                               {_("Total"), COL_TOTAL, false}, {_("Charged"), COL_CHARGED, false}},
                    COL_SORT_DATE);
    gtk_tree_view_set_search_column (GTK_TREE_VIEW (v->list), COL_ID);
    gtk_box_pack_start (GTK_BOX (top), scrolled (v->list, 160), TRUE, TRUE, 0);
    v->count = label ("", false);
    gtk_box_pack_start (GTK_BOX (top), v->count, FALSE, FALSE, 0);
    gtk_paned_pack1 (GTK_PANED (paned), top, TRUE, FALSE);

    auto details = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_top (details, 8);
    auto heading = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
    v->title = label ();
    gtk_box_pack_start (GTK_BOX (heading), v->title, TRUE, TRUE, 0);
    v->open_page = gtk_button_new_with_mnemonic (_("_Open the Order's Page"));
    gtk_box_pack_start (GTK_BOX (heading), v->open_page, FALSE, FALSE, 0);
    gtk_box_pack_start (GTK_BOX (details), heading, FALSE, FALSE, 0);
    v->amounts = label ();
    gtk_box_pack_start (GTK_BOX (details), v->amounts, FALSE, FALSE, 0);
    v->payments = label ();
    gtk_box_pack_start (GTK_BOX (details), v->payments, FALSE, FALSE, 0);

    v->items = gtk_list_store_new (N_ITEM_COLS, G_TYPE_STRING, G_TYPE_INT, G_TYPE_STRING, G_TYPE_STRING,
                                   G_TYPE_STRING, G_TYPE_STRING);
    auto items = tree (v->items, {{_("Item"), ITEM_NAME, true}, {_("Quantity"), ITEM_QUANTITY, false},
                                  {_("Price"), ITEM_PRICE, false}, {_("Category"), ITEM_CATEGORY, true},
                                  {_("Account"), ITEM_ACCOUNT, false}});
    gtk_widget_set_tooltip_text (items, _("Double-click an item to open its page in your web browser."));
    gtk_box_pack_start (GTK_BOX (details), scrolled (items, 120), TRUE, TRUE, 0);

    gtk_box_pack_start (GTK_BOX (details), label (_("Charges linked to the order:"), false), FALSE, FALSE, 0);
    v->charges = gtk_list_store_new (N_CHARGE_COLS, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                                     G_TYPE_POINTER);
    auto charges = tree (v->charges, {{_("Date"), CHARGE_DATE, false}, {_("Description"), CHARGE_DESCRIPTION, true},
                                      {_("Account"), CHARGE_ACCOUNT, false}, {_("Amount"), CHARGE_AMOUNT, false}});
    gtk_widget_set_tooltip_text (charges, _("Double-click a charge to open it in its account's register."));
    gtk_box_pack_start (GTK_BOX (details), scrolled (charges, 60), FALSE, FALSE, 0);
    gtk_paned_pack2 (GTK_PANED (paned), details, TRUE, FALSE);

    auto buttons = gtk_button_box_new (GTK_ORIENTATION_HORIZONTAL);
    gtk_button_box_set_layout (GTK_BUTTON_BOX (buttons), GTK_BUTTONBOX_END);
    auto close = gtk_button_new_with_mnemonic (_("_Close"));
    gtk_container_add (GTK_CONTAINER (buttons), close);
    gtk_box_pack_start (GTK_BOX (box), buttons, FALSE, FALSE, 0);

    g_signal_connect (v->search, "search-changed", G_CALLBACK (filter_changed_cb), v);
    g_signal_connect (v->only_unmatched, "toggled", G_CALLBACK (filter_changed_cb), v);
    g_signal_connect (gtk_tree_view_get_selection (GTK_TREE_VIEW (v->list)), "changed",
                      G_CALLBACK (selection_changed_cb), v);
    g_signal_connect (v->open_page, "clicked", G_CALLBACK (open_page_cb), v);
    g_signal_connect (items, "row-activated", G_CALLBACK (item_activated_cb), v);
    g_signal_connect (charges, "row-activated", G_CALLBACK (charge_activated_cb), v);
    g_signal_connect_swapped (close, "clicked", G_CALLBACK (gtk_widget_destroy), v->window);
    g_signal_connect (v->window, "destroy", G_CALLBACK (destroy_cb), v);

    // Kept up to date as orders and transactions change, and closed with the book.
    v->component = gnc_register_gui_component (DIALOG_ORDER_VIEW_CM_CLASS, refresh_handler, close_handler, v);
    gnc_gui_component_set_session (v->component, gnc_get_current_session ());
    gnc_gui_component_watch_entity_type (v->component, GNC_ID_ORDER,
                                         QOF_EVENT_CREATE | QOF_EVENT_MODIFY | QOF_EVENT_DESTROY);
    gnc_gui_component_watch_entity_type (v->component, GNC_ID_TRANS, QOF_EVENT_MODIFY | QOF_EVENT_DESTROY);
    return v;
}

} // namespace

void
gnc_order_view_open (GtkWindow* parent, QofBook* book, GncOrder* order)
{
    if (!book)
        return;
    if (the_view && the_view->book != book)
        gtk_widget_destroy (the_view->window);
    if (!the_view)
    {
        the_view = make_view (parent, book);
        the_view->refill ();
        gtk_widget_show_all (the_view->window);
    }
    if (order)
    {
        // The order is shown even if the search or the check box would hide it.
        gtk_entry_set_text (GTK_ENTRY (the_view->search), "");
        gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (the_view->only_unmatched), FALSE);
        the_view->refill ();
        the_view->select (order);
    }
    gtk_window_present (GTK_WINDOW (the_view->window));
}
