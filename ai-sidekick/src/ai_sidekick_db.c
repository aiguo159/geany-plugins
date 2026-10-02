/*
 *      ai_sidekick_db.c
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

#include "ai_sidekick_db.h"

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

/* External configuration variables */
extern gchar *config_file;
extern gchar *ai_provider;
extern gchar *selected_model;

#if defined(GEANY_VERSION)
#include <geanyplugin.h>
#else
typedef struct GeanyApp {
	gchar *configdir;
} GeanyApp;
typedef struct GeanyData {
	GeanyApp *app;
} GeanyData;
#endif
extern GeanyData *geany_data;

/* Active runtime state */
gint active_model_id = 0;
gint64 active_session_id = 0;

static sqlite3 *db_handle = NULL;
static gchar *db_file_path = NULL;

const gchar *db_get_path(void)
{
	if (!db_file_path)
	{
		if (config_file)
		{
			gchar *dir = g_path_get_dirname(config_file);
			db_file_path = g_build_filename(dir, "ai-sidekick.db", NULL);
			g_free(dir);
		}
		else if (geany_data && geany_data->app && geany_data->app->configdir)
		{
			db_file_path = g_build_filename(geany_data->app->configdir,
			                                "plugins", "ai-sidekick", "ai-sidekick.db", NULL);
		}
		else
		{
			const gchar *user_config = g_get_user_config_dir();
			db_file_path = g_build_filename(user_config, "geany", "plugins", "ai-sidekick", "ai-sidekick.db", NULL);
		}
	}
	return db_file_path;
}

void db_set_custom_path(const gchar *path)
{
	if (db_handle)
		db_cleanup();
	g_free(db_file_path);
	db_file_path = path ? g_strdup(path) : NULL;
}

sqlite3 *db_get_handle(void)
{
	return db_handle;
}

gboolean db_init_with_path(const gchar *path)
{
	db_set_custom_path(path);
	return db_init();
}

gboolean db_init(void)
{
	if (db_handle)
		return TRUE;

	const gchar *path = db_get_path();
	if (!path)
	{
		g_warning("AI-Sidekick DB: No database path available");
		return FALSE;
	}

	/* Ensure parent directory exists for file-based databases */
	if (g_strcmp0(path, ":memory:") != 0)
	{
		gchar *dir = g_path_get_dirname(path);
		g_mkdir_with_parents(dir, 0755);
		g_free(dir);
	}

	if (sqlite3_open(path, &db_handle) != SQLITE_OK)
	{
		g_warning("AI-Sidekick DB: Failed to open database '%s': %s",
		          path, sqlite3_errmsg(db_handle));
		if (db_handle)
		{
			sqlite3_close(db_handle);
			db_handle = NULL;
		}
		return FALSE;
	}

	/* Enable foreign key constraints */
	sqlite3_exec(db_handle, "PRAGMA foreign_keys = ON;", NULL, NULL, NULL);

	/* Create tables */
	const char *schema =
		"CREATE TABLE IF NOT EXISTS ai_models ("
		"    id INTEGER PRIMARY KEY AUTOINCREMENT,"
		"    provider TEXT NOT NULL,"
		"    model_name TEXT NOT NULL,"
		"    created_at INTEGER NOT NULL,"
		"    UNIQUE(provider, model_name)"
		");\n"
		"CREATE TABLE IF NOT EXISTS sessions ("
		"    id INTEGER PRIMARY KEY AUTOINCREMENT,"
		"    title TEXT NOT NULL,"
		"    created_at INTEGER NOT NULL,"
		"    updated_at INTEGER NOT NULL"
		");\n"
		"CREATE TABLE IF NOT EXISTS messages ("
		"    id INTEGER PRIMARY KEY AUTOINCREMENT,"
		"    session_id INTEGER NOT NULL REFERENCES sessions(id) ON DELETE CASCADE,"
		"    role TEXT NOT NULL,"
		"    content TEXT NOT NULL,"
		"    ai_model_id INTEGER REFERENCES ai_models(id),"
		"    created_at INTEGER NOT NULL"
		");\n"
		"CREATE INDEX IF NOT EXISTS idx_messages_session_id ON messages(session_id);\n"
		"CREATE INDEX IF NOT EXISTS idx_ai_models_prov_model ON ai_models(provider, model_name);";

	char *err_msg = NULL;
	if (sqlite3_exec(db_handle, schema, NULL, NULL, &err_msg) != SQLITE_OK)
	{
		g_warning("AI-Sidekick DB: Schema creation failed: %s", err_msg ? err_msg : "unknown error");
		if (err_msg)
			sqlite3_free(err_msg);
		sqlite3_close(db_handle);
		db_handle = NULL;
		return FALSE;
	}

	/* Ensure active_session_id is initialized */
	if (active_session_id <= 0)
	{
		const char *q_sess = "SELECT id FROM sessions ORDER BY updated_at DESC, id DESC LIMIT 1;";
		sqlite3_stmt *stmt = NULL;
		if (sqlite3_prepare_v2(db_handle, q_sess, -1, &stmt, NULL) == SQLITE_OK)
		{
			if (sqlite3_step(stmt) == SQLITE_ROW)
			{
				active_session_id = sqlite3_column_int64(stmt, 0);
			}
			sqlite3_finalize(stmt);
		}
		if (active_session_id <= 0)
		{
			active_session_id = db_session_create("New Session");
		}
	}

	/* Initialize active_model_id if provider and model are available */
	if (ai_provider && *ai_provider && selected_model && *selected_model)
	{
		active_model_id = db_get_or_create_model_id(ai_provider, selected_model);
	}

	return TRUE;
}

void db_cleanup(void)
{
	if (db_handle)
	{
		sqlite3_close(db_handle);
		db_handle = NULL;
	}
	g_free(db_file_path);
	db_file_path = NULL;
	active_session_id = 0;
	active_model_id = 0;
}

gint db_get_model_id(const gchar *provider, const gchar *model_name)
{
	if (!provider || !*provider || !model_name || !*model_name)
		return 0;

	if (!db_handle && !db_init())
		return 0;

	const char *query_sql = "SELECT id FROM ai_models WHERE provider = ? AND model_name = ? LIMIT 1;";
	sqlite3_stmt *stmt = NULL;
	gint found_id = 0;

	if (sqlite3_prepare_v2(db_handle, query_sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		sqlite3_bind_text(stmt, 1, provider, -1, SQLITE_TRANSIENT);
		sqlite3_bind_text(stmt, 2, model_name, -1, SQLITE_TRANSIENT);
		if (sqlite3_step(stmt) == SQLITE_ROW)
		{
			found_id = sqlite3_column_int(stmt, 0);
		}
		sqlite3_finalize(stmt);
	}
	return found_id;
}

gint db_get_or_create_model_id(const gchar *provider, const gchar *model_name)
{
	if (!provider || !*provider || !model_name || !*model_name)
		return 0;

	if (!db_handle && !db_init())
		return 0;

	/* 1. Check if combination has an id already */
	gint model_id = db_get_model_id(provider, model_name);
	if (model_id > 0)
		return model_id;

	/* 2. Allocate a new one */
	const char *insert_sql = "INSERT OR IGNORE INTO ai_models (provider, model_name, created_at) VALUES (?, ?, ?);";
	sqlite3_stmt *stmt = NULL;
	if (sqlite3_prepare_v2(db_handle, insert_sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		gint64 now = g_get_real_time() / G_USEC_PER_SEC;
		sqlite3_bind_text(stmt, 1, provider, -1, SQLITE_TRANSIENT);
		sqlite3_bind_text(stmt, 2, model_name, -1, SQLITE_TRANSIENT);
		sqlite3_bind_int64(stmt, 3, now);

		if (sqlite3_step(stmt) == SQLITE_DONE)
		{
			gint64 rowid = sqlite3_last_insert_rowid(db_handle);
			if (rowid > 0)
			{
				sqlite3_finalize(stmt);
				return (gint)rowid;
			}
		}
		sqlite3_finalize(stmt);
	}

	return db_get_model_id(provider, model_name);
}

AIModelInfo *db_get_model_by_id(gint model_id)
{
	if (!db_handle || model_id <= 0)
		return NULL;

	const char *sql = "SELECT id, provider, model_name, created_at FROM ai_models WHERE id = ? LIMIT 1;";
	sqlite3_stmt *stmt = NULL;
	AIModelInfo *info = NULL;

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		sqlite3_bind_int(stmt, 1, model_id);
		if (sqlite3_step(stmt) == SQLITE_ROW)
		{
			info = g_new0(AIModelInfo, 1);
			info->id = sqlite3_column_int(stmt, 0);
			info->provider = g_strdup((const gchar *)sqlite3_column_text(stmt, 1));
			info->model_name = g_strdup((const gchar *)sqlite3_column_text(stmt, 2));
			info->created_at = sqlite3_column_int64(stmt, 3);
		}
		sqlite3_finalize(stmt);
	}
	return info;
}

void db_free_model_info(AIModelInfo *info)
{
	if (!info)
		return;
	g_free(info->provider);
	g_free(info->model_name);
	g_free(info);
}

void update_active_model_id(const gchar *provider, const gchar *model_name)
{
	if (provider && *provider && model_name && *model_name)
	{
		active_model_id = db_get_or_create_model_id(provider, model_name);
	}
	else
	{
		active_model_id = 0;
	}
}

gint64 db_session_create(const gchar *title)
{
	if (!db_handle && !db_init())
		return 0;

	const char *sql = "INSERT INTO sessions (title, created_at, updated_at) VALUES (?, ?, ?);";
	sqlite3_stmt *stmt = NULL;
	gint64 session_id = 0;

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		gint64 now = g_get_real_time() / G_USEC_PER_SEC;
		const gchar *t = (title && *title) ? title : "New Session";
		sqlite3_bind_text(stmt, 1, t, -1, SQLITE_TRANSIENT);
		sqlite3_bind_int64(stmt, 2, now);
		sqlite3_bind_int64(stmt, 3, now);

		if (sqlite3_step(stmt) == SQLITE_DONE)
		{
			session_id = sqlite3_last_insert_rowid(db_handle);
		}
		sqlite3_finalize(stmt);
	}
	return session_id;
}

gboolean db_session_update_title(gint64 session_id, const gchar *title)
{
	if (!db_handle || session_id <= 0 || !title)
		return FALSE;

	const char *sql = "UPDATE sessions SET title = ?, updated_at = ? WHERE id = ?;";
	sqlite3_stmt *stmt = NULL;
	gboolean ok = FALSE;

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		gint64 now = g_get_real_time() / G_USEC_PER_SEC;
		sqlite3_bind_text(stmt, 1, title, -1, SQLITE_TRANSIENT);
		sqlite3_bind_int64(stmt, 2, now);
		sqlite3_bind_int64(stmt, 3, session_id);
		ok = (sqlite3_step(stmt) == SQLITE_DONE);
		sqlite3_finalize(stmt);
	}
	return ok;
}

gboolean db_session_delete(gint64 session_id)
{
	if (!db_handle || session_id <= 0)
		return FALSE;

	const char *sql = "DELETE FROM sessions WHERE id = ?;";
	sqlite3_stmt *stmt = NULL;
	gboolean ok = FALSE;

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		sqlite3_bind_int64(stmt, 1, session_id);
		ok = (sqlite3_step(stmt) == SQLITE_DONE);
		sqlite3_finalize(stmt);
	}

	if (active_session_id == session_id)
	{
		GList *sessions = db_session_list();
		if (sessions)
		{
			AISessionInfo *first = (AISessionInfo *)sessions->data;
			active_session_id = first->id;
			db_free_session_list(sessions);
		}
		else
		{
			active_session_id = db_session_create("New Session");
		}
	}
	return ok;
}

AISessionInfo *db_session_get(gint64 session_id)
{
	if (!db_handle || session_id <= 0)
		return NULL;

	const char *sql = "SELECT id, title, created_at, updated_at FROM sessions WHERE id = ? LIMIT 1;";
	sqlite3_stmt *stmt = NULL;
	AISessionInfo *info = NULL;

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		sqlite3_bind_int64(stmt, 1, session_id);
		if (sqlite3_step(stmt) == SQLITE_ROW)
		{
			info = g_new0(AISessionInfo, 1);
			info->id = sqlite3_column_int64(stmt, 0);
			info->title = g_strdup((const gchar *)sqlite3_column_text(stmt, 1));
			info->created_at = sqlite3_column_int64(stmt, 2);
			info->updated_at = sqlite3_column_int64(stmt, 3);
		}
		sqlite3_finalize(stmt);
	}
	return info;
}

GList *db_session_list(void)
{
	if (!db_handle && !db_init())
		return NULL;

	const char *sql = "SELECT id, title, created_at, updated_at FROM sessions ORDER BY updated_at DESC, id DESC;";
	sqlite3_stmt *stmt = NULL;
	GList *list = NULL;

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		while (sqlite3_step(stmt) == SQLITE_ROW)
		{
			AISessionInfo *info = g_new0(AISessionInfo, 1);
			info->id = sqlite3_column_int64(stmt, 0);
			info->title = g_strdup((const gchar *)sqlite3_column_text(stmt, 1));
			info->created_at = sqlite3_column_int64(stmt, 2);
			info->updated_at = sqlite3_column_int64(stmt, 3);
			list = g_list_append(list, info);
		}
		sqlite3_finalize(stmt);
	}
	return list;
}

void db_free_session_info(AISessionInfo *info)
{
	if (!info)
		return;
	g_free(info->title);
	g_free(info);
}

void db_free_session_list(GList *list)
{
	g_list_free_full(list, (GDestroyNotify)db_free_session_info);
}

gint64 db_get_active_session_id(void)
{
	if (active_session_id <= 0)
	{
		if (!db_handle)
			db_init();
	}
	return active_session_id;
}

void db_set_active_session_id(gint64 session_id)
{
	active_session_id = session_id;
}

gint64 db_message_add(gint64 session_id, const gchar *role, const gchar *content, gint ai_model_id)
{
	if (!content)
		return 0;

	if (session_id <= 0)
		session_id = db_get_active_session_id();

	if (session_id <= 0)
	{
		session_id = db_session_create("New Session");
		active_session_id = session_id;
	}

	if (!db_handle && !db_init())
		return 0;

	const char *sql = "INSERT INTO messages (session_id, role, content, ai_model_id, created_at) "
	                  "VALUES (?, ?, ?, ?, ?);";
	sqlite3_stmt *stmt = NULL;
	gint64 msg_id = 0;

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		gint64 now = g_get_real_time() / G_USEC_PER_SEC;
		sqlite3_bind_int64(stmt, 1, session_id);
		sqlite3_bind_text(stmt, 2, role ? role : "user", -1, SQLITE_TRANSIENT);
		sqlite3_bind_text(stmt, 3, content, -1, SQLITE_TRANSIENT);
		if (ai_model_id > 0)
			sqlite3_bind_int(stmt, 4, ai_model_id);
		else
			sqlite3_bind_null(stmt, 4);
		sqlite3_bind_int64(stmt, 5, now);

		if (sqlite3_step(stmt) == SQLITE_DONE)
		{
			msg_id = sqlite3_last_insert_rowid(db_handle);
		}
		sqlite3_finalize(stmt);
	}

	if (msg_id > 0)
	{
		const char *upd_sql = "UPDATE sessions SET updated_at = ? WHERE id = ?;";
		if (sqlite3_prepare_v2(db_handle, upd_sql, -1, &stmt, NULL) == SQLITE_OK)
		{
			gint64 now = g_get_real_time() / G_USEC_PER_SEC;
			sqlite3_bind_int64(stmt, 1, now);
			sqlite3_bind_int64(stmt, 2, session_id);
			sqlite3_step(stmt);
			sqlite3_finalize(stmt);
		}
	}

	return msg_id;
}

GList *db_message_list_by_session(gint64 session_id)
{
	if (!db_handle && !db_init())
		return NULL;

	const char *sql = "SELECT id, session_id, role, content, ai_model_id, created_at "
	                  "FROM messages WHERE session_id = ? ORDER BY id ASC;";
	sqlite3_stmt *stmt = NULL;
	GList *list = NULL;

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		sqlite3_bind_int64(stmt, 1, session_id);
		while (sqlite3_step(stmt) == SQLITE_ROW)
		{
			AIMessageInfo *info = g_new0(AIMessageInfo, 1);
			info->id = sqlite3_column_int64(stmt, 0);
			info->session_id = sqlite3_column_int64(stmt, 1);
			info->role = g_strdup((const gchar *)sqlite3_column_text(stmt, 2));
			info->content = g_strdup((const gchar *)sqlite3_column_text(stmt, 3));
			if (sqlite3_column_type(stmt, 4) != SQLITE_NULL)
				info->ai_model_id = sqlite3_column_int(stmt, 4);
			else
				info->ai_model_id = 0;
			info->created_at = sqlite3_column_int64(stmt, 5);
			list = g_list_append(list, info);
		}
		sqlite3_finalize(stmt);
	}
	return list;
}

void db_free_message_info(AIMessageInfo *info)
{
	if (!info)
		return;
	g_free(info->role);
	g_free(info->content);
	g_free(info);
}

void db_free_message_list(GList *list)
{
	g_list_free_full(list, (GDestroyNotify)db_free_message_info);
}
