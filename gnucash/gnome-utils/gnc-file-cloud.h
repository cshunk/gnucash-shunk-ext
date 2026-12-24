/********************************************************************\
 * gnc-file-cloud.h -- Connects opening, saving and quitting to cloud saving.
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

#ifndef GNC_FILE_CLOUD_H
#define GNC_FILE_CLOUD_H

#include <gtk/gtk.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Start following which book is open and when it is saved. While cloud saving is off, which it is
 *  unless a store has been set up, nothing here does anything. */
void gnc_file_cloud_init (void);

/** Replace a local book file with the store's version if that is newer, telling the user about
 *  anything that they need to know.
 *
 *  Call it when this GnuCash holds the file's lock, or when there is no such file. A file opened
 *  read-only is left alone if it is locked.
 *
 *  @param path The local file.
 *  @return FALSE if the store couldn't be used and the user chose not to open the local file. */
gboolean gnc_file_cloud_fetch_newer (GtkWindow *parent, const char *path, gboolean is_readonly);

/** Say whether the saves that follow are made by auto-save rather than by the user. */
void gnc_file_cloud_set_auto_save (gboolean auto_save);

/** Whether the open file has saved changes that haven't reached the store. */
gboolean gnc_file_cloud_is_pending (void);

/** Upload pending changes now, in the background. */
void gnc_file_cloud_save_now (void);

/** Before leaving the open file, finish an upload that the user asked for, or if changes are pending,
 *  ask whether to upload them.
 *
 *  @param can_cancel Whether the user can choose to stay.
 *  @return FALSE if the user chose to stay. */
gboolean gnc_file_cloud_query_upload (GtkWindow *parent, gboolean can_cancel);

/** Stop looking after the open file, once the user has decided to leave it. Changes that are still
 *  pending are found again the next time it is opened. */
void gnc_file_cloud_forget (void);

/** Let the user choose a file in the store and a folder on this computer for it, then open it there,
 *  downloading it if needed. */
void gnc_file_cloud_open_from_cloud (GtkWindow *parent);

/** Open the store's file of that name in a folder on this computer, downloading it if this computer
 *  doesn't have it there, or has an older version.
 *
 *  @return FALSE if it wasn't opened. */
gboolean gnc_file_cloud_open_in_folder (GtkWindow *parent, const char *name, const char *folder);

/** Set up the Cloud page of Preferences when it is shown. It is called by GtkBuilder. */
void gnc_file_cloud_prefs_realize_cb (GtkWidget *page, gpointer dialog);

#ifdef __cplusplus
}
#endif

#endif
