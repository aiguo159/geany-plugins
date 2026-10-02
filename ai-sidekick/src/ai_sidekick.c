/*
 *      ai_sidekick.c
 *
 *      Copyright 2025 Your Name <your.email@example.com>
 *
 *      This program is free software; you can redistribute it and/or modify
 *      it under the terms of the GNU General Public License as published by
 *      the Free Software Foundation; either version 2 of the License, or
 *      (at your option) any later version.
 *
 *      This program is distributed in the hope that it will be useful,
 *      but WITHOUT ANY WARRANTY; without even the implied warranty of
 *      MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *      GNU General Public License for more details.
 *
 *      You should have received a copy of the GNU General Public License
 *      along with this program; if not, write to the Free Software
 *      Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston,
 *      MA 02110-1301, USA.
 */

#ifdef HAVE_CONFIG_H
	#include "config.h"
#endif

#include "ai_sidekick.h"

GeanyPlugin *geany_plugin = NULL;
GeanyData *geany_data = NULL;
SoupSession *soup_session = NULL;
gboolean plugin_is_cleaning_up = FALSE;

static GtkWidget *main_menu_item = NULL;
static GtkWidget *grammar_check_menu_item = NULL;
static GtkWidget *help_edit_menu_item = NULL;
static GtkWidget *chat_themes_menu_item = NULL;
static GtkWidget *theme_default_item = NULL;
static GtkWidget *theme_light_item = NULL;
static GtkWidget *theme_dark_item = NULL;
static GtkWidget *theme_custom_item = NULL;

PLUGIN_VERSION_CHECK(224)
PLUGIN_SET_INFO("AI-Sidekick", "Provides AI-powered assistance for coding.", "1.0", "Your Name <your.email@example.com>");

static void on_theme_menu_activated(GtkMenuItem *menuitem, gpointer user_data);

/* Update theme menu item check states */
void update_theme_menu_state(void)
{
	if (!theme_default_item || !theme_light_item || !theme_dark_item || !theme_custom_item)
	{
		return;
	}

	/* Block signals to avoid recursion */
	g_signal_handlers_block_by_func(theme_default_item, on_theme_menu_activated, (gpointer)"theme-default");
	g_signal_handlers_block_by_func(theme_light_item, on_theme_menu_activated, (gpointer)"theme-light");
	g_signal_handlers_block_by_func(theme_dark_item, on_theme_menu_activated, (gpointer)"theme-dark");
	g_signal_handlers_block_by_func(theme_custom_item, on_theme_menu_activated, (gpointer)"theme-custom");

	/* Update check marks */
	gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(theme_default_item),
	                               g_strcmp0(css_theme, "theme-default") == 0);
	gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(theme_light_item),
	                               g_strcmp0(css_theme, "theme-light") == 0);
	gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(theme_dark_item),
	                               g_strcmp0(css_theme, "theme-dark") == 0);
	gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(theme_custom_item),
	                               g_strcmp0(css_theme, "theme-custom") == 0);

	/* Enable/disable custom theme menu item based on whether file is set */
	gtk_widget_set_sensitive(theme_custom_item,
	                         custom_theme_file && validate_custom_theme(custom_theme_file));

	/* Unblock signals */
	g_signal_handlers_unblock_by_func(theme_default_item, on_theme_menu_activated, (gpointer)"theme-default");
	g_signal_handlers_unblock_by_func(theme_light_item, on_theme_menu_activated, (gpointer)"theme-light");
	g_signal_handlers_unblock_by_func(theme_dark_item, on_theme_menu_activated, (gpointer)"theme-dark");
	g_signal_handlers_unblock_by_func(theme_custom_item, on_theme_menu_activated, (gpointer)"theme-custom");
}

/* Handler for theme menu item activation */
static void on_theme_menu_activated(GtkMenuItem *menuitem, gpointer user_data)
{
	const gchar *theme_name = (const gchar *)user_data;

	if (!theme_name)
	{
		return;
	}

	/* Only process if this item was activated (not deactivated) */
	if (!gtk_check_menu_item_get_active(GTK_CHECK_MENU_ITEM(menuitem)))
	{
		return;
	}

	chat_apply_theme(theme_name);
}

static void on_grammar_check_activated(GtkMenuItem *menuitem, gpointer gdata)
{
	(void)menuitem;
	(void)gdata;
	dialogs_show_msgbox(GTK_MESSAGE_INFO, "Grammar Check activated");
}

static void on_help_edit_activated(GtkMenuItem *menuitem, gpointer gdata)
{
	(void)menuitem;
	(void)gdata;
	dialogs_show_msgbox(GTK_MESSAGE_INFO, "Help Edit activated");
}

void plugin_init(GeanyData *data)
{
	geany_data = data;
	geany_plugin = geany_plugin;

	init_configuration();
	db_init();

	soup_session = soup_session_new();
	soup_session_set_timeout(soup_session, socket_timeout);

	GtkWidget *ai_sidekick_menu = gtk_menu_new();
	main_menu_item = gtk_menu_item_new_with_mnemonic("_AI-Sidekick");

	grammar_check_menu_item = gtk_menu_item_new_with_mnemonic("_Grammar Check");
	help_edit_menu_item = gtk_menu_item_new_with_mnemonic("_Help Edit");

	/* Create Chat Themes submenu */
	chat_themes_menu_item = gtk_menu_item_new_with_mnemonic("Chat _Themes");
	GtkWidget *themes_submenu = gtk_menu_new();

	/* Create theme menu items as radio buttons */
	GSList *theme_group = NULL;
	theme_default_item = gtk_radio_menu_item_new_with_label(theme_group, "Default (Pico.css auto)");
	theme_group = gtk_radio_menu_item_get_group(GTK_RADIO_MENU_ITEM(theme_default_item));

	theme_light_item = gtk_radio_menu_item_new_with_label(theme_group, "Light");
	theme_group = gtk_radio_menu_item_get_group(GTK_RADIO_MENU_ITEM(theme_light_item));

	theme_dark_item = gtk_radio_menu_item_new_with_label(theme_group, "Dark");
	theme_group = gtk_radio_menu_item_get_group(GTK_RADIO_MENU_ITEM(theme_dark_item));

	theme_custom_item = gtk_radio_menu_item_new_with_label(theme_group, "Custom");

	/* Add theme items to submenu */
	gtk_menu_shell_append(GTK_MENU_SHELL(themes_submenu), theme_default_item);
	gtk_menu_shell_append(GTK_MENU_SHELL(themes_submenu), theme_light_item);
	gtk_menu_shell_append(GTK_MENU_SHELL(themes_submenu), theme_dark_item);
	gtk_menu_shell_append(GTK_MENU_SHELL(themes_submenu), theme_custom_item);

	gtk_menu_item_set_submenu(GTK_MENU_ITEM(chat_themes_menu_item), themes_submenu);

	/* Connect theme signals */
	g_signal_connect(theme_default_item, "activate", G_CALLBACK(on_theme_menu_activated), (gpointer)"theme-default");
	g_signal_connect(theme_light_item, "activate", G_CALLBACK(on_theme_menu_activated), (gpointer)"theme-light");
	g_signal_connect(theme_dark_item, "activate", G_CALLBACK(on_theme_menu_activated), (gpointer)"theme-dark");
	g_signal_connect(theme_custom_item, "activate", G_CALLBACK(on_theme_menu_activated), (gpointer)"theme-custom");

	gtk_menu_shell_append(GTK_MENU_SHELL(ai_sidekick_menu), grammar_check_menu_item);
	gtk_menu_shell_append(GTK_MENU_SHELL(ai_sidekick_menu), help_edit_menu_item);
	gtk_menu_shell_append(GTK_MENU_SHELL(ai_sidekick_menu), gtk_separator_menu_item_new());
	gtk_menu_shell_append(GTK_MENU_SHELL(ai_sidekick_menu), chat_themes_menu_item);

	gtk_menu_item_set_submenu(GTK_MENU_ITEM(main_menu_item), ai_sidekick_menu);

	gtk_container_add(GTK_CONTAINER(geany_data->main_widgets->tools_menu), main_menu_item);

	g_signal_connect(grammar_check_menu_item, "activate", G_CALLBACK(on_grammar_check_activated), NULL);
	g_signal_connect(help_edit_menu_item, "activate", G_CALLBACK(on_help_edit_activated), NULL);

	/* Update theme menu state based on configuration */
	update_theme_menu_state();

	gtk_widget_show_all(main_menu_item);

	/* Initialize Chat Panel UI */
	chat_panel_create();
	reparent_chat_panel();
}

void plugin_cleanup(void)
{
	DBG_STR_LOG("AI-Sidekick: plugin_cleanup START");

	/* Set flag to prevent callbacks from accessing freed resources */
	plugin_is_cleaning_up = TRUE;

	DBG_STR_LOG("AI-Sidekick: cleaning up soup_session");
	if (soup_session)
	{
		soup_session_abort(soup_session);
		g_object_unref(soup_session);
		soup_session = NULL;
	}

	DBG_STR_LOG("AI-Sidekick: destroying widgets");
	if (main_menu_item)
	{
		gtk_widget_destroy(main_menu_item);
		main_menu_item = NULL;
	}

	/* Cleanup Chat panel and history */
	chat_panel_cleanup();

	DBG_STR_LOG("AI-Sidekick: freeing configuration");
	free_configuration();

	DBG_STR_LOG("AI-Sidekick: closing database");
	db_cleanup();

	/* Clear global plugin reference */
	geany_plugin = NULL;
	geany_data = NULL;

	DBG_STR_LOG("AI-Sidekick: plugin_cleanup COMPLETE");
}
