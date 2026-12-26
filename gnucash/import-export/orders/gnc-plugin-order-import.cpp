/********************************************************************\
 * gnc-plugin-order-import.cpp -- The Import Orders command.        *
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

#include <exception>
#include <set>
#include <string>

#include <glib/gi18n.h>

#include "gnc-plugin-order-import.h"
#include "gnc-order-book.hpp"
#include "gnc-order-files.hpp"
#include "gnc-order-match.hpp"
#include "import-categorize.hpp"
#include "dialog-order-view.hpp"

#include "dialog-utils.h"
#include "gnc-file.h"
#include "gnc-gui-query.h"
#include "gnc-main-window.h"
#include "gnc-plugin-manager.h"
#include "gnc-session.h"
#include "gnc-ui-util.h"

static QofLogModule log_module = G_LOG_DOMAIN;

/* The folder last used is shared with the CSV importer, since order files are CSV files. */
#define GNC_PREFS_GROUP "dialogs.import.csv"

static void gnc_plugin_order_import_cmd (GSimpleAction *simple, GVariant *parameter, gpointer user_data);
static void gnc_plugin_order_view_cmd (GSimpleAction *simple, GVariant *parameter, gpointer user_data);

#define PLUGIN_ACTIONS_NAME "gnc-plugin-order-import-actions"
#define PLUGIN_UI_FILENAME "gnc-plugin-order-import.ui"

static GActionEntry gnc_plugin_actions[] = {
    {"OrderImportAction", gnc_plugin_order_import_cmd, nullptr, nullptr, nullptr},
    {"OrderViewAction", gnc_plugin_order_view_cmd, nullptr, nullptr, nullptr},
};
static guint gnc_plugin_n_actions = G_N_ELEMENTS (gnc_plugin_actions);

static const gchar *gnc_plugin_load_ui_items[] = {
    "FilePlaceholder1",
    "ToolsPlaceholder1",
    nullptr,
};

struct _GncPluginOrderImport
{
    GncPlugin gnc_plugin;
};

G_DEFINE_TYPE (GncPluginOrderImport, gnc_plugin_order_import, GNC_TYPE_PLUGIN)

GncPlugin *
gnc_plugin_order_import_new (void)
{
    return GNC_PLUGIN (g_object_new (GNC_TYPE_PLUGIN_ORDER_IMPORT, nullptr));
}

static void
gnc_plugin_order_import_class_init (GncPluginOrderImportClass *klass)
{
    GncPluginClass *plugin_class = GNC_PLUGIN_CLASS (klass);

    plugin_class->plugin_name = GNC_PLUGIN_ORDER_IMPORT_NAME;
    plugin_class->actions_name = PLUGIN_ACTIONS_NAME;
    plugin_class->actions = gnc_plugin_actions;
    plugin_class->n_actions = gnc_plugin_n_actions;
    plugin_class->ui_filename = PLUGIN_UI_FILENAME;
    plugin_class->ui_updates = gnc_plugin_load_ui_items;
}

static void
gnc_plugin_order_import_init (GncPluginOrderImport *plugin)
{
}

void
gnc_plugin_order_import_create_plugin (void)
{
    gnc_plugin_manager_add_plugin (gnc_plugin_manager_get (), gnc_plugin_order_import_new ());
}

static void
gnc_plugin_order_import_cmd (GSimpleAction *simple, GVariant *parameter, gpointer user_data)
{
    auto data = static_cast<GncMainWindowActionData *> (user_data);
    gnc_order_import_files (GTK_WINDOW (data->window));
}

static void
gnc_plugin_order_view_cmd (GSimpleAction *simple, GVariant *parameter, gpointer user_data)
{
    auto data = static_cast<GncMainWindowActionData *> (user_data);
    gnc_order_view_open (GTK_WINDOW (data->window), gnc_get_current_book (), nullptr);
}

void
gnc_order_import_files (GtkWindow *parent)
{
    auto filter = gtk_file_filter_new ();
    gtk_file_filter_set_name (filter, _("Order files (*.csv)"));
    gtk_file_filter_add_pattern (filter, "*.[cC][sS][vV]");
    auto filters = g_list_prepend (nullptr, filter);
    auto default_dir = gnc_get_default_directory (GNC_PREFS_GROUP);
    auto files = gnc_file_dialog_multi (parent, _("Select order files to import"), filters, default_dir,
                                        GNC_FILE_DIALOG_IMPORT);
    g_free (default_dir);
    if (!files)
        return;
    {
        auto dir = g_path_get_dirname (static_cast<char *> (files->data));
        gnc_set_default_directory (GNC_PREFS_GROUP, dir);
        g_free (dir);
    }

    auto book = gnc_get_current_book ();
    gnc::orders::ImportSummary summary;
    std::string failures;
    std::set<std::string> sellers;
    for (auto node = files; node; node = node->next)
    {
        auto name = static_cast<char *> (node->data);
        try
        {
            // GLib's file names are UTF-8.
            std::filesystem::path path {std::u8string {reinterpret_cast<const char8_t *> (name)}};
            auto file = gnc::orders::read_order_file (path);
            PINFO ("%s: %s, %zu orders", name, file.format.c_str (), file.orders.size ());
            summary += gnc::orders::import_orders (book, file, gnc_default_currency ());
            sellers.insert (file.seller);
        }
        catch (const std::exception &error)
        {
            auto base = g_path_get_basename (name);
            failures += std::string {base} + ": " + error.what () + "\n";
            g_free (base);
        }
    }
    g_slist_free_full (files, g_free);

    // Charges already in the book are linked to the orders they paid.
    if (!sellers.empty ())
    {
        try
        {
            auto settings = categorizer_settings (book);
            gnc::orders::MatchOptions options;
            options.days = settings.order_days;
            for (auto& seller : settings.sellers)
                if (sellers.contains (seller.name))
                    summary.linked += gnc::orders::link_existing (book, seller.name, seller.words, options);
        }
        catch (const std::exception &error)
        {
            failures += std::string {_("Linking the orders to charges in the book failed: ")} + error.what () + "\n";
        }
    }

    auto text = summary.text ();
    if (!failures.empty ())
    {
        if (summary.added || summary.updated || summary.unchanged)
            failures = text + "\n" + failures;
        gnc_error_dialog (parent, "%s", failures.c_str ());
    }
    else
        gnc_info_dialog (parent, "%s", text.c_str ());
}
