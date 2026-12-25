/********************************************************************\
 * dialog-categorizer-rules.hpp -- A window to edit the local       *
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
\********************************************************************/

#ifndef DIALOG_CATEGORIZER_RULES_HPP
#define DIALOG_CATEGORIZER_RULES_HPP

#include <gtk/gtk.h>

#include "qof.h"

/** Shows the Categorizer Rules window for the book's settings (the settings file chosen in
 *  Preferences, or the book's copy), and waits until it is closed. Returns whether the settings
 *  were saved. */
bool gnc_categorizer_rules_dialog (GtkWindow* parent, QofBook* book);

#endif
