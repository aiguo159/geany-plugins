/*
 *      ai_sidekick_pref.h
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

#ifndef AI_SIDEKICK_PREF_H
#define AI_SIDEKICK_PREF_H

#include <gtk/gtk.h>
#include <glib.h>

/* Configuration variables */
extern gchar *config_file;
extern gchar *ai_provider;
extern gchar *api_key;
extern gchar *openai_compatible_host;
extern gchar *selected_model;
extern gchar *css_theme;
extern gchar *custom_theme_file;
extern gchar *last_system_theme;
extern guint socket_timeout;
extern gboolean show_in_editor;
extern gint model_dropdown_max_items;

/* Configuration functions */
void init_configuration(void);
void save_config(void);
void free_configuration(void);
void save_models(const gchar *provider, GList *models);
gchar *get_provider_api_key(const gchar *provider);
void save_provider_api_key(const gchar *provider, const gchar *key);

/* Geany plugin configure callback */
GtkWidget *plugin_configure(GtkDialog *dialog);

#endif /* AI_SIDEKICK_PREF_H */
