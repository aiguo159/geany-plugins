/*
 *      ai_sidekick_viewer_gtk.c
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

#ifdef HAVE_CONFIG_H
	#include "config.h"
#endif

#include "ai_sidekick_viewer_gtk.h"
#include "ai_sidekick_export.h"
#include "ai_sidekick_pref.h"
#include "ai_sidekick_db.h"
#include "ai_sidekick_attachment.h"
#include <string.h>
#include <glib/gi18n.h>

/* Active UI widgets */
static GtkWidget *gtk_scrolled_window = NULL;
static GtkWidget *gtk_list_box = NULL;
static GtkWidget *highlighted_row = NULL;	/* weak pointer, see set_highlighted_row() */
static GHashTable *message_rows = NULL; /* id_str -> GtkWidget* (GtkListBoxRow) */

/* Active streaming references */
static GtkWidget *active_ai_row = NULL;
static GtkWidget *active_ai_content_box = NULL;
static GtkWidget *active_ai_stream_label = NULL;
static GtkWidget *active_ai_spinner = NULL;
static GtkWidget *active_ai_stop_btn = NULL;

/* -------------------------------------------------------------------------- */
/* Markdown to Pango Markup Converter                                         */
/* -------------------------------------------------------------------------- */

gchar *ai_sidekick_markdown_to_pango(const gchar *markdown_text)
{
	if (!markdown_text || !*markdown_text)
		return g_strdup("");

	GString *out = g_string_new(NULL);
	const gchar *p = markdown_text;

	while (*p)
	{
		/* Escape HTML/XML entities */
		if (*p == '&')
		{
			g_string_append(out, "&amp;");
			p++;
		}
		else if (*p == '<')
		{
			g_string_append(out, "&lt;");
			p++;
		}
		else if (*p == '>')
		{
			g_string_append(out, "&gt;");
			p++;
		}
		/* Headings: # Heading at start of line */
		else if ((p == markdown_text || *(p - 1) == '\n') && *p == '#')
		{
			int level = 0;
			while (*p == '#')
			{
				level++;
				p++;
			}
			while (*p == ' ')
				p++;

			const gchar *end = strchr(p, '\n');
			gsize len = end ? (gsize)(end - p) : strlen(p);
			gchar *title = g_strndup(p, len);
			gchar *escaped = g_markup_escape_text(title, -1);

			if (level == 1)
				g_string_append_printf(out, "<span size=\"x-large\" weight=\"bold\">%s</span>\n", escaped);
			else if (level == 2)
				g_string_append_printf(out, "<span size=\"large\" weight=\"bold\">%s</span>\n", escaped);
			else
				g_string_append_printf(out, "<span weight=\"bold\">%s</span>\n", escaped);

			g_free(escaped);
			g_free(title);
			p += len;
		}
		/* Bold: **text** */
		else if (*p == '*' && *(p + 1) == '*')
		{
			const gchar *close_tag = strstr(p + 2, "**");
			if (close_tag)
			{
				gchar *sub = g_strndup(p + 2, close_tag - (p + 2));
				gchar *escaped = g_markup_escape_text(sub, -1);
				g_string_append_printf(out, "<b>%s</b>", escaped);
				g_free(escaped);
				g_free(sub);
				p = close_tag + 2;
			}
			else
			{
				g_string_append_c(out, *p++);
			}
		}
		/* Italic: *text* (avoiding bullet list '*' at line start) */
		else if (*p == '*' && (p > markdown_text && *(p - 1) != '\n'))
		{
			const gchar *close_tag = strchr(p + 1, '*');
			if (close_tag && close_tag > p + 1 && *(close_tag - 1) != ' ')
			{
				gchar *sub = g_strndup(p + 1, close_tag - (p + 1));
				gchar *escaped = g_markup_escape_text(sub, -1);
				g_string_append_printf(out, "<i>%s</i>", escaped);
				g_free(escaped);
				g_free(sub);
				p = close_tag + 1;
			}
			else
			{
				g_string_append_c(out, *p++);
			}
		}
		/* Inline code: `code` */
		else if (*p == '`')
		{
			const gchar *close_tag = strchr(p + 1, '`');
			if (close_tag)
			{
				gchar *sub = g_strndup(p + 1, close_tag - (p + 1));
				gchar *escaped = g_markup_escape_text(sub, -1);
				g_string_append_printf(out, "<tt><span background=\"#28283d\"> %s </span></tt>", escaped);
				g_free(escaped);
				g_free(sub);
				p = close_tag + 1;
			}
			else
			{
				g_string_append_c(out, *p++);
			}
		}
		/* Link: [title](url) */
		else if (*p == '[')
		{
			const gchar *close_bracket = strchr(p + 1, ']');
			if (close_bracket && *(close_bracket + 1) == '(')
			{
				const gchar *close_paren = strchr(close_bracket + 2, ')');
				if (close_paren)
				{
					gchar *title = g_strndup(p + 1, close_bracket - (p + 1));
					gchar *url = g_strndup(close_bracket + 2, close_paren - (close_bracket + 2));
					gchar *esc_title = g_markup_escape_text(title, -1);
					gchar *esc_url = g_markup_escape_text(url, -1);

					g_string_append_printf(out, "<a href=\"%s\">%s</a>", esc_url, esc_title);

					g_free(esc_title);
					g_free(esc_url);
					g_free(title);
					g_free(url);
					p = close_paren + 1;
					continue;
				}
			}
			g_string_append_c(out, *p++);
		}
		else
		{
			g_string_append_c(out, *p++);
		}
	}

	return g_string_free(out, FALSE);
}

/* -------------------------------------------------------------------------- */
/* UI Helpers & Widget Builders                                               */
/* -------------------------------------------------------------------------- */

static void scroll_to_bottom(void)
{
	if (!gtk_scrolled_window)
		return;

	GtkAdjustment *adj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(gtk_scrolled_window));
	if (adj)
	{
		gdouble upper = gtk_adjustment_get_upper(adj);
		gdouble page_size = gtk_adjustment_get_page_size(adj);
		gtk_adjustment_set_value(adj, upper - page_size);
	}
}

static void scroll_row_into_view(GtkWidget *row)
{
	if (!gtk_scrolled_window || !row || !gtk_list_box)
		return;

	GtkAdjustment *adj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(gtk_scrolled_window));
	if (!adj)
		return;

	gint rx = 0, ry = 0;
	if (!gtk_widget_translate_coordinates(row, gtk_list_box, 0, 0, &rx, &ry))
	{
		GtkAllocation alloc;
		gtk_widget_get_allocation(row, &alloc);
		ry = alloc.y;
	}

	GtkAllocation alloc;
	gtk_widget_get_allocation(row, &alloc);

	gdouble value = gtk_adjustment_get_value(adj);
	gdouble page_size = gtk_adjustment_get_page_size(adj);

	if (ry < value || alloc.height > page_size)
		gtk_adjustment_set_value(adj, ry);
	else if (ry + alloc.height > value + page_size)
		gtk_adjustment_set_value(adj, ry + alloc.height - page_size);
}

typedef struct {
	GtkWidget *button;
	gchar *original_label;
} RestoreBtnData;

/* The button may be destroyed before the timeout (e.g. by switching
 * conversations): data->button is a weak pointer, NULL then. */
static gboolean on_restore_copy_button(gpointer user_data)
{
	RestoreBtnData *data = (RestoreBtnData *)user_data;
	if (data->button)
	{
		g_object_remove_weak_pointer(G_OBJECT(data->button), (gpointer *)&data->button);
		gtk_button_set_label(GTK_BUTTON(data->button), data->original_label);
	}
	g_free(data->original_label);
	g_free(data);
	return G_SOURCE_REMOVE;
}

static void restore_copy_button_later(GtkButton *btn, const gchar *original_label)
{
	RestoreBtnData *data = g_new0(RestoreBtnData, 1);
	data->button = GTK_WIDGET(btn);
	g_object_add_weak_pointer(G_OBJECT(btn), (gpointer *)&data->button);
	data->original_label = g_strdup(original_label);
	/* data is freed by on_restore_copy_button() */
	g_timeout_add(1500, on_restore_copy_button, data);
	// cppcheck-suppress memleak
}

static void closure_free_data(gpointer data, GClosure *closure)
{
	(void)closure;
	g_free(data);
}

static void on_copy_code_clicked(GtkButton *btn, gpointer user_data)
{
	const gchar *code = (const gchar *)user_data;
	if (!code)
		return;

	GtkClipboard *clipboard = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
	gtk_clipboard_set_text(clipboard, code, -1);

	gtk_button_set_label(btn, "✓ Copied!");
	restore_copy_button_later(btn, "📋 Copy");
}

static void on_copy_text_clicked(GtkButton *btn, gpointer user_data)
{
	const gchar *text = (const gchar *)user_data;
	if (!text)
		return;

	GtkClipboard *clipboard = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
	gtk_clipboard_set_text(clipboard, text, -1);

	const gchar *current_label = gtk_button_get_label(btn);
	gchar *original = g_strdup((current_label && strcmp(current_label, "✓ Copied!") != 0) ?
	                           current_label : "Copy");
	gtk_button_set_label(btn, "✓ Copied!");
	restore_copy_button_later(btn, original);
	g_free(original);
}

static void apply_custom_font(GtkWidget *widget, const gchar *font_desc_str)
{
	if (!widget || !font_desc_str || !*font_desc_str)
		return;
	PangoFontDescription *desc = pango_font_description_from_string(font_desc_str);
	if (desc)
	{
		G_GNUC_BEGIN_IGNORE_DEPRECATIONS
		gtk_widget_override_font(widget, desc);
		G_GNUC_END_IGNORE_DEPRECATIONS
		pango_font_description_free(desc);
	}
}

static gchar *extract_thought_process(const gchar *text)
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
		res = g_strndup(start, end - start);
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

static gchar *strip_thought_process(const gchar *text)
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
			g_string_append_len(out, p, t_start - p);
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

static gchar *get_first_line(const gchar *text)
{
	if (!text || !*text)
		return g_strdup("");

	const gchar *p = text;
	while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
		p++;

	if (!*p)
		return g_strdup("");

	const gchar *end = p;
	while (*end && *end != '\r' && *end != '\n')
		end++;

	gchar *line = g_strndup(p, (gsize)(end - p));
	g_strchomp(line);
	return line;
}

static gchar *get_first_line_ai(const gchar *final_text)
{
	if (!final_text || !*final_text)
		return g_strdup("");

	gchar *cleaned = strip_thought_process(final_text);
	gchar *line = NULL;

	if (cleaned && *cleaned)
		line = get_first_line(cleaned);

	if (!line || !*line)
	{
		g_free(line);
		gchar *thoughts = extract_thought_process(final_text);
		if (thoughts && *thoughts)
		{
			gchar *th_line = get_first_line(thoughts);
			if (th_line && *th_line)
				line = g_strdup_printf("🧠 %s", th_line);
			g_free(th_line);
		}
		g_free(thoughts);
	}

	g_free(cleaned);

	if (!line || !*line)
	{
		g_free(line);
		return g_strdup(_("(No content)"));
	}

	return line;
}

static void set_message_row_collapsed(GtkWidget *row, gboolean collapsed)
{
	if (!row || !GTK_IS_WIDGET(row))
		return;

	gboolean cur = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(row), "is-collapsed"));
	if (cur == collapsed)
		return;

	g_object_set_data(G_OBJECT(row), "is-collapsed", GINT_TO_POINTER(collapsed ? 1 : 0));

	GtkWidget *body_widget = (GtkWidget *)g_object_get_data(G_OBJECT(row), "body-widget");
	GtkWidget *collapsed_lbl = (GtkWidget *)g_object_get_data(G_OBJECT(row), "collapsed-label");
	GtkWidget *collapse_btn = (GtkWidget *)g_object_get_data(G_OBJECT(row), "collapse-btn");

	if (collapsed)
	{
		if (body_widget)
			gtk_widget_hide(body_widget);
		if (collapsed_lbl)
			gtk_widget_show(collapsed_lbl);
		if (collapse_btn)
		{
			gtk_button_set_label(GTK_BUTTON(collapse_btn), _("Expand"));
			gtk_widget_set_tooltip_text(collapse_btn, _("Expand message display"));
		}
	}
	else
	{
		if (collapsed_lbl)
			gtk_widget_hide(collapsed_lbl);
		if (body_widget)
			gtk_widget_show(body_widget);
		if (collapse_btn)
		{
			gtk_button_set_label(GTK_BUTTON(collapse_btn), _("Collapse"));
			gtk_widget_set_tooltip_text(collapse_btn, _("Collapse message display"));
		}
	}
}

static void on_message_collapse_toggled(GtkButton *btn, gpointer user_data)
{
	(void)btn;
	GtkWidget *row = GTK_WIDGET(user_data);
	if (row && GTK_IS_WIDGET(row))
	{
		gboolean collapsed = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(row), "is-collapsed"));
		set_message_row_collapsed(row, !collapsed);
	}
}

static void set_thought_blocks_expanded(GtkWidget *widget, gboolean expanded)
{
	if (!widget)
		return;
	if (g_object_get_data(G_OBJECT(widget), "is-thought-block"))
	{
		if (GTK_IS_EXPANDER(widget))
			gtk_expander_set_expanded(GTK_EXPANDER(widget), expanded);
	}
	if (GTK_IS_CONTAINER(widget))
	{
		GList *children = gtk_container_get_children(GTK_CONTAINER(widget));
		for (GList *l = children; l != NULL; l = l->next)
		{
			set_thought_blocks_expanded(GTK_WIDGET(l->data), expanded);
		}
		g_list_free(children);
	}
}

static gboolean hide_thoughts_active = FALSE;

static void set_thought_blocks_visibility(GtkWidget *widget, gboolean visible)
{
	if (!widget)
		return;
	if (g_object_get_data(G_OBJECT(widget), "is-thought-block"))
	{
		gtk_widget_set_visible(widget, visible);
	}
	if (GTK_IS_CONTAINER(widget))
	{
		GList *children = gtk_container_get_children(GTK_CONTAINER(widget));
		for (GList *l = children; l != NULL; l = l->next)
		{
			set_thought_blocks_visibility(GTK_WIDGET(l->data), visible);
		}
		g_list_free(children);
	}
}

static void expand_thought_blocks_in_widget(GtkWidget *widget)
{
	if (!widget)
		return;
	if (g_object_get_data(G_OBJECT(widget), "is-thought-block"))
	{
		gtk_widget_set_visible(widget, TRUE);
		if (GTK_IS_EXPANDER(widget))
			gtk_expander_set_expanded(GTK_EXPANDER(widget), TRUE);
	}
	if (GTK_IS_CONTAINER(widget))
	{
		GList *children = gtk_container_get_children(GTK_CONTAINER(widget));
		for (GList *l = children; l != NULL; l = l->next)
		{
			expand_thought_blocks_in_widget(GTK_WIDGET(l->data));
		}
		g_list_free(children);
	}
}

static void viewer_gtk_set_hide_thoughts(gboolean hide)
{
	hide_thoughts_active = hide;
	if (gtk_list_box)
	{
		set_thought_blocks_visibility(gtk_list_box, !hide);
	}
}


static void on_open_in_browser(GtkButton *btn, gpointer user_data)
{
	(void)btn;
	const gchar *message_text = (const gchar *)user_data;
	GtkWidget *toplevel = gtk_scrolled_window ? gtk_widget_get_toplevel(gtk_scrolled_window) : NULL;
	GtkWindow *parent = GTK_IS_WINDOW(toplevel) ? GTK_WINDOW(toplevel) : NULL;

	ai_sidekick_export_and_open_browser(parent, message_text ? message_text : "", "Message Preview");
}

static void on_cancel_queued_clicked(GtkButton *btn, gpointer user_data)
{
	(void)btn;
	const gchar *id_str = (const gchar *)user_data;
	if (id_str)
		ai_sidekick_chat_cancel_queued(id_str);
}

static void on_stop_stream_clicked(GtkButton *btn, gpointer user_data)
{
	(void)btn;
	(void)user_data;
	ai_sidekick_chat_stop_active();
}

static void on_message_branch_clicked(GtkButton *btn, gpointer user_data)
{
	const gchar *id_str = (const gchar *)user_data;
	if (id_str)
		ai_sidekick_chat_show_message_branch_menu(GTK_WIDGET(btn), id_str);
}

static void add_branch_button_to_header(GtkWidget *row, GtkWidget *header, const gchar *id_str)
{
	if (!row || !header || !id_str)
		return;

	if (g_object_get_data(G_OBJECT(row), "branch-btn"))
		return;

	gint branch_count = ai_sidekick_chat_get_message_branch_count(id_str);
	gchar *label = NULL;
	gchar *tooltip = NULL;

	if (branch_count > 0)
	{
		label = g_strdup_printf("⑂ Branch (%d)", branch_count);
		tooltip = g_strdup_printf(_("Branch this turn or switch between %d branch(es)"), branch_count);
	}
	else
	{
		label = g_strdup("⑂ Branch");
		tooltip = g_strdup(_("Branch conversation from this turn"));
	}

	GtkWidget *branch_btn = gtk_button_new_with_label(label);
	gtk_widget_set_tooltip_text(branch_btn, tooltip);
	g_free(label);
	g_free(tooltip);

	g_signal_connect_data(branch_btn, "clicked", G_CALLBACK(on_message_branch_clicked),
	                      g_strdup(id_str), closure_free_data, 0);

	gtk_box_pack_end(GTK_BOX(header), branch_btn, FALSE, FALSE, 0);
	g_object_set_data(G_OBJECT(row), "branch-btn", branch_btn);
	gtk_widget_show(branch_btn);
}

static gboolean on_label_activate_link(GtkLabel *label, const gchar *uri, gpointer user_data)
{
	(void)label;
	(void)user_data;
	GtkWidget *toplevel = gtk_scrolled_window ? gtk_widget_get_toplevel(gtk_scrolled_window) : NULL;
	GtkWindow *parent = GTK_IS_WINDOW(toplevel) ? GTK_WINDOW(toplevel) : NULL;
	GError *err = NULL;

	if (!gtk_show_uri_on_window(parent, uri, GDK_CURRENT_TIME, &err))
	{
		g_warning("Failed to open link '%s': %s", uri, err ? err->message : "unknown");
		if (err)
			g_error_free(err);
	}
	return TRUE;
}

/* Build a styled code block widget with header, language badge, copy button, and monospace text */
static GtkWidget *create_code_block_widget(const gchar *lang, const gchar *code)
{
	GtkWidget *frame = gtk_frame_new(NULL);
	gtk_frame_set_shadow_type(GTK_FRAME(frame), GTK_SHADOW_ETCHED_IN);

	GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	gtk_container_add(GTK_CONTAINER(frame), vbox);

	/* Top toolbar */
	GtkWidget *toolbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	gtk_widget_set_margin_start(toolbar, 6);
	gtk_widget_set_margin_end(toolbar, 6);
	gtk_widget_set_margin_top(toolbar, 4);
	gtk_widget_set_margin_bottom(toolbar, 4);

	const gchar *lang_name = (lang && *lang) ? lang : "code";
	gchar *lang_markup = g_markup_printf_escaped("<span size=\"small\" weight=\"bold\" color=\"#89b4fa\">%s</span>", lang_name);
	GtkWidget *lang_label = gtk_label_new(NULL);
	gtk_label_set_markup(GTK_LABEL(lang_label), lang_markup);
	g_free(lang_markup);
	gtk_box_pack_start(GTK_BOX(toolbar), lang_label, FALSE, FALSE, 0);

	GtkWidget *copy_btn = gtk_button_new_with_label("📋 Copy");
	gtk_widget_set_can_focus(copy_btn, FALSE);
	g_signal_connect_data(copy_btn, "clicked", G_CALLBACK(on_copy_code_clicked),
	                      g_strdup(code), closure_free_data, 0);
	gtk_box_pack_end(GTK_BOX(toolbar), copy_btn, FALSE, FALSE, 0);

	gtk_box_pack_start(GTK_BOX(vbox), toolbar, FALSE, FALSE, 0);

	/* Code text view */
	GtkWidget *tv = gtk_text_view_new();
	gtk_text_view_set_editable(GTK_TEXT_VIEW(tv), FALSE);
	gtk_text_view_set_monospace(GTK_TEXT_VIEW(tv), TRUE);
	gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(tv), FALSE);
	gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(tv), GTK_WRAP_NONE);
	gtk_widget_set_margin_start(tv, 8);
	gtk_widget_set_margin_end(tv, 8);
	gtk_widget_set_margin_bottom(tv, 8);

	GtkTextBuffer *buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv));
	gtk_text_buffer_set_text(buf, code ? code : "", -1);

	GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_AUTOMATIC, GTK_POLICY_NEVER);
	gtk_container_add(GTK_CONTAINER(scroll), tv);
	gtk_box_pack_start(GTK_BOX(vbox), scroll, FALSE, FALSE, 0);

	return frame;
}

/* Build a styled math block widget with formula text in notable block using monospace font */
static GtkWidget *create_math_block_widget(const gchar *math_expr)
{
	GtkWidget *formula_label = gtk_label_new(NULL);
	gtk_label_set_xalign(GTK_LABEL(formula_label), 0.0);
	gtk_label_set_selectable(GTK_LABEL(formula_label), TRUE);
	gtk_label_set_line_wrap(GTK_LABEL(formula_label), TRUE);

	gchar *escaped = g_markup_escape_text(math_expr ? math_expr : "", -1);
	gchar *markup = NULL;
	if (math_font && *math_font)
	{
		markup = g_strdup_printf("<span>%s</span>", escaped);
		gtk_label_set_markup(GTK_LABEL(formula_label), markup);
		apply_custom_font(formula_label, math_font);
	}
	else
	{
		markup = g_strdup_printf("<span font_family=\"monospace\">%s</span>", escaped);
		gtk_label_set_markup(GTK_LABEL(formula_label), markup);
	}
	g_free(markup);
	g_free(escaped);

	if (highlight_math_blocks)
	{
		GtkWidget *frame = gtk_frame_new(NULL);
		gtk_frame_set_shadow_type(GTK_FRAME(frame), GTK_SHADOW_NONE);
		gtk_style_context_add_class(gtk_widget_get_style_context(frame), "ai-sidekick-math-block");

		gtk_widget_set_margin_start(formula_label, 10);
		gtk_widget_set_margin_end(formula_label, 10);
		gtk_widget_set_margin_top(formula_label, 3);
		gtk_widget_set_margin_bottom(formula_label, 3);
		gtk_container_add(GTK_CONTAINER(frame), formula_label);

		/* Half-line height (~6px) margin before and after the math box */
		gtk_widget_set_margin_top(frame, 6);
		gtk_widget_set_margin_bottom(frame, 6);
		return frame;
	}
	else
	{
		GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
		gtk_widget_set_margin_start(formula_label, 8);
		gtk_widget_set_margin_top(box, 6);
		gtk_widget_set_margin_bottom(box, 6);
		gtk_box_pack_start(GTK_BOX(box), formula_label, FALSE, FALSE, 0);
		return box;
	}
}

/* Build a styled collapsible thinking block widget */
static GtkWidget *create_thinking_block_widget(const gchar *think_text)
{
	GtkWidget *expander = gtk_expander_new("🧠 Thought Process");
	gtk_expander_set_expanded(GTK_EXPANDER(expander), FALSE);
	g_object_set_data(G_OBJECT(expander), "is-thought-block", GINT_TO_POINTER(1));

	GtkWidget *frame = gtk_frame_new(NULL);
	gtk_frame_set_shadow_type(GTK_FRAME(frame), GTK_SHADOW_ETCHED_IN);

	GtkWidget *lbl = gtk_label_new(NULL);
	gchar *escaped = g_markup_escape_text(think_text ? think_text : "", -1);
	gchar *markup = g_strdup_printf("<span style=\"italic\" color=\"#7f849c\" size=\"small\">%s</span>", escaped);
	gtk_label_set_markup(GTK_LABEL(lbl), markup);
	g_free(markup);
	g_free(escaped);

	if (thought_font && *thought_font)
		apply_custom_font(lbl, thought_font);

	gtk_label_set_xalign(GTK_LABEL(lbl), 0.0);
	gtk_label_set_selectable(GTK_LABEL(lbl), TRUE);
	gtk_label_set_line_wrap(GTK_LABEL(lbl), TRUE);
	gtk_widget_set_margin_start(lbl, 8);
	gtk_widget_set_margin_end(lbl, 8);
	gtk_widget_set_margin_top(lbl, 6);
	gtk_widget_set_margin_bottom(lbl, 6);

	gtk_container_add(GTK_CONTAINER(frame), lbl);
	gtk_container_add(GTK_CONTAINER(expander), frame);

	gtk_widget_set_margin_top(expander, 4);
	gtk_widget_set_margin_bottom(expander, 6);

	if (hide_thoughts_active)
		gtk_widget_set_visible(expander, FALSE);

	return expander;
}

/* Parse message into sequential widgets: text paragraphs, code blocks, math blocks, and think blocks */
static void populate_message_blocks(GtkWidget *container, const gchar *raw_text)
{
	if (!raw_text || !*raw_text)
		return;

	gchar *normalized_input = ai_sidekick_normalize_math_delimiters(raw_text);
	const gchar *p = normalized_input;
	while (*p)
	{
		const gchar *code_start = strstr(p, "```");
		const gchar *math_start = strstr(p, "$$");
		const gchar *think_start = strstr(p, "<think>");

		enum { BLOCK_NONE, BLOCK_CODE, BLOCK_MATH, BLOCK_THINK } block_type = BLOCK_NONE;
		const gchar *next_block = NULL;

		if (code_start)
		{
			next_block = code_start;
			block_type = BLOCK_CODE;
		}
		if (math_start && (!next_block || math_start < next_block))
		{
			next_block = math_start;
			block_type = BLOCK_MATH;
		}
		if (think_start && (!next_block || think_start < next_block))
		{
			next_block = think_start;
			block_type = BLOCK_THINK;
		}

		/* Emit preceding text segment */
		if (next_block && next_block > p)
		{
			gchar *text_segment = g_strndup(p, next_block - p);
			g_strchomp(text_segment);
			if (*text_segment)
			{
				gchar *markup = ai_sidekick_markdown_to_pango(text_segment);
				GtkWidget *lbl = gtk_label_new(NULL);
				gtk_label_set_markup(GTK_LABEL(lbl), markup);
				if (message_font && *message_font)
					apply_custom_font(lbl, message_font);
				gtk_label_set_xalign(GTK_LABEL(lbl), 0.0);
				gtk_label_set_selectable(GTK_LABEL(lbl), TRUE);
				gtk_label_set_line_wrap(GTK_LABEL(lbl), TRUE);
				g_signal_connect(lbl, "activate-link", G_CALLBACK(on_label_activate_link), NULL);
				gtk_box_pack_start(GTK_BOX(container), lbl, FALSE, FALSE, 0);
				g_free(markup);
			}
			g_free(text_segment);
			p = next_block;
		}

		/* Process code block */
		if (block_type == BLOCK_CODE && next_block)
		{
			const gchar *line_end = strchr(p + 3, '\n');
			gchar *lang = NULL;
			if (line_end)
			{
				lang = g_strndup(p + 3, line_end - (p + 3));
				g_strstrip(lang);
				p = line_end + 1;
			}
			else
			{
				p += 3;
			}

			const gchar *code_end = strstr(p, "```");
			gchar *code_content = NULL;
			if (code_end)
			{
				code_content = g_strndup(p, code_end - p);
				p = code_end + 3;
			}
			else
			{
				code_content = g_strdup(p);
				p += strlen(p);
			}

			GtkWidget *code_widget = create_code_block_widget(lang, code_content);
			gtk_box_pack_start(GTK_BOX(container), code_widget, FALSE, FALSE, 6);

			g_free(lang);
			g_free(code_content);
			continue;
		}

		/* Process think block */
		if (block_type == BLOCK_THINK && next_block)
		{
			p += 7; /* skip <think> */
			const gchar *think_end = strstr(p, "</think>");
			gchar *think_content = NULL;
			if (think_end)
			{
				think_content = g_strndup(p, think_end - p);
				p = think_end + 8;
			}
			else
			{
				think_content = g_strdup(p);
				p += strlen(p);
			}

			g_strstrip(think_content);
			if (*think_content)
			{
				GtkWidget *think_widget = create_thinking_block_widget(think_content);
				gtk_box_pack_start(GTK_BOX(container), think_widget, FALSE, FALSE, 4);
			}
			g_free(think_content);
			continue;
		}

		/* Process math block */
		if (block_type == BLOCK_MATH && next_block)
		{
			p += 2;
			const gchar *math_end = strstr(p, "$$");
			gchar *math_content = NULL;
			if (math_end)
			{
				math_content = g_strndup(p, math_end - p);
				p = math_end + 2;
			}
			else
			{
				math_content = g_strdup(p);
				p += strlen(p);
			}

			/* Skip leading newlines after math block */
			while (*p == '\r' || *p == '\n')
				p++;

			g_strstrip(math_content);
			GtkWidget *math_widget = create_math_block_widget(math_content);
			gtk_box_pack_start(GTK_BOX(container), math_widget, FALSE, FALSE, 0);

			g_free(math_content);
			continue;
		}

		/* Remaining text till end */
		gchar *trimmed = g_strdup(p);
		g_strchomp(trimmed);
		if (*trimmed)
		{
			gchar *markup = ai_sidekick_markdown_to_pango(trimmed);
			GtkWidget *lbl = gtk_label_new(NULL);
			gtk_label_set_markup(GTK_LABEL(lbl), markup);
			if (message_font && *message_font)
				apply_custom_font(lbl, message_font);
			gtk_label_set_xalign(GTK_LABEL(lbl), 0.0);
			gtk_label_set_selectable(GTK_LABEL(lbl), TRUE);
			gtk_label_set_line_wrap(GTK_LABEL(lbl), TRUE);
			g_signal_connect(lbl, "activate-link", G_CALLBACK(on_label_activate_link), NULL);
			gtk_box_pack_start(GTK_BOX(container), lbl, FALSE, FALSE, 0);
			g_free(markup);
		}
		g_free(trimmed);
		break;
	}
	g_free(normalized_input);
}

static void init_viewer_css(void)
{
	static gboolean css_initialized = FALSE;
	if (css_initialized)
		return;
	css_initialized = TRUE;

	GtkCssProvider *css_prov = gtk_css_provider_new();
	const gchar *custom_css =
		"/* Flatter, modern button style for AI-Sidekick */\n"
		".ai-sidekick-panel button, "
		".ai-sidekick-viewer button {\n"
		"  background-image: none;\n"
		"  border-radius: 4px;\n"
		"  border: 1px solid alpha(currentColor, 0.18);\n"
		"  box-shadow: none;\n"
		"  text-shadow: none;\n"
		"  padding: 3px 8px;\n"
		"  transition: all 150ms ease-in-out;\n"
		"}\n"
		".ai-sidekick-panel button:hover, "
		".ai-sidekick-viewer button:hover {\n"
		"  background-image: none;\n"
		"  background-color: alpha(currentColor, 0.08);\n"
		"  border-color: alpha(currentColor, 0.35);\n"
		"}\n"
		".ai-sidekick-panel button:active, "
		".ai-sidekick-viewer button:active {\n"
		"  background-image: none;\n"
		"  background-color: alpha(currentColor, 0.16);\n"
		"}\n"
		"/* Notable math block frame */\n"
		"frame.ai-sidekick-math-block > border {\n"
		"  background-color: alpha(currentColor, 0.05);\n"
		"  border: 1px solid alpha(currentColor, 0.15);\n"
		"  border-radius: 5px;\n"
		"}\n"
		"/* Focused search match highlight */\n"
		".ai-match-highlight {\n"
		"  background-color: alpha(#3584e4, 0.12);\n"
		"  border-left: 3px solid #3584e4;\n"
		"}\n";

	gtk_css_provider_load_from_data(css_prov, custom_css, -1, NULL);
	gtk_style_context_add_provider_for_screen(
		gdk_screen_get_default(),
		GTK_STYLE_PROVIDER(css_prov),
		GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
	g_object_unref(css_prov);
}

/* -------------------------------------------------------------------------- */
/* Viewer Interface Implementations                                           */
/* -------------------------------------------------------------------------- */

static GtkWidget *viewer_gtk_create_widget(void)
{
	if (gtk_scrolled_window)
		return gtk_scrolled_window;

	init_viewer_css();

	gtk_scrolled_window = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(gtk_scrolled_window),
	                               GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_style_context_add_class(gtk_widget_get_style_context(gtk_scrolled_window), "ai-sidekick-viewer");

	gtk_list_box = gtk_list_box_new();
	gtk_list_box_set_selection_mode(GTK_LIST_BOX(gtk_list_box), GTK_SELECTION_NONE);
	gtk_container_add(GTK_CONTAINER(gtk_scrolled_window), gtk_list_box);

	if (!message_rows)
		message_rows = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);

	gtk_widget_show_all(gtk_scrolled_window);
	return gtk_scrolled_window;
}

static void on_viewer_open_attachment_clicked(GtkButton *btn, gpointer user_data)
{
	(void)btn;
	gint64 att_id = (gint64)(gintptr)user_data;
	AIAttachmentInfo *att = db_attachment_get(att_id);
	if (!att)
		return;
	ai_sidekick_attachment_open_file(att, NULL);
	db_free_attachment_info(att);
}

static void viewer_gtk_append_user_message(const gchar *id_str, const gchar *raw_text,
                                           gboolean is_queued, const gchar *timestamp)
{
	if (!gtk_list_box)
		return;

	GtkWidget *row = gtk_list_box_row_new();
	GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
	gtk_widget_set_margin_start(vbox, 10);
	gtk_widget_set_margin_end(vbox, 10);
	gtk_widget_set_margin_top(vbox, 8);
	gtk_widget_set_margin_bottom(vbox, 8);
	gtk_container_add(GTK_CONTAINER(row), vbox);

	/* Header bar */
	GtkWidget *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	GtkWidget *role_label = gtk_label_new(NULL);
	gtk_label_set_markup(GTK_LABEL(role_label), "<span weight=\"bold\" color=\"#89b4fa\">You</span>");
	gtk_box_pack_start(GTK_BOX(header), role_label, FALSE, FALSE, 0);

	GtkWidget *ts_lbl = gtk_label_new(NULL);
	if (timestamp && *timestamp)
	{
		gchar *ts_markup = g_strdup_printf("<span size=\"small\" color=\"#7f849c\">%s</span>", timestamp);
		gtk_label_set_markup(GTK_LABEL(ts_lbl), ts_markup);
		g_free(ts_markup);
	}
	gtk_box_pack_start(GTK_BOX(header), ts_lbl, FALSE, FALSE, 0);
	g_object_set_data(G_OBJECT(row), "ts-label", ts_lbl);
	g_object_set_data(G_OBJECT(row), "header-box", header);

	if (is_queued)
	{
		GtkWidget *badge = gtk_label_new(NULL);
		gtk_label_set_markup(GTK_LABEL(badge), "<span size=\"small\" weight=\"bold\" color=\"#fab387\">[Queued]</span>");
		gtk_box_pack_start(GTK_BOX(header), badge, FALSE, FALSE, 0);
		g_object_set_data(G_OBJECT(row), "queued-badge", badge);

		GtkWidget *cancel_btn = gtk_button_new_with_label("Cancel");
		gtk_widget_set_can_focus(cancel_btn, FALSE);
		g_signal_connect_data(cancel_btn, "clicked", G_CALLBACK(on_cancel_queued_clicked),
		                      g_strdup(id_str), closure_free_data, 0);
		gtk_box_pack_end(GTK_BOX(header), cancel_btn, FALSE, FALSE, 0);
		g_object_set_data(G_OBJECT(row), "cancel-btn", cancel_btn);
	}

	/* Show one button at header row if math equation detected */
	if (ai_sidekick_has_math(raw_text))
	{
		GtkWidget *browser_btn = gtk_button_new_with_label("↗ View in Browser");
		gtk_widget_set_tooltip_text(browser_btn, "Render equations with MathJax in default web browser");
		g_signal_connect_data(browser_btn, "clicked", G_CALLBACK(on_open_in_browser),
		                      g_strdup(raw_text), closure_free_data, 0);
		gtk_box_pack_end(GTK_BOX(header), browser_btn, FALSE, FALSE, 0);
	}

	/* Collapse / Expand message button */
	GtkWidget *collapse_btn = gtk_button_new_with_label(_("Collapse"));
	gtk_widget_set_tooltip_text(collapse_btn, _("Collapse message display"));
	g_signal_connect(collapse_btn, "clicked", G_CALLBACK(on_message_collapse_toggled), row);
	gtk_box_pack_end(GTK_BOX(header), collapse_btn, FALSE, FALSE, 0);
	g_object_set_data(G_OBJECT(row), "collapse-btn", collapse_btn);

	/* Copy message button */
	GtkWidget *copy_btn = gtk_button_new_with_label("Copy");
	gtk_widget_set_tooltip_text(copy_btn, "Copy message text to clipboard");
	g_signal_connect_data(copy_btn, "clicked", G_CALLBACK(on_copy_text_clicked),
	                      g_strdup(raw_text ? raw_text : ""), closure_free_data, 0);
	gtk_box_pack_end(GTK_BOX(header), copy_btn, FALSE, FALSE, 0);

	if (!is_queued)
		add_branch_button_to_header(row, header, id_str);

	gtk_box_pack_start(GTK_BOX(vbox), header, FALSE, FALSE, 0);

	/* Collapsed 1st-line preview */
	GtkWidget *collapsed_label = gtk_label_new(NULL);
	if (message_font && *message_font)
		apply_custom_font(collapsed_label, message_font);
	gtk_label_set_xalign(GTK_LABEL(collapsed_label), 0.0);
	gtk_label_set_selectable(GTK_LABEL(collapsed_label), TRUE);
	gtk_label_set_lines(GTK_LABEL(collapsed_label), 1);
	gtk_label_set_ellipsize(GTK_LABEL(collapsed_label), PANGO_ELLIPSIZE_END);
	gchar *first_line = get_first_line(raw_text);
	gtk_label_set_text(GTK_LABEL(collapsed_label), first_line ? first_line : "");
	g_free(first_line);
	gtk_widget_set_no_show_all(collapsed_label, TRUE);
	gtk_widget_hide(collapsed_label);
	gtk_box_pack_start(GTK_BOX(vbox), collapsed_label, FALSE, FALSE, 0);

	/* Show attachment pills if any are associated with this user message */
	gint64 msg_db_id = 0;
	if (id_str && g_str_has_prefix(id_str, "msg_"))
		msg_db_id = g_ascii_strtoll(id_str + 4, NULL, 10);
	else if (id_str && g_str_has_prefix(id_str, "u_"))
		msg_db_id = g_ascii_strtoll(id_str + 2, NULL, 10);

	if (msg_db_id > 0)
	{
		GList *msg_atts = db_attachment_list_by_message(msg_db_id);
		if (msg_atts)
		{
			GtkWidget *att_bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
			gtk_widget_set_margin_top(att_bar, 2);
			gtk_widget_set_margin_bottom(att_bar, 2);

			for (GList *iter = msg_atts; iter != NULL; iter = iter->next)
			{
				AIAttachmentInfo *att = (AIAttachmentInfo *)iter->data;
				gchar *btn_label = g_strdup_printf("📎 %s", att->original_filename ? att->original_filename : "attachment");
				GtkWidget *pill_btn = gtk_button_new_with_label(btn_label);
				g_free(btn_label);
				gtk_widget_set_can_focus(pill_btn, FALSE);
				gtk_widget_set_tooltip_text(pill_btn, _("Open read-only copy"));
				g_signal_connect_data(pill_btn, "clicked", G_CALLBACK(on_viewer_open_attachment_clicked),
				                      GINT_TO_POINTER((gint)att->id), NULL, 0);
				gtk_box_pack_start(GTK_BOX(att_bar), pill_btn, FALSE, FALSE, 0);
			}
			db_free_attachment_list(msg_atts);
			gtk_box_pack_start(GTK_BOX(vbox), att_bar, FALSE, FALSE, 0);
		}
	}

	/* Body text */
	GtkWidget *body_label = gtk_label_new(raw_text);
	if (message_font && *message_font)
		apply_custom_font(body_label, message_font);
	gtk_label_set_xalign(GTK_LABEL(body_label), 0.0);
	gtk_label_set_selectable(GTK_LABEL(body_label), TRUE);
	gtk_label_set_line_wrap(GTK_LABEL(body_label), TRUE);
	gtk_box_pack_start(GTK_BOX(vbox), body_label, FALSE, FALSE, 0);

	g_object_set_data(G_OBJECT(row), "body-widget", body_label);
	g_object_set_data(G_OBJECT(row), "collapsed-label", collapsed_label);
	g_object_set_data(G_OBJECT(row), "is-user-msg", GINT_TO_POINTER(1));
	g_object_set_data(G_OBJECT(row), "is-collapsed", GINT_TO_POINTER(0));
	g_object_set_data_full(G_OBJECT(row), "id-str", g_strdup(id_str ? id_str : ""), g_free);
	g_object_set_data_full(G_OBJECT(row), "raw-text", g_strdup(raw_text ? raw_text : ""), g_free);

	gtk_widget_show_all(row);
	gtk_list_box_insert(GTK_LIST_BOX(gtk_list_box), row, -1);

	if (id_str && message_rows)
		g_hash_table_insert(message_rows, g_strdup(id_str), row);

	scroll_to_bottom();
}

static GtkWidget *find_corresponding_user_row(const gchar *ai_id_str)
{
	if (!ai_id_str || !message_rows)
		return NULL;

	/* If AI id is "a_123", corresponding user id is "u_123" */
	if (g_str_has_prefix(ai_id_str, "a_"))
	{
		gchar *u_id = g_strdup_printf("u_%s", ai_id_str + 2);
		GtkWidget *user_row = (GtkWidget *)g_hash_table_lookup(message_rows, u_id);
		g_free(u_id);
		if (user_row)
			return user_row;
	}
	/* If AI id is "msg_4" (even), corresponding user id is "msg_3" (odd) */
	else if (g_str_has_prefix(ai_id_str, "msg_"))
	{
		gint64 num = g_ascii_strtoll(ai_id_str + 4, NULL, 10);
		if (num > 1)
		{
			gchar *u_id = g_strdup_printf("msg_%" G_GINT64_FORMAT, num - 1);
			GtkWidget *user_row = (GtkWidget *)g_hash_table_lookup(message_rows, u_id);
			g_free(u_id);
			if (user_row)
				return user_row;
		}
	}

	return NULL;
}

static gchar *ai_sidekick_resolve_message_sender_name(const gchar *id_str)
{
	if (!id_str || !*id_str)
		return NULL;

	if (g_str_has_prefix(id_str, "msg_"))
	{
		gint64 msg_id = g_ascii_strtoll(id_str + 4, NULL, 10);
		if (msg_id > 0)
		{
			AIMessageInfo *info = db_message_get(msg_id);
			if (info)
			{
				gchar *name = NULL;
				if (info->role == AI_ROLE_ERROR || info->role == 4)
				{
					name = g_strdup("Error");
				}
				else if (info->role == AI_ROLE_TOOL || info->role == 3 || info->role == AI_ROLE_SYSTEM)
				{
					name = g_strdup("System");
				}
				else
				{
					name = db_get_model_display_name(info->ai_model_id);
				}
				db_free_message_info(info);
				if (name && *name)
					return name;
				g_free(name);
			}
		}
	}
	else if (g_str_has_prefix(id_str, "a_"))
	{
		if (active_model_id > 0)
			return db_get_model_display_name(active_model_id);
	}

	return NULL;
}

static void viewer_gtk_append_ai_placeholder(const gchar *id_str, const gchar *timestamp, const gchar *sender_name)
{
	if (!gtk_list_box)
		return;

	GtkWidget *row = gtk_list_box_row_new();
	GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
	gtk_widget_set_margin_start(vbox, 10);
	gtk_widget_set_margin_end(vbox, 10);
	gtk_widget_set_margin_top(vbox, 8);
	gtk_widget_set_margin_bottom(vbox, 8);
	gtk_container_add(GTK_CONTAINER(row), vbox);

	/* Determine display name for message sender / role */
	const gchar *display_name = sender_name;
	gchar *resolved_name = NULL;
	if (id_str && g_str_has_prefix(id_str, "msg_"))
	{
		gint64 msg_id = g_ascii_strtoll(id_str + 4, NULL, 10);
		if (msg_id > 0)
		{
			AIMessageInfo *info = db_message_get(msg_id);
			if (info)
			{
				if (info->role == AI_ROLE_ERROR || info->role == 4)
				{
					display_name = "Error";
				}
				else if (info->role == AI_ROLE_TOOL || info->role == 3 || info->role == AI_ROLE_SYSTEM)
				{
					display_name = "System";
				}
				else if (!display_name || !*display_name)
				{
					resolved_name = db_get_model_display_name(info->ai_model_id);
					if (resolved_name && *resolved_name)
						display_name = resolved_name;
					else
						display_name = "AI Assistant";
				}
				db_free_message_info(info);
			}
		}
	}
	if (!display_name || !*display_name)
	{
		resolved_name = ai_sidekick_resolve_message_sender_name(id_str);
		if (resolved_name && *resolved_name)
			display_name = resolved_name;
		else
			display_name = "AI Assistant";
	}

	/* Header bar */
	GtkWidget *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	GtkWidget *role_label = gtk_label_new(NULL);
	const gchar *color = "#a6e3a1";
	if (g_strcmp0(display_name, "Error") == 0)
		color = "#f38ba8";
	else if (g_strcmp0(display_name, "System") == 0)
		color = "#fab387";

	gchar *escaped = g_markup_escape_text(display_name, -1);
	gchar *role_markup = g_strdup_printf("<span weight=\"bold\" color=\"%s\">%s</span>", color, escaped);
	gtk_label_set_markup(GTK_LABEL(role_label), role_markup);
	g_free(role_markup);
	g_free(escaped);
	g_free(resolved_name);
	gtk_box_pack_start(GTK_BOX(header), role_label, FALSE, FALSE, 0);
	g_object_set_data(G_OBJECT(row), "role-label", role_label);

	GtkWidget *ts_lbl = gtk_label_new(NULL);
	if (timestamp && *timestamp)
	{
		gchar *ts_markup = g_strdup_printf("<span size=\"small\" color=\"#7f849c\">%s</span>", timestamp);
		gtk_label_set_markup(GTK_LABEL(ts_lbl), ts_markup);
		g_free(ts_markup);
	}
	gtk_box_pack_start(GTK_BOX(header), ts_lbl, FALSE, FALSE, 0);
	g_object_set_data(G_OBJECT(row), "ts-label", ts_lbl);
	g_object_set_data(G_OBJECT(row), "header-box", header);

	/* Spinner for streaming activity */
	active_ai_spinner = gtk_spinner_new();
	gtk_spinner_start(GTK_SPINNER(active_ai_spinner));
	gtk_box_pack_start(GTK_BOX(header), active_ai_spinner, FALSE, FALSE, 0);

	/* Stop button */
	active_ai_stop_btn = gtk_button_new_with_label("■ Stop");
	gtk_widget_set_tooltip_text(active_ai_stop_btn, "Stop generating response");
	g_signal_connect(active_ai_stop_btn, "clicked", G_CALLBACK(on_stop_stream_clicked), NULL);
	gtk_box_pack_end(GTK_BOX(header), active_ai_stop_btn, FALSE, FALSE, 0);

	gtk_box_pack_start(GTK_BOX(vbox), header, FALSE, FALSE, 0);

	/* Collapsed 1st-line preview */
	GtkWidget *collapsed_label = gtk_label_new(NULL);
	if (message_font && *message_font)
		apply_custom_font(collapsed_label, message_font);
	gtk_label_set_xalign(GTK_LABEL(collapsed_label), 0.0);
	gtk_label_set_selectable(GTK_LABEL(collapsed_label), TRUE);
	gtk_label_set_lines(GTK_LABEL(collapsed_label), 1);
	gtk_label_set_ellipsize(GTK_LABEL(collapsed_label), PANGO_ELLIPSIZE_END);
	gtk_widget_set_no_show_all(collapsed_label, TRUE);
	gtk_widget_hide(collapsed_label);
	gtk_box_pack_start(GTK_BOX(vbox), collapsed_label, FALSE, FALSE, 0);

	/* Content container */
	active_ai_content_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
	gtk_box_pack_start(GTK_BOX(vbox), active_ai_content_box, FALSE, FALSE, 0);
	g_object_set_data(G_OBJECT(row), "content-box", active_ai_content_box);
	g_object_set_data(G_OBJECT(row), "body-widget", active_ai_content_box);
	g_object_set_data(G_OBJECT(row), "collapsed-label", collapsed_label);
	g_object_set_data(G_OBJECT(row), "is-ai-msg", GINT_TO_POINTER(1));
	g_object_set_data(G_OBJECT(row), "is-collapsed", GINT_TO_POINTER(0));

	/* Interim stream label */
	active_ai_stream_label = gtk_label_new("");
	if (message_font && *message_font)
		apply_custom_font(active_ai_stream_label, message_font);
	gtk_label_set_xalign(GTK_LABEL(active_ai_stream_label), 0.0);
	gtk_label_set_selectable(GTK_LABEL(active_ai_stream_label), TRUE);
	gtk_label_set_line_wrap(GTK_LABEL(active_ai_stream_label), TRUE);
	gtk_box_pack_start(GTK_BOX(active_ai_content_box), active_ai_stream_label, FALSE, FALSE, 0);

	active_ai_row = row;

	/* Find corresponding user row to insert immediately after it */
	GtkWidget *user_row = find_corresponding_user_row(id_str);
	gint target_idx = -1;
	if (user_row && GTK_IS_LIST_BOX_ROW(user_row))
	{
		gint u_idx = gtk_list_box_row_get_index(GTK_LIST_BOX_ROW(user_row));
		if (u_idx >= 0)
			target_idx = u_idx + 1;
	}

	gtk_widget_show_all(row);
	gtk_list_box_insert(GTK_LIST_BOX(gtk_list_box), row, target_idx);

	if (id_str && message_rows)
		g_hash_table_insert(message_rows, g_strdup(id_str), row);

	if (target_idx == -1)
		scroll_to_bottom();
	else
		scroll_row_into_view(row);
}

static void viewer_gtk_update_ai_stream(const gchar *id_str, const gchar *chunk_text,
                                        const gchar *full_accumulated_text)
{
	(void)id_str;
	(void)chunk_text;

	if (active_ai_stream_label && full_accumulated_text)
	{
		gtk_label_set_text(GTK_LABEL(active_ai_stream_label), full_accumulated_text);
		if (active_ai_row)
			scroll_row_into_view(active_ai_row);
		else
			scroll_to_bottom();
	}
}

static void viewer_gtk_finalize_ai_message(const gchar *id_str, const gchar *final_text,
                                          gboolean was_aborted)
{
	GtkWidget *row = NULL;
	if (id_str && message_rows)
		row = (GtkWidget *)g_hash_table_lookup(message_rows, id_str);
	if (!row && active_ai_row)
		row = active_ai_row;

	if (!row)
		return;

	/* Stop spinner and remove stop button */
	if (active_ai_spinner)
	{
		gtk_spinner_stop(GTK_SPINNER(active_ai_spinner));
		gtk_widget_destroy(active_ai_spinner);
		active_ai_spinner = NULL;
	}
	if (active_ai_stop_btn)
	{
		gtk_widget_destroy(active_ai_stop_btn);
		active_ai_stop_btn = NULL;
	}

	GtkWidget *content_box = (GtkWidget *)g_object_get_data(G_OBJECT(row), "content-box");
	if (!content_box)
		content_box = active_ai_content_box;

	/* Populate full rich blocks */
	if (content_box)
	{
		/* Destroy interim streaming label */
		if (active_ai_stream_label)
		{
			gtk_widget_destroy(active_ai_stream_label);
			active_ai_stream_label = NULL;
		}

		/* Add aborted notice if interrupted */
		if (was_aborted)
		{
			GtkWidget *abort_lbl = gtk_label_new(NULL);
			gtk_label_set_markup(GTK_LABEL(abort_lbl), "<span size=\"small\" color=\"#f38ba8\"><i>[Generation Aborted]</i></span>");
			gtk_label_set_xalign(GTK_LABEL(abort_lbl), 0.0);
			gtk_box_pack_start(GTK_BOX(content_box), abort_lbl, FALSE, FALSE, 2);
		}

		/* Populate structured blocks */
		populate_message_blocks(content_box, final_text);
		gtk_widget_show_all(content_box);
	}

	/* Update collapsed 1st-line preview */
	GtkWidget *collapsed_lbl = (GtkWidget *)g_object_get_data(G_OBJECT(row), "collapsed-label");
	if (collapsed_lbl && GTK_IS_LABEL(collapsed_lbl))
	{
		gchar *first_line = get_first_line_ai(final_text);
		gtk_label_set_text(GTK_LABEL(collapsed_lbl), first_line ? first_line : "");
		g_free(first_line);
	}

	/* Show header action buttons: Collapse, View in Browser, Copy, Copy Thoughts */
	GtkWidget *header = (GtkWidget *)g_object_get_data(G_OBJECT(row), "header-box");
	if (header && GTK_IS_BOX(header))
	{
		/* Collapse / Expand message button */
		GtkWidget *collapse_btn = (GtkWidget *)g_object_get_data(G_OBJECT(row), "collapse-btn");
		if (!collapse_btn)
		{
			gboolean is_coll = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(row), "is-collapsed"));
			collapse_btn = gtk_button_new_with_label(is_coll ? _("Expand") : _("Collapse"));
			gtk_widget_set_tooltip_text(collapse_btn, is_coll ? _("Expand message display") : _("Collapse message display"));
			g_signal_connect(collapse_btn, "clicked", G_CALLBACK(on_message_collapse_toggled), row);
			gtk_box_pack_end(GTK_BOX(header), collapse_btn, FALSE, FALSE, 0);
			g_object_set_data(G_OBJECT(row), "collapse-btn", collapse_btn);
			gtk_widget_show(collapse_btn);
		}

		/* The message as a web page (with its tables, highlighted code and
		 * MathJax equations), e.g. on Windows without the WebKit preview */
		{
			GtkWidget *browser_btn = gtk_button_new_with_label("↗ View in Browser");
			gtk_widget_set_tooltip_text(browser_btn, ai_sidekick_has_math(final_text) ?
				"Open the message in the default web browser, with the equations rendered by MathJax" :
				"Open the message in the default web browser");
			g_signal_connect_data(browser_btn, "clicked", G_CALLBACK(on_open_in_browser),
			                      g_strdup(final_text), closure_free_data, 0);
			gtk_box_pack_end(GTK_BOX(header), browser_btn, FALSE, FALSE, 0);
			gtk_widget_show(browser_btn);
		}

		/* Copy response text (stripped of thoughts) */
		gchar *cleaned_msg = strip_thought_process(final_text);
		GtkWidget *copy_btn = gtk_button_new_with_label("Copy");
		gtk_widget_set_tooltip_text(copy_btn, "Copy message text to clipboard");
		g_signal_connect_data(copy_btn, "clicked", G_CALLBACK(on_copy_text_clicked),
		                      cleaned_msg, closure_free_data, 0);
		gtk_box_pack_end(GTK_BOX(header), copy_btn, FALSE, FALSE, 0);
		gtk_widget_show(copy_btn);

		/* Copy thought process text if present */
		gchar *thoughts = extract_thought_process(final_text);
		if (thoughts && *thoughts)
		{
			GtkWidget *copy_th_btn = gtk_button_new_with_label("Copy Thoughts");
			gtk_widget_set_tooltip_text(copy_th_btn, "Copy thought process text to clipboard");
			g_signal_connect_data(copy_th_btn, "clicked", G_CALLBACK(on_copy_text_clicked),
			                      thoughts, closure_free_data, 0);
			gtk_box_pack_end(GTK_BOX(header), copy_th_btn, FALSE, FALSE, 0);
			gtk_widget_show(copy_th_btn);
		}
		else
		{
			g_free(thoughts);
		}

		add_branch_button_to_header(row, header, id_str);
	}

	/* Maintain collapsed state if previously marked */
	gboolean is_coll = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(row), "is-collapsed"));
	if (is_coll)
	{
		if (content_box)
			gtk_widget_hide(content_box);
		if (collapsed_lbl)
			gtk_widget_show(collapsed_lbl);
	}

	active_ai_row = NULL;
	active_ai_content_box = NULL;
	scroll_to_bottom();
}

static void viewer_gtk_update_message_timestamp(const gchar *id_str, const gchar *timestamp)
{
	if (!id_str || !timestamp || !message_rows)
		return;

	GtkWidget *row = (GtkWidget *)g_hash_table_lookup(message_rows, id_str);
	if (!row)
		return;

	GtkWidget *ts_lbl = (GtkWidget *)g_object_get_data(G_OBJECT(row), "ts-label");
	GtkWidget *header = (GtkWidget *)g_object_get_data(G_OBJECT(row), "header-box");

	if (!ts_lbl && header && GTK_IS_BOX(header))
	{
		ts_lbl = gtk_label_new(NULL);
		g_object_set_data(G_OBJECT(row), "ts-label", ts_lbl);
		gtk_box_pack_start(GTK_BOX(header), ts_lbl, FALSE, FALSE, 0);
	}

	if (ts_lbl && GTK_IS_LABEL(ts_lbl))
	{
		gchar *ts_markup = g_strdup_printf("<span size=\"small\" color=\"#7f849c\">%s</span>", timestamp);
		gtk_label_set_markup(GTK_LABEL(ts_lbl), ts_markup);
		g_free(ts_markup);
		gtk_widget_show(ts_lbl);
	}

	/* If message was queued, remove queued badge and cancel button */
	GtkWidget *badge = (GtkWidget *)g_object_get_data(G_OBJECT(row), "queued-badge");
	if (badge)
	{
		gtk_widget_destroy(badge);
		g_object_set_data(G_OBJECT(row), "queued-badge", NULL);
	}
	GtkWidget *cancel_btn = (GtkWidget *)g_object_get_data(G_OBJECT(row), "cancel-btn");
	if (cancel_btn)
	{
		gtk_widget_destroy(cancel_btn);
		g_object_set_data(G_OBJECT(row), "cancel-btn", NULL);
		if (header && GTK_IS_BOX(header))
			add_branch_button_to_header(row, header, id_str);
	}
}

static void viewer_gtk_update_message_sender_name(const gchar *id_str, const gchar *sender_name)
{
	if (!id_str || !sender_name)
		return;

	GtkWidget *row = NULL;
	if (message_rows)
		row = (GtkWidget *)g_hash_table_lookup(message_rows, id_str);
	if (!row && active_ai_row)
		row = active_ai_row;

	if (!row)
		return;

	GtkWidget *role_label = (GtkWidget *)g_object_get_data(G_OBJECT(row), "role-label");
	if (role_label && GTK_IS_LABEL(role_label))
	{
		const gchar *color = "#a6e3a1";
		if (g_strcmp0(sender_name, "Error") == 0)
			color = "#f38ba8";
		else if (g_strcmp0(sender_name, "System") == 0)
			color = "#fab387";

		gchar *escaped = g_markup_escape_text(sender_name, -1);
		gchar *markup = g_strdup_printf("<span weight=\"bold\" color=\"%s\">%s</span>", color, escaped);
		gtk_label_set_markup(GTK_LABEL(role_label), markup);
		g_free(markup);
		g_free(escaped);
	}
}

static void viewer_gtk_remove_queued_message(const gchar *id_str)
{
	if (!id_str || !message_rows || !gtk_list_box)
		return;

	GtkWidget *row = (GtkWidget *)g_hash_table_lookup(message_rows, id_str);
	if (row)
	{
		gtk_widget_destroy(row);
		g_hash_table_remove(message_rows, id_str);
	}
}

static void viewer_gtk_apply_theme(const gchar *theme_name)
{
	(void)theme_name;
	/* Native GTK widgets automatically follow current GTK desktop theme */
}

/* Highlight 'row' (NULL: none).  The highlighted row is held by a weak
 * pointer: rows are destroyed when the view is cleared or a message is
 * removed. */
static void set_highlighted_row(GtkWidget *row)
{
	if (highlighted_row)
	{
		gtk_style_context_remove_class(gtk_widget_get_style_context(highlighted_row), "ai-match-highlight");
		g_object_remove_weak_pointer(G_OBJECT(highlighted_row), (gpointer *)&highlighted_row);
	}
	highlighted_row = row;
	if (row)
	{
		g_object_add_weak_pointer(G_OBJECT(row), (gpointer *)&highlighted_row);
		gtk_style_context_add_class(gtk_widget_get_style_context(row), "ai-match-highlight");
	}
}

static void viewer_gtk_clear(void)
{
	if (!gtk_list_box)
		return;

	set_highlighted_row(NULL);
	GList *children = gtk_container_get_children(GTK_CONTAINER(gtk_list_box));
	for (GList *iter = children; iter != NULL; iter = iter->next)
	{
		gtk_widget_destroy(GTK_WIDGET(iter->data));
	}
	g_list_free(children);

	if (message_rows)
		g_hash_table_remove_all(message_rows);

	active_ai_row = NULL;
	active_ai_content_box = NULL;
	active_ai_stream_label = NULL;
	active_ai_spinner = NULL;
	active_ai_stop_btn = NULL;
}

static void viewer_gtk_destroy(void)
{
	viewer_gtk_clear();
	if (message_rows)
	{
		g_hash_table_destroy(message_rows);
		message_rows = NULL;
	}
	gtk_scrolled_window = NULL;
	gtk_list_box = NULL;
	/* The module stays loaded: as new for the next panel */
	hide_thoughts_active = FALSE;
}

typedef struct {
	GtkWidget *row;
} FocusScrollData;

static void on_focus_scroll_row_destroy(gpointer data, GObject *where_the_object_was)
{
	(void)where_the_object_was;
	FocusScrollData *fsd = (FocusScrollData *)data;
	fsd->row = NULL;
}

static gboolean on_focus_scroll_idle(gpointer user_data)
{
	FocusScrollData *fsd = (FocusScrollData *)user_data;
	if (fsd->row && GTK_IS_WIDGET(fsd->row) && gtk_widget_get_parent(fsd->row))
	{
		scroll_row_into_view(fsd->row);
		g_object_weak_unref(G_OBJECT(fsd->row), on_focus_scroll_row_destroy, fsd);
	}
	g_free(fsd);
	return G_SOURCE_REMOVE;
}

static void viewer_gtk_collapse_all_user(gboolean collapse)
{
	if (!gtk_list_box)
		return;

	GList *children = gtk_container_get_children(GTK_CONTAINER(gtk_list_box));
	for (GList *l = children; l != NULL; l = l->next)
	{
		GtkWidget *row = GTK_WIDGET(l->data);
		if (g_object_get_data(G_OBJECT(row), "is-user-msg"))
		{
			set_message_row_collapsed(row, collapse);
		}
	}
	g_list_free(children);
}

static void viewer_gtk_collapse_all_ai(gboolean collapse)
{
	if (!gtk_list_box)
		return;

	GList *children = gtk_container_get_children(GTK_CONTAINER(gtk_list_box));
	for (GList *l = children; l != NULL; l = l->next)
	{
		GtkWidget *row = GTK_WIDGET(l->data);
		if (g_object_get_data(G_OBJECT(row), "is-ai-msg"))
		{
			set_message_row_collapsed(row, collapse);
		}
	}
	g_list_free(children);
}

static void viewer_gtk_collapse_all_thoughts(gboolean collapse)
{
	if (!gtk_list_box || hide_thoughts_active)
		return;

	set_thought_blocks_expanded(gtk_list_box, !collapse);

	if (!collapse)
	{
		/* If expanding thoughts, ensure any AI message row containing thoughts is uncollapsed */
		GList *children = gtk_container_get_children(GTK_CONTAINER(gtk_list_box));
		for (GList *l = children; l != NULL; l = l->next)
		{
			GtkWidget *row = GTK_WIDGET(l->data);
			if (g_object_get_data(G_OBJECT(row), "is-ai-msg"))
			{
				gboolean has_thought = FALSE;
				GtkWidget *content_box = (GtkWidget *)g_object_get_data(G_OBJECT(row), "content-box");
				if (content_box && GTK_IS_CONTAINER(content_box))
				{
					GList *c_kids = gtk_container_get_children(GTK_CONTAINER(content_box));
					for (GList *k = c_kids; k != NULL; k = k->next)
					{
						if (g_object_get_data(G_OBJECT(k->data), "is-thought-block"))
						{
							has_thought = TRUE;
							break;
						}
					}
					g_list_free(c_kids);
				}
				if (has_thought)
					set_message_row_collapsed(row, FALSE);
			}
		}
		g_list_free(children);
	}
}

static void viewer_gtk_focus_message(const gchar *id_str, gboolean uncollapse_thoughts)
{
	if (!id_str || !message_rows)
		return;

	GtkWidget *row = (GtkWidget *)g_hash_table_lookup(message_rows, id_str);
	if (!row)
		return;

	/* If message was collapsed, uncollapse it so the match is visible */
	set_message_row_collapsed(row, FALSE);

	if (uncollapse_thoughts)
	{
		expand_thought_blocks_in_widget(row);
	}

	set_highlighted_row(row);

	scroll_row_into_view(row);

	FocusScrollData *fsd = g_new0(FocusScrollData, 1);
	fsd->row = row;
	g_object_weak_ref(G_OBJECT(row), on_focus_scroll_row_destroy, fsd);
	g_idle_add(on_focus_scroll_idle, fsd);
}

static GList *viewer_gtk_get_user_messages(void)
{
	if (!gtk_list_box)
		return NULL;

	GList *result = NULL;
	GList *children = gtk_container_get_children(GTK_CONTAINER(gtk_list_box));
	for (GList *l = children; l != NULL; l = l->next)
	{
		GtkWidget *row = GTK_WIDGET(l->data);
		if (GPOINTER_TO_INT(g_object_get_data(G_OBJECT(row), "is-user-msg")) == 1)
		{
			const gchar *id_str = (const gchar *)g_object_get_data(G_OBJECT(row), "id-str");
			const gchar *raw_text = (const gchar *)g_object_get_data(G_OBJECT(row), "raw-text");
			if (id_str && *id_str)
			{
				AiViewerUserMessage *um = g_new0(AiViewerUserMessage, 1);
				um->id_str = g_strdup(id_str);
				um->text = g_strdup(raw_text ? raw_text : "");
				result = g_list_append(result, um);
			}
		}
	}
	g_list_free(children);
	return result;
}

void ai_sidekick_free_user_messages(GList *list)
{
	for (GList *l = list; l != NULL; l = l->next)
	{
		AiViewerUserMessage *um = (AiViewerUserMessage *)l->data;
		if (um)
		{
			g_free(um->id_str);
			g_free(um->text);
			g_free(um);
		}
	}
	g_list_free(list);
}

/* Singleton vtable instance */
static AiSidekickViewer gtk_viewer_instance = {
	.name = "gtk-native",
	.create_widget = viewer_gtk_create_widget,
	.append_user_message = viewer_gtk_append_user_message,
	.append_ai_placeholder = viewer_gtk_append_ai_placeholder,
	.update_ai_stream = viewer_gtk_update_ai_stream,
	.finalize_ai_message = viewer_gtk_finalize_ai_message,
	.update_message_timestamp = viewer_gtk_update_message_timestamp,
	.update_message_sender_name = viewer_gtk_update_message_sender_name,
	.remove_queued_message = viewer_gtk_remove_queued_message,
	.apply_theme = viewer_gtk_apply_theme,
	.set_hide_thoughts = viewer_gtk_set_hide_thoughts,
	.focus_message = viewer_gtk_focus_message,
	.get_user_messages = viewer_gtk_get_user_messages,
	.clear = viewer_gtk_clear,
	.destroy = viewer_gtk_destroy,
	.collapse_all_user = viewer_gtk_collapse_all_user,
	.collapse_all_ai = viewer_gtk_collapse_all_ai,
	.collapse_all_thoughts = viewer_gtk_collapse_all_thoughts,
};

AiSidekickViewer *ai_sidekick_viewer_gtk_get(void)
{
	return &gtk_viewer_instance;
}

