/*
 *      ai_sidekick_ai.c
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
#include "ai_sidekick_pref.h"
#include "ai_sidekick_ai.h"
#include "ai_sidekick_chat.h"
#include "ai_sidekick_db.h"
#include "ai_sidekick_attachment.h"

typedef struct {
	AiResponseCallback callback;
	gpointer user_data;
} AiRequestContext;

static gchar *get_effective_message_content(AIMessageInfo *m)
{
	if (!m || !m->content)
		return NULL;
	if (m->role == AI_ROLE_USER && m->attach_list && *m->attach_list)
	{
		/* The message's attach_list as given, the sender may have removed
		 * attachments that are sent with a later message */
		gchar *formatted_att = ai_sidekick_attachment_format_for_attach_list(m->attach_list);
		if (formatted_att)
		{
			gchar *full = g_strdup_printf("%s%s", m->content, formatted_att);
			g_free(formatted_att);
			return full;
		}
	}
	return g_strdup(m->content);
}

/* The message of the "error" member of a provider response, which may be an
 * object with a "message" or a string; NULL if there is none */
static gchar *json_error_message(JsonObject *obj)
{
	JsonNode *err_node = json_object_get_member(obj, "error");

	if (!err_node)
		return NULL;
	if (JSON_NODE_HOLDS_OBJECT(err_node))
	{
		JsonObject *err_obj = json_node_get_object(err_node);
		JsonNode *msg_node = json_object_get_member(err_obj, "message");
		if (msg_node && JSON_NODE_HOLDS_VALUE(msg_node) && json_node_get_value_type(msg_node) == G_TYPE_STRING)
			return g_strdup(json_node_get_string(msg_node));
		return NULL;
	}
	if (JSON_NODE_HOLDS_VALUE(err_node) && json_node_get_value_type(err_node) == G_TYPE_STRING)
		return g_strdup(json_node_get_string(err_node));
	return NULL;
}

/* The user and assistant turns of 'history' alternating, as Claude and
 * Gemini require: starting with a user turn and ending with an assistant
 * turn (the prompt follows).  Of consecutive turns of the same role (a
 * request that failed leaves its user turn without answer) the latest one
 * is kept, the one the following answer belongs to.  Returns a new list of
 * the messages of 'history'. */
static GList *alternating_turns(GList *history)
{
	GList *turns = NULL;	/* reversed */

	for (GList *iter = history; iter != NULL; iter = iter->next)
	{
		AIMessageInfo *m = (AIMessageInfo *)iter->data;
		if (!m || !m->content || !*m->content)
			continue;
		if (m->role != AI_ROLE_USER && m->role != AI_ROLE_ASSISTANT)
			continue;
		if (!turns && m->role != AI_ROLE_USER)
			continue;
		if (turns && ((AIMessageInfo *)turns->data)->role == m->role)
			turns = g_list_delete_link(turns, turns);
		turns = g_list_prepend(turns, m);
	}
	if (turns && ((AIMessageInfo *)turns->data)->role == AI_ROLE_USER)
		turns = g_list_delete_link(turns, turns);
	return g_list_reverse(turns);
}

/* Send each attachment once, with the latest of the messages 'sent' (the
 * messages that go into the request) that has it: a selected attachment
 * stays selected and so is in many user messages.  Changes the attach_list
 * of the messages, which are the caller's copies. */
static void keep_latest_attachments(GList *sent)
{
	GHashTable *claimed = g_hash_table_new(g_direct_hash, g_direct_equal);
	/* Latest first; 'sent' may be the tail of a longer list (the history
	 * window), whose earlier messages are not sent */
	GList *latest_first = g_list_reverse(g_list_copy(sent));

	for (GList *it = latest_first; it != NULL; it = it->next)
	{
		AIMessageInfo *m = (AIMessageInfo *)it->data;
		if (!m || !m->attach_list || !*m->attach_list)
			continue;

		GList *ids = ai_sidekick_attachment_parse_ids(m->attach_list);
		GString *kept = g_string_new("[");
		for (GList *id = ids; id != NULL; id = id->next)
		{
			if (g_hash_table_contains(claimed, id->data))
				continue;
			g_hash_table_add(claimed, id->data);
			g_string_append_printf(kept, "%s%d", kept->len > 1 ? "," : "", GPOINTER_TO_INT(id->data));
		}
		g_string_append_c(kept, ']');
		g_list_free(ids);

		g_free(m->attach_list);
		if (kept->len > 2)
			m->attach_list = g_string_free(kept, FALSE);
		else
		{
			g_string_free(kept, TRUE);
			m->attach_list = NULL;
		}
	}
	g_list_free(latest_first);
	g_hash_table_destroy(claimed);
}

static void on_ai_response_received(GObject *session, GAsyncResult *result, gpointer user_data)
{
	AiRequestContext *ctx = (AiRequestContext *)user_data;

	/* Don't process if plugin is being cleaned up */
	if (plugin_is_cleaning_up)
	{
		DBG_STR_LOG("on_ai_response_received: skipping (cleanup in progress)");
		g_free(ctx);
		return;
	}

	GError *err = NULL;
	GBytes *bytes = soup_session_send_and_read_finish(SOUP_SESSION(session), result, &err);

	DBG_FMT_LOG("got: bytes=%p, err=%p", bytes, err);

	if (err)
	{
		if (!plugin_is_cleaning_up && ctx && ctx->callback)
		{
			if (g_error_matches(err, G_IO_ERROR, G_IO_ERROR_TIMED_OUT) ||
			    (err->message && g_strstr_len(err->message, -1, "timed out")))
			{
				gchar *msg = g_strdup_printf("AI response timed out (exceeded %u seconds). "
				                             "You can increase or disable the timeout in AI-Sidekick Preferences.",
				                             socket_timeout);
				ctx->callback(msg, TRUE, ctx->user_data);
				g_free(msg);
			}
			else
			{
				ctx->callback(err->message, TRUE, ctx->user_data);
			}
		}
		g_clear_error(&err);
		g_free(ctx);
		return;
	}

	if (!bytes)
	{
		if (ctx && ctx->callback)
			ctx->callback("No response received from AI server", TRUE, ctx->user_data);
		g_free(ctx);
		return;
	}

	JsonParser *parser = json_parser_new();
	json_parser_load_from_data(parser, g_bytes_get_data(bytes, NULL), g_bytes_get_size(bytes), &err);
	if (err)
	{
		if (ctx && ctx->callback)
			ctx->callback("Error parsing JSON response", TRUE, ctx->user_data);
		g_clear_error(&err);
		g_object_unref(parser);
		g_bytes_unref(bytes);
		g_free(ctx);
		return;
	}

	JsonNode *root = json_parser_get_root(parser);
	JsonObject *obj = json_node_get_object(root);
	const gchar *provider = ai_provider;
	const gchar *type = ai_sidekick_get_provider_type(provider);
	gchar *ai_message = NULL;

	/* Check for provider error response */
	if (json_object_has_member(obj, "error"))
	{
		JsonNode *err_node = json_object_get_member(obj, "error");
		if (JSON_NODE_HOLDS_OBJECT(err_node))
		{
			JsonObject *err_obj = json_node_get_object(err_node);
			if (json_object_has_member(err_obj, "message"))
				ai_message = g_strdup(json_object_get_string_member(err_obj, "message"));
		}
		else if (JSON_NODE_HOLDS_VALUE(err_node))
		{
			ai_message = g_strdup(json_node_get_string(err_node));
		}

		if (ctx && ctx->callback)
		{
			if (ai_message)
				ctx->callback(ai_message, TRUE, ctx->user_data);
			else
				ctx->callback("An error was returned by the AI provider", TRUE, ctx->user_data);
		}
		g_free(ai_message);
		g_object_unref(parser);
		g_bytes_unref(bytes);
		g_free(ctx);
		return;
	}

	if (g_strcmp0(type, "Google Gemini") == 0)
	{
		if (json_object_has_member(obj, "candidates"))
		{
			JsonArray *candidates = json_object_get_array_member(obj, "candidates");
			if (json_array_get_length(candidates) > 0)
			{
				JsonObject *candidate = json_array_get_object_element(candidates, 0);
				if (json_object_has_member(candidate, "content"))
				{
					JsonObject *content = json_object_get_object_member(candidate, "content");
					if (json_object_has_member(content, "parts"))
					{
						JsonArray *parts = json_object_get_array_member(content, "parts");
						if (json_array_get_length(parts) > 0)
						{
							JsonObject *part = json_array_get_object_element(parts, 0);
							if (json_object_has_member(part, "text"))
								ai_message = g_strdup(json_object_get_string_member(part, "text"));
						}
					}
				}
			}
		}
	}
	else if (g_strcmp0(type, "Claude") == 0)
	{
		if (json_object_has_member(obj, "content"))
		{
			JsonArray *contents = json_object_get_array_member(obj, "content");
			for (guint i = 0; i < json_array_get_length(contents); i++)
			{
				JsonObject *item = json_array_get_object_element(contents, i);
				const gchar *item_type = json_object_has_member(item, "type") ? json_object_get_string_member(item, "type") : "";
				if (g_strcmp0(item_type, "text") == 0 && json_object_has_member(item, "text"))
				{
					const gchar *text = json_object_get_string_member(item, "text");
					if (ai_message == NULL)
						ai_message = g_strdup(text);
					else
					{
						gchar *tmp = g_strconcat(ai_message, text, NULL);
						g_free(ai_message);
						ai_message = tmp;
					}
				}
			}
		}
	}
	else /* OpenAI, Kimi, OpenAI-compatible */
	{
		if (json_object_has_member(obj, "choices"))
		{
			JsonArray *choices = json_object_get_array_member(obj, "choices");
			if (json_array_get_length(choices) > 0)
			{
				JsonObject *choice = json_array_get_object_element(choices, 0);
				if (json_object_has_member(choice, "message"))
				{
					JsonObject *message = json_object_get_object_member(choice, "message");
					if (json_object_has_member(message, "content"))
						ai_message = g_strdup(json_object_get_string_member(message, "content"));
				}
			}
		}
	}

	if (ctx && ctx->callback)
	{
		if (ai_message)
		{
			DBG_FMT_LOG("ai-response: %s", ai_message);
			ctx->callback(ai_message, FALSE, ctx->user_data);
		}
		else
		{
			ctx->callback("Received empty response from AI model", TRUE, ctx->user_data);
		}
	}

	g_free(ai_message);
	g_object_unref(parser);
	g_bytes_unref(bytes);
	g_free(ctx);
}

const gchar *openai_token_param_name(const gchar *model_name)
{
	if (!model_name)
		return "max_tokens";

	gchar *lower = g_ascii_strdown(model_name, -1);
	gboolean use_comp = (g_str_has_prefix(lower, "o1") ||
	                     g_str_has_prefix(lower, "o3") ||
	                     g_str_has_prefix(lower, "o4") ||
	                     g_str_has_prefix(lower, "gpt-5") ||
	                     strstr(lower, "luna") != NULL ||
	                     strstr(lower, "reason") != NULL);
	g_free(lower);

	return use_comp ? "max_completion_tokens" : "max_tokens";
}

static SoupMessage *build_ai_message(const gchar *provider, const gchar *model, const gchar *key,
                                     const gchar *host, const gchar *message, GList *history, gboolean stream,
                                     gchar **out_url)
{
	SoupMessage *msg = NULL;
	gchar *url = NULL;

	if (!provider || !*provider || !model || !*model)
		return NULL;

	/* Get the last up to 10 messages from history */
	GList *recent_history = NULL;
	guint history_len = g_list_length(history);
	if (history_len > 10)
		recent_history = g_list_nth(history, history_len - 10);
	else
		recent_history = history;

	const gchar *type = ai_sidekick_get_provider_type(provider);
	const gchar *eff_host = (host && *host) ? host : ai_sidekick_get_provider_host(provider);

	if (g_strcmp0(type, "Google Gemini") == 0)
	{
		/* The key goes in a header, not in the URL, which is logged */
		if (stream)
			url = g_strdup_printf("https://generativelanguage.googleapis.com/v1beta/models/%s:streamGenerateContent?alt=sse",
			                      model);
		else
			url = g_strdup_printf("https://generativelanguage.googleapis.com/v1beta/models/%s:generateContent",
			                      model);

		msg = soup_message_new("POST", url);
		if (msg)
			soup_message_headers_append(soup_message_get_request_headers(msg), "x-goog-api-key", key ? key : "");

		JsonBuilder *builder = json_builder_new();
		json_builder_begin_object(builder);
		json_builder_set_member_name(builder, "contents");
		json_builder_begin_array(builder);

		GList *turns = alternating_turns(recent_history);
		keep_latest_attachments(turns);
		for (GList *iter = turns; iter != NULL; iter = iter->next)
		{
			AIMessageInfo *m = (AIMessageInfo *)iter->data;
			const gchar *role_str = (m->role == AI_ROLE_ASSISTANT) ? "model" : "user";

			gchar *eff_content = get_effective_message_content(m);
			json_builder_begin_object(builder);
			json_builder_set_member_name(builder, "role");
			json_builder_add_string_value(builder, role_str);
			json_builder_set_member_name(builder, "parts");
			json_builder_begin_array(builder);
			json_builder_begin_object(builder);
			json_builder_set_member_name(builder, "text");
			json_builder_add_string_value(builder, eff_content ? eff_content : m->content);
			json_builder_end_object(builder);
			json_builder_end_array(builder);
			json_builder_end_object(builder);
			g_free(eff_content);

		}
		g_list_free(turns);

		/* Append current user prompt */
		json_builder_begin_object(builder);
		json_builder_set_member_name(builder, "role");
		json_builder_add_string_value(builder, "user");
		json_builder_set_member_name(builder, "parts");
		json_builder_begin_array(builder);
		json_builder_begin_object(builder);
		json_builder_set_member_name(builder, "text");
		json_builder_add_string_value(builder, message);
		json_builder_end_object(builder);
		json_builder_end_array(builder);
		json_builder_end_object(builder);

		json_builder_end_array(builder);
		if (max_tokens > 0)
		{
			json_builder_set_member_name(builder, "generationConfig");
			json_builder_begin_object(builder);
			json_builder_set_member_name(builder, "maxOutputTokens");
			json_builder_add_int_value(builder, max_tokens);
			json_builder_end_object(builder);
		}
		json_builder_end_object(builder);

		JsonGenerator *gen = json_generator_new();
		json_generator_set_root(gen, json_builder_get_root(builder));
		gsize len = 0;
		gchar *json_payload = json_generator_to_data(gen, &len);
		soup_message_set_request_body_from_bytes(msg, "application/json", g_bytes_new_take(json_payload, len));
		g_object_unref(gen);
		g_object_unref(builder);
	}
	else if (g_strcmp0(type, "OpenAI") == 0)
	{
		url = g_strdup("https://api.openai.com/v1/chat/completions");
		msg = soup_message_new("POST", url);
		gchar *auth_header = g_strdup_printf("Bearer %s", key ? key : "");
		soup_message_headers_append(soup_message_get_request_headers(msg), "Authorization", auth_header);
		g_free(auth_header);

		JsonBuilder *builder = json_builder_new();
		json_builder_begin_object(builder);
		json_builder_set_member_name(builder, "model");
		json_builder_add_string_value(builder, model);
		if (max_tokens > 0)
		{
			json_builder_set_member_name(builder, openai_token_param_name(model));
			json_builder_add_int_value(builder, max_tokens);
		}
		if (stream)
		{
			json_builder_set_member_name(builder, "stream");
			json_builder_add_boolean_value(builder, TRUE);
		}
		json_builder_set_member_name(builder, "messages");
		json_builder_begin_array(builder);

		keep_latest_attachments(recent_history);
		for (GList *iter = recent_history; iter != NULL; iter = iter->next)
		{
			AIMessageInfo *m = (AIMessageInfo *)iter->data;
			if (!m || !m->content || !*m->content)
				continue;
			if (m->role != AI_ROLE_USER && m->role != AI_ROLE_ASSISTANT && m->role != AI_ROLE_SYSTEM)
				continue;

			gchar *eff_content = get_effective_message_content(m);
			json_builder_begin_object(builder);
			json_builder_set_member_name(builder, "role");
			json_builder_add_string_value(builder, (m->role == AI_ROLE_ASSISTANT) ? "assistant" : ((m->role == AI_ROLE_SYSTEM) ? "system" : "user"));
			json_builder_set_member_name(builder, "content");
			json_builder_add_string_value(builder, eff_content ? eff_content : m->content);
			json_builder_end_object(builder);
			g_free(eff_content);
		}

		json_builder_begin_object(builder);
		json_builder_set_member_name(builder, "role");
		json_builder_add_string_value(builder, "user");
		json_builder_set_member_name(builder, "content");
		json_builder_add_string_value(builder, message);
		json_builder_end_object(builder);
		json_builder_end_array(builder);
		json_builder_end_object(builder);

		JsonGenerator *gen = json_generator_new();
		json_generator_set_root(gen, json_builder_get_root(builder));
		gsize len = 0;
		gchar *json_payload = json_generator_to_data(gen, &len);
		soup_message_set_request_body_from_bytes(msg, "application/json", g_bytes_new_take(json_payload, len));
		g_object_unref(gen);
		g_object_unref(builder);
	}
	else if (g_strcmp0(type, "Claude") == 0)
	{
		url = g_strdup("https://api.anthropic.com/v1/messages");
		msg = soup_message_new("POST", url);
		soup_message_headers_append(soup_message_get_request_headers(msg), "x-api-key", key ? key : "");
		soup_message_headers_append(soup_message_get_request_headers(msg), "anthropic-version", "2023-06-01");

		JsonBuilder *builder = json_builder_new();
		json_builder_begin_object(builder);
		json_builder_set_member_name(builder, "model");
		json_builder_add_string_value(builder, model);
		json_builder_set_member_name(builder, "max_tokens");
		json_builder_add_int_value(builder, max_tokens > 0 ? max_tokens : 4096);
		if (stream)
		{
			json_builder_set_member_name(builder, "stream");
			json_builder_add_boolean_value(builder, TRUE);
		}
		json_builder_set_member_name(builder, "messages");
		json_builder_begin_array(builder);

		GList *turns = alternating_turns(recent_history);
		keep_latest_attachments(turns);
		for (GList *iter = turns; iter != NULL; iter = iter->next)
		{
			AIMessageInfo *m = (AIMessageInfo *)iter->data;
			const gchar *role_str = (m->role == AI_ROLE_ASSISTANT) ? "assistant" : "user";

			gchar *eff_content = get_effective_message_content(m);
			json_builder_begin_object(builder);
			json_builder_set_member_name(builder, "role");
			json_builder_add_string_value(builder, role_str);
			json_builder_set_member_name(builder, "content");
			json_builder_add_string_value(builder, eff_content ? eff_content : m->content);
			json_builder_end_object(builder);
			g_free(eff_content);

		}
		g_list_free(turns);

		json_builder_begin_object(builder);
		json_builder_set_member_name(builder, "role");
		json_builder_add_string_value(builder, "user");
		json_builder_set_member_name(builder, "content");
		json_builder_add_string_value(builder, message);
		json_builder_end_object(builder);
		json_builder_end_array(builder);
		json_builder_end_object(builder);

		JsonGenerator *gen = json_generator_new();
		json_generator_set_root(gen, json_builder_get_root(builder));
		gsize len = 0;
		gchar *json_payload = json_generator_to_data(gen, &len);
		soup_message_set_request_body_from_bytes(msg, "application/json", g_bytes_new_take(json_payload, len));
		g_object_unref(gen);
		g_object_unref(builder);
	}
	else if (g_strcmp0(type, "Kimi") == 0)
	{
		url = g_strdup("https://api.moonshot.cn/v1/chat/completions");
		msg = soup_message_new("POST", url);
		gchar *auth_header = g_strdup_printf("Bearer %s", key ? key : "");
		soup_message_headers_append(soup_message_get_request_headers(msg), "Authorization", auth_header);
		g_free(auth_header);

		JsonBuilder *builder = json_builder_new();
		json_builder_begin_object(builder);
		json_builder_set_member_name(builder, "model");
		json_builder_add_string_value(builder, model);
		if (max_tokens > 0)
		{
			json_builder_set_member_name(builder, "max_tokens");
			json_builder_add_int_value(builder, max_tokens);
		}
		if (stream)
		{
			json_builder_set_member_name(builder, "stream");
			json_builder_add_boolean_value(builder, TRUE);
		}
		json_builder_set_member_name(builder, "messages");
		json_builder_begin_array(builder);

		keep_latest_attachments(recent_history);
		for (GList *iter = recent_history; iter != NULL; iter = iter->next)
		{
			AIMessageInfo *m = (AIMessageInfo *)iter->data;
			if (!m || !m->content || !*m->content)
				continue;
			if (m->role != AI_ROLE_USER && m->role != AI_ROLE_ASSISTANT && m->role != AI_ROLE_SYSTEM)
				continue;

			gchar *eff_content = get_effective_message_content(m);
			json_builder_begin_object(builder);
			json_builder_set_member_name(builder, "role");
			json_builder_add_string_value(builder, (m->role == AI_ROLE_ASSISTANT) ? "assistant" : ((m->role == AI_ROLE_SYSTEM) ? "system" : "user"));
			json_builder_set_member_name(builder, "content");
			json_builder_add_string_value(builder, eff_content ? eff_content : m->content);
			json_builder_end_object(builder);
			g_free(eff_content);
		}

		json_builder_begin_object(builder);
		json_builder_set_member_name(builder, "role");
		json_builder_add_string_value(builder, "user");
		json_builder_set_member_name(builder, "content");
		json_builder_add_string_value(builder, message);
		json_builder_end_object(builder);
		json_builder_end_array(builder);
		json_builder_end_object(builder);

		JsonGenerator *gen = json_generator_new();
		json_generator_set_root(gen, json_builder_get_root(builder));
		gsize len = 0;
		gchar *json_payload = json_generator_to_data(gen, &len);
		soup_message_set_request_body_from_bytes(msg, "application/json", g_bytes_new_take(json_payload, len));
		g_object_unref(gen);
		g_object_unref(builder);
	}
	else if (g_strcmp0(type, "OpenAI-compatible") == 0)
	{
		const gchar *h = (eff_host && *eff_host) ? eff_host : "localhost:11434";
		if (g_str_has_prefix(h, "http://") || g_str_has_prefix(h, "https://"))
			url = g_strdup_printf("%s/v1/chat/completions", h);
		else
			url = g_strdup_printf("http://%s/v1/chat/completions", h);

		msg = soup_message_new("POST", url);
		if (key && *key)
		{
			gchar *auth_header = g_strdup_printf("Bearer %s", key);
			soup_message_headers_append(soup_message_get_request_headers(msg), "Authorization", auth_header);
			g_free(auth_header);
		}

		JsonBuilder *builder = json_builder_new();
		json_builder_begin_object(builder);
		json_builder_set_member_name(builder, "model");
		json_builder_add_string_value(builder, model);
		if (max_tokens > 0)
		{
			json_builder_set_member_name(builder, openai_token_param_name(model));
			json_builder_add_int_value(builder, max_tokens);
		}
		if (stream)
		{
			json_builder_set_member_name(builder, "stream");
			json_builder_add_boolean_value(builder, TRUE);
		}
		json_builder_set_member_name(builder, "messages");
		json_builder_begin_array(builder);

		keep_latest_attachments(recent_history);
		for (GList *iter = recent_history; iter != NULL; iter = iter->next)
		{
			AIMessageInfo *m = (AIMessageInfo *)iter->data;
			if (!m || !m->content || !*m->content)
				continue;
			if (m->role != AI_ROLE_USER && m->role != AI_ROLE_ASSISTANT && m->role != AI_ROLE_SYSTEM)
				continue;

			gchar *eff_content = get_effective_message_content(m);
			json_builder_begin_object(builder);
			json_builder_set_member_name(builder, "role");
			json_builder_add_string_value(builder, (m->role == AI_ROLE_ASSISTANT) ? "assistant" : ((m->role == AI_ROLE_SYSTEM) ? "system" : "user"));
			json_builder_set_member_name(builder, "content");
			json_builder_add_string_value(builder, eff_content ? eff_content : m->content);
			json_builder_end_object(builder);
			g_free(eff_content);
		}

		json_builder_begin_object(builder);
		json_builder_set_member_name(builder, "role");
		json_builder_add_string_value(builder, "user");
		json_builder_set_member_name(builder, "content");
		json_builder_add_string_value(builder, message);
		json_builder_end_object(builder);
		json_builder_end_array(builder);
		json_builder_end_object(builder);

		JsonGenerator *gen = json_generator_new();
		json_generator_set_root(gen, json_builder_get_root(builder));
		gsize len = 0;
		gchar *json_payload = json_generator_to_data(gen, &len);
		soup_message_set_request_body_from_bytes(msg, "application/json", g_bytes_new_take(json_payload, len));
		g_object_unref(gen);
		g_object_unref(builder);
	}

	*out_url = url;
	return msg;
}

static gchar *parse_token_from_sse_json(const gchar *provider_type, const gchar *json_str,
                                        gboolean *in_reasoning_io, gboolean *is_error_out)
{
	if (is_error_out)
		*is_error_out = FALSE;

	if (!json_str || !*json_str)
		return NULL;

	JsonParser *parser = json_parser_new();
	if (!json_parser_load_from_data(parser, json_str, -1, NULL))
	{
		g_object_unref(parser);
		return NULL;
	}

	JsonNode *root = json_parser_get_root(parser);
	if (!root || !JSON_NODE_HOLDS_OBJECT(root))
	{
		g_object_unref(parser);
		return NULL;
	}

	JsonObject *obj = json_node_get_object(root);
	gchar *result = NULL;

	/* Detect error object in JSON */
	if (json_object_has_member(obj, "error"))
	{
		if (is_error_out)
			*is_error_out = TRUE;
		result = json_error_message(obj);
		if (!result)
			result = g_strdup("AI provider returned an error.");
		g_object_unref(parser);
		return result;
	}

	/* Already a type (resolved when sending): not looked up as a provider
	 * name, which may be that of another type */
	const gchar *type = provider_type;

	if (g_strcmp0(type, "Google Gemini") == 0)
	{
		if (json_object_has_member(obj, "candidates"))
		{
			JsonArray *cands = json_object_get_array_member(obj, "candidates");
			if (json_array_get_length(cands) > 0)
			{
				JsonObject *cand = json_array_get_object_element(cands, 0);
				if (json_object_has_member(cand, "content"))
				{
					JsonObject *content = json_object_get_object_member(cand, "content");
					if (json_object_has_member(content, "parts"))
					{
						JsonArray *parts = json_object_get_array_member(content, "parts");
						GString *accum = NULL;
						for (guint i = 0; i < json_array_get_length(parts); i++)
						{
							JsonObject *part = json_array_get_object_element(parts, i);
							if (json_object_has_member(part, "text"))
							{
								const gchar *t = json_object_get_string_member(part, "text");
								if (t)
								{
									if (!accum)
										accum = g_string_new(t);
									else
										g_string_append(accum, t);
								}
							}
						}
						if (accum)
							result = g_string_free(accum, FALSE);
					}
				}
			}
		}
	}
	else if (g_strcmp0(type, "Claude") == 0)
	{
		if (json_object_has_member(obj, "delta"))
		{
			JsonObject *delta = json_object_get_object_member(obj, "delta");
			const gchar *delta_type = json_object_has_member(delta, "type") ? json_object_get_string_member(delta, "type") : "";
			if (g_strcmp0(delta_type, "text_delta") == 0 && json_object_has_member(delta, "text"))
			{
				const gchar *text = json_object_get_string_member(delta, "text");
				if (in_reasoning_io && *in_reasoning_io)
				{
					*in_reasoning_io = FALSE;
					result = g_strdup_printf("</think>%s", text ? text : "");
				}
				else
				{
					result = g_strdup(text);
				}
			}
			else if (g_strcmp0(delta_type, "thinking_delta") == 0 && json_object_has_member(delta, "thinking"))
			{
				const gchar *thinking = json_object_get_string_member(delta, "thinking");
				if (in_reasoning_io && !*in_reasoning_io)
				{
					*in_reasoning_io = TRUE;
					result = g_strdup_printf("<think>%s", thinking ? thinking : "");
				}
				else
				{
					result = g_strdup(thinking);
				}
			}
		}
	}
	else /* OpenAI, Kimi, OpenAI-compatible */
	{
		if (json_object_has_member(obj, "choices"))
		{
			JsonArray *choices = json_object_get_array_member(obj, "choices");
			if (json_array_get_length(choices) > 0)
			{
				JsonObject *choice = json_array_get_object_element(choices, 0);
				if (json_object_has_member(choice, "delta"))
				{
					JsonObject *delta = json_object_get_object_member(choice, "delta");
					const gchar *rc = NULL;
					if (json_object_has_member(delta, "reasoning_content"))
						rc = json_object_get_string_member(delta, "reasoning_content");
					else if (json_object_has_member(delta, "reasoning"))
						rc = json_object_get_string_member(delta, "reasoning");

					if (rc && *rc)
					{
						if (in_reasoning_io && !*in_reasoning_io)
						{
							*in_reasoning_io = TRUE;
							result = g_strdup_printf("<think>%s", rc);
						}
						else
						{
							result = g_strdup(rc);
						}
					}
					else if (json_object_has_member(delta, "content"))
					{
						const gchar *cnt = json_object_get_string_member(delta, "content");
						if (cnt)
						{
							if (in_reasoning_io && *in_reasoning_io)
							{
								*in_reasoning_io = FALSE;
								result = g_strdup_printf("</think>%s", cnt);
							}
							else
							{
								result = g_strdup(cnt);
							}
						}
					}
				}
			}
		}
	}

	g_object_unref(parser);
	return result;
}

typedef struct {
	AiStreamCallback callback;
	gpointer user_data;
	GCancellable *cancellable;
	GDataInputStream *data_stream;
	SoupMessage *msg;
	gchar *provider;	/* the provider's type, resolved when sending: the
				 * provider may be renamed or deleted meanwhile */
	gboolean in_reasoning;
	guint http_status;
	GString *error_accumulator;
	gsize total_bytes;
} StreamContext;

static void free_stream_ctx(StreamContext *ctx)
{
	if (!ctx) return;
	if (ctx->data_stream)
	{
		g_object_unref(ctx->data_stream);
		ctx->data_stream = NULL;
	}
	if (ctx->msg)
	{
		g_object_unref(ctx->msg);
		ctx->msg = NULL;
	}
	if (ctx->error_accumulator)
	{
		g_string_free(ctx->error_accumulator, TRUE);
		ctx->error_accumulator = NULL;
	}
	g_free(ctx->provider);
	g_free(ctx);
}

static void on_stream_line_ready(GObject *stream, GAsyncResult *result, gpointer user_data);

static void on_stream_send_ready(GObject *session, GAsyncResult *result, gpointer user_data)
{
	StreamContext *ctx = (StreamContext *)user_data;
	if (plugin_is_cleaning_up)
	{
		free_stream_ctx(ctx);
		return;
	}

	GError *err = NULL;
	GInputStream *stream = soup_session_send_finish(SOUP_SESSION(session), result, &err);
	if (err)
	{
		gboolean is_abort = g_error_matches(err, G_IO_ERROR, G_IO_ERROR_CANCELLED);
		if (ctx->callback)
		{
			if (is_abort)
				ctx->callback(NULL, FALSE, TRUE, TRUE, ctx->user_data);
			else if (g_error_matches(err, G_IO_ERROR, G_IO_ERROR_TIMED_OUT) ||
			         (err->message && g_strstr_len(err->message, -1, "timed out")))
			{
				gchar *msg = g_strdup_printf("AI response timed out (exceeded %u seconds). "
				                             "You can increase or disable the timeout in AI-Sidekick Preferences.",
				                             socket_timeout);
				ctx->callback(msg, FALSE, TRUE, FALSE, ctx->user_data);
				g_free(msg);
			}
			else
			{
				ctx->callback(err->message, FALSE, TRUE, FALSE, ctx->user_data);
			}
		}
		g_clear_error(&err);
		free_stream_ctx(ctx);
		return;
	}

	guint status = soup_message_get_status(ctx->msg);
	if (status >= 400)
	{
		ctx->http_status = status;
		ctx->error_accumulator = g_string_new("");
	}

	ctx->data_stream = g_data_input_stream_new(stream);
	g_data_input_stream_set_newline_type(ctx->data_stream, G_DATA_STREAM_NEWLINE_TYPE_ANY);
	g_object_unref(stream);

	g_data_input_stream_read_line_async(ctx->data_stream, G_PRIORITY_DEFAULT,
	                                    ctx->cancellable, on_stream_line_ready, ctx);
}

static void on_stream_line_ready(GObject *stream, GAsyncResult *result, gpointer user_data)
{
	StreamContext *ctx = (StreamContext *)user_data;
	if (plugin_is_cleaning_up)
	{
		free_stream_ctx(ctx);
		return;
	}

	gsize length = 0;
	GError *err = NULL;
	gchar *line = g_data_input_stream_read_line_finish_utf8(G_DATA_INPUT_STREAM(stream), result, &length, &err);
	if (err)
	{
		gboolean is_abort = g_error_matches(err, G_IO_ERROR, G_IO_ERROR_CANCELLED);
		if (ctx->callback)
		{
			if (is_abort)
				ctx->callback(NULL, FALSE, TRUE, TRUE, ctx->user_data);
			else if (g_error_matches(err, G_IO_ERROR, G_IO_ERROR_TIMED_OUT) ||
			         (err->message && g_strstr_len(err->message, -1, "timed out")))
			{
				gchar *msg = g_strdup_printf("AI response timed out (exceeded %u seconds). "
				                             "You can increase or disable the timeout in AI-Sidekick Preferences.",
				                             socket_timeout);
				ctx->callback(msg, FALSE, TRUE, FALSE, ctx->user_data);
				g_free(msg);
			}
			else
			{
				ctx->callback(err->message, FALSE, TRUE, FALSE, ctx->user_data);
			}
		}
		g_clear_error(&err);
		free_stream_ctx(ctx);
		return;
	}

	if (ctx->http_status >= 400)
	{
		if (line)
		{
			g_string_append(ctx->error_accumulator, line);
			g_string_append_c(ctx->error_accumulator, '\n');
			g_free(line);
			g_data_input_stream_read_line_async(ctx->data_stream, G_PRIORITY_DEFAULT,
			                                    ctx->cancellable, on_stream_line_ready, ctx);
			return;
		}
		else
		{
			/* EOF on error stream: parse JSON error */
			gchar *err_detail = NULL;
			if (ctx->error_accumulator && ctx->error_accumulator->len > 0)
			{
				JsonParser *parser = json_parser_new();
				if (json_parser_load_from_data(parser, ctx->error_accumulator->str, -1, NULL))
				{
					JsonNode *root = json_parser_get_root(parser);
					if (root && JSON_NODE_HOLDS_OBJECT(root))
					{
						JsonObject *obj = json_node_get_object(root);
						if (json_object_has_member(obj, "error"))
						{
							err_detail = json_error_message(obj);
						}
						else if (json_object_has_member(obj, "message"))
						{
							err_detail = g_strdup(json_object_get_string_member(obj, "message"));
						}
					}
				}
				g_object_unref(parser);
			}

			const gchar *reason = soup_message_get_reason_phrase(ctx->msg);
			gchar *final_err = NULL;
			if (err_detail)
			{
				final_err = g_strdup_printf("HTTP %u (%s): %s", ctx->http_status,
				                            reason ? reason : "Error", err_detail);
				g_free(err_detail);
			}
			else
			{
				final_err = g_strdup_printf("HTTP %u (%s)", ctx->http_status,
				                            reason ? reason : "Error");
			}

			if (ctx->callback)
				ctx->callback(final_err, FALSE, TRUE, FALSE, ctx->user_data);
			g_free(final_err);
			free_stream_ctx(ctx);
			return;
		}
	}

	if (!line)
	{
		/* End of stream (EOF) */
		if (ctx->in_reasoning)
		{
			ctx->in_reasoning = FALSE;
			if (ctx->callback)
				ctx->callback("</think>", FALSE, FALSE, FALSE, ctx->user_data);
		}
		if (ctx->callback)
			ctx->callback(NULL, TRUE, FALSE, FALSE, ctx->user_data);
		free_stream_ctx(ctx);
		return;
	}

	const gchar *p = line;
	while (*p == ' ' || *p == '\t') p++;

	if (g_str_has_prefix(p, "data:"))
	{
		const gchar *data = p + 5;
		while (*data == ' ') data++;

		if (g_strcmp0(data, "[DONE]") == 0)
		{
			g_free(line);
			if (ctx->in_reasoning)
			{
				ctx->in_reasoning = FALSE;
				if (ctx->callback)
					ctx->callback("</think>", FALSE, FALSE, FALSE, ctx->user_data);
			}
			if (ctx->callback)
				ctx->callback(NULL, TRUE, FALSE, FALSE, ctx->user_data);
			free_stream_ctx(ctx);
			return;
		}

		gboolean is_err = FALSE;
		gchar *token = parse_token_from_sse_json(ctx->provider, data, &ctx->in_reasoning, &is_err);
		if (token)
		{
			ctx->total_bytes += strlen(token);
			if (ctx->callback)
				ctx->callback(token, FALSE, is_err, FALSE, ctx->user_data);
			g_free(token);
			if (is_err)
			{
				g_free(line);
				free_stream_ctx(ctx);
				return;
			}

			if (max_response_kb > 0 && ctx->total_bytes >= ((gsize)max_response_kb * 1024))
			{
				g_free(line);
				if (ctx->in_reasoning)
				{
					ctx->in_reasoning = FALSE;
					if (ctx->callback)
						ctx->callback("</think>", FALSE, FALSE, FALSE, ctx->user_data);
				}
				if (ctx->callback)
					ctx->callback("\n\n[Max response length reached]", FALSE, FALSE, FALSE, ctx->user_data);
				if (ctx->callback)
					ctx->callback(NULL, TRUE, FALSE, FALSE, ctx->user_data);
				free_stream_ctx(ctx);
				return;
			}
		}
	}
	else if (g_str_has_prefix(p, "{") && strstr(p, "\"error\""))
	{
		gchar *err_msg = NULL;
		JsonParser *parser = json_parser_new();
		if (json_parser_load_from_data(parser, p, -1, NULL))
		{
			JsonNode *root = json_parser_get_root(parser);
			if (root && JSON_NODE_HOLDS_OBJECT(root))
			{
				JsonObject *obj = json_node_get_object(root);
				if (json_object_has_member(obj, "error"))
				{
					err_msg = json_error_message(obj);
				}
			}
		}
		g_object_unref(parser);
		if (ctx->callback)
			ctx->callback(err_msg ? err_msg : "AI provider returned an error", FALSE, TRUE, FALSE, ctx->user_data);
		g_free(err_msg);
		g_free(line);
		free_stream_ctx(ctx);
		return;
	}

	g_free(line);

	g_data_input_stream_read_line_async(ctx->data_stream, G_PRIORITY_DEFAULT,
	                                    ctx->cancellable, on_stream_line_ready, ctx);
}

void ai_send_prompt_stream_with_model(const gchar *model_name, const gchar *message, GList *history, GCancellable *cancellable, AiStreamCallback callback, gpointer user_data)
{
	ai_send_prompt_stream_for_provider(NULL, model_name, message, history, cancellable, callback, user_data);
}

void ai_send_prompt_stream_for_provider(const gchar *provider_name, const gchar *model_name, const gchar *message,
                                        GList *history, GCancellable *cancellable, AiStreamCallback callback, gpointer user_data)
{
	const gchar *provider = (provider_name && *provider_name) ? provider_name : ai_provider;
	const gchar *effective_model = (model_name && *model_name) ? model_name : selected_model;
	AIProviderConfig *prov_cfg = ai_provider_find_by_name(provider);

	/* The key and host are the provider's own: never those of the current
	 * provider for another one (e.g. a request queued before switching) */
	if (!prov_cfg && g_strcmp0(provider, ai_provider) != 0)
	{
		if (callback)
			callback("The AI provider of this request no longer exists.", FALSE, TRUE, FALSE, user_data);
		return;
	}
	const gchar *key = prov_cfg ? (prov_cfg->api_key ? prov_cfg->api_key : "") : api_key;
	const gchar *host = prov_cfg ? (prov_cfg->host ? prov_cfg->host : "") : openai_compatible_host;

	gchar *url = NULL;
	SoupMessage *msg = build_ai_message(provider, effective_model, key, host, message, history, TRUE, &url);
	if (!msg || !url || !soup_session)
	{
		if (callback)
			callback(!soup_session ? "Network session is not initialized." : "Please configure AI provider and model in Preferences first.", FALSE, TRUE, FALSE, user_data);
		if (msg)
			g_object_unref(msg);
		g_free(url);
		return;
	}

	StreamContext *ctx = g_new0(StreamContext, 1);
	ctx->callback = callback;
	ctx->user_data = user_data;
	ctx->cancellable = cancellable;
	{
		const gchar *type = ai_sidekick_get_provider_type(provider);
		ctx->provider = g_strdup(type ? type : provider);
	}
	ctx->msg = g_object_ref(msg);

	DBG_FMT_LOG("Streaming request to AI server: %s (model: %s)", url, effective_model ? effective_model : "(null)");
	soup_session_send_async(soup_session, msg, G_PRIORITY_DEFAULT, cancellable, on_stream_send_ready, ctx);
	g_object_unref(msg);	/* ctx->msg and the session hold references */
	g_free(url);
}

void ai_send_prompt_stream_with_history(const gchar *message, GList *history, GCancellable *cancellable, AiStreamCallback callback, gpointer user_data)
{
	ai_send_prompt_stream_with_model(NULL, message, history, cancellable, callback, user_data);
}

void ai_send_prompt_stream(const gchar *message, GCancellable *cancellable, AiStreamCallback callback, gpointer user_data)
{
	ai_send_prompt_stream_with_history(message, NULL, cancellable, callback, user_data);
}

void ai_send_prompt_with_model(const gchar *model_name, const gchar *message, AiResponseCallback callback, gpointer user_data)
{
	const gchar *effective_model = (model_name && *model_name) ? model_name : selected_model;
	gchar *url = NULL;
	SoupMessage *msg = build_ai_message(ai_provider, effective_model, api_key, openai_compatible_host, message, NULL, FALSE, &url);
	if (!msg || !url || !soup_session)
	{
		if (callback)
			callback(!soup_session ? "Network session is not initialized." : "Please configure AI provider and model in Preferences first.", TRUE, user_data);
		if (msg)
			g_object_unref(msg);
		g_free(url);
		return;
	}

	AiRequestContext *ctx = g_new0(AiRequestContext, 1);
	ctx->callback = callback;
	ctx->user_data = user_data;
	DBG_FMT_LOG("Sending non-streaming request to AI server: %s (model: %s)", url, effective_model ? effective_model : "(null)");
	soup_session_send_and_read_async(soup_session, msg, G_PRIORITY_DEFAULT, NULL, on_ai_response_received, ctx);
	g_object_unref(msg);	/* the session holds a reference while sending */
	g_free(url);
}

void ai_send_prompt(const gchar *message, AiResponseCallback callback, gpointer user_data)
{
	ai_send_prompt_with_model(NULL, message, callback, user_data);
}

void send_to_ai(const gchar *message)
{
	chat_panel_send_message(message);
}

