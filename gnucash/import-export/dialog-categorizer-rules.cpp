/********************************************************************\
 * dialog-categorizer-rules.cpp -- A window to edit the local       *
 *                                 categorizer's rules.             *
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
 * Modified 2026-12-26: rules on the items of imported orders.      *
\********************************************************************/

#include <config.h>

#include "dialog-categorizer-rules.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include <glib/gi18n.h>

#include "Account.h"
#include "gnc-account-sel.h"
#include "gnc-categorize-book.hpp"
#include "gnc-categorize-rules.hpp"
#include "gnc-categorize-settings.hpp"
#include "gnc-categorize-text.hpp"
#include "gnc-gui-query.h"
#include "gnc-order-match.hpp"
#include "gnc-ui.h"
#include "import-categorize.hpp"

namespace cat = gnc::categorize;

static QofLogModule log_module = GNC_MOD_IMPORT;

namespace
{

enum
{
    COL_KIND,
    COL_TEXT,
    COL_ACCOUNT,
    COL_INDEX,
    N_COLS
};

const char*
kind_label (cat::RuleKind kind)
{
    switch (kind)
    {
    case cat::RuleKind::keyword:
        return _("Keyword");
    case cat::RuleKind::pattern:
        return _("Pattern");
    case cat::RuleKind::item:
        return _("Order item");
    default:
        return _("Business name");
    }
}

const char*
kind_help (cat::RuleKind kind)
{
    switch (kind)
    {
    case cat::RuleKind::keyword:
        return _("A keyword is a hint: a transaction containing it as whole words gets the account, but as "
                 "doubtful, below the threshold.");
    case cat::RuleKind::pattern:
        return _("A pattern matches part of the bank's text, ignoring spaces and capitals: * matches any text, "
                 "? one character, and [...] one of a set of characters, such as [0-9].");
    case cat::RuleKind::item:
        return _("An order item rule is for charges matched to imported orders, such as Amazon's: an item whose "
                 "name contains its words, one after another, goes to that account, unless the item already has "
                 "one. The charge gets the account of most of its order's items.");
    default:
        return _("A business name means one account: a transaction containing its words, one after another, "
                 "gets that account. Numbers count, so \"****1234 Bank\" can tell one of your accounts from "
                 "another.");
    }
}

std::string
folded (const std::string& text)
{
    auto fold = g_utf8_casefold (text.c_str (), -1);
    std::string result {fold};
    g_free (fold);
    return result;
}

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

/** A past transaction as the rules compare it. */
struct PastText
{
    std::vector<std::string> tokens;
    std::u32string stripped;
    std::string account;
};

struct RulesWindow
{
    QofBook* book = nullptr;
    cat::AccountNames accounts {{}};
    std::string loaded;
    cat::EditSettings original;
    cat::EditSettings edit;
    std::optional<std::vector<PastText>> past;
    /** The imported orders' items, as their words and their account ("" if none yet). */
    std::optional<std::vector<std::pair<std::vector<std::string>, std::string>>> items;

    GtkWidget* dialog = nullptr;
    GtkWidget* view = nullptr;
    GtkWidget* search = nullptr;
    GtkWidget* count = nullptr;
    GtkWidget* threshold = nullptr;
    GtkListStore* store = nullptr;

    const std::vector<PastText>& past_texts ()
    {
        if (!past)
        {
            past.emplace ();
            for (auto& t : cat::past_transactions (book, nullptr))
            {
                auto text = cat::entry_text (t.entry);
                past->push_back ({cat::tokens (text), cat::to_u32 (cat::strip (text)), t.account});
            }
        }
        return *past;
    }

    const std::vector<std::pair<std::vector<std::string>, std::string>>& order_items ()
    {
        if (!items)
        {
            items.emplace ();
            for (auto order : gnc::orders::imported_orders (book))
                for (auto& item : gnc::orders::order_details (order).items)
                {
                    std::string account;
                    if (item.account)
                    {
                        auto name = gnc_account_get_full_name (item.account);
                        account = name;
                        g_free (name);
                    }
                    items->emplace_back (cat::tokens (item.name), account);
                }
        }
        return *items;
    }

    void refill ()
    {
        auto wanted = folded (gtk_entry_get_text (GTK_ENTRY (search)));
        gtk_list_store_clear (store);
        int shown = 0;
        for (std::size_t i = 0; i < edit.rules.size (); ++i)
        {
            auto& rule = edit.rules[i];
            auto kind = kind_label (rule.kind);
            if (!wanted.empty () && folded (rule.text).find (wanted) == std::string::npos
                && folded (rule.account).find (wanted) == std::string::npos && folded (kind).find (wanted) == std::string::npos)
                continue;
            auto account = accounts.contains (rule.account) ? rule.account
                                                            : printed (_("%s (not in this book)"), rule.account.c_str ());
            GtkTreeIter iter;
            gtk_list_store_insert_with_values (store, &iter, -1, COL_KIND, kind, COL_TEXT, rule.text.c_str (),
                                               COL_ACCOUNT, account.c_str (), COL_INDEX, static_cast<gint> (i), -1);
            ++shown;
        }
        int all = edit.rules.size ();
        auto text = shown == all ? printed (ngettext ("%d rule", "%d rules", all), all)
                                 : printed (ngettext ("%d of %d rule shown", "%d of %d rules shown", all), shown, all);
        gtk_label_set_text (GTK_LABEL (count), text.c_str ());
    }

    std::vector<std::size_t> selected ()
    {
        std::vector<std::size_t> result;
        auto selection = gtk_tree_view_get_selection (GTK_TREE_VIEW (view));
        GtkTreeModel* model;
        auto rows = gtk_tree_selection_get_selected_rows (selection, &model);
        for (auto node = rows; node; node = node->next)
        {
            GtkTreeIter iter;
            if (gtk_tree_model_get_iter (model, &iter, static_cast<GtkTreePath*> (node->data)))
            {
                gint index;
                gtk_tree_model_get (model, &iter, COL_INDEX, &index, -1);
                result.push_back (index);
            }
        }
        g_list_free_full (rows, (GDestroyNotify) gtk_tree_path_free);
        std::sort (result.begin (), result.end ());
        return result;
    }

    /** The settings as the window shows them, with the threshold as it was unless it was changed. */
    cat::EditSettings current ()
    {
        auto settings = edit;
        auto shown = gtk_spin_button_get_value (GTK_SPIN_BUTTON (threshold));
        if (std::fabs (shown - original.threshold) >= 0.005)
            settings.threshold = shown;
        return settings;
    }
};

/** Which past transactions a rule matches, by account. */
std::string
matches_text (RulesWindow& w, const cat::EditRule& rule)
{
    std::map<std::string, int> by_account;
    int total = 0;
    if (rule.kind == cat::RuleKind::pattern)
    {
        cat::Pattern pattern {rule.text};
        if (pattern.empty ())
            return _("This pattern would match everything.");
        for (auto& past : w.past_texts ())
            if (pattern.found_in (past.stripped))
                ++by_account[past.account], ++total;
    }
    else if (rule.kind == cat::RuleKind::item)
    {
        auto wanted = cat::joined (rule.text);
        if (wanted.empty ())
            return _("A rule needs at least one letter or digit.");
        for (auto& [words, account] : w.order_items ())
            if (cat::has_words (words, wanted))
                ++by_account[account.empty () ? _("(no account yet)") : account], ++total;
        if (total == 0)
            return _("It matches none of the items of this book's imported orders.");
    }
    else
    {
        auto wanted = cat::joined (rule.text);
        if (wanted.empty ())
            return _("A rule needs at least one letter or digit.");
        for (auto& past : w.past_texts ())
            if (cat::has_words (past.tokens, wanted))
                ++by_account[past.account], ++total;
    }
    if (total == 0)
        return _("It matches none of this book's past transactions that have a category.");
    std::vector<std::pair<std::string, int>> counts {by_account.begin (), by_account.end ()};
    std::stable_sort (counts.begin (), counts.end (), [](auto& a, auto& b) { return a.second > b.second; });
    std::string where;
    for (std::size_t i = 0; i < counts.size () && i < 3; ++i)
        where += printed ("\n    %s: %d", counts[i].first.c_str (), counts[i].second);
    if (counts.size () > 3)
        where += printed (ngettext ("\n    and %d other account", "\n    and %d other accounts", counts.size () - 3),
                          static_cast<int> (counts.size () - 3));
    return printed (ngettext ("It matches %d past transaction in this book:", "It matches %d past transactions in this book:",
                              total),
                    total)
           + where;
}

struct RuleDialog
{
    RulesWindow* window;
    GtkWidget* kind;
    GtkWidget* text;
    GtkWidget* account;
    GtkWidget* help;
    GtkWidget* matches;

    cat::EditRule rule () const
    {
        cat::EditRule rule;
        rule.kind = static_cast<cat::RuleKind> (std::max (0, gtk_combo_box_get_active (GTK_COMBO_BOX (kind))));
        rule.text = gtk_entry_get_text (GTK_ENTRY (text));
        auto first = rule.text.find_first_not_of (" \t");
        rule.text = first == std::string::npos ? "" : rule.text.substr (first, rule.text.find_last_not_of (" \t") - first + 1);
        if (auto acc = gnc_account_sel_get_account (GNC_ACCOUNT_SEL (account)))
        {
            auto name = gnc_account_get_full_name (acc);
            rule.account = name;
            g_free (name);
        }
        return rule;
    }
};

void
rule_changed_cb (GtkWidget*, gpointer data)
{
    auto d = static_cast<RuleDialog*> (data);
    auto rule = d->rule ();
    gtk_label_set_text (GTK_LABEL (d->help), kind_help (rule.kind));
    gtk_label_set_text (GTK_LABEL (d->matches), rule.text.empty () ? "" : matches_text (*d->window, rule).c_str ());
}

/** Asks for a rule, starting from start. Nothing if cancelled. */
std::optional<cat::EditRule>
edit_rule (RulesWindow& w, const cat::EditRule& start, bool adding)
{
    auto dialog = gtk_dialog_new_with_buttons (adding ? _("Add a Categorizer Rule") : _("Edit a Categorizer Rule"),
                                               GTK_WINDOW (w.dialog),
                                               static_cast<GtkDialogFlags> (GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT),
                                               _("_Cancel"), GTK_RESPONSE_CANCEL, adding ? _("_Add") : _("_OK"),
                                               GTK_RESPONSE_ACCEPT, nullptr);
    gtk_dialog_set_default_response (GTK_DIALOG (dialog), GTK_RESPONSE_ACCEPT);
    gtk_window_set_default_size (GTK_WINDOW (dialog), 520, -1);
    auto grid = gtk_grid_new ();
    gtk_grid_set_row_spacing (GTK_GRID (grid), 6);
    gtk_grid_set_column_spacing (GTK_GRID (grid), 12);
    gtk_container_set_border_width (GTK_CONTAINER (grid), 12);
    gtk_box_pack_start (GTK_BOX (gtk_dialog_get_content_area (GTK_DIALOG (dialog))), grid, TRUE, TRUE, 0);

    RuleDialog d {&w, gtk_combo_box_text_new (), gtk_entry_new (), gnc_account_sel_new (), gtk_label_new (nullptr),
                  gtk_label_new (nullptr)};
    for (auto kind : {cat::RuleKind::business, cat::RuleKind::keyword, cat::RuleKind::pattern, cat::RuleKind::item})
        gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (d.kind), kind_label (kind));
    gtk_combo_box_set_active (GTK_COMBO_BOX (d.kind), static_cast<int> (start.kind));
    gtk_entry_set_text (GTK_ENTRY (d.text), start.text.c_str ());
    gtk_entry_set_activates_default (GTK_ENTRY (d.text), TRUE);
    gtk_widget_set_hexpand (d.text, TRUE);
    if (!start.account.empty ())
        if (auto acc = gnc_account_lookup_by_full_name (gnc_book_get_root_account (w.book), start.account.c_str ()))
            gnc_account_sel_set_account (GNC_ACCOUNT_SEL (d.account), acc, FALSE);
    for (auto label : {d.help, d.matches})
    {
        gtk_label_set_line_wrap (GTK_LABEL (label), TRUE);
        gtk_label_set_xalign (GTK_LABEL (label), 0);
        gtk_label_set_max_width_chars (GTK_LABEL (label), 60);
    }
    gtk_label_set_selectable (GTK_LABEL (d.matches), TRUE);

    int row = 0;
    auto add_row = [&](const char* mnemonic, GtkWidget* widget) {
        auto label = gtk_label_new_with_mnemonic (mnemonic);
        gtk_label_set_xalign (GTK_LABEL (label), 0);
        gtk_label_set_mnemonic_widget (GTK_LABEL (label), widget);
        gtk_grid_attach (GTK_GRID (grid), label, 0, row, 1, 1);
        gtk_grid_attach (GTK_GRID (grid), widget, 1, row++, 1, 1);
    };
    add_row (_("_Kind:"), d.kind);
    add_row (_("_Text:"), d.text);
    add_row (_("_Account:"), d.account);
    gtk_grid_attach (GTK_GRID (grid), d.help, 0, row++, 2, 1);
    gtk_grid_attach (GTK_GRID (grid), d.matches, 0, row++, 2, 1);

    g_signal_connect (d.kind, "changed", G_CALLBACK (rule_changed_cb), &d);
    g_signal_connect (d.text, "changed", G_CALLBACK (rule_changed_cb), &d);
    rule_changed_cb (nullptr, &d);
    gtk_widget_show_all (dialog);
    gtk_widget_grab_focus (d.text);

    std::optional<cat::EditRule> result;
    while (gtk_dialog_run (GTK_DIALOG (dialog)) == GTK_RESPONSE_ACCEPT)
    {
        auto rule = d.rule ();
        if (rule.text.empty ())
            gnc_error_dialog (GTK_WINDOW (dialog), "%s", _("Enter the rule's text."));
        else if (rule.account.empty ())
            gnc_error_dialog (GTK_WINDOW (dialog), "%s", _("Choose the account the rule is for."));
        else
        {
            result = rule;
            break;
        }
    }
    gtk_widget_destroy (dialog);
    return result;
}

void
search_changed_cb (GtkSearchEntry*, gpointer data)
{
    static_cast<RulesWindow*> (data)->refill ();
}

void
add_cb (GtkButton*, gpointer data)
{
    auto w = static_cast<RulesWindow*> (data);
    if (auto rule = edit_rule (*w, {cat::RuleKind::business, gtk_entry_get_text (GTK_ENTRY (w->search)), ""}, true))
    {
        w->edit.rules.push_back (*rule);
        w->refill ();
    }
}

void
edit_selected (RulesWindow* w)
{
    auto indexes = w->selected ();
    if (indexes.empty ())
        return;
    auto index = indexes.front ();
    if (auto rule = edit_rule (*w, w->edit.rules[index], false))
    {
        w->edit.rules[index] = *rule;
        w->refill ();
    }
}

void
edit_cb (GtkButton*, gpointer data)
{
    edit_selected (static_cast<RulesWindow*> (data));
}

void
row_activated_cb (GtkTreeView*, GtkTreePath*, GtkTreeViewColumn*, gpointer data)
{
    edit_selected (static_cast<RulesWindow*> (data));
}

void
delete_cb (GtkButton*, gpointer data)
{
    auto w = static_cast<RulesWindow*> (data);
    auto indexes = w->selected ();
    for (auto it = indexes.rbegin (); it != indexes.rend (); ++it)
        w->edit.rules.erase (w->edit.rules.begin () + *it);
    if (!indexes.empty ())
        w->refill ();
}

GtkWidget*
wrapped_label (const std::string& text)
{
    auto label = gtk_label_new (text.c_str ());
    gtk_label_set_line_wrap (GTK_LABEL (label), TRUE);
    gtk_label_set_xalign (GTK_LABEL (label), 0);
    gtk_label_set_selectable (GTK_LABEL (label), TRUE);
    return label;
}

std::string
listed (const std::vector<std::string>& problems)
{
    std::string text;
    for (std::size_t i = 0; i < problems.size () && i < 10; ++i)
        text += "• " + problems[i] + "\n";
    if (problems.size () > 10)
        text += printed (ngettext ("…and %d more.", "…and %d more.", problems.size () - 10),
                         static_cast<int> (problems.size () - 10));
    return text;
}

} // namespace

bool
gnc_categorizer_rules_dialog (GtkWindow* parent, QofBook* book)
{
    g_return_val_if_fail (book, false);
    RulesWindow w;
    w.book = book;
    w.accounts = cat::AccountNames {cat::account_names (book), cat::account_separator ()};
    auto file = categorizer_settings_file ();
    auto synced = cat::sync_settings (book, file);
    w.loaded = synced.settings.value_or (std::string {});
    try
    {
        w.original = cat::edit_settings (w.loaded, w.accounts);
    }
    catch (const std::exception& error)
    {
        gnc_error_dialog (parent, "%s", error.what ());
        return false;
    }
    w.edit = w.original;

    w.dialog = gtk_dialog_new_with_buttons (_("Categorizer Rules"), parent,
                                            static_cast<GtkDialogFlags> (GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT),
                                            _("_Cancel"), GTK_RESPONSE_CANCEL, _("_Save"), GTK_RESPONSE_ACCEPT, nullptr);
    gtk_window_set_default_size (GTK_WINDOW (w.dialog), 780, 560);
    auto box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width (GTK_CONTAINER (box), 12);
    gtk_box_pack_start (GTK_BOX (gtk_dialog_get_content_area (GTK_DIALOG (w.dialog))), box, TRUE, TRUE, 0);

    auto shown_file = file.u8string ();
    gtk_box_pack_start (GTK_BOX (box),
                        wrapped_label (file.empty ()
                                       ? std::string {_("No settings file is chosen in Preferences, so these rules are kept "
                                                        "in the book. Save the book to keep them.")}
                                       : printed (_("These rules are kept in the settings file %s, and a copy in the book."),
                                                  std::string {shown_file.begin (), shown_file.end ()}.c_str ())),
                        FALSE, FALSE, 0);
    if (!synced.message.empty ())
        gtk_box_pack_start (GTK_BOX (box), wrapped_label (synced.message), FALSE, FALSE, 0);
    auto problems = cat::read_settings (w.loaded, w.accounts).problems;
    if (!problems.empty ())
        gtk_box_pack_start (GTK_BOX (box), wrapped_label (_("Mistakes in the settings:") + std::string {"\n"} + listed (problems)),
                            FALSE, FALSE, 0);

    auto threshold_row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
    auto threshold_label = gtk_label_new_with_mnemonic (_("_Threshold:"));
    w.threshold = gtk_spin_button_new_with_range (0.01, 1.0, 0.01);
    gtk_spin_button_set_digits (GTK_SPIN_BUTTON (w.threshold), 2);
    gtk_spin_button_set_value (GTK_SPIN_BUTTON (w.threshold), w.original.threshold);
    gtk_label_set_mnemonic_widget (GTK_LABEL (threshold_label), w.threshold);
    gtk_box_pack_start (GTK_BOX (threshold_row), threshold_label, FALSE, FALSE, 0);
    gtk_box_pack_start (GTK_BOX (threshold_row), w.threshold, FALSE, FALSE, 0);
    gtk_box_pack_start (GTK_BOX (threshold_row),
                        wrapped_label (_("Suggestions at least this sure are used as they are; less sure ones are "
                                         "marked as doubtful.")),
                        TRUE, TRUE, 0);
    gtk_box_pack_start (GTK_BOX (box), threshold_row, FALSE, FALSE, 0);

    auto tools = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
    w.search = gtk_search_entry_new ();
    gtk_entry_set_placeholder_text (GTK_ENTRY (w.search), _("Search the rules"));
    gtk_box_pack_start (GTK_BOX (tools), w.search, TRUE, TRUE, 0);
    auto add = gtk_button_new_with_mnemonic (_("_Add…"));
    auto edit = gtk_button_new_with_mnemonic (_("_Edit…"));
    auto remove = gtk_button_new_with_mnemonic (_("_Delete"));
    for (auto button : {add, edit, remove})
        gtk_box_pack_start (GTK_BOX (tools), button, FALSE, FALSE, 0);
    gtk_box_pack_start (GTK_BOX (box), tools, FALSE, FALSE, 0);

    w.store = gtk_list_store_new (N_COLS, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_INT);
    w.view = gtk_tree_view_new_with_model (GTK_TREE_MODEL (w.store));
    g_object_unref (w.store);
    struct Column { const char* title; int col; };
    for (auto [title, col] : {Column {_("Kind"), COL_KIND}, Column {_("Text"), COL_TEXT}, Column {_("Account"), COL_ACCOUNT}})
    {
        auto renderer = gtk_cell_renderer_text_new ();
        auto column = gtk_tree_view_column_new_with_attributes (title, renderer, "text", col, nullptr);
        gtk_tree_view_column_set_sort_column_id (column, col);
        gtk_tree_view_column_set_resizable (column, TRUE);
        gtk_tree_view_append_column (GTK_TREE_VIEW (w.view), column);
    }
    gtk_tree_selection_set_mode (gtk_tree_view_get_selection (GTK_TREE_VIEW (w.view)), GTK_SELECTION_MULTIPLE);
    gtk_tree_view_set_search_column (GTK_TREE_VIEW (w.view), COL_TEXT);
    auto scrolled = gtk_scrolled_window_new (nullptr, nullptr);
    gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scrolled), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type (GTK_SCROLLED_WINDOW (scrolled), GTK_SHADOW_IN);
    gtk_container_add (GTK_CONTAINER (scrolled), w.view);
    gtk_box_pack_start (GTK_BOX (box), scrolled, TRUE, TRUE, 0);

    w.count = gtk_label_new (nullptr);
    gtk_label_set_xalign (GTK_LABEL (w.count), 0);
    gtk_box_pack_start (GTK_BOX (box), w.count, FALSE, FALSE, 0);

    g_signal_connect (w.search, "search-changed", G_CALLBACK (search_changed_cb), &w);
    g_signal_connect (add, "clicked", G_CALLBACK (add_cb), &w);
    g_signal_connect (edit, "clicked", G_CALLBACK (edit_cb), &w);
    g_signal_connect (remove, "clicked", G_CALLBACK (delete_cb), &w);
    g_signal_connect (w.view, "row-activated", G_CALLBACK (row_activated_cb), &w);
    w.refill ();
    gtk_widget_show_all (w.dialog);

    bool saved = false;
    while (true)
    {
        auto response = gtk_dialog_run (GTK_DIALOG (w.dialog));
        auto settings = w.current ();
        if (response != GTK_RESPONSE_ACCEPT)
        {
            if (settings == w.original
                || gnc_verify_dialog (GTK_WINDOW (w.dialog), FALSE, "%s", _("Discard your changes to the categorizer rules?")))
                break;
            continue;
        }
        if (settings == w.original)
            break;
        auto mistakes = cat::check_settings (settings, w.accounts);
        if (!mistakes.empty ())
        {
            gnc_error_dialog (GTK_WINDOW (w.dialog), "%s",
                              (_("The rules weren't saved, because of these mistakes:") + std::string {"\n"}
                               + listed (mistakes)).c_str ());
            continue;
        }
        try
        {
            auto json = cat::settings_json (w.loaded, settings);
            auto result = cat::save_settings (book, file, w.loaded, json);
            if (!result.saved)
            {
                gnc_error_dialog (GTK_WINDOW (w.dialog), "%s", result.message.c_str ());
                continue;
            }
            PINFO ("Categorizer settings saved: %zu rules", settings.rules.size ());
            saved = true;
            break;
        }
        catch (const std::exception& error)
        {
            gnc_error_dialog (GTK_WINDOW (w.dialog), "%s", error.what ());
        }
    }
    gtk_widget_destroy (w.dialog);
    return saved;
}
