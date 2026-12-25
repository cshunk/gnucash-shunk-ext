/********************************************************************\
 * gnc-categorize-prefs.cpp -- The local categorizer's settings     *
 *                             file, on the Import page of          *
 *                             Preferences.                         *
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

#include "gnc-categorize-prefs.h"

#include <filesystem>
#include <string>

#include <glib/gi18n.h>

#include "gnc-categorize-book.hpp"
#include "gnc-engine.h"
#include "gnc-ui-util.h"
#include "gnc-hooks.h"
#include "gnc-prefs.h"
#include "gnc-session.h"
#include "gnc-ui.h"
#include "qof.h"

static QofLogModule log_module = GNC_MOD_GUI;

namespace
{

/** The entry in the same box as the button. */
GtkEntry*
entry_beside (GtkWidget* button)
{
    GtkEntry* entry = nullptr;
    auto children = gtk_container_get_children (GTK_CONTAINER (gtk_widget_get_parent (button)));
    for (auto node = children; node && !entry; node = g_list_next (node))
        if (GTK_IS_ENTRY (node->data))
            entry = GTK_ENTRY (node->data);
    g_list_free (children);
    return entry;
}

/** The settings file's path from Preferences; empty if none is set. */
std::filesystem::path
settings_file ()
{
    auto text = gnc_prefs_get_string (GNC_PREFS_GROUP_CATEGORIZE, GNC_PREF_CATEGORIZER_SETTINGS);
    std::string utf8 {text ? text : ""};
    g_free (text);
    return std::filesystem::path {std::u8string {utf8.begin (), utf8.end ()}};
}

void
sync_now (QofBook* book)
{
    if (!book)
        return;
    auto result = gnc::categorize::sync_settings (book, settings_file ());
    if (result.message.empty ())
        return;
    if (!result.warning)
    {
        PINFO ("%s", result.message.c_str ());
        return;
    }
    // Not modal, so that it can't block a window that is opening.
    auto dialog = gtk_message_dialog_new (gnc_ui_get_main_window (nullptr), GTK_DIALOG_DESTROY_WITH_PARENT,
                                          GTK_MESSAGE_WARNING, GTK_BUTTONS_CLOSE, "%s",
                                          _("Local categorizer settings"));
    gtk_message_dialog_format_secondary_text (GTK_MESSAGE_DIALOG (dialog), "%s", result.message.c_str ());
    g_signal_connect (dialog, "response", G_CALLBACK (gtk_widget_destroy), nullptr);
    gtk_widget_show (dialog);
}

void
book_opened (QofSession* session, gpointer)
{
    sync_now (qof_session_get_book (session));
}

guint s_pending = 0;

/** The entry in Preferences changes the path as each key is typed: wait until typing stops, and
 *  only follow a path to a file that exists, so that no file is written at a half-typed path. */
gboolean
path_settled (gpointer)
{
    s_pending = 0;
    std::error_code error;
    auto file = settings_file ();
    if (gnc_current_session_exist () && (file.empty () || std::filesystem::is_regular_file (file, error)))
        sync_now (gnc_get_current_book ());
    return G_SOURCE_REMOVE;
}

void
path_changed (gpointer, gchar*, gpointer)
{
    if (s_pending)
        g_source_remove (s_pending);
    s_pending = g_timeout_add_seconds (2, path_settled, nullptr);
}

} // namespace

void
gnc_categorize_init (void)
{
    gnc_hook_add_dangler (HOOK_BOOK_OPENED, (GFunc)book_opened, nullptr, nullptr);
    gnc_prefs_register_cb (GNC_PREFS_GROUP_CATEGORIZE, GNC_PREF_CATEGORIZER_SETTINGS,
                           (gpointer)path_changed, nullptr);
}

void
gnc_categorize_prefs_browse_cb (GtkButton* button, gpointer)
{
    auto entry = entry_beside (GTK_WIDGET (button));
    if (!entry)
        return;

    auto window = gtk_widget_get_toplevel (GTK_WIDGET (button));
    auto dialog = gtk_file_chooser_dialog_new (_("Local Categorizer Settings File"),
                                               GTK_IS_WINDOW (window) ? GTK_WINDOW (window) : nullptr,
                                               GTK_FILE_CHOOSER_ACTION_OPEN,
                                               _("_Cancel"), GTK_RESPONSE_CANCEL,
                                               _("_Open"), GTK_RESPONSE_ACCEPT, nullptr);
    auto chooser = GTK_FILE_CHOOSER (dialog);

    auto json = gtk_file_filter_new ();
    gtk_file_filter_set_name (json, _("JSON files"));
    gtk_file_filter_add_pattern (json, "*.json");
    gtk_file_chooser_add_filter (chooser, json);
    auto all = gtk_file_filter_new ();
    gtk_file_filter_set_name (all, _("All files"));
    gtk_file_filter_add_pattern (all, "*");
    gtk_file_chooser_add_filter (chooser, all);

    auto current = gtk_entry_get_text (entry);
    if (current && *current)
        gtk_file_chooser_set_filename (chooser, current);

    if (gtk_dialog_run (GTK_DIALOG (dialog)) == GTK_RESPONSE_ACCEPT)
    {
        // GTK gives file names in UTF-8 on Windows, and in the file system's encoding elsewhere.
        auto filename = gtk_file_chooser_get_filename (chooser);
        auto text = filename ? g_filename_to_utf8 (filename, -1, nullptr, nullptr, nullptr) : nullptr;
        if (text)
            gtk_entry_set_text (entry, text); // the entry is bound to the setting, which saves it
        g_free (text);
        g_free (filename);
    }
    gtk_widget_destroy (dialog);
}
