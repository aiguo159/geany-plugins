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

typedef struct {
	AiResponseCallback callback;
	gpointer user_data;
} AiRequestContext;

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

	if (g_strcmp0(provider, "Google Gemini") == 0)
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
	else if (g_strcmp0(provider, "Claude") == 0)
	{
		if (json_object_has_member(obj, "content"))
		{
			JsonArray *contents = json_object_get_array_member(obj, "content");
			for (guint i = 0; i < json_array_get_length(contents); i++)
			{
				JsonObject *item = json_array_get_object_element(contents, i);
				const gchar *type = json_object_has_member(item, "type") ? json_object_get_string_member(item, "type") : "";
				if (g_strcmp0(type, "text") == 0 && json_object_has_member(item, "text"))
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

void ai_send_prompt(const gchar *message, AiResponseCallback callback, gpointer user_data)
{
	SoupMessage *msg = NULL;
	gchar *url = NULL;
	const gchar *host = openai_compatible_host;
	const gchar *key = api_key;
	const gchar *model = selected_model;
	const gchar *provider = ai_provider;

	if (!provider || !*provider)
	{
		if (callback)
			callback("Please select an AI provider in Preferences first.", TRUE, user_data);
		return;
	}

	if (!model || !*model)
	{
		if (callback)
			callback("Please select a model in AI-Sidekick Preferences first.", TRUE, user_data);
		return;
	}

	if (g_strcmp0(provider, "Google Gemini") == 0)
	{
		url = g_strdup_printf("https://generativelanguage.googleapis.com/v1beta/models/%s:generateContent?key=%s", model, key ? key : "");
		msg = soup_message_new("POST", url);

		JsonBuilder *builder = json_builder_new();
		json_builder_begin_object(builder);
		json_builder_set_member_name(builder, "contents");
		json_builder_begin_array(builder);
		json_builder_begin_object(builder);
		json_builder_set_member_name(builder, "parts");
		json_builder_begin_array(builder);
		json_builder_begin_object(builder);
		json_builder_set_member_name(builder, "text");
		json_builder_add_string_value(builder, message);
		json_builder_end_object(builder);
		json_builder_end_array(builder);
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
	else if (g_strcmp0(provider, "OpenAI") == 0)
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
		json_builder_set_member_name(builder, "messages");
		json_builder_begin_array(builder);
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
	else if (g_strcmp0(provider, "Claude") == 0)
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
		json_builder_add_int_value(builder, 4096);
		json_builder_set_member_name(builder, "messages");
		json_builder_begin_array(builder);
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
	else if (g_strcmp0(provider, "Kimi") == 0)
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
		json_builder_set_member_name(builder, "messages");
		json_builder_begin_array(builder);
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
	else if (g_strcmp0(provider, "OpenAI-compatible") == 0)
	{
		const gchar *h = (host && *host) ? host : "localhost:11434";
		if (g_str_has_prefix(h, "http://") || g_str_has_prefix(h, "https://"))
			url = g_strdup_printf("%s/v1/chat/completions", h);
		else
			url = g_strdup_printf("http://%s/v1/chat/completions", h);

		msg = soup_message_new("POST", url);
		gchar *auth_header = g_strdup_printf("Bearer %s", key ? key : "");
		soup_message_headers_append(soup_message_get_request_headers(msg), "Authorization", auth_header);
		g_free(auth_header);

		JsonBuilder *builder = json_builder_new();
		json_builder_begin_object(builder);
		json_builder_set_member_name(builder, "model");
		json_builder_add_string_value(builder, model);
		json_builder_set_member_name(builder, "messages");
		json_builder_begin_array(builder);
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
	else
	{
		if (callback)
			callback("Unsupported AI provider.", TRUE, user_data);
		return;
	}

	if (url && msg)
	{
		DBG_FMT_LOG("sending request to AI server: %s", url);
		AiRequestContext *ctx = g_new0(AiRequestContext, 1);
		ctx->callback = callback;
		ctx->user_data = user_data;
		soup_session_send_and_read_async(soup_session, msg, G_PRIORITY_DEFAULT, NULL, on_ai_response_received, ctx);
		g_free(url);
	}
}

static void on_chat_ai_response(const gchar *response_text, gboolean is_error, gpointer user_data)
{
	(void)user_data;
	if (is_error)
		chat_panel_append_message(response_text, "error-message");
	else
		chat_panel_append_message(response_text, "ai-message");
}

void send_to_ai(const gchar *message)
{
	ai_send_prompt(message, on_chat_ai_response, NULL);
}
