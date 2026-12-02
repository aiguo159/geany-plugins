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
#include "ai_sidekick_viewer.h"
#include "ai_sidekick_viewer_gtk.h"
#include "ai_sidekick_export.h"
#include "ai_sidekick_db.h"
#include "ai_sidekick_history.h"
#include "ai_sidekick_attachment.h"
#include <string.h>

static GtkWidget *ai_chat_panel = NULL;
static GtkWidget *root_container = NULL;
static GtkWidget *chat_vbox = NULL;
static GtkWidget *current_paned = NULL;
static AIHistoryPanel *history_panel = NULL;
static GtkWidget *chat_textview = NULL;
static GtkWidget *chat_input_textview = NULL;
static GtkWidget *chat_input_scroll = NULL;
static GtkWidget *hide_thoughts_chk = NULL;
static GString *chat_history = NULL;
static AiSidekickViewer *current_viewer = NULL;

static gchar *chat_active_model = NULL;
static GtkWidget *chat_model_button = NULL;
static GtkWidget *chat_model_label = NULL;
static GtkWidget *chat_model_dropdown_icon = NULL;
static GtkWidget *chat_char_count_label = NULL;
static gboolean insert_text_in_progress = FALSE;
static gchar *active_req_model = NULL;
static gint active_req_model_id = 0;

static GHashTable *chat_selected_attachment_ids = NULL;
static GtkWidget *chat_btn_add_file = NULL;
static GtkWidget *chat_btn_attachments = NULL;
static GtkWidget *chat_btn_attachments_badge = NULL;
static GtkWidget *attachments_panel = NULL;
static GtkWidget *attachments_dialog_list_box = NULL;
extern SoupSession *soup_session;

static void chat_panel_apply_pin_mode(AIHistoryPinMode mode);
static void on_history_conversation_selected(gint64 conversation_id, gpointer user_data);
static void on_history_message_selected(gint64 conversation_id, gint64 message_id, gboolean uncollapse_thoughts, gpointer user_data);
static void on_history_new_conversation(gpointer user_data);
static void on_history_pin_mode_changed(AIHistoryPinMode mode, gpointer user_data);
static void on_history_close_clicked(gpointer user_data);
static void on_history_button_clicked(GtkButton *btn, gpointer user_data);
static void on_paned_position_changed(GObject *gobject, GParamSpec *pspec, gpointer user_data);

typedef struct {
	guint64 id;
	gint64 conversation_id;
	gint64 db_msg_id;
	gchar *user_id;
	gchar *ai_id;
	gchar *message;
	gchar *timestamp;
	gchar *provider;	/* the provider when the request was made */
	gchar *model;
	gint model_id;
	gint64 created_ts;
} QueuedRequest;

static void queued_request_free(QueuedRequest *req)
{
	if (!req)
		return;
	g_free(req->user_id);
	g_free(req->ai_id);
	g_free(req->message);
	g_free(req->timestamp);
	g_free(req->provider);
	g_free(req->model);
	g_free(req);
}

static GQueue *request_queue = NULL;
static gboolean is_ai_busy = FALSE;
static guint64 active_request_id = 0;
static gint64 active_req_conv_id = 0;
static gint64 active_db_msg_id = 0;
static gint64 active_first_token_ts = 0;
static GCancellable *active_cancellable = NULL;
static GString *active_stream_accumulator = NULL;
static guint64 next_seq_id = 1;

static void on_send_button_clicked(GtkButton *button, gpointer user_data);
static void dispatch_next_queued_request(void);
static void dispatch_ai_request(guint64 req_id, gint64 conv_id, gint64 db_msg_id,
                                const gchar *message, const gchar *timestamp,
                                const gchar *provider, const gchar *model_to_use, gint model_id);
static void chat_panel_load_active_conversation(void);
static void update_chat_model_button(void);
static void update_chat_input_height(GtkTextBuffer *buffer, gpointer user_data);
static void update_chat_input_char_count(GtkTextBuffer *buffer);
static void on_chat_model_button_clicked(GtkButton *btn, gpointer user_data);
static GtkWidget *create_icon_button(const gchar *icon_name, const gchar *fallback_text, const gchar *tooltip);
static GtkWidget *create_attachments_button(void);
static void update_chat_attachments_tooltip(void);
static void refresh_attachments_dialog_if_open(void);
static void on_add_file_clicked(GtkButton *button, gpointer user_data);
static void on_attachments_clicked(GtkButton *button, gpointer user_data);
static GtkWidget *create_attachments_panel(void);
static void chat_panel_restore_default_provider_and_model(void);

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

	GtkNotebook *notebook = GTK_NOTEBOOK(geany_data->main_widgets->message_window_notebook);
	gint page_num = gtk_notebook_append_page(notebook, ai_chat_panel, gtk_label_new(_("AI Chat")));
	gtk_widget_show_all(GTK_WIDGET(notebook));
	gtk_notebook_set_current_page(notebook, page_num);
	gtk_widget_grab_focus(ai_chat_panel);
}

const gchar *chat_panel_get_active_model(void)
{
	return (chat_active_model && *chat_active_model) ? chat_active_model : selected_model;
}

static GList *chat_get_available_models(AIProviderConfig *prov, gboolean *out_needs_free)
{
	*out_needs_free = FALSE;
	if (prov)
	{
		if (prov->allowed_models)
			return prov->allowed_models;
		if (prov->models)
			return prov->models;
		*out_needs_free = TRUE;
		return ai_provider_get_default_models(prov->type);
	}
	*out_needs_free = TRUE;
	return ai_provider_get_default_models(NULL);
}

static gint chat_count_enabled_models_across_providers(gint *out_active_providers)
{
	gint total = 0;
	gint prov_count = 0;

	if (provider_configs)
	{
		for (GList *lp = provider_configs; lp != NULL; lp = lp->next)
		{
			AIProviderConfig *p = (AIProviderConfig *)lp->data;
			if (!p || !p->check_passed)
				continue;
			gboolean needs_free = FALSE;
			GList *models = chat_get_available_models(p, &needs_free);
			gint cnt = g_list_length(models);
			if (needs_free)
				g_list_free_full(models, g_free);
			if (cnt > 0)
			{
				prov_count++;
				total += cnt;
			}
		}
	}
	else
	{
		AIProviderConfig *p = ai_provider_find_by_name(ai_provider);
		if (p && p->check_passed)
		{
			gboolean needs_free = FALSE;
			GList *models = chat_get_available_models(p, &needs_free);
			total = g_list_length(models);
			if (needs_free)
				g_list_free_full(models, g_free);
			if (total > 0)
				prov_count = 1;
		}
	}

	if (out_active_providers)
		*out_active_providers = prov_count;
	return total;
}

static void update_chat_model_button(void)
{
	if (!chat_model_button)
		return;

	const gchar *cur_model = (chat_active_model && *chat_active_model) ?
	                         chat_active_model : selected_model;
	if (!cur_model || !*cur_model)
	{
		AIProviderConfig *prov = ai_provider_find_by_name(ai_provider);
		if (prov && prov->selected_model)
			cur_model = prov->selected_model;
	}

	gchar *combo = (ai_provider && cur_model && *cur_model) ?
	               ai_sidekick_get_model_combo_name(ai_provider, cur_model) : NULL;

	const gchar *display_name = NULL;
	if (combo && *combo)
		display_name = combo;
	else if (cur_model && *cur_model)
		display_name = cur_model;
	else
		display_name = _("No model");

	if (chat_model_label)
		gtk_label_set_text(GTK_LABEL(chat_model_label), display_name);

	/* Tooltip */
	gchar *tip = NULL;
	if (cur_model && *cur_model)
	{
		if (combo && *combo)
			tip = g_strdup_printf(_("Model: %s (%s)\nProvider: %s\nClick to switch AI provider/model"),
			                      combo, cur_model, ai_provider ? ai_provider : "");
		else
			tip = g_strdup_printf(_("Model: %s\nProvider: %s\nClick to switch AI provider/model"),
			                      cur_model, ai_provider ? ai_provider : "");
	}
	else
	{
		tip = g_strdup(_("Click to select AI provider/model"));
	}
	gtk_widget_set_tooltip_text(chat_model_button, tip);
	g_free(tip);
	g_free(combo);

	/* Gray out the drop-down icon if there is only one AI provider with one model enabled */
	gint active_provs = 0;
	gint total_enabled = chat_count_enabled_models_across_providers(&active_provs);
	gboolean can_switch = (total_enabled > 1);

	if (chat_model_dropdown_icon)
		gtk_widget_set_sensitive(chat_model_dropdown_icon, can_switch);
}

void chat_panel_provider_renamed(const gchar *old_name, const gchar *new_name)
{
	if (!request_queue)
		return;
	for (GList *it = request_queue->head; it != NULL; it = it->next)
	{
		QueuedRequest *req = (QueuedRequest *)it->data;
		if (g_strcmp0(req->provider, old_name) == 0)
		{
			g_free(req->provider);
			req->provider = g_strdup(new_name);
		}
	}
}

void chat_panel_set_active_model(const gchar *model_name)
{
	g_free(chat_active_model);
	chat_active_model = (model_name && *model_name) ? g_strdup(model_name) : NULL;
	const gchar *cur_model = (chat_active_model && *chat_active_model) ? chat_active_model : selected_model;
	if (ai_provider && *ai_provider && cur_model && *cur_model)
		active_model_id = db_get_or_create_model_id(ai_provider, cur_model);
	else
		active_model_id = 0;
	update_chat_model_button();
}

void reload_chat_display(void)
{
	update_chat_model_button();
	if (chat_input_textview && chat_char_count_label)
	{
		GtkTextBuffer *buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(chat_input_textview));
		update_chat_input_char_count(buf);
		update_chat_input_height(buf, NULL);
	}
	if (current_viewer && current_viewer->apply_theme)
	{
		current_viewer->apply_theme(css_theme);
	}
	if (!is_ai_busy && current_viewer && current_viewer->clear && active_conversation_id > 0)
	{
		current_viewer->clear();
		chat_panel_load_active_conversation();
	}
}

void chat_apply_theme(const gchar *theme_name)
{
	if (!theme_name || !*theme_name)
		return;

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

/* -------------------------------------------------------------------------- */
/* Controller Callbacks for Viewers                                           */
/* -------------------------------------------------------------------------- */

void ai_sidekick_chat_stop_active(void)
{
	if (is_ai_busy && active_cancellable)
	{
		g_cancellable_cancel(active_cancellable);
	}
}

void ai_sidekick_chat_cancel_queued(const gchar *id_str)
{
	if (!id_str || !request_queue)
		return;

	GList *iter = request_queue->head;
	while (iter)
	{
		QueuedRequest *req = (QueuedRequest *)iter->data;
		if (g_strcmp0(req->user_id, id_str) == 0)
		{
			if (req->db_msg_id > 0)
			{
				db_message_update_status(req->db_msg_id, AI_MESSAGE_STATUS_CANCELLED);
			}
			g_queue_delete_link(request_queue, iter);
			queued_request_free(req);
			break;
		}
		iter = iter->next;
	}

	if (current_viewer && current_viewer->remove_queued_message)
		current_viewer->remove_queued_message(id_str);
}

void ai_sidekick_chat_open_browser(const gchar *raw_text, gboolean full_session)
{
	GtkWidget *toplevel = ai_chat_panel ? gtk_widget_get_toplevel(ai_chat_panel) : NULL;
	GtkWindow *parent = GTK_IS_WINDOW(toplevel) ? GTK_WINDOW(toplevel) : NULL;

	if (full_session)
	{
		GList *messages = db_message_list_by_conversation(active_conversation_id);
		AIConversationInfo *cinfo = db_conversation_get(active_conversation_id);
		const gchar *title = (cinfo && cinfo->title) ? cinfo->title : "AI-Sidekick Full Session";

		ai_sidekick_export_conversation_and_open_browser(parent, messages, title);

		if (cinfo)
			db_free_conversation_info(cinfo);
		db_free_message_list(messages);
	}
	else
	{
		ai_sidekick_export_and_open_browser(parent, raw_text ? raw_text : "", "AI-Sidekick Message Preview");
	}
}

typedef GtkWidget *(*AiWebKitPreviewFunc)(GtkWindow *, const gchar *, const gchar *);
static GModule *webkit_module = NULL;
static AiWebKitPreviewFunc fn_webkit_preview = NULL;

void ai_sidekick_chat_open_rich_preview(const gchar *raw_text)
{
	GtkWidget *toplevel = ai_chat_panel ? gtk_widget_get_toplevel(ai_chat_panel) : NULL;
	GtkWindow *parent = GTK_IS_WINDOW(toplevel) ? GTK_WINDOW(toplevel) : NULL;

	if (!webkit_module && !fn_webkit_preview)
	{
		const gchar *paths[] = {
			g_getenv("AI_SIDEKICK_WEBKIT_SO"),
			"/opt/lib/geany-plugins/ai_sidekick_webkit.so",
			"ai-sidekick/src/.libs/ai_sidekick_webkit.so",
			"src/.libs/ai_sidekick_webkit.so",
			"../src/.libs/ai_sidekick_webkit.so",
			"ai_sidekick_webkit.so",
			NULL
		};
		for (int i = 0; paths[i] != NULL; i++)
		{
			if (!paths[i] || !*paths[i])
				continue;
			webkit_module = g_module_open(paths[i], G_MODULE_BIND_LAZY);
			if (webkit_module)
			{
				g_module_symbol(webkit_module, "ai_sidekick_webkit_show_preview", (gpointer *)&fn_webkit_preview);
				break;
			}
		}
	}

	if (fn_webkit_preview)
	{
		gchar *html = ai_sidekick_render_html_document(raw_text ? raw_text : "", "AI-Sidekick Rich Preview");
		fn_webkit_preview(parent, html, "AI-Sidekick Rich Preview");
		g_free(html);
	}
	else
	{
		/* Seamless fallback to default system browser */
		ai_sidekick_chat_open_browser(raw_text, FALSE);
	}
}

/* -------------------------------------------------------------------------- */
/* Request Dispatching & Streaming Pipeline                                   */
/* -------------------------------------------------------------------------- */

static void dispatch_next_queued_request(void)
{
	if (!request_queue || g_queue_is_empty(request_queue) || is_ai_busy)
		return;

	QueuedRequest *next_req = (QueuedRequest *)g_queue_pop_head(request_queue);
	if (!next_req)
		return;

	gint64 sent_ts = g_get_real_time() / 1000;
	if (next_req->db_msg_id > 0)
		db_message_mark_sent(next_req->db_msg_id, sent_ts);

	gchar *updated_user_ts = ai_sidekick_format_message_timestamp(AI_ROLE_USER, next_req->created_ts, sent_ts);
	gchar *ai_placeholder_ts = ai_sidekick_format_message_timestamp(AI_ROLE_ASSISTANT, sent_ts, 0);

	if (next_req->conversation_id == active_conversation_id)
	{
		if (current_viewer && current_viewer->update_message_timestamp)
		{
			current_viewer->update_message_timestamp(next_req->user_id, updated_user_ts);
		}
		else
		{
			if (current_viewer && current_viewer->remove_queued_message)
				current_viewer->remove_queued_message(next_req->user_id);

			if (current_viewer && current_viewer->append_user_message)
				current_viewer->append_user_message(next_req->user_id, next_req->message, FALSE, updated_user_ts);
		}
	}

	dispatch_ai_request(next_req->id, next_req->conversation_id, next_req->db_msg_id,
	                    next_req->message, ai_placeholder_ts,
	                    next_req->provider, next_req->model, next_req->model_id);

	g_free(updated_user_ts);
	g_free(ai_placeholder_ts);
	queued_request_free(next_req);
}

static void on_chat_stream_chunk(const gchar *chunk, gboolean is_done, gboolean is_error, gboolean is_aborted, gpointer user_data)
{
	guint64 req_id = GPOINTER_TO_SIZE(user_data);
	gchar ai_id[32];
	g_snprintf(ai_id, sizeof(ai_id), "a_%" G_GUINT64_FORMAT, req_id);

	if (chunk && !is_error)
	{
		if (active_first_token_ts == 0)
		{
			active_first_token_ts = g_get_real_time() / 1000;
			if (active_db_msg_id > 0)
				db_message_update_status(active_db_msg_id, AI_MESSAGE_STATUS_RECEIVING);
		}

		if (!active_stream_accumulator)
			active_stream_accumulator = g_string_new("");
		g_string_append(active_stream_accumulator, chunk);

		if (active_req_conv_id == active_conversation_id)
		{
			if (current_viewer && current_viewer->update_ai_stream)
				current_viewer->update_ai_stream(ai_id, chunk, active_stream_accumulator->str);
		}
	}

	if (is_done)
	{
		gchar *raw_final_text = (active_stream_accumulator && active_stream_accumulator->len > 0)
		                        ? g_strdup(active_stream_accumulator->str)
		                        : g_strdup("(No response received)");
		gchar *final_text = ai_sidekick_normalize_math_delimiters(raw_final_text);
		g_free(raw_final_text);

		if (active_req_conv_id == active_conversation_id)
		{
			if (current_viewer && current_viewer->finalize_ai_message)
				current_viewer->finalize_ai_message(ai_id, final_text, FALSE);
		}

		gint model_to_record = (active_req_model_id > 0) ? active_req_model_id : active_model_id;
		gint64 now_ms = g_get_real_time() / 1000;
		if (active_db_msg_id > 0)
		{
			db_message_update_status(active_db_msg_id, AI_MESSAGE_STATUS_COMPLETED);
			db_message_add_response(active_db_msg_id, active_req_conv_id, AI_ROLE_ASSISTANT,
			                        final_text, model_to_record, AI_MESSAGE_STATUS_COMPLETED,
			                        active_first_token_ts, now_ms);
		}
		else
		{
			db_message_add(active_req_conv_id, "assistant", final_text, model_to_record);
		}

		if (active_req_conv_id == active_conversation_id)
		{
			gchar *formatted_ts = ai_sidekick_format_message_timestamp(AI_ROLE_ASSISTANT, active_first_token_ts, now_ms);
			if (current_viewer && current_viewer->update_message_timestamp)
				current_viewer->update_message_timestamp(ai_id, formatted_ts);
			g_free(formatted_ts);
		}
		g_free(final_text);

		if (active_stream_accumulator)
		{
			g_string_free(active_stream_accumulator, TRUE);
			active_stream_accumulator = NULL;
		}

		g_clear_object(&active_cancellable);
		is_ai_busy = FALSE;
		active_db_msg_id = 0;
		active_req_conv_id = 0;
		active_first_token_ts = 0;
		g_free(active_req_model);
		active_req_model = NULL;
		active_req_model_id = 0;

		dispatch_next_queued_request();
		if (history_panel)
			ai_sidekick_history_panel_refresh(history_panel);
	}
	else if (is_error)
	{
		gint model_to_record = (active_req_model_id > 0) ? active_req_model_id : active_model_id;
		gint64 now_ms = g_get_real_time() / 1000;
		if (is_aborted)
		{
			if (active_req_conv_id == active_conversation_id)
			{
				if (current_viewer && current_viewer->finalize_ai_message)
					current_viewer->finalize_ai_message(ai_id, active_stream_accumulator ? active_stream_accumulator->str : "", TRUE);
				gchar *formatted_ts = ai_sidekick_format_message_timestamp(AI_ROLE_ASSISTANT, active_first_token_ts, now_ms);
				if (current_viewer && current_viewer->update_message_timestamp)
					current_viewer->update_message_timestamp(ai_id, formatted_ts);
				g_free(formatted_ts);
			}

			if (active_db_msg_id > 0)
				db_message_update_status(active_db_msg_id, AI_MESSAGE_STATUS_CANCELLED);

			if (active_stream_accumulator && active_stream_accumulator->len > 0)
			{
				gchar *norm_accum = ai_sidekick_normalize_math_delimiters(active_stream_accumulator->str);
				gchar *aborted_text = g_strdup_printf("%s\n\n[Aborted]", norm_accum);
				g_free(norm_accum);
				if (active_db_msg_id > 0)
				{
					db_message_add_response(active_db_msg_id, active_req_conv_id, AI_ROLE_ASSISTANT,
					                        aborted_text, model_to_record, AI_MESSAGE_STATUS_CANCELLED,
					                        active_first_token_ts, now_ms);
				}
				else
				{
					db_message_add(active_req_conv_id, "assistant", aborted_text, model_to_record);
				}
				g_free(aborted_text);
			}
		}
		else
		{
			const gchar *err_msg = chunk ? chunk : "An error occurred while generating response.";
			if (active_req_conv_id == active_conversation_id)
			{
				if (current_viewer && current_viewer->update_message_sender_name)
					current_viewer->update_message_sender_name(ai_id, "Error");
				if (current_viewer && current_viewer->finalize_ai_message)
					current_viewer->finalize_ai_message(ai_id, err_msg, FALSE);
				gchar *formatted_ts = ai_sidekick_format_message_timestamp(AI_ROLE_ERROR, active_first_token_ts, now_ms);
				if (current_viewer && current_viewer->update_message_timestamp)
					current_viewer->update_message_timestamp(ai_id, formatted_ts);
				g_free(formatted_ts);
			}

			if (active_db_msg_id > 0)
			{
				db_message_update_status(active_db_msg_id, AI_MESSAGE_STATUS_COMPLETED);
				db_message_add_response(active_db_msg_id, active_req_conv_id, AI_ROLE_ERROR,
				                        err_msg, model_to_record, AI_MESSAGE_STATUS_COMPLETED,
				                        active_first_token_ts, now_ms);
			}
			else
			{
				db_message_add(active_req_conv_id, "error", err_msg, model_to_record);
			}
		}

		if (active_stream_accumulator)
		{
			g_string_free(active_stream_accumulator, TRUE);
			active_stream_accumulator = NULL;
		}

		g_clear_object(&active_cancellable);
		is_ai_busy = FALSE;
		active_db_msg_id = 0;
		active_req_conv_id = 0;
		active_first_token_ts = 0;
		g_free(active_req_model);
		active_req_model = NULL;
		active_req_model_id = 0;

		dispatch_next_queued_request();
		if (history_panel)
			ai_sidekick_history_panel_refresh(history_panel);
	}
}

static void dispatch_ai_request(guint64 req_id, gint64 conv_id, gint64 db_msg_id,
                                const gchar *message, const gchar *timestamp,
                                const gchar *provider, const gchar *model_to_use, gint model_id)
{
	is_ai_busy = TRUE;
	active_request_id = req_id;
	active_req_conv_id = conv_id;
	active_db_msg_id = db_msg_id;
	active_first_token_ts = 0;
	active_req_model_id = model_id;
	g_free(active_req_model);
	active_req_model = g_strdup(model_to_use);

	gchar ai_id[32];
	g_snprintf(ai_id, sizeof(ai_id), "a_%" G_GUINT64_FORMAT, req_id);

	if (active_req_conv_id == active_conversation_id)
	{
		gchar *sender_name = db_get_model_display_name(model_id);
		if (current_viewer && current_viewer->append_ai_placeholder)
			current_viewer->append_ai_placeholder(ai_id, timestamp, sender_name ? sender_name : "AI Assistant");
		g_free(sender_name);
	}

	active_cancellable = g_cancellable_new();
	if (active_stream_accumulator)
	{
		g_string_free(active_stream_accumulator, TRUE);
		active_stream_accumulator = NULL;
	}

	/* Load prior conversation history from DB (excluding current db_msg_id) */
	GList *all_msgs = (conv_id > 0) ? db_message_list_by_conversation(conv_id) : NULL;
	GList *history = NULL;
	for (GList *iter = all_msgs; iter != NULL; iter = iter->next)
	{
		AIMessageInfo *m = (AIMessageInfo *)iter->data;
		if (m && m->id < db_msg_id && (m->status == AI_MESSAGE_STATUS_COMPLETED || m->status == AI_MESSAGE_STATUS_SENT))
		{
			history = g_list_append(history, m);
		}
	}

	/* The attachments of the current message are in 'message': not again
	 * with earlier messages (a selected attachment stays selected).  Of the
	 * others, each goes with the latest message sent (build_ai_message()). */
	{
		AIMessageInfo *cur = db_message_get(db_msg_id);
		GHashTable *in_prompt = g_hash_table_new(g_direct_hash, g_direct_equal);
		GList *cur_ids = ai_sidekick_attachment_parse_ids(cur ? cur->attach_list : NULL);

		for (GList *it = cur_ids; it; it = it->next)
			g_hash_table_add(in_prompt, it->data);
		g_list_free(cur_ids);
		db_free_message_info(cur);

		for (GList *it = history; it && g_hash_table_size(in_prompt) > 0; it = it->next)
		{
			AIMessageInfo *m = (AIMessageInfo *)it->data;
			if (!m->attach_list || !*m->attach_list)
				continue;

			GList *ids = ai_sidekick_attachment_parse_ids(m->attach_list);
			GString *kept = g_string_new("[");
			for (GList *id = ids; id; id = id->next)
			{
				if (!g_hash_table_contains(in_prompt, id->data))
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
		g_hash_table_destroy(in_prompt);
	}

	/* To the provider of the request, which may not be the current one for a
	 * queued request */
	ai_send_prompt_stream_for_provider(provider, model_to_use, message, history, active_cancellable,
	                                   on_chat_stream_chunk, GSIZE_TO_POINTER(req_id));

	g_list_free(history);
	if (all_msgs)
		db_free_message_list(all_msgs);
}

static void ensure_chat_selected_attachments(void)
{
	if (!chat_selected_attachment_ids)
		chat_selected_attachment_ids = g_hash_table_new(g_direct_hash, g_direct_equal);
}

static void update_chat_attachments_tooltip(void)
{
	if (!chat_btn_attachments)
		return;

	guint count = chat_selected_attachment_ids ? g_hash_table_size(chat_selected_attachment_ids) : 0;
	if (count > 0)
	{
		gchar *tip = g_strdup_printf(_("Attachments (%u selected)"), count);
		gtk_widget_set_tooltip_text(chat_btn_attachments, tip);
		g_free(tip);

		if (chat_btn_attachments_badge)
		{
			gchar *cnt_str = g_strdup_printf("%u", count);
			gtk_label_set_text(GTK_LABEL(chat_btn_attachments_badge), cnt_str);
			g_free(cnt_str);
			gtk_widget_show(chat_btn_attachments_badge);
		}
	}
	else
	{
		gtk_widget_set_tooltip_text(chat_btn_attachments, _("Attachments (0 selected)"));
		if (chat_btn_attachments_badge)
			gtk_widget_hide(chat_btn_attachments_badge);
	}
}

static void on_att_checkbox_toggled(GtkToggleButton *tb, gpointer user_data)
{
	gint64 att_id = (gint64)(gintptr)user_data;
	ensure_chat_selected_attachments();
	if (gtk_toggle_button_get_active(tb))
		g_hash_table_add(chat_selected_attachment_ids, GINT_TO_POINTER((gint)att_id));
	else
		g_hash_table_remove(chat_selected_attachment_ids, GINT_TO_POINTER((gint)att_id));
	update_chat_attachments_tooltip();
}

void chat_panel_attach_file_id(gint64 attachment_id)
{
	if (attachment_id <= 0)
		return;

	ensure_chat_selected_attachments();
	g_hash_table_add(chat_selected_attachment_ids, GINT_TO_POINTER((gint)attachment_id));
	update_chat_attachments_tooltip();
	refresh_attachments_dialog_if_open();
}

static void on_att_open_clicked(GtkButton *btn, gpointer user_data)
{
	(void)btn;
	gint64 att_id = (gint64)(gintptr)user_data;
	AIAttachmentInfo *att = db_attachment_get(att_id);
	if (!att)
		return;

	GError *err = NULL;
	if (!ai_sidekick_attachment_open_file(att, &err))
	{
		GtkWidget *toplevel = ai_chat_panel ? gtk_widget_get_toplevel(ai_chat_panel) : NULL;
		GtkWindow *parent = GTK_IS_WINDOW(toplevel) ? GTK_WINDOW(toplevel) : NULL;
		GtkWidget *err_dialog = gtk_message_dialog_new(parent,
		                                               GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
		                                               GTK_MESSAGE_ERROR,
		                                               GTK_BUTTONS_CLOSE,
		                                               _("Failed to open file '%s':\n%s"),
		                                               att->original_filename ? att->original_filename : "",
		                                               err ? err->message : _("Unknown error"));
		gtk_dialog_run(GTK_DIALOG(err_dialog));
		gtk_widget_destroy(err_dialog);
		g_clear_error(&err);
	}
	db_free_attachment_info(att);
}

static void on_att_remove_clicked(GtkButton *btn, gpointer user_data)
{
	(void)btn;
	gint64 att_id = (gint64)(gintptr)user_data;
	GError *err = NULL;
	if (ai_sidekick_attachment_delete(att_id, &err))
	{
		if (chat_selected_attachment_ids)
			g_hash_table_remove(chat_selected_attachment_ids, GINT_TO_POINTER((gint)att_id));
		update_chat_attachments_tooltip();
		refresh_attachments_dialog_if_open();
	}
	else
	{
		GtkWidget *toplevel = ai_chat_panel ? gtk_widget_get_toplevel(ai_chat_panel) : NULL;
		GtkWindow *parent = GTK_IS_WINDOW(toplevel) ? GTK_WINDOW(toplevel) : NULL;
		GtkWidget *err_dialog = gtk_message_dialog_new(parent,
		                                               GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
		                                               GTK_MESSAGE_WARNING,
		                                               GTK_BUTTONS_CLOSE,
		                                               _("Could not remove attachment:\n%s"),
		                                               err ? err->message : _("File cannot be removed"));
		gtk_dialog_run(GTK_DIALOG(err_dialog));
		gtk_widget_destroy(err_dialog);
		g_clear_error(&err);
	}
}

static gchar *format_file_size(gint64 bytes)
{
	if (bytes < 1024)
		return g_strdup_printf("%lld B", (long long)bytes);
	else if (bytes < 1024 * 1024)
		return g_strdup_printf("%.1f KB", (double)bytes / 1024.0);
	else
		return g_strdup_printf("%.1f MB", (double)bytes / (1024.0 * 1024.0));
}

static void populate_attachments_list_box(GtkWidget *list_box)
{
	if (!list_box)
		return;

	/* Clear existing rows */
	GList *children = gtk_container_get_children(GTK_CONTAINER(list_box));
	for (GList *iter = children; iter != NULL; iter = iter->next)
		gtk_widget_destroy(GTK_WIDGET(iter->data));
	g_list_free(children);

	if (active_conversation_id <= 0)
	{
		GtkWidget *empty_row = gtk_list_box_row_new();
		gtk_list_box_row_set_selectable(GTK_LIST_BOX_ROW(empty_row), FALSE);
		GtkWidget *lbl = gtk_label_new(_("No active conversation.\nClick '+' to add files or send a message to start."));
		gtk_label_set_justify(GTK_LABEL(lbl), GTK_JUSTIFY_CENTER);
		gtk_widget_set_margin_top(lbl, 30);
		gtk_widget_set_margin_bottom(lbl, 30);
		gtk_container_add(GTK_CONTAINER(empty_row), lbl);
		gtk_container_add(GTK_CONTAINER(list_box), empty_row);
		gtk_widget_show_all(empty_row);
		return;
	}

	GList *atts = db_attachment_list_by_conversation(active_conversation_id);
	if (!atts)
	{
		GtkWidget *empty_row = gtk_list_box_row_new();
		gtk_list_box_row_set_selectable(GTK_LIST_BOX_ROW(empty_row), FALSE);
		GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
		gtk_widget_set_margin_top(box, 30);
		gtk_widget_set_margin_bottom(box, 30);

		GtkWidget *icon = gtk_image_new_from_icon_name("folder-open-symbolic", GTK_ICON_SIZE_DIALOG);
		gtk_box_pack_start(GTK_BOX(box), icon, FALSE, FALSE, 0);

		GtkWidget *lbl = gtk_label_new(_("No attachments in this conversation.\nClick '+' to add local files or download from URLs."));
		gtk_label_set_justify(GTK_LABEL(lbl), GTK_JUSTIFY_CENTER);
		gtk_box_pack_start(GTK_BOX(box), lbl, FALSE, FALSE, 0);

		gtk_container_add(GTK_CONTAINER(empty_row), box);
		gtk_container_add(GTK_CONTAINER(list_box), empty_row);
		gtk_widget_show_all(empty_row);
		return;
	}

	ensure_chat_selected_attachments();

	for (GList *iter = atts; iter != NULL; iter = iter->next)
	{
		AIAttachmentInfo *att = (AIAttachmentInfo *)iter->data;
		GtkWidget *row = gtk_list_box_row_new();
		gtk_list_box_row_set_selectable(GTK_LIST_BOX_ROW(row), FALSE);

		GtkWidget *hbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
		gtk_widget_set_margin_start(hbox, 8);
		gtk_widget_set_margin_end(hbox, 8);
		gtk_widget_set_margin_top(hbox, 6);
		gtk_widget_set_margin_bottom(hbox, 6);

		/* 1. Checkbox for selection in next message */
		GtkWidget *chk = gtk_check_button_new();
		gboolean is_sel = g_hash_table_contains(chat_selected_attachment_ids, GINT_TO_POINTER((gint)att->id));
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(chk), is_sel);
		gtk_widget_set_tooltip_text(chk, _("Include in next message"));
		g_signal_connect(chk, "toggled", G_CALLBACK(on_att_checkbox_toggled), GINT_TO_POINTER((gint)att->id));
		gtk_box_pack_start(GTK_BOX(hbox), chk, FALSE, FALSE, 0);

		/* 2. File icon */
		GtkWidget *icon = gtk_image_new_from_icon_name("text-x-generic", GTK_ICON_SIZE_BUTTON);
		gtk_box_pack_start(GTK_BOX(hbox), icon, FALSE, FALSE, 0);

		/* 3. Filename and metadata vbox */
		GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
		GtkWidget *name_lbl = gtk_label_new(NULL);
		gchar *name_markup = g_markup_printf_escaped("<b>%s</b>", att->original_filename ? att->original_filename : "unnamed");
		gtk_label_set_markup(GTK_LABEL(name_lbl), name_markup);
		g_free(name_markup);
		gtk_label_set_xalign(GTK_LABEL(name_lbl), 0.0);
		gtk_label_set_ellipsize(GTK_LABEL(name_lbl), PANGO_ELLIPSIZE_MIDDLE);
		gtk_box_pack_start(GTK_BOX(vbox), name_lbl, FALSE, FALSE, 0);

		gchar *sz_str = format_file_size(att->file_size);
		gchar *meta_markup = g_strdup_printf("<span size=\"small\" color=\"#7f849c\">%s • %s • %s</span>",
		                                     sz_str,
		                                     att->mime_type ? att->mime_type : "application/octet-stream",
		                                     att->source_type ? att->source_type : "local");
		g_free(sz_str);
		GtkWidget *meta_lbl = gtk_label_new(NULL);
		gtk_label_set_markup(GTK_LABEL(meta_lbl), meta_markup);
		g_free(meta_markup);
		gtk_label_set_xalign(GTK_LABEL(meta_lbl), 0.0);
		gtk_box_pack_start(GTK_BOX(vbox), meta_lbl, FALSE, FALSE, 0);

		gtk_box_pack_start(GTK_BOX(hbox), vbox, TRUE, TRUE, 0);

		/* 4. Status Badge */
		GtkWidget *status_badge = gtk_label_new(NULL);
		if (att->message_id > 0)
			gtk_label_set_markup(GTK_LABEL(status_badge), "<span size=\"small\" weight=\"bold\" color=\"#89b4fa\">[Used]</span>");
		else
			gtk_label_set_markup(GTK_LABEL(status_badge), "<span size=\"small\" weight=\"bold\" color=\"#a6e3a1\">[Pending]</span>");
		gtk_box_pack_start(GTK_BOX(hbox), status_badge, FALSE, FALSE, 4);

		/* 5. Open button (Requirement 6) */
		GtkWidget *btn_open = create_icon_button("document-open-symbolic", "O", _("Open read-only copy"));
		g_signal_connect(btn_open, "clicked", G_CALLBACK(on_att_open_clicked), GINT_TO_POINTER((gint)att->id));
		gtk_box_pack_start(GTK_BOX(hbox), btn_open, FALSE, FALSE, 0);

		/* 6. Remove button (Requirement 5) */
		GtkWidget *btn_remove = create_icon_button("edit-delete-symbolic", "X", _("Remove attachment"));
		if (att->message_id > 0)
		{
			gtk_widget_set_sensitive(btn_remove, FALSE);
			gtk_widget_set_tooltip_text(btn_remove, _("Already used in conversation; cannot be removed"));
		}
		else
		{
			gtk_widget_set_sensitive(btn_remove, TRUE);
			gtk_widget_set_tooltip_text(btn_remove, _("Remove this pending attachment"));
			g_signal_connect(btn_remove, "clicked", G_CALLBACK(on_att_remove_clicked), GINT_TO_POINTER((gint)att->id));
		}
		gtk_box_pack_start(GTK_BOX(hbox), btn_remove, FALSE, FALSE, 0);

		gtk_container_add(GTK_CONTAINER(row), hbox);
		gtk_container_add(GTK_CONTAINER(list_box), row);
	}
	db_free_attachment_list(atts);
	gtk_widget_show_all(list_box);
}

static void refresh_attachments_dialog_if_open(void)
{
	if (attachments_dialog_list_box)
		populate_attachments_list_box(attachments_dialog_list_box);
}

/* -------------------------------------------------------------------------- */
/* In-Panel Attachments Viewer (Resizable Panel above 'A' button)             */
/* -------------------------------------------------------------------------- */

typedef enum {
	ATT_RESIZE_NONE = 0,
	ATT_RESIZE_TOP,
	ATT_RESIZE_RIGHT,
	ATT_RESIZE_TOP_RIGHT
} AttResizeType;

static AttResizeType att_resizing = ATT_RESIZE_NONE;
static gint att_resize_start_x = 0;
static gint att_resize_start_y = 0;
static gint att_resize_start_w = 420;
static gint att_resize_start_h = 220;
static gint att_panel_width = 420;
static gint att_panel_height = 220;

static void on_att_top_handle_realize(GtkWidget *widget, gpointer user_data)
{
	(void)user_data;
	GdkWindow *win = gtk_widget_get_window(widget);
	if (win)
	{
		GdkCursor *cursor = gdk_cursor_new_from_name(gdk_window_get_display(win), "ns-resize");
		gdk_window_set_cursor(win, cursor);
		if (cursor)
			g_object_unref(cursor);
	}
}

static gboolean on_att_top_handle_button_press(GtkWidget *widget, GdkEventButton *event, gpointer user_data)
{
	(void)user_data;
	if (event->button == GDK_BUTTON_PRIMARY)
	{
		att_resizing = ATT_RESIZE_TOP;
		att_resize_start_y = (gint)event->y_root;
		att_resize_start_h = att_panel_height;
		gtk_grab_add(widget);
		return TRUE;
	}
	return FALSE;
}

static gboolean on_att_top_handle_button_release(GtkWidget *widget, GdkEventButton *event, gpointer user_data)
{
	(void)user_data;
	(void)event;
	if (att_resizing != ATT_RESIZE_NONE)
	{
		gtk_grab_remove(widget);
		att_resizing = ATT_RESIZE_NONE;
		return TRUE;
	}
	return FALSE;
}

static gboolean on_att_top_handle_motion(GtkWidget *widget, GdkEventMotion *event, gpointer user_data)
{
	(void)widget;
	(void)user_data;
	if (att_resizing == ATT_RESIZE_TOP && attachments_panel)
	{
		gint dy = (gint)event->y_root - att_resize_start_y;
		att_panel_height = CLAMP(att_resize_start_h - dy, 120, 800);
		gtk_widget_set_size_request(attachments_panel, att_panel_width, att_panel_height);
		return TRUE;
	}
	return FALSE;
}

static void on_att_right_handle_realize(GtkWidget *widget, gpointer user_data)
{
	(void)user_data;
	GdkWindow *win = gtk_widget_get_window(widget);
	if (win)
	{
		GdkCursor *cursor = gdk_cursor_new_from_name(gdk_window_get_display(win), "ew-resize");
		gdk_window_set_cursor(win, cursor);
		if (cursor)
			g_object_unref(cursor);
	}
}

static gboolean on_att_right_handle_button_press(GtkWidget *widget, GdkEventButton *event, gpointer user_data)
{
	(void)user_data;
	if (event->button == GDK_BUTTON_PRIMARY)
	{
		if (event->y <= 12)
			att_resizing = ATT_RESIZE_TOP_RIGHT;
		else
			att_resizing = ATT_RESIZE_RIGHT;
		att_resize_start_x = (gint)event->x_root;
		att_resize_start_y = (gint)event->y_root;
		att_resize_start_w = att_panel_width;
		att_resize_start_h = att_panel_height;
		gtk_grab_add(widget);
		return TRUE;
	}
	return FALSE;
}

static gboolean on_att_right_handle_button_release(GtkWidget *widget, GdkEventButton *event, gpointer user_data)
{
	(void)user_data;
	(void)event;
	if (att_resizing != ATT_RESIZE_NONE)
	{
		gtk_grab_remove(widget);
		att_resizing = ATT_RESIZE_NONE;
		return TRUE;
	}
	return FALSE;
}

static gboolean on_att_right_handle_motion(GtkWidget *widget, GdkEventMotion *event, gpointer user_data)
{
	(void)widget;
	(void)user_data;
	if (att_resizing == ATT_RESIZE_RIGHT || att_resizing == ATT_RESIZE_TOP_RIGHT)
	{
		if (attachments_panel)
		{
			gint dx = (gint)event->x_root - att_resize_start_x;
			att_panel_width = CLAMP(att_resize_start_w + dx, 260, 1200);
			if (att_resizing == ATT_RESIZE_TOP_RIGHT)
			{
				gint dy = (gint)event->y_root - att_resize_start_y;
				att_panel_height = CLAMP(att_resize_start_h - dy, 120, 800);
			}
			gtk_widget_set_size_request(attachments_panel, att_panel_width, att_panel_height);
		}
		return TRUE;
	}
	else
	{
		GdkWindow *win = gtk_widget_get_window(widget);
		if (win)
		{
			const gchar *cname = (event->y <= 12) ? "nesw-resize" : "ew-resize";
			GdkCursor *cursor = gdk_cursor_new_from_name(gdk_window_get_display(win), cname);
			gdk_window_set_cursor(win, cursor);
			if (cursor)
				g_object_unref(cursor);
		}
	}
	return FALSE;
}

static void on_attachments_panel_close_clicked(GtkButton *btn, gpointer user_data)
{
	(void)btn;
	(void)user_data;
	if (attachments_panel)
		gtk_widget_hide(attachments_panel);
}

static void on_attachments_dialog_add_file_clicked(GtkButton *btn, gpointer user_data)
{
	(void)btn;
	(void)user_data;
	if (chat_btn_add_file)
		on_add_file_clicked(GTK_BUTTON(chat_btn_add_file), NULL);
}

static gboolean on_attachments_panel_key_press(GtkWidget *widget, GdkEventKey *event, gpointer user_data)
{
	(void)widget;
	(void)user_data;
	if (event->keyval == GDK_KEY_Escape)
	{
		if (attachments_panel && gtk_widget_get_visible(attachments_panel))
		{
			gtk_widget_hide(attachments_panel);
			return TRUE;
		}
	}
	return FALSE;
}

static void on_cmd_row_size_allocate(GtkWidget *widget, GtkAllocation *alloc, gpointer user_data)
{
	(void)widget;
	GtkWidget *panel = GTK_WIDGET(user_data);
	if (panel && alloc)
	{
		gint target_margin = alloc->height + 8;
		if (gtk_widget_get_margin_bottom(panel) != target_margin)
		{
			gtk_widget_set_margin_bottom(panel, target_margin);
		}
	}
}

static gboolean is_inside_widget(GtkWidget *widget, GtkWidget *event_widget, GdkEventButton *event)
{
	if (!widget || !gtk_widget_get_mapped(widget))
		return FALSE;
	if (event_widget == widget || gtk_widget_is_ancestor(event_widget, widget))
		return TRUE;
	if (event_widget)
	{
		gint dest_x = 0, dest_y = 0;
		if (gtk_widget_translate_coordinates(event_widget, widget, (gint)event->x, (gint)event->y, &dest_x, &dest_y))
		{
			GtkAllocation alloc;
			gtk_widget_get_allocation(widget, &alloc);
			if (dest_x >= 0 && dest_x < alloc.width && dest_y >= 0 && dest_y < alloc.height)
				return TRUE;
		}
	}
	return FALSE;
}

static void ai_sidekick_gdk_event_handler(GdkEvent *event, gpointer user_data)
{
	(void)user_data;
	if (attachments_panel && gtk_widget_get_visible(attachments_panel))
	{
		if (event->type == GDK_KEY_PRESS)
		{
			GdkEventKey *kev = (GdkEventKey *)event;
			if (kev->keyval == GDK_KEY_Escape)
			{
				GtkWidget *ew = gtk_get_event_widget(event);
				GtkWidget *top = ew ? gtk_widget_get_toplevel(ew) : NULL;
				if (top && GTK_IS_WINDOW(top) && gtk_window_get_modal(GTK_WINDOW(top)))
				{
					gtk_main_do_event(event);
					return;
				}
				gtk_widget_hide(attachments_panel);
				return;
			}
		}
		else if (event->type == GDK_BUTTON_PRESS)
		{
			GdkEventButton *bev = (GdkEventButton *)event;
			GtkWidget *ew = gtk_get_event_widget(event);
			GtkWidget *top = ew ? gtk_widget_get_toplevel(ew) : NULL;

			/* Don't dismiss if click is inside modal dialogs (e.g. file chooser) or popup menus */
			if (top && GTK_IS_WINDOW(top) && gtk_window_get_modal(GTK_WINDOW(top)))
			{
				gtk_main_do_event(event);
				return;
			}
			if (ew && (GTK_IS_MENU(ew) || GTK_IS_MENU_ITEM(ew) || gtk_widget_get_ancestor(ew, GTK_TYPE_MENU_SHELL)))
			{
				gtk_main_do_event(event);
				return;
			}

			if (!is_inside_widget(attachments_panel, ew, bev) &&
			    !is_inside_widget(chat_btn_attachments, ew, bev))
			{
				/* Click is outside panel and not on 'A' button -> dismiss floating panel */
				gtk_widget_hide(attachments_panel);
			}
		}
	}
	gtk_main_do_event(event);
}

static GtkWidget *create_attachments_panel(void)
{
	/* Outer box (horizontal): contains [vbox_inner] and [handle_right] */
	GtkWidget *outer_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	gtk_style_context_add_class(gtk_widget_get_style_context(outer_box), "ai-attachment-panel");
	gtk_widget_set_halign(outer_box, GTK_ALIGN_START);
	gtk_widget_set_valign(outer_box, GTK_ALIGN_END);
	gtk_widget_set_size_request(outer_box, att_panel_width, att_panel_height);
	g_signal_connect(outer_box, "key-press-event", G_CALLBACK(on_attachments_panel_key_press), NULL);

	/* Inner vbox */
	GtkWidget *vbox_inner = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);

	/* 1. Top resize handle */
	GtkWidget *handle_top = gtk_event_box_new();
	gtk_widget_set_size_request(handle_top, -1, 5);
	gtk_style_context_add_class(gtk_widget_get_style_context(handle_top), "ai-attachment-handle-top");
	gtk_widget_add_events(handle_top, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK | GDK_POINTER_MOTION_MASK);
	g_signal_connect(handle_top, "realize", G_CALLBACK(on_att_top_handle_realize), NULL);
	g_signal_connect(handle_top, "button-press-event", G_CALLBACK(on_att_top_handle_button_press), NULL);
	g_signal_connect(handle_top, "button-release-event", G_CALLBACK(on_att_top_handle_button_release), NULL);
	g_signal_connect(handle_top, "motion-notify-event", G_CALLBACK(on_att_top_handle_motion), NULL);
	gtk_box_pack_start(GTK_BOX(vbox_inner), handle_top, FALSE, FALSE, 0);

	/* 2. Header */
	GtkWidget *header_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	gtk_style_context_add_class(gtk_widget_get_style_context(header_box), "ai-attachment-header");
	gtk_widget_set_margin_start(header_box, 6);
	gtk_widget_set_margin_end(header_box, 6);
	gtk_widget_set_margin_top(header_box, 2);
	gtk_widget_set_margin_bottom(header_box, 2);

	GtkWidget *icon = gtk_image_new_from_icon_name("mail-attachment-symbolic", GTK_ICON_SIZE_BUTTON);
	gtk_box_pack_start(GTK_BOX(header_box), icon, FALSE, FALSE, 0);

	GtkWidget *title_lbl = gtk_label_new(NULL);
	gtk_label_set_markup(GTK_LABEL(title_lbl), _("<b>Attachment(s)</b>"));
	gtk_box_pack_start(GTK_BOX(header_box), title_lbl, FALSE, FALSE, 0);

	GtkWidget *info_lbl = gtk_label_new(_(" • Select files for next message"));
	gtk_style_context_add_class(gtk_widget_get_style_context(info_lbl), "dim-label");
	gtk_box_pack_start(GTK_BOX(header_box), info_lbl, FALSE, FALSE, 0);

	GtkWidget *spacer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	gtk_box_pack_start(GTK_BOX(header_box), spacer, TRUE, TRUE, 0);

	GtkWidget *btn_add = gtk_button_new_with_mnemonic(_("_Add File..."));
	g_signal_connect(btn_add, "clicked", G_CALLBACK(on_attachments_dialog_add_file_clicked), NULL);
	gtk_box_pack_start(GTK_BOX(header_box), btn_add, FALSE, FALSE, 2);

	GtkWidget *btn_close = create_icon_button("window-close-symbolic", "X", _("Close attachments panel"));
	g_signal_connect(btn_close, "clicked", G_CALLBACK(on_attachments_panel_close_clicked), NULL);
	gtk_box_pack_start(GTK_BOX(header_box), btn_close, FALSE, FALSE, 0);

	gtk_box_pack_start(GTK_BOX(vbox_inner), header_box, FALSE, FALSE, 0);

	/* 3. Scrolled list box */
	GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(scroll), GTK_SHADOW_NONE);

	attachments_dialog_list_box = gtk_list_box_new();
	gtk_list_box_set_selection_mode(GTK_LIST_BOX(attachments_dialog_list_box), GTK_SELECTION_NONE);
	gtk_container_add(GTK_CONTAINER(scroll), attachments_dialog_list_box);
	gtk_box_pack_start(GTK_BOX(vbox_inner), scroll, TRUE, TRUE, 0);

	gtk_box_pack_start(GTK_BOX(outer_box), vbox_inner, TRUE, TRUE, 0);

	/* 4. Right resize handle */
	GtkWidget *handle_right = gtk_event_box_new();
	gtk_widget_set_size_request(handle_right, 5, -1);
	gtk_style_context_add_class(gtk_widget_get_style_context(handle_right), "ai-attachment-handle-right");
	gtk_widget_add_events(handle_right, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK | GDK_POINTER_MOTION_MASK);
	g_signal_connect(handle_right, "realize", G_CALLBACK(on_att_right_handle_realize), NULL);
	g_signal_connect(handle_right, "button-press-event", G_CALLBACK(on_att_right_handle_button_press), NULL);
	g_signal_connect(handle_right, "button-release-event", G_CALLBACK(on_att_right_handle_button_release), NULL);
	g_signal_connect(handle_right, "motion-notify-event", G_CALLBACK(on_att_right_handle_motion), NULL);
	gtk_box_pack_start(GTK_BOX(outer_box), handle_right, FALSE, FALSE, 0);

	/* Show all internal child widgets first so their visibility flag is TRUE */
	gtk_widget_show_all(outer_box);
	gtk_widget_set_no_show_all(outer_box, TRUE);
	gtk_widget_hide(outer_box);

	return outer_box;
}

static void on_attachments_clicked(GtkButton *button, gpointer user_data)
{
	(void)button;
	(void)user_data;

	if (!attachments_panel)
		return;

	if (gtk_widget_get_visible(attachments_panel))
	{
		gtk_widget_hide(attachments_panel);
	}
	else
	{
		if (attachments_dialog_list_box)
			populate_attachments_list_box(attachments_dialog_list_box);
		gtk_widget_show(attachments_panel);
	}
}

static void on_add_local_file_activated(GtkMenuItem *item, gpointer user_data)
{
	(void)item;
	(void)user_data;
	ensure_chat_selected_attachments();

	if (active_conversation_id <= 0)
	{
		active_conversation_id = db_conversation_create("New Conversation");
		active_session_id = active_conversation_id;
		db_set_active_conversation_id(active_conversation_id);
		if (history_panel)
		{
			ai_sidekick_history_panel_set_active_conversation(history_panel, active_conversation_id);
			ai_sidekick_history_panel_refresh(history_panel);
		}
	}

	GtkWidget *toplevel = ai_chat_panel ? gtk_widget_get_toplevel(ai_chat_panel) : NULL;
	GtkWindow *parent = GTK_IS_WINDOW(toplevel) ? GTK_WINDOW(toplevel) : NULL;

	GtkWidget *dialog = gtk_file_chooser_dialog_new(_("Select File to Attach"),
	                                                parent,
	                                                GTK_FILE_CHOOSER_ACTION_OPEN,
	                                                _("_Cancel"), GTK_RESPONSE_CANCEL,
	                                                _("_Open"), GTK_RESPONSE_ACCEPT,
	                                                NULL);
	gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(dialog), TRUE);

	if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT)
	{
		GSList *files = gtk_file_chooser_get_filenames(GTK_FILE_CHOOSER(dialog));
		for (GSList *iter = files; iter != NULL; iter = iter->next)
		{
			const gchar *filepath = (const gchar *)iter->data;
			GError *err = NULL;
			AIAttachmentInfo *att = ai_sidekick_attachment_store_local_file(active_conversation_id, filepath, &err);
			if (att)
			{
				chat_panel_attach_file_id(att->id);
				db_free_attachment_info(att);
			}
			else if (err)
			{
				GtkWidget *err_dialog = gtk_message_dialog_new(parent,
				                                               GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
				                                               GTK_MESSAGE_ERROR,
				                                               GTK_BUTTONS_CLOSE,
				                                               _("Failed to attach file '%s':\n%s"),
				                                               filepath, err->message);
				gtk_dialog_run(GTK_DIALOG(err_dialog));
				gtk_widget_destroy(err_dialog);
				g_clear_error(&err);
			}
		}
		g_slist_free_full(files, g_free);
		update_chat_attachments_tooltip();
		if (attachments_panel)
		{
			populate_attachments_list_box(attachments_dialog_list_box);
			gtk_widget_show(attachments_panel);
		}
	}
	gtk_widget_destroy(dialog);
}

static void on_add_url_activated(GtkMenuItem *item, gpointer user_data)
{
	(void)item;
	(void)user_data;
	ensure_chat_selected_attachments();

	if (active_conversation_id <= 0)
	{
		active_conversation_id = db_conversation_create("New Conversation");
		active_session_id = active_conversation_id;
		db_set_active_conversation_id(active_conversation_id);
		if (history_panel)
		{
			ai_sidekick_history_panel_set_active_conversation(history_panel, active_conversation_id);
			ai_sidekick_history_panel_refresh(history_panel);
		}
	}

	GtkWidget *toplevel = ai_chat_panel ? gtk_widget_get_toplevel(ai_chat_panel) : NULL;
	GtkWindow *parent = GTK_IS_WINDOW(toplevel) ? GTK_WINDOW(toplevel) : NULL;

	GtkWidget *dialog = gtk_dialog_new_with_buttons(_("Add File from URL"),
	                                                parent,
	                                                GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
	                                                _("_Cancel"), GTK_RESPONSE_CANCEL,
	                                                _("_Download"), GTK_RESPONSE_ACCEPT,
	                                                NULL);
	gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT);
	gtk_window_set_default_size(GTK_WINDOW(dialog), 420, -1);

	GtkWidget *content_area = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
	GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	gtk_widget_set_margin_start(vbox, 12);
	gtk_widget_set_margin_end(vbox, 12);
	gtk_widget_set_margin_top(vbox, 12);
	gtk_widget_set_margin_bottom(vbox, 12);

	GtkWidget *lbl = gtk_label_new(_("Enter file URL (HTTP or HTTPS):"));
	gtk_widget_set_halign(lbl, GTK_ALIGN_START);
	gtk_box_pack_start(GTK_BOX(vbox), lbl, FALSE, FALSE, 0);

	GtkWidget *entry = gtk_entry_new();
	gtk_entry_set_placeholder_text(GTK_ENTRY(entry), "https://example.com/data.txt");
	gtk_entry_set_activates_default(GTK_ENTRY(entry), TRUE);
	gtk_box_pack_start(GTK_BOX(vbox), entry, FALSE, FALSE, 0);

	gtk_container_add(GTK_CONTAINER(content_area), vbox);
	gtk_widget_show_all(vbox);

	if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT)
	{
		const gchar *url_text = gtk_entry_get_text(GTK_ENTRY(entry));
		if (url_text && *url_text)
		{
			GError *err = NULL;
			AIAttachmentInfo *att = ai_sidekick_attachment_store_url_sync(active_conversation_id, url_text, soup_session, &err);
			if (att)
			{
				chat_panel_attach_file_id(att->id);
				db_free_attachment_info(att);
				if (attachments_panel)
				{
					populate_attachments_list_box(attachments_dialog_list_box);
					gtk_widget_show(attachments_panel);
				}
			}
			else
			{
				GtkWidget *err_dialog = gtk_message_dialog_new(parent,
				                                               GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
				                                               GTK_MESSAGE_ERROR,
				                                               GTK_BUTTONS_CLOSE,
				                                               _("Failed to download file from URL:\n%s\n\nError: %s"),
				                                               url_text, err ? err->message : _("Unknown error"));
				gtk_dialog_run(GTK_DIALOG(err_dialog));
				gtk_widget_destroy(err_dialog);
				g_clear_error(&err);
			}
		}
	}
	gtk_widget_destroy(dialog);
}

static void on_add_file_clicked(GtkButton *button, gpointer user_data)
{
	(void)user_data;
	GtkWidget *menu = gtk_menu_new();

	/* 1. Local file */
	GtkWidget *item_local = gtk_menu_item_new_with_label(_("Local file..."));
	g_signal_connect(item_local, "activate", G_CALLBACK(on_add_local_file_activated), NULL);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), item_local);

	/* 2. From URL */
	GtkWidget *item_url = gtk_menu_item_new_with_label(_("From URL..."));
	g_signal_connect(item_url, "activate", G_CALLBACK(on_add_url_activated), NULL);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), item_url);

	/* Separator */
	GtkWidget *sep = gtk_separator_menu_item_new();
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), sep);

	/* 3. Cloud Provider Placeholders */
	GtkWidget *item_gdrive = gtk_menu_item_new_with_label(_("Google Drive (coming soon)"));
	gtk_widget_set_sensitive(item_gdrive, FALSE);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), item_gdrive);

	GtkWidget *item_onedrive = gtk_menu_item_new_with_label(_("OneDrive (coming soon)"));
	gtk_widget_set_sensitive(item_onedrive, FALSE);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), item_onedrive);

	GtkWidget *item_dropbox = gtk_menu_item_new_with_label(_("Dropbox (coming soon)"));
	gtk_widget_set_sensitive(item_dropbox, FALSE);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), item_dropbox);

	gtk_widget_show_all(menu);
	g_object_set(menu, "anchor-hints",
	             (GDK_ANCHOR_FLIP_X | GDK_ANCHOR_SLIDE_X | GDK_ANCHOR_SLIDE_Y | GDK_ANCHOR_RESIZE_Y),
	             NULL);
	gtk_menu_popup_at_widget(GTK_MENU(menu), GTK_WIDGET(button),
	                         GDK_GRAVITY_NORTH_WEST, GDK_GRAVITY_SOUTH_WEST, NULL);
}

void chat_panel_send_message(const gchar *message)
{
	if (!message || !*message)
		return;

	const gchar *model_to_use = (chat_active_model && *chat_active_model) ?
	                            chat_active_model : selected_model;
	if ((!model_to_use || !*model_to_use) && ai_provider)
	{
		AIProviderConfig *p = ai_provider_find_by_name(ai_provider);
		if (p && p->selected_model)
			model_to_use = p->selected_model;
	}

	gint req_model_id = (ai_provider && *ai_provider && model_to_use && *model_to_use) ?
	                    db_get_or_create_model_id(ai_provider, model_to_use) : active_model_id;

	gchar *norm_message = ai_sidekick_normalize_math_delimiters(message);
	gint64 now_ms = g_get_real_time() / 1000;
	gchar *timestamp = ai_sidekick_format_message_timestamp(AI_ROLE_USER, now_ms, 0);

	if (active_conversation_id <= 0)
	{
		active_conversation_id = db_conversation_create("New Conversation");
		active_session_id = active_conversation_id;
		db_set_active_conversation_id(active_conversation_id);
	}
	if (active_conversation_id > 0 && req_model_id > 0)
	{
		db_conversation_set_last_model_id(active_conversation_id, req_model_id);
	}

	/* Collect selected attachments */
	GList *selected_ids = NULL;
	if (chat_selected_attachment_ids && g_hash_table_size(chat_selected_attachment_ids) > 0)
	{
		selected_ids = g_hash_table_get_keys(chat_selected_attachment_ids);
	}

	gchar *prompt_with_attachments = NULL;
	gchar *attach_list_json = NULL;

	if (selected_ids)
	{
		gchar *formatted_att = ai_sidekick_attachment_format_for_prompt(selected_ids);
		if (formatted_att)
		{
			prompt_with_attachments = g_strdup_printf("%s%s", norm_message, formatted_att);
			g_free(formatted_att);
		}

		GString *json_builder = g_string_new("[");
		gboolean first = TRUE;
		for (GList *iter = selected_ids; iter != NULL; iter = iter->next)
		{
			gint64 att_id = (gint64)(gintptr)iter->data;
			if (!first)
				g_string_append(json_builder, ", ");
			g_string_append_printf(json_builder, "%lld", (long long)att_id);
			first = FALSE;
		}
		g_string_append_c(json_builder, ']');
		attach_list_json = g_string_free(json_builder, FALSE);
	}

	const gchar *message_to_send = prompt_with_attachments ? prompt_with_attachments : norm_message;

	if (!is_ai_busy && (!request_queue || g_queue_is_empty(request_queue)))
	{
		gint64 db_id = db_message_add_user_request(active_conversation_id, norm_message, req_model_id, AI_MESSAGE_STATUS_SENT);
		if (attach_list_json)
		{
			db_message_set_attach_list(db_id, attach_list_json);
			for (GList *iter = selected_ids; iter != NULL; iter = iter->next)
			{
				gint64 att_id = (gint64)(gintptr)iter->data;
				db_attachment_commit_to_message(att_id, db_id);
			}
		}

		guint64 req_id = (guint64)db_id;
		gchar user_id[32], ai_id[32];
		g_snprintf(user_id, sizeof(user_id), "u_%" G_GUINT64_FORMAT, req_id);
		g_snprintf(ai_id, sizeof(ai_id), "a_%" G_GUINT64_FORMAT, req_id);

		if (current_viewer && current_viewer->append_user_message)
			current_viewer->append_user_message(user_id, norm_message, FALSE, timestamp);

		dispatch_ai_request(req_id, active_conversation_id, db_id, message_to_send, timestamp, ai_provider, model_to_use, req_model_id);
	}
	else
	{
		gint64 db_id = db_message_add_user_request(active_conversation_id, norm_message, req_model_id, AI_MESSAGE_STATUS_QUEUED);
		if (attach_list_json)
		{
			db_message_set_attach_list(db_id, attach_list_json);
			for (GList *iter = selected_ids; iter != NULL; iter = iter->next)
			{
				gint64 att_id = (gint64)(gintptr)iter->data;
				db_attachment_commit_to_message(att_id, db_id);
			}
		}

		guint64 req_id = (guint64)db_id;
		gchar user_id[32], ai_id[32];
		g_snprintf(user_id, sizeof(user_id), "u_%" G_GUINT64_FORMAT, req_id);
		g_snprintf(ai_id, sizeof(ai_id), "a_%" G_GUINT64_FORMAT, req_id);

		if (!request_queue)
			request_queue = g_queue_new();

		QueuedRequest *req = g_new0(QueuedRequest, 1);
		req->id = req_id;
		req->conversation_id = active_conversation_id;
		req->db_msg_id = db_id;
		req->user_id = g_strdup(user_id);
		req->ai_id = g_strdup(ai_id);
		req->message = g_strdup(message_to_send);
		req->timestamp = g_strdup(timestamp);
		req->provider = g_strdup(ai_provider);
		req->model = g_strdup(model_to_use);
		req->model_id = req_model_id;
		req->created_ts = now_ms;
		g_queue_push_tail(request_queue, req);

		if (current_viewer && current_viewer->append_user_message)
			current_viewer->append_user_message(user_id, norm_message, TRUE, timestamp);
	}

	/* Keep attachment selection active for subsequent messages unless un-selected by user */
	update_chat_attachments_tooltip();
	if (attachments_panel)
		gtk_widget_hide(attachments_panel);
	if (selected_ids)
		g_list_free(selected_ids);
	g_free(prompt_with_attachments);
	g_free(attach_list_json);

	if (history_panel)
	{
		ai_sidekick_history_panel_set_active_conversation(history_panel, active_conversation_id);
		ai_sidekick_history_panel_refresh(history_panel);
	}

	g_free(norm_message);
	g_free(timestamp);
}

void chat_panel_append_message(const gchar *text, const gchar *tag_name)
{
	gint64 now_ms = g_get_real_time() / 1000;
	gint role = (g_strcmp0(tag_name, "ai-message") == 0) ? AI_ROLE_ASSISTANT :
	            ((g_strcmp0(tag_name, "error-message") == 0) ? AI_ROLE_ERROR : AI_ROLE_USER);
	gchar *timestamp = ai_sidekick_format_message_timestamp(role, now_ms, 0);

	const gchar *cur_model = (chat_active_model && *chat_active_model) ? chat_active_model : selected_model;
	gint cur_model_id = (ai_provider && *ai_provider && cur_model && *cur_model) ?
	                    db_get_or_create_model_id(ai_provider, cur_model) : active_model_id;

	guint64 req_id = next_seq_id++;
	gchar id_str[32];
	g_snprintf(id_str, sizeof(id_str), "msg_%" G_GUINT64_FORMAT, req_id);

	if (g_strcmp0(tag_name, "ai-message") == 0)
	{
		db_message_add(active_session_id, "assistant", text, cur_model_id);
		if (current_viewer)
		{
			gchar *sender_name = db_get_model_display_name(cur_model_id);
			if (current_viewer->append_ai_placeholder)
				current_viewer->append_ai_placeholder(id_str, timestamp, sender_name ? sender_name : "AI Assistant");
			g_free(sender_name);
			if (current_viewer->finalize_ai_message)
				current_viewer->finalize_ai_message(id_str, text, FALSE);
		}
	}
	else if (g_strcmp0(tag_name, "error-message") == 0)
	{
		db_message_add(active_session_id, "error", text, cur_model_id);
		if (current_viewer)
		{
			if (current_viewer->append_ai_placeholder)
				current_viewer->append_ai_placeholder(id_str, timestamp, "Error");
			if (current_viewer->finalize_ai_message)
				current_viewer->finalize_ai_message(id_str, text, FALSE);
		}
	}
	else if (g_strcmp0(tag_name, "system-message") == 0 || g_strcmp0(tag_name, "tool-message") == 0)
	{
		db_message_add(active_session_id, (g_strcmp0(tag_name, "tool-message") == 0) ? "tool" : "system", text, cur_model_id);
		if (current_viewer)
		{
			if (current_viewer->append_ai_placeholder)
				current_viewer->append_ai_placeholder(id_str, timestamp, "System");
			if (current_viewer->finalize_ai_message)
				current_viewer->finalize_ai_message(id_str, text, FALSE);
		}
	}
	else
	{
		db_message_add(active_session_id, "user", text, cur_model_id);
		if (current_viewer && current_viewer->append_user_message)
			current_viewer->append_user_message(id_str, text, FALSE, timestamp);
	}

	g_free(timestamp);
}

/* -------------------------------------------------------------------------- */
/* Input Field Handlers & Panel Layout                                        */
/* -------------------------------------------------------------------------- */

static gint get_input_line_height(void)
{
	if (!chat_input_textview)
		return 18;

	PangoContext *context = gtk_widget_get_pango_context(chat_input_textview);
	GtkStyleContext *style = gtk_widget_get_style_context(chat_input_textview);
	PangoFontDescription *font_desc = NULL;
	gtk_style_context_get(style, gtk_widget_get_state_flags(chat_input_textview),
	                      GTK_STYLE_PROPERTY_FONT, &font_desc, NULL);
	PangoFontMetrics *metrics = font_desc ? pango_context_get_metrics(context, font_desc, pango_context_get_language(context)) : NULL;
	gint line_h = 18;
	if (metrics)
	{
		gint ascent = pango_font_metrics_get_ascent(metrics);
		gint descent = pango_font_metrics_get_descent(metrics);
		line_h = PANGO_PIXELS(ascent + descent);
		pango_font_metrics_unref(metrics);
	}
	if (font_desc)
		pango_font_description_free(font_desc);

	if (gtk_widget_get_realized(chat_input_textview))
	{
		GtkTextBuffer *buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(chat_input_textview));
		GtkTextIter start;
		gtk_text_buffer_get_start_iter(buf, &start);
		gint y = 0, h = 0;
		gtk_text_view_get_line_yrange(GTK_TEXT_VIEW(chat_input_textview), &start, &y, &h);
		if (h > line_h)
			line_h = h;
	}

	if (line_h < 12)
		line_h = 18;
	return line_h;
}

static void update_chat_input_height(GtkTextBuffer *buffer, gpointer user_data)
{
	(void)user_data;
	if (!chat_input_textview || !chat_input_scroll)
		return;

	gint line_h = get_input_line_height();

	GtkTextIter end_iter;
	gtk_text_buffer_get_end_iter(buffer, &end_iter);

	gint y = 0, h = 0;
	gtk_text_view_get_line_yrange(GTK_TEXT_VIEW(chat_input_textview), &end_iter, &y, &h);

	gint display_lines = 1;
	if (line_h > 0 && (y + h) > 0)
	{
		display_lines = (y + h + (line_h / 2)) / line_h;
	}
	gint buf_lines = gtk_text_buffer_get_line_count(buffer);
	if (buf_lines > display_lines)
		display_lines = buf_lines;
	if (display_lines < 1)
		display_lines = 1;

	guint max_lines = (chat_input_max_lines > 0) ? chat_input_max_lines : 10;
	gint lines_to_show = MIN(display_lines, (gint)max_lines);

	/* Starts at 1.5 line height, grows one-line per line: margins = 12px */
	gint margins = 12;
	gint target_h = (gint)((1.5 + (lines_to_show - 1)) * line_h) + margins;

	gint current_h = gtk_scrolled_window_get_min_content_height(GTK_SCROLLED_WINDOW(chat_input_scroll));
	if (current_h != target_h)
	{
		gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(chat_input_scroll), target_h);
	}
}

static void update_chat_input_char_count(GtkTextBuffer *buffer)
{
	if (!chat_char_count_label)
		return;

	gint char_count = gtk_text_buffer_get_char_count(buffer);
	gchar *text = NULL;
	if (chat_input_max_chars > 0)
		text = g_strdup_printf("%d/%u", char_count, chat_input_max_chars);
	else
		text = g_strdup_printf("%d", char_count);

	gtk_label_set_text(GTK_LABEL(chat_char_count_label), text);
	g_free(text);

	if (chat_input_max_chars > 0)
	{
		gchar *tip = g_strdup_printf(_("Character count: %d / %u"), char_count, chat_input_max_chars);
		gtk_widget_set_tooltip_text(chat_char_count_label, tip);
		g_free(tip);
	}
	else
	{
		gchar *tip = g_strdup_printf(_("Character count: %d (no limit)"), char_count);
		gtk_widget_set_tooltip_text(chat_char_count_label, tip);
		g_free(tip);
	}
}

static void on_chat_input_buffer_changed(GtkTextBuffer *buffer, gpointer user_data)
{
	(void)user_data;
	update_chat_input_height(buffer, NULL);
	update_chat_input_char_count(buffer);
}

static void on_chat_input_insert_text(GtkTextBuffer *buffer, GtkTextIter *location,
                                      gchar *text, gint len, gpointer user_data)
{
	(void)user_data;
	if (insert_text_in_progress || chat_input_max_chars == 0)
		return;

	gint current_chars = gtk_text_buffer_get_char_count(buffer);
	gint new_chars = (len >= 0) ? g_utf8_strlen(text, len) : g_utf8_strlen(text, -1);

	if (current_chars + new_chars > (gint)chat_input_max_chars)
	{
		gint allowed_chars = (gint)chat_input_max_chars - current_chars;
		g_signal_stop_emission_by_name(buffer, "insert-text");

		if (allowed_chars > 0)
		{
			const gchar *end = g_utf8_offset_to_pointer(text, allowed_chars);
			gint allowed_bytes = end - text;

			insert_text_in_progress = TRUE;
			gtk_text_buffer_insert(buffer, location, text, allowed_bytes);
			insert_text_in_progress = FALSE;
		}
	}
}

static void on_chat_input_size_allocate(GtkWidget *widget, GdkRectangle *allocation, gpointer user_data)
{
	(void)allocation;
	(void)user_data;
	if (GTK_IS_TEXT_VIEW(widget))
	{
		GtkTextBuffer *buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(widget));
		update_chat_input_height(buf, NULL);
	}
}

static GtkWidget *create_icon_button(const gchar *icon_name, const gchar *fallback_text, const gchar *tooltip)
{
	GtkWidget *btn = gtk_button_new();
	GtkIconTheme *icon_theme = gtk_icon_theme_get_default();
	if (icon_theme && gtk_icon_theme_has_icon(icon_theme, icon_name))
	{
		GtkWidget *icon = gtk_image_new_from_icon_name(icon_name, GTK_ICON_SIZE_BUTTON);
		gtk_button_set_image(GTK_BUTTON(btn), icon);
	}
	else
	{
		gtk_button_set_label(GTK_BUTTON(btn), fallback_text);
	}
	if (tooltip && *tooltip)
		gtk_widget_set_tooltip_text(btn, tooltip);
	return btn;
}

static GtkWidget *create_attachments_button(void)
{
	GtkWidget *btn = gtk_button_new();
	GtkWidget *att_overlay = gtk_overlay_new();
	GtkWidget *content = NULL;

	GtkIconTheme *icon_theme = gtk_icon_theme_get_default();
	if (icon_theme && gtk_icon_theme_has_icon(icon_theme, "mail-attachment-symbolic"))
		content = gtk_image_new_from_icon_name("mail-attachment-symbolic", GTK_ICON_SIZE_BUTTON);
	else
		content = gtk_label_new("@");

	gtk_container_add(GTK_CONTAINER(att_overlay), content);

	chat_btn_attachments_badge = gtk_label_new(NULL);
	gtk_style_context_add_class(gtk_widget_get_style_context(chat_btn_attachments_badge), "ai-badge");
	gtk_widget_set_halign(chat_btn_attachments_badge, GTK_ALIGN_END);
	gtk_widget_set_valign(chat_btn_attachments_badge, GTK_ALIGN_START);
	gtk_widget_set_no_show_all(chat_btn_attachments_badge, TRUE);
	gtk_overlay_add_overlay(GTK_OVERLAY(att_overlay), chat_btn_attachments_badge);
	gtk_overlay_set_overlay_pass_through(GTK_OVERLAY(att_overlay), chat_btn_attachments_badge, TRUE);

	gtk_container_add(GTK_CONTAINER(btn), att_overlay);
	gtk_widget_set_tooltip_text(btn, _("Attachments"));
	return btn;
}

static gboolean on_chat_input_key_press(GtkWidget *widget, GdkEventKey *event, gpointer user_data)
{
	(void)widget;
	(void)user_data;

	if (event->keyval == GDK_KEY_Escape)
	{
		if (attachments_panel && gtk_widget_get_visible(attachments_panel))
		{
			gtk_widget_hide(attachments_panel);
			return TRUE;
		}
	}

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
		update_chat_input_char_count(buffer);
		chat_panel_send_message(message);
	}
	g_free(message);
}

static void on_clear_chat_clicked(GtkButton *btn, gpointer user_data)
{
	(void)btn;
	(void)user_data;
	if (current_viewer && current_viewer->clear)
		current_viewer->clear();
}

static void chat_panel_restore_default_provider_and_model(void)
{
	if (default_configured_provider && *default_configured_provider)
	{
		if (g_strcmp0(ai_provider, default_configured_provider) != 0)
		{
			AIProviderConfig *p = ai_provider_find_by_name(default_configured_provider);
			if (p)
				ai_provider_activate(p);
			else
			{
				/* Not configured: without the key and host of another
				 * provider, which would be sent to this one */
				ai_provider_activate(NULL);
				ai_provider = g_strdup(default_configured_provider);
			}
		}
	}
	/* The default model, not whatever selected_model is now (e.g. after the
	 * active provider was deleted) */
	chat_panel_set_active_model(default_configured_model);
	update_chat_model_button();
}

static void chat_panel_load_active_conversation(void)
{
	if (!current_viewer || active_conversation_id <= 0)
		return;

	if (current_viewer->clear)
		current_viewer->clear();

	GList *messages = db_message_list_by_conversation(active_conversation_id);
	gint64 last_user_msg_id = 0;
	for (GList *iter = messages; iter != NULL; iter = iter->next)
	{
		AIMessageInfo *msg = (AIMessageInfo *)iter->data;
		gchar id_str[32];
		g_snprintf(id_str, sizeof(id_str), "msg_%" G_GINT64_FORMAT, msg->id);

		gchar *ts_str = ai_sidekick_format_message_timestamp(msg->role, msg->first_timestamp, msg->second_timestamp);

		if (msg->role == AI_ROLE_USER)
		{
			last_user_msg_id = msg->id;
			gboolean is_q = (msg->status == AI_MESSAGE_STATUS_QUEUED);
			if (current_viewer->append_user_message)
				current_viewer->append_user_message(id_str, msg->content ? msg->content : "", is_q, ts_str);
		}
		else if (msg->role == AI_ROLE_ASSISTANT)
		{
			gboolean aborted = (msg->status == AI_MESSAGE_STATUS_CANCELLED);
			gchar *sender_name = db_get_model_display_name(msg->ai_model_id);
			if (current_viewer->append_ai_placeholder)
				current_viewer->append_ai_placeholder(id_str, ts_str, sender_name ? sender_name : "AI Assistant");
			g_free(sender_name);
			if (current_viewer->finalize_ai_message)
				current_viewer->finalize_ai_message(id_str, msg->content ? msg->content : "", aborted);
		}
		else if (msg->role == AI_ROLE_ERROR || msg->role == 4)
		{
			if (current_viewer->append_ai_placeholder)
				current_viewer->append_ai_placeholder(id_str, ts_str, "Error");
			if (current_viewer->finalize_ai_message)
				current_viewer->finalize_ai_message(id_str, msg->content ? msg->content : "", FALSE);
		}
		else if (msg->role == AI_ROLE_TOOL || msg->role == 3 || msg->role == AI_ROLE_SYSTEM)
		{
			if (current_viewer->append_ai_placeholder)
				current_viewer->append_ai_placeholder(id_str, ts_str, "System");
			if (current_viewer->finalize_ai_message)
				current_viewer->finalize_ai_message(id_str, msg->content ? msg->content : "", FALSE);
		}

		g_free(ts_str);

		if ((guint64)msg->id >= next_seq_id)
			next_seq_id = (guint64)msg->id + 1;
	}
	db_free_message_list(messages);

	/* Restore active model and provider used in this conversation, or revert to default */
	gint conv_last_model_id = db_conversation_get_last_model_id(active_conversation_id);
	if (conv_last_model_id > 0)
	{
		AIModelInfo *minfo = db_get_model_by_id(conv_last_model_id);
		if (minfo)
		{
			AIProviderConfig *p = (minfo->provider && *minfo->provider) ?
				ai_provider_find_by_name(minfo->provider) : NULL;
			if (p)
			{
				if (g_strcmp0(minfo->provider, ai_provider) != 0)
					ai_provider_activate(p);
				chat_panel_set_active_model(minfo->model_name);
			}
			else
			{
				/* The conversation's provider was deleted */
				chat_panel_restore_default_provider_and_model();
			}
			db_free_model_info(minfo);
		}
		else
		{
			chat_panel_restore_default_provider_and_model();
		}
	}
	else
	{
		chat_panel_restore_default_provider_and_model();
	}
	update_chat_model_button();

	/* Restore attachment selection for active conversation */
	if (chat_selected_attachment_ids)
		g_hash_table_remove_all(chat_selected_attachment_ids);
	else
		chat_selected_attachment_ids = g_hash_table_new(g_direct_hash, g_direct_equal);

	/* Only attachments of this conversation, which the attachments panel
	 * lists (and can unselect): the last user message may be inherited from
	 * the conversation a branch was made from */
	GList *conv_atts = db_attachment_list_by_conversation(active_conversation_id);
	GHashTable *conv_att_ids = g_hash_table_new(g_direct_hash, g_direct_equal);
	for (GList *citer = conv_atts; citer != NULL; citer = citer->next)
	{
		AIAttachmentInfo *ainfo = (AIAttachmentInfo *)citer->data;
		if (ainfo)
			g_hash_table_add(conv_att_ids, GINT_TO_POINTER((gint)ainfo->id));
	}

	if (last_user_msg_id > 0)
	{
		GList *att_ids = db_message_get_attachment_ids(last_user_msg_id);
		for (GList *aiter = att_ids; aiter != NULL; aiter = aiter->next)
		{
			gint64 *aid_ptr = (gint64 *)aiter->data;
			if (aid_ptr && g_hash_table_contains(conv_att_ids, GINT_TO_POINTER((gint)*aid_ptr)))
				g_hash_table_add(chat_selected_attachment_ids, GINT_TO_POINTER((gint)*aid_ptr));
		}
		g_list_free_full(att_ids, g_free);
	}
	g_hash_table_destroy(conv_att_ids);

	/* Also include any newly added uncommitted attachments in this conversation */
	for (GList *citer = conv_atts; citer != NULL; citer = citer->next)
	{
		AIAttachmentInfo *ainfo = (AIAttachmentInfo *)citer->data;
		if (ainfo && ainfo->message_id == 0)
			g_hash_table_add(chat_selected_attachment_ids, GINT_TO_POINTER((gint)ainfo->id));
	}
	db_free_attachment_list(conv_atts);

	update_chat_attachments_tooltip();
	refresh_attachments_dialog_if_open();

	/* Ensure next_seq_id is odd for next user request */
	if ((next_seq_id % 2) == 0)
		next_seq_id++;
}

static void on_new_chat_clicked(GtkButton *btn, gpointer user_data)
{
	(void)btn;
	(void)user_data;

	if (request_queue && !g_queue_is_empty(request_queue))
	{
		guint q_len = g_queue_get_length(request_queue);
		GtkWidget *toplevel = ai_chat_panel ? gtk_widget_get_toplevel(ai_chat_panel) : NULL;
		GtkWindow *parent = GTK_IS_WINDOW(toplevel) ? GTK_WINDOW(toplevel) : NULL;

		GtkWidget *dialog = gtk_message_dialog_new(parent,
		                                           GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
		                                           GTK_MESSAGE_QUESTION,
		                                           GTK_BUTTONS_NONE,
		                                           _("There are %u queued request(s) in this chat."), q_len);
		gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(dialog),
		                                         _("Would you like to finish them in the background, or cancel them?"));

		gtk_dialog_add_button(GTK_DIALOG(dialog), _("Finish in Background"), 1);
		gtk_dialog_add_button(GTK_DIALOG(dialog), _("Cancel Queued"), 2);
		gtk_dialog_add_button(GTK_DIALOG(dialog), _("Cancel"), GTK_RESPONSE_CANCEL);
		gtk_dialog_set_default_response(GTK_DIALOG(dialog), 1);

		gint resp = gtk_dialog_run(GTK_DIALOG(dialog));
		gtk_widget_destroy(dialog);

		if (resp == GTK_RESPONSE_CANCEL || resp == GTK_RESPONSE_DELETE_EVENT)
		{
			/* Do not create new chat */
			return;
		}
		else if (resp == 2)
		{
			/* Cancel queued requests */
			while (!g_queue_is_empty(request_queue))
			{
				QueuedRequest *req = (QueuedRequest *)g_queue_pop_head(request_queue);
				if (req)
				{
					if (req->db_msg_id > 0)
						db_message_update_status(req->db_msg_id, AI_MESSAGE_STATUS_CANCELLED);
					queued_request_free(req);
				}
			}
		}
		/* resp == 1 ("Finish in Background"): keep requests in request_queue */
	}

	/* Create brand new conversation in DB, without a model of its own
	 * until a message is sent or a model chosen (it follows the defaults;
	 * db_conversation_create() records the previous chat's model) */
	active_conversation_id = db_conversation_create("New Conversation");
	db_conversation_set_last_model_id(active_conversation_id, 0);
	active_session_id = active_conversation_id;
	db_set_active_conversation_id(active_conversation_id);

	/* Revert provider and model back to default configured for new chat */
	chat_panel_restore_default_provider_and_model();

	/* Clear current viewer UI */
	if (current_viewer && current_viewer->clear)
		current_viewer->clear();

	/* Reset next_seq_id to 1 */
	next_seq_id = 1;

	/* Clear pending attachment selections and hide attachment panel */
	if (chat_selected_attachment_ids)
		g_hash_table_remove_all(chat_selected_attachment_ids);
	update_chat_attachments_tooltip();
	if (attachments_panel)
		gtk_widget_hide(attachments_panel);

	if (history_panel)
	{
		ai_sidekick_history_panel_set_active_conversation(history_panel, active_conversation_id);
		ai_sidekick_history_panel_refresh(history_panel);
	}
}

static void on_hide_thoughts_toggled(GtkToggleButton *btn, gpointer user_data)
{
	(void)user_data;
	gboolean hide = gtk_toggle_button_get_active(btn);
	if (current_viewer && current_viewer->set_hide_thoughts)
		current_viewer->set_hide_thoughts(hide);
}

static void on_export_as_markdown(GtkMenuItem *item, gpointer user_data)
{
	(void)item;
	(void)user_data;
	GtkWidget *toplevel = ai_chat_panel ? gtk_widget_get_toplevel(ai_chat_panel) : NULL;
	GtkWindow *parent = GTK_IS_WINDOW(toplevel) ? GTK_WINDOW(toplevel) : NULL;
	gint64 conv_id = active_conversation_id > 0 ? active_conversation_id : db_get_active_conversation_id();
	if (conv_id <= 0)
	{
		GtkWidget *dlg = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL, GTK_MESSAGE_INFO, GTK_BUTTONS_OK,
		                                        _("No active conversation to export."));
		gtk_dialog_run(GTK_DIALOG(dlg));
		gtk_widget_destroy(dlg);
		return;
	}
	ai_sidekick_export_conversation_to_file(parent, conv_id, "md");
}

static void on_export_as_html(GtkMenuItem *item, gpointer user_data)
{
	(void)item;
	(void)user_data;
	GtkWidget *toplevel = ai_chat_panel ? gtk_widget_get_toplevel(ai_chat_panel) : NULL;
	GtkWindow *parent = GTK_IS_WINDOW(toplevel) ? GTK_WINDOW(toplevel) : NULL;
	gint64 conv_id = active_conversation_id > 0 ? active_conversation_id : db_get_active_conversation_id();
	if (conv_id <= 0)
	{
		GtkWidget *dlg = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL, GTK_MESSAGE_INFO, GTK_BUTTONS_OK,
		                                        _("No active conversation to export."));
		gtk_dialog_run(GTK_DIALOG(dlg));
		gtk_widget_destroy(dlg);
		return;
	}
	ai_sidekick_export_conversation_to_file(parent, conv_id, "html");
}

static void on_export_clicked(GtkButton *btn, gpointer user_data)
{
	(void)user_data;
	GtkWidget *menu = gtk_menu_new();

	GtkWidget *item_md = gtk_menu_item_new_with_label(_("Export as Markdown (.md)..."));
	g_signal_connect(item_md, "activate", G_CALLBACK(on_export_as_markdown), NULL);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), item_md);

	GtkWidget *item_html = gtk_menu_item_new_with_label(_("Export as HTML (.html)..."));
	g_signal_connect(item_html, "activate", G_CALLBACK(on_export_as_html), NULL);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), item_html);

	gtk_widget_show_all(menu);
	gtk_menu_popup_at_widget(GTK_MENU(menu), GTK_WIDGET(btn), GDK_GRAVITY_SOUTH_WEST, GDK_GRAVITY_NORTH_WEST, NULL);
}

static void closure_free_data(gpointer data, GClosure *closure)
{
	(void)closure;
	g_free(data);
}

static gchar *format_jump_menu_label(const gchar *text)
{
	if (!text || !*text)
		return g_strdup(_("(Empty message)"));

	/* Skip leading whitespace */
	const gchar *p = text;
	while (*p && g_ascii_isspace(*p))
		p++;

	if (!*p)
		return g_strdup(_("(Empty message)"));

	/* Normalize whitespace (collapse multiple spaces/newlines/tabs to single space) */
	GString *res = g_string_new("");
	gboolean in_space = FALSE;
	const gchar *iter = p;
	while (*iter)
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

	gchar *cleaned = g_string_free(res, FALSE);
	g_strstrip(cleaned);

	if (!*cleaned)
	{
		g_free(cleaned);
		return g_strdup(_("(Empty message)"));
	}

	glong char_count = g_utf8_strlen(cleaned, -1);
	if (char_count > 36)
	{
		gchar *end_ptr = g_utf8_offset_to_pointer(cleaned, 36);
		gchar *truncated = g_strndup(cleaned, end_ptr - cleaned);
		g_strstrip(truncated);
		gchar *result = g_strdup_printf("%s...", truncated);
		g_free(truncated);
		g_free(cleaned);
		return result;
	}

	return cleaned;
}

static void on_jump_to_item_activated(GtkMenuItem *item, gpointer user_data)
{
	(void)item;
	const gchar *id_str = (const gchar *)user_data;
	if (id_str && current_viewer && current_viewer->focus_message)
	{
		current_viewer->focus_message(id_str, FALSE);
	}
}

static void on_jump_to_clicked(GtkButton *btn, gpointer user_data)
{
	(void)user_data;
	GtkWidget *menu = gtk_menu_new();

	GList *messages = NULL;
	if (current_viewer && current_viewer->get_user_messages)
	{
		messages = current_viewer->get_user_messages();
	}

	if (!messages)
	{
		GtkWidget *item = gtk_menu_item_new_with_label(_("No user messages"));
		gtk_widget_set_sensitive(item, FALSE);
		gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
	}
	else
	{
		for (GList *l = messages; l != NULL; l = l->next)
		{
			AiViewerUserMessage *um = (AiViewerUserMessage *)l->data;
			if (!um)
				continue;

			gchar *label = format_jump_menu_label(um->text);
			GtkWidget *item = gtk_menu_item_new_with_label(label);
			g_free(label);

			if (um->text && *um->text)
				gtk_widget_set_tooltip_text(item, um->text);

			g_signal_connect_data(item, "activate", G_CALLBACK(on_jump_to_item_activated),
			                      g_strdup(um->id_str), closure_free_data, 0);
			gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
		}
		ai_sidekick_free_user_messages(messages);
	}

	gtk_widget_show_all(menu);
	gtk_menu_popup_at_widget(GTK_MENU(menu), GTK_WIDGET(btn),
	                         GDK_GRAVITY_SOUTH_WEST, GDK_GRAVITY_NORTH_WEST, NULL);
}

static gchar *format_branch_menu_label(int turn_idx, const gchar *text)
{
	gchar *preview = format_jump_menu_label(text);
	gchar *res = g_strdup_printf("Turn %d: %s", turn_idx, preview);
	g_free(preview);
	return res;
}

static void on_branch_latest_activated(GtkMenuItem *item, gpointer user_data)
{
	(void)item;
	(void)user_data;
	gint64 new_conv_id = db_conversation_branch(active_conversation_id, 0, NULL);
	if (new_conv_id > 0)
	{
		db_set_active_conversation_id(new_conv_id);
		chat_panel_load_active_conversation();
		if (history_panel)
		{
			ai_sidekick_history_panel_refresh(history_panel);
			ai_sidekick_history_panel_set_active_conversation(history_panel, new_conv_id);
		}
	}
}

static void on_branch_turn_activated(GtkMenuItem *item, gpointer user_data)
{
	(void)item;
	const gchar *id_str = (const gchar *)user_data;
	if (!id_str)
		return;

	gint64 msg_id = 0;
	if (g_str_has_prefix(id_str, "msg_"))
		msg_id = g_ascii_strtoll(id_str + 4, NULL, 10);
	else if (g_str_has_prefix(id_str, "u_") || g_str_has_prefix(id_str, "a_"))
		msg_id = g_ascii_strtoll(id_str + 2, NULL, 10);
	else
		msg_id = g_ascii_strtoll(id_str, NULL, 10);

	gint64 turn_end_id = db_message_get_turn_end_id(msg_id);
	gint64 new_conv_id = db_conversation_branch(active_conversation_id, turn_end_id, NULL);
	if (new_conv_id > 0)
	{
		db_set_active_conversation_id(new_conv_id);
		active_conversation_id = new_conv_id;
		active_session_id = new_conv_id;
		chat_panel_load_active_conversation();
		if (history_panel)
		{
			ai_sidekick_history_panel_refresh(history_panel);
			ai_sidekick_history_panel_set_active_conversation(history_panel, new_conv_id);
		}
	}
}

static void on_in_message_branch_activated(GtkMenuItem *item, gpointer user_data)
{
	(void)item;
	gint64 turn_end_id = GPOINTER_TO_INT(user_data);
	if (active_conversation_id <= 0 || turn_end_id <= 0)
		return;

	gint64 new_conv_id = db_conversation_branch(active_conversation_id, turn_end_id, NULL);
	if (new_conv_id > 0)
	{
		db_set_active_conversation_id(new_conv_id);
		active_conversation_id = new_conv_id;
		active_session_id = new_conv_id;
		chat_panel_load_active_conversation();
		if (history_panel)
		{
			ai_sidekick_history_panel_refresh(history_panel);
			ai_sidekick_history_panel_set_active_conversation(history_panel, new_conv_id);
		}
	}
}

static void on_in_message_switch_activated(GtkMenuItem *item, gpointer user_data)
{
	(void)item;
	gint64 target_conv_id = GPOINTER_TO_INT(user_data);
	if (target_conv_id > 0 && target_conv_id != active_conversation_id)
	{
		db_set_active_conversation_id(target_conv_id);
		active_conversation_id = target_conv_id;
		active_session_id = target_conv_id;
		chat_panel_load_active_conversation();
		if (history_panel)
		{
			ai_sidekick_history_panel_refresh(history_panel);
			ai_sidekick_history_panel_set_active_conversation(history_panel, target_conv_id);
		}
	}
}

gint ai_sidekick_chat_get_message_branch_count(const gchar *id_str)
{
	if (!id_str || !*id_str)
		return 0;

	gint64 msg_id = 0;
	if (g_str_has_prefix(id_str, "msg_"))
		msg_id = g_ascii_strtoll(id_str + 4, NULL, 10);
	else if (g_str_has_prefix(id_str, "u_") || g_str_has_prefix(id_str, "a_"))
		msg_id = g_ascii_strtoll(id_str + 2, NULL, 10);
	else
		msg_id = g_ascii_strtoll(id_str, NULL, 10);

	if (msg_id <= 0)
		return 0;

	return db_message_get_branch_count(msg_id, active_conversation_id);
}

void ai_sidekick_chat_show_message_branch_menu(GtkWidget *anchor_btn, const gchar *id_str)
{
	if (!anchor_btn || !id_str || !*id_str)
		return;

	gint64 msg_id = 0;
	if (g_str_has_prefix(id_str, "msg_"))
		msg_id = g_ascii_strtoll(id_str + 4, NULL, 10);
	else if (g_str_has_prefix(id_str, "u_") || g_str_has_prefix(id_str, "a_"))
		msg_id = g_ascii_strtoll(id_str + 2, NULL, 10);
	else
		msg_id = g_ascii_strtoll(id_str, NULL, 10);

	if (msg_id <= 0)
		return;

	gint64 turn_end_id = db_message_get_turn_end_id(msg_id);
	if (turn_end_id <= 0)
		turn_end_id = msg_id;

	GtkWidget *menu = gtk_menu_new();

	/* Top command: 🌿 Branch from this turn */
	GtkWidget *branch_item = gtk_menu_item_new_with_label(_("🌿 Branch from this turn"));
	gtk_widget_set_tooltip_text(branch_item, _("Create a new branch starting from this turn"));
	g_signal_connect_data(branch_item, "activate", G_CALLBACK(on_in_message_branch_activated),
	                      GINT_TO_POINTER(turn_end_id), NULL, 0);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), branch_item);

	/* Switch branches list (parent if exists, child branches, excluding active conversation) */
	GList *targets = db_conversation_get_branch_targets(turn_end_id, active_conversation_id);
	if (targets)
	{
		GtkWidget *sep = gtk_separator_menu_item_new();
		gtk_menu_shell_append(GTK_MENU_SHELL(menu), sep);

		for (GList *l = targets; l != NULL; l = l->next)
		{
			AIConversationBranchTarget *t = (AIConversationBranchTarget *)l->data;
			if (!t)
				continue;

			gchar *label = NULL;
			if (t->is_parent)
				label = g_strdup_printf(_("↰ Parent: %s"), t->title ? t->title : _("Original"));
			else
				label = g_strdup_printf(_("↳ Branch: %s"), t->title ? t->title : _("Branch"));

			GtkWidget *target_item = gtk_menu_item_new_with_label(label);
			g_free(label);

			g_signal_connect_data(target_item, "activate", G_CALLBACK(on_in_message_switch_activated),
			                      GINT_TO_POINTER(t->id), NULL, 0);
			gtk_menu_shell_append(GTK_MENU_SHELL(menu), target_item);
		}
		db_free_branch_targets(targets);
	}

	gtk_widget_show_all(menu);
	gtk_menu_popup_at_widget(GTK_MENU(menu), anchor_btn,
	                         GDK_GRAVITY_SOUTH_WEST, GDK_GRAVITY_NORTH_WEST, NULL);
}

static void on_branch_clicked(GtkButton *btn, gpointer user_data)
{
	(void)user_data;
	GtkWidget *menu = gtk_menu_new();

	/* Top item: Branch from latest response */
	GtkWidget *latest_item = gtk_menu_item_new_with_label(_("🌿 Branch from latest response"));
	gtk_widget_set_tooltip_text(latest_item, _("Fork conversation after the latest response"));
	g_signal_connect(latest_item, "activate", G_CALLBACK(on_branch_latest_activated), NULL);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), latest_item);

	GtkWidget *sep = gtk_separator_menu_item_new();
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), sep);

	/* Turns list */
	GList *messages = NULL;
	if (current_viewer && current_viewer->get_user_messages)
	{
		messages = current_viewer->get_user_messages();
	}

	if (!messages)
	{
		GtkWidget *item = gtk_menu_item_new_with_label(_("No turns to branch from"));
		gtk_widget_set_sensitive(item, FALSE);
		gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
	}
	else
	{
		int turn_idx = 1;
		for (GList *l = messages; l != NULL; l = l->next, turn_idx++)
		{
			AiViewerUserMessage *um = (AiViewerUserMessage *)l->data;
			if (!um)
				continue;

			gchar *label = format_branch_menu_label(turn_idx, um->text);
			GtkWidget *item = gtk_menu_item_new_with_label(label);
			g_free(label);

			if (um->text && *um->text)
				gtk_widget_set_tooltip_text(item, um->text);

			g_signal_connect_data(item, "activate", G_CALLBACK(on_branch_turn_activated),
			                      g_strdup(um->id_str), closure_free_data, 0);
			gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
		}
		ai_sidekick_free_user_messages(messages);
	}

	gtk_widget_show_all(menu);
	gtk_menu_popup_at_widget(GTK_MENU(menu), GTK_WIDGET(btn),
	                         GDK_GRAVITY_SOUTH_WEST, GDK_GRAVITY_NORTH_WEST, NULL);
}

static void on_menu_collapse_user_activated(GtkMenuItem *item, gpointer user_data)
{
	(void)item;
	(void)user_data;
	if (current_viewer && current_viewer->collapse_all_user)
		current_viewer->collapse_all_user(TRUE);
}

static void on_menu_expand_user_activated(GtkMenuItem *item, gpointer user_data)
{
	(void)item;
	(void)user_data;
	if (current_viewer && current_viewer->collapse_all_user)
		current_viewer->collapse_all_user(FALSE);
}

static void on_menu_collapse_ai_activated(GtkMenuItem *item, gpointer user_data)
{
	(void)item;
	(void)user_data;
	if (current_viewer && current_viewer->collapse_all_ai)
		current_viewer->collapse_all_ai(TRUE);
}

static void on_menu_expand_ai_activated(GtkMenuItem *item, gpointer user_data)
{
	(void)item;
	(void)user_data;
	if (current_viewer && current_viewer->collapse_all_ai)
		current_viewer->collapse_all_ai(FALSE);
}

static void on_menu_collapse_thought_activated(GtkMenuItem *item, gpointer user_data)
{
	(void)item;
	(void)user_data;
	if (current_viewer && current_viewer->collapse_all_thoughts)
		current_viewer->collapse_all_thoughts(TRUE);
}

static void on_menu_expand_thought_activated(GtkMenuItem *item, gpointer user_data)
{
	(void)item;
	(void)user_data;
	if (current_viewer && current_viewer->collapse_all_thoughts)
		current_viewer->collapse_all_thoughts(FALSE);
}

static void on_menu_browser_view_activated(GtkMenuItem *item, gpointer user_data)
{
	(void)item;
	(void)user_data;
	ai_sidekick_chat_open_browser(NULL, TRUE);
}

static void on_hamburger_menu_clicked(GtkButton *btn, gpointer user_data)
{
	(void)user_data;
	GtkWidget *menu = gtk_menu_new();

	/* Collapse submenu */
	GtkWidget *collapse_item = gtk_menu_item_new_with_label(_("Collapse"));
	GtkWidget *collapse_submenu = gtk_menu_new();

	GtkWidget *c_user = gtk_menu_item_new_with_label(_("User Message"));
	g_signal_connect(c_user, "activate", G_CALLBACK(on_menu_collapse_user_activated), NULL);
	gtk_menu_shell_append(GTK_MENU_SHELL(collapse_submenu), c_user);

	GtkWidget *c_ai = gtk_menu_item_new_with_label(_("AI Message"));
	g_signal_connect(c_ai, "activate", G_CALLBACK(on_menu_collapse_ai_activated), NULL);
	gtk_menu_shell_append(GTK_MENU_SHELL(collapse_submenu), c_ai);

	GtkWidget *c_thought = gtk_menu_item_new_with_label(_("AI Thought"));
	g_signal_connect(c_thought, "activate", G_CALLBACK(on_menu_collapse_thought_activated), NULL);
	gtk_menu_shell_append(GTK_MENU_SHELL(collapse_submenu), c_thought);

	gtk_menu_item_set_submenu(GTK_MENU_ITEM(collapse_item), collapse_submenu);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), collapse_item);

	/* Expand submenu */
	GtkWidget *expand_item = gtk_menu_item_new_with_label(_("Expand"));
	GtkWidget *expand_submenu = gtk_menu_new();

	GtkWidget *e_user = gtk_menu_item_new_with_label(_("User Message"));
	g_signal_connect(e_user, "activate", G_CALLBACK(on_menu_expand_user_activated), NULL);
	gtk_menu_shell_append(GTK_MENU_SHELL(expand_submenu), e_user);

	GtkWidget *e_ai = gtk_menu_item_new_with_label(_("AI Message"));
	g_signal_connect(e_ai, "activate", G_CALLBACK(on_menu_expand_ai_activated), NULL);
	gtk_menu_shell_append(GTK_MENU_SHELL(expand_submenu), e_ai);

	GtkWidget *e_thought = gtk_menu_item_new_with_label(_("AI Thought"));
	g_signal_connect(e_thought, "activate", G_CALLBACK(on_menu_expand_thought_activated), NULL);
	gtk_menu_shell_append(GTK_MENU_SHELL(expand_submenu), e_thought);

	gtk_menu_item_set_submenu(GTK_MENU_ITEM(expand_item), expand_submenu);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), expand_item);

	/* Gray out 'AI Thought' if Chat-level 'Hide Thoughts' is checked */
	gboolean hide_thoughts = FALSE;
	if (hide_thoughts_chk && GTK_IS_TOGGLE_BUTTON(hide_thoughts_chk))
		hide_thoughts = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(hide_thoughts_chk));

	if (hide_thoughts)
	{
		gtk_widget_set_sensitive(c_thought, FALSE);
		gtk_widget_set_sensitive(e_thought, FALSE);
	}

	/* Separator */
	GtkWidget *sep = gtk_separator_menu_item_new();
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), sep);

	/* Browser view */
	GtkWidget *browser_item = gtk_menu_item_new_with_label(_("Browser View"));
	g_signal_connect(browser_item, "activate", G_CALLBACK(on_menu_browser_view_activated), NULL);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), browser_item);

	gtk_widget_show_all(menu);
	gtk_menu_popup_at_widget(GTK_MENU(menu), GTK_WIDGET(btn),
	                         GDK_GRAVITY_SOUTH_EAST, GDK_GRAVITY_NORTH_EAST, NULL);
}

static void on_paned_position_changed(GObject *gobject, GParamSpec *pspec, gpointer user_data)
{
	(void)pspec;
	(void)user_data;
	GtkPaned *paned = GTK_PANED(gobject);
	gint pos = gtk_paned_get_position(paned);
	if (history_pin_mode == AI_HISTORY_PIN_SIDE)
	{
		if (pos >= 120)
		{
			history_side_width = pos;
			save_config();
		}
	}
	else if (history_pin_mode == AI_HISTORY_PIN_TOP)
	{
		if (pos >= 80)
		{
			history_top_height = pos;
			save_config();
		}
	}
}

static void chat_panel_apply_pin_mode_internal(AIHistoryPinMode mode, gboolean present_window)
{
	history_pin_mode = (gint)mode;
	if (mode == AI_HISTORY_PIN_SIDE || mode == AI_HISTORY_PIN_TOP)
		history_is_open = TRUE;
	else
		history_is_open = present_window;
	save_config();

	if (!root_container || !chat_vbox || !history_panel)
		return;

	ai_sidekick_history_panel_set_pin_mode(history_panel, mode);

	GtkWidget *history_widget = ai_sidekick_history_panel_get_widget(history_panel);
	if (!history_widget)
		return;

	GtkWidget *toplevel = ai_chat_panel ? gtk_widget_get_toplevel(ai_chat_panel) : NULL;
	GtkWindow *parent = GTK_IS_WINDOW(toplevel) ? GTK_WINDOW(toplevel) : NULL;

	/* Ref both child widgets before re-parenting */
	g_object_ref(chat_vbox);
	g_object_ref(history_widget);

	/* Remove from current parents */
	GtkWidget *chat_p = gtk_widget_get_parent(chat_vbox);
	if (chat_p)
		gtk_container_remove(GTK_CONTAINER(chat_p), chat_vbox);

	GtkWidget *hist_p = gtk_widget_get_parent(history_widget);
	if (hist_p)
		gtk_container_remove(GTK_CONTAINER(hist_p), history_widget);

	/* If an existing paned exists in root_container, destroy it */
	if (current_paned)
	{
		g_signal_handlers_disconnect_by_func(current_paned, G_CALLBACK(on_paned_position_changed), NULL);
		gtk_widget_destroy(current_paned);
		current_paned = NULL;
	}

	if (mode == AI_HISTORY_PIN_SIDE)
	{
		ai_sidekick_history_hide_modal(history_panel);
		ai_sidekick_history_hide_float(history_panel);
		ai_sidekick_history_hide_detached(history_panel);

		current_paned = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
		gtk_paned_pack1(GTK_PANED(current_paned), history_widget, FALSE, FALSE);
		gtk_paned_pack2(GTK_PANED(current_paned), chat_vbox, TRUE, TRUE);
		gtk_paned_set_position(GTK_PANED(current_paned), history_side_width);
		g_signal_connect(current_paned, "notify::position", G_CALLBACK(on_paned_position_changed), NULL);
		gtk_box_pack_start(GTK_BOX(root_container), current_paned, TRUE, TRUE, 0);
		ai_sidekick_history_panel_refresh(history_panel);
	}
	else if (mode == AI_HISTORY_PIN_TOP)
	{
		ai_sidekick_history_hide_modal(history_panel);
		ai_sidekick_history_hide_float(history_panel);
		ai_sidekick_history_hide_detached(history_panel);

		current_paned = gtk_paned_new(GTK_ORIENTATION_VERTICAL);
		gtk_paned_pack1(GTK_PANED(current_paned), history_widget, FALSE, FALSE);
		gtk_paned_pack2(GTK_PANED(current_paned), chat_vbox, TRUE, TRUE);
		gtk_paned_set_position(GTK_PANED(current_paned), history_top_height);
		g_signal_connect(current_paned, "notify::position", G_CALLBACK(on_paned_position_changed), NULL);
		gtk_box_pack_start(GTK_BOX(root_container), current_paned, TRUE, TRUE, 0);
		ai_sidekick_history_panel_refresh(history_panel);
	}
	else if (mode == AI_HISTORY_PIN_FLOAT)
	{
		ai_sidekick_history_hide_modal(history_panel);
		ai_sidekick_history_hide_detached(history_panel);
		gtk_box_pack_start(GTK_BOX(root_container), chat_vbox, TRUE, TRUE, 0);
		if (present_window)
			ai_sidekick_history_show_float(history_panel, parent);
	}
	else if (mode == AI_HISTORY_PIN_DETACHED)
	{
		ai_sidekick_history_hide_modal(history_panel);
		ai_sidekick_history_hide_float(history_panel);
		gtk_box_pack_start(GTK_BOX(root_container), chat_vbox, TRUE, TRUE, 0);
		if (present_window)
			ai_sidekick_history_show_detached(history_panel);
	}
	else /* AI_HISTORY_PIN_MODAL */
	{
		ai_sidekick_history_hide_float(history_panel);
		ai_sidekick_history_hide_detached(history_panel);
		gtk_box_pack_start(GTK_BOX(root_container), chat_vbox, TRUE, TRUE, 0);
		if (present_window)
			ai_sidekick_history_show_modal(history_panel, parent);
	}

	g_object_unref(chat_vbox);
	g_object_unref(history_widget);

	gtk_widget_show_all(root_container);
}

static void chat_panel_apply_pin_mode(AIHistoryPinMode mode)
{
	chat_panel_apply_pin_mode_internal(mode, FALSE);
}

static void on_history_conversation_selected(gint64 conversation_id, gpointer user_data)
{
	(void)user_data;
	if (conversation_id <= 0)
		return;

	active_conversation_id = conversation_id;
	active_session_id = conversation_id;
	db_set_active_conversation_id(conversation_id);
	chat_panel_load_active_conversation();

	if (history_panel)
		ai_sidekick_history_panel_set_active_conversation(history_panel, conversation_id);

	if (chat_input_textview)
		gtk_widget_grab_focus(chat_input_textview);
}

static void on_history_message_selected(gint64 conversation_id, gint64 message_id,
                                        gboolean uncollapse_thoughts, gpointer user_data)
{
	(void)user_data;
	if (conversation_id <= 0)
		return;

	gboolean reload_needed = (conversation_id != active_conversation_id);
	active_conversation_id = conversation_id;
	active_session_id = conversation_id;
	db_set_active_conversation_id(conversation_id);

	if (reload_needed)
	{
		chat_panel_load_active_conversation();
	}

	if (history_panel)
		ai_sidekick_history_panel_set_active_conversation(history_panel, conversation_id);

	if (message_id > 0 && current_viewer && current_viewer->focus_message)
	{
		gchar id_str[32];
		g_snprintf(id_str, sizeof(id_str), "msg_%" G_GINT64_FORMAT, message_id);
		current_viewer->focus_message(id_str, uncollapse_thoughts);
	}

	if (chat_input_textview)
		gtk_widget_grab_focus(chat_input_textview);
}

static void on_history_new_conversation(gpointer user_data)
{
	(void)user_data;
	on_new_chat_clicked(NULL, NULL);
	if (chat_input_textview)
		gtk_widget_grab_focus(chat_input_textview);
}

static void on_history_pin_mode_changed(AIHistoryPinMode mode, gpointer user_data)
{
	(void)user_data;
	history_is_open = TRUE;
	chat_panel_apply_pin_mode_internal(mode, TRUE);
}

gboolean chat_panel_is_history_open(void)
{
	if (!history_panel)
		return FALSE;

	if (history_pin_mode == AI_HISTORY_PIN_MODAL)
		return ai_sidekick_history_is_modal_visible(history_panel);
	else if (history_pin_mode == AI_HISTORY_PIN_FLOAT)
		return ai_sidekick_history_is_float_visible(history_panel);
	else if (history_pin_mode == AI_HISTORY_PIN_DETACHED)
		return ai_sidekick_history_is_detached_visible(history_panel);
	else
		return (current_paned != NULL);
}

void chat_panel_open_history(void)
{
	if (!history_panel)
		return;

	history_is_open = TRUE;
	chat_panel_apply_pin_mode_internal((AIHistoryPinMode)history_pin_mode, TRUE);
}

void chat_panel_close_history(void)
{
	history_is_open = FALSE;
	save_config();

	if (history_panel)
	{
		ai_sidekick_history_hide_modal(history_panel);
		ai_sidekick_history_hide_float(history_panel);
		ai_sidekick_history_hide_detached(history_panel);
	}

	if (current_paned)
	{
		g_signal_handlers_disconnect_by_func(current_paned, G_CALLBACK(on_paned_position_changed), NULL);

		GtkWidget *history_widget = history_panel ? ai_sidekick_history_panel_get_widget(history_panel) : NULL;

		g_object_ref(chat_vbox);
		if (history_widget)
			g_object_ref(history_widget);

		GtkWidget *p1 = gtk_widget_get_parent(chat_vbox);
		if (p1)
			gtk_container_remove(GTK_CONTAINER(p1), chat_vbox);

		if (history_widget)
		{
			GtkWidget *p2 = gtk_widget_get_parent(history_widget);
			if (p2)
				gtk_container_remove(GTK_CONTAINER(p2), history_widget);
		}

		gtk_widget_destroy(current_paned);
		current_paned = NULL;

		if (root_container && chat_vbox)
			gtk_box_pack_start(GTK_BOX(root_container), chat_vbox, TRUE, TRUE, 0);

		g_object_unref(chat_vbox);
		if (history_widget)
			g_object_unref(history_widget);

		if (root_container)
			gtk_widget_show_all(root_container);
	}
}

static void on_history_close_clicked(gpointer user_data)
{
	(void)user_data;
	chat_panel_close_history();
}

static void on_history_button_clicked(GtkButton *btn, gpointer user_data)
{
	(void)btn;
	(void)user_data;
	if (chat_panel_is_history_open())
		chat_panel_close_history();
	else
		chat_panel_open_history();
}

AIHistoryPanel *chat_panel_get_history_panel(void)
{
	return history_panel;
}

void chat_panel_set_history_pin_mode(gint mode)
{
	if (mode >= 0 && mode <= 4)
		chat_panel_apply_pin_mode((AIHistoryPinMode)mode);
}

typedef struct {
	gchar *provider_name;
	gchar *model_name;
} ChatModelSelectData;

static void chat_model_select_data_free(gpointer user_data)
{
	ChatModelSelectData *d = (ChatModelSelectData *)user_data;
	if (d)
	{
		g_free(d->provider_name);
		g_free(d->model_name);
		g_free(d);
	}
}

static void on_chat_model_selected(GtkMenuItem *item, gpointer user_data)
{
	if (!gtk_check_menu_item_get_active(GTK_CHECK_MENU_ITEM(item)))
		return;

	ChatModelSelectData *data = (ChatModelSelectData *)user_data;
	if (!data)
		return;

	if (data->provider_name && *data->provider_name &&
	    g_strcmp0(data->provider_name, ai_provider) != 0)
	{
		AIProviderConfig *p = ai_provider_find_by_name(data->provider_name);
		if (p)
			ai_provider_activate(p);
	}

	chat_panel_set_active_model(data->model_name);

	/* Save this provider & model as the conversation's last-used model */
	if (active_conversation_id > 0 && ai_provider && data->model_name)
	{
		gint m_id = db_get_or_create_model_id(ai_provider, data->model_name);
		if (m_id > 0)
			db_conversation_set_last_model_id(active_conversation_id, m_id);
	}
}

static void on_chat_model_button_clicked(GtkButton *btn, gpointer user_data)
{
	(void)user_data;

	gint active_provs = 0;
	gint total_enabled = chat_count_enabled_models_across_providers(&active_provs);
	if (total_enabled <= 1)
		return;

	GtkWidget *menu = gtk_menu_new();
	GSList *group = NULL;

	const gchar *current_model = (chat_active_model && *chat_active_model) ?
	                             chat_active_model : selected_model;
	const gchar *current_prov = ai_provider;

	gboolean show_headers = (active_provs > 1 || (provider_configs && g_list_length(provider_configs) > 1));
	gboolean first_prov = TRUE;

	GList *prov_list = provider_configs;
	GList *fallback_list = NULL;
	if (!prov_list)
	{
		AIProviderConfig *p = ai_provider_find_by_name(ai_provider);
		if (p && p->check_passed)
		{
			fallback_list = g_list_append(NULL, p);
			prov_list = fallback_list;
		}
	}

	for (GList *lp = prov_list; lp != NULL; lp = lp->next)
	{
		AIProviderConfig *prov = (AIProviderConfig *)lp->data;
		if (!prov || !prov->check_passed)
			continue;

		gboolean needs_free = FALSE;
		GList *models = chat_get_available_models(prov, &needs_free);
		if (!models)
			continue;

		if (show_headers)
		{
			if (!first_prov)
			{
				GtkWidget *sep = gtk_separator_menu_item_new();
				gtk_menu_shell_append(GTK_MENU_SHELL(menu), sep);
			}

			/* Provider section header */
			GtkWidget *hdr = gtk_menu_item_new_with_label(prov->name);
			gtk_widget_set_sensitive(hdr, FALSE);
			GtkWidget *hlbl = gtk_bin_get_child(GTK_BIN(hdr));
			if (GTK_IS_LABEL(hlbl))
			{
				gchar *esc = g_markup_escape_text(prov->name, -1);
				gchar *hmarkup = g_strdup_printf("<span size=\"small\" weight=\"bold\" color=\"#89b4fa\">%s</span>", esc);
				gtk_label_set_markup(GTK_LABEL(hlbl), hmarkup);
				g_free(hmarkup);
				g_free(esc);
			}
			gtk_menu_shell_append(GTK_MENU_SHELL(menu), hdr);
		}
		first_prov = FALSE;

		for (GList *l = models; l != NULL; l = l->next)
		{
			const gchar *m = (const gchar *)l->data;
			if (!m || !*m)
				continue;

			const gchar *alias = ai_provider_get_model_alias(prov, m);
			gchar *label_str = NULL;
			if (alias && *alias)
				label_str = g_strdup_printf("%s (%s)", alias, m);
			else
				label_str = g_strdup(m);

			GtkWidget *item = gtk_radio_menu_item_new_with_label(group, label_str);
			group = gtk_radio_menu_item_get_group(GTK_RADIO_MENU_ITEM(item));

			gboolean is_current = (g_strcmp0(prov->name, current_prov) == 0 &&
			                       g_strcmp0(m, current_model) == 0);
			if (is_current)
			{
				gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(item), TRUE);
				GtkWidget *lbl = gtk_bin_get_child(GTK_BIN(item));
				if (GTK_IS_LABEL(lbl))
				{
					gchar *esc = g_markup_escape_text(label_str, -1);
					gchar *bold_markup = g_strdup_printf("<b>%s</b>", esc);
					gtk_label_set_markup(GTK_LABEL(lbl), bold_markup);
					g_free(bold_markup);
					g_free(esc);
				}
			}

			g_free(label_str);

			ChatModelSelectData *data = g_new0(ChatModelSelectData, 1);
			data->provider_name = g_strdup(prov->name);
			data->model_name = g_strdup(m);

			g_signal_connect_data(item, "activate", G_CALLBACK(on_chat_model_selected),
			                      data, (GClosureNotify)chat_model_select_data_free, 0);
			gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
		}

		if (needs_free)
			g_list_free_full(models, g_free);
	}

	if (fallback_list)
		g_list_free(fallback_list);

	gtk_widget_show_all(menu);
	gtk_menu_popup_at_widget(GTK_MENU(menu), GTK_WIDGET(btn),
	                         GDK_GRAVITY_NORTH_WEST, GDK_GRAVITY_SOUTH_WEST, NULL);
}

GtkWidget *chat_panel_create(void)
{
	root_container = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	gtk_style_context_add_class(gtk_widget_get_style_context(root_container), "ai-sidekick-panel");

	chat_vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);

	/* Top toolbar */
	GtkWidget *top_bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
	gtk_container_set_border_width(GTK_CONTAINER(top_bar), 4);

	GtkWidget *title_lbl = gtk_label_new(NULL);
	gtk_label_set_markup(GTK_LABEL(title_lbl), "<span size=\"small\" weight=\"bold\" color=\"#89b4fa\">AI Chat</span>");
	gtk_box_pack_start(GTK_BOX(top_bar), title_lbl, FALSE, FALSE, 4);

	GtkWidget *new_chat_btn = gtk_button_new_with_label(_("+ New Chat"));
	gtk_widget_set_tooltip_text(new_chat_btn, _("Start a new chat conversation"));
	g_signal_connect(new_chat_btn, "clicked", G_CALLBACK(on_new_chat_clicked), NULL);
	gtk_box_pack_start(GTK_BOX(top_bar), new_chat_btn, FALSE, FALSE, 2);

	GtkWidget *history_btn = gtk_button_new_with_label(_("History"));
	gtk_widget_set_tooltip_text(history_btn, _("Show conversation history (pop-out modal or docked panel)"));
	g_signal_connect(history_btn, "clicked", G_CALLBACK(on_history_button_clicked), NULL);
	gtk_box_pack_start(GTK_BOX(top_bar), history_btn, FALSE, FALSE, 2);

	hide_thoughts_chk = gtk_check_button_new_with_label(_("Hide Thoughts"));
	gtk_widget_set_tooltip_text(hide_thoughts_chk, _("Hide thought process blocks in AI responses"));
	g_signal_connect(hide_thoughts_chk, "toggled", G_CALLBACK(on_hide_thoughts_toggled), NULL);
	gtk_box_pack_start(GTK_BOX(top_bar), hide_thoughts_chk, FALSE, FALSE, 4);

	GtkWidget *menu_btn = gtk_button_new();
	GtkIconTheme *icon_theme = gtk_icon_theme_get_default();
	if (icon_theme && gtk_icon_theme_has_icon(icon_theme, "open-menu-symbolic"))
	{
		GtkWidget *menu_icon = gtk_image_new_from_icon_name("open-menu-symbolic", GTK_ICON_SIZE_BUTTON);
		gtk_button_set_image(GTK_BUTTON(menu_btn), menu_icon);
	}
	else
	{
		gtk_button_set_label(GTK_BUTTON(menu_btn), "☰");
	}
	gtk_widget_set_tooltip_text(menu_btn, _("Chat options menu"));
	g_signal_connect(menu_btn, "clicked", G_CALLBACK(on_hamburger_menu_clicked), NULL);
	gtk_box_pack_end(GTK_BOX(top_bar), menu_btn, FALSE, FALSE, 0);

	GtkWidget *export_btn = gtk_button_new_with_label(_("Export ▾"));
	gtk_widget_set_tooltip_text(export_btn, _("Export entire conversation to Markdown or HTML"));
	g_signal_connect(export_btn, "clicked", G_CALLBACK(on_export_clicked), NULL);
	gtk_box_pack_end(GTK_BOX(top_bar), export_btn, FALSE, FALSE, 0);

	GtkWidget *clear_btn = gtk_button_new_with_label(_("Clear"));
	gtk_widget_set_tooltip_text(clear_btn, _("Clear current chat display"));
	g_signal_connect(clear_btn, "clicked", G_CALLBACK(on_clear_chat_clicked), NULL);
	gtk_box_pack_end(GTK_BOX(top_bar), clear_btn, FALSE, FALSE, 0);

	GtkWidget *branch_btn = gtk_button_new_with_label(_("Branch ▾"));
	gtk_widget_set_tooltip_text(branch_btn, _("Branch/fork conversation from latest response or earlier turn"));
	g_signal_connect(branch_btn, "clicked", G_CALLBACK(on_branch_clicked), NULL);
	gtk_box_pack_end(GTK_BOX(top_bar), branch_btn, FALSE, FALSE, 0);

	GtkWidget *jump_btn = gtk_button_new_with_label(_("Jump to ▾"));
	gtk_widget_set_tooltip_text(jump_btn, _("Jump to a user message in conversation"));
	g_signal_connect(jump_btn, "clicked", G_CALLBACK(on_jump_to_clicked), NULL);
	gtk_box_pack_end(GTK_BOX(top_bar), jump_btn, FALSE, FALSE, 0);

	gtk_box_pack_start(GTK_BOX(chat_vbox), top_bar, FALSE, FALSE, 0);

	/* Native message viewer widget */
	if (!current_viewer)
		current_viewer = ai_sidekick_viewer_gtk_get();

	/* Chat overlay: wraps content_vbox (chat display + message input)
	 * and holds floating attachments_panel on top of them like a pop-out menu */
	GtkWidget *chat_overlay = gtk_overlay_new();
	GtkWidget *content_vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);

	chat_textview = current_viewer->create_widget();
	gtk_box_pack_start(GTK_BOX(content_vbox), chat_textview, TRUE, TRUE, 0);

	if (reload_last_conversation)
	{
		chat_panel_load_active_conversation();
	}

	/* Input area */
	GtkWidget *input_vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
	gtk_container_set_border_width(GTK_CONTAINER(input_vbox), 4);

	chat_input_scroll = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(chat_input_scroll),
	                               GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(chat_input_scroll), GTK_SHADOW_IN);

	chat_input_textview = gtk_text_view_new();
	gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(chat_input_textview), GTK_WRAP_WORD_CHAR);
	gtk_text_view_set_left_margin(GTK_TEXT_VIEW(chat_input_textview), 6);
	gtk_text_view_set_right_margin(GTK_TEXT_VIEW(chat_input_textview), 6);
	gtk_text_view_set_top_margin(GTK_TEXT_VIEW(chat_input_textview), 6);
	gtk_text_view_set_bottom_margin(GTK_TEXT_VIEW(chat_input_textview), 6);

	GtkTextBuffer *buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(chat_input_textview));
	g_signal_connect(buf, "changed", G_CALLBACK(on_chat_input_buffer_changed), NULL);
	g_signal_connect(buf, "insert-text", G_CALLBACK(on_chat_input_insert_text), NULL);
	g_signal_connect(chat_input_textview, "key-press-event", G_CALLBACK(on_chat_input_key_press), NULL);
	g_signal_connect(chat_input_textview, "size-allocate", G_CALLBACK(on_chat_input_size_allocate), NULL);

	gtk_container_add(GTK_CONTAINER(chat_input_scroll), chat_input_textview);

	/* Command row: N F A     C        M S */
	GtkWidget *cmd_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);

	/* N: 'New conversation' button (icon only with tooltip) */
	GtkWidget *btn_new_chat = create_icon_button("document-new-symbolic", "+", _("New conversation"));
	g_signal_connect(btn_new_chat, "clicked", G_CALLBACK(on_new_chat_clicked), NULL);
	gtk_box_pack_start(GTK_BOX(cmd_row), btn_new_chat, FALSE, FALSE, 0);

	/* F: '+'/'Add file' button (icon only with tooltip) */
	chat_btn_add_file = create_icon_button("list-add-symbolic", "+", _("Add file"));
	gtk_widget_set_sensitive(chat_btn_add_file, TRUE);
	g_signal_connect(chat_btn_add_file, "clicked", G_CALLBACK(on_add_file_clicked), NULL);
	gtk_box_pack_start(GTK_BOX(cmd_row), chat_btn_add_file, FALSE, FALSE, 0);

	/* A: 'Attachments' button (icon only with tooltip and badge overlay) */
	chat_btn_attachments = create_attachments_button();
	gtk_widget_set_sensitive(chat_btn_attachments, TRUE);
	g_signal_connect(chat_btn_attachments, "clicked", G_CALLBACK(on_attachments_clicked), NULL);
	gtk_box_pack_start(GTK_BOX(cmd_row), chat_btn_attachments, FALSE, FALSE, 0);

	/* C: character count label */
	chat_char_count_label = gtk_label_new(NULL);
	gtk_widget_set_halign(chat_char_count_label, GTK_ALIGN_CENTER);
	gtk_widget_set_valign(chat_char_count_label, GTK_ALIGN_CENTER);
	gtk_style_context_add_class(gtk_widget_get_style_context(chat_char_count_label), "dim-label");
	gtk_box_pack_start(GTK_BOX(cmd_row), chat_char_count_label, TRUE, TRUE, 0);

	/* M: AI-provider/model combo button with drop-down icon */
	chat_model_button = gtk_button_new();
	GtkWidget *m_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
	chat_model_label = gtk_label_new(NULL);
	gtk_box_pack_start(GTK_BOX(m_box), chat_model_label, FALSE, FALSE, 0);

	icon_theme = gtk_icon_theme_get_default();
	if (icon_theme && gtk_icon_theme_has_icon(icon_theme, "pan-down-symbolic"))
		chat_model_dropdown_icon = gtk_image_new_from_icon_name("pan-down-symbolic", GTK_ICON_SIZE_BUTTON);
	else
		chat_model_dropdown_icon = gtk_label_new("▾");
	gtk_box_pack_start(GTK_BOX(m_box), chat_model_dropdown_icon, FALSE, FALSE, 0);

	gtk_container_add(GTK_CONTAINER(chat_model_button), m_box);
	g_signal_connect(chat_model_button, "clicked", G_CALLBACK(on_chat_model_button_clicked), NULL);
	gtk_box_pack_start(GTK_BOX(cmd_row), chat_model_button, FALSE, FALSE, 0);

	/* S: send button (icon only with tooltip) */
	GtkWidget *send_button = create_icon_button("mail-send-symbolic", ">", _("Send"));
	g_signal_connect(send_button, "clicked", G_CALLBACK(on_send_button_clicked), NULL);
	gtk_box_pack_start(GTK_BOX(cmd_row), send_button, FALSE, FALSE, 0);

	gtk_box_pack_start(GTK_BOX(input_vbox), chat_input_scroll, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(input_vbox), cmd_row, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(content_vbox), input_vbox, FALSE, FALSE, 0);

	/* Main child in overlay: content_vbox (chat display + input area) */
	gtk_container_add(GTK_CONTAINER(chat_overlay), content_vbox);

	/* Attachments panel (floating panel above message input and chat display area) */
	attachments_panel = create_attachments_panel();
	gtk_widget_set_no_show_all(attachments_panel, TRUE);
	gtk_widget_set_halign(attachments_panel, GTK_ALIGN_START);
	gtk_widget_set_valign(attachments_panel, GTK_ALIGN_END);
	gtk_widget_set_margin_start(attachments_panel, 4);
	gtk_widget_set_margin_bottom(attachments_panel, 38);
	gtk_overlay_add_overlay(GTK_OVERLAY(chat_overlay), attachments_panel);

	/* Keep attachments panel dynamically positioned directly above cmd_row */
	g_signal_connect(cmd_row, "size-allocate", G_CALLBACK(on_cmd_row_size_allocate), attachments_panel);

	gtk_box_pack_start(GTK_BOX(chat_vbox), chat_overlay, TRUE, TRUE, 0);

	update_chat_model_button();
	update_chat_input_height(buf, NULL);
	update_chat_input_char_count(buf);
	update_chat_attachments_tooltip();

	/* Attachments panel CSS styling */
	GtkCssProvider *att_css_prov = gtk_css_provider_new();
	const gchar *att_css =
		".ai-attachment-panel {\n"
		"    border: 1px solid alpha(@borders, 0.7);\n"
		"    border-radius: 6px;\n"
		"    background-color: @theme_base_color;\n"
		"    box-shadow: 0 4px 16px rgba(0, 0, 0, 0.25);\n"
		"}\n"
		".ai-attachment-header {\n"
		"    border-bottom: 1px solid alpha(@borders, 0.4);\n"
		"    background-color: alpha(@theme_bg_color, 0.4);\n"
		"    padding: 2px 6px;\n"
		"}\n"
		".ai-attachment-handle-top {\n"
		"    background-color: alpha(@borders, 0.4);\n"
		"    min-height: 4px;\n"
		"}\n"
		".ai-attachment-handle-top:hover {\n"
		"    background-color: alpha(@theme_selected_bg_color, 0.8);\n"
		"}\n"
		".ai-attachment-handle-right {\n"
		"    background-color: alpha(@borders, 0.4);\n"
		"    min-width: 4px;\n"
		"}\n"
		".ai-attachment-handle-right:hover {\n"
		"    background-color: alpha(@theme_selected_bg_color, 0.8);\n"
		"}\n"
		".ai-badge {\n"
		"    background-color: @theme_selected_bg_color;\n"
		"    color: white;\n"
		"    font-size: 8px;\n"
		"    font-weight: bold;\n"
		"    border-radius: 6px;\n"
		"    padding: 0 2px;\n"
		"    min-width: 10px;\n"
		"    min-height: 10px;\n"
		"}\n";
	gtk_css_provider_load_from_data(att_css_prov, att_css, -1, NULL);
	gtk_style_context_add_provider_for_screen(gdk_screen_get_default(),
	                                          GTK_STYLE_PROVIDER(att_css_prov),
	                                          GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
	g_object_unref(att_css_prov);

	gtk_widget_show_all(chat_vbox);

	/* Initialize History Panel */
	history_panel = ai_sidekick_history_panel_create();
	ai_sidekick_history_panel_set_select_cb(history_panel, on_history_conversation_selected, NULL);
	ai_sidekick_history_panel_set_select_message_cb(history_panel, on_history_message_selected, NULL);
	ai_sidekick_history_panel_set_new_cb(history_panel, on_history_new_conversation, NULL);
	ai_sidekick_history_panel_set_pin_mode_cb(history_panel, on_history_pin_mode_changed, NULL);
	ai_sidekick_history_panel_set_close_cb(history_panel, on_history_close_clicked, NULL);

	/* Apply restored pin mode */
	ai_sidekick_history_panel_set_pin_mode(history_panel, (AIHistoryPinMode)history_pin_mode);
	if (history_is_open && (history_pin_mode == AI_HISTORY_PIN_SIDE || history_pin_mode == AI_HISTORY_PIN_TOP))
	{
		chat_panel_apply_pin_mode((AIHistoryPinMode)history_pin_mode);
	}
	else
	{
		gtk_box_pack_start(GTK_BOX(root_container), chat_vbox, TRUE, TRUE, 0);
		gtk_widget_show_all(root_container);
	}

	ai_chat_panel = root_container;
	gdk_event_handler_set(ai_sidekick_gdk_event_handler, NULL, NULL);
	return ai_chat_panel;
}

void chat_panel_cleanup(void)
{
	DBG_STR_LOG("chat_panel_cleanup: destroying chat widgets and history");
	gdk_event_handler_set((GdkEventFunc)(void (*)(void))gtk_main_do_event, NULL, NULL);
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
			queued_request_free(req);
		}
		g_queue_free(request_queue);
		request_queue = NULL;
	}

	is_ai_busy = FALSE;

	g_free(chat_active_model);
	chat_active_model = NULL;
	g_free(active_req_model);
	active_req_model = NULL;
	active_req_model_id = 0;
	chat_model_button = NULL;
	chat_model_label = NULL;
	chat_model_dropdown_icon = NULL;
	chat_char_count_label = NULL;

	if (current_viewer && current_viewer->destroy)
		current_viewer->destroy();
	current_viewer = NULL;

	if (history_panel)
	{
		ai_sidekick_history_panel_destroy(history_panel);
		history_panel = NULL;
	}

	/* Before the chat panel, which contains it (and frees it) */
	if (attachments_panel)
	{
		gtk_widget_destroy(attachments_panel);
		attachments_panel = NULL;
		attachments_dialog_list_box = NULL;
	}

	if (ai_chat_panel)
	{
		gtk_widget_destroy(ai_chat_panel);
		ai_chat_panel = NULL;
		root_container = NULL;
		chat_vbox = NULL;
		current_paned = NULL;
		chat_textview = NULL;
		chat_input_textview = NULL;
		chat_input_scroll = NULL;
		hide_thoughts_chk = NULL;
		chat_btn_add_file = NULL;
		chat_btn_attachments = NULL;
		chat_btn_attachments_badge = NULL;
	}

	if (chat_selected_attachment_ids)
	{
		g_hash_table_destroy(chat_selected_attachment_ids);
		chat_selected_attachment_ids = NULL;
	}

	if (chat_history)
	{
		g_string_free(chat_history, TRUE);
		chat_history = NULL;
	}
}
