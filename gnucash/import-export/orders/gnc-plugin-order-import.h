/********************************************************************\
 * gnc-plugin-order-import.h -- The Import Orders command.          *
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

#ifndef GNC_PLUGIN_ORDER_IMPORT_H
#define GNC_PLUGIN_ORDER_IMPORT_H

#include <gtk/gtk.h>

#include "gnc-plugin.h"

G_BEGIN_DECLS

#define GNC_TYPE_PLUGIN_ORDER_IMPORT (gnc_plugin_order_import_get_type ())
G_DECLARE_FINAL_TYPE (GncPluginOrderImport, gnc_plugin_order_import, GNC, PLUGIN_ORDER_IMPORT, GncPlugin)

#define GNC_PLUGIN_ORDER_IMPORT_NAME "gnc-plugin-order-import"

GncPlugin *gnc_plugin_order_import_new (void);
void gnc_plugin_order_import_create_plugin (void);

/** Asks for order files and imports them into the current book. */
void gnc_order_import_files (GtkWindow *parent);

G_END_DECLS

#endif /* GNC_PLUGIN_ORDER_IMPORT_H */
