/*
 *      ai_sidekick_pref.c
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

#include "ai_sidekick.h"
#include "ai_sidekick_pref.h"

/* Global configuration variables */
gchar *config_file = NULL;
gchar *ai_provider = NULL;
gchar *api_key = NULL;
gchar *openai_compatible_host = NULL;
gchar *selected_model = NULL;
gchar *default_configured_provider = NULL;
gchar *default_configured_model = NULL;

void ai_sidekick_set_default_configured(const gchar *provider, const gchar *model)
{
	g_free(default_configured_provider);
	default_configured_provider = g_strdup(provider);
	g_free(default_configured_model);
	default_configured_model = g_strdup(model);
}
gchar *css_theme = NULL;
gchar *custom_theme_file = NULL;
gchar *last_system_theme = NULL;
guint socket_timeout = 300;
guint max_response_kb = 2048;
guint max_tokens = 8192;
gboolean reload_last_conversation = TRUE;
gboolean highlight_math_blocks = TRUE;
gchar *message_font = NULL;
gchar *thought_font = NULL;
gchar *math_font = NULL;
gint model_dropdown_max_items = 25;
guint chat_input_max_lines = 10;
guint chat_input_max_chars = 4000;
gint history_pin_mode = 0;       /* 0 = Modal, 1 = Side-by-Side, 2 = Top-Bottom, 3 = Float, 4 = Detached */
gboolean history_is_open = FALSE;
gint history_side_width = 280;
gint history_top_height = 200;
guint history_title_max_len = 36;
gboolean history_search_options_visible = TRUE;

typedef struct {
	GtkWidget *button;          /* GtkToggleButton */
	GtkWidget *label;           /* GtkLabel displaying current selected model */
	GtkWidget *arrow;           /* GtkImage pan-down / pan-up */
	GtkWidget *popup;           /* GtkWindow(GTK_WINDOW_POPUP) */
	GtkWidget *pop_box;         /* GtkBox inside popup */
	GtkWidget *search_entry;    /* GtkSearchEntry */
	GtkWidget *refresh_button;  /* GtkButton to refresh models */
	GtkWidget *close_button;    /* GtkButton 'X' to close popup */
	GtkWidget *scrolled_window; /* GtkScrolledWindow */
	GtkWidget *list_box;        /* GtkListBox */
	GList     *all_models;      /* GList of gchar* model names */
	gchar     *selected_model;  /* currently selected model name */
	gchar     *filter_text;     /* current filter text */
} ModelSelector;

static struct
{
	GtkWidget *provider_combo;
	GtkWidget *add_button;
	GtkWidget *manage_button;
	ModelSelector *model_selector;
	GtkWidget *timeout_spin;
	GtkWidget *max_response_spin;
	GtkWidget *highlight_math_blocks_check;
	GtkWidget *reload_last_conv_check;
	GtkWidget *message_font_button;
	GtkWidget *thought_font_button;
	GtkWidget *math_font_button;
	GtkWidget *theme_combo;
	GtkWidget *custom_theme_chooser;
	gchar     *current_provider;
	gint       prev_valid_provider_idx;
}
config_widgets;

/* Forward declarations for ModelSelector */
static gboolean model_filter_func(GtkListBoxRow *row, gpointer user_data);
static void on_model_search_changed(GtkEditable *editable, gpointer user_data);
static void on_model_search_activated(GtkEntry *entry, gpointer user_data);
static gboolean on_model_search_key_press(GtkWidget *widget, GdkEventKey *event, gpointer user_data);
static gboolean on_model_list_box_key_press(GtkWidget *widget, GdkEventKey *event, gpointer user_data);
static gboolean on_popup_button_press(GtkWidget *widget, GdkEventButton *event, gpointer user_data);
static void on_model_row_activated(GtkListBox *box, GtkListBoxRow *row, gpointer user_data);
static void on_model_button_toggled(GtkToggleButton *button, gpointer user_data);
static void model_selector_update_height(ModelSelector *sel);
static void on_model_selector_destroy(GtkWidget *widget, gpointer user_data);
static void model_selector_clear(ModelSelector *sel);
static void model_selector_add_model(ModelSelector *sel, const gchar *model_id);
static gboolean model_selector_has_model(ModelSelector *sel, const gchar *model_id);
static void on_model_close_button_clicked(GtkButton *btn, gpointer user_data);
static gboolean on_model_button_press(GtkWidget *widget, GdkEventButton *event, gpointer user_data);

void save_models(const gchar *provider, GList *models)
{
	if (!config_file || !provider || !*provider)
		return;

	GKeyFile *config = g_key_file_new();
	g_key_file_load_from_file(config, config_file, G_KEY_FILE_NONE, NULL);

	GString *models_str = g_string_new("");
	for (GList *l = models; l != NULL; l = l->next)
	{
		g_string_append_printf(models_str, "%s,", (gchar*)l->data);
	}

	gchar *key_name = g_strdup_printf("models_%s", provider);
	g_key_file_set_string(config, "general", key_name, models_str->str);
	g_free(key_name);

	gchar *dir = g_path_get_dirname(config_file);
	g_mkdir_with_parents(dir, 0755);
	g_free(dir);
	GError *error = NULL;
	if (!g_key_file_save_to_file(config, config_file, &error))
	{
		g_warning("Failed to save config file: %s", error->message);
		g_error_free(error);
	}
	g_key_file_free(config);
	g_string_free(models_str, TRUE);
}

gchar *get_provider_api_key(const gchar *provider)
{
	if (!provider || !*provider)
		return g_strdup("");

	AIProviderConfig *p = ai_provider_find_by_name(provider);
	if (p && p->api_key && *p->api_key)
		return g_strdup(p->api_key);

	if (config_file)
	{
		GKeyFile *config = g_key_file_new();
		if (g_key_file_load_from_file(config, config_file, G_KEY_FILE_NONE, NULL))
		{
			gchar *key_name = g_strdup_printf("api_key_%s", provider);
			gchar *val = g_key_file_get_string(config, "general", key_name, NULL);
			g_free(key_name);
			if (val)
			{
				g_key_file_free(config);
				return val;
			}
		}
		g_key_file_free(config);
	}

	if (g_strcmp0(provider, ai_provider) == 0 && api_key && *api_key)
		return g_strdup(api_key);

	return g_strdup("");
}

void save_provider_api_key(const gchar *provider, const gchar *key)
{
	if (!config_file || !provider || !*provider)
		return;

	AIProviderConfig *p = ai_provider_find_by_name(provider);
	if (p)
	{
		g_free(p->api_key);
		p->api_key = g_strdup(key ? key : "");
	}

	GKeyFile *config = g_key_file_new();
	g_key_file_load_from_file(config, config_file, G_KEY_FILE_NONE, NULL);

	gchar *key_name = g_strdup_printf("api_key_%s", provider);
	g_key_file_set_string(config, "general", key_name, key ? key : "");
	g_free(key_name);

	/* Remove obsolete legacy api_key entry if present */
	g_key_file_remove_key(config, "general", "api_key", NULL);

	if (g_strcmp0(provider, ai_provider) == 0)
	{
		g_free(api_key);
		api_key = g_strdup(key ? key : "");
	}

	ai_providers_save(config);

	gchar *dir = g_path_get_dirname(config_file);
	g_mkdir_with_parents(dir, 0755);
	g_free(dir);
	GError *error = NULL;
	if (!g_key_file_save_to_file(config, config_file, &error))
	{
		g_warning("Failed to save config file: %s", error->message);
		g_error_free(error);
	}
	g_key_file_free(config);
}

static gboolean model_filter_func(GtkListBoxRow *row, gpointer user_data)
{
	ModelSelector *sel = (ModelSelector*)user_data;
	if (!sel || !sel->filter_text || !*sel->filter_text)
		return TRUE;

	const gchar *model_id = g_object_get_data(G_OBJECT(row), "model_id");
	if (!model_id)
		return FALSE;

	gchar *id_lower = g_ascii_strdown(model_id, -1);
	gchar *filter_lower = g_ascii_strdown(sel->filter_text, -1);
	gboolean match = (strstr(id_lower, filter_lower) != NULL);
	g_free(id_lower);
	g_free(filter_lower);
	return match;
}

static void on_model_search_changed(GtkEditable *editable, gpointer user_data)
{
	ModelSelector *sel = (ModelSelector*)user_data;
	if (!sel)
		return;
	g_free(sel->filter_text);
	sel->filter_text = g_strdup(gtk_entry_get_text(GTK_ENTRY(editable)));
	gtk_list_box_invalidate_filter(GTK_LIST_BOX(sel->list_box));
}

static gboolean model_selector_has_model(ModelSelector *sel, const gchar *model_id)
{
	if (!sel || !model_id || !*model_id)
		return FALSE;
	return g_list_find_custom(sel->all_models, model_id, (GCompareFunc)g_strcmp0) != NULL;
}

static void model_selector_set_active_model(ModelSelector *sel, const gchar *model_id)
{
	if (!sel)
		return;

	const gchar *target = model_id;
	if (target && *target && !model_selector_has_model(sel, target))
	{
		target = sel->all_models ? (const gchar*)sel->all_models->data : NULL;
	}

	g_free(sel->selected_model);
	sel->selected_model = (target && *target) ? g_strdup(target) : NULL;
	gtk_label_set_text(GTK_LABEL(sel->label), sel->selected_model ? sel->selected_model : "Select Model...");

	if (sel->list_box)
	{
		GList *children = gtk_container_get_children(GTK_CONTAINER(sel->list_box));
		GtkListBoxRow *matched_row = NULL;
		for (GList *l = children; l != NULL; l = l->next)
		{
			GtkListBoxRow *row = GTK_LIST_BOX_ROW(l->data);
			const gchar *id = g_object_get_data(G_OBJECT(row), "model_id");
			if (g_strcmp0(id, sel->selected_model) == 0)
			{
				matched_row = row;
				break;
			}
		}
		if (matched_row)
			gtk_list_box_select_row(GTK_LIST_BOX(sel->list_box), matched_row);
		else
			gtk_list_box_unselect_all(GTK_LIST_BOX(sel->list_box));
		g_list_free(children);
	}
}

static const gchar *model_selector_get_active_model(ModelSelector *sel)
{
	if (!sel)
		return "";
	return sel->selected_model ? sel->selected_model : "";
}

static GtkWidget *model_selector_get_widget(ModelSelector *sel)
{
	if (!sel)
		return NULL;
	return sel->button;
}

static void on_model_row_activated(GtkListBox *box, GtkListBoxRow *row, gpointer user_data)
{
	(void)box;
	ModelSelector *sel = (ModelSelector*)user_data;
	const gchar *model_id = g_object_get_data(G_OBJECT(row), "model_id");
	if (model_id)
	{
		/* The dialog's choice only, applied with OK/Apply */
		model_selector_set_active_model(sel, model_id);
	}
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(sel->button), FALSE);
}

static void on_model_search_activated(GtkEntry *entry, gpointer user_data)
{
	(void)entry;
	ModelSelector *sel = (ModelSelector*)user_data;
	GList *children = gtk_container_get_children(GTK_CONTAINER(sel->list_box));
	GtkListBoxRow *first_visible = NULL;
	for (GList *l = children; l != NULL; l = l->next)
	{
		GtkListBoxRow *row = GTK_LIST_BOX_ROW(l->data);
		if (gtk_widget_get_child_visible(GTK_WIDGET(row)))
		{
			first_visible = row;
			break;
		}
	}
	g_list_free(children);

	GtkListBoxRow *target_row = gtk_list_box_get_selected_row(GTK_LIST_BOX(sel->list_box));
	if (!target_row || !gtk_widget_get_child_visible(GTK_WIDGET(target_row)))
		target_row = first_visible;

	if (target_row)
	{
		const gchar *model_id = g_object_get_data(G_OBJECT(target_row), "model_id");
		if (model_id)
		{
			model_selector_set_active_model(sel, model_id);
		}
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(sel->button), FALSE);
	}
	else if (sel->filter_text && *sel->filter_text)
	{
		model_selector_set_active_model(sel, sel->filter_text);
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(sel->button), FALSE);
	}
}

static gboolean on_model_search_key_press(GtkWidget *widget, GdkEventKey *event, gpointer user_data)
{
	(void)widget;
	ModelSelector *sel = (ModelSelector*)user_data;
	if (event->keyval == GDK_KEY_Down || event->keyval == GDK_KEY_KP_Down)
	{
		gtk_widget_grab_focus(sel->list_box);
		GList *selected = gtk_list_box_get_selected_rows(GTK_LIST_BOX(sel->list_box));
		if (!selected)
		{
			GList *children = gtk_container_get_children(GTK_CONTAINER(sel->list_box));
			for (GList *l = children; l != NULL; l = l->next)
			{
				GtkListBoxRow *row = GTK_LIST_BOX_ROW(l->data);
				if (gtk_widget_get_child_visible(GTK_WIDGET(row)))
				{
					gtk_list_box_select_row(GTK_LIST_BOX(sel->list_box), row);
					break;
				}
			}
			g_list_free(children);
		}
		else
		{
			g_list_free(selected);
		}
		return TRUE;
	}
	else if (event->keyval == GDK_KEY_Escape)
	{
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(sel->button), FALSE);
		return TRUE;
	}
	return FALSE;
}

static gboolean on_model_list_box_key_press(GtkWidget *widget, GdkEventKey *event, gpointer user_data)
{
	(void)widget;
	ModelSelector *sel = (ModelSelector*)user_data;
	if (event->keyval == GDK_KEY_Escape)
	{
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(sel->button), FALSE);
		return TRUE;
	}
	else if (event->keyval == GDK_KEY_Up || event->keyval == GDK_KEY_KP_Up)
	{
		GtkListBoxRow *selected = gtk_list_box_get_selected_row(GTK_LIST_BOX(sel->list_box));
		GList *children = gtk_container_get_children(GTK_CONTAINER(sel->list_box));
		GtkListBoxRow *first_visible = NULL;
		for (GList *l = children; l != NULL; l = l->next)
		{
			GtkListBoxRow *row = GTK_LIST_BOX_ROW(l->data);
			if (gtk_widget_get_child_visible(GTK_WIDGET(row)))
			{
				first_visible = row;
				break;
			}
		}
		g_list_free(children);
		if (selected == first_visible)
		{
			gtk_widget_grab_focus(sel->search_entry);
			return TRUE;
		}
	}
	return FALSE;
}

static gboolean on_model_button_press(GtkWidget *widget, GdkEventButton *event, gpointer user_data)
{
	(void)widget;
	(void)event;
	ModelSelector *sel = (ModelSelector*)user_data;
	if (sel && sel->button && GTK_IS_TOGGLE_BUTTON(sel->button) &&
	    gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(sel->button)))
	{
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(sel->button), FALSE);
		return TRUE;
	}
	return FALSE;
}

static void on_model_close_button_clicked(GtkButton *btn, gpointer user_data)
{
	(void)btn;
	ModelSelector *sel = (ModelSelector*)user_data;
	if (sel && sel->button && GTK_IS_TOGGLE_BUTTON(sel->button))
	{
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(sel->button), FALSE);
	}
}

/* A model list refresh: the provider it is for, and the selector of the
 * dialog, NULL once that is gone (the reply can come late) */
typedef struct {
	gchar *provider;
	ModelSelector *sel;
} ModelRefreshData;
static ModelRefreshData *pending_refresh = NULL;

static void on_model_refresh_done(gboolean success, const gchar *err_msg, GList *models, gpointer user_data)
{
	ModelRefreshData *data = (ModelRefreshData *)user_data;
	if (pending_refresh == data)
		pending_refresh = NULL;
	if (plugin_is_cleaning_up)
	{
		g_free(data->provider);
		g_free(data);
		return;
	}

	ModelSelector *sel = data->sel;
	if (sel && sel->refresh_button)
		gtk_widget_set_sensitive(sel->refresh_button, TRUE);
	/* The selector shows the models of another provider by now */
	if (g_strcmp0(config_widgets.current_provider, data->provider) != 0)
		sel = NULL;

	AIProviderConfig *prov = ai_provider_find_by_name(data->provider);
	g_free(data->provider);
	g_free(data);
	if (!prov)
		return;

	if (success && models)
	{
		prov->check_passed = TRUE;
		GList *old_models = prov->models;

		/* Automatically allow newly found models */
		for (GList *l = models; l != NULL; l = l->next)
		{
			const gchar *m = (const gchar *)l->data;
			gboolean was_known = (g_list_find_custom(old_models, m, (GCompareFunc)g_strcmp0) != NULL);
			if (!was_known)
			{
				if (!g_list_find_custom(prov->allowed_models, m, (GCompareFunc)g_strcmp0))
				{
					prov->allowed_models = g_list_append(prov->allowed_models, g_strdup(m));
				}
			}
		}

		prov->models = copy_string_list(models);
		if (old_models)
			g_list_free_full(old_models, g_free);

		if (!prov->allowed_models)
			prov->allowed_models = copy_string_list(prov->models);

		/* Re-populate model selector */
		if (sel)
		{
			gchar *prev_sel = g_strdup(model_selector_get_active_model(sel));
			model_selector_clear(sel);
			for (GList *l = prov->allowed_models; l != NULL; l = l->next)
			{
				const gchar *m = (const gchar *)l->data;
				if (m && *m)
					model_selector_add_model(sel, m);
			}

			if (prev_sel && *prev_sel && model_selector_has_model(sel, prev_sel))
			{
				model_selector_set_active_model(sel, prev_sel);
			}
			else if (prov->allowed_models)
			{
				model_selector_set_active_model(sel, (const gchar *)prov->allowed_models->data);
				g_free(prov->selected_model);
				prov->selected_model = g_strdup((const gchar *)prov->allowed_models->data);
			}
			g_free(prev_sel);
			model_selector_update_height(sel);
		}

		save_config();
	}
	else
	{
		prov->check_passed = FALSE;
		if (!sel)
			return;
		GtkWidget *toplevel = sel->popup ? gtk_widget_get_toplevel(sel->popup) : NULL;
		GtkWidget *warn = gtk_message_dialog_new(GTK_IS_WINDOW(toplevel) ? GTK_WINDOW(toplevel) : NULL,
			GTK_DIALOG_MODAL,
			GTK_MESSAGE_WARNING,
			GTK_BUTTONS_OK,
			_("Failed to refresh models:\n\n%s"),
			err_msg ? err_msg : _("Connection error"));
		gtk_dialog_run(GTK_DIALOG(warn));
		gtk_widget_destroy(warn);
	}
}

static void on_model_refresh_button_clicked(GtkButton *btn, gpointer user_data)
{
	(void)btn;
	ModelSelector *sel = (ModelSelector*)user_data;
	/* The dialog's provider (not the chat's) */
	AIProviderConfig *prov = ai_provider_find_by_name(config_widgets.current_provider);
	if (!prov)
		return;

	if (sel->refresh_button)
		gtk_widget_set_sensitive(sel->refresh_button, FALSE);

	ModelRefreshData *data = g_new0(ModelRefreshData, 1);
	data->provider = g_strdup(prov->name);
	data->sel = sel;
	pending_refresh = data;
	ai_sidekick_check_connection_async(soup_session,
	                                    prov->type,
	                                    prov->api_key,
	                                    prov->host,
	                                    NULL,
	                                    on_model_refresh_done,
	                                    data);
}

static gboolean on_popup_button_press(GtkWidget *widget, GdkEventButton *event, gpointer user_data)
{
	ModelSelector *sel = (ModelSelector*)user_data;
	GtkWidget *event_widget = gtk_get_event_widget((GdkEvent*)event);

	gboolean inside = FALSE;
	if (event_widget)
	{
		inside = (event_widget == widget || gtk_widget_is_ancestor(event_widget, widget));
	}
	else if (event->window == gtk_widget_get_window(widget))
	{
		GtkAllocation alloc;
		gtk_widget_get_allocation(widget, &alloc);
		inside = (event->x >= 0 && event->x < alloc.width && event->y >= 0 && event->y < alloc.height);
	}

	if (!inside)
	{
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(sel->button), FALSE);
		return TRUE;
	}
	return FALSE;
}

static gboolean on_popup_key_press(GtkWidget *widget, GdkEventKey *event, gpointer user_data)
{
	(void)widget;
	ModelSelector *sel = (ModelSelector*)user_data;
	if (event->keyval == GDK_KEY_Escape)
	{
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(sel->button), FALSE);
		return TRUE;
	}
	return FALSE;
}

static gboolean on_popup_grab_broken(GtkWidget *widget, GdkEventGrabBroken *event, gpointer user_data)
{
	(void)widget;
	(void)event;
	ModelSelector *sel = (ModelSelector*)user_data;
	if (!sel || !sel->button || !GTK_IS_TOGGLE_BUTTON(sel->button))
		return TRUE;
	if (gtk_widget_in_destruction(sel->button))
		return TRUE;
	if (sel->popup && gtk_widget_in_destruction(sel->popup))
		return TRUE;
	if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(sel->button)))
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(sel->button), FALSE);
	return TRUE;
}

static void model_selector_update_height(ModelSelector *sel)
{
	if (!sel || !sel->scrolled_window)
		return;

	gint geany_win_height = 0;
	if (geany_data && geany_data->main_widgets && geany_data->main_widgets->window)
	{
		geany_win_height = gtk_widget_get_allocated_height(geany_data->main_widgets->window);
	}
	if (geany_win_height <= 0 && geany_data && geany_data->main_widgets && geany_data->main_widgets->notebook)
	{
		geany_win_height = gtk_widget_get_allocated_height(geany_data->main_widgets->notebook) + 150;
	}
	if (geany_win_height <= 0)
		geany_win_height = 600;

	gint max_items = (model_dropdown_max_items >= 8) ? model_dropdown_max_items : 25;
	gint items_height = max_items * 26;

	/* Height is the MIN of max_items height or the height of the window of Geany */
	gint max_height = MIN(items_height, geany_win_height);

	GdkDisplay *disp = gdk_display_get_default();
	if (disp)
	{
		GdkMonitor *mon = gdk_display_get_primary_monitor(disp);
		if (!mon && gdk_display_get_n_monitors(disp) > 0)
			mon = gdk_display_get_monitor(disp, 0);
		if (mon)
		{
			GdkRectangle workarea;
			gdk_monitor_get_workarea(mon, &workarea);
			if (workarea.height > 200 && max_height > workarea.height - 200)
				max_height = workarea.height - 200;
		}
	}

	DBG_FMT_LOG("model_selector_update_height: geany_win_height=%d, items_height=%d (items=%d), max_height=%d",
				geany_win_height, items_height, max_items, max_height);

	gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(sel->scrolled_window), max_height);
}

static void on_model_button_toggled(GtkToggleButton *button, gpointer user_data)
{
	ModelSelector *sel = (ModelSelector*)user_data;
	if (!sel || !sel->popup)
		return;

	gboolean active = gtk_toggle_button_get_active(button);
	if (active)
	{
		GtkWidget *toplevel = gtk_widget_get_toplevel(GTK_WIDGET(button));
		if (GTK_IS_WINDOW(toplevel))
		{
			gtk_window_set_transient_for(GTK_WINDOW(sel->popup), GTK_WINDOW(toplevel));
			gtk_window_set_destroy_with_parent(GTK_WINDOW(sel->popup), FALSE);
		}

		GtkAllocation btn_alloc;
		gtk_widget_get_allocation(GTK_WIDGET(button), &btn_alloc);

		gint root_x = 0, root_y = 0;
		GdkWindow *gw = gtk_widget_get_window(GTK_WIDGET(button));
		if (gw)
			gdk_window_get_root_coords(gw, btn_alloc.x, btn_alloc.y, &root_x, &root_y);
		else
		{
			gint origin_x = 0, origin_y = 0;
			if (gw)
				gdk_window_get_origin(gw, &origin_x, &origin_y);
			root_x = origin_x + btn_alloc.x;
			root_y = origin_y + btn_alloc.y;
		}

		/* Calculate available vertical space in Geany main window */
		GtkWidget *geany_win = (geany_data && geany_data->main_widgets) ? geany_data->main_widgets->window : NULL;
		gint space_below = -1;
		gint space_above = -1;

		if (geany_win && GTK_IS_WIDGET(geany_win))
		{
			gint geany_h = gtk_widget_get_allocated_height(geany_win);
			gint dialog_h = gtk_widget_get_allocated_height(toplevel);
			if (geany_h <= 0) geany_h = 600;
			if (dialog_h <= 0) dialog_h = 450;

			GdkWindow *gw_geany = gtk_widget_get_window(geany_win);
			gboolean got_x11 = FALSE;

			if (gw_geany && gw)
			{
				gint gy = 0, by = 0;
				gdk_window_get_root_coords(gw_geany, 0, 0, NULL, &gy);
				gdk_window_get_root_coords(gw, 0, btn_alloc.y + btn_alloc.height, NULL, &by);
				if (by > gy && (gy > 0 || by > btn_alloc.y + btn_alloc.height + 10))
				{
					space_below = (gy + geany_h) - by;
					space_above = (by - btn_alloc.height) - gy;
					got_x11 = TRUE;
				}
			}

			if (!got_x11)
			{
				/* Wayland: dialog is centered on Geany main window */
				gint dialog_y = (geany_h > dialog_h) ? (geany_h - dialog_h) / 2 : 0;
				gint btn_bottom = dialog_y + btn_alloc.y + btn_alloc.height;
				gint btn_top = dialog_y + btn_alloc.y;
				space_below = geany_h - btn_bottom;
				space_above = btn_top;
			}
		}

		/* Determine base max_height: MIN(items_height, geany_win_height) */
		gint geany_win_height = 0;
		if (geany_win && GTK_IS_WIDGET(geany_win))
			geany_win_height = gtk_widget_get_allocated_height(geany_win);
		if (geany_win_height <= 0)
			geany_win_height = 600;

		gint max_items = (model_dropdown_max_items >= 8) ? model_dropdown_max_items : 25;
		gint items_height = max_items * 26;
		gint base_max_height = MIN(items_height, geany_win_height);

		/* Extra chrome: search entry (~34px) + margins (12px) + frame/spacing (8px) = 54px */
		gint extra_chrome = 54;
		gboolean flip_up = FALSE;
		gint allowed_scrolled_height = base_max_height;

		if (space_below > 0)
		{
			gint max_below = space_below - extra_chrome - 8;
			if (max_below < 100 && space_above > space_below)
			{
				/* Not enough room below; flip upwards above the button */
				flip_up = TRUE;
				gint max_above = space_above - extra_chrome - 8;
				allowed_scrolled_height = MIN(base_max_height, max_above);
			}
			else
			{
				/* Ensure the bottom of the dropdown doesn't go below the bottom of Geany window */
				allowed_scrolled_height = MIN(base_max_height, max_below);
			}
		}

		if (allowed_scrolled_height < 80)
			allowed_scrolled_height = 80;

		gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(sel->scrolled_window),
		                                           allowed_scrolled_height);

		gint w = MAX(btn_alloc.width, 360);
		gtk_widget_set_size_request(sel->pop_box, w, -1);

		gtk_image_set_from_icon_name(GTK_IMAGE(sel->arrow),
			"pan-up-symbolic", GTK_ICON_SIZE_BUTTON);

		gtk_entry_set_text(GTK_ENTRY(sel->search_entry), "");

		GtkRequisition req;
		gtk_widget_get_preferred_size(sel->pop_box, NULL, &req);
		gint pop_height = req.height;

		gint x = root_x;
		gint y = flip_up ? (root_y - pop_height) : (root_y + btn_alloc.height);

		GdkDisplay *disp = gtk_widget_get_display(GTK_WIDGET(button));
		GdkMonitor *mon = gw ? gdk_display_get_monitor_at_window(disp, gw) : gdk_display_get_primary_monitor(disp);
		if (!mon && gdk_display_get_n_monitors(disp) > 0)
			mon = gdk_display_get_monitor(disp, 0);

		if (mon)
		{
			GdkRectangle workarea;
			gdk_monitor_get_workarea(mon, &workarea);
			/* Keep within vertical workarea */
			if (!flip_up && y + pop_height > workarea.y + workarea.height &&
			    (root_y - pop_height) >= workarea.y)
			{
				y = root_y - pop_height;
			}
			/* Keep within horizontal bounds */
			if (x + w > workarea.x + workarea.width)
				x = workarea.x + workarea.width - w;
			if (x < workarea.x)
				x = workarea.x;
		}

		gtk_window_move(GTK_WINDOW(sel->popup), x, y);
		gtk_widget_show_all(sel->popup);
		gtk_grab_add(sel->popup);

		if (sel->selected_model && *sel->selected_model && sel->list_box)
		{
			GList *children = gtk_container_get_children(GTK_CONTAINER(sel->list_box));
			for (GList *l = children; l != NULL; l = l->next)
			{
				GtkListBoxRow *row = GTK_LIST_BOX_ROW(l->data);
				const gchar *id = g_object_get_data(G_OBJECT(row), "model_id");
				if (g_strcmp0(id, sel->selected_model) == 0)
				{
					gtk_list_box_select_row(GTK_LIST_BOX(sel->list_box), row);
					GtkAdjustment *vadj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(sel->scrolled_window));
					if (vadj)
					{
						GtkAllocation row_alloc;
						gtk_widget_get_allocation(GTK_WIDGET(row), &row_alloc);
						gtk_adjustment_clamp_page(vadj, row_alloc.y, row_alloc.y + row_alloc.height);
					}
					break;
				}
			}
			g_list_free(children);
		}

		gtk_widget_grab_focus(sel->search_entry);
	}
	else
	{
		gtk_grab_remove(sel->popup);
		gtk_widget_hide(sel->popup);
		gtk_image_set_from_icon_name(GTK_IMAGE(sel->arrow),
			"pan-down-symbolic", GTK_ICON_SIZE_BUTTON);
	}
}

static void on_model_selector_destroy(GtkWidget *widget, gpointer user_data)
{
	(void)widget;
	ModelSelector *sel = (ModelSelector*)user_data;
	if (sel)
	{
		if (config_widgets.model_selector == sel)
			config_widgets.model_selector = NULL;
		if (pending_refresh && pending_refresh->sel == sel)
			pending_refresh->sel = NULL;

		if (sel->popup)
		{
			GtkWidget *popup = sel->popup;
			sel->popup = NULL;
			if (GTK_IS_WIDGET(popup))
			{
				if (gtk_widget_has_grab(popup))
					gtk_grab_remove(popup);
				gtk_widget_destroy(popup);
			}
		}
		g_free(sel->filter_text);
		sel->filter_text = NULL;
		g_free(sel->selected_model);
		sel->selected_model = NULL;
		if (sel->all_models)
		{
			g_list_free_full(sel->all_models, g_free);
			sel->all_models = NULL;
		}
		g_free(sel);
	}
}

static void model_selector_clear(ModelSelector *sel)
{
	if (!sel)
		return;

	if (sel->button && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(sel->button)))
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(sel->button), FALSE);

	GList *children = gtk_container_get_children(GTK_CONTAINER(sel->list_box));
	for (GList *l = children; l != NULL; l = l->next)
	{
		gtk_widget_destroy(GTK_WIDGET(l->data));
	}
	g_list_free(children);

	if (sel->all_models)
	{
		g_list_free_full(sel->all_models, g_free);
		sel->all_models = NULL;
	}
	g_free(sel->selected_model);
	sel->selected_model = NULL;
	gtk_label_set_text(GTK_LABEL(sel->label), "Select Model...");
}

static void model_selector_add_model(ModelSelector *sel, const gchar *model_id)
{
	if (!sel || !model_id || !*model_id)
		return;

	if (g_list_find_custom(sel->all_models, model_id, (GCompareFunc)g_strcmp0))
		return;

	sel->all_models = g_list_append(sel->all_models, g_strdup(model_id));

	GtkWidget *row = gtk_list_box_row_new();
	GtkWidget *lbl = gtk_label_new(model_id);
	gtk_label_set_xalign(GTK_LABEL(lbl), 0.0);
	gtk_widget_set_margin_start(lbl, 8);
	gtk_widget_set_margin_end(lbl, 8);
	gtk_widget_set_margin_top(lbl, 4);
	gtk_widget_set_margin_bottom(lbl, 4);
	gtk_container_add(GTK_CONTAINER(row), lbl);

	g_object_set_data_full(G_OBJECT(row), "model_id", g_strdup(model_id), g_free);
	gtk_container_add(GTK_CONTAINER(sel->list_box), row);
	gtk_widget_show_all(row);
}

static ModelSelector *model_selector_new(void)
{
	ModelSelector *sel = g_new0(ModelSelector, 1);

	sel->button = gtk_toggle_button_new();
	gtk_widget_set_size_request(sel->button, 250, 32);
	gtk_widget_set_hexpand(sel->button, TRUE);
	gtk_widget_set_halign(sel->button, GTK_ALIGN_FILL);

	GtkWidget *btn_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	sel->label = gtk_label_new("Select Model...");
	gtk_label_set_xalign(GTK_LABEL(sel->label), 0.0);
	sel->arrow = gtk_image_new_from_icon_name("pan-down-symbolic", GTK_ICON_SIZE_BUTTON);

	gtk_box_pack_start(GTK_BOX(btn_box), sel->label, TRUE, TRUE, 0);
	gtk_box_pack_end(GTK_BOX(btn_box), sel->arrow, FALSE, FALSE, 0);
	gtk_container_add(GTK_CONTAINER(sel->button), btn_box);

	sel->popup = gtk_window_new(GTK_WINDOW_POPUP);
	gtk_window_set_type_hint(GTK_WINDOW(sel->popup), GDK_WINDOW_TYPE_HINT_COMBO);
	gtk_window_set_resizable(GTK_WINDOW(sel->popup), FALSE);
	g_signal_connect(sel->popup, "destroy", G_CALLBACK(gtk_widget_destroyed), &sel->popup);

	GtkWidget *frame = gtk_frame_new(NULL);
	gtk_frame_set_shadow_type(GTK_FRAME(frame), GTK_SHADOW_ETCHED_IN);
	gtk_container_add(GTK_CONTAINER(sel->popup), frame);

	sel->pop_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
	gtk_widget_set_margin_start(sel->pop_box, 6);
	gtk_widget_set_margin_end(sel->pop_box, 6);
	gtk_widget_set_margin_top(sel->pop_box, 6);
	gtk_widget_set_margin_bottom(sel->pop_box, 6);
	gtk_widget_set_size_request(sel->pop_box, 360, -1);
	gtk_container_add(GTK_CONTAINER(frame), sel->pop_box);

	GtkWidget *filter_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
	gtk_widget_set_hexpand(filter_box, TRUE);

	sel->search_entry = gtk_search_entry_new();
	gtk_entry_set_placeholder_text(GTK_ENTRY(sel->search_entry), "Filter models (e.g. 5.6)...");
	gtk_widget_set_hexpand(sel->search_entry, TRUE);
	gtk_box_pack_start(GTK_BOX(filter_box), sel->search_entry, TRUE, TRUE, 0);

	sel->refresh_button = gtk_button_new_from_icon_name("view-refresh-symbolic", GTK_ICON_SIZE_BUTTON);
	gtk_button_set_relief(GTK_BUTTON(sel->refresh_button), GTK_RELIEF_NONE);
	gtk_widget_set_tooltip_text(sel->refresh_button, _("Refresh list of models"));
	gtk_box_pack_start(GTK_BOX(filter_box), sel->refresh_button, FALSE, FALSE, 0);

	sel->close_button = gtk_button_new_from_icon_name("window-close-symbolic", GTK_ICON_SIZE_BUTTON);
	gtk_button_set_relief(GTK_BUTTON(sel->close_button), GTK_RELIEF_NONE);
	gtk_widget_set_tooltip_text(sel->close_button, _("Close dropdown"));
	gtk_box_pack_start(GTK_BOX(filter_box), sel->close_button, FALSE, FALSE, 0);

	gtk_box_pack_start(GTK_BOX(sel->pop_box), filter_box, FALSE, FALSE, 0);

	sel->scrolled_window = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sel->scrolled_window),
								   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(sel->scrolled_window), TRUE);
	gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(sel->scrolled_window), 60);

	sel->list_box = gtk_list_box_new();
	gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(sel->list_box), TRUE);
	gtk_list_box_set_selection_mode(GTK_LIST_BOX(sel->list_box), GTK_SELECTION_SINGLE);
	gtk_list_box_set_filter_func(GTK_LIST_BOX(sel->list_box), model_filter_func, sel, NULL);

	gtk_container_add(GTK_CONTAINER(sel->scrolled_window), sel->list_box);
	gtk_box_pack_start(GTK_BOX(sel->pop_box), sel->scrolled_window, TRUE, TRUE, 0);

	/* Prevent header button label from looking grayed out / dimmed when popup has focus */
	GtkCssProvider *css_prov = gtk_css_provider_new();
	gtk_css_provider_load_from_data(css_prov,
		"button.model-selector-btn:backdrop, "
		"button.model-selector-btn:checked:backdrop, "
		"button.model-selector-btn label:backdrop { "
		"  color: inherit; "
		"  opacity: 1.0; "
		"}", -1, NULL);
	gtk_style_context_add_class(gtk_widget_get_style_context(sel->button), "model-selector-btn");
	gtk_style_context_add_provider(gtk_widget_get_style_context(sel->button),
		GTK_STYLE_PROVIDER(css_prov), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
	g_object_unref(css_prov);

	gtk_widget_show_all(sel->button);
	model_selector_update_height(sel);

	gtk_widget_add_events(sel->popup, GDK_BUTTON_PRESS_MASK);
	g_signal_connect(sel->popup, "button-press-event", G_CALLBACK(on_popup_button_press), sel);
	g_signal_connect(sel->popup, "key-press-event", G_CALLBACK(on_popup_key_press), sel);
	g_signal_connect(sel->popup, "grab-broken-event", G_CALLBACK(on_popup_grab_broken), sel);

	g_signal_connect(sel->button, "button-press-event", G_CALLBACK(on_model_button_press), sel);
	g_signal_connect(sel->button, "toggled", G_CALLBACK(on_model_button_toggled), sel);
	g_signal_connect(sel->refresh_button, "clicked", G_CALLBACK(on_model_refresh_button_clicked), sel);
	g_signal_connect(sel->close_button, "clicked", G_CALLBACK(on_model_close_button_clicked), sel);
	g_signal_connect(sel->search_entry, "changed", G_CALLBACK(on_model_search_changed), sel);
	g_signal_connect(sel->search_entry, "activate", G_CALLBACK(on_model_search_activated), sel);
	g_signal_connect(sel->search_entry, "key-press-event", G_CALLBACK(on_model_search_key_press), sel);
	g_signal_connect(sel->list_box, "row-activated", G_CALLBACK(on_model_row_activated), sel);
	g_signal_connect(sel->list_box, "key-press-event", G_CALLBACK(on_model_list_box_key_press), sel);
	g_signal_connect(sel->button, "destroy", G_CALLBACK(on_model_selector_destroy), sel);

	return sel;
}

enum {
	COMBO_COL_NAME,
	COMBO_COL_SENSITIVE,
	COMBO_COL_DISPLAY,
	COMBO_COL_PTR,
	COMBO_NUM_COLS
};

static void on_provider_changed(GtkComboBox *widget, gpointer user_data);

static void reload_provider_combo(void)
{
	if (!config_widgets.provider_combo)
		return;

	gchar *shown_provider = g_strdup(config_widgets.current_provider);
	gchar *shown_model = config_widgets.model_selector ?
		g_strdup(model_selector_get_active_model(config_widgets.model_selector)) : NULL;

	GtkListStore *store = gtk_list_store_new(COMBO_NUM_COLS,
	                                         G_TYPE_STRING,
	                                         G_TYPE_BOOLEAN,
	                                         G_TYPE_STRING,
	                                         G_TYPE_POINTER);

	GtkTreeIter iter;
	GtkTreeIter select_iter;
	gboolean found_active = FALSE;
	/* The dialog shows its own choice, first the saved default: not the
	 * provider the chat switched to, which OK would make the default */
	const gchar *want_provider = ai_provider_find_by_name(config_widgets.current_provider) ?
		config_widgets.current_provider :
		ai_provider_find_by_name(default_configured_provider) ? default_configured_provider : ai_provider;
	GtkTreeIter first_sensitive_iter;
	gboolean found_sensitive = FALSE;
	gint idx = 0;
	gint select_idx = -1;
	gint first_sensitive_idx = -1;

	for (GList *l = provider_configs; l != NULL; l = l->next, idx++)
	{
		AIProviderConfig *p = (AIProviderConfig *)l->data;
		gboolean sens = p->check_passed;
		gchar *disp;

		if (!sens)
		{
			if (p->auth_type == AI_AUTH_API_KEY && (!p->api_key || !*p->api_key))
				disp = g_strdup_printf("%s [Missing API key]", p->name);
			else
				disp = g_strdup_printf("%s [Check Failed]", p->name);
		}
		else
		{
			disp = g_strdup(p->name);
		}

		gtk_list_store_append(store, &iter);
		gtk_list_store_set(store, &iter,
		                   COMBO_COL_NAME, p->name,
		                   COMBO_COL_SENSITIVE, sens,
		                   COMBO_COL_DISPLAY, disp,
		                   COMBO_COL_PTR, p,
		                   -1);
		g_free(disp);

		if (!found_sensitive && sens)
		{
			first_sensitive_iter = iter;
			found_sensitive = TRUE;
			first_sensitive_idx = idx;
		}

		if (want_provider && g_strcmp0(p->name, want_provider) == 0)
		{
			select_iter = iter;
			found_active = TRUE;
			select_idx = idx;
		}
	}

	g_signal_handlers_block_by_func(config_widgets.provider_combo, G_CALLBACK(on_provider_changed), NULL);
	gtk_combo_box_set_model(GTK_COMBO_BOX(config_widgets.provider_combo), GTK_TREE_MODEL(store));
	g_object_unref(store);

	if (found_active && (select_idx >= 0))
	{
		gtk_combo_box_set_active_iter(GTK_COMBO_BOX(config_widgets.provider_combo), &select_iter);
		config_widgets.prev_valid_provider_idx = select_idx;
	}
	else if (found_sensitive && (first_sensitive_idx >= 0))
	{
		gtk_combo_box_set_active_iter(GTK_COMBO_BOX(config_widgets.provider_combo), &first_sensitive_iter);
		config_widgets.prev_valid_provider_idx = first_sensitive_idx;
	}
	else
	{
		gtk_combo_box_set_active(GTK_COMBO_BOX(config_widgets.provider_combo), -1);
		config_widgets.prev_valid_provider_idx = -1;
	}
	g_signal_handlers_unblock_by_func(config_widgets.provider_combo, G_CALLBACK(on_provider_changed), NULL);

	on_provider_changed(GTK_COMBO_BOX(config_widgets.provider_combo), NULL);

	/* Same provider as before the reload: keep its model chosen in the
	 * dialog (not applied yet) */
	if (shown_model && config_widgets.model_selector &&
	    g_strcmp0(shown_provider, config_widgets.current_provider) == 0 &&
	    model_selector_has_model(config_widgets.model_selector, shown_model))
		model_selector_set_active_model(config_widgets.model_selector, shown_model);
	g_free(shown_provider);
	g_free(shown_model);
}

static void on_provider_changed(GtkComboBox *widget, gpointer user_data)
{
	(void)user_data;
	GtkTreeIter iter;
	if (!gtk_combo_box_get_active_iter(widget, &iter))
	{
		if (config_widgets.model_selector)
		{
			model_selector_clear(config_widgets.model_selector);
			gtk_label_set_text(GTK_LABEL(config_widgets.model_selector->label), _("No provider configured"));
		}
		return;
	}

	GtkTreeModel *model = gtk_combo_box_get_model(widget);
	gboolean sensitive = TRUE;
	AIProviderConfig *prov = NULL;
	gtk_tree_model_get(model, &iter,
	                   COMBO_COL_SENSITIVE, &sensitive,
	                   COMBO_COL_PTR, &prov,
	                   -1);

	if (!sensitive || !prov)
	{
		if (prov && gtk_combo_box_get_active(widget) == config_widgets.prev_valid_provider_idx)
		{
			/* Shown on purpose (the default, whose check failed): the
			 * dialog's provider, without models to choose from; OK keeps
			 * the default model */
			g_free(config_widgets.current_provider);
			config_widgets.current_provider = g_strdup(prov->name);
			if (config_widgets.model_selector)
			{
				model_selector_clear(config_widgets.model_selector);
				gtk_label_set_text(GTK_LABEL(config_widgets.model_selector->label), _("Check failed"));
			}
			return;
		}
		/* Revert to previous valid selection */
		if (config_widgets.prev_valid_provider_idx >= 0)
		{
			gtk_combo_box_set_active(widget, config_widgets.prev_valid_provider_idx);
		}
		return;
	}

	config_widgets.prev_valid_provider_idx = gtk_combo_box_get_active(widget);

	/* 1. Update current_provider and active ai_provider */
	g_free(config_widgets.current_provider);
	config_widgets.current_provider = g_strdup(prov->name);

	/* The dialog's choice only: the chat's provider changes with OK/Apply
	 * (see on_configure_response()) */

	/* 2. Model selector: populate with allowed models */
	if (config_widgets.model_selector)
	{
		model_selector_clear(config_widgets.model_selector);
		GList *target_models = prov->allowed_models ? prov->allowed_models : prov->models;

		for (GList *l = target_models; l != NULL; l = l->next)
		{
			const gchar *m = (const gchar *)l->data;
			if (m && *m)
				model_selector_add_model(config_widgets.model_selector, m);
		}

		if (g_strcmp0(prov->name, default_configured_provider) == 0 &&
		    default_configured_model && *default_configured_model &&
		    model_selector_has_model(config_widgets.model_selector, default_configured_model))
		{
			model_selector_set_active_model(config_widgets.model_selector, default_configured_model);
		}
		else if (prov->selected_model && *prov->selected_model &&
		    model_selector_has_model(config_widgets.model_selector, prov->selected_model))
		{
			model_selector_set_active_model(config_widgets.model_selector, prov->selected_model);
		}
		else if (target_models)
		{
			model_selector_set_active_model(config_widgets.model_selector, (const gchar *)target_models->data);
			g_free(prov->selected_model);
			prov->selected_model = g_strdup((const gchar *)target_models->data);
		}

		model_selector_update_height(config_widgets.model_selector);
	}
}

static void on_provider_list_updated(gpointer user_data)
{
	(void)user_data;
	reload_provider_combo();
}

static void on_add_button_clicked(GtkButton *btn, gpointer user_data)
{
	(void)user_data;
	GtkWidget *toplevel = gtk_widget_get_toplevel(GTK_WIDGET(btn));
	if (show_add_provider_dialog(GTK_WINDOW(toplevel), soup_session, on_provider_list_updated, NULL))
	{
		/* Show the added provider, if it can be used */
		GList *last = g_list_last(provider_configs);
		AIProviderConfig *added = last ? (AIProviderConfig *)last->data : NULL;
		if (added && added->check_passed)
		{
			g_free(config_widgets.current_provider);
			config_widgets.current_provider = g_strdup(added->name);
			reload_provider_combo();
		}
	}
}

static void on_manage_button_clicked(GtkButton *btn, gpointer user_data)
{
	(void)user_data;
	GtkWidget *toplevel = gtk_widget_get_toplevel(GTK_WIDGET(btn));
	show_manage_providers_dialog(GTK_WINDOW(toplevel), soup_session, on_provider_list_updated, NULL);
}

/* The defaults when the dialog opened (or was last applied) */
static gchar *pref_open_default_provider = NULL;
static gchar *pref_open_default_model = NULL;

static void remember_open_defaults(void)
{
	g_free(pref_open_default_provider);
	pref_open_default_provider = g_strdup(default_configured_provider);
	g_free(pref_open_default_model);
	pref_open_default_model = g_strdup(default_configured_model);
}

void ai_sidekick_pref_provider_renamed(const gchar *old_name, const gchar *new_name)
{
	if (g_strcmp0(pref_open_default_provider, old_name) == 0)
	{
		g_free(pref_open_default_provider);
		pref_open_default_provider = g_strdup(new_name);
	}
	if (g_strcmp0(config_widgets.current_provider, old_name) == 0)
	{
		g_free(config_widgets.current_provider);
		config_widgets.current_provider = g_strdup(new_name);
	}
}

static void on_configure_response(GtkDialog *dialog, gint response_id, gpointer user_data)
{
	(void)dialog;
	(void)user_data;

	/* Always close model dropdown if active before closing or processing dialog */
	if (config_widgets.model_selector &&
	    config_widgets.model_selector->button &&
	    GTK_IS_TOGGLE_BUTTON(config_widgets.model_selector->button) &&
	    gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(config_widgets.model_selector->button)))
	{
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(config_widgets.model_selector->button), FALSE);
	}

	/* Cancel: nothing to undo, the dialog changes nothing before OK/Apply
	 * (the provider dialogs save providers added, edited or deleted) */
	if (response_id != GTK_RESPONSE_APPLY && response_id != GTK_RESPONSE_OK)
		return;

	if (!config_file)
		return;

	GKeyFile *config = g_key_file_new();
	g_key_file_load_from_file(config, config_file, G_KEY_FILE_NONE, NULL);

	gchar *provider = NULL;
	GtkTreeIter iter;
	if (config_widgets.provider_combo &&
	    gtk_combo_box_get_active_iter(GTK_COMBO_BOX(config_widgets.provider_combo), &iter))
	{
		GtkTreeModel *m = gtk_combo_box_get_model(GTK_COMBO_BOX(config_widgets.provider_combo));
		gtk_tree_model_get(m, &iter, COMBO_COL_NAME, &provider, -1);
	}
	if (!provider && ai_provider)
		provider = g_strdup(ai_provider);

	AIProviderConfig *prov_cfg = provider ? ai_provider_find_by_name(provider) : NULL;
	const gchar *key = prov_cfg ? (prov_cfg->api_key ? prov_cfg->api_key : "") : (api_key ? api_key : "");
	const gchar *host = prov_cfg ? (prov_cfg->host ? prov_cfg->host : "") : (openai_compatible_host ? openai_compatible_host : "");
	const gchar *model = config_widgets.model_selector ?
		model_selector_get_active_model(config_widgets.model_selector) : "";
	/* The selector shows the models of the dialog's provider only */
	if (g_strcmp0(provider, config_widgets.current_provider) != 0)
		model = NULL;
	/* No model shown (e.g. the default provider failed its check): keep the
	 * default model, or the provider's */
	if ((!model || !*model) && g_strcmp0(provider, pref_open_default_provider) == 0)
		model = pref_open_default_model;
	if ((!model || !*model) && prov_cfg)
		model = prov_cfg->selected_model;
	const gint timeout = config_widgets.timeout_spin ?
		gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(config_widgets.timeout_spin)) : socket_timeout;
	const guint max_resp = config_widgets.max_response_spin ?
		(guint)gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(config_widgets.max_response_spin)) : max_response_kb;
	const gboolean new_highlight_math = config_widgets.highlight_math_blocks_check ?
		gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(config_widgets.highlight_math_blocks_check)) : highlight_math_blocks;
	const gboolean new_reload_last_conv = config_widgets.reload_last_conv_check ?
		gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(config_widgets.reload_last_conv_check)) : reload_last_conversation;
	const gchar *new_msg_font = config_widgets.message_font_button ?
		gtk_font_chooser_get_font(GTK_FONT_CHOOSER(config_widgets.message_font_button)) : NULL;
	const gchar *new_thought_font = config_widgets.thought_font_button ?
		gtk_font_chooser_get_font(GTK_FONT_CHOOSER(config_widgets.thought_font_button)) : NULL;
	const gchar *new_math_font = config_widgets.math_font_button ?
		gtk_font_chooser_get_font(GTK_FONT_CHOOSER(config_widgets.math_font_button)) : NULL;

	if (model_dropdown_max_items < 8)
		model_dropdown_max_items = 8;

	/* Get theme selection */
	gint theme_index = config_widgets.theme_combo ?
		gtk_combo_box_get_active(GTK_COMBO_BOX(config_widgets.theme_combo)) : 0;
	const gchar *new_theme = NULL;
	switch (theme_index) {
		case 1: new_theme = "theme-light"; break;
		case 2: new_theme = "theme-dark"; break;
		case 3: new_theme = "theme-custom"; break;
		default: new_theme = "theme-default"; break;
	}

	if (g_strcmp0(new_theme, "theme-custom") != 0)
	{
		g_free(last_system_theme);
		last_system_theme = g_strdup(new_theme);
	}

	/* Update AIProviderConfig for active provider */
	if (prov_cfg)
	{
		/* (model can be prov_cfg->selected_model itself) */
		if (model && *model && model != prov_cfg->selected_model)
		{
			g_free(prov_cfg->selected_model);
			prov_cfg->selected_model = g_strdup(model);
		}
	}

	/* These are the defaults now (saved as the active provider) */
	gboolean defaults_changed = g_strcmp0(provider, pref_open_default_provider) != 0 ||
		g_strcmp0(model, pref_open_default_model) != 0;
	ai_sidekick_set_default_configured(provider, model);

	/* Save providers collection */
	ai_providers_save(config);

	/* General section persistence for backward compatibility */
	g_key_file_set_string(config, "general", "ai_provider", provider ? provider : "");
	g_key_file_remove_key(config, "general", "api_key", NULL);

	if (provider && *provider)
	{
		gchar *prov_key_name = g_strdup_printf("api_key_%s", provider);
		g_key_file_set_string(config, "general", prov_key_name, key ? key : "");
		g_free(prov_key_name);
	}
	g_key_file_set_string(config, "general", "openai_compatible_host", host ? host : "");
	g_key_file_set_integer(config, "general", "socket_timeout", timeout);
	g_key_file_set_integer(config, "general", "max_response_kb", max_resp);
	g_key_file_set_boolean(config, "general", "highlight_math_blocks", new_highlight_math);
	g_key_file_set_boolean(config, "general", "reload_last_conversation", new_reload_last_conv);
	g_key_file_set_integer(config, "general", "model_dropdown_max_items", model_dropdown_max_items);
	g_key_file_remove_key(config, "general", "show_in_editor", NULL);
	g_key_file_set_string(config, "general", "css_theme", new_theme);

	if (new_msg_font && *new_msg_font)
		g_key_file_set_string(config, "fonts", "message_font", new_msg_font);
	else
		g_key_file_remove_key(config, "fonts", "message_font", NULL);

	if (new_thought_font && *new_thought_font)
		g_key_file_set_string(config, "fonts", "thought_font", new_thought_font);
	else
		g_key_file_remove_key(config, "fonts", "thought_font", NULL);

	if (new_math_font && *new_math_font)
		g_key_file_set_string(config, "fonts", "math_font", new_math_font);
	else
		g_key_file_remove_key(config, "fonts", "math_font", NULL);

	/* Save custom theme file path if set */
	if (config_widgets.custom_theme_chooser)
	{
		const gchar *custom_file = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(config_widgets.custom_theme_chooser));
		if (custom_file && *custom_file) {
			g_key_file_set_string(config, "general", "custom_theme_file", custom_file);
			g_free(custom_theme_file);
			custom_theme_file = g_strdup(custom_file);
		} else if (custom_theme_file) {
			/* Keep existing custom theme file */
			g_key_file_set_string(config, "general", "custom_theme_file", custom_theme_file);
		}
	}

	/* Save last system theme */
	if (last_system_theme && *last_system_theme) {
		g_key_file_set_string(config, "general", "last_system_theme", last_system_theme);
	}

	if (model && *model)
	{
		g_key_file_set_string(config, "general", "selected_model", model);
		if (provider && *provider)
		{
			gchar *sel_key = g_strdup_printf("selected_model_%s", provider);
			g_key_file_set_string(config, "general", sel_key, model);
			g_free(sel_key);
		}
	}
	else
	{
		g_key_file_remove_key(config, "general", "selected_model", NULL);
		if (provider && *provider)
		{
			gchar *sel_key = g_strdup_printf("selected_model_%s", provider);
			g_key_file_remove_key(config, "general", sel_key, NULL);
			g_free(sel_key);
		}
	}

	if (provider && *provider && config_widgets.model_selector && config_widgets.model_selector->all_models &&
	    g_strcmp0(provider, config_widgets.current_provider) == 0)
	{
		GString *models_str = g_string_new("");
		for (GList *l = config_widgets.model_selector->all_models; l != NULL; l = l->next)
		{
			g_string_append_printf(models_str, "%s,", (gchar*)l->data);
		}
		gchar *models_key = g_strdup_printf("models_%s", provider);
		g_key_file_set_string(config, "general", models_key, models_str->str);
		g_free(models_key);
		g_string_free(models_str, TRUE);
	}

	gchar *dir = g_path_get_dirname(config_file);
	g_mkdir_with_parents(dir, 0755);
	g_free(dir);
	GError *error = NULL;
	if (!g_key_file_save_to_file(config, config_file, &error))
	{
		g_warning("Failed to save config file: %s", error->message);
		g_error_free(error);
	}
	g_key_file_free(config);

	/* The chat keeps its provider and model (a conversation has its own),
	 * unless it has no provider it can use, or the defaults changed for a
	 * chat without a model of its own (a new conversation): then it follows
	 * the defaults.  Decided here, as reloading the conversation is skipped
	 * while a reply streams. */
	gboolean chat_follows = !ai_provider_find_by_name(ai_provider) ||
		(defaults_changed &&
		 (active_conversation_id <= 0 || db_conversation_get_last_model_id(active_conversation_id) <= 0));
	if (chat_follows)
	{
		/* key and host may be the globals themselves (no provider
		 * config): copied before those are freed */
		gchar *new_key = g_strdup(key ? key : "");
		gchar *new_host = g_strdup(host ? host : "");
		gchar *new_model = g_strdup(model ? model : "");

		g_free(ai_provider);
		g_free(api_key);
		g_free(openai_compatible_host);
		g_free(selected_model);
		ai_provider = g_strdup(provider ? provider : "");
		api_key = new_key;
		openai_compatible_host = new_host;
		selected_model = new_model;
		update_active_model_id(ai_provider, selected_model);
		chat_panel_set_active_model(NULL);
	}

	g_free(css_theme);
	css_theme = g_strdup(new_theme);

	g_free(message_font);
	message_font = (new_msg_font && *new_msg_font) ? g_strdup(new_msg_font) : NULL;
	g_free(thought_font);
	thought_font = (new_thought_font && *new_thought_font) ? g_strdup(new_thought_font) : NULL;
	g_free(math_font);
	math_font = (new_math_font && *new_math_font) ? g_strdup(new_math_font) : NULL;

	socket_timeout = timeout;
	max_response_kb = max_resp;
	highlight_math_blocks = new_highlight_math;
	reload_last_conversation = new_reload_last_conv;
	if (soup_session)
		soup_session_set_timeout(soup_session, socket_timeout);

	update_theme_menu_state();
	reload_chat_display();
	g_free(provider);

	/* The dialog stays open after Apply, with the new defaults */
	remember_open_defaults();
}

void save_config(void)
{
	if (!config_file) {
		g_warning("Cannot save config: config_file is NULL");
		return;
	}

	GKeyFile *config = g_key_file_new();
	g_key_file_load_from_file(config, config_file, G_KEY_FILE_NONE, NULL);

	/* Providers keep their own key, host and model (edited in the provider
	 * dialogs and the preferences).  Saved as defaults are those of the
	 * preferences, not the provider and model the chat switched to: this
	 * runs on many UI changes (pane moves, history, theme). */
	ai_providers_save(config);

	gboolean has_default = ai_provider_find_by_name(default_configured_provider) != NULL;
	const gchar *def_provider = has_default ? default_configured_provider : ai_provider;
	const gchar *def_model = has_default ? default_configured_model : selected_model;
	AIProviderConfig *def_p = ai_provider_find_by_name(def_provider);

	if (def_provider)
		g_key_file_set_string(config, "general", "ai_provider", def_provider);
	else
		g_key_file_remove_key(config, "general", "ai_provider", NULL);

	if (def_p && def_provider && *def_provider)
	{
		gchar *prov_key_name = g_strdup_printf("api_key_%s", def_provider);
		g_key_file_set_string(config, "general", prov_key_name, def_p->api_key ? def_p->api_key : "");
		g_free(prov_key_name);
	}
	/* Remove obsolete legacy api_key entry if present */
	g_key_file_remove_key(config, "general", "api_key", NULL);
	if (def_p)
		g_key_file_set_string(config, "general", "openai_compatible_host", def_p->host ? def_p->host : "");
	if (def_model)
	{
		g_key_file_set_string(config, "general", "selected_model", def_model);
		if (def_provider && *def_provider)
		{
			gchar *sel_key = g_strdup_printf("selected_model_%s", def_provider);
			g_key_file_set_string(config, "general", sel_key, def_model);
			g_free(sel_key);
		}
	}
	if (css_theme)
		g_key_file_set_string(config, "general", "css_theme", css_theme);

	if (custom_theme_file && *custom_theme_file) {
		g_key_file_set_string(config, "general", "custom_theme_file", custom_theme_file);
	}

	if (last_system_theme && *last_system_theme) {
		g_key_file_set_string(config, "general", "last_system_theme", last_system_theme);
	}

	g_key_file_set_integer(config, "general", "model_dropdown_max_items", model_dropdown_max_items);
	g_key_file_set_integer(config, "general", "chat_input_max_lines", chat_input_max_lines);
	g_key_file_set_integer(config, "general", "chat_input_max_chars", chat_input_max_chars);
	g_key_file_set_integer(config, "general", "socket_timeout", socket_timeout);
	g_key_file_set_integer(config, "general", "max_response_kb", max_response_kb);
	g_key_file_set_integer(config, "general", "max_tokens", max_tokens);
	g_key_file_set_boolean(config, "general", "highlight_math_blocks", highlight_math_blocks);
	g_key_file_set_boolean(config, "general", "reload_last_conversation", reload_last_conversation);
	g_key_file_remove_key(config, "general", "show_in_editor", NULL);

	if (message_font && *message_font)
		g_key_file_set_string(config, "fonts", "message_font", message_font);
	else
		g_key_file_remove_key(config, "fonts", "message_font", NULL);

	if (thought_font && *thought_font)
		g_key_file_set_string(config, "fonts", "thought_font", thought_font);
	else
		g_key_file_remove_key(config, "fonts", "thought_font", NULL);

	if (math_font && *math_font)
		g_key_file_set_string(config, "fonts", "math_font", math_font);
	else
		g_key_file_remove_key(config, "fonts", "math_font", NULL);

	g_key_file_set_integer(config, "history", "history_pin_mode", history_pin_mode);
	g_key_file_set_boolean(config, "history", "history_is_open", history_is_open);
	g_key_file_set_integer(config, "history", "history_side_width", history_side_width);
	g_key_file_set_integer(config, "history", "history_top_height", history_top_height);
	g_key_file_set_integer(config, "history", "history_title_max_len", history_title_max_len);
	g_key_file_set_boolean(config, "history", "search_options_visible", history_search_options_visible);

	gchar *dir = g_path_get_dirname(config_file);
	g_mkdir_with_parents(dir, 0755);
	g_free(dir);

	GError *error = NULL;
	if (!g_key_file_save_to_file(config, config_file, &error)) {
		g_warning("Failed to save config file: %s", error->message);
		g_error_free(error);
	}

	g_key_file_free(config);
}

void init_configuration(void)
{
	GKeyFile *config = g_key_file_new();

	if (config_file == NULL && geany_data && geany_data->app && geany_data->app->configdir)
		config_file = g_strconcat(geany_data->app->configdir, G_DIR_SEPARATOR_S,
								  "plugins", G_DIR_SEPARATOR_S,
								  "ai-sidekick", G_DIR_SEPARATOR_S, "ai-sidekick.conf", NULL);

	if (config_file)
		g_key_file_load_from_file(config, config_file, G_KEY_FILE_NONE, NULL);

	ai_providers_load(config);

	if (provider_configs != NULL)
	{
		AIProviderConfig *act_p = ai_provider_find_by_name(ai_provider);
		if (!act_p)
			act_p = (AIProviderConfig *)provider_configs->data;
		ai_provider_activate(act_p);
		g_free(selected_model);
		selected_model = g_strdup(act_p->selected_model ? act_p->selected_model : "");
	}
	else
	{
		g_free(ai_provider);
		ai_provider = NULL;
		g_free(api_key);
		api_key = g_strdup("");
		g_free(openai_compatible_host);
		openai_compatible_host = g_strdup("");
		g_free(selected_model);
		selected_model = g_strdup("");
	}
	update_active_model_id(ai_provider, selected_model);
	ai_sidekick_set_default_configured(ai_provider, selected_model);

	g_free(css_theme);
	css_theme = g_key_file_get_string(config, "general", "css_theme", NULL);
	if (css_theme == NULL) css_theme = g_strdup("theme-default");

	g_free(custom_theme_file);
	custom_theme_file = g_key_file_get_string(config, "general", "custom_theme_file", NULL);

	g_free(last_system_theme);
	last_system_theme = g_key_file_get_string(config, "general", "last_system_theme", NULL);
	if (last_system_theme == NULL) last_system_theme = g_strdup("theme-default");

	GError *error = NULL;
	socket_timeout = g_key_file_get_integer(config, "general", "socket_timeout", &error);
	if (error) {
		socket_timeout = 300;
		g_error_free(error);
		error = NULL;
	}

	max_response_kb = g_key_file_get_integer(config, "general", "max_response_kb", &error);
	if (error) {
		max_response_kb = 2048;
		g_error_free(error);
		error = NULL;
	}

	max_tokens = g_key_file_get_integer(config, "general", "max_tokens", &error);
	if (error) {
		max_tokens = 8192;
		g_error_free(error);
		error = NULL;
	}

	highlight_math_blocks = g_key_file_get_boolean(config, "general", "highlight_math_blocks", &error);
	if (error) {
		highlight_math_blocks = TRUE;
		g_error_free(error);
		error = NULL;
	}

	reload_last_conversation = g_key_file_get_boolean(config, "general", "reload_last_conversation", &error);
	if (error) {
		reload_last_conversation = TRUE;
		g_error_free(error);
		error = NULL;
	}

	model_dropdown_max_items = g_key_file_get_integer(config, "general", "model_dropdown_max_items", &error);
	if (error) {
		model_dropdown_max_items = 25;
		g_error_free(error);
		error = NULL;
	}
	if (model_dropdown_max_items < 8)
		model_dropdown_max_items = 8;

	chat_input_max_lines = g_key_file_get_integer(config, "general", "chat_input_max_lines", &error);
	if (error) {
		g_error_free(error);
		error = NULL;
		chat_input_max_lines = g_key_file_get_integer(config, "general", "input_max_lines", &error);
		if (error) {
			chat_input_max_lines = 10;
			g_error_free(error);
			error = NULL;
		}
	}
	if (chat_input_max_lines < 1)
		chat_input_max_lines = 10;

	chat_input_max_chars = g_key_file_get_integer(config, "general", "chat_input_max_chars", &error);
	if (error) {
		g_error_free(error);
		error = NULL;
		chat_input_max_chars = g_key_file_get_integer(config, "general", "input_max_chars", &error);
		if (error) {
			chat_input_max_chars = 4000;
			g_error_free(error);
			error = NULL;
		}
	}

	g_free(message_font);
	message_font = g_key_file_get_string(config, "fonts", "message_font", NULL);

	g_free(thought_font);
	thought_font = g_key_file_get_string(config, "fonts", "thought_font", NULL);

	g_free(math_font);
	math_font = g_key_file_get_string(config, "fonts", "math_font", NULL);

	history_pin_mode = g_key_file_get_integer(config, "history", "history_pin_mode", &error);
	if (error) { history_pin_mode = 0; g_error_free(error); error = NULL; }
	if (history_pin_mode < 0 || history_pin_mode > 4) history_pin_mode = 0;

	history_is_open = g_key_file_get_boolean(config, "history", "history_is_open", &error);
	if (error) { history_is_open = FALSE; g_error_free(error); error = NULL; }

	history_side_width = g_key_file_get_integer(config, "history", "history_side_width", &error);
	if (error) { history_side_width = 280; g_error_free(error); error = NULL; }
	if (history_side_width < 120) history_side_width = 280;

	history_top_height = g_key_file_get_integer(config, "history", "history_top_height", &error);
	if (error) { history_top_height = 200; g_error_free(error); error = NULL; }
	if (history_top_height < 100) history_top_height = 200;

	history_title_max_len = g_key_file_get_integer(config, "history", "history_title_max_len", &error);
	if (error) { history_title_max_len = 36; g_error_free(error); error = NULL; }
	if (history_title_max_len < 10) history_title_max_len = 36;

	history_search_options_visible = g_key_file_get_boolean(config, "history", "search_options_visible", &error);
	if (error) { history_search_options_visible = TRUE; g_error_free(error); error = NULL; }

	g_key_file_free(config);
}

void free_configuration(void)
{
	ai_providers_clear();
	g_free(config_file);
	g_free(ai_provider);
	g_free(api_key);
	g_free(openai_compatible_host);
	g_free(selected_model);
	g_free(css_theme);
	g_free(custom_theme_file);
	g_free(last_system_theme);
	last_system_theme = NULL;
	g_free(message_font);
	g_free(thought_font);
	g_free(math_font);

	g_free(default_configured_provider);
	default_configured_provider = NULL;
	g_free(default_configured_model);
	default_configured_model = NULL;

	g_free(pref_open_default_provider);
	pref_open_default_provider = NULL;
	g_free(pref_open_default_model);
	pref_open_default_model = NULL;

	config_file = NULL;
	ai_provider = NULL;
	api_key = NULL;
	openai_compatible_host = NULL;
	selected_model = NULL;
	css_theme = NULL;
	custom_theme_file = NULL;
	last_system_theme = NULL;
	message_font = NULL;
	thought_font = NULL;
	math_font = NULL;
}


static void on_configure_dialog_unmap(GtkWidget *widget, gpointer user_data)
{
	(void)widget;
	(void)user_data;
	if (config_widgets.model_selector &&
	    config_widgets.model_selector->button &&
	    GTK_IS_TOGGLE_BUTTON(config_widgets.model_selector->button) &&
	    gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(config_widgets.model_selector->button)))
	{
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(config_widgets.model_selector->button), FALSE);
	}
}

static void on_configure_vbox_destroy(GtkWidget *widget, gpointer user_data)
{
	(void)widget;
	(void)user_data;
	/* A model list refresh can still reply: no selector for it then */
	if (pending_refresh)
		pending_refresh->sel = NULL;
	g_free(config_widgets.current_provider);
	config_widgets.current_provider = NULL;
	memset(&config_widgets, 0, sizeof(config_widgets));
}

GtkWidget *plugin_configure(GtkDialog *dialog)
{
	if (config_file == NULL && geany_data && geany_data->app && geany_data->app->configdir)
	{
		init_configuration();
	}

	if (!provider_configs && config_file)
	{
		GKeyFile *cfg = g_key_file_new();
		if (g_key_file_load_from_file(cfg, config_file, G_KEY_FILE_NONE, NULL))
		{
			ai_providers_load(cfg);
		}
		g_key_file_free(cfg);
	}

	config_widgets.current_provider = NULL;
	remember_open_defaults();

	GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);

	/* Provider Section */
	GtkWidget *provider_label = gtk_label_new(_("AI Model Provider:"));
	gtk_widget_set_halign(provider_label, GTK_ALIGN_START);

	/* Provider Row: Dropdown (expanded) + Add Button + Manage Button */
	GtkWidget *provider_row_hbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	config_widgets.provider_combo = gtk_combo_box_new();
	gtk_widget_set_hexpand(config_widgets.provider_combo, TRUE);
	GtkCellRenderer *combo_renderer = gtk_cell_renderer_text_new();
	gtk_cell_layout_pack_start(GTK_CELL_LAYOUT(config_widgets.provider_combo), combo_renderer, TRUE);
	gtk_cell_layout_add_attribute(GTK_CELL_LAYOUT(config_widgets.provider_combo), combo_renderer, "text", COMBO_COL_DISPLAY);
	gtk_cell_layout_add_attribute(GTK_CELL_LAYOUT(config_widgets.provider_combo), combo_renderer, "sensitive", COMBO_COL_SENSITIVE);

	config_widgets.add_button = gtk_button_new_with_label(_("Add"));
	config_widgets.manage_button = gtk_button_new_with_label(_("Manage"));

	gtk_box_pack_start(GTK_BOX(provider_row_hbox), config_widgets.provider_combo, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(provider_row_hbox), config_widgets.add_button, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(provider_row_hbox), config_widgets.manage_button, FALSE, FALSE, 0);

	g_signal_connect(config_widgets.add_button, "clicked", G_CALLBACK(on_add_button_clicked), NULL);
	g_signal_connect(config_widgets.manage_button, "clicked", G_CALLBACK(on_manage_button_clicked), NULL);
	g_signal_connect(config_widgets.provider_combo, "changed", G_CALLBACK(on_provider_changed), NULL);

	GtkWidget *model_label = gtk_label_new(_("Default model:"));
	gtk_widget_set_halign(model_label, GTK_ALIGN_START);
	config_widgets.model_selector = model_selector_new();

	GtkWidget *timeout_label = gtk_label_new(_("AI Response Timeout (seconds, 0 for unlimited):"));
	gtk_widget_set_halign(timeout_label, GTK_ALIGN_START);
	config_widgets.timeout_spin = gtk_spin_button_new_with_range(0, 3600, 1);

	GtkWidget *theme_label = gtk_label_new(_("CSS Theme:"));
	gtk_widget_set_halign(theme_label, GTK_ALIGN_START);
	config_widgets.theme_combo = gtk_combo_box_text_new();

	/* Populate provider combo and sync active provider */
	reload_provider_combo();

	gtk_spin_button_set_value(GTK_SPIN_BUTTON(config_widgets.timeout_spin), socket_timeout);

	/* Populate theme combo */
	gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(config_widgets.theme_combo), _("Default (Pico.css auto)"));
	gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(config_widgets.theme_combo), _("Light"));
	gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(config_widgets.theme_combo), _("Dark"));
	gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(config_widgets.theme_combo), _("Custom"));

	if (g_strcmp0(css_theme, "theme-light") == 0)
		gtk_combo_box_set_active(GTK_COMBO_BOX(config_widgets.theme_combo), 1);
	else if (g_strcmp0(css_theme, "theme-dark") == 0)
		gtk_combo_box_set_active(GTK_COMBO_BOX(config_widgets.theme_combo), 2);
	else if (g_strcmp0(css_theme, "theme-custom") == 0)
		gtk_combo_box_set_active(GTK_COMBO_BOX(config_widgets.theme_combo), 3);
	else
		gtk_combo_box_set_active(GTK_COMBO_BOX(config_widgets.theme_combo), 0);

	/* Custom theme file chooser */
	GtkWidget *custom_theme_label = gtk_label_new(_("Custom theme file (CSS):"));
	gtk_widget_set_halign(custom_theme_label, GTK_ALIGN_START);
	config_widgets.custom_theme_chooser = gtk_file_chooser_button_new(
		_("Select Custom Theme CSS File"),
		GTK_FILE_CHOOSER_ACTION_OPEN);

	/* Add CSS file filter */
	GtkFileFilter *css_filter = gtk_file_filter_new();
	gtk_file_filter_set_name(css_filter, _("CSS Files (*.css)"));
	gtk_file_filter_add_pattern(css_filter, "*.css");
	gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(config_widgets.custom_theme_chooser), css_filter);

	GtkFileFilter *all_filter = gtk_file_filter_new();
	gtk_file_filter_set_name(all_filter, _("All Files"));
	gtk_file_filter_add_pattern(all_filter, "*");
	gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(config_widgets.custom_theme_chooser), all_filter);

	/* Set current custom theme file if exists */
	if (custom_theme_file && *custom_theme_file) {
		gtk_file_chooser_set_filename(GTK_FILE_CHOOSER(config_widgets.custom_theme_chooser),
									   custom_theme_file);
	}

	gtk_box_pack_start(GTK_BOX(vbox), provider_label, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), provider_row_hbox, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), model_label, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), model_selector_get_widget(config_widgets.model_selector), FALSE, FALSE, 0);
	GtkWidget *max_response_label = gtk_label_new("Max Response Size (KB, 0 for unlimited):");
	config_widgets.max_response_spin = gtk_spin_button_new_with_range(0, 65536, 128);
	gtk_spin_button_set_value(GTK_SPIN_BUTTON(config_widgets.max_response_spin), max_response_kb);

	config_widgets.highlight_math_blocks_check = gtk_check_button_new_with_label("Highlight math blocks with background and monospace font");
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(config_widgets.highlight_math_blocks_check), highlight_math_blocks);

	config_widgets.reload_last_conv_check = gtk_check_button_new_with_label("Reload last conversation at launch");
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(config_widgets.reload_last_conv_check), reload_last_conversation);

	gtk_box_pack_start(GTK_BOX(vbox), timeout_label, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), config_widgets.timeout_spin, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), max_response_label, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), config_widgets.max_response_spin, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), config_widgets.highlight_math_blocks_check, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), config_widgets.reload_last_conv_check, FALSE, FALSE, 0);
	/* Fonts configuration */
	GtkWidget *fonts_frame = gtk_frame_new(_("Fonts & Sizes"));
	GtkWidget *fonts_grid = gtk_grid_new();
	gtk_grid_set_row_spacing(GTK_GRID(fonts_grid), 6);
	gtk_grid_set_column_spacing(GTK_GRID(fonts_grid), 12);
	gtk_container_set_border_width(GTK_CONTAINER(fonts_grid), 6);

	GtkWidget *msg_font_label = gtk_label_new(_("Messages:"));
	gtk_widget_set_halign(msg_font_label, GTK_ALIGN_START);
	config_widgets.message_font_button = (message_font && *message_font) ?
		gtk_font_button_new_with_font(message_font) : gtk_font_button_new();
	gtk_font_chooser_set_show_preview_entry(GTK_FONT_CHOOSER(config_widgets.message_font_button), TRUE);

	GtkWidget *thought_font_label = gtk_label_new(_("Thought process:"));
	gtk_widget_set_halign(thought_font_label, GTK_ALIGN_START);
	config_widgets.thought_font_button = (thought_font && *thought_font) ?
		gtk_font_button_new_with_font(thought_font) : gtk_font_button_new();
	gtk_font_chooser_set_show_preview_entry(GTK_FONT_CHOOSER(config_widgets.thought_font_button), TRUE);

	GtkWidget *math_font_label = gtk_label_new(_("Math equations:"));
	gtk_widget_set_halign(math_font_label, GTK_ALIGN_START);
	config_widgets.math_font_button = (math_font && *math_font) ?
		gtk_font_button_new_with_font(math_font) : gtk_font_button_new();
	gtk_font_chooser_set_show_preview_entry(GTK_FONT_CHOOSER(config_widgets.math_font_button), TRUE);

	gtk_grid_attach(GTK_GRID(fonts_grid), msg_font_label, 0, 0, 1, 1);
	gtk_grid_attach(GTK_GRID(fonts_grid), config_widgets.message_font_button, 1, 0, 1, 1);
	gtk_grid_attach(GTK_GRID(fonts_grid), thought_font_label, 0, 1, 1, 1);
	gtk_grid_attach(GTK_GRID(fonts_grid), config_widgets.thought_font_button, 1, 1, 1, 1);
	gtk_grid_attach(GTK_GRID(fonts_grid), math_font_label, 0, 2, 1, 1);
	gtk_grid_attach(GTK_GRID(fonts_grid), config_widgets.math_font_button, 1, 2, 1, 1);

	gtk_container_add(GTK_CONTAINER(fonts_frame), fonts_grid);
	gtk_box_pack_start(GTK_BOX(vbox), fonts_frame, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), theme_label, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), config_widgets.theme_combo, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), custom_theme_label, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), config_widgets.custom_theme_chooser, FALSE, FALSE, 0);

	g_signal_connect(dialog, "response", G_CALLBACK(on_configure_response), NULL);
	g_signal_connect(dialog, "unmap", G_CALLBACK(on_configure_dialog_unmap), NULL);
	g_signal_connect(vbox, "destroy", G_CALLBACK(on_configure_vbox_destroy), NULL);

	gtk_widget_show_all(vbox);

	return vbox;
}
