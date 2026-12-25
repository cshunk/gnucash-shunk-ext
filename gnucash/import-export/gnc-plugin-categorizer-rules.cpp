/********************************************************************\
 * gnc-plugin-categorizer-rules.cpp -- The Categorizer Rules        *
 *                                     command.                     *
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

#include <glib/gi18n.h>

#include "gnc-plugin-categorizer-rules.h"
#include "dialog-categorizer-rules.hpp"

#include "gnc-main-window.h"
#include "gnc-plugin-manager.h"
#include "gnc-session.h"
#include "gnc-ui-util.h"

static void gnc_plugin_categorizer_rules_cmd (GSimpleAction *simple, GVariant *parameter, gpointer user_data);

#define PLUGIN_ACTIONS_NAME "gnc-plugin-categorizer-rules-actions"
#define PLUGIN_UI_FILENAME "gnc-plugin-categorizer-rules.ui"

static GActionEntry gnc_plugin_actions[] = {
    {"CategorizerRulesAction", gnc_plugin_categorizer_rules_cmd, nullptr, nullptr, nullptr},
};
static guint gnc_plugin_n_actions = G_N_ELEMENTS (gnc_plugin_actions);

static const gchar *gnc_plugin_load_ui_items[] = {
    "ToolsPlaceholder1",
    nullptr,
};

struct _GncPluginCategorizerRules
{
    GncPlugin gnc_plugin;
};

G_DEFINE_TYPE (GncPluginCategorizerRules, gnc_plugin_categorizer_rules, GNC_TYPE_PLUGIN)

GncPlugin *
gnc_plugin_categorizer_rules_new (void)
{
    return GNC_PLUGIN (g_object_new (GNC_TYPE_PLUGIN_CATEGORIZER_RULES, nullptr));
}

static void
gnc_plugin_categorizer_rules_class_init (GncPluginCategorizerRulesClass *klass)
{
    GncPluginClass *plugin_class = GNC_PLUGIN_CLASS (klass);

    plugin_class->plugin_name = GNC_PLUGIN_CATEGORIZER_RULES_NAME;
    plugin_class->actions_name = PLUGIN_ACTIONS_NAME;
    plugin_class->actions = gnc_plugin_actions;
    plugin_class->n_actions = gnc_plugin_n_actions;
    plugin_class->ui_filename = PLUGIN_UI_FILENAME;
    plugin_class->ui_updates = gnc_plugin_load_ui_items;
}

static void
gnc_plugin_categorizer_rules_init (GncPluginCategorizerRules *plugin)
{
}

void
gnc_plugin_categorizer_rules_create_plugin (void)
{
    gnc_plugin_manager_add_plugin (gnc_plugin_manager_get (), gnc_plugin_categorizer_rules_new ());
}

static void
gnc_plugin_categorizer_rules_cmd (GSimpleAction *simple, GVariant *parameter, gpointer user_data)
{
    auto data = static_cast<GncMainWindowActionData *> (user_data);
    gnc_categorizer_rules_dialog (GTK_WINDOW (data->window), gnc_get_current_book ());
}
