/*
 *      ai_sidekick_chat.h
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

#ifndef AI_SIDEKICK_CHAT_H
#define AI_SIDEKICK_CHAT_H

#include <gtk/gtk.h>

/* Chat panel lifecycle */
GtkWidget *chat_panel_create(void);
void       chat_panel_cleanup(void);
GtkWidget *chat_panel_get_widget(void);

/* Message operations */
void chat_panel_append_message(const gchar *text, const gchar *tag_name);
void chat_panel_send_message(const gchar *message);
void chat_panel_attach_file_id(gint64 attachment_id);

/* Model selection */
const gchar *chat_panel_get_active_model(void);
void         chat_panel_set_active_model(const gchar *model_name);
/* A provider was renamed: queued requests keep going to it */
void         chat_panel_provider_renamed(const gchar *old_name, const gchar *new_name);

/* Panel layout and notebook reparenting */
void reparent_chat_panel(void);

/* Theme application and display refresh */
void chat_apply_theme(const gchar *theme_name);
void reload_chat_display(void);

/* History panel integration */
typedef struct _AIHistoryPanel AIHistoryPanel;
AIHistoryPanel *chat_panel_get_history_panel(void);
void chat_panel_set_history_pin_mode(gint mode);
gboolean chat_panel_is_history_open(void);
void chat_panel_open_history(void);
void chat_panel_close_history(void);

#endif /* AI_SIDEKICK_CHAT_H */
