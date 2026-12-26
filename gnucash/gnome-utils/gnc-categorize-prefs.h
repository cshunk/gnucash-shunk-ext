/********************************************************************\
 * gnc-categorize-prefs.h -- The local categorizer's settings file, *
 *                           on the Import page of Preferences.     *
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
 * Modified 2026-12-26: the program to ask for suggestions; ignoring *
 * GnuCash's own guesses.                                           *
\********************************************************************/

#ifndef GNC_CATEGORIZE_PREFS_H
#define GNC_CATEGORIZE_PREFS_H

#include <gtk/gtk.h>

#ifdef __cplusplus
extern "C" {
#endif

/** The preferences group and key that hold the settings file's path. */
#define GNC_PREFS_GROUP_CATEGORIZE "dialogs.import.generic"
#define GNC_PREF_CATEGORIZER_SETTINGS "categorizer-settings"
/** The command line of the program to ask for suggestions; empty for none. */
#define GNC_PREF_CATEGORIZER_PROGRAM "categorizer-program"
/** Whether to leave out the categories GnuCash's own matching guesses for imported transactions. */
#define GNC_PREF_IGNORE_GNUCASH_GUESSES "ignore-gnucash-guesses"

/** The Browse button beside the path: chooses the file and puts its path in the entry beside the
 *  button, which saves it. Found by name from dialog-preferences.glade. */
void gnc_categorize_prefs_browse_cb (GtkButton* button, gpointer user_data);

/** Keeps the settings file and the book's copy of it in step: when a book is opened, and when the
 *  path in Preferences changes to a file that exists. The book's copy is saved with the book, so it
 *  goes to the cloud with it, and is written out to the file on a computer that lacks it. */
void gnc_categorize_init (void);

#ifdef __cplusplus
}
#endif

#endif
