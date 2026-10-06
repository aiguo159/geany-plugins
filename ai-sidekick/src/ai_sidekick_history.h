/*
 *      ai_sidekick_history.h
 *
 *      Copyright 2025 AI-Sidekick Developers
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

#ifndef AI_SIDEKICK_HISTORY_H
#define AI_SIDEKICK_HISTORY_H

#include <gtk/gtk.h>
#include <glib.h>

G_BEGIN_DECLS

/* Pin mode enum */
typedef enum {
	AI_HISTORY_PIN_MODAL = 0,
	AI_HISTORY_PIN_SIDE  = 1,
	AI_HISTORY_PIN_TOP   = 2,
	AI_HISTORY_PIN_FLOAT    = 3,
	AI_HISTORY_PIN_DETACHED = 4
} AIHistoryPinMode;

/* Callback when a conversation is chosen */
typedef void (*AIHistorySelectCallback)(gint64 conversation_id, gpointer user_data);

/* Callback when a specific message within a conversation is chosen (e.g. from search) */
typedef void (*AIHistorySelectMessageCallback)(gint64 conversation_id, gint64 message_id,
                                               gboolean uncollapse_thoughts, gpointer user_data);

/* Callback when user clicks "+ New" in the history panel */
typedef void (*AIHistoryNewCallback)(gpointer user_data);

/* Callback when pin mode changes */
typedef void (*AIHistoryPinModeCallback)(AIHistoryPinMode mode, gpointer user_data);

/* Callback when close button is clicked */
typedef void (*AIHistoryCloseCallback)(gpointer user_data);

/* Opaque history panel structure */
typedef struct _AIHistoryPanel AIHistoryPanel;

/* Lifecycle and management */
AIHistoryPanel *ai_sidekick_history_panel_create(void);
void ai_sidekick_history_panel_destroy(AIHistoryPanel *panel);

GtkWidget *ai_sidekick_history_panel_get_widget(AIHistoryPanel *panel);

void ai_sidekick_history_panel_refresh(AIHistoryPanel *panel);
void ai_sidekick_history_panel_set_active_conversation(AIHistoryPanel *panel, gint64 conversation_id);
void ai_sidekick_history_panel_set_pin_mode(AIHistoryPanel *panel, AIHistoryPinMode mode);
AIHistoryPinMode ai_sidekick_history_panel_get_pin_mode(AIHistoryPanel *panel);

void ai_sidekick_history_panel_set_select_cb(AIHistoryPanel *panel, AIHistorySelectCallback cb, gpointer user_data);
void ai_sidekick_history_panel_set_select_message_cb(AIHistoryPanel *panel, AIHistorySelectMessageCallback cb, gpointer user_data);
void ai_sidekick_history_panel_set_new_cb(AIHistoryPanel *panel, AIHistoryNewCallback cb, gpointer user_data);
void ai_sidekick_history_panel_set_pin_mode_cb(AIHistoryPanel *panel, AIHistoryPinModeCallback cb, gpointer user_data);
void ai_sidekick_history_panel_set_close_cb(AIHistoryPanel *panel, AIHistoryCloseCallback cb, gpointer user_data);

/* Search target filter flags */
guint ai_sidekick_history_panel_get_search_target_flags(AIHistoryPanel *panel);
void ai_sidekick_history_panel_set_search_target_flags(AIHistoryPanel *panel, guint flags);

/* Search options visibility (hide/unhide) */
gboolean ai_sidekick_history_panel_get_search_options_visible(AIHistoryPanel *panel);
void ai_sidekick_history_panel_set_search_options_visible(AIHistoryPanel *panel, gboolean visible);

/* Modal dialog support */
void ai_sidekick_history_show_modal(AIHistoryPanel *panel, GtkWindow *parent);
void ai_sidekick_history_hide_modal(AIHistoryPanel *panel);
gboolean ai_sidekick_history_is_modal_visible(AIHistoryPanel *panel);

/* Floating window support */
void ai_sidekick_history_show_float(AIHistoryPanel *panel, GtkWindow *parent);
void ai_sidekick_history_hide_float(AIHistoryPanel *panel);
gboolean ai_sidekick_history_is_float_visible(AIHistoryPanel *panel);

/* Detached window support */
void ai_sidekick_history_show_detached(AIHistoryPanel *panel);
void ai_sidekick_history_hide_detached(AIHistoryPanel *panel);
gboolean ai_sidekick_history_is_detached_visible(AIHistoryPanel *panel);

G_END_DECLS

#endif /* AI_SIDEKICK_HISTORY_H */
