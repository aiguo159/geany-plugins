/*
 *      ai_sidekick_chat.c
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
#include "ai_sidekick_render.h"
#include "ai_sidekick_ai.h"
#include "ai_sidekick_chat.h"
#include <webkit2/webkit2.h>



static GtkWidget *ai_chat_panel = NULL;
static GtkWidget *chat_textview = NULL;
static GtkWidget *chat_input_textview = NULL;
static GtkWidget *chat_input_scroll = NULL;
static GString *chat_history = NULL;

typedef struct {
	guint64 id;
	gchar *user_id;
	gchar *ai_id;
	gchar *message;
	gchar *timestamp;
} QueuedRequest;

static GQueue *request_queue = NULL;
static gboolean is_ai_busy = FALSE;
static guint64 active_request_id = 0;
static GCancellable *active_cancellable = NULL;
static GString *active_stream_accumulator = NULL;
static guint64 next_seq_id = 1;

static void on_send_button_clicked(GtkButton *button, gpointer user_data);
static void dispatch_next_queued_request(void);

GtkWidget *chat_panel_get_widget(void)
{
	return ai_chat_panel;
}

void reparent_chat_panel(void)
{
	if (!ai_chat_panel || !geany_data || !geany_data->main_widgets)
		return;

	GtkWidget *parent = gtk_widget_get_parent(ai_chat_panel);
	if (parent)
		gtk_container_remove(GTK_CONTAINER(parent), ai_chat_panel);

	GtkNotebook *notebook;
	if (show_in_editor)
	{
		notebook = GTK_NOTEBOOK(geany_data->main_widgets->notebook);
		gint page_num = gtk_notebook_insert_page(notebook, ai_chat_panel, gtk_label_new(_("AI Chat")), -1);
		gtk_widget_show_all(GTK_WIDGET(notebook));
		gtk_notebook_set_current_page(notebook, page_num);
		gtk_widget_grab_focus(ai_chat_panel);
	}
	else
	{
		notebook = GTK_NOTEBOOK(geany_data->main_widgets->message_window_notebook);
		gint page_num = gtk_notebook_append_page(notebook, ai_chat_panel, gtk_label_new(_("AI Chat")));
		gtk_widget_show_all(GTK_WIDGET(notebook));
		gtk_notebook_set_current_page(notebook, page_num);
		gtk_widget_grab_focus(ai_chat_panel);
	}
}

/* Reload the chat display with current theme */
void reload_chat_display(void)
{
	if (!chat_history || !chat_textview)
	{
		DBG_STR_LOG("reload_chat_display: chat_history or chat_textview is NULL");
		return;
	}

	const gchar *body_start = strstr(chat_history->str, "</head><body>");
	if (!body_start || strstr(body_start + strlen("</head><body>"), "<article") == NULL)
	{
		DBG_STR_LOG("reload_chat_display: no articles yet, rebuilding header only");
		g_string_free(chat_history, TRUE);
		chat_history = build_html_header();
		GString *complete_html = g_string_new(chat_history->str);
		g_string_append(complete_html, "</body></html>");
		webkit_web_view_load_html(WEBKIT_WEB_VIEW(chat_textview), complete_html->str, NULL);
		g_string_free(complete_html, TRUE);
		return;
	}

	body_start += strlen("</head><body>");

	/* Save all article content */
	gchar *articles = g_strdup(body_start);
	gchar *end_pos = strstr(articles, "<script>");
	if (end_pos)
		*end_pos = '\0';
	end_pos = strstr(articles, "</body>");
	if (end_pos)
		*end_pos = '\0';

	DBG_FMT_LOG("reload_chat_display: extracted %zu bytes of article content", strlen(articles));

	/* Rebuild chat_history with new theme header */
	g_string_free(chat_history, TRUE);
	chat_history = build_html_header();

	/* Append saved articles */
	g_string_append(chat_history, articles);
	g_free(articles);

	/* Create complete HTML for display */
	GString *complete_html = g_string_new(chat_history->str);
	g_string_append(complete_html,
		"<script>"
		"  // Apply syntax highlighting\n"
		"  if (window.hljs) {\n"
		"    document.querySelectorAll('pre code:not(.hljs)').forEach(block => {\n"
		"      hljs.highlightElement(block);\n"
		"    });\n"
		"  }\n"
		"  // Typeset math\n"
		"  if (window.MathJax && MathJax.typesetPromise) {\n"
		"    MathJax.typesetPromise().catch(err => console.log('MathJax error:', err));\n"
		"  }\n"
		"  // Auto-scroll to bottom\n"
		"  window.scrollTo(0, document.body.scrollHeight);\n"
		"</script>"
		"</body></html>"
	);

	webkit_web_view_load_html(WEBKIT_WEB_VIEW(chat_textview), complete_html->str, NULL);
	g_string_free(complete_html, TRUE);
}

/* Apply a theme and reload the chat display */
void chat_apply_theme(const gchar *theme_name)
{
	if (!theme_name || !*theme_name)
		return;

	/* Handle custom theme */
	if (g_strcmp0(theme_name, "theme-custom") == 0)
	{
		if (!custom_theme_file || !validate_custom_theme(custom_theme_file))
		{
			g_warning("Custom theme not configured or invalid, reverting to %s",
			          last_system_theme ? last_system_theme : "theme-default");

			const gchar *fallback = last_system_theme ? last_system_theme : "theme-default";
			g_free(css_theme);
			css_theme = g_strdup(fallback);

			update_theme_menu_state();
			return;
		}

		if (g_strcmp0(last_system_theme, "theme-custom") == 0 || !last_system_theme)
		{
			g_free(last_system_theme);
			last_system_theme = g_strdup("theme-default");
		}
	}
	else
	{
		g_free(last_system_theme);
		last_system_theme = g_strdup(theme_name);
	}

	g_free(css_theme);
	css_theme = g_strdup(theme_name);

	save_config();
	update_theme_menu_state();
	reload_chat_display();
}

static void on_js_evaluate_finished(GObject *source_object, GAsyncResult *res, gpointer user_data)
{
	GError *error = NULL;
#if WEBKIT_CHECK_VERSION(2, 40, 0)
	JSCValue *value = webkit_web_view_evaluate_javascript_finish(WEBKIT_WEB_VIEW(source_object), res, &error);
#else
	WebKitJavascriptResult *result = webkit_web_view_run_javascript_finish(WEBKIT_WEB_VIEW(source_object), res, &error);
#endif
	if (error)
	{
		g_warning("WebKit JS execution error: %s (script: %s)", error->message, (const gchar *)user_data);
		g_error_free(error);
	}
#if WEBKIT_CHECK_VERSION(2, 40, 0)
	if (value)
		g_object_unref(value);
#else
	if (result)
		webkit_javascript_result_unref(result);
#endif
	g_free(user_data);
}

static void run_js(const gchar *format, ...) G_GNUC_PRINTF(1, 2);

static void run_js(const gchar *format, ...)
{
	if (!chat_textview)
		return;

	va_list args;
	va_start(args, format);
	gchar *script = g_strdup_vprintf(format, args);
	va_end(args);

#if WEBKIT_CHECK_VERSION(2, 40, 0)
	webkit_web_view_evaluate_javascript(WEBKIT_WEB_VIEW(chat_textview), script, -1, NULL, NULL, NULL,
	                                    on_js_evaluate_finished, g_strdup(script));
#else
	webkit_web_view_run_javascript(WEBKIT_WEB_VIEW(chat_textview), script, NULL,
	                               on_js_evaluate_finished, g_strdup(script));
#endif
	g_free(script);
}

static gchar *json_escape_string(const gchar *str)
{
	if (!str)
		return g_strdup("\"\"");
	JsonNode *node = json_node_new(JSON_NODE_VALUE);
	json_node_set_string(node, str);
	JsonGenerator *gen = json_generator_new();
	json_generator_set_root(gen, node);
	gchar *res = json_generator_to_data(gen, NULL);
	json_node_free(node);
	g_object_unref(gen);
	return res ? res : g_strdup("\"\"");
}

static gchar *format_thinking_tags(const gchar *text)
{
	if (!text)
		return g_strdup("");

	const gchar *open_tag = "<think>";
	const gchar *close_tag = "</think>";
	const gchar *start = strstr(text, open_tag);
	if (!start)
		return g_strdup(text);

	GString *out = g_string_new("");
	const gchar *cur = text;
	while ((start = strstr(cur, open_tag)) != NULL)
	{
		g_string_append_len(out, cur, start - cur);
		const gchar *end = strstr(start + 7, close_tag);
		if (end)
		{
			gchar *thought = g_strndup(start + 7, end - (start + 7));
			g_strstrip(thought);
			g_string_append_printf(out,
				"<details class=\"thinking-block\" open><summary>Thinking</summary><div class=\"thinking-content\">%s</div></details>\n\n",
				thought);
			g_free(thought);
			cur = end + 8;
		}
		else
		{
			gchar *thought = g_strdup(start + 7);
			g_string_append_printf(out,
				"<details class=\"thinking-block\" open><summary>Thinking...</summary><div class=\"thinking-content\">%s</div></details>",
				thought);
			g_free(thought);
			cur = text + strlen(text);
			break;
		}
	}
	if (*cur)
		g_string_append(out, cur);

	return g_string_free(out, FALSE);
}

static void dispatch_ai_request(guint64 req_id, const gchar *message, const gchar *timestamp);

static void dispatch_next_queued_request(void)
{
	if (is_ai_busy || !request_queue || g_queue_is_empty(request_queue))
		return;

	QueuedRequest *next_req = (QueuedRequest *)g_queue_pop_head(request_queue);
	if (!next_req)
		return;

	run_js("chatApp.updateQueuedToActive('%s');", next_req->user_id);
	dispatch_ai_request(next_req->id, next_req->message, next_req->timestamp);

	g_free(next_req->user_id);
	g_free(next_req->ai_id);
	g_free(next_req->message);
	g_free(next_req->timestamp);
	g_free(next_req);
}

static void on_chat_stream_chunk(const gchar *chunk, gboolean is_done, gboolean is_error, gboolean is_aborted, gpointer user_data)
{
	guint64 req_id = GPOINTER_TO_SIZE(user_data);
	gchar ai_id[32];
	g_snprintf(ai_id, sizeof(ai_id), "a_%" G_GUINT64_FORMAT, req_id);

	if (chunk && !is_error)
	{
		if (!active_stream_accumulator)
			active_stream_accumulator = g_string_new("");
		g_string_append(active_stream_accumulator, chunk);

		gchar *processed = format_thinking_tags(active_stream_accumulator->str);
		gchar *html = markdown_to_html(processed);
		g_free(processed);

		gchar *json_html = json_escape_string(html);
		g_free(html);

		run_js("chatApp.updateAiContent('%s', %s);", ai_id, json_html);
		g_free(json_html);
	}

	if (is_done)
	{
		gchar *final_text = (active_stream_accumulator && active_stream_accumulator->len > 0)
		                    ? g_strdup(active_stream_accumulator->str)
		                    : g_strdup("(No response received)");
		gchar *processed = format_thinking_tags(final_text);
		gchar *full_html = markdown_to_html(processed);
		g_free(processed);

		gchar *json_full = json_escape_string(full_html);
		run_js("chatApp.finalizeAiMessage('%s', %s);", ai_id, json_full);
		g_free(json_full);

		if (chat_history)
		{
			GDateTime *now = g_date_time_new_now_local();
			gchar *timestamp = g_date_time_format(now, "%I:%M %p");
			g_date_time_unref(now);

			gchar *article_chunk = g_strdup_printf(
				"<article data-role='ai'>"
				"  <header>"
				"    <strong>AI Assistant</strong>"
				"    <small>%s</small>"
				"  </header>"
				"  <div class='message-content'>%s</div>"
				"</article>",
				timestamp,
				full_html
			);
			g_string_append(chat_history, article_chunk);
			g_free(article_chunk);
			g_free(timestamp);
		}
		g_free(full_html);

		db_message_add(active_session_id, "assistant", final_text, active_model_id);
		g_free(final_text);

		if (active_stream_accumulator)
		{
			g_string_free(active_stream_accumulator, TRUE);
			active_stream_accumulator = NULL;
		}

		g_clear_object(&active_cancellable);
		is_ai_busy = FALSE;

		dispatch_next_queued_request();
	}
	else if (is_error)
	{
		if (is_aborted)
		{
			run_js("chatApp.abortAiMessage('%s');", ai_id);
			if (active_stream_accumulator && active_stream_accumulator->len > 0)
			{
				gchar *aborted_text = g_strdup_printf("%s\n\n[Aborted]", active_stream_accumulator->str);
				db_message_add(active_session_id, "assistant", aborted_text, active_model_id);
				if (chat_history)
				{
					gchar *aborted_html = markdown_to_html(aborted_text);
					gchar *article_chunk = g_strdup_printf(
						"<article data-role='ai'>"
						"  <header>"
						"    <div><strong>AI Assistant</strong><span class='aborted-badge'>Aborted</span></div>"
						"  </header>"
						"  <div class='message-content'>%s</div>"
						"</article>",
						aborted_html
					);
					g_string_append(chat_history, article_chunk);
					g_free(article_chunk);
					g_free(aborted_html);
				}
				g_free(aborted_text);
			}
		}
		else
		{
			const gchar *err_msg = chunk ? chunk : "An error occurred while generating response.";
			gchar *err_html = g_strdup_printf("<p class='error' style='color:#e53935;'>%s</p>", err_msg);
			gchar *json_err = json_escape_string(err_html);
			run_js("chatApp.finalizeAiMessage('%s', %s);", ai_id, json_err);
			g_free(json_err);

			if (chat_history)
			{
				gchar *article_chunk = g_strdup_printf(
					"<article data-role='error'>"
					"  <header><strong>Error</strong></header>"
					"  <div class='message-content'>%s</div>"
					"</article>",
					err_html
				);
				g_string_append(chat_history, article_chunk);
				g_free(article_chunk);
			}
			g_free(err_html);

			db_message_add(active_session_id, "error", err_msg, active_model_id);
		}

		if (active_stream_accumulator)
		{
			g_string_free(active_stream_accumulator, TRUE);
			active_stream_accumulator = NULL;
		}

		g_clear_object(&active_cancellable);
		is_ai_busy = FALSE;

		dispatch_next_queued_request();
	}
}

static void dispatch_ai_request(guint64 req_id, const gchar *message, const gchar *timestamp)
{
	is_ai_busy = TRUE;
	active_request_id = req_id;

	gchar ai_id[32];
	g_snprintf(ai_id, sizeof(ai_id), "a_%" G_GUINT64_FORMAT, req_id);

	run_js("chatApp.appendAiPlaceholder('%s', '%s');", ai_id, timestamp);

	active_cancellable = g_cancellable_new();
	if (active_stream_accumulator)
	{
		g_string_free(active_stream_accumulator, TRUE);
		active_stream_accumulator = NULL;
	}

	ai_send_prompt_stream(message, active_cancellable, on_chat_stream_chunk, GSIZE_TO_POINTER(req_id));
}

void chat_panel_send_message(const gchar *message)
{
	if (!message || !*message)
		return;

	guint64 req_id = next_seq_id++;
	gchar user_id[32], ai_id[32];
	g_snprintf(user_id, sizeof(user_id), "u_%" G_GUINT64_FORMAT, req_id);
	g_snprintf(ai_id, sizeof(ai_id), "a_%" G_GUINT64_FORMAT, req_id);

	GDateTime *now = g_date_time_new_now_local();
	gchar *timestamp = g_date_time_format(now, "%I:%M %p");
	g_date_time_unref(now);

	gchar *user_html = markdown_to_html(message);
	gchar *json_user_html = json_escape_string(user_html);

	if (chat_history)
	{
		gchar *article_chunk = g_strdup_printf(
			"<article data-role='user'>"
			"  <header>"
			"    <strong>You</strong>"
			"    <small>%s</small>"
			"  </header>"
			"  <div class='message-content'>%s</div>"
			"</article>",
			timestamp,
			user_html
		);
		g_string_append(chat_history, article_chunk);
		g_free(article_chunk);
	}
	g_free(user_html);

	db_message_add(active_session_id, "user", message, active_model_id);

	if (!is_ai_busy && (!request_queue || g_queue_is_empty(request_queue)))
	{
		run_js("chatApp.appendUserMessage('%s', %s, false, '%s');", user_id, json_user_html, timestamp);
		g_free(json_user_html);

		dispatch_ai_request(req_id, message, timestamp);
	}
	else
	{
		if (!request_queue)
			request_queue = g_queue_new();

		QueuedRequest *req = g_new0(QueuedRequest, 1);
		req->id = req_id;
		req->user_id = g_strdup(user_id);
		req->ai_id = g_strdup(ai_id);
		req->message = g_strdup(message);
		req->timestamp = g_strdup(timestamp);
		g_queue_push_tail(request_queue, req);

		run_js("chatApp.appendUserMessage('%s', %s, true, '%s');", user_id, json_user_html, timestamp);
		g_free(json_user_html);
	}

	g_free(timestamp);
}

void chat_panel_append_message(const gchar *text, const gchar *tag_name)
{
	if (!chat_history || !chat_textview)
	{
		DBG_STR_LOG("chat_history or chat_textview is NULL, cannot append text");
		return;
	}

	GDateTime *now = g_date_time_new_now_local();
	gchar *timestamp = g_date_time_format(now, "%I:%M %p");
	g_date_time_unref(now);

	gchar *markdown_html = markdown_to_html(text);
	gchar *json_html = json_escape_string(markdown_html);

	guint64 req_id = next_seq_id++;
	gchar id_str[32];
	g_snprintf(id_str, sizeof(id_str), "msg_%" G_GUINT64_FORMAT, req_id);

	if (g_strcmp0(tag_name, "ai-message") == 0)
	{
		db_message_add(active_session_id, "assistant", text, active_model_id);
		run_js("chatApp.appendAiPlaceholder('%s', '%s'); chatApp.finalizeAiMessage('%s', %s);",
		       id_str, timestamp, id_str, json_html);
	}
	else if (g_strcmp0(tag_name, "error-message") == 0)
	{
		db_message_add(active_session_id, "error", text, active_model_id);
		gchar *err_html = g_strdup_printf("<p class='error' style='color:#e53935;'>%s</p>", text ? text : "");
		gchar *json_err = json_escape_string(err_html);
		run_js("chatApp.appendAiPlaceholder('%s', '%s'); chatApp.finalizeAiMessage('%s', %s);",
		       id_str, timestamp, id_str, json_err);
		g_free(json_err);
		g_free(err_html);
	}
	else
	{
		db_message_add(active_session_id, "user", text, active_model_id);
		run_js("chatApp.appendUserMessage('%s', %s, false, '%s');", id_str, json_html, timestamp);
	}

	const gchar *role = (g_strcmp0(tag_name, "ai-message") == 0) ? "ai" :
	                    (g_strcmp0(tag_name, "error-message") == 0) ? "error" : "user";
	const gchar *name = (g_strcmp0(tag_name, "ai-message") == 0) ? "AI Assistant" :
	                    (g_strcmp0(tag_name, "error-message") == 0) ? "Error" : "You";

	gchar *html_chunk = g_strdup_printf(
		"<article data-role='%s'>"
		"  <header>"
		"    <strong>%s</strong>"
		"    <small>%s</small>"
		"  </header>"
		"  <div class='message-content'>%s</div>"
		"</article>",
		role,
		name,
		timestamp,
		markdown_html
	);
	g_string_append(chat_history, html_chunk);
	g_free(html_chunk);
	g_free(json_html);
	g_free(markdown_html);
	g_free(timestamp);
}

static void on_script_message_received(WebKitUserContentManager *manager,
                                       WebKitJavascriptResult *result,
                                       gpointer user_data)
{
	(void)manager;
	(void)user_data;

	JSCValue *val = webkit_javascript_result_get_js_value(result);
	if (!val)
		return;

	gchar *json_str = jsc_value_to_string(val);
	if (!json_str)
		return;

	DBG_FMT_LOG("Script message received: %s", json_str);

	JsonParser *parser = json_parser_new();
	if (json_parser_load_from_data(parser, json_str, -1, NULL))
	{
		JsonNode *root = json_parser_get_root(parser);
		if (root && JSON_NODE_HOLDS_OBJECT(root))
		{
			JsonObject *obj = json_node_get_object(root);
			const gchar *action = json_object_has_member(obj, "action") ? json_object_get_string_member(obj, "action") : NULL;
			const gchar *id_str = json_object_has_member(obj, "id") ? json_object_get_string_member(obj, "id") : NULL;

			if (g_strcmp0(action, "stop") == 0)
			{
				if (is_ai_busy && active_cancellable)
				{
					g_cancellable_cancel(active_cancellable);
				}
			}
			else if (g_strcmp0(action, "cancel") == 0 && id_str && request_queue)
			{
				GList *iter = request_queue->head;
				while (iter)
				{
					QueuedRequest *req = (QueuedRequest *)iter->data;
					if (g_strcmp0(req->user_id, id_str) == 0)
					{
						g_queue_delete_link(request_queue, iter);
						run_js("chatApp.cancelQueuedMessage('%s');", id_str);
						g_free(req->user_id);
						g_free(req->ai_id);
						g_free(req->message);
						g_free(req->timestamp);
						g_free(req);
						break;
					}
					iter = iter->next;
				}
			}
		}
	}
	g_object_unref(parser);
	g_free(json_str);
}

static void update_chat_input_height(GtkTextBuffer *buffer, gpointer user_data)
{
	(void)buffer;
	(void)user_data;
	if (!chat_input_textview || !chat_input_scroll)
		return;

	GtkTextBuffer *buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(chat_input_textview));
	GtkTextIter end_iter;
	gtk_text_buffer_get_end_iter(buf, &end_iter);

	gint y = 0, height = 0;
	gtk_text_view_get_line_yrange(GTK_TEXT_VIEW(chat_input_textview), &end_iter, &y, &height);

	gint total_h = y + height + 14;
	if (total_h < 36)
		total_h = 36;
	if (total_h > 120)
		total_h = 120;

	gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(chat_input_scroll), total_h);
}

static gboolean on_chat_input_key_press(GtkWidget *widget, GdkEventKey *event, gpointer user_data)
{
	(void)widget;
	(void)user_data;

	if (event->keyval == GDK_KEY_Return || event->keyval == GDK_KEY_KP_Enter)
	{
		guint state = event->state & (GDK_SHIFT_MASK | GDK_CONTROL_MASK | GDK_MOD1_MASK);
		if (state & (GDK_SHIFT_MASK | GDK_CONTROL_MASK))
		{
			/* Shift+Return or Ctrl+Return: insert newline */
			return FALSE;
		}
		else
		{
			/* Plain Return: send message */
			on_send_button_clicked(NULL, NULL);
			return TRUE;
		}
	}
	return FALSE;
}

static void on_send_button_clicked(GtkButton *button, gpointer user_data)
{
	(void)button;
	(void)user_data;

	if (!chat_input_textview)
		return;

	GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(chat_input_textview));
	GtkTextIter start, end;
	gtk_text_buffer_get_start_iter(buffer, &start);
	gtk_text_buffer_get_end_iter(buffer, &end);

	gchar *raw_text = gtk_text_buffer_get_text(buffer, &start, &end, FALSE);
	gchar *message = g_strdup(raw_text ? raw_text : "");
	g_free(raw_text);

	g_strstrip(message);
	if (message && *message)
	{
		gtk_text_buffer_set_text(buffer, "", 0);
		update_chat_input_height(buffer, NULL);
		chat_panel_send_message(message);
	}
	g_free(message);
}

GtkWidget *chat_panel_create(void)
{
	GtkWidget *chat_vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	GtkWidget *chat_scroll = gtk_scrolled_window_new(NULL, NULL);
	chat_textview = webkit_web_view_new();

	WebKitSettings *settings = webkit_web_view_get_settings(WEBKIT_WEB_VIEW(chat_textview));
	webkit_settings_set_enable_javascript(settings, TRUE);
	webkit_settings_set_enable_javascript_markup(settings, TRUE);

	WebKitUserContentManager *manager = webkit_web_view_get_user_content_manager(WEBKIT_WEB_VIEW(chat_textview));
	g_signal_connect(manager, "script-message-received::aiSidekick", G_CALLBACK(on_script_message_received), NULL);
	webkit_user_content_manager_register_script_message_handler(manager, "aiSidekick");

	gtk_container_add(GTK_CONTAINER(chat_scroll), chat_textview);

	GtkWidget *input_hbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
	gtk_container_set_border_width(GTK_CONTAINER(input_hbox), 4);

	chat_input_scroll = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(chat_input_scroll),
	                               GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(chat_input_scroll), GTK_SHADOW_IN);
	gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(chat_input_scroll), 36);

	chat_input_textview = gtk_text_view_new();
	gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(chat_input_textview), GTK_WRAP_WORD_CHAR);
	gtk_text_view_set_left_margin(GTK_TEXT_VIEW(chat_input_textview), 6);
	gtk_text_view_set_right_margin(GTK_TEXT_VIEW(chat_input_textview), 6);
	gtk_text_view_set_top_margin(GTK_TEXT_VIEW(chat_input_textview), 6);
	gtk_text_view_set_bottom_margin(GTK_TEXT_VIEW(chat_input_textview), 6);

	GtkTextBuffer *buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(chat_input_textview));
	g_signal_connect(buf, "changed", G_CALLBACK(update_chat_input_height), NULL);
	g_signal_connect(chat_input_textview, "key-press-event", G_CALLBACK(on_chat_input_key_press), NULL);

	gtk_container_add(GTK_CONTAINER(chat_input_scroll), chat_input_textview);

	GtkWidget *send_button = gtk_button_new();
	GtkWidget *send_icon = gtk_image_new_from_icon_name("mail-send-symbolic", GTK_ICON_SIZE_BUTTON);
	gtk_button_set_image(GTK_BUTTON(send_button), send_icon);
	gtk_widget_set_tooltip_text(send_button, _("Send"));
	gtk_widget_set_valign(send_button, GTK_ALIGN_END);

	gtk_box_pack_start(GTK_BOX(input_hbox), chat_input_scroll, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(input_hbox), send_button, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(chat_vbox), chat_scroll, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(chat_vbox), input_hbox, FALSE, FALSE, 0);
	gtk_widget_show_all(chat_vbox);
	ai_chat_panel = chat_vbox;

	g_signal_connect(send_button, "clicked", G_CALLBACK(on_send_button_clicked), NULL);

	chat_history = build_html_header();
	GString *initial_html = g_string_new(chat_history->str);
	g_string_append(initial_html, "</body></html>");
	webkit_web_view_load_html(WEBKIT_WEB_VIEW(chat_textview), initial_html->str, NULL);
	g_string_free(initial_html, TRUE);

	return ai_chat_panel;
}

void chat_panel_cleanup(void)
{
	DBG_STR_LOG("chat_panel_cleanup: destroying chat widgets and history");
	if (active_cancellable)
	{
		g_cancellable_cancel(active_cancellable);
		g_clear_object(&active_cancellable);
	}

	if (active_stream_accumulator)
	{
		g_string_free(active_stream_accumulator, TRUE);
		active_stream_accumulator = NULL;
	}

	if (request_queue)
	{
		while (!g_queue_is_empty(request_queue))
		{
			QueuedRequest *req = (QueuedRequest *)g_queue_pop_head(request_queue);
			if (req)
			{
				g_free(req->user_id);
				g_free(req->ai_id);
				g_free(req->message);
				g_free(req->timestamp);
				g_free(req);
			}
		}
		g_queue_free(request_queue);
		request_queue = NULL;
	}

	is_ai_busy = FALSE;

	if (ai_chat_panel)
	{
		gtk_widget_destroy(ai_chat_panel);
		ai_chat_panel = NULL;
		chat_textview = NULL;
		chat_input_textview = NULL;
		chat_input_scroll = NULL;
	}

	if (chat_history)
	{
		g_string_free(chat_history, TRUE);
		chat_history = NULL;
	}
}


