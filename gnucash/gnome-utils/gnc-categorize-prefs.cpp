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

#include <glib/gi18n.h>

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

} // namespace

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
