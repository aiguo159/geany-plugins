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
#include <glib/gstdio.h>

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

/* External configuration variables */
extern gchar *config_file;
extern gchar *ai_provider;
extern gchar *selected_model;
extern gboolean reload_last_conversation;
extern guint history_title_max_len;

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
gint64 active_conversation_id = 0;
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

static void db_run_migrations(void)
{
	if (!db_handle)
		return;

	sqlite3_stmt *stmt = NULL;
	gboolean has_sessions = FALSE;
	gboolean has_conversations = FALSE;

	if (sqlite3_prepare_v2(db_handle, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='sessions';", -1, &stmt, NULL) == SQLITE_OK)
	{
		if (sqlite3_step(stmt) == SQLITE_ROW && sqlite3_column_int(stmt, 0) > 0)
			has_sessions = TRUE;
		sqlite3_finalize(stmt);
	}
	if (sqlite3_prepare_v2(db_handle, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='conversations';", -1, &stmt, NULL) == SQLITE_OK)
	{
		if (sqlite3_step(stmt) == SQLITE_ROW && sqlite3_column_int(stmt, 0) > 0)
			has_conversations = TRUE;
		sqlite3_finalize(stmt);
	}

	if (has_sessions && !has_conversations)
	{
		sqlite3_exec(db_handle, "ALTER TABLE sessions RENAME TO conversations;", NULL, NULL, NULL);
		has_conversations = TRUE;
	}

	if (has_conversations)
	{
		sqlite3_exec(db_handle, "ALTER TABLE conversations ADD COLUMN user_id INTEGER NOT NULL DEFAULT 1;", NULL, NULL, NULL);
		sqlite3_exec(db_handle, "ALTER TABLE conversations ADD COLUMN parent_conversation_id INTEGER REFERENCES conversations(id) ON DELETE SET NULL;", NULL, NULL, NULL);
		sqlite3_exec(db_handle, "ALTER TABLE conversations ADD COLUMN branch_message_id INTEGER REFERENCES messages(id);", NULL, NULL, NULL);
		sqlite3_exec(db_handle, "ALTER TABLE conversations ADD COLUMN is_deleted INTEGER NOT NULL DEFAULT 0;", NULL, NULL, NULL);
		sqlite3_exec(db_handle, "CREATE INDEX IF NOT EXISTS idx_conversations_parent ON conversations(parent_conversation_id);", NULL, NULL, NULL);
		sqlite3_exec(db_handle, "CREATE INDEX IF NOT EXISTS idx_conversations_branch_msg ON conversations(branch_message_id);", NULL, NULL, NULL);
		sqlite3_exec(db_handle, "CREATE INDEX IF NOT EXISTS idx_conversations_deleted ON conversations(is_deleted);", NULL, NULL, NULL);
	}

	gboolean has_messages = FALSE;
	if (sqlite3_prepare_v2(db_handle, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='messages';", -1, &stmt, NULL) == SQLITE_OK)
	{
		if (sqlite3_step(stmt) == SQLITE_ROW && sqlite3_column_int(stmt, 0) > 0)
			has_messages = TRUE;
		sqlite3_finalize(stmt);
	}

	if (has_messages)
	{
		sqlite3_exec(db_handle, "ALTER TABLE messages RENAME COLUMN session_id TO conversation_id;", NULL, NULL, NULL);
		sqlite3_exec(db_handle, "ALTER TABLE messages ADD COLUMN status INTEGER NOT NULL DEFAULT 4;", NULL, NULL, NULL);
		sqlite3_exec(db_handle, "ALTER TABLE messages ADD COLUMN \"1st_timestamp\" INTEGER;", NULL, NULL, NULL);
		sqlite3_exec(db_handle, "ALTER TABLE messages ADD COLUMN \"2nd_timestamp\" INTEGER;", NULL, NULL, NULL);
		sqlite3_exec(db_handle, "ALTER TABLE messages ADD COLUMN attach_list TEXT;", NULL, NULL, NULL);

		/* Populate 1st_timestamp and 2nd_timestamp from existing legacy columns if present */
		sqlite3_exec(db_handle,
			"UPDATE messages SET \"1st_timestamp\" = "
			"  CASE "
			"    WHEN \"1st_timestamp\" IS NOT NULL AND \"1st_timestamp\" > 0 THEN \"1st_timestamp\" "
			"    WHEN role = 2 AND first_token_timestamp IS NOT NULL AND first_token_timestamp > 0 THEN first_token_timestamp "
			"    WHEN timestamp IS NOT NULL AND timestamp > 0 THEN timestamp "
			"    WHEN created_at IS NOT NULL THEN created_at * 1000 "
			"    ELSE (strftime('%s', 'now') * 1000) "
			"  END "
			"WHERE \"1st_timestamp\" IS NULL OR \"1st_timestamp\" = 0;", NULL, NULL, NULL);

		sqlite3_exec(db_handle,
			"UPDATE messages SET \"2nd_timestamp\" = "
			"  CASE "
			"    WHEN \"2nd_timestamp\" IS NOT NULL AND \"2nd_timestamp\" > 0 THEN \"2nd_timestamp\" "
			"    WHEN role = 2 AND last_token_timestamp IS NOT NULL AND last_token_timestamp > 0 THEN last_token_timestamp "
			"    ELSE NULL "
			"  END "
			"WHERE \"2nd_timestamp\" IS NULL;", NULL, NULL, NULL);

		sqlite3_exec(db_handle, "UPDATE messages SET role = 0 WHERE role = 'system';", NULL, NULL, NULL);
		sqlite3_exec(db_handle, "UPDATE messages SET role = 1 WHERE role = 'user';", NULL, NULL, NULL);
		sqlite3_exec(db_handle, "UPDATE messages SET role = 2 WHERE role = 'assistant' OR role = 'ai';", NULL, NULL, NULL);
		sqlite3_exec(db_handle, "UPDATE messages SET role = 3 WHERE role = 'tool';", NULL, NULL, NULL);
		sqlite3_exec(db_handle, "UPDATE messages SET role = 4 WHERE role = 'error';", NULL, NULL, NULL);
		/* No rewriting of \[ \] \( \) math delimiters in the stored
		 * messages: this ran on every start and also changed code (regular
		 * expressions, escapes).  Display and export normalize the
		 * delimiters with ai_sidekick_normalize_math_delimiters(). */
	}

	/* Migration: add combo_name column to ai_models if missing */
	sqlite3_exec(db_handle, "ALTER TABLE ai_models ADD COLUMN combo_name TEXT;", NULL, NULL, NULL);

	/* Migration: ensure attachments table exists */
	sqlite3_exec(db_handle,
		"CREATE TABLE IF NOT EXISTS attachments ("
		"    id INTEGER PRIMARY KEY AUTOINCREMENT,"
		"    conversation_id INTEGER NOT NULL REFERENCES conversations(id) ON DELETE CASCADE,"
		"    message_id INTEGER DEFAULT 0,"
		"    original_filename TEXT NOT NULL,"
		"    stored_path TEXT NOT NULL,"
		"    file_size INTEGER NOT NULL,"
		"    mime_type TEXT NOT NULL,"
		"    file_hash TEXT NOT NULL,"
		"    source_type TEXT NOT NULL DEFAULT 'local',"
		"    created_at INTEGER NOT NULL"
		");", NULL, NULL, NULL);
	sqlite3_exec(db_handle, "CREATE INDEX IF NOT EXISTS idx_attachments_conv ON attachments(conversation_id);", NULL, NULL, NULL);
	sqlite3_exec(db_handle, "CREATE INDEX IF NOT EXISTS idx_attachments_msg ON attachments(message_id);", NULL, NULL, NULL);
	sqlite3_exec(db_handle, "CREATE INDEX IF NOT EXISTS idx_attachments_hash ON attachments(file_hash);", NULL, NULL, NULL);
}

/* Role conversion helpers */
const gchar *ai_role_to_string(gint role)
{
	switch (role)
	{
		case AI_ROLE_SYSTEM:    return "system";
		case AI_ROLE_USER:      return "user";
		case AI_ROLE_ASSISTANT: return "assistant";
		case AI_ROLE_TOOL:      return "tool";
		case AI_ROLE_ERROR:     return "error";
		default:                return "user";
	}
}

gint ai_role_from_string(const gchar *role_str)
{
	if (!role_str)
		return AI_ROLE_USER;
	if (g_ascii_strcasecmp(role_str, "system") == 0)
		return AI_ROLE_SYSTEM;
	if (g_ascii_strcasecmp(role_str, "assistant") == 0 || g_ascii_strcasecmp(role_str, "ai") == 0)
		return AI_ROLE_ASSISTANT;
	if (g_ascii_strcasecmp(role_str, "tool") == 0)
		return AI_ROLE_TOOL;
	if (g_ascii_strcasecmp(role_str, "error") == 0)
		return AI_ROLE_ERROR;
	return AI_ROLE_USER;
}

gchar *ai_sidekick_format_message_timestamp(gint role, gint64 first_ts, gint64 second_ts)
{
	if (first_ts <= 0)
		return g_strdup("");

	GDateTime *dt = g_date_time_new_from_unix_local(first_ts / 1000);
	if (!dt)
		return g_strdup("");

	GDateTime *now = g_date_time_new_now_local();
	gint y1, m1, d1, y2, m2, d2;
	g_date_time_get_ymd(dt, &y1, &m1, &d1);
	g_date_time_get_ymd(now, &y2, &m2, &d2);
	gboolean is_today = (y1 == y2 && m1 == m2 && d1 == d2);
	g_date_time_unref(now);

	gchar *time_str = g_date_time_format(dt, "%I:%M:%S%P");
	gchar *base_str = NULL;

	if (is_today)
	{
		base_str = g_strdup(time_str ? time_str : "");
	}
	else
	{
		gchar *date_str = g_date_time_format(dt, "%x");
		base_str = g_strdup_printf("%s %s", date_str ? date_str : "", time_str ? time_str : "");
		g_free(date_str);
	}
	g_date_time_unref(dt);

	/* User request queued timestamp: always show sent timestamp if queued (second_ts > 0) */
	if (role == AI_ROLE_USER)
	{
		if (second_ts > 0)
		{
			GDateTime *dt2 = g_date_time_new_from_unix_local(second_ts / 1000);
			if (dt2)
			{
				gchar *time_str2 = g_date_time_format(dt2, "%I:%M:%S%P");
				gchar *full_str = g_strdup_printf("%s / %s", base_str, time_str2 ? time_str2 : "");
				g_free(time_str2);
				g_date_time_unref(dt2);
				g_free(base_str);
				g_free(time_str);
				return full_str;
			}
		}
		g_free(time_str);
		return base_str;
	}
	g_free(time_str);

	/* AI response duration suffix: '+15s', '+3m10s', '+1h2m3s' */
	if (role == AI_ROLE_ASSISTANT || role == AI_ROLE_ERROR || role == AI_ROLE_TOOL || role == 3 || role == 4)
	{
		if (second_ts > 0 && second_ts > first_ts)
		{
			gint64 diff_sec = (second_ts - first_ts) / 1000;
			if (diff_sec > 0)
			{
				gchar *suffix = NULL;
				if (diff_sec < 60)
				{
					suffix = g_strdup_printf("+%llds", (long long)diff_sec);
				}
				else if (diff_sec < 3600)
				{
					gint64 mins = diff_sec / 60;
					gint64 secs = diff_sec % 60;
					if (secs > 0)
						suffix = g_strdup_printf("+%lldm%llds", (long long)mins, (long long)secs);
					else
						suffix = g_strdup_printf("+%lldm", (long long)mins);
				}
				else
				{
					gint64 hours = diff_sec / 3600;
					gint64 rem = diff_sec % 3600;
					gint64 mins = rem / 60;
					gint64 secs = rem % 60;
					if (secs > 0)
						suffix = g_strdup_printf("+%lldh%lldm%llds", (long long)hours, (long long)mins, (long long)secs);
					else if (mins > 0)
						suffix = g_strdup_printf("+%lldh%lldm", (long long)hours, (long long)mins);
					else
						suffix = g_strdup_printf("+%lldh", (long long)hours);
				}

				gchar *full_str = g_strdup_printf("%s %s", base_str, suffix);
				g_free(suffix);
				g_free(base_str);
				return full_str;
			}
		}
	}

	return base_str;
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

	/* Run migrations if updating from previous schema */
	db_run_migrations();

	/* Create tables (conversations, messages, ai_models aligned with chatty-AI platform) */
	const char *schema =
		"CREATE TABLE IF NOT EXISTS ai_models ("
		"    id INTEGER PRIMARY KEY AUTOINCREMENT,"
		"    provider TEXT NOT NULL,"
		"    model_name TEXT NOT NULL,"
		"    combo_name TEXT,"
		"    created_at INTEGER NOT NULL,"
		"    UNIQUE(provider, model_name)"
		");\n"
		"CREATE TABLE IF NOT EXISTS conversations ("
		"    id INTEGER PRIMARY KEY AUTOINCREMENT,"
		"    user_id INTEGER NOT NULL DEFAULT 1,"
		"    title TEXT NOT NULL DEFAULT 'New Conversation',"
		"    parent_conversation_id INTEGER REFERENCES conversations(id) ON DELETE SET NULL,"
		"    branch_message_id INTEGER REFERENCES messages(id),"
		"    is_deleted INTEGER NOT NULL DEFAULT 0,"
		"    created_at INTEGER NOT NULL,"
		"    updated_at INTEGER NOT NULL,"
		"    last_model_id INTEGER REFERENCES ai_models(id)"
		");\n"
		"CREATE TABLE IF NOT EXISTS messages ("
		"    id INTEGER PRIMARY KEY,"
		"    conversation_id INTEGER NOT NULL REFERENCES conversations(id) ON DELETE CASCADE,"
		"    role INTEGER NOT NULL DEFAULT 1,"
		"    content TEXT NOT NULL,"
		"    \"1st_timestamp\" INTEGER NOT NULL,"
		"    \"2nd_timestamp\" INTEGER,"
		"    attach_list TEXT,"
		"    status INTEGER NOT NULL DEFAULT 4,"
		"    ai_model_id INTEGER REFERENCES ai_models(id)"
		");\n"
		"CREATE INDEX IF NOT EXISTS idx_conversations_user ON conversations(user_id);\n"
		"CREATE INDEX IF NOT EXISTS idx_conversations_parent ON conversations(parent_conversation_id);\n"
		"CREATE INDEX IF NOT EXISTS idx_conversations_branch_msg ON conversations(branch_message_id);\n"
		"CREATE INDEX IF NOT EXISTS idx_conversations_deleted ON conversations(is_deleted);\n"
		"CREATE INDEX IF NOT EXISTS idx_messages_conversation ON messages(conversation_id);\n"
		"CREATE INDEX IF NOT EXISTS idx_messages_status ON messages(status);\n"
		"CREATE INDEX IF NOT EXISTS idx_messages_role ON messages(role);\n"
		"CREATE INDEX IF NOT EXISTS idx_ai_models_prov_model ON ai_models(provider, model_name);\n"
		"CREATE VIRTUAL TABLE IF NOT EXISTS messages_fts USING fts5(\n"
		"    conversation_id UNINDEXED,\n"
		"    message_id UNINDEXED,\n"
		"    role UNINDEXED,\n"
		"    content,\n"
		"    tokenize = 'unicode61'\n"
		");\n"
		"CREATE TRIGGER IF NOT EXISTS trg_messages_ai AFTER INSERT ON messages BEGIN\n"
		"    INSERT INTO messages_fts(conversation_id, message_id, role, content)\n"
		"    VALUES (new.conversation_id, new.id, new.role, new.content);\n"
		"END;\n"
		"CREATE TRIGGER IF NOT EXISTS trg_messages_ad AFTER DELETE ON messages BEGIN\n"
		"    DELETE FROM messages_fts WHERE message_id = old.id;\n"
		"END;\n"
		"CREATE TRIGGER IF NOT EXISTS trg_messages_au AFTER UPDATE OF content ON messages BEGIN\n"
		"    DELETE FROM messages_fts WHERE message_id = old.id;\n"
		"    INSERT INTO messages_fts(conversation_id, message_id, role, content)\n"
		"    VALUES (new.conversation_id, new.id, new.role, new.content);\n"
		"END;\n"
		"CREATE TRIGGER IF NOT EXISTS trg_conversations_ad AFTER DELETE ON conversations BEGIN\n"
		"    DELETE FROM messages_fts WHERE conversation_id = old.id;\n"
		"END;\n"
		"CREATE TABLE IF NOT EXISTS attachments (\n"
		"    id INTEGER PRIMARY KEY AUTOINCREMENT,\n"
		"    conversation_id INTEGER NOT NULL REFERENCES conversations(id) ON DELETE CASCADE,\n"
		"    message_id INTEGER DEFAULT 0,\n"
		"    original_filename TEXT NOT NULL,\n"
		"    stored_path TEXT NOT NULL,\n"
		"    file_size INTEGER NOT NULL,\n"
		"    mime_type TEXT NOT NULL,\n"
		"    file_hash TEXT NOT NULL,\n"
		"    source_type TEXT NOT NULL DEFAULT 'local',\n"
		"    created_at INTEGER NOT NULL\n"
		");\n"
		"CREATE INDEX IF NOT EXISTS idx_attachments_conv ON attachments(conversation_id);\n"
		"CREATE INDEX IF NOT EXISTS idx_attachments_msg ON attachments(message_id);\n"
		"CREATE INDEX IF NOT EXISTS idx_attachments_hash ON attachments(file_hash);";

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

	/* Backfill FTS5 index for any existing messages not yet indexed */
	sqlite3_exec(db_handle,
		"INSERT INTO messages_fts(conversation_id, message_id, role, content) "
		"SELECT conversation_id, id, role, content FROM messages "
		"WHERE id NOT IN (SELECT message_id FROM messages_fts);",
		NULL, NULL, NULL);

	/* Migration: add last_model_id column to conversations if not present */
	sqlite3_exec(db_handle, "ALTER TABLE conversations ADD COLUMN last_model_id INTEGER REFERENCES ai_models(id);", NULL, NULL, NULL);

	/* Ensure active_conversation_id is initialized */
	if (active_conversation_id <= 0)
	{
		if (reload_last_conversation)
		{
			const char *q_conv = "SELECT id FROM conversations ORDER BY updated_at DESC, id DESC LIMIT 1;";
			sqlite3_stmt *stmt = NULL;
			if (sqlite3_prepare_v2(db_handle, q_conv, -1, &stmt, NULL) == SQLITE_OK)
			{
				if (sqlite3_step(stmt) == SQLITE_ROW)
				{
					active_conversation_id = sqlite3_column_int64(stmt, 0);
					active_session_id = active_conversation_id;
				}
				sqlite3_finalize(stmt);
			}
		}
		if (active_conversation_id <= 0)
		{
			active_conversation_id = db_conversation_create("New Conversation");
			active_session_id = active_conversation_id;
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
	active_conversation_id = 0;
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

	const char *sql = "SELECT id, provider, model_name, combo_name, created_at FROM ai_models WHERE id = ? LIMIT 1;";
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
			info->combo_name = g_strdup((const gchar *)sqlite3_column_text(stmt, 3));
			info->created_at = sqlite3_column_int64(stmt, 4);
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
	g_free(info->combo_name);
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

gboolean db_set_model_combo_name(const gchar *provider, const gchar *model_name, const gchar *combo_name)
{
	if (!provider || !*provider || !model_name || !*model_name)
		return FALSE;

	if (!db_handle && !db_init())
		return FALSE;

	gint id = db_get_or_create_model_id(provider, model_name);
	if (id <= 0)
		return FALSE;

	const char *sql = "UPDATE ai_models SET combo_name = ? WHERE id = ?;";
	sqlite3_stmt *stmt = NULL;
	gboolean ok = FALSE;

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		if (combo_name && *combo_name)
			sqlite3_bind_text(stmt, 1, combo_name, -1, SQLITE_TRANSIENT);
		else
			sqlite3_bind_null(stmt, 1);
		sqlite3_bind_int(stmt, 2, id);

		if (sqlite3_step(stmt) == SQLITE_DONE)
			ok = TRUE;
		sqlite3_finalize(stmt);
	}
	return ok;
}

gchar *db_get_model_combo_name(const gchar *provider, const gchar *model_name)
{
	if (!provider || !*provider || !model_name || !*model_name)
		return NULL;

	if (!db_handle && !db_init())
		return NULL;

	const char *sql = "SELECT combo_name FROM ai_models WHERE provider = ? AND model_name = ? LIMIT 1;";
	sqlite3_stmt *stmt = NULL;
	gchar *cname = NULL;

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		sqlite3_bind_text(stmt, 1, provider, -1, SQLITE_TRANSIENT);
		sqlite3_bind_text(stmt, 2, model_name, -1, SQLITE_TRANSIENT);
		if (sqlite3_step(stmt) == SQLITE_ROW)
		{
			const gchar *val = (const gchar *)sqlite3_column_text(stmt, 0);
			if (val && *val)
				cname = g_strdup(val);
		}
		sqlite3_finalize(stmt);
	}
	return cname;
}

gchar *db_get_model_display_name(gint model_id)
{
	if (model_id <= 0)
		return NULL;

	if (!db_handle && !db_init())
		return NULL;

	const char *sql = "SELECT combo_name, model_name FROM ai_models WHERE id = ? LIMIT 1;";
	sqlite3_stmt *stmt = NULL;
	gchar *disp_name = NULL;

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		sqlite3_bind_int(stmt, 1, model_id);
		if (sqlite3_step(stmt) == SQLITE_ROW)
		{
			const gchar *cname = (const gchar *)sqlite3_column_text(stmt, 0);
			const gchar *mname = (const gchar *)sqlite3_column_text(stmt, 1);
			if (cname && *cname)
				disp_name = g_strdup(cname);
			else if (mname && *mname)
				disp_name = g_strdup(mname);
		}
		sqlite3_finalize(stmt);
	}
	return disp_name;
}

gchar *db_get_model_display_name_by_provider_and_model(const gchar *provider, const gchar *model_name)
{
	if (!provider || !*provider || !model_name || !*model_name)
		return NULL;

	gchar *cname = db_get_model_combo_name(provider, model_name);
	if (cname && *cname)
		return cname;
	g_free(cname);

	return g_strdup(model_name);
}

gboolean db_model_rename_provider(const gchar *old_name, const gchar *new_name)
{
	if (!old_name || !*old_name || !new_name || !*new_name)
		return FALSE;

	if (!db_handle && !db_init())
		return FALSE;

	const char *sql = "UPDATE ai_models SET provider = ? WHERE provider = ?;";
	sqlite3_stmt *stmt = NULL;
	gboolean ok = FALSE;

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		sqlite3_bind_text(stmt, 1, new_name, -1, SQLITE_TRANSIENT);
		sqlite3_bind_text(stmt, 2, old_name, -1, SQLITE_TRANSIENT);
		if (sqlite3_step(stmt) == SQLITE_DONE)
			ok = TRUE;
		sqlite3_finalize(stmt);
	}
	return ok;
}

/* -------------------------------------------------------------------------- */
/* Conversations Management (formerly Sessions)                               */
/* -------------------------------------------------------------------------- */

gint64 db_conversation_create(const gchar *title)
{
	if (!db_handle && !db_init())
		return 0;

	const char *sql = "INSERT INTO conversations (user_id, title, created_at, updated_at, last_model_id) VALUES (1, ?, ?, ?, ?);";
	sqlite3_stmt *stmt = NULL;
	gint64 conv_id = 0;

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		gint64 now_ms = g_get_real_time() / 1000;
		const gchar *t = (title && *title) ? title : "New Conversation";
		sqlite3_bind_text(stmt, 1, t, -1, SQLITE_TRANSIENT);
		sqlite3_bind_int64(stmt, 2, now_ms);
		sqlite3_bind_int64(stmt, 3, now_ms);
		if (active_model_id > 0)
			sqlite3_bind_int(stmt, 4, active_model_id);
		else
			sqlite3_bind_null(stmt, 4);

		if (sqlite3_step(stmt) == SQLITE_DONE)
		{
			conv_id = sqlite3_last_insert_rowid(db_handle);
		}
		sqlite3_finalize(stmt);
	}
	return conv_id;
}

gboolean db_conversation_update_title(gint64 conversation_id, const gchar *title)
{
	if (!db_handle || conversation_id <= 0 || !title)
		return FALSE;

	const char *sql = "UPDATE conversations SET title = ?, updated_at = ? WHERE id = ?;";
	sqlite3_stmt *stmt = NULL;
	gboolean ok = FALSE;

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		gint64 now_ms = g_get_real_time() / 1000;
		sqlite3_bind_text(stmt, 1, title, -1, SQLITE_TRANSIENT);
		sqlite3_bind_int64(stmt, 2, now_ms);
		sqlite3_bind_int64(stmt, 3, conversation_id);
		ok = (sqlite3_step(stmt) == SQLITE_DONE);
		sqlite3_finalize(stmt);
	}
	return ok;
}

/* The stored files of the attachments of the conversations 'conv_select'
 * (an SQL SELECT of conversation IDs; ?1 is bound to 'bind_id') */
static GList *collect_attachment_paths(const gchar *conv_select, gint64 bind_id)
{
	gchar *sql = g_strdup_printf("SELECT DISTINCT stored_path FROM attachments WHERE conversation_id IN (%s);",
	                             conv_select);
	sqlite3_stmt *stmt = NULL;
	GList *paths = NULL;

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		if (sqlite3_bind_parameter_count(stmt) > 0)
			sqlite3_bind_int64(stmt, 1, bind_id);
		while (sqlite3_step(stmt) == SQLITE_ROW)
		{
			const unsigned char *path = sqlite3_column_text(stmt, 0);
			if (path && *path)
				paths = g_list_prepend(paths, g_strdup((const gchar *)path));
		}
		sqlite3_finalize(stmt);
	}
	g_free(sql);
	return paths;
}

/* Delete the files of 'paths' that no attachment refers to any more (the
 * attachments of deleted conversations are deleted with them); frees 'paths' */
static void unlink_unreferenced_files(GList *paths)
{
	for (GList *iter = paths; iter != NULL; iter = iter->next)
	{
		sqlite3_stmt *stmt = NULL;
		gint refs = 1;

		if (sqlite3_prepare_v2(db_handle, "SELECT COUNT(*) FROM attachments WHERE stored_path = ?;",
		                       -1, &stmt, NULL) == SQLITE_OK)
		{
			sqlite3_bind_text(stmt, 1, (const gchar *)iter->data, -1, SQLITE_STATIC);
			if (sqlite3_step(stmt) == SQLITE_ROW)
				refs = sqlite3_column_int(stmt, 0);
			sqlite3_finalize(stmt);
		}
		if (refs == 0)
			g_unlink((const gchar *)iter->data);
	}
	g_list_free_full(paths, g_free);
}

gboolean db_conversation_delete(gint64 conversation_id)
{
	if (!db_handle || conversation_id <= 0)
		return FALSE;

	/* Child branches refer to this conversation's messages (deleted ones too,
	 * which are kept for their own children): then it is only marked
	 * deleted, a hard delete would violate their branch_message_id */
	const char *check_sql = "SELECT COUNT(*) FROM conversations WHERE parent_conversation_id = ?;";
	sqlite3_stmt *c_stmt = NULL;
	gint child_count = 0;
	if (sqlite3_prepare_v2(db_handle, check_sql, -1, &c_stmt, NULL) == SQLITE_OK)
	{
		sqlite3_bind_int64(c_stmt, 1, conversation_id);
		if (sqlite3_step(c_stmt) == SQLITE_ROW)
			child_count = sqlite3_column_int(c_stmt, 0);
		sqlite3_finalize(c_stmt);
	}

	gboolean ok = FALSE;
	if (child_count > 0)
	{
		/* Soft delete to preserve shared history for child branches */
		const char *soft_sql = "UPDATE conversations SET is_deleted = 1 WHERE id = ?;";
		sqlite3_stmt *stmt = NULL;
		if (sqlite3_prepare_v2(db_handle, soft_sql, -1, &stmt, NULL) == SQLITE_OK)
		{
			sqlite3_bind_int64(stmt, 1, conversation_id);
			ok = (sqlite3_step(stmt) == SQLITE_DONE);
			sqlite3_finalize(stmt);
		}
	}
	else
	{
		/* Hard delete if no child branches exist */
		GList *paths = collect_attachment_paths("SELECT ?1", conversation_id);
		const char *del_sql = "DELETE FROM conversations WHERE id = ?;";
		sqlite3_stmt *stmt = NULL;
		if (sqlite3_prepare_v2(db_handle, del_sql, -1, &stmt, NULL) == SQLITE_OK)
		{
			sqlite3_bind_int64(stmt, 1, conversation_id);
			ok = (sqlite3_step(stmt) == SQLITE_DONE);
			sqlite3_finalize(stmt);
		}
		unlink_unreferenced_files(paths);

		/* Prune soft-deleted ancestors that have no children left, leaves
		 * first (a deleted parent of a deleted child goes once the child
		 * is gone) */
		static const char prunable[] =
			"SELECT id FROM conversations WHERE is_deleted = 1 AND id NOT IN ("
			"  SELECT parent_conversation_id FROM conversations WHERE parent_conversation_id IS NOT NULL"
			")";
		gint pruned;
		do
		{
			GList *pruned_paths = collect_attachment_paths(prunable, 0);
			gchar *prune_sql = g_strdup_printf("DELETE FROM conversations WHERE id IN (%s);", prunable);
			gboolean prune_ok = sqlite3_exec(db_handle, prune_sql, NULL, NULL, NULL) == SQLITE_OK;

			g_free(prune_sql);
			pruned = prune_ok ? sqlite3_changes(db_handle) : 0;
			unlink_unreferenced_files(pruned_paths);
		} while (pruned > 0);
	}

	if (active_conversation_id == conversation_id || active_session_id == conversation_id)
	{
		GList *convs = db_conversation_list();
		if (convs)
		{
			AIConversationInfo *first = (AIConversationInfo *)convs->data;
			active_conversation_id = first->id;
			active_session_id = first->id;
			db_free_conversation_list(convs);
		}
		else
		{
			active_conversation_id = db_conversation_create("New Conversation");
			active_session_id = active_conversation_id;
		}
	}
	return ok;
}

AIConversationInfo *db_conversation_get(gint64 conversation_id)
{
	if (!db_handle || conversation_id <= 0)
		return NULL;

	const char *sql = "SELECT id, user_id, title, parent_conversation_id, branch_message_id, is_deleted, created_at, updated_at, last_model_id "
	                  "FROM conversations WHERE id = ? LIMIT 1;";
	sqlite3_stmt *stmt = NULL;
	AIConversationInfo *info = NULL;

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		sqlite3_bind_int64(stmt, 1, conversation_id);
		if (sqlite3_step(stmt) == SQLITE_ROW)
		{
			info = g_new0(AIConversationInfo, 1);
			info->id = sqlite3_column_int64(stmt, 0);
			info->user_id = sqlite3_column_int64(stmt, 1);
			info->title = g_strdup((const gchar *)sqlite3_column_text(stmt, 2));
			if (sqlite3_column_type(stmt, 3) != SQLITE_NULL)
				info->parent_conversation_id = sqlite3_column_int64(stmt, 3);
			if (sqlite3_column_type(stmt, 4) != SQLITE_NULL)
				info->branch_message_id = sqlite3_column_int64(stmt, 4);
			info->is_deleted = sqlite3_column_int(stmt, 5) ? TRUE : FALSE;
			info->created_at = sqlite3_column_int64(stmt, 6);
			info->updated_at = sqlite3_column_int64(stmt, 7);
			if (sqlite3_column_type(stmt, 8) != SQLITE_NULL)
				info->last_model_id = sqlite3_column_int(stmt, 8);
		}
		sqlite3_finalize(stmt);
	}
	return info;
}

GList *db_conversation_list(void)
{
	if (!db_handle && !db_init())
		return NULL;

	const char *sql = "SELECT id, user_id, title, parent_conversation_id, branch_message_id, is_deleted, created_at, updated_at, last_model_id "
	                  "FROM conversations WHERE is_deleted = 0 ORDER BY updated_at DESC, id DESC;";
	sqlite3_stmt *stmt = NULL;
	GList *list = NULL;

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		while (sqlite3_step(stmt) == SQLITE_ROW)
		{
			AIConversationInfo *info = g_new0(AIConversationInfo, 1);
			info->id = sqlite3_column_int64(stmt, 0);
			info->user_id = sqlite3_column_int64(stmt, 1);
			info->title = g_strdup((const gchar *)sqlite3_column_text(stmt, 2));
			if (sqlite3_column_type(stmt, 3) != SQLITE_NULL)
				info->parent_conversation_id = sqlite3_column_int64(stmt, 3);
			if (sqlite3_column_type(stmt, 4) != SQLITE_NULL)
				info->branch_message_id = sqlite3_column_int64(stmt, 4);
			info->is_deleted = sqlite3_column_int(stmt, 5) ? TRUE : FALSE;
			info->created_at = sqlite3_column_int64(stmt, 6);
			info->updated_at = sqlite3_column_int64(stmt, 7);
			if (sqlite3_column_type(stmt, 8) != SQLITE_NULL)
				info->last_model_id = sqlite3_column_int(stmt, 8);
			list = g_list_append(list, info);
		}
		sqlite3_finalize(stmt);
	}
	return list;
}

gchar *db_conversation_generate_branch_title(gint64 parent_id)
{
	AIConversationInfo *info = db_conversation_get(parent_id);
	const gchar *orig_title = (info && info->title && *info->title) ? info->title : "Conversation";

	/* Find base title by stripping any existing ' (branched.*)' */
	gchar *base_title = g_strdup(orig_title);
	gchar *b_pos = g_strrstr(base_title, " (branched");
	if (b_pos)
		*b_pos = '\0';
	g_strstrip(base_title);
	if (!*base_title)
	{
		g_free(base_title);
		base_title = g_strdup("Conversation");
	}

	if (info)
		db_free_conversation_info(info);

	/* Check existing non-deleted titles for base_title and base_title (branched...) */
	const char *sql = "SELECT title FROM conversations WHERE is_deleted = 0 AND (title = ? OR title LIKE ?);";
	sqlite3_stmt *stmt = NULL;
	GHashTable *used_titles = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		gchar *pattern = g_strdup_printf("%s (branched%%", base_title);
		sqlite3_bind_text(stmt, 1, base_title, -1, SQLITE_TRANSIENT);
		sqlite3_bind_text(stmt, 2, pattern, -1, SQLITE_TRANSIENT);
		g_free(pattern);

		while (sqlite3_step(stmt) == SQLITE_ROW)
		{
			const gchar *t = (const gchar *)sqlite3_column_text(stmt, 0);
			if (t)
				g_hash_table_add(used_titles, g_strdup(t));
		}
		sqlite3_finalize(stmt);
	}

	/* Candidate 1: "Base (branched)" */
	gchar *cand1 = g_strdup_printf("%s (branched)", base_title);
	if (!g_hash_table_contains(used_titles, cand1))
	{
		g_hash_table_destroy(used_titles);
		g_free(base_title);
		return cand1;
	}
	g_free(cand1);

	/* Candidates 2, 3, 4...: "Base (branched %d)" */
	for (int num = 2; num < 10000; num++)
	{
		gchar *cand = g_strdup_printf("%s (branched %d)", base_title, num);
		if (!g_hash_table_contains(used_titles, cand))
		{
			g_hash_table_destroy(used_titles);
			g_free(base_title);
			return cand;
		}
		g_free(cand);
	}

	g_hash_table_destroy(used_titles);
	gchar *fallback = g_strdup_printf("%s (branched %u)", base_title, (guint)time(NULL));
	g_free(base_title);
	return fallback;
}

gint64 db_message_get_turn_end_id(gint64 message_id)
{
	if (message_id <= 0 || !db_handle)
		return message_id;

	/* If message_id is odd (user message), check if its paired AI response exists (message_id + 1) */
	if ((message_id % 2) != 0)
	{
		gint64 paired_id = message_id + 1;
		const char *sql = "SELECT COUNT(*) FROM messages WHERE id = ?;";
		sqlite3_stmt *stmt = NULL;
		gint count = 0;
		if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
		{
			sqlite3_bind_int64(stmt, 1, paired_id);
			if (sqlite3_step(stmt) == SQLITE_ROW)
				count = sqlite3_column_int(stmt, 0);
			sqlite3_finalize(stmt);
		}
		if (count > 0)
			return paired_id;
	}

	return message_id;
}

gint64 db_conversation_get_latest_message_id(gint64 conversation_id)
{
	if (conversation_id <= 0 || !db_handle)
		return 0;

	const char *sql =
		"WITH RECURSIVE ancestor_chain(conv_id, cutoff_msg_id) AS (\n"
		"    SELECT id, 9223372036854775807 FROM conversations WHERE id = ?\n"
		"    UNION ALL\n"
		/* A branch from an inherited message cuts the ancestors above it
		 * off there too: the smallest cutoff along the chain */
		"    SELECT c.parent_conversation_id, MIN(c.branch_message_id, ac.cutoff_msg_id)\n"
		"    FROM conversations c JOIN ancestor_chain ac ON c.id = ac.conv_id\n"
		"    WHERE c.parent_conversation_id IS NOT NULL\n"
		")\n"
		"SELECT COALESCE(MAX(m.id), 0)\n"
		"FROM ancestor_chain ac\n"
		"JOIN messages m ON m.conversation_id = ac.conv_id\n"
		"WHERE m.id <= ac.cutoff_msg_id;";

	sqlite3_stmt *stmt = NULL;
	gint64 max_id = 0;
	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		sqlite3_bind_int64(stmt, 1, conversation_id);
		if (sqlite3_step(stmt) == SQLITE_ROW)
			max_id = sqlite3_column_int64(stmt, 0);
		sqlite3_finalize(stmt);
	}
	return max_id;
}

gboolean db_conversation_set_last_model_id(gint64 conversation_id, gint model_id)
{
	if (!db_handle && !db_init())
		return FALSE;
	if (conversation_id <= 0)
		return FALSE;

	const char *sql = (model_id > 0)
		? "UPDATE conversations SET last_model_id = ? WHERE id = ?;"
		: "UPDATE conversations SET last_model_id = NULL WHERE id = ?;";
	sqlite3_stmt *stmt = NULL;
	gboolean ok = FALSE;

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		if (model_id > 0)
		{
			sqlite3_bind_int(stmt, 1, model_id);
			sqlite3_bind_int64(stmt, 2, conversation_id);
		}
		else
		{
			sqlite3_bind_int64(stmt, 1, conversation_id);
		}
		ok = (sqlite3_step(stmt) == SQLITE_DONE);
		sqlite3_finalize(stmt);
	}
	return ok;
}

gint db_conversation_get_last_model_id(gint64 conversation_id)
{
	if (!db_handle && !db_init())
		return 0;
	if (conversation_id <= 0)
		return 0;

	gint model_id = 0;
	const char *sql_conv = "SELECT last_model_id FROM conversations WHERE id = ? LIMIT 1;";
	sqlite3_stmt *stmt = NULL;
	if (sqlite3_prepare_v2(db_handle, sql_conv, -1, &stmt, NULL) == SQLITE_OK)
	{
		sqlite3_bind_int64(stmt, 1, conversation_id);
		if (sqlite3_step(stmt) == SQLITE_ROW)
		{
			if (sqlite3_column_type(stmt, 0) != SQLITE_NULL)
				model_id = sqlite3_column_int(stmt, 0);
		}
		sqlite3_finalize(stmt);
	}

	if (model_id > 0)
		return model_id;

	/* Fall back to checking the latest message in this conversation */
	const char *sql_msg = "SELECT ai_model_id FROM messages WHERE conversation_id = ? AND ai_model_id > 0 ORDER BY id DESC LIMIT 1;";
	if (sqlite3_prepare_v2(db_handle, sql_msg, -1, &stmt, NULL) == SQLITE_OK)
	{
		sqlite3_bind_int64(stmt, 1, conversation_id);
		if (sqlite3_step(stmt) == SQLITE_ROW)
		{
			model_id = sqlite3_column_int(stmt, 0);
		}
		sqlite3_finalize(stmt);
	}

	if (model_id > 0)
	{
		db_conversation_set_last_model_id(conversation_id, model_id);
	}
	return model_id;
}

gint64 db_conversation_branch(gint64 parent_id, gint64 branch_message_id, const gchar *custom_title)
{
	if (!db_handle && !db_init())
		return 0;

	if (parent_id <= 0)
		parent_id = db_get_active_conversation_id();

	if (parent_id <= 0)
		return 0;

	if (branch_message_id <= 0)
	{
		branch_message_id = db_conversation_get_latest_message_id(parent_id);
	}
	else
	{
		branch_message_id = db_message_get_turn_end_id(branch_message_id);
	}

	gchar *title = (custom_title && *custom_title) ?
		g_strdup(custom_title) : db_conversation_generate_branch_title(parent_id);

	gint64 now_ms = g_get_real_time() / 1000;
	gint64 branch_id = 0;

	const char *sql =
		"INSERT INTO conversations (title, parent_conversation_id, branch_message_id, is_deleted, created_at, updated_at)\n"
		"VALUES (?, ?, ?, 0, ?, ?);";

	sqlite3_stmt *stmt = NULL;
	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		sqlite3_bind_text(stmt, 1, title, -1, SQLITE_TRANSIENT);
		sqlite3_bind_int64(stmt, 2, parent_id);
		if (branch_message_id > 0)
			sqlite3_bind_int64(stmt, 3, branch_message_id);
		else
			sqlite3_bind_null(stmt, 3);
		sqlite3_bind_int64(stmt, 4, now_ms);
		sqlite3_bind_int64(stmt, 5, now_ms);

		if (sqlite3_step(stmt) == SQLITE_DONE)
		{
			branch_id = sqlite3_last_insert_rowid(db_handle);
		}
		sqlite3_finalize(stmt);
	}

	if (branch_id > 0)
	{
		gint parent_model_id = db_conversation_get_last_model_id(parent_id);
		if (parent_model_id > 0)
			db_conversation_set_last_model_id(branch_id, parent_model_id);
	}

	g_free(title);
	return branch_id;
}

gboolean db_conversation_is_branch(gint64 conversation_id)
{
	if (conversation_id <= 0 || !db_handle)
		return FALSE;
	AIConversationInfo *info = db_conversation_get(conversation_id);
	gboolean is_br = (info && info->parent_conversation_id > 0);
	if (info)
		db_free_conversation_info(info);
	return is_br;
}

gint64 db_conversation_get_parent(gint64 conversation_id)
{
	if (conversation_id <= 0 || !db_handle)
		return 0;
	AIConversationInfo *info = db_conversation_get(conversation_id);
	gint64 pid = info ? info->parent_conversation_id : 0;
	if (info)
		db_free_conversation_info(info);
	return pid;
}

gint64 db_conversation_get_branch_point(gint64 conversation_id)
{
	if (conversation_id <= 0 || !db_handle)
		return 0;
	AIConversationInfo *info = db_conversation_get(conversation_id);
	gint64 bpt = info ? info->branch_message_id : 0;
	if (info)
		db_free_conversation_info(info);
	return bpt;
}

void db_free_branch_target(AIConversationBranchTarget *target)
{
	if (!target)
		return;
	g_free(target->title);
	g_free(target);
}

void db_free_branch_targets(GList *targets)
{
	g_list_free_full(targets, (GDestroyNotify)db_free_branch_target);
}

GList *db_conversation_get_branch_targets(gint64 msg_id, gint64 current_conv_id)
{
	if ((!db_handle && !db_init()) || msg_id <= 0)
		return NULL;

	gint64 turn_end_id = db_message_get_turn_end_id(msg_id);
	if (turn_end_id <= 0)
		turn_end_id = msg_id;

	/* 1. Find conversation where turn_end_id originally occurred */
	gint64 orig_conv_id = 0;
	sqlite3_stmt *stmt = NULL;
	const char *sql_orig = "SELECT conversation_id FROM messages WHERE id = ?;";
	if (sqlite3_prepare_v2(db_handle, sql_orig, -1, &stmt, NULL) == SQLITE_OK)
	{
		sqlite3_bind_int64(stmt, 1, turn_end_id);
		if (sqlite3_step(stmt) == SQLITE_ROW)
			orig_conv_id = sqlite3_column_int64(stmt, 0);
		sqlite3_finalize(stmt);
	}
	if (orig_conv_id <= 0)
		return NULL;

	GList *targets = NULL;

	/* 2. Check if current_conv_id diverged from orig_conv_id at turn_end_id (directly or via ancestor) */
	gboolean can_switch_to_parent = FALSE;
	if (current_conv_id > 0 && current_conv_id != orig_conv_id)
	{
		const char *sql_check_anc =
			"WITH RECURSIVE ancestors(conv_id, parent_id, branch_msg) AS (\n"
			"    SELECT id, parent_conversation_id, branch_message_id FROM conversations WHERE id = ?\n"
			"    UNION ALL\n"
			"    SELECT c.id, c.parent_conversation_id, c.branch_message_id FROM conversations c\n"
			"    JOIN ancestors a ON c.id = a.parent_id\n"
			")\n"
			"SELECT 1 FROM ancestors WHERE parent_id = ? AND branch_msg = ? LIMIT 1;";
		if (sqlite3_prepare_v2(db_handle, sql_check_anc, -1, &stmt, NULL) == SQLITE_OK)
		{
			sqlite3_bind_int64(stmt, 1, current_conv_id);
			sqlite3_bind_int64(stmt, 2, orig_conv_id);
			sqlite3_bind_int64(stmt, 3, turn_end_id);
			if (sqlite3_step(stmt) == SQLITE_ROW)
				can_switch_to_parent = TRUE;
			sqlite3_finalize(stmt);
		}
	}

	if (can_switch_to_parent)
	{
		/* Fetch parent conversation if active (is_deleted = 0) */
		const char *sql_parent = "SELECT id, title FROM conversations WHERE id = ? AND is_deleted = 0;";
		if (sqlite3_prepare_v2(db_handle, sql_parent, -1, &stmt, NULL) == SQLITE_OK)
		{
			sqlite3_bind_int64(stmt, 1, orig_conv_id);
			if (sqlite3_step(stmt) == SQLITE_ROW)
			{
				AIConversationBranchTarget *t = g_new0(AIConversationBranchTarget, 1);
				t->id = sqlite3_column_int64(stmt, 0);
				const gchar *txt = (const gchar *)sqlite3_column_text(stmt, 1);
				t->title = g_strdup(txt ? txt : "Original Conversation");
				t->is_parent = TRUE;
				targets = g_list_append(targets, t);
			}
			sqlite3_finalize(stmt);
		}
	}

	/* 3. Find active child branches that diverged at (orig_conv_id, turn_end_id) */
	const char *sql_children =
		"SELECT id, title FROM conversations\n"
		"WHERE parent_conversation_id = ? AND branch_message_id = ? AND is_deleted = 0 AND id != ?\n"
		"ORDER BY id ASC;";
	if (sqlite3_prepare_v2(db_handle, sql_children, -1, &stmt, NULL) == SQLITE_OK)
	{
		sqlite3_bind_int64(stmt, 1, orig_conv_id);
		sqlite3_bind_int64(stmt, 2, turn_end_id);
		sqlite3_bind_int64(stmt, 3, current_conv_id);
		while (sqlite3_step(stmt) == SQLITE_ROW)
		{
			AIConversationBranchTarget *t = g_new0(AIConversationBranchTarget, 1);
			t->id = sqlite3_column_int64(stmt, 0);
			const gchar *txt = (const gchar *)sqlite3_column_text(stmt, 1);
			t->title = g_strdup(txt ? txt : "Branched Conversation");
			t->is_parent = FALSE;
			targets = g_list_append(targets, t);
		}
		sqlite3_finalize(stmt);
	}

	return targets;
}

gint db_message_get_branch_count(gint64 msg_id, gint64 current_conv_id)
{
	GList *targets = db_conversation_get_branch_targets(msg_id, current_conv_id);
	if (!targets)
		return 0;

	gint count = (gint)g_list_length(targets);
	db_free_branch_targets(targets);
	return count;
}

void db_free_conversation_info(AIConversationInfo *info)
{
	if (!info)
		return;
	g_free(info->title);
	g_free(info);
}

void db_free_conversation_list(GList *list)
{
	g_list_free_full(list, (GDestroyNotify)db_free_conversation_info);
}

gchar *ai_sidekick_generate_title_from_text(const gchar *content, gsize max_len)
{
	if (!content || !*content)
		return g_strdup("New Conversation");

	if (max_len == 0)
		max_len = 36;

	/* Find first non-empty line and skip leading markdown symbols (#, >, -, *, numbers) */
	const gchar *p = content;
	while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
		p++;

	while (*p == '#' || *p == '>' || *p == '-' || *p == '*' || g_ascii_isdigit(*p) || *p == '.' || *p == ' ')
	{
		if (*p == '\n' || *p == '\r')
			break;
		p++;
	}

	while (*p == ' ' || *p == '\t')
		p++;

	if (!*p)
		p = content;

	/* Collect text until end of first line, replacing newlines/tabs with space */
	GString *res = g_string_new("");
	gboolean in_space = FALSE;

	const gchar *iter = p;
	while (*iter && *iter != '\n' && *iter != '\r')
	{
		gunichar ch = g_utf8_get_char(iter);
		if (g_unichar_isspace(ch))
		{
			if (!in_space && res->len > 0)
			{
				g_string_append_c(res, ' ');
				in_space = TRUE;
			}
		}
		else
		{
			gchar buf[8] = {0};
			gint len = g_unichar_to_utf8(ch, buf);
			g_string_append_len(res, buf, len);
			in_space = FALSE;
		}
		iter = g_utf8_next_char(iter);
	}

	gchar *str = g_string_free(res, FALSE);
	g_strstrip(str);

	if (!*str)
	{
		g_free(str);
		return g_strdup("New Conversation");
	}

	/* UTF-8 truncate if longer than max_len */
	glong char_count = g_utf8_strlen(str, -1);
	if ((gsize)char_count > max_len)
	{
		gsize target_chars = (max_len > 3) ? (max_len - 3) : max_len;
		gchar *end_ptr = g_utf8_offset_to_pointer(str, target_chars);
		gchar *truncated = g_strndup(str, end_ptr - str);
		g_strstrip(truncated);
		gchar *final_title = g_strdup_printf("%s...", truncated);
		g_free(truncated);
		g_free(str);
		return final_title;
	}

	return str;
}

GList *db_conversation_list_summaries(void)
{
	if (!db_handle && !db_init())
		return NULL;

	const char *sql =
		"SELECT c.id, c.user_id, c.title, c.created_at, c.updated_at, "
		"       (SELECT COUNT(*) FROM messages WHERE conversation_id = c.id) AS msg_count, "
		"       (SELECT content FROM messages WHERE conversation_id = c.id AND role = 1 ORDER BY id ASC LIMIT 1) AS first_msg, "
		"       (SELECT \"1st_timestamp\" FROM messages WHERE conversation_id = c.id AND role = 1 ORDER BY id ASC LIMIT 1) AS first_msg_ts, "
		"       c.parent_conversation_id, c.branch_message_id "
		"FROM conversations c "
		"WHERE c.is_deleted = 0 "
		"ORDER BY c.updated_at DESC, c.id DESC;";

	sqlite3_stmt *stmt = NULL;
	GList *list = NULL;

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		while (sqlite3_step(stmt) == SQLITE_ROW)
		{
			AIConversationSummary *s = g_new0(AIConversationSummary, 1);
			s->id = sqlite3_column_int64(stmt, 0);
			s->user_id = sqlite3_column_int64(stmt, 1);
			s->title = g_strdup((const gchar *)sqlite3_column_text(stmt, 2));
			s->created_at = sqlite3_column_int64(stmt, 3);
			s->updated_at = sqlite3_column_int64(stmt, 4);
			s->message_count = (guint)sqlite3_column_int(stmt, 5);
			const gchar *first_m = (const gchar *)sqlite3_column_text(stmt, 6);
			s->first_user_message = first_m ? g_strdup(first_m) : NULL;
			s->first_message_ts = sqlite3_column_int64(stmt, 7);
			if (s->first_message_ts <= 0)
				s->first_message_ts = s->created_at;
			if (sqlite3_column_type(stmt, 8) != SQLITE_NULL)
				s->parent_conversation_id = sqlite3_column_int64(stmt, 8);
			if (sqlite3_column_type(stmt, 9) != SQLITE_NULL)
				s->branch_message_id = sqlite3_column_int64(stmt, 9);
			list = g_list_append(list, s);
		}
		sqlite3_finalize(stmt);
	}
	return list;
}

void db_free_conversation_summary(AIConversationSummary *summary)
{
	if (!summary)
		return;
	g_free(summary->title);
	g_free(summary->first_user_message);
	g_free(summary);
}

void db_free_conversation_summary_list(GList *list)
{
	g_list_free_full(list, (GDestroyNotify)db_free_conversation_summary);
}

gint64 db_get_active_conversation_id(void)
{
	if (active_conversation_id <= 0)
	{
		if (!db_handle)
			db_init();
	}
	return active_conversation_id;
}

void db_set_active_conversation_id(gint64 conversation_id)
{
	active_conversation_id = conversation_id;
	active_session_id = conversation_id;
}

/* -------------------------------------------------------------------------- */
/* Backward Compatibility Aliases for Sessions                                */
/* -------------------------------------------------------------------------- */

gint64 db_session_create(const gchar *title)
{
	return db_conversation_create(title);
}

gboolean db_session_update_title(gint64 session_id, const gchar *title)
{
	return db_conversation_update_title(session_id, title);
}

gboolean db_session_delete(gint64 session_id)
{
	return db_conversation_delete(session_id);
}

AISessionInfo *db_session_get(gint64 session_id)
{
	return db_conversation_get(session_id);
}

GList *db_session_list(void)
{
	return db_conversation_list();
}

void db_free_session_info(AISessionInfo *info)
{
	db_free_conversation_info(info);
}

void db_free_session_list(GList *list)
{
	db_free_conversation_list(list);
}

gint64 db_get_active_session_id(void)
{
	return db_get_active_conversation_id();
}

void db_set_active_session_id(gint64 session_id)
{
	db_set_active_conversation_id(session_id);
}

/* -------------------------------------------------------------------------- */
/* Approach A: Odd/Even Messages Management & Status Tracking                */
/* -------------------------------------------------------------------------- */

gint64 db_message_add_user_request(gint64 conversation_id, const gchar *content, gint ai_model_id, gint status)
{
	if (!content)
		return 0;

	if (conversation_id <= 0)
		conversation_id = db_get_active_conversation_id();

	if (conversation_id <= 0)
	{
		conversation_id = db_conversation_create("New Conversation");
		active_conversation_id = conversation_id;
		active_session_id = conversation_id;
	}

	if (!db_handle && !db_init())
		return 0;

	/* Atomic reservation of next odd ID using BEGIN IMMEDIATE transaction */
	sqlite3_exec(db_handle, "BEGIN IMMEDIATE;", NULL, NULL, NULL);

	const char *q_max = "SELECT COALESCE(MAX(id), 0) FROM messages;";
	sqlite3_stmt *stmt = NULL;
	gint64 max_id = 0;
	if (sqlite3_prepare_v2(db_handle, q_max, -1, &stmt, NULL) == SQLITE_OK)
	{
		if (sqlite3_step(stmt) == SQLITE_ROW)
			max_id = sqlite3_column_int64(stmt, 0);
		sqlite3_finalize(stmt);
	}

	/* User messages always get odd numbers: 1, 3, 5, 7... */
	gint64 user_msg_id = (max_id % 2 == 0) ? (max_id + 1) : (max_id + 2);
	gint64 now_ms = g_get_real_time() / 1000;

	const char *sql = "INSERT INTO messages (id, conversation_id, role, content, \"1st_timestamp\", \"2nd_timestamp\", status, ai_model_id) "
	                  "VALUES (?, ?, ?, ?, ?, ?, ?, ?);";
	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		sqlite3_bind_int64(stmt, 1, user_msg_id);
		sqlite3_bind_int64(stmt, 2, conversation_id);
		sqlite3_bind_int(stmt, 3, AI_ROLE_USER);
		sqlite3_bind_text(stmt, 4, content, -1, SQLITE_TRANSIENT);
		sqlite3_bind_int64(stmt, 5, now_ms);
		sqlite3_bind_null(stmt, 6); /* 2nd_timestamp is NULL initially */
		sqlite3_bind_int(stmt, 7, status > 0 ? status : AI_MESSAGE_STATUS_SENT);
		if (ai_model_id > 0)
			sqlite3_bind_int(stmt, 8, ai_model_id);
		else
			sqlite3_bind_null(stmt, 8);

		sqlite3_step(stmt);
		sqlite3_finalize(stmt);
	}

	/* Update conversation updated_at */
	const char *upd_sql = "UPDATE conversations SET updated_at = ? WHERE id = ?;";
	if (sqlite3_prepare_v2(db_handle, upd_sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		sqlite3_bind_int64(stmt, 1, now_ms);
		sqlite3_bind_int64(stmt, 2, conversation_id);
		sqlite3_step(stmt);
		sqlite3_finalize(stmt);
	}

	/* Auto-update conversation title if it is default 'New Conversation' */
	const char *q_cur_title = "SELECT title FROM conversations WHERE id = ? LIMIT 1;";
	sqlite3_stmt *t_stmt = NULL;
	gchar *cur_title = NULL;
	if (sqlite3_prepare_v2(db_handle, q_cur_title, -1, &t_stmt, NULL) == SQLITE_OK)
	{
		sqlite3_bind_int64(t_stmt, 1, conversation_id);
		if (sqlite3_step(t_stmt) == SQLITE_ROW)
		{
			const gchar *ct = (const gchar *)sqlite3_column_text(t_stmt, 0);
			if (ct)
				cur_title = g_strdup(ct);
		}
		sqlite3_finalize(t_stmt);
	}

	if (!cur_title || g_strcmp0(cur_title, "New Conversation") == 0 || !*cur_title)
	{
		guint max_t_len = (history_title_max_len >= 10) ? history_title_max_len : 36;
		gchar *auto_title = ai_sidekick_generate_title_from_text(content, max_t_len);
		const char *upd_title_sql = "UPDATE conversations SET title = ? WHERE id = ?;";
		sqlite3_stmt *u_stmt = NULL;
		if (sqlite3_prepare_v2(db_handle, upd_title_sql, -1, &u_stmt, NULL) == SQLITE_OK)
		{
			sqlite3_bind_text(u_stmt, 1, auto_title, -1, SQLITE_TRANSIENT);
			sqlite3_bind_int64(u_stmt, 2, conversation_id);
			sqlite3_step(u_stmt);
			sqlite3_finalize(u_stmt);
		}
		g_free(auto_title);
	}
	g_free(cur_title);

	sqlite3_exec(db_handle, "COMMIT;", NULL, NULL, NULL);
	return user_msg_id;
}

gint64 db_message_add_response(gint64 request_id, gint64 conversation_id, gint role, const gchar *content,
                               gint ai_model_id, gint status, gint64 first_token_ts, gint64 last_token_ts)
{
	if (!content)
		return 0;

	if (conversation_id <= 0)
		conversation_id = db_get_active_conversation_id();

	if (!db_handle && !db_init())
		return 0;

	/* Responses are even numbered and paired to request_id + 1 */
	gint64 response_id = (request_id > 0) ? (request_id + 1) : 0;
	if (response_id <= 0)
	{
		const char *q_max = "SELECT COALESCE(MAX(id), 0) FROM messages;";
		sqlite3_stmt *stmt = NULL;
		gint64 max_id = 0;
		if (sqlite3_prepare_v2(db_handle, q_max, -1, &stmt, NULL) == SQLITE_OK)
		{
			if (sqlite3_step(stmt) == SQLITE_ROW)
				max_id = sqlite3_column_int64(stmt, 0);
			sqlite3_finalize(stmt);
		}
		response_id = (max_id % 2 == 1) ? (max_id + 1) : (max_id + 2);
	}

	gint64 now_ms = g_get_real_time() / 1000;
	gint64 first_ts = (first_token_ts > 0) ? first_token_ts : (last_token_ts > 0 ? last_token_ts : now_ms);
	gint64 second_ts = (last_token_ts > 0) ? last_token_ts : first_ts;

	sqlite3_stmt *stmt = NULL;
	const char *sql = "INSERT INTO messages (id, conversation_id, role, content, \"1st_timestamp\", \"2nd_timestamp\", status, ai_model_id) "
	                  "VALUES (?, ?, ?, ?, ?, ?, ?, ?);";
	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		sqlite3_bind_int64(stmt, 1, response_id);
		sqlite3_bind_int64(stmt, 2, conversation_id);
		sqlite3_bind_int(stmt, 3, role);
		sqlite3_bind_text(stmt, 4, content, -1, SQLITE_TRANSIENT);
		sqlite3_bind_int64(stmt, 5, first_ts);
		sqlite3_bind_int64(stmt, 6, second_ts);
		sqlite3_bind_int(stmt, 7, status > 0 ? status : AI_MESSAGE_STATUS_COMPLETED);
		if (ai_model_id > 0)
			sqlite3_bind_int(stmt, 8, ai_model_id);
		else
			sqlite3_bind_null(stmt, 8);

		sqlite3_step(stmt);
		sqlite3_finalize(stmt);
	}

	/* Update conversation updated_at */
	const char *upd_sql = "UPDATE conversations SET updated_at = ? WHERE id = ?;";
	if (sqlite3_prepare_v2(db_handle, upd_sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		sqlite3_bind_int64(stmt, 1, second_ts);
		sqlite3_bind_int64(stmt, 2, conversation_id);
		sqlite3_step(stmt);
		sqlite3_finalize(stmt);
	}

	return response_id;
}

gboolean db_message_update_status(gint64 message_id, gint status)
{
	if (!db_handle || message_id <= 0)
		return FALSE;

	const char *sql = "UPDATE messages SET status = ? WHERE id = ?;";
	sqlite3_stmt *stmt = NULL;
	gboolean ok = FALSE;

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		sqlite3_bind_int(stmt, 1, status);
		sqlite3_bind_int64(stmt, 2, message_id);
		ok = (sqlite3_step(stmt) == SQLITE_DONE);
		sqlite3_finalize(stmt);
	}
	return ok;
}

gboolean db_message_update_tokens(gint64 message_id, gint64 first_token_ts, gint64 last_token_ts)
{
	if (!db_handle || message_id <= 0)
		return FALSE;

	const char *sql = "UPDATE messages SET \"1st_timestamp\" = ?, \"2nd_timestamp\" = ? WHERE id = ?;";
	sqlite3_stmt *stmt = NULL;
	gboolean ok = FALSE;

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		if (first_token_ts > 0)
			sqlite3_bind_int64(stmt, 1, first_token_ts);
		else
			sqlite3_bind_null(stmt, 1);
		if (last_token_ts > 0)
			sqlite3_bind_int64(stmt, 2, last_token_ts);
		else
			sqlite3_bind_null(stmt, 2);
		sqlite3_bind_int64(stmt, 3, message_id);
		ok = (sqlite3_step(stmt) == SQLITE_DONE);
		sqlite3_finalize(stmt);
	}
	return ok;
}

gboolean db_message_mark_sent(gint64 message_id, gint64 sent_time_ms)
{
	if (!db_handle || message_id <= 0)
		return FALSE;

	const char *sql = "UPDATE messages SET \"2nd_timestamp\" = ?, status = ? WHERE id = ?;";
	sqlite3_stmt *stmt = NULL;
	gboolean ok = FALSE;

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		sqlite3_bind_int64(stmt, 1, sent_time_ms);
		sqlite3_bind_int(stmt, 2, AI_MESSAGE_STATUS_SENT);
		sqlite3_bind_int64(stmt, 3, message_id);
		ok = (sqlite3_step(stmt) == SQLITE_DONE);
		sqlite3_finalize(stmt);
	}
	return ok;
}

GList *db_message_list_by_conversation(gint64 conversation_id)
{
	if (!db_handle && !db_init())
		return NULL;

	const char *sql =
		"WITH RECURSIVE ancestor_chain(conv_id, cutoff_msg_id, depth) AS (\n"
		"    SELECT id, 9223372036854775807 AS cutoff_msg_id, 0 AS depth\n"
		"    FROM conversations\n"
		"    WHERE id = ?\n"
		"    UNION ALL\n"
		/* A branch from an inherited message cuts the ancestors above it
		 * off there too: the smallest cutoff along the chain */
		"    SELECT c.parent_conversation_id, MIN(c.branch_message_id, ac.cutoff_msg_id), ac.depth + 1\n"
		"    FROM conversations c\n"
		"    JOIN ancestor_chain ac ON c.id = ac.conv_id\n"
		"    WHERE c.parent_conversation_id IS NOT NULL\n"
		")\n"
		"SELECT m.id, m.conversation_id, m.role, m.content, m.ai_model_id, \"1st_timestamp\", \n"
		"       \"2nd_timestamp\", status, attach_list \n"
		"FROM ancestor_chain ac \n"
		"JOIN messages m ON m.conversation_id = ac.conv_id \n"
		"WHERE m.id <= ac.cutoff_msg_id \n"
		"ORDER BY m.id ASC;";

	sqlite3_stmt *stmt = NULL;
	GList *list = NULL;

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		sqlite3_bind_int64(stmt, 1, conversation_id);
		while (sqlite3_step(stmt) == SQLITE_ROW)
		{
			AIMessageInfo *info = g_new0(AIMessageInfo, 1);
			info->id = sqlite3_column_int64(stmt, 0);
			info->conversation_id = sqlite3_column_int64(stmt, 1);
			info->role = sqlite3_column_int(stmt, 2);
			info->content = g_strdup((const gchar *)sqlite3_column_text(stmt, 3));
			if (sqlite3_column_type(stmt, 4) != SQLITE_NULL)
				info->ai_model_id = sqlite3_column_int(stmt, 4);
			else
				info->ai_model_id = 0;
			info->first_timestamp = sqlite3_column_int64(stmt, 5);
			if (sqlite3_column_type(stmt, 6) != SQLITE_NULL)
				info->second_timestamp = sqlite3_column_int64(stmt, 6);
			else
				info->second_timestamp = 0;
			info->status = sqlite3_column_int(stmt, 7);
			if (sqlite3_column_type(stmt, 8) != SQLITE_NULL)
				info->attach_list = g_strdup((const gchar *)sqlite3_column_text(stmt, 8));
			info->created_at = info->first_timestamp / 1000;
			list = g_list_append(list, info);
		}
		sqlite3_finalize(stmt);
	}
	return list;
}

AIMessageInfo *db_message_get(gint64 message_id)
{
	if (!db_handle && !db_init())
		return NULL;

	const char *sql = "SELECT id, conversation_id, role, content, ai_model_id, \"1st_timestamp\", \"2nd_timestamp\", status, attach_list FROM messages WHERE id = ? LIMIT 1;";
	sqlite3_stmt *stmt = NULL;
	AIMessageInfo *info = NULL;

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		sqlite3_bind_int64(stmt, 1, message_id);
		if (sqlite3_step(stmt) == SQLITE_ROW)
		{
			info = g_new0(AIMessageInfo, 1);
			info->id = sqlite3_column_int64(stmt, 0);
			info->conversation_id = sqlite3_column_int64(stmt, 1);
			info->role = sqlite3_column_int(stmt, 2);
			info->content = g_strdup((const gchar *)sqlite3_column_text(stmt, 3));
			if (sqlite3_column_type(stmt, 4) != SQLITE_NULL)
				info->ai_model_id = sqlite3_column_int(stmt, 4);
			else
				info->ai_model_id = 0;
			info->first_timestamp = sqlite3_column_int64(stmt, 5);
			if (sqlite3_column_type(stmt, 6) != SQLITE_NULL)
				info->second_timestamp = sqlite3_column_int64(stmt, 6);
			info->status = sqlite3_column_int(stmt, 7);
			if (sqlite3_column_type(stmt, 8) != SQLITE_NULL)
				info->attach_list = g_strdup((const gchar *)sqlite3_column_text(stmt, 8));
		}
		sqlite3_finalize(stmt);
	}
	return info;
}

void db_free_message_info(AIMessageInfo *info)
{
	if (!info)
		return;
	g_free(info->content);
	g_free(info->attach_list);
	g_free(info);
}

void db_free_message_list(GList *list)
{
	g_list_free_full(list, (GDestroyNotify)db_free_message_info);
}

gboolean db_message_set_attach_list(gint64 message_id, const gchar *attach_list_json)
{
	if (!db_handle || message_id <= 0)
		return FALSE;

	const char *sql = "UPDATE messages SET attach_list = ? WHERE id = ?;";
	sqlite3_stmt *stmt = NULL;
	gboolean ok = FALSE;

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		if (attach_list_json && *attach_list_json)
			sqlite3_bind_text(stmt, 1, attach_list_json, -1, SQLITE_STATIC);
		else
			sqlite3_bind_null(stmt, 1);
		sqlite3_bind_int64(stmt, 2, message_id);
		ok = (sqlite3_step(stmt) == SQLITE_DONE);
		sqlite3_finalize(stmt);
	}
	return ok;
}

GList *db_message_get_attachment_ids(gint64 message_id)
{
	if (!db_handle || message_id <= 0)
		return NULL;

	AIMessageInfo *msg = db_message_get(message_id);
	if (!msg)
		return NULL;

	GList *ids = NULL;
	if (msg->attach_list && *msg->attach_list)
	{
		const gchar *p = msg->attach_list;
		while (*p)
		{
			if (g_ascii_isdigit(*p))
			{
				gint64 val = g_ascii_strtoll(p, (gchar **)&p, 10);
				gint64 *id_ptr = g_new(gint64, 1);
				*id_ptr = val;
				ids = g_list_append(ids, id_ptr);
			}
			else
			{
				p++;
			}
		}
	}
	db_free_message_info(msg);
	return ids;
}

/* -------------------------------------------------------------------------- */
/* Attachment Database Operations                                             */
/* -------------------------------------------------------------------------- */

gint64 db_attachment_add(gint64 conversation_id, const gchar *original_filename,
	const gchar *stored_path, gint64 file_size,
	const gchar *mime_type, const gchar *file_hash,
	const gchar *source_type)
{
	if (!db_handle && !db_init())
		return 0;
	if (!original_filename || !stored_path || !file_hash)
		return 0;

	if (conversation_id <= 0)
		conversation_id = db_get_active_conversation_id();

	const char *sql =
		"INSERT INTO attachments (conversation_id, message_id, original_filename, "
		"                         stored_path, file_size, mime_type, file_hash, "
		"                         source_type, created_at) "
		"VALUES (?, 0, ?, ?, ?, ?, ?, ?, ?);";
	sqlite3_stmt *stmt = NULL;
	gint64 new_id = 0;

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		gint64 now_ms = g_get_real_time() / 1000;
		sqlite3_bind_int64(stmt, 1, conversation_id);
		sqlite3_bind_text(stmt, 2, original_filename, -1, SQLITE_STATIC);
		sqlite3_bind_text(stmt, 3, stored_path, -1, SQLITE_STATIC);
		sqlite3_bind_int64(stmt, 4, file_size);
		sqlite3_bind_text(stmt, 5, mime_type ? mime_type : "application/octet-stream", -1, SQLITE_STATIC);
		sqlite3_bind_text(stmt, 6, file_hash, -1, SQLITE_STATIC);
		sqlite3_bind_text(stmt, 7, source_type ? source_type : "local", -1, SQLITE_STATIC);
		sqlite3_bind_int64(stmt, 8, now_ms);

		if (sqlite3_step(stmt) == SQLITE_DONE)
			new_id = sqlite3_last_insert_rowid(db_handle);
		sqlite3_finalize(stmt);
	}
	return new_id;
}

AIAttachmentInfo *db_attachment_get(gint64 id)
{
	if (!db_handle && !db_init())
		return NULL;
	if (id <= 0)
		return NULL;

	const char *sql =
		"SELECT id, conversation_id, message_id, original_filename, stored_path, "
		"       file_size, mime_type, file_hash, source_type, created_at "
		"FROM attachments WHERE id = ? LIMIT 1;";
	sqlite3_stmt *stmt = NULL;
	AIAttachmentInfo *info = NULL;

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		sqlite3_bind_int64(stmt, 1, id);
		if (sqlite3_step(stmt) == SQLITE_ROW)
		{
			info = g_new0(AIAttachmentInfo, 1);
			info->id = sqlite3_column_int64(stmt, 0);
			info->conversation_id = sqlite3_column_int64(stmt, 1);
			info->message_id = sqlite3_column_int64(stmt, 2);
			info->original_filename = g_strdup((const gchar *)sqlite3_column_text(stmt, 3));
			info->stored_path = g_strdup((const gchar *)sqlite3_column_text(stmt, 4));
			info->file_size = sqlite3_column_int64(stmt, 5);
			info->mime_type = g_strdup((const gchar *)sqlite3_column_text(stmt, 6));
			info->file_hash = g_strdup((const gchar *)sqlite3_column_text(stmt, 7));
			info->source_type = g_strdup((const gchar *)sqlite3_column_text(stmt, 8));
			info->created_at = sqlite3_column_int64(stmt, 9);
		}
		sqlite3_finalize(stmt);
	}
	return info;
}

AIAttachmentInfo *db_attachment_find_by_hash(const gchar *hash)
{
	if (!db_handle && !db_init())
		return NULL;
	if (!hash || !*hash)
		return NULL;

	const char *sql =
		"SELECT id, conversation_id, message_id, original_filename, stored_path, "
		"       file_size, mime_type, file_hash, source_type, created_at "
		"FROM attachments WHERE file_hash = ? ORDER BY id DESC LIMIT 1;";
	sqlite3_stmt *stmt = NULL;
	AIAttachmentInfo *info = NULL;

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		sqlite3_bind_text(stmt, 1, hash, -1, SQLITE_STATIC);
		if (sqlite3_step(stmt) == SQLITE_ROW)
		{
			info = g_new0(AIAttachmentInfo, 1);
			info->id = sqlite3_column_int64(stmt, 0);
			info->conversation_id = sqlite3_column_int64(stmt, 1);
			info->message_id = sqlite3_column_int64(stmt, 2);
			info->original_filename = g_strdup((const gchar *)sqlite3_column_text(stmt, 3));
			info->stored_path = g_strdup((const gchar *)sqlite3_column_text(stmt, 4));
			info->file_size = sqlite3_column_int64(stmt, 5);
			info->mime_type = g_strdup((const gchar *)sqlite3_column_text(stmt, 6));
			info->file_hash = g_strdup((const gchar *)sqlite3_column_text(stmt, 7));
			info->source_type = g_strdup((const gchar *)sqlite3_column_text(stmt, 8));
			info->created_at = sqlite3_column_int64(stmt, 9);
		}
		sqlite3_finalize(stmt);
	}
	return info;
}

AIAttachmentInfo *db_attachment_find_by_hash_and_conversation(const gchar *hash, gint64 conversation_id)
{
	if (!db_handle && !db_init())
		return NULL;
	if (!hash || !*hash || conversation_id <= 0)
		return NULL;

	const char *sql =
		"SELECT id, conversation_id, message_id, original_filename, stored_path, "
		"       file_size, mime_type, file_hash, source_type, created_at "
		"FROM attachments WHERE file_hash = ? AND conversation_id = ? ORDER BY id ASC LIMIT 1;";
	sqlite3_stmt *stmt = NULL;
	AIAttachmentInfo *info = NULL;

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		sqlite3_bind_text(stmt, 1, hash, -1, SQLITE_STATIC);
		sqlite3_bind_int64(stmt, 2, conversation_id);
		if (sqlite3_step(stmt) == SQLITE_ROW)
		{
			info = g_new0(AIAttachmentInfo, 1);
			info->id = sqlite3_column_int64(stmt, 0);
			info->conversation_id = sqlite3_column_int64(stmt, 1);
			info->message_id = sqlite3_column_int64(stmt, 2);
			info->original_filename = g_strdup((const gchar *)sqlite3_column_text(stmt, 3));
			info->stored_path = g_strdup((const gchar *)sqlite3_column_text(stmt, 4));
			info->file_size = sqlite3_column_int64(stmt, 5);
			info->mime_type = g_strdup((const gchar *)sqlite3_column_text(stmt, 6));
			info->file_hash = g_strdup((const gchar *)sqlite3_column_text(stmt, 7));
			info->source_type = g_strdup((const gchar *)sqlite3_column_text(stmt, 8));
			info->created_at = sqlite3_column_int64(stmt, 9);
		}
		sqlite3_finalize(stmt);
	}
	return info;
}

GList *db_attachment_find_all_by_hash_and_conversation(const gchar *hash, gint64 conversation_id)
{
	if (!db_handle && !db_init())
		return NULL;
	if (!hash || !*hash || conversation_id <= 0)
		return NULL;

	const char *sql =
		"SELECT id, conversation_id, message_id, original_filename, stored_path, "
		"       file_size, mime_type, file_hash, source_type, created_at "
		"FROM attachments WHERE file_hash = ? AND conversation_id = ? ORDER BY id ASC;";
	sqlite3_stmt *stmt = NULL;
	GList *list = NULL;

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		sqlite3_bind_text(stmt, 1, hash, -1, SQLITE_STATIC);
		sqlite3_bind_int64(stmt, 2, conversation_id);
		while (sqlite3_step(stmt) == SQLITE_ROW)
		{
			AIAttachmentInfo *info = g_new0(AIAttachmentInfo, 1);
			info->id = sqlite3_column_int64(stmt, 0);
			info->conversation_id = sqlite3_column_int64(stmt, 1);
			info->message_id = sqlite3_column_int64(stmt, 2);
			info->original_filename = g_strdup((const gchar *)sqlite3_column_text(stmt, 3));
			info->stored_path = g_strdup((const gchar *)sqlite3_column_text(stmt, 4));
			info->file_size = sqlite3_column_int64(stmt, 5);
			info->mime_type = g_strdup((const gchar *)sqlite3_column_text(stmt, 6));
			info->file_hash = g_strdup((const gchar *)sqlite3_column_text(stmt, 7));
			info->source_type = g_strdup((const gchar *)sqlite3_column_text(stmt, 8));
			info->created_at = sqlite3_column_int64(stmt, 9);
			list = g_list_append(list, info);
		}
		sqlite3_finalize(stmt);
	}
	return list;
}

GList *db_attachment_list_by_conversation(gint64 conversation_id)
{
	if (!db_handle && !db_init())
		return NULL;
	if (conversation_id <= 0)
		return NULL;

	const char *sql =
		"SELECT id, conversation_id, message_id, original_filename, stored_path, "
		"       file_size, mime_type, file_hash, source_type, created_at "
		"FROM attachments WHERE conversation_id = ? ORDER BY id ASC;";
	sqlite3_stmt *stmt = NULL;
	GList *list = NULL;

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		sqlite3_bind_int64(stmt, 1, conversation_id);
		while (sqlite3_step(stmt) == SQLITE_ROW)
		{
			AIAttachmentInfo *info = g_new0(AIAttachmentInfo, 1);
			info->id = sqlite3_column_int64(stmt, 0);
			info->conversation_id = sqlite3_column_int64(stmt, 1);
			info->message_id = sqlite3_column_int64(stmt, 2);
			info->original_filename = g_strdup((const gchar *)sqlite3_column_text(stmt, 3));
			info->stored_path = g_strdup((const gchar *)sqlite3_column_text(stmt, 4));
			info->file_size = sqlite3_column_int64(stmt, 5);
			info->mime_type = g_strdup((const gchar *)sqlite3_column_text(stmt, 6));
			info->file_hash = g_strdup((const gchar *)sqlite3_column_text(stmt, 7));
			info->source_type = g_strdup((const gchar *)sqlite3_column_text(stmt, 8));
			info->created_at = sqlite3_column_int64(stmt, 9);
			list = g_list_append(list, info);
		}
		sqlite3_finalize(stmt);
	}
	return list;
}

GList *db_attachment_list_by_message(gint64 message_id)
{
	if (!db_handle && !db_init())
		return NULL;
	if (message_id <= 0)
		return NULL;

	/* Check if message has explicit attach_list JSON */
	GList *id_list = db_message_get_attachment_ids(message_id);
	if (id_list)
	{
		GList *list = NULL;
		for (GList *iter = id_list; iter != NULL; iter = iter->next)
		{
			gint64 att_id = *(gint64 *)iter->data;
			AIAttachmentInfo *att = db_attachment_get(att_id);
			if (att)
				list = g_list_append(list, att);
		}
		g_list_free_full(id_list, g_free);
		return list;
	}

	/* Fallback: query attachments table by message_id */
	const char *sql =
		"SELECT id, conversation_id, message_id, original_filename, stored_path, "
		"       file_size, mime_type, file_hash, source_type, created_at "
		"FROM attachments WHERE message_id = ? ORDER BY id ASC;";
	sqlite3_stmt *stmt = NULL;
	GList *list = NULL;

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		sqlite3_bind_int64(stmt, 1, message_id);
		while (sqlite3_step(stmt) == SQLITE_ROW)
		{
			AIAttachmentInfo *info = g_new0(AIAttachmentInfo, 1);
			info->id = sqlite3_column_int64(stmt, 0);
			info->conversation_id = sqlite3_column_int64(stmt, 1);
			info->message_id = sqlite3_column_int64(stmt, 2);
			info->original_filename = g_strdup((const gchar *)sqlite3_column_text(stmt, 3));
			info->stored_path = g_strdup((const gchar *)sqlite3_column_text(stmt, 4));
			info->file_size = sqlite3_column_int64(stmt, 5);
			info->mime_type = g_strdup((const gchar *)sqlite3_column_text(stmt, 6));
			info->file_hash = g_strdup((const gchar *)sqlite3_column_text(stmt, 7));
			info->source_type = g_strdup((const gchar *)sqlite3_column_text(stmt, 8));
			info->created_at = sqlite3_column_int64(stmt, 9);
			list = g_list_append(list, info);
		}
		sqlite3_finalize(stmt);
	}
	return list;
}

gboolean db_attachment_commit_to_message(gint64 id, gint64 message_id)
{
	if (!db_handle || id <= 0 || message_id <= 0)
		return FALSE;

	const char *sql = "UPDATE attachments SET message_id = ? WHERE id = ?;";
	sqlite3_stmt *stmt = NULL;
	gboolean ok = FALSE;

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		sqlite3_bind_int64(stmt, 1, message_id);
		sqlite3_bind_int64(stmt, 2, id);
		ok = (sqlite3_step(stmt) == SQLITE_DONE);
		sqlite3_finalize(stmt);
	}
	return ok;
}

gboolean db_attachment_delete(gint64 id)
{
	if (!db_handle || id <= 0)
		return FALSE;

	/* Verify not committed/used */
	AIAttachmentInfo *att = db_attachment_get(id);
	if (!att)
		return FALSE;
	if (att->message_id > 0)
	{
		db_free_attachment_info(att);
		return FALSE; /* Cannot delete used attachment */
	}
	db_free_attachment_info(att);

	const char *sql = "DELETE FROM attachments WHERE id = ?;";
	sqlite3_stmt *stmt = NULL;
	gboolean ok = FALSE;

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		sqlite3_bind_int64(stmt, 1, id);
		ok = (sqlite3_step(stmt) == SQLITE_DONE);
		sqlite3_finalize(stmt);
	}
	return ok;
}

gboolean db_attachment_is_path_shared(const gchar *stored_path, gint64 exclude_id)
{
	if (!db_handle || !stored_path)
		return FALSE;

	const char *sql = "SELECT count(*) FROM attachments WHERE stored_path = ? AND id != ?;";
	sqlite3_stmt *stmt = NULL;
	gboolean shared = FALSE;

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		sqlite3_bind_text(stmt, 1, stored_path, -1, SQLITE_STATIC);
		sqlite3_bind_int64(stmt, 2, exclude_id);
		if (sqlite3_step(stmt) == SQLITE_ROW)
		{
			shared = (sqlite3_column_int(stmt, 0) > 0);
		}
		sqlite3_finalize(stmt);
	}
	return shared;
}

void db_free_attachment_info(AIAttachmentInfo *info)
{
	if (!info)
		return;
	g_free(info->original_filename);
	g_free(info->stored_path);
	g_free(info->mime_type);
	g_free(info->file_hash);
	g_free(info->source_type);
	g_free(info);
}

void db_free_attachment_list(GList *list)
{
	g_list_free_full(list, (GDestroyNotify)db_free_attachment_info);
}

/* -------------------------------------------------------------------------- */
/* Legacy Wrappers for Messages                                               */
/* -------------------------------------------------------------------------- */

gint64 db_message_add(gint64 session_id, const gchar *role, const gchar *content, gint ai_model_id)
{
	gint r = ai_role_from_string(role);
	if (r == AI_ROLE_USER)
	{
		return db_message_add_user_request(session_id, content, ai_model_id, AI_MESSAGE_STATUS_COMPLETED);
	}
	else
	{
		return db_message_add_response(0, session_id, r, content, ai_model_id, AI_MESSAGE_STATUS_COMPLETED, 0, 0);
	}
}

GList *db_message_list_by_session(gint64 session_id)
{
	return db_message_list_by_conversation(session_id);
}

/* -------------------------------------------------------------------------- */
/* Full-Text Search (FTS5) Support                                            */
/* -------------------------------------------------------------------------- */

void ai_sidekick_search_result_free(AISidekickSearchResult *res)
{
	if (!res)
		return;
	g_free(res->conversation_title);
	g_free(res->snippet);
	g_free(res);
}

void ai_sidekick_search_results_free(GList *list)
{
	g_list_free_full(list, (GDestroyNotify)ai_sidekick_search_result_free);
}

static gboolean is_match_in_thoughts(const gchar *content, const gchar *raw_snippet)
{
	if (!content || !raw_snippet)
		return FALSE;

	if (!strstr(content, "<think>"))
		return FALSE;

	/* Find first highlight marker in snippet */
	const gchar *b_start = strstr(raw_snippet, "[[[B]]]");
	if (!b_start)
		return FALSE;

	const gchar *b_end = strstr(b_start, "[[[/B]]]");
	if (!b_end)
		return FALSE;

	/* Extract context window around [[[B]]]...[[[/B]]] from raw_snippet */
	const gchar *ctx_start = b_start;
	gint count = 0;
	while (ctx_start > raw_snippet && count < 20)
	{
		if (strncmp(ctx_start - 3, "...", 3) == 0)
			break;
		ctx_start--;
		count++;
	}

	const gchar *ctx_end = b_end + 8;
	count = 0;
	while (*ctx_end && count < 20)
	{
		if (strncmp(ctx_end, "...", 3) == 0)
			break;
		ctx_end++;
		count++;
	}

	/* Build anchor string by stripping [[[B]]] and [[[/B]]] inside [ctx_start, ctx_end) */
	GString *anchor = g_string_sized_new((gsize)(ctx_end - ctx_start));
	const gchar *p = ctx_start;
	while (p < ctx_end)
	{
		if (strncmp(p, "[[[B]]]", 7) == 0)
		{
			p += 7;
		}
		else if (strncmp(p, "[[[/B]]]", 8) == 0)
		{
			p += 8;
		}
		else
		{
			g_string_append_c(anchor, *p);
			p++;
		}
	}

	gchar *anchor_str = g_string_free(anchor, FALSE);
	gchar *term = g_strndup(b_start + 7, (gsize)(b_end - (b_start + 7)));

	/* Find position of the matched term in content */
	const gchar *match_ptr = NULL;
	if (anchor_str && *anchor_str)
	{
		const gchar *anchor_pos = strstr(content, anchor_str);
		if (anchor_pos && term && *term)
		{
			const gchar *term_in_anchor = strstr(anchor_str, term);
			if (term_in_anchor)
				match_ptr = anchor_pos + (term_in_anchor - anchor_str);
			else
				match_ptr = anchor_pos;
		}
		else
		{
			match_ptr = anchor_pos;
		}
	}
	if (!match_ptr && term && *term)
	{
		match_ptr = strstr(content, term);
	}

	gboolean in_thoughts = FALSE;
	if (match_ptr)
	{
		/* Check if match_ptr falls inside any <think>...</think> block */
		const gchar *scan = content;
		while (*scan)
		{
			const gchar *t_start = strstr(scan, "<think>");
			if (!t_start)
				break;
			const gchar *t_end = strstr(t_start + 7, "</think>");
			if (!t_end)
			{
				if (match_ptr >= t_start + 7)
				{
					in_thoughts = TRUE;
					break;
				}
				break;
			}
			if (match_ptr >= t_start + 7 && match_ptr < t_end)
			{
				in_thoughts = TRUE;
				break;
			}
			scan = t_end + 8;
		}
	}

	g_free(anchor_str);
	g_free(term);
	return in_thoughts;
}

static gchar *format_pango_snippet(const gchar *raw_snippet)
{
	if (!raw_snippet || !*raw_snippet)
		return g_strdup("");

	gchar *escaped = g_markup_escape_text(raw_snippet, -1);
	GString *out = g_string_new(NULL);
	const gchar *p = escaped;

	while (*p)
	{
		if (g_str_has_prefix(p, "&lt;think&gt;"))
		{
			p += 12;
			g_string_append_c(out, ' ');
		}
		else if (g_str_has_prefix(p, "&lt;/think&gt;"))
		{
			p += 13;
			g_string_append_c(out, ' ');
		}
		else if (g_str_has_prefix(p, "[[[B]]]"))
		{
			g_string_append(out, "<span weight=\"bold\" color=\"#3584e4\">");
			p += 7;
		}
		else if (g_str_has_prefix(p, "[[[/B]]]"))
		{
			g_string_append(out, "</span>");
			p += 8;
		}
		else
		{
			g_string_append_c(out, *p);
			p++;
		}
	}
	g_free(escaped);
	return g_string_free(out, FALSE);
}

static gchar *format_fts5_query(const gchar *user_query)
{
	if (!user_query)
		return NULL;

	gchar **tokens = g_strsplit_set(user_query, " \t\r\n", -1);
	if (!tokens)
		return NULL;

	GString *fts_query = g_string_new(NULL);
	for (gint i = 0; tokens[i] != NULL; i++)
	{
		gchar *tok = g_strstrip(tokens[i]);
		if (!*tok)
			continue;

		GString *clean_tok = g_string_new(NULL);
		for (const gchar *c = tok; *c; c++)
		{
			if (*c != '"')
				g_string_append_c(clean_tok, *c);
		}

		if (clean_tok->len > 0)
		{
			if (fts_query->len > 0)
				g_string_append(fts_query, " AND ");
			g_string_append_printf(fts_query, "\"%s\"*", clean_tok->str);
		}
		g_string_free(clean_tok, TRUE);
	}
	g_strfreev(tokens);

	if (fts_query->len == 0)
	{
		g_string_free(fts_query, TRUE);
		return NULL;
	}
	return g_string_free(fts_query, FALSE);
}

static gchar *extract_thought_process_db(const gchar *text)
{
	if (!text)
		return NULL;
	const gchar *start = strstr(text, "<think>");
	if (!start)
		return NULL;
	start += 7;
	const gchar *end = strstr(start, "</think>");
	gchar *res = NULL;
	if (end)
		res = g_strndup(start, (gsize)(end - start));
	else
		res = g_strdup(start);
	g_strstrip(res);
	if (!*res)
	{
		g_free(res);
		return NULL;
	}
	return res;
}

static gchar *strip_thought_process_db(const gchar *text)
{
	if (!text)
		return g_strdup("");
	const gchar *start = strstr(text, "<think>");
	if (!start)
		return g_strdup(text);

	GString *out = g_string_sized_new(strlen(text));
	const gchar *p = text;
	while (*p)
	{
		const gchar *t_start = strstr(p, "<think>");
		if (!t_start)
		{
			g_string_append(out, p);
			break;
		}
		if (t_start > p)
			g_string_append_len(out, p, (gssize)(t_start - p));
		const gchar *t_end = strstr(t_start + 7, "</think>");
		if (t_end)
			p = t_end + 8;
		else
			break;
	}
	gchar *res = g_string_free(out, FALSE);
	g_strstrip(res);
	return res;
}

/* Case-insensitive substring search (strcasestr() is a GNU extension, and
 * missing on Windows) */
static gboolean contains_casefold(const gchar *haystack, const gchar *needle)
{
	gchar *h = g_utf8_validate(haystack, -1, NULL) ?
		g_utf8_casefold(haystack, -1) : g_ascii_strdown(haystack, -1);
	gchar *n = g_utf8_validate(needle, -1, NULL) ?
		g_utf8_casefold(needle, -1) : g_ascii_strdown(needle, -1);
	gboolean found = strstr(h, n) != NULL;
	g_free(h);
	g_free(n);
	return found;
}

static gchar *extract_snippet_match_term(const gchar *raw_snippet)
{
	if (!raw_snippet)
		return NULL;
	const gchar *b_start = strstr(raw_snippet, "[[[B]]]");
	if (!b_start)
		return NULL;
	const gchar *b_end = strstr(b_start, "[[[/B]]]");
	if (!b_end)
		return NULL;
	return g_strndup(b_start + 7, (gsize)(b_end - (b_start + 7)));
}

static gboolean should_include_search_result(gint role, const gchar *content, const gchar *raw_snippet,
                                             guint target_flags, gboolean *out_match_in_thoughts)
{
	if (role == AI_ROLE_USER)
	{
		if (!(target_flags & AI_SEARCH_TARGET_USER))
			return FALSE;
		*out_match_in_thoughts = FALSE;
		return TRUE;
	}

	/* AI messages (Assistant or Error) */
	if (!(target_flags & (AI_SEARCH_TARGET_AI | AI_SEARCH_TARGET_THOUGHTS)))
		return FALSE;

	gboolean snippet_in_th = is_match_in_thoughts(content, raw_snippet);
	gboolean want_ai = (target_flags & AI_SEARCH_TARGET_AI) != 0;
	gboolean want_th = (target_flags & AI_SEARCH_TARGET_THOUGHTS) != 0;

	/* If user checked both AI messages and AI thoughts, include regardless of where snippet fell */
	if (want_ai && want_th)
	{
		*out_match_in_thoughts = snippet_in_th;
		return TRUE;
	}

	/* If message has no thoughts at all */
	if (!content || !strstr(content, "<think>"))
	{
		if (!want_ai)
			return FALSE;
		*out_match_in_thoughts = FALSE;
		return TRUE;
	}

	/* Check term occurrence in thoughts vs body */
	gchar *term = extract_snippet_match_term(raw_snippet);
	gchar *th = extract_thought_process_db(content);
	gchar *st = strip_thought_process_db(content);

	gboolean in_th = (th && term && contains_casefold(th, term));
	gboolean in_st = (st && term && contains_casefold(st, term));

	g_free(term);
	g_free(th);
	g_free(st);

	if (want_th && !want_ai)
	{
		if (!in_th)
			return FALSE;
		*out_match_in_thoughts = TRUE;
		return TRUE;
	}

	if (want_ai && !want_th)
	{
		if (!in_st)
			return FALSE;
		*out_match_in_thoughts = FALSE;
		return TRUE;
	}

	return FALSE;
}

GList *ai_sidekick_db_search_messages(const gchar *query, guint target_flags, gint limit)
{
	if (!db_handle && !db_init())
		return NULL;

	if (target_flags == 0)
		return NULL;

	gchar *fts_query = format_fts5_query(query);
	if (!fts_query)
		return NULL;

	if (limit <= 0)
		limit = 50;

	const char *sql =
		"SELECT f.conversation_id, f.message_id, f.role, "
		"       COALESCE(c.title, 'Untitled'), COALESCE(m.\"1st_timestamp\", c.created_at, 0), "
		"       snippet(messages_fts, 3, '[[[B]]]', '[[[/B]]]', ' ... ', 20), "
		"       m.content "
		"FROM messages_fts f "
		"JOIN conversations c ON c.id = f.conversation_id "
		"JOIN messages m ON m.id = f.message_id "
		"WHERE messages_fts MATCH ? "
		"ORDER BY f.rank "
		"LIMIT ?;";

	sqlite3_stmt *stmt = NULL;
	GList *results = NULL;

	if (sqlite3_prepare_v2(db_handle, sql, -1, &stmt, NULL) == SQLITE_OK)
	{
		sqlite3_bind_text(stmt, 1, fts_query, -1, SQLITE_TRANSIENT);
		sqlite3_bind_int(stmt, 2, limit);

		while (sqlite3_step(stmt) == SQLITE_ROW)
		{
			gint role = sqlite3_column_int(stmt, 2);
			const gchar *raw_snippet = (const gchar *)sqlite3_column_text(stmt, 5);
			const gchar *raw_content = (const gchar *)sqlite3_column_text(stmt, 6);
			gboolean match_in_th = FALSE;

			if (!should_include_search_result(role, raw_content, raw_snippet, target_flags, &match_in_th))
				continue;

			AISidekickSearchResult *res = g_new0(AISidekickSearchResult, 1);
			res->conversation_id = sqlite3_column_int64(stmt, 0);
			res->message_id = sqlite3_column_int64(stmt, 1);
			res->role = role;
			res->conversation_title = g_strdup((const gchar *)sqlite3_column_text(stmt, 3));
			res->timestamp = sqlite3_column_int64(stmt, 4);
			res->match_in_thoughts = match_in_th;
			res->snippet = format_pango_snippet(raw_snippet);

			results = g_list_append(results, res);
		}
		sqlite3_finalize(stmt);
	}
	else
	{
		g_warning("AI-Sidekick DB: FTS5 search prepare failed: %s", sqlite3_errmsg(db_handle));
	}

	g_free(fts_query);
	return results;
}

