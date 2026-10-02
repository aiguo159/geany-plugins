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
static GtkWidget *chat_input_entry = NULL;
static GString *chat_history = NULL;

static void on_send_button_clicked(GtkButton *button, gpointer user_data);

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

void chat_panel_append_message(const gchar *text, const gchar *tag_name)
{
	if (!chat_history || !chat_textview)
	{
		DBG_STR_LOG("chat_history or chat_textview is NULL, cannot append text");
		return;
	}

	gchar *markdown_html = markdown_to_html(text);

	const gchar *role = "user";
	const gchar *name = "You";
	if (g_strcmp0(tag_name, "ai-message") == 0)
	{
		role = "ai";
		name = "AI Assistant";
		db_message_add(active_session_id, "assistant", text, active_model_id);
	}
	else if (g_strcmp0(tag_name, "error-message") == 0)
	{
		role = "error";
		name = "Error";
		db_message_add(active_session_id, "error", text, active_model_id);
	}
	else
	{
		db_message_add(active_session_id, "user", text, active_model_id);
	}

	GDateTime *now = g_date_time_new_now_local();
	gchar *timestamp = g_date_time_format(now, "%I:%M %p");
	g_date_time_unref(now);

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
	g_string_append(chat_history,
		"<script>"
		"  // Re-highlight any new code blocks\n"
		"  document.querySelectorAll('pre code:not(.hljs)').forEach(block => {\n"
		"    hljs.highlightElement(block);\n"
		"    if (!block.parentElement.querySelector('.copy-btn')) {\n"
		"      const btn = document.createElement('button');\n"
		"      btn.className = 'outline secondary copy-btn';\n"
		"      btn.textContent = 'Copy';\n"
		"      btn.onclick = (e) => {\n"
		"        e.preventDefault();\n"
		"        navigator.clipboard.writeText(block.textContent).then(() => {\n"
		"          btn.textContent = 'Copied!';\n"
		"          setTimeout(() => btn.textContent = 'Copy', 2000);\n"
		"        });\n"
		"      };\n"
		"      block.parentElement.appendChild(btn);\n"
		"    }\n"
		"  });\n"
		"  // Typeset any new math\n"
		"  if (window.MathJax && MathJax.typesetPromise) {\n"
		"    MathJax.typesetPromise().then(() => {\n"
		"      window.scrollTo(0, document.body.scrollHeight);\n"
		"    }).catch(err => {\n"
		"      console.log('MathJax error:', err);\n"
		"      window.scrollTo(0, document.body.scrollHeight);\n"
		"    });\n"
		"  } else {\n"
		"    window.scrollTo(0, document.body.scrollHeight);\n"
		"  }\n"
		"  setTimeout(() => window.scrollTo(0, document.body.scrollHeight), 100);\n"
		"</script>"
		"</body></html>"
	);

	DBG_FMT_LOG("Updating WebView with HTML content (length: %zu)", chat_history->len);
	webkit_web_view_load_html(WEBKIT_WEB_VIEW(chat_textview), chat_history->str, NULL);

	/* Remove closing tags so we can append more content */
	gsize len = chat_history->len;
	const char* closing_tags =
		"<script>"
		"  // Re-highlight any new code blocks\n"
		"  document.querySelectorAll('pre code:not(.hljs)').forEach(block => {\n"
		"    hljs.highlightElement(block);\n"
		"    if (!block.parentElement.querySelector('.copy-btn')) {\n"
		"      const btn = document.createElement('button');\n"
		"      btn.className = 'outline secondary copy-btn';\n"
		"      btn.textContent = 'Copy';\n"
		"      btn.onclick = (e) => {\n"
		"        e.preventDefault();\n"
		"        navigator.clipboard.writeText(block.textContent).then(() => {\n"
		"          btn.textContent = 'Copied!';\n"
		"          setTimeout(() => btn.textContent = 'Copy', 2000);\n"
		"        });\n"
		"      };\n"
		"      block.parentElement.appendChild(btn);\n"
		"    }\n"
		"  });\n"
		"  // Typeset any new math\n"
		"  if (window.MathJax && MathJax.typesetPromise) {\n"
		"    MathJax.typesetPromise().then(() => {\n"
		"      window.scrollTo(0, document.body.scrollHeight);\n"
		"    }).catch(err => {\n"
		"      console.log('MathJax error:', err);\n"
		"      window.scrollTo(0, document.body.scrollHeight);\n"
		"    });\n"
		"  } else {\n"
		"    window.scrollTo(0, document.body.scrollHeight);\n"
		"  }\n"
		"  setTimeout(() => window.scrollTo(0, document.body.scrollHeight), 100);\n"
		"</script>"
		"</body></html>";
	g_string_truncate(chat_history, len - strlen(closing_tags));

	g_free(markdown_html);
	g_free(html_chunk);
	g_free(timestamp);
}

static void on_send_button_clicked(GtkButton *button, gpointer user_data)
{
	(void)button;
	(void)user_data;

	const gchar *message = gtk_entry_get_text(GTK_ENTRY(chat_input_entry));
	if (message && *message)
	{
		chat_panel_append_message(message, "user-message");
		send_to_ai(message);
		gtk_entry_set_text(GTK_ENTRY(chat_input_entry), "");
	}
}

GtkWidget *chat_panel_create(void)
{
	GtkWidget *chat_vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	GtkWidget *chat_scroll = gtk_scrolled_window_new(NULL, NULL);
	chat_textview = webkit_web_view_new();

	WebKitSettings *settings = webkit_web_view_get_settings(WEBKIT_WEB_VIEW(chat_textview));
	webkit_settings_set_enable_javascript(settings, TRUE);
	webkit_settings_set_enable_javascript_markup(settings, TRUE);

	gtk_container_add(GTK_CONTAINER(chat_scroll), chat_textview);
	GtkWidget *input_hbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	chat_input_entry = gtk_entry_new();
	GtkWidget *send_button = gtk_button_new_with_label("Send");
	gtk_box_pack_start(GTK_BOX(input_hbox), chat_input_entry, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(input_hbox), send_button, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(chat_vbox), chat_scroll, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(chat_vbox), input_hbox, FALSE, FALSE, 0);
	gtk_widget_show_all(chat_vbox);
	ai_chat_panel = chat_vbox;

	g_signal_connect(send_button, "clicked", G_CALLBACK(on_send_button_clicked), NULL);
	g_signal_connect(chat_input_entry, "activate", G_CALLBACK(on_send_button_clicked), NULL);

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
	if (ai_chat_panel)
	{
		gtk_widget_destroy(ai_chat_panel);
		ai_chat_panel = NULL;
		chat_textview = NULL;
		chat_input_entry = NULL;
	}

	if (chat_history)
	{
		g_string_free(chat_history, TRUE);
		chat_history = NULL;
	}
}
