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

/* Message role enumeration: 0-system, 1-user, 2-AI/assistant */
typedef enum {
	AI_ROLE_SYSTEM    = 0,
	AI_ROLE_USER      = 1,
	AI_ROLE_ASSISTANT = 2,
	AI_ROLE_TOOL      = 3,
	AI_ROLE_ERROR     = 4
} AiRole;

const gchar *ai_role_to_string(gint role);
gint ai_role_from_string(const gchar *role_str);

/* Message lifecycle status */
typedef enum {
	AI_MESSAGE_STATUS_QUEUED    = 1,
	AI_MESSAGE_STATUS_SENT      = 2,
	AI_MESSAGE_STATUS_RECEIVING = 3,
	AI_MESSAGE_STATUS_COMPLETED = 4,
	AI_MESSAGE_STATUS_CANCELLED = 5
} AiMessageStatus;

/* Active runtime state */
extern gint active_model_id;
extern gint64 active_conversation_id;
extern gint64 active_session_id;

typedef struct {
	gint id;
	gchar *provider;
	gchar *model_name;
	gchar *combo_name;
	gint64 created_at;
} AIModelInfo;

typedef struct {
	gint64 id;
	gint64 user_id;
	gchar *title;
	gint64 parent_conversation_id;
	gint64 branch_message_id;
	gboolean is_deleted;
	gint64 created_at;
	gint64 updated_at;
	gint last_model_id;
} AIConversationInfo;
typedef AIConversationInfo AISessionInfo;

typedef struct {
	gint64 id;
	gint64 user_id;
	gchar *title;
	gchar *first_user_message;
	guint message_count;
	gint64 parent_conversation_id;
	gint64 branch_message_id;
	gint64 created_at;
	gint64 updated_at;
	gint64 first_message_ts;
} AIConversationSummary;

typedef struct {
	gint64 id;
	gint64 conversation_id;
	gint role;        /* AiRole: 0-system, 1-user, 2-assistant, 3-tool, 4-error */
	gchar *content;
	gint ai_model_id; /* model id associated with the message (user prompt target or AI generator) */
	gint64 first_timestamp;  /* "1st_timestamp": request created time OR 1st token arrival time (epoch ms) */
	gint64 second_timestamp; /* "2nd_timestamp": time sent after queue OR last token time (epoch ms) */
	gchar *attach_list;
	gint status;     /* AiMessageStatus */
	gint64 created_at; /* compatibility: epoch seconds (first_timestamp / 1000) */
} AIMessageInfo;

typedef struct {
	gint64 id;
	gint64 conversation_id;
	gint64 message_id; /* 0 for pending/uncommitted, > 0 when committed to a message */
	gchar *original_filename;
	gchar *stored_path;
	gint64 file_size;
	gchar *mime_type;
	gchar *file_hash;
	gchar *source_type; /* "local", "url", "cloud" */
	gint64 created_at;
} AIAttachmentInfo;

/* Timestamp formatting helper (shared across GTK viewer and HTML export) */
gchar *ai_sidekick_format_message_timestamp(gint role, gint64 first_ts, gint64 second_ts);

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
gboolean db_set_model_combo_name(const gchar *provider, const gchar *model_name, const gchar *combo_name);
gchar *db_get_model_combo_name(const gchar *provider, const gchar *model_name);
gchar *db_get_model_display_name(gint model_id);
gchar *db_get_model_display_name_by_provider_and_model(const gchar *provider, const gchar *model_name);
gboolean db_model_rename_provider(const gchar *old_name, const gchar *new_name);

/* Conversations (formerly Sessions) */
gint64 db_conversation_create(const gchar *title);
gboolean db_conversation_delete(gint64 conversation_id);
gboolean db_conversation_update_title(gint64 conversation_id, const gchar *title);
AIConversationInfo *db_conversation_get(gint64 conversation_id);
GList *db_conversation_list(void);
void db_free_conversation_info(AIConversationInfo *info);
void db_free_conversation_list(GList *list);
GList *db_conversation_list_summaries(void);
void db_free_conversation_summary(AIConversationSummary *summary);
void db_free_conversation_summary_list(GList *list);
gchar *ai_sidekick_generate_title_from_text(const gchar *content, gsize max_len);
gint64 db_get_active_conversation_id(void);
void db_set_active_conversation_id(gint64 conversation_id);
gboolean db_conversation_set_last_model_id(gint64 conversation_id, gint model_id);
gint db_conversation_get_last_model_id(gint64 conversation_id);

/* Conversation Branching */
typedef struct {
	gint64 id;
	gchar *title;
	gboolean is_parent;
} AIConversationBranchTarget;

void db_free_branch_target(AIConversationBranchTarget *target);
void db_free_branch_targets(GList *targets);
GList *db_conversation_get_branch_targets(gint64 msg_id, gint64 current_conv_id);
gint db_message_get_branch_count(gint64 msg_id, gint64 current_conv_id);
gint64 db_conversation_branch(gint64 parent_id, gint64 branch_message_id, const gchar *custom_title);
gchar *db_conversation_generate_branch_title(gint64 parent_id);
gboolean db_conversation_is_branch(gint64 conversation_id);
gint64 db_conversation_get_parent(gint64 conversation_id);
gint64 db_conversation_get_branch_point(gint64 conversation_id);
gint64 db_conversation_get_latest_message_id(gint64 conversation_id);
gint64 db_message_get_turn_end_id(gint64 message_id);

/* Backward compatibility aliases for Sessions */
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
gint64 db_message_add_user_request(gint64 conversation_id, const gchar *content, gint ai_model_id, gint status);
gint64 db_message_add_response(gint64 request_id, gint64 conversation_id, gint role, const gchar *content,
                               gint ai_model_id, gint status, gint64 first_token_ts, gint64 last_token_ts);
gboolean db_message_update_status(gint64 message_id, gint status);
gboolean db_message_update_tokens(gint64 message_id, gint64 first_token_ts, gint64 last_token_ts);
gboolean db_message_mark_sent(gint64 message_id, gint64 sent_time_ms);
GList *db_message_list_by_conversation(gint64 conversation_id);
AIMessageInfo *db_message_get(gint64 message_id);
void db_free_message_info(AIMessageInfo *info);
void db_free_message_list(GList *list);
gboolean db_message_set_attach_list(gint64 message_id, const gchar *attach_list_json);
GList *db_message_get_attachment_ids(gint64 message_id);

/* Attachments */
gint64 db_attachment_add(gint64 conversation_id, const gchar *original_filename,
	const gchar *stored_path, gint64 file_size,
	const gchar *mime_type, const gchar *file_hash,
	const gchar *source_type);
AIAttachmentInfo *db_attachment_get(gint64 id);
AIAttachmentInfo *db_attachment_find_by_hash(const gchar *hash);
AIAttachmentInfo *db_attachment_find_by_hash_and_conversation(const gchar *hash, gint64 conversation_id);
GList *db_attachment_find_all_by_hash_and_conversation(const gchar *hash, gint64 conversation_id);
GList *db_attachment_list_by_conversation(gint64 conversation_id);
GList *db_attachment_list_by_message(gint64 message_id);
gboolean db_attachment_commit_to_message(gint64 id, gint64 message_id);
gboolean db_attachment_delete(gint64 id);
gboolean db_attachment_is_path_shared(const gchar *stored_path, gint64 exclude_id);
void db_free_attachment_info(AIAttachmentInfo *info);
void db_free_attachment_list(GList *list);

/* Legacy message functions */
gint64 db_message_add(gint64 session_id, const gchar *role, const gchar *content, gint ai_model_id);
GList *db_message_list_by_session(gint64 session_id);

/* Full-Text Search (FTS5) */
typedef enum {
	AI_SEARCH_TARGET_USER     = 1 << 0,
	AI_SEARCH_TARGET_AI       = 1 << 1,
	AI_SEARCH_TARGET_THOUGHTS = 1 << 2,
	AI_SEARCH_TARGET_DEFAULT  = (1 << 0) | (1 << 1),
	AI_SEARCH_TARGET_ALL      = (1 << 0) | (1 << 1) | (1 << 2)
} AISearchTargetFlags;

typedef struct {
	gint64 conversation_id;
	gint64 message_id;
	gint role;
	gchar *conversation_title;
	gint64 timestamp;
	gchar *snippet;     /* Escaped Pango markup with highlighted terms */
	gboolean match_in_thoughts;
} AISidekickSearchResult;

void ai_sidekick_search_result_free(AISidekickSearchResult *res);
void ai_sidekick_search_results_free(GList *list);
GList *ai_sidekick_db_search_messages(const gchar *query, guint target_flags, gint limit);

G_END_DECLS

#endif /* AI_SIDEKICK_DB_H */
