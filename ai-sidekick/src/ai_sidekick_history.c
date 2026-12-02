/*
 *      ai_sidekick_history.c
 *
 *      Copyright 2025 AI-Sidekick Developers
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

#include "ai_sidekick_history.h"
#include "ai_sidekick_db.h"
#include "ai_sidekick_pref.h"

#include <glib/gi18n.h>
#include <string.h>

enum {
	COL_ID = 0,
	COL_TITLE,
	COL_SUBTITLE,
	COL_FIRST_MSG,
	COL_WEIGHT,
	COL_UPDATED_AT,
	NUM_COLS
};

struct _AIHistoryPanel {
	GtkWidget *root_widget;       /* GtkBox containing header, notebook */
	GtkWidget *header_label;      /* GtkLabel showing title and count */

	/* Notebook for dual tabs: Conversations | Search */
	GtkWidget *notebook;

	/* Tab 0: Conversations List */
	GtkWidget *conv_vbox;
	GtkWidget *search_entry;      /* GtkSearchEntry */
	GtkWidget *tree_view;         /* GtkTreeView */
	GtkListStore *store;          /* Backing storage */
	GtkTreeModelFilter *filter_model; /* Filtered model */
	GtkTreeViewColumn *col;
	GtkCellRenderer *title_renderer;
	GtkCellRenderer *sub_renderer;

	/* Tab 1: Full-Text Search */
	GtkWidget *fts_vbox;
	GtkWidget *fts_search_entry;  /* GtkSearchEntry for FTS5 */
	GtkWidget *fts_options_btn;   /* GtkToggleButton to toggle search options */
	GtkWidget *fts_options_box;   /* GtkBox containing target options container */
	GtkWidget *fts_check_user;    /* Checkbox: User messages */
	GtkWidget *fts_check_ai;      /* Checkbox: AI messages */
	GtkWidget *fts_check_thoughts;/* Checkbox: AI thoughts */
	GtkWidget *fts_status_label;  /* Status label showing match count */
	GtkWidget *fts_scroll;        /* Scrolled window */
	GtkWidget *fts_list_box;      /* GtkListBox containing result cards */

	GtkWidget *modal_dialog;      /* GtkDialog when in modal mode */
	GtkWidget *float_window;      /* GtkWindow when in float mode */
	GtkWidget *detached_window;   /* GtkWindow when in detached mode */

	AIHistoryPinMode pin_mode;
	gint64 active_conversation_id;

	gchar *search_query;

	AIHistorySelectCallback select_cb;
	gpointer select_data;

	AIHistorySelectMessageCallback select_msg_cb;
	gpointer select_msg_data;

	AIHistoryNewCallback new_cb;
	gpointer new_data;

	AIHistoryPinModeCallback pin_mode_cb;
	gpointer pin_mode_data;

	AIHistoryCloseCallback close_cb;
	gpointer close_data;
};

/* Forward declarations */
static void on_search_changed(GtkSearchEntry *entry, gpointer user_data);
static gboolean filter_visible_func(GtkTreeModel *model, GtkTreeIter *iter, gpointer data);
static void on_row_activated(GtkTreeView *tv, GtkTreePath *path, GtkTreeViewColumn *col, gpointer user_data);
static gboolean on_tree_view_button_press(GtkWidget *widget, GdkEventButton *event, gpointer user_data);
static gboolean on_tree_view_key_press(GtkWidget *widget, GdkEventKey *event, gpointer user_data);
static void on_title_edited(GtkCellRendererText *renderer, gchar *path_str, gchar *new_text, gpointer user_data);
static void on_title_editing_canceled(GtkCellRendererText *renderer, gpointer user_data);
static void on_ctx_load_activate(GtkMenuItem *item, gpointer user_data);
static void on_ctx_rename_activate(GtkMenuItem *item, gpointer user_data);
static void on_ctx_delete_activate(GtkMenuItem *item, gpointer user_data);
static void on_new_button_clicked(GtkButton *btn, gpointer user_data);
static void on_pin_button_clicked(GtkButton *btn, gpointer user_data);
static void on_close_button_clicked(GtkButton *btn, gpointer user_data);
static gboolean on_modal_delete_event(GtkWidget *widget, GdkEvent *event, gpointer user_data);
static void on_modal_response(GtkDialog *dialog, gint response_id, gpointer user_data);
static gboolean on_float_delete_event(GtkWidget *widget, GdkEvent *event, gpointer user_data);
static gboolean on_detached_delete_event(GtkWidget *widget, GdkEvent *event, gpointer user_data);
static void on_fts_search_changed(GtkSearchEntry *entry, gpointer user_data);
static void on_fts_target_toggled(GtkToggleButton *btn, gpointer user_data);
static void on_fts_options_toggled(GtkToggleButton *btn, gpointer user_data);
static void on_fts_row_activated(GtkListBox *box, GtkListBoxRow *row, gpointer user_data);
static gboolean on_fts_box_button_press(GtkWidget *widget, GdkEventButton *event, gpointer user_data);
static GtkWidget *create_search_result_row(AISidekickSearchResult *res);

static gchar *format_relative_time(gint64 unix_sec)
{
	if (unix_sec <= 0)
		return g_strdup(_("Just now"));

	/* Handle millisecond epoch timestamps */
	if (unix_sec > 100000000000LL)
		unix_sec /= 1000;

	GDateTime *now = g_date_time_new_now_local();
	gint64 now_sec = g_date_time_to_unix(now);
	g_date_time_unref(now);

	gint64 diff = now_sec - unix_sec;
	if (diff < 0)
		diff = 0;

	if (diff < 60)
		return g_strdup(_("Just now"));
	if (diff < 3600)
	{
		gint mins = (gint)(diff / 60);
		return g_strdup_printf(ngettext("%d min ago", "%d mins ago", mins), mins);
	}
	if (diff < 86400)
	{
		gint hours = (gint)(diff / 3600);
		return g_strdup_printf(ngettext("%d hr ago", "%d hrs ago", hours), hours);
	}
	if (diff < 172800)
		return g_strdup(_("Yesterday"));
	if (diff < 604800)
	{
		gint days = (gint)(diff / 86400);
		return g_strdup_printf(ngettext("%d day ago", "%d days ago", days), days);
	}

	GDateTime *dt = g_date_time_new_from_unix_local(unix_sec);
	if (!dt)
		return g_strdup(_("Older"));
	gchar *formatted = g_date_time_format(dt, "%b %d, %Y");
	g_date_time_unref(dt);
	if (formatted)
		return formatted;
	return g_strdup(_("Older"));
}

/* FlowWrap: Lightweight wrapper that constrains GtkFlowBox to natural width
 * so check buttons follow close to each other instead of spreading across wide panes. */
typedef struct _FlowWrap FlowWrap;
typedef struct _FlowWrapClass FlowWrapClass;

struct _FlowWrap {
	GtkEventBox parent_instance;
	GtkWidget *flow;
};

struct _FlowWrapClass {
	GtkEventBoxClass parent_class;
};

G_DEFINE_TYPE(FlowWrap, flow_wrap, GTK_TYPE_EVENT_BOX)

static void flow_wrap_get_preferred_width(GtkWidget *widget, gint *min, gint *nat)
{
	FlowWrap *wrap = (FlowWrap *)widget;
	if (min)
		*min = 120;
	if (nat)
	{
		gint total = 0;
		if (wrap->flow)
		{
			GList *ch = gtk_container_get_children(GTK_CONTAINER(wrap->flow));
			for (GList *l = ch; l != NULL; l = l->next)
			{
				gint cnat = 0;
				gtk_widget_get_preferred_width(GTK_WIDGET(l->data), NULL, &cnat);
				total += cnat;
			}
			guint col_spacing = gtk_flow_box_get_column_spacing(GTK_FLOW_BOX(wrap->flow));
			if (g_list_length(ch) > 1)
				total += (g_list_length(ch) - 1) * col_spacing;
			g_list_free(ch);
		}
		*nat = 420;
	}
}

static void flow_wrap_class_init(FlowWrapClass *klass)
{
	GtkWidgetClass *wclass = GTK_WIDGET_CLASS(klass);
	wclass->get_preferred_width = flow_wrap_get_preferred_width;
}

static void flow_wrap_init(FlowWrap *wrap)
{
	(void)wrap;
}

static GtkWidget *flow_wrap_new(GtkWidget *flow)
{
	FlowWrap *wrap = g_object_new(flow_wrap_get_type(), NULL);
	wrap->flow = flow;
	gtk_event_box_set_visible_window(GTK_EVENT_BOX(wrap), FALSE);
	gtk_widget_set_halign(GTK_WIDGET(wrap), GTK_ALIGN_START);
	gtk_container_add(GTK_CONTAINER(wrap), flow);
	return GTK_WIDGET(wrap);
}

AIHistoryPanel *ai_sidekick_history_panel_create(void)
{
	AIHistoryPanel *panel = g_new0(AIHistoryPanel, 1);
	panel->pin_mode = (AIHistoryPinMode)history_pin_mode;
	panel->active_conversation_id = db_get_active_conversation_id();

	/* Main VBox */
	panel->root_widget = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
	g_object_ref_sink(panel->root_widget);
	gtk_style_context_add_class(gtk_widget_get_style_context(panel->root_widget), "ai-sidekick-history");

	/* Header bar */
	GtkWidget *header_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
	gtk_container_set_border_width(GTK_CONTAINER(header_box), 4);

	panel->header_label = gtk_label_new(NULL);
	gtk_label_set_markup(GTK_LABEL(panel->header_label), "<b>Conversations</b>");
	gtk_box_pack_start(GTK_BOX(header_box), panel->header_label, FALSE, FALSE, 2);

	/* [+ New] button */
	GtkWidget *new_btn = gtk_button_new_with_label(_("+ New"));
	gtk_widget_set_tooltip_text(new_btn, _("Start a new conversation"));
	g_signal_connect(new_btn, "clicked", G_CALLBACK(on_new_button_clicked), panel);
	gtk_box_pack_start(GTK_BOX(header_box), new_btn, FALSE, FALSE, 2);

	/* [Pin ▾] button */
	GtkWidget *pin_btn = gtk_button_new_with_label(_("Pin ▾"));
	gtk_widget_set_tooltip_text(pin_btn, _("Change docking mode (Modal, Float, Side-by-Side, Top-Bottom)"));
	g_signal_connect(pin_btn, "clicked", G_CALLBACK(on_pin_button_clicked), panel);
	gtk_box_pack_end(GTK_BOX(header_box), pin_btn, FALSE, FALSE, 0);

	/* [✕] Close button */
	GtkWidget *close_btn = gtk_button_new();
	GtkWidget *close_icon = gtk_image_new_from_icon_name("window-close-symbolic", GTK_ICON_SIZE_BUTTON);
	gtk_button_set_image(GTK_BUTTON(close_btn), close_icon);
	gtk_widget_set_tooltip_text(close_btn, _("Close conversations panel"));
	g_signal_connect(close_btn, "clicked", G_CALLBACK(on_close_button_clicked), panel);
	gtk_box_pack_end(GTK_BOX(header_box), close_btn, FALSE, FALSE, 0);

	gtk_box_pack_start(GTK_BOX(panel->root_widget), header_box, FALSE, FALSE, 0);

	/* Notebook container for dual tabs (Conversations | Search) */
	panel->notebook = gtk_notebook_new();
	gtk_notebook_set_tab_pos(GTK_NOTEBOOK(panel->notebook), GTK_POS_TOP);

	/* Tab 0: Conversations list container */
	panel->conv_vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);

	/* Search entry for title filtering */
	GtkWidget *search_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	gtk_container_set_border_width(GTK_CONTAINER(search_box), 4);
	panel->search_entry = gtk_search_entry_new();
	gtk_entry_set_placeholder_text(GTK_ENTRY(panel->search_entry), _("Filter conversations..."));
	g_signal_connect(panel->search_entry, "search-changed", G_CALLBACK(on_search_changed), panel);
	gtk_box_pack_start(GTK_BOX(search_box), panel->search_entry, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(panel->conv_vbox), search_box, FALSE, FALSE, 0);

	/* Scrolled tree view */
	GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),
	                               GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(scroll), GTK_SHADOW_IN);

	panel->store = gtk_list_store_new(NUM_COLS,
	                                  G_TYPE_INT64,   /* COL_ID */
	                                  G_TYPE_STRING,  /* COL_TITLE */
	                                  G_TYPE_STRING,  /* COL_SUBTITLE */
	                                  G_TYPE_STRING,  /* COL_FIRST_MSG */
	                                  G_TYPE_INT,     /* COL_WEIGHT */
	                                  G_TYPE_INT64);  /* COL_UPDATED_AT */

	panel->filter_model = GTK_TREE_MODEL_FILTER(gtk_tree_model_filter_new(GTK_TREE_MODEL(panel->store), NULL));
	gtk_tree_model_filter_set_visible_func(panel->filter_model, filter_visible_func, panel, NULL);

	panel->tree_view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(panel->filter_model));
	gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(panel->tree_view), FALSE);
	gtk_tree_selection_set_mode(gtk_tree_view_get_selection(GTK_TREE_VIEW(panel->tree_view)),
	                            GTK_SELECTION_SINGLE);

	/* Column with two cell renderers (Title and Subtitle) */
	panel->col = gtk_tree_view_column_new();
	gtk_tree_view_column_set_title(panel->col, _("Conversations"));

	/* Title renderer - editable on demand via Rename action or F2 */
	panel->title_renderer = gtk_cell_renderer_text_new();
	g_object_set(panel->title_renderer,
	             "editable", FALSE,
	             "ellipsize", PANGO_ELLIPSIZE_END,
	             NULL);
	g_signal_connect(panel->title_renderer, "edited", G_CALLBACK(on_title_edited), panel);
	g_signal_connect(panel->title_renderer, "editing-canceled", G_CALLBACK(on_title_editing_canceled), panel);

	gtk_tree_view_column_pack_start(panel->col, panel->title_renderer, TRUE);
	gtk_tree_view_column_add_attribute(panel->col, panel->title_renderer, "text", COL_TITLE);
	gtk_tree_view_column_add_attribute(panel->col, panel->title_renderer, "weight", COL_WEIGHT);

	/* Subtitle renderer (message count & relative time) */
	panel->sub_renderer = gtk_cell_renderer_text_new();
	g_object_set(panel->sub_renderer,
	             "scale", 0.82,
	             "foreground", "#7f849c",
	             "ellipsize", PANGO_ELLIPSIZE_END,
	             NULL);
	gtk_tree_view_column_pack_start(panel->col, panel->sub_renderer, FALSE);
	gtk_tree_view_column_add_attribute(panel->col, panel->sub_renderer, "text", COL_SUBTITLE);

	gtk_tree_view_append_column(GTK_TREE_VIEW(panel->tree_view), panel->col);

	/* Signals */
	g_signal_connect(panel->tree_view, "row-activated", G_CALLBACK(on_row_activated), panel);
	g_signal_connect(panel->tree_view, "button-press-event", G_CALLBACK(on_tree_view_button_press), panel);
	g_signal_connect(panel->tree_view, "key-press-event", G_CALLBACK(on_tree_view_key_press), panel);

	gtk_container_add(GTK_CONTAINER(scroll), panel->tree_view);
	gtk_box_pack_start(GTK_BOX(panel->conv_vbox), scroll, TRUE, TRUE, 0);

	GtkWidget *tab0_lbl = gtk_label_new(_("Conversations"));
	gtk_notebook_append_page(GTK_NOTEBOOK(panel->notebook), panel->conv_vbox, tab0_lbl);

	/* Tab 1: Full-Text Search (FTS5) */
	panel->fts_vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);

	GtkWidget *fts_search_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
	gtk_container_set_border_width(GTK_CONTAINER(fts_search_box), 4);
	panel->fts_search_entry = gtk_search_entry_new();
	gtk_entry_set_placeholder_text(GTK_ENTRY(panel->fts_search_entry), _("Type to search in message content..."));
	g_signal_connect(panel->fts_search_entry, "search-changed", G_CALLBACK(on_fts_search_changed), panel);

	panel->fts_options_btn = gtk_toggle_button_new();
	GtkWidget *opt_icon = gtk_image_new_from_icon_name("preferences-system-symbolic", GTK_ICON_SIZE_BUTTON);
	gtk_button_set_image(GTK_BUTTON(panel->fts_options_btn), opt_icon);
	gtk_widget_set_tooltip_text(panel->fts_options_btn, _("Hide/unhide search options"));
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(panel->fts_options_btn), history_search_options_visible);
	g_signal_connect(panel->fts_options_btn, "toggled", G_CALLBACK(on_fts_options_toggled), panel);

	gtk_box_pack_start(GTK_BOX(fts_search_box), panel->fts_search_entry, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(fts_search_box), panel->fts_options_btn, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(panel->fts_vbox), fts_search_box, FALSE, FALSE, 0);

	/* Search options container (collapsible) */
	panel->fts_options_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);

	/* Target filter checkboxes: (1) User messages, (2) AI messages, (3) AI thoughts
	 * Pack in a GtkFlowBox to automatically reflow across 1, 2, or 3 rows depending on available width. */
	GtkWidget *target_flow = gtk_flow_box_new();
	gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(target_flow), GTK_SELECTION_NONE);
	gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(target_flow), 8);
	gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(target_flow), 2);
	gtk_flow_box_set_homogeneous(GTK_FLOW_BOX(target_flow), FALSE);
	gtk_widget_set_halign(target_flow, GTK_ALIGN_FILL);
	gtk_widget_set_margin_start(target_flow, 8);
	gtk_widget_set_margin_end(target_flow, 8);
	gtk_widget_set_margin_bottom(target_flow, 4);

	/* Clean styling: no background, padding, or outline on flowbox/flowboxchild */
	GtkCssProvider *flow_css = gtk_css_provider_new();
	gtk_css_provider_load_from_data(flow_css,
		"flowbox { background: transparent; padding: 0; margin: 0; }"
		"flowboxchild { background: transparent; padding: 0; margin: 0; outline: none; }",
		-1, NULL);
	gtk_style_context_add_provider(gtk_widget_get_style_context(target_flow),
		GTK_STYLE_PROVIDER(flow_css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
	g_object_unref(flow_css);

	panel->fts_check_user = gtk_check_button_new_with_label(_("User messages"));
	panel->fts_check_ai = gtk_check_button_new_with_label(_("AI messages"));
	panel->fts_check_thoughts = gtk_check_button_new_with_label(_("AI thoughts"));

	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(panel->fts_check_user), TRUE);
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(panel->fts_check_ai), TRUE);
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(panel->fts_check_thoughts), FALSE);

	g_signal_connect(panel->fts_check_user, "toggled", G_CALLBACK(on_fts_target_toggled), panel);
	g_signal_connect(panel->fts_check_ai, "toggled", G_CALLBACK(on_fts_target_toggled), panel);
	g_signal_connect(panel->fts_check_thoughts, "toggled", G_CALLBACK(on_fts_target_toggled), panel);

	gtk_flow_box_insert(GTK_FLOW_BOX(target_flow), panel->fts_check_user, -1);
	gtk_flow_box_insert(GTK_FLOW_BOX(target_flow), panel->fts_check_ai, -1);
	gtk_flow_box_insert(GTK_FLOW_BOX(target_flow), panel->fts_check_thoughts, -1);

	/* Ensure focus is not trapped on the GtkFlowBoxChild wrappers */
	GList *flow_children = gtk_container_get_children(GTK_CONTAINER(target_flow));
	for (GList *l = flow_children; l != NULL; l = l->next)
	{
		gtk_widget_set_can_focus(GTK_WIDGET(l->data), FALSE);
	}
	g_list_free(flow_children);

	GtkWidget *flow_wrapper = flow_wrap_new(target_flow);
	gtk_box_pack_start(GTK_BOX(panel->fts_options_box), flow_wrapper, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(panel->fts_vbox), panel->fts_options_box, FALSE, FALSE, 0);

	/* Apply initial visibility from configuration */
	gtk_widget_set_visible(panel->fts_options_box, history_search_options_visible);

	panel->fts_status_label = gtk_label_new("");
	gtk_widget_set_no_show_all(panel->fts_status_label, TRUE);
	gtk_widget_set_visible(panel->fts_status_label, FALSE);
	gtk_widget_set_margin_start(panel->fts_status_label, 8);
	gtk_widget_set_margin_end(panel->fts_status_label, 8);
	gtk_widget_set_margin_bottom(panel->fts_status_label, 4);
	gtk_label_set_xalign(GTK_LABEL(panel->fts_status_label), 0.0);
	gtk_box_pack_start(GTK_BOX(panel->fts_vbox), panel->fts_status_label, FALSE, FALSE, 0);

	panel->fts_scroll = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(panel->fts_scroll),
	                               GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(panel->fts_scroll), GTK_SHADOW_IN);

	panel->fts_list_box = gtk_list_box_new();
	gtk_list_box_set_selection_mode(GTK_LIST_BOX(panel->fts_list_box), GTK_SELECTION_SINGLE);
	gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(panel->fts_list_box), FALSE);
	g_signal_connect(panel->fts_list_box, "row-activated", G_CALLBACK(on_fts_row_activated), panel);
	g_signal_connect(panel->fts_list_box, "button-press-event", G_CALLBACK(on_fts_box_button_press), panel);

	gtk_container_add(GTK_CONTAINER(panel->fts_scroll), panel->fts_list_box);
	gtk_box_pack_start(GTK_BOX(panel->fts_vbox), panel->fts_scroll, TRUE, TRUE, 0);

	GtkWidget *tab1_lbl = gtk_label_new(_("Search Messages"));
	gtk_notebook_append_page(GTK_NOTEBOOK(panel->notebook), panel->fts_vbox, tab1_lbl);

	gtk_box_pack_start(GTK_BOX(panel->root_widget), panel->notebook, TRUE, TRUE, 0);

	gtk_widget_show_all(panel->root_widget);

	/* Load initial data */
	ai_sidekick_history_panel_refresh(panel);

	return panel;
}

void ai_sidekick_history_panel_destroy(AIHistoryPanel *panel)
{
	if (!panel)
		return;

	if (panel->root_widget)
	{
		GtkWidget *p = gtk_widget_get_parent(panel->root_widget);
		if (p)
			gtk_container_remove(GTK_CONTAINER(p), panel->root_widget);
	}

	if (panel->float_window)
	{
		gtk_widget_destroy(panel->float_window);
		panel->float_window = NULL;
	}

	if (panel->detached_window)
	{
		gtk_widget_destroy(panel->detached_window);
		panel->detached_window = NULL;
	}

	if (panel->modal_dialog)
	{
		gtk_widget_destroy(panel->modal_dialog);
		panel->modal_dialog = NULL;
	}

	if (panel->root_widget)
	{
		/* Destroying it drops the container's reference, this ours (taken
		 * with g_object_ref_sink() in ai_sidekick_history_panel_create()) */
		gtk_widget_destroy(panel->root_widget);
		// cppcheck-suppress doubleFree
		g_object_unref(panel->root_widget);
		panel->root_widget = NULL;
	}

	if (panel->filter_model)
	{
		g_object_unref(panel->filter_model);
		panel->filter_model = NULL;
	}

	if (panel->store)
	{
		g_object_unref(panel->store);
		panel->store = NULL;
	}

	g_free(panel->search_query);
	g_free(panel);
}

GtkWidget *ai_sidekick_history_panel_get_widget(AIHistoryPanel *panel)
{
	return panel ? panel->root_widget : NULL;
}

void ai_sidekick_history_panel_refresh(AIHistoryPanel *panel)
{
	if (!panel || !panel->store)
		return;

	gtk_list_store_clear(panel->store);

	GList *summaries = db_conversation_list_summaries();
	guint count = 0;

	for (GList *iter = summaries; iter != NULL; iter = iter->next)
	{
		AIConversationSummary *s = (AIConversationSummary *)iter->data;
		count++;

		gchar *rel_time = format_relative_time(s->first_message_ts);
		gchar *subtitle = NULL;
		if (s->parent_conversation_id > 0)
		{
			subtitle = g_strdup_printf("%u %s • %s • %s",
			                                  s->message_count,
			                                  (s->message_count == 1) ? _("msg") : _("msgs"),
			                                  _("branch"),
			                                  rel_time);
		}
		else
		{
			subtitle = g_strdup_printf("%u %s • %s",
			                                  s->message_count,
			                                  (s->message_count == 1) ? _("msg") : _("msgs"),
			                                  rel_time);
		}
		g_free(rel_time);

		gchar *display_title = NULL;
		if (s->parent_conversation_id > 0)
			display_title = g_strdup_printf("  ↳ %s", s->title ? s->title : _("New Conversation"));
		else
			display_title = g_strdup(s->title ? s->title : _("New Conversation"));

		gint weight = (s->id == panel->active_conversation_id) ? PANGO_WEIGHT_BOLD : PANGO_WEIGHT_NORMAL;

		GtkTreeIter titer;
		gtk_list_store_append(panel->store, &titer);
		gtk_list_store_set(panel->store, &titer,
		                   COL_ID, s->id,
		                   COL_TITLE, display_title,
		                   COL_SUBTITLE, subtitle,
		                   COL_FIRST_MSG, s->first_user_message ? s->first_user_message : "",
		                   COL_WEIGHT, weight,
		                   COL_UPDATED_AT, s->updated_at,
		                   -1);
		g_free(display_title);
		g_free(subtitle);
	}
	db_free_conversation_summary_list(summaries);

	/* Update header count */
	gchar *header_markup = g_strdup_printf("<b>Conversations</b> <span color=\"#7f849c\">(%u)</span>", count);
	gtk_label_set_markup(GTK_LABEL(panel->header_label), header_markup);
	g_free(header_markup);

	if (panel->filter_model)
		gtk_tree_model_filter_refilter(panel->filter_model);
}

void ai_sidekick_history_panel_set_active_conversation(AIHistoryPanel *panel, gint64 conversation_id)
{
	if (!panel)
		return;

	panel->active_conversation_id = conversation_id;

	/* Update bold weight for active conversation */
	GtkTreeIter iter;
	if (panel->store && gtk_tree_model_get_iter_first(GTK_TREE_MODEL(panel->store), &iter))
	{
		do
		{
			gint64 cid = 0;
			gtk_tree_model_get(GTK_TREE_MODEL(panel->store), &iter, COL_ID, &cid, -1);
			gint weight = (cid == conversation_id) ? PANGO_WEIGHT_BOLD : PANGO_WEIGHT_NORMAL;
			gtk_list_store_set(panel->store, &iter, COL_WEIGHT, weight, -1);
		} while (gtk_tree_model_iter_next(GTK_TREE_MODEL(panel->store), &iter));
	}
}

void ai_sidekick_history_panel_set_pin_mode(AIHistoryPanel *panel, AIHistoryPinMode mode)
{
	if (!panel)
		return;
	panel->pin_mode = mode;
}

AIHistoryPinMode ai_sidekick_history_panel_get_pin_mode(AIHistoryPanel *panel)
{
	return panel ? panel->pin_mode : AI_HISTORY_PIN_MODAL;
}

void ai_sidekick_history_panel_set_select_cb(AIHistoryPanel *panel, AIHistorySelectCallback cb, gpointer user_data)
{
	if (!panel)
		return;
	panel->select_cb = cb;
	panel->select_data = user_data;
}

void ai_sidekick_history_panel_set_select_message_cb(AIHistoryPanel *panel, AIHistorySelectMessageCallback cb, gpointer user_data)
{
	if (!panel)
		return;
	panel->select_msg_cb = cb;
	panel->select_msg_data = user_data;
}

void ai_sidekick_history_panel_set_new_cb(AIHistoryPanel *panel, AIHistoryNewCallback cb, gpointer user_data)
{
	if (!panel)
		return;
	panel->new_cb = cb;
	panel->new_data = user_data;
}

void ai_sidekick_history_panel_set_pin_mode_cb(AIHistoryPanel *panel, AIHistoryPinModeCallback cb, gpointer user_data)
{
	if (!panel)
		return;
	panel->pin_mode_cb = cb;
	panel->pin_mode_data = user_data;
}

void ai_sidekick_history_panel_set_close_cb(AIHistoryPanel *panel, AIHistoryCloseCallback cb, gpointer user_data)
{
	if (!panel)
		return;
	panel->close_cb = cb;
	panel->close_data = user_data;
}

/* Search filter logic */
static void on_search_changed(GtkSearchEntry *entry, gpointer user_data)
{
	AIHistoryPanel *panel = (AIHistoryPanel *)user_data;
	const gchar *text = gtk_entry_get_text(GTK_ENTRY(entry));

	g_free(panel->search_query);
	if (text && *text)
		panel->search_query = g_utf8_strdown(text, -1);
	else
		panel->search_query = NULL;

	if (panel->filter_model)
		gtk_tree_model_filter_refilter(panel->filter_model);
}

static gboolean filter_visible_func(GtkTreeModel *model, GtkTreeIter *iter, gpointer data)
{
	AIHistoryPanel *panel = (AIHistoryPanel *)data;
	if (!panel->search_query || !*panel->search_query)
		return TRUE;

	gchar *title = NULL;
	gchar *first_msg = NULL;
	gtk_tree_model_get(model, iter,
	                   COL_TITLE, &title,
	                   COL_FIRST_MSG, &first_msg,
	                   -1);

	gboolean match = FALSE;
	if (title)
	{
		gchar *title_lower = g_utf8_strdown(title, -1);
		if (strstr(title_lower, panel->search_query))
			match = TRUE;
		g_free(title_lower);
	}
	if (!match && first_msg)
	{
		gchar *msg_lower = g_utf8_strdown(first_msg, -1);
		if (strstr(msg_lower, panel->search_query))
			match = TRUE;
		g_free(msg_lower);
	}

	g_free(title);
	g_free(first_msg);
	return match;
}

/* Row activation: load selected conversation and close modal if in modal mode */
static void on_row_activated(GtkTreeView *tv, GtkTreePath *path, GtkTreeViewColumn *col, gpointer user_data)
{
	(void)tv;
	(void)col;
	AIHistoryPanel *panel = (AIHistoryPanel *)user_data;

	GtkTreeIter filter_iter;
	if (gtk_tree_model_get_iter(GTK_TREE_MODEL(panel->filter_model), &filter_iter, path))
	{
		gint64 conv_id = 0;
		gtk_tree_model_get(GTK_TREE_MODEL(panel->filter_model), &filter_iter, COL_ID, &conv_id, -1);
		if (conv_id > 0)
		{
			ai_sidekick_history_panel_set_active_conversation(panel, conv_id);
			if (panel->select_cb)
				panel->select_cb(conv_id, panel->select_data);

			if (panel->pin_mode == AI_HISTORY_PIN_MODAL)
			{
				ai_sidekick_history_hide_modal(panel);
				if (panel->close_cb)
					panel->close_cb(panel->close_data);
			}
		}
	}
}

/* -------------------------------------------------------------------------- */
/* Full-Text Search (FTS5) Results Handling                                   */
/* -------------------------------------------------------------------------- */

static GtkWidget *create_search_result_row(AISidekickSearchResult *res)
{
	GtkWidget *row = gtk_list_box_row_new();
	gtk_style_context_add_class(gtk_widget_get_style_context(row), "ai-history-search-row");

	GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);
	gtk_container_set_border_width(GTK_CONTAINER(card), 8);

	/* Top row: Title + Role + Timestamp */
	GtkWidget *top_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);

	GtkWidget *title_lbl = gtk_label_new(NULL);
	gchar *escaped_title = g_markup_escape_text(res->conversation_title ? res->conversation_title : _("Untitled"), -1);
	gchar *title_markup = g_strdup_printf("<b>%s</b>", escaped_title);
	gtk_label_set_markup(GTK_LABEL(title_lbl), title_markup);
	g_free(title_markup);
	g_free(escaped_title);
	gtk_label_set_ellipsize(GTK_LABEL(title_lbl), PANGO_ELLIPSIZE_END);
	gtk_label_set_xalign(GTK_LABEL(title_lbl), 0.0);
	gtk_box_pack_start(GTK_BOX(top_box), title_lbl, TRUE, TRUE, 0);

	/* Role badge */
	const gchar *role_name = (res->role == AI_ROLE_USER) ? _("User") : _("AI");
	gchar *badge_markup = g_strdup_printf("<span size=\"small\" alpha=\"70%%\">[%s]</span>", role_name);
	GtkWidget *role_lbl = gtk_label_new(NULL);
	gtk_label_set_markup(GTK_LABEL(role_lbl), badge_markup);
	g_free(badge_markup);
	gtk_box_pack_start(GTK_BOX(top_box), role_lbl, FALSE, FALSE, 2);

	/* Thought badge if match is in thoughts */
	if (res->match_in_thoughts)
	{
		GtkWidget *th_lbl = gtk_label_new(NULL);
		gtk_label_set_markup(GTK_LABEL(th_lbl), "<span size=\"small\" color=\"#b4befe\">🧠 Thoughts</span>");
		gtk_box_pack_start(GTK_BOX(top_box), th_lbl, FALSE, FALSE, 2);
	}

	/* Relative time */
	gchar *rel_time = format_relative_time(res->timestamp);
	gchar *time_markup = g_strdup_printf("<span size=\"small\" alpha=\"60%%\">%s</span>", rel_time ? rel_time : "");
	GtkWidget *time_lbl = gtk_label_new(NULL);
	gtk_label_set_markup(GTK_LABEL(time_lbl), time_markup);
	g_free(time_markup);
	g_free(rel_time);
	gtk_box_pack_end(GTK_BOX(top_box), time_lbl, FALSE, FALSE, 0);

	gtk_box_pack_start(GTK_BOX(card), top_box, FALSE, FALSE, 0);

	/* Snippet label */
	GtkWidget *snip_lbl = gtk_label_new(NULL);
	gtk_label_set_markup(GTK_LABEL(snip_lbl), res->snippet ? res->snippet : "");
	gtk_label_set_line_wrap(GTK_LABEL(snip_lbl), TRUE);
	gtk_label_set_line_wrap_mode(GTK_LABEL(snip_lbl), PANGO_WRAP_WORD_CHAR);
	gtk_label_set_xalign(GTK_LABEL(snip_lbl), 0.0);
	gtk_label_set_max_width_chars(GTK_LABEL(snip_lbl), 45);
	gtk_widget_set_margin_top(snip_lbl, 2);

	gtk_box_pack_start(GTK_BOX(card), snip_lbl, FALSE, FALSE, 0);

	gtk_container_add(GTK_CONTAINER(row), card);
	g_object_set_data_full(G_OBJECT(row), "search_conv_id", g_memdup2(&res->conversation_id, sizeof(gint64)), g_free);
	g_object_set_data_full(G_OBJECT(row), "search_msg_id", g_memdup2(&res->message_id, sizeof(gint64)), g_free);
	g_object_set_data(G_OBJECT(row), "search_in_thoughts", GINT_TO_POINTER(res->match_in_thoughts ? 1 : 0));
	g_object_set_data(G_OBJECT(row), "conv_id", GINT_TO_POINTER((gint)res->conversation_id));

	return row;
}

static void on_fts_search_changed(GtkSearchEntry *entry, gpointer user_data)
{
	AIHistoryPanel *panel = (AIHistoryPanel *)user_data;
	if (!panel || !panel->fts_list_box)
		return;

	/* Clear previous search rows */
	GList *children = gtk_container_get_children(GTK_CONTAINER(panel->fts_list_box));
	for (GList *l = children; l != NULL; l = l->next)
	{
		gtk_widget_destroy(GTK_WIDGET(l->data));
	}
	g_list_free(children);

	guint target_flags = ai_sidekick_history_panel_get_search_target_flags(panel);
	if (target_flags == 0)
	{
		gtk_label_set_text(GTK_LABEL(panel->fts_status_label), _("Select at least one search target."));
		gtk_widget_show(panel->fts_status_label);
		return;
	}

	const gchar *text = gtk_entry_get_text(GTK_ENTRY(entry));
	if (!text || !*text)
	{
		gtk_label_set_text(GTK_LABEL(panel->fts_status_label), "");
		gtk_widget_hide(panel->fts_status_label);
		return;
	}

	GList *results = ai_sidekick_db_search_messages(text, target_flags, 50);
	if (!results)
	{
		gtk_label_set_text(GTK_LABEL(panel->fts_status_label), _("No matching messages found."));
		gtk_widget_show(panel->fts_status_label);
		return;
	}

	guint count = g_list_length(results);
	gchar *status_txt = g_strdup_printf(ngettext("Found %u match:", "Found %u matches:", count), count);
	gtk_label_set_text(GTK_LABEL(panel->fts_status_label), status_txt);
	g_free(status_txt);
	gtk_widget_show(panel->fts_status_label);

	for (GList *l = results; l != NULL; l = l->next)
	{
		AISidekickSearchResult *res = (AISidekickSearchResult *)l->data;
		GtkWidget *row = create_search_result_row(res);
		gtk_container_add(GTK_CONTAINER(panel->fts_list_box), row);
	}
	ai_sidekick_search_results_free(results);

	gtk_widget_show_all(panel->fts_list_box);
}

static void on_fts_target_toggled(GtkToggleButton *btn, gpointer user_data)
{
	(void)btn;
	AIHistoryPanel *panel = (AIHistoryPanel *)user_data;
	if (!panel)
		return;

	guint flags = ai_sidekick_history_panel_get_search_target_flags(panel);
	gboolean any_selected = (flags != 0);

	gtk_widget_set_sensitive(panel->fts_search_entry, any_selected);

	if (!any_selected)
	{
		/* Clear previous search rows */
		GList *children = gtk_container_get_children(GTK_CONTAINER(panel->fts_list_box));
		for (GList *l = children; l != NULL; l = l->next)
			gtk_widget_destroy(GTK_WIDGET(l->data));
		g_list_free(children);

		gtk_label_set_text(GTK_LABEL(panel->fts_status_label), _("Select at least one search target."));
		gtk_widget_show(panel->fts_status_label);
		return;
	}

	/* Refresh search with new targets if search text present */
	const gchar *text = gtk_entry_get_text(GTK_ENTRY(panel->fts_search_entry));
	if (text && *text)
	{
		on_fts_search_changed(GTK_SEARCH_ENTRY(panel->fts_search_entry), panel);
	}
	else
	{
		gtk_label_set_text(GTK_LABEL(panel->fts_status_label), "");
		gtk_widget_hide(panel->fts_status_label);
	}
}

static void on_fts_options_toggled(GtkToggleButton *btn, gpointer user_data)
{
	AIHistoryPanel *panel = (AIHistoryPanel *)user_data;
	if (!panel || !panel->fts_options_box)
		return;

	gboolean visible = gtk_toggle_button_get_active(btn);
	gtk_widget_set_visible(panel->fts_options_box, visible);
	history_search_options_visible = visible;
	save_config();
}

static gboolean on_fts_box_button_press(GtkWidget *widget, GdkEventButton *event, gpointer user_data)
{
	(void)user_data;
	if (event->type == GDK_2BUTTON_PRESS && event->button == 1)
	{
		GtkListBox *box = GTK_LIST_BOX(widget);
		GtkListBoxRow *row = gtk_list_box_get_row_at_y(box, (gint)event->y);
		if (row)
		{
			gtk_list_box_select_row(box, row);
			g_signal_emit_by_name(box, "row-activated", row);
			return TRUE;
		}
	}
	return FALSE;
}

static void on_fts_row_activated(GtkListBox *box, GtkListBoxRow *row, gpointer user_data)
{
	(void)box;
	AIHistoryPanel *panel = (AIHistoryPanel *)user_data;
	if (!panel || !row)
		return;

	gint64 *conv_ptr = (gint64 *)g_object_get_data(G_OBJECT(row), "search_conv_id");
	gint64 *msg_ptr = (gint64 *)g_object_get_data(G_OBJECT(row), "search_msg_id");
	gboolean in_thoughts = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(row), "search_in_thoughts")) != 0;

	gint64 conv_id = conv_ptr ? *conv_ptr : (gint64)GPOINTER_TO_INT(g_object_get_data(G_OBJECT(row), "conv_id"));
	gint64 msg_id = msg_ptr ? *msg_ptr : 0;

	if (conv_id > 0)
	{
		ai_sidekick_history_panel_set_active_conversation(panel, conv_id);
		if (panel->select_msg_cb)
			panel->select_msg_cb(conv_id, msg_id, in_thoughts, panel->select_msg_data);
		else if (panel->select_cb)
			panel->select_cb(conv_id, panel->select_data);

		if (panel->pin_mode == AI_HISTORY_PIN_MODAL)
		{
			ai_sidekick_history_hide_modal(panel);
			if (panel->close_cb)
				panel->close_cb(panel->close_data);
		}
	}
}

/* Direct inline editing */
static void on_title_edited(GtkCellRendererText *renderer, gchar *path_str, gchar *new_text, gpointer user_data)
{
	(void)renderer;
	AIHistoryPanel *panel = (AIHistoryPanel *)user_data;
	if (panel && panel->title_renderer)
		g_object_set(panel->title_renderer, "editable", FALSE, NULL);

	GtkTreePath *filter_path = gtk_tree_path_new_from_string(path_str);
	GtkTreeIter filter_iter;
	if (gtk_tree_model_get_iter(GTK_TREE_MODEL(panel->filter_model), &filter_iter, filter_path))
	{
		GtkTreeIter child_iter;
		gtk_tree_model_filter_convert_iter_to_child_iter(panel->filter_model, &child_iter, &filter_iter);

		gint64 conv_id = 0;
		gtk_tree_model_get(GTK_TREE_MODEL(panel->store), &child_iter, COL_ID, &conv_id, -1);

		gchar *trimmed = g_strstrip(g_strdup(new_text ? new_text : ""));
		if (g_str_has_prefix(trimmed, "↳ "))
			trimmed = g_strstrip(trimmed + strlen("↳ "));
		else if (g_str_has_prefix(trimmed, "↳"))
			trimmed = g_strstrip(trimmed + strlen("↳"));

		if (*trimmed && conv_id > 0)
		{
			db_conversation_update_title(conv_id, trimmed);
			ai_sidekick_history_panel_refresh(panel);
		}
		g_free(trimmed);
	}
	gtk_tree_path_free(filter_path);
}

static void on_title_editing_canceled(GtkCellRendererText *renderer, gpointer user_data)
{
	(void)renderer;
	AIHistoryPanel *panel = (AIHistoryPanel *)user_data;
	if (panel && panel->title_renderer)
		g_object_set(panel->title_renderer, "editable", FALSE, NULL);
}

static void on_ctx_load_activate(GtkMenuItem *item, gpointer user_data)
{
	(void)item;
	AIHistoryPanel *panel = (AIHistoryPanel *)user_data;
	GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(panel->tree_view));
	GtkTreeModel *model = NULL;
	GtkTreeIter filter_iter;

	if (gtk_tree_selection_get_selected(sel, &model, &filter_iter))
	{
		gint64 conv_id = 0;
		gtk_tree_model_get(model, &filter_iter, COL_ID, &conv_id, -1);
		if (conv_id > 0)
		{
			ai_sidekick_history_panel_set_active_conversation(panel, conv_id);
			if (panel->select_cb)
				panel->select_cb(conv_id, panel->select_data);

			if (panel->pin_mode == AI_HISTORY_PIN_MODAL)
			{
				ai_sidekick_history_hide_modal(panel);
				if (panel->close_cb)
					panel->close_cb(panel->close_data);
			}
		}
	}
}

/* Context menu: Rename & Delete */
static void on_ctx_rename_activate(GtkMenuItem *item, gpointer user_data)
{
	(void)item;
	AIHistoryPanel *panel = (AIHistoryPanel *)user_data;
	GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(panel->tree_view));
	GtkTreeModel *model = NULL;
	GtkTreeIter iter;

	if (gtk_tree_selection_get_selected(sel, &model, &iter))
	{
		GtkTreePath *path = gtk_tree_model_get_path(model, &iter);
		if (path)
		{
			g_object_set(panel->title_renderer, "editable", TRUE, NULL);
			gtk_tree_view_set_cursor_on_cell(GTK_TREE_VIEW(panel->tree_view),
			                                 path,
			                                 panel->col,
			                                 panel->title_renderer,
			                                 TRUE);
			gtk_tree_path_free(path);
		}
	}
}

static void on_ctx_delete_activate(GtkMenuItem *item, gpointer user_data)
{
	(void)item;
	AIHistoryPanel *panel = (AIHistoryPanel *)user_data;
	GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(panel->tree_view));
	GtkTreeModel *model = NULL;
	GtkTreeIter filter_iter;

	if (gtk_tree_selection_get_selected(sel, &model, &filter_iter))
	{
		gint64 conv_id = 0;
		gchar *title = NULL;
		gtk_tree_model_get(model, &filter_iter,
		                   COL_ID, &conv_id,
		                   COL_TITLE, &title,
		                   -1);

		if (conv_id > 0)
		{
			GtkWidget *toplevel = gtk_widget_get_toplevel(panel->root_widget);
			GtkWindow *parent = GTK_IS_WINDOW(toplevel) ? GTK_WINDOW(toplevel) : NULL;

			GtkWidget *confirm = gtk_message_dialog_new(parent,
			                                            GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
			                                            GTK_MESSAGE_QUESTION,
			                                            GTK_BUTTONS_YES_NO,
			                                            _("Delete conversation '%s'?"), title ? title : "");
			gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(confirm),
			                                         _("This will permanently remove all messages in this conversation."));
			gint resp = gtk_dialog_run(GTK_DIALOG(confirm));
			gtk_widget_destroy(confirm);

			if (resp == GTK_RESPONSE_YES)
			{
				db_conversation_delete(conv_id);
				if (conv_id == panel->active_conversation_id)
				{
					if (panel->new_cb)
						panel->new_cb(panel->new_data);
				}
				ai_sidekick_history_panel_refresh(panel);
			}
		}
		g_free(title);
	}
}

static gboolean on_tree_view_key_press(GtkWidget *widget, GdkEventKey *event, gpointer user_data)
{
	(void)widget;
	AIHistoryPanel *panel = (AIHistoryPanel *)user_data;
	if (event && event->keyval == GDK_KEY_F2)
	{
		on_ctx_rename_activate(NULL, panel);
		return TRUE;
	}
	return FALSE;
}

static gboolean on_tree_view_button_press(GtkWidget *widget, GdkEventButton *event, gpointer user_data)
{
	AIHistoryPanel *panel = (AIHistoryPanel *)user_data;

	if (event->type == GDK_BUTTON_PRESS && event->button == 3) /* Right-click */
	{
		GtkTreePath *path = NULL;
		if (gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(widget), (gint)event->x, (gint)event->y, &path, NULL, NULL, NULL))
		{
			GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(widget));
			gtk_tree_selection_select_path(sel, path);
			gtk_tree_path_free(path);

			GtkWidget *menu = gtk_menu_new();

			GtkWidget *item_load = gtk_menu_item_new_with_label(_("Load"));
			g_signal_connect(item_load, "activate", G_CALLBACK(on_ctx_load_activate), panel);
			gtk_menu_shell_append(GTK_MENU_SHELL(menu), item_load);

			GtkWidget *item_rename = gtk_menu_item_new_with_label(_("Rename"));
			g_signal_connect(item_rename, "activate", G_CALLBACK(on_ctx_rename_activate), panel);
			gtk_menu_shell_append(GTK_MENU_SHELL(menu), item_rename);

			GtkWidget *item_del = gtk_menu_item_new_with_label(_("Delete"));
			g_signal_connect(item_del, "activate", G_CALLBACK(on_ctx_delete_activate), panel);
			gtk_menu_shell_append(GTK_MENU_SHELL(menu), item_del);

			gtk_widget_show_all(menu);
			gtk_menu_popup_at_pointer(GTK_MENU(menu), (GdkEvent *)event);
			return TRUE;
		}
	}
	return FALSE;
}

/* Button callbacks */
static void on_new_button_clicked(GtkButton *btn, gpointer user_data)
{
	(void)btn;
	AIHistoryPanel *panel = (AIHistoryPanel *)user_data;
	if (panel->new_cb)
		panel->new_cb(panel->new_data);

	if (panel->pin_mode == AI_HISTORY_PIN_MODAL)
	{
		ai_sidekick_history_hide_modal(panel);
		if (panel->close_cb)
			panel->close_cb(panel->close_data);
	}
}

static void on_pin_mode_selected(GtkMenuItem *item, gpointer user_data)
{
	AIHistoryPanel *panel = (AIHistoryPanel *)g_object_get_data(G_OBJECT(item), "panel");
	AIHistoryPinMode mode = (AIHistoryPinMode)GPOINTER_TO_INT(user_data);

	if (panel && panel->pin_mode_cb)
		panel->pin_mode_cb(mode, panel->pin_mode_data);
}

static void on_pin_button_clicked(GtkButton *btn, gpointer user_data)
{
	AIHistoryPanel *panel = (AIHistoryPanel *)user_data;
	GtkWidget *menu = gtk_menu_new();

	/* Pop-out Modal */
	GtkWidget *item_modal = gtk_check_menu_item_new_with_label(_("Pop-out Modal"));
	gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(item_modal), panel->pin_mode == AI_HISTORY_PIN_MODAL);
	g_object_set_data(G_OBJECT(item_modal), "panel", panel);
	g_signal_connect(item_modal, "activate", G_CALLBACK(on_pin_mode_selected), GINT_TO_POINTER(AI_HISTORY_PIN_MODAL));
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), item_modal);

	/* Floating Window */
	GtkWidget *item_float = gtk_check_menu_item_new_with_label(_("Float Window"));
	gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(item_float), panel->pin_mode == AI_HISTORY_PIN_FLOAT);
	g_object_set_data(G_OBJECT(item_float), "panel", panel);
	g_signal_connect(item_float, "activate", G_CALLBACK(on_pin_mode_selected), GINT_TO_POINTER(AI_HISTORY_PIN_FLOAT));
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), item_float);

	/* Detached Window */
	GtkWidget *item_detached = gtk_check_menu_item_new_with_label(_("Detached Window"));
	gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(item_detached), panel->pin_mode == AI_HISTORY_PIN_DETACHED);
	g_object_set_data(G_OBJECT(item_detached), "panel", panel);
	g_signal_connect(item_detached, "activate", G_CALLBACK(on_pin_mode_selected), GINT_TO_POINTER(AI_HISTORY_PIN_DETACHED));
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), item_detached);

	/* Pinned Side-by-Side */
	GtkWidget *item_side = gtk_check_menu_item_new_with_label(_("Pinned Side-by-Side"));
	gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(item_side), panel->pin_mode == AI_HISTORY_PIN_SIDE);
	g_object_set_data(G_OBJECT(item_side), "panel", panel);
	g_signal_connect(item_side, "activate", G_CALLBACK(on_pin_mode_selected), GINT_TO_POINTER(AI_HISTORY_PIN_SIDE));
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), item_side);

	/* Pinned Top-Bottom */
	GtkWidget *item_top = gtk_check_menu_item_new_with_label(_("Pinned Top-Bottom"));
	gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(item_top), panel->pin_mode == AI_HISTORY_PIN_TOP);
	g_object_set_data(G_OBJECT(item_top), "panel", panel);
	g_signal_connect(item_top, "activate", G_CALLBACK(on_pin_mode_selected), GINT_TO_POINTER(AI_HISTORY_PIN_TOP));
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), item_top);

	gtk_widget_show_all(menu);
	gtk_menu_popup_at_widget(GTK_MENU(menu), GTK_WIDGET(btn), GDK_GRAVITY_SOUTH_WEST, GDK_GRAVITY_NORTH_WEST, NULL);
}

static void on_close_button_clicked(GtkButton *btn, gpointer user_data)
{
	(void)btn;
	AIHistoryPanel *panel = (AIHistoryPanel *)user_data;
	if (!panel)
		return;

	if (panel->pin_mode == AI_HISTORY_PIN_MODAL)
		ai_sidekick_history_hide_modal(panel);
	else if (panel->pin_mode == AI_HISTORY_PIN_FLOAT)
		ai_sidekick_history_hide_float(panel);
	else if (panel->pin_mode == AI_HISTORY_PIN_DETACHED)
		ai_sidekick_history_hide_detached(panel);

	if (panel->close_cb)
		panel->close_cb(panel->close_data);
}

static gboolean on_modal_delete_event(GtkWidget *widget, GdkEvent *event, gpointer user_data)
{
	(void)event;
	AIHistoryPanel *panel = (AIHistoryPanel *)user_data;
	gtk_widget_hide(widget);
	if (panel && panel->close_cb)
		panel->close_cb(panel->close_data);
	return TRUE; /* Do not destroy window */
}

static void on_modal_response(GtkDialog *dialog, gint response_id, gpointer user_data)
{
	(void)response_id;
	AIHistoryPanel *panel = (AIHistoryPanel *)user_data;
	gtk_widget_hide(GTK_WIDGET(dialog));
	if (panel && panel->close_cb)
		panel->close_cb(panel->close_data);
}

static gboolean on_float_delete_event(GtkWidget *widget, GdkEvent *event, gpointer user_data)
{
	(void)event;
	AIHistoryPanel *panel = (AIHistoryPanel *)user_data;
	gtk_widget_hide(widget);
	if (panel && panel->close_cb)
		panel->close_cb(panel->close_data);
	return TRUE; /* Do not destroy window */
}

static gboolean on_detached_delete_event(GtkWidget *widget, GdkEvent *event, gpointer user_data)
{
	(void)event;
	AIHistoryPanel *panel = (AIHistoryPanel *)user_data;
	gtk_widget_hide(widget);
	if (panel && panel->close_cb)
		panel->close_cb(panel->close_data);
	return TRUE; /* Do not destroy window */
}

static void ensure_root_widget_in_container(AIHistoryPanel *panel, GtkWidget *container)
{
	if (!panel || !panel->root_widget || !container)
		return;

	GtkWidget *cur_parent = gtk_widget_get_parent(panel->root_widget);
	if (cur_parent == container)
		return;

	if (cur_parent)
	{
		g_object_ref(panel->root_widget);
		gtk_container_remove(GTK_CONTAINER(cur_parent), panel->root_widget);
		if (GTK_IS_BOX(container))
			gtk_box_pack_start(GTK_BOX(container), panel->root_widget, TRUE, TRUE, 0);
		else
			gtk_container_add(GTK_CONTAINER(container), panel->root_widget);
		g_object_unref(panel->root_widget);
	}
	else
	{
		if (GTK_IS_BOX(container))
			gtk_box_pack_start(GTK_BOX(container), panel->root_widget, TRUE, TRUE, 0);
		else
			gtk_container_add(GTK_CONTAINER(container), panel->root_widget);
	}
}

/* Modal Dialog Support */
void ai_sidekick_history_show_modal(AIHistoryPanel *panel, GtkWindow *parent)
{
	if (!panel)
		return;

	if (panel->float_window)
		gtk_widget_hide(panel->float_window);
	if (panel->detached_window)
		gtk_widget_hide(panel->detached_window);

	if (!panel->modal_dialog)
	{
		panel->modal_dialog = gtk_dialog_new();
		gtk_window_set_title(GTK_WINDOW(panel->modal_dialog), _("Conversations History"));
		if (parent)
			gtk_window_set_transient_for(GTK_WINDOW(panel->modal_dialog), parent);
		gtk_window_set_destroy_with_parent(GTK_WINDOW(panel->modal_dialog), TRUE);
		gtk_window_set_modal(GTK_WINDOW(panel->modal_dialog), TRUE);
		gtk_window_set_default_size(GTK_WINDOW(panel->modal_dialog), 420, 540);
		gtk_window_set_position(GTK_WINDOW(panel->modal_dialog), GTK_WIN_POS_CENTER_ON_PARENT);
		g_signal_connect(panel->modal_dialog, "delete-event", G_CALLBACK(on_modal_delete_event), panel);
		g_signal_connect(panel->modal_dialog, "response", G_CALLBACK(on_modal_response), panel);
	}

	GtkWidget *content_area = gtk_dialog_get_content_area(GTK_DIALOG(panel->modal_dialog));
	ensure_root_widget_in_container(panel, content_area);

	ai_sidekick_history_panel_refresh(panel);
	gtk_widget_show_all(panel->modal_dialog);
	gtk_window_present(GTK_WINDOW(panel->modal_dialog));
}

void ai_sidekick_history_hide_modal(AIHistoryPanel *panel)
{
	if (panel && panel->modal_dialog)
		gtk_widget_hide(panel->modal_dialog);
}

gboolean ai_sidekick_history_is_modal_visible(AIHistoryPanel *panel)
{
	if (!panel || !panel->modal_dialog)
		return FALSE;
	return gtk_widget_get_visible(panel->modal_dialog);
}

/* Floating Window Support */
void ai_sidekick_history_show_float(AIHistoryPanel *panel, GtkWindow *parent)
{
	if (!panel)
		return;

	if (panel->modal_dialog)
		gtk_widget_hide(panel->modal_dialog);
	if (panel->detached_window)
		gtk_widget_hide(panel->detached_window);

	if (!panel->float_window)
	{
		panel->float_window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
		gtk_window_set_title(GTK_WINDOW(panel->float_window), _("Conversations History"));
		if (parent)
			gtk_window_set_transient_for(GTK_WINDOW(panel->float_window), parent);
		gtk_window_set_destroy_with_parent(GTK_WINDOW(panel->float_window), TRUE);
		gtk_window_set_type_hint(GTK_WINDOW(panel->float_window), GDK_WINDOW_TYPE_HINT_UTILITY);
		gtk_window_set_default_size(GTK_WINDOW(panel->float_window), 420, 540);
		gtk_window_set_position(GTK_WINDOW(panel->float_window), GTK_WIN_POS_CENTER_ON_PARENT);
		g_signal_connect(panel->float_window, "delete-event", G_CALLBACK(on_float_delete_event), panel);
	}

	ensure_root_widget_in_container(panel, panel->float_window);

	ai_sidekick_history_panel_refresh(panel);
	gtk_widget_show_all(panel->float_window);
	gtk_window_present(GTK_WINDOW(panel->float_window));
}

void ai_sidekick_history_hide_float(AIHistoryPanel *panel)
{
	if (panel && panel->float_window)
		gtk_widget_hide(panel->float_window);
}

gboolean ai_sidekick_history_is_float_visible(AIHistoryPanel *panel)
{
	if (!panel || !panel->float_window)
		return FALSE;
	return gtk_widget_get_visible(panel->float_window);
}

/* Detached Window Support (Independent Free Window) */
void ai_sidekick_history_show_detached(AIHistoryPanel *panel)
{
	if (!panel)
		return;

	if (panel->modal_dialog)
		gtk_widget_hide(panel->modal_dialog);
	if (panel->float_window)
		gtk_widget_hide(panel->float_window);

	if (!panel->detached_window)
	{
		panel->detached_window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
		gtk_window_set_title(GTK_WINDOW(panel->detached_window), _("Conversations History"));
		/* Regular independent application window: NO transient_for */
		gtk_window_set_type_hint(GTK_WINDOW(panel->detached_window), GDK_WINDOW_TYPE_HINT_NORMAL);
		gtk_window_set_skip_taskbar_hint(GTK_WINDOW(panel->detached_window), FALSE);
		gtk_window_set_skip_pager_hint(GTK_WINDOW(panel->detached_window), FALSE);
		gtk_window_set_icon_name(GTK_WINDOW(panel->detached_window), "geany");
		gtk_window_set_role(GTK_WINDOW(panel->detached_window), "ai_sidekick_history_detached");
		gtk_window_set_default_size(GTK_WINDOW(panel->detached_window), 420, 540);
		gtk_window_set_position(GTK_WINDOW(panel->detached_window), GTK_WIN_POS_CENTER);
		g_signal_connect(panel->detached_window, "delete-event", G_CALLBACK(on_detached_delete_event), panel);
	}

	ensure_root_widget_in_container(panel, panel->detached_window);

	ai_sidekick_history_panel_refresh(panel);
	gtk_widget_show_all(panel->detached_window);
	gtk_window_present(GTK_WINDOW(panel->detached_window));
}

void ai_sidekick_history_hide_detached(AIHistoryPanel *panel)
{
	if (panel && panel->detached_window)
		gtk_widget_hide(panel->detached_window);
}

gboolean ai_sidekick_history_is_detached_visible(AIHistoryPanel *panel)
{
	if (!panel || !panel->detached_window)
		return FALSE;
	return gtk_widget_get_visible(panel->detached_window);
}

guint ai_sidekick_history_panel_get_search_target_flags(AIHistoryPanel *panel)
{
	if (!panel)
		return 0;

	guint flags = 0;
	if (panel->fts_check_user && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(panel->fts_check_user)))
		flags |= AI_SEARCH_TARGET_USER;
	if (panel->fts_check_ai && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(panel->fts_check_ai)))
		flags |= AI_SEARCH_TARGET_AI;
	if (panel->fts_check_thoughts && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(panel->fts_check_thoughts)))
		flags |= AI_SEARCH_TARGET_THOUGHTS;

	return flags;
}

void ai_sidekick_history_panel_set_search_target_flags(AIHistoryPanel *panel, guint flags)
{
	if (!panel)
		return;

	if (panel->fts_check_user)
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(panel->fts_check_user),
		                             (flags & AI_SEARCH_TARGET_USER) != 0);
	if (panel->fts_check_ai)
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(panel->fts_check_ai),
		                             (flags & AI_SEARCH_TARGET_AI) != 0);
	if (panel->fts_check_thoughts)
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(panel->fts_check_thoughts),
		                             (flags & AI_SEARCH_TARGET_THOUGHTS) != 0);
}

gboolean ai_sidekick_history_panel_get_search_options_visible(AIHistoryPanel *panel)
{
	if (!panel || !panel->fts_options_btn)
		return history_search_options_visible;
	return gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(panel->fts_options_btn));
}

void ai_sidekick_history_panel_set_search_options_visible(AIHistoryPanel *panel, gboolean visible)
{
	if (!panel || !panel->fts_options_btn)
		return;
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(panel->fts_options_btn), visible);
}



