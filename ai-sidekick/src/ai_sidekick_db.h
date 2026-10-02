/*
 *      ai_sidekick_db.h
 *
 *      SQLite storage backend for AI-Sidekick:
 *      - Model mapping (AI-provider + model_name -> AI_model_id)
 *      - Chat sessions
 *      - Chat messages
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

#ifndef AI_SIDEKICK_DB_H
#define AI_SIDEKICK_DB_H

#include <glib.h>
#include <sqlite3.h>

G_BEGIN_DECLS

/* Active runtime state */
extern gint active_model_id;
extern gint64 active_session_id;

typedef struct {
	gint id;
	gchar *provider;
	gchar *model_name;
	gint64 created_at;
} AIModelInfo;

typedef struct {
	gint64 id;
	gchar *title;
	gint64 created_at;
	gint64 updated_at;
} AISessionInfo;

typedef struct {
	gint64 id;
	gint64 session_id;
	gchar *role;
	gchar *content;
	gint ai_model_id; /* model id associated with the message (user prompt target or AI generator) */
	gint64 created_at;
} AIMessageInfo;

/* Lifecycle */
gboolean db_init(void);
gboolean db_init_with_path(const gchar *path);
void db_cleanup(void);
const gchar *db_get_path(void);
void db_set_custom_path(const gchar *path);
sqlite3 *db_get_handle(void);

/* AI Model Mapping */
gint db_get_or_create_model_id(const gchar *provider, const gchar *model_name);
gint db_get_model_id(const gchar *provider, const gchar *model_name);
AIModelInfo *db_get_model_by_id(gint model_id);
void db_free_model_info(AIModelInfo *info);
void update_active_model_id(const gchar *provider, const gchar *model_name);

/* Sessions */
gint64 db_session_create(const gchar *title);
gboolean db_session_delete(gint64 session_id);
gboolean db_session_update_title(gint64 session_id, const gchar *title);
AISessionInfo *db_session_get(gint64 session_id);
GList *db_session_list(void);
void db_free_session_info(AISessionInfo *info);
void db_free_session_list(GList *list);
gint64 db_get_active_session_id(void);
void db_set_active_session_id(gint64 session_id);

/* Messages */
gint64 db_message_add(gint64 session_id, const gchar *role, const gchar *content, gint ai_model_id);
GList *db_message_list_by_session(gint64 session_id);
void db_free_message_info(AIMessageInfo *info);
void db_free_message_list(GList *list);

G_END_DECLS

#endif /* AI_SIDEKICK_DB_H */
