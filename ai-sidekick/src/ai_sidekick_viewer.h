/*
 *      ai_sidekick_viewer.h
 *
 *      Copyright 2026 Your Name <your.email@example.com>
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

#ifndef AI_SIDEKICK_VIEWER_H
#define AI_SIDEKICK_VIEWER_H

#include <gtk/gtk.h>

G_BEGIN_DECLS

typedef struct _AiSidekickViewer AiSidekickViewer;

typedef struct {
	gchar *id_str;
	gchar *text;
} AiViewerUserMessage;

void ai_sidekick_free_user_messages(GList *list);

struct _AiSidekickViewer {
	const gchar *name;

	/* Create and return the scrollable container widget */
	GtkWidget *(*create_widget)(void);

	/* Message lifecycle hooks */
	void (*append_user_message)(const gchar *id_str, const gchar *raw_text, gboolean is_queued, const gchar *timestamp);
	void (*append_ai_placeholder)(const gchar *id_str, const gchar *timestamp, const gchar *sender_name);
	void (*update_ai_stream)(const gchar *id_str, const gchar *chunk_text, const gchar *full_accumulated_text);
	void (*finalize_ai_message)(const gchar *id_str, const gchar *final_text, gboolean was_aborted);
	void (*update_message_timestamp)(const gchar *id_str, const gchar *timestamp);
	void (*update_message_sender_name)(const gchar *id_str, const gchar *sender_name);
	void (*remove_queued_message)(const gchar *id_str);

	/* Theme and layout */
	void (*apply_theme)(const gchar *theme_name);
	void (*set_hide_thoughts)(gboolean hide);
	void (*focus_message)(const gchar *id_str, gboolean uncollapse_thoughts);
	GList *(*get_user_messages)(void);
	void (*clear)(void);
	void (*destroy)(void);

	/* Bulk collapse / expand hooks */
	void (*collapse_all_user)(gboolean collapse);
	void (*collapse_all_ai)(gboolean collapse);
	void (*collapse_all_thoughts)(gboolean collapse);
};

/* Core controller callbacks invoked by viewers */
void ai_sidekick_chat_stop_active(void);
void ai_sidekick_chat_cancel_queued(const gchar *id_str);
void ai_sidekick_chat_open_browser(const gchar *raw_text, gboolean full_session);
void ai_sidekick_chat_open_rich_preview(const gchar *raw_text);
gint ai_sidekick_chat_get_message_branch_count(const gchar *id_str);
void ai_sidekick_chat_show_message_branch_menu(GtkWidget *anchor_btn, const gchar *id_str);

/* Viewer factory */
AiSidekickViewer *ai_sidekick_viewer_gtk_get(void);
#if defined(HAVE_WEBKIT2GTK)
AiSidekickViewer *ai_sidekick_viewer_webkit_get(void);
#endif

G_END_DECLS

#endif /* AI_SIDEKICK_VIEWER_H */
