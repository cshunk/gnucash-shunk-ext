/********************************************************************\
 * gnc-plugin-categorizer-rules.h -- The Categorizer Rules command. *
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

#ifndef GNC_PLUGIN_CATEGORIZER_RULES_H
#define GNC_PLUGIN_CATEGORIZER_RULES_H

#include <gtk/gtk.h>

#include "gnc-plugin.h"

G_BEGIN_DECLS

#define GNC_TYPE_PLUGIN_CATEGORIZER_RULES (gnc_plugin_categorizer_rules_get_type ())
G_DECLARE_FINAL_TYPE (GncPluginCategorizerRules, gnc_plugin_categorizer_rules, GNC, PLUGIN_CATEGORIZER_RULES, GncPlugin)

#define GNC_PLUGIN_CATEGORIZER_RULES_NAME "gnc-plugin-categorizer-rules"

GncPlugin *gnc_plugin_categorizer_rules_new (void);
void gnc_plugin_categorizer_rules_create_plugin (void);


G_END_DECLS

#endif /* GNC_PLUGIN_CATEGORIZER_RULES_H */
