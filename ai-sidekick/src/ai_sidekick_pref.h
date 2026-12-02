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
#include "ai_sidekick_provider.h"

/* Configuration variables */
extern gchar *config_file;
extern gchar *ai_provider;
extern gchar *api_key;
extern gchar *openai_compatible_host;
extern gchar *selected_model;
extern gchar *default_configured_provider;
extern gchar *default_configured_model;
void ai_sidekick_set_default_configured(const gchar *provider, const gchar *model);
/* A provider was renamed (keeps the provider active when Preferences opened) */
void ai_sidekick_pref_provider_renamed(const gchar *old_name, const gchar *new_name);
extern gchar *css_theme;
extern gchar *custom_theme_file;
extern gchar *last_system_theme;
extern guint socket_timeout;
extern guint max_response_kb;
extern guint max_tokens;
extern gboolean reload_last_conversation;
extern gboolean highlight_math_blocks;
extern gchar *message_font;
extern gchar *thought_font;
extern gchar *math_font;
extern gint model_dropdown_max_items;
extern guint chat_input_max_lines;  /* default 10 (un-exposed in UI) */
extern guint chat_input_max_chars;  /* default 4000, 0 = no limit (un-exposed in UI) */

/* History panel configuration */
extern gint history_pin_mode;       /* 0 = Modal, 1 = Side-by-Side, 2 = Top-Bottom, 3 = Float, 4 = Detached */
extern gboolean history_is_open;    /* TRUE if history panel was open when saved */
extern gint history_side_width;     /* default 280 */
extern gint history_top_height;     /* default 200 */
extern guint history_title_max_len; /* default 36 (un-exposed in UI) */
extern gboolean history_search_options_visible; /* default TRUE */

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
