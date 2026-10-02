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
gchar *css_theme = NULL;
gchar *custom_theme_file = NULL;
gchar *last_system_theme = NULL;
guint socket_timeout = 300;
gboolean show_in_editor = FALSE;
gint model_dropdown_max_items = 25;

typedef struct {
	GtkWidget *button;          /* GtkToggleButton */
	GtkWidget *label;           /* GtkLabel displaying current selected model */
	GtkWidget *arrow;           /* GtkImage pan-down / pan-up */
	GtkWidget *popup;           /* GtkWindow(GTK_WINDOW_POPUP) */
	GtkWidget *pop_box;         /* GtkBox inside popup */
	GtkWidget *search_entry;    /* GtkSearchEntry */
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
	GtkWidget *api_key_entry;
	GtkWidget *openai_compatible_host_entry;
	GtkWidget *check_button;
	GtkWidget *status_icon;
	ModelSelector *model_selector;
	GtkWidget *timeout_spin;
	GtkWidget *show_in_editor_check;
	GtkWidget *theme_combo;
	GtkWidget *custom_theme_chooser;
	gchar     *current_provider;
	GHashTable *dialog_api_keys;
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

	if (config_widgets.dialog_api_keys)
	{
		const gchar *val = g_hash_table_lookup(config_widgets.dialog_api_keys, provider);
		if (val)
			return g_strdup(val);
	}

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
		model_selector_set_active_model(sel, model_id);
		const gchar *provider = config_widgets.current_provider ?
			config_widgets.current_provider : ai_provider;
		update_active_model_id(provider, model_id);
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
			const gchar *provider = config_widgets.current_provider ?
				config_widgets.current_provider : ai_provider;
			update_active_model_id(provider, model_id);
		}
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(sel->button), FALSE);
	}
	else if (sel->filter_text && *sel->filter_text)
	{
		model_selector_set_active_model(sel, sel->filter_text);
		const gchar *provider = config_widgets.current_provider ?
			config_widgets.current_provider : ai_provider;
		update_active_model_id(provider, sel->filter_text);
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

	sel->close_button = gtk_button_new_from_icon_name("window-close-symbolic", GTK_ICON_SIZE_BUTTON);
	gtk_button_set_relief(GTK_BUTTON(sel->close_button), GTK_RELIEF_NONE);
	gtk_widget_set_tooltip_text(sel->close_button, "Close dropdown");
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
	g_signal_connect(sel->close_button, "clicked", G_CALLBACK(on_model_close_button_clicked), sel);
	g_signal_connect(sel->search_entry, "changed", G_CALLBACK(on_model_search_changed), sel);
	g_signal_connect(sel->search_entry, "activate", G_CALLBACK(on_model_search_activated), sel);
	g_signal_connect(sel->search_entry, "key-press-event", G_CALLBACK(on_model_search_key_press), sel);
	g_signal_connect(sel->list_box, "row-activated", G_CALLBACK(on_model_row_activated), sel);
	g_signal_connect(sel->list_box, "key-press-event", G_CALLBACK(on_model_list_box_key_press), sel);
	g_signal_connect(sel->button, "destroy", G_CALLBACK(on_model_selector_destroy), sel);

	return sel;
}

static void update_check_result_cb(GObject *session, GAsyncResult *result, gpointer user_data)
{
	/* Don't process if plugin is being cleaned up or config dialog was closed */
	if (plugin_is_cleaning_up || !config_widgets.status_icon || !GTK_IS_WIDGET(config_widgets.status_icon)) {
		DBG_STR_LOG("update_check_result_cb: skipping (cleanup in progress or dialog closed)");
		return;
	}

	GError *err = NULL;
	GBytes *bytes = soup_session_send_and_read_finish(SOUP_SESSION(session), result, &err);
	guint status = soup_message_get_status(SOUP_MESSAGE(user_data));

	DBG_FMT_LOG("update_check_result_cb: status=%u, bytes=%p, err=%p", status, bytes, err);

	if (bytes && status == 200)
	{
		gtk_image_set_from_icon_name(GTK_IMAGE(config_widgets.status_icon), "emblem-ok", GTK_ICON_SIZE_BUTTON);
		gtk_widget_set_tooltip_text(config_widgets.status_icon, "Connection successful");
		gtk_widget_show(config_widgets.status_icon);

		JsonParser *parser = json_parser_new();
		json_parser_load_from_data(parser, g_bytes_get_data(bytes, NULL), g_bytes_get_size(bytes), &err);
		if (err == NULL)
		{
			JsonNode *root = json_parser_get_root(parser);
			JsonObject *obj = json_node_get_object(root);
			const gchar *provider = gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(config_widgets.provider_combo));
			JsonArray *models_arr = NULL;

			if (g_strcmp0(provider, "Google Gemini") == 0)
			{
				if (json_object_has_member(obj, "models"))
					models_arr = json_object_get_array_member(obj, "models");
			}
			else
			{
				if (json_object_has_member(obj, "data"))
					models_arr = json_object_get_array_member(obj, "data");
			}

			if (models_arr && config_widgets.model_selector)
			{
				GList *models = NULL;
				const gchar *cur = model_selector_get_active_model(config_widgets.model_selector);
				gchar *saved_target = (cur && *cur) ? g_strdup(cur) : NULL;

				model_selector_clear(config_widgets.model_selector);

				for (guint i = 0; i < json_array_get_length(models_arr); i++)
				{
					JsonNode *model_node = json_array_get_element(models_arr, i);
					JsonObject *model_obj = json_node_get_object(model_node);
					const gchar *model_id = NULL;

					if (g_strcmp0(provider, "Google Gemini") == 0)
					{
						if (json_object_has_member(model_obj, "name"))
						{
							model_id = json_object_get_string_member(model_obj, "name");
							if (g_str_has_prefix(model_id, "models/"))
								model_id += 7;
						}
					}
					else
					{
						if (json_object_has_member(model_obj, "id"))
							model_id = json_object_get_string_member(model_obj, "id");
					}

					if (model_id && *model_id)
					{
						model_selector_add_model(config_widgets.model_selector, model_id);
						models = g_list_append(models, (gpointer)model_id);
					}
				}

				if (provider)
					save_models(provider, models);

				if (saved_target && model_selector_has_model(config_widgets.model_selector, saved_target))
					model_selector_set_active_model(config_widgets.model_selector, saved_target);
				else if (models)
					model_selector_set_active_model(config_widgets.model_selector, (const gchar*)models->data);

				g_free(saved_target);
				model_selector_update_height(config_widgets.model_selector);

				g_list_free(models);
			}
		}
		else
		{
			DBG_FMT_LOG("Failed to parse models JSON: %s", err->message);
			gtk_image_set_from_icon_name(GTK_IMAGE(config_widgets.status_icon), "process-stop", GTK_ICON_SIZE_BUTTON);
			gtk_widget_set_tooltip_text(config_widgets.status_icon, "Failed to parse JSON response");
			gtk_widget_show(config_widgets.status_icon);
		}
		g_object_unref(parser);
	}
	else
	{
		gchar *err_msg = NULL;
		if (err)
			err_msg = g_strdup_printf("Error: %s", err->message);
		else
			err_msg = g_strdup_printf("HTTP error status: %u", status);

		gtk_image_set_from_icon_name(GTK_IMAGE(config_widgets.status_icon), "process-stop", GTK_ICON_SIZE_BUTTON);
		gtk_widget_set_tooltip_text(config_widgets.status_icon, err_msg);
		gtk_widget_show(config_widgets.status_icon);
		g_free(err_msg);
	}

	g_clear_error(&err);
	if (bytes)
		g_bytes_unref(bytes);
	g_object_unref(user_data);
}

static void on_check_button_clicked(GtkButton *button, gpointer user_data)
{
	(void)button;
	(void)user_data;
	const gchar *provider = gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(config_widgets.provider_combo));
	const gchar *key = gtk_entry_get_text(GTK_ENTRY(config_widgets.api_key_entry));
	const gchar *host = gtk_entry_get_text(GTK_ENTRY(config_widgets.openai_compatible_host_entry));
	SoupMessage *msg;
	gchar *url = NULL;

	if (!provider)
		return;

	if (g_strcmp0(provider, "Google Gemini") == 0)
	{
		url = g_strdup_printf("https://generativelanguage.googleapis.com/v1beta/models?key=%s", key ? key : "");
	}
	else if (g_strcmp0(provider, "OpenAI") == 0)
	{
		url = g_strdup("https://api.openai.com/v1/models");
	}
	else if (g_strcmp0(provider, "Claude") == 0)
	{
		url = g_strdup("https://api.anthropic.com/v1/models");
	}
	else if (g_strcmp0(provider, "Kimi") == 0)
	{
		url = g_strdup("https://api.moonshot.cn/v1/models");
	}
	else if (g_strcmp0(provider, "OpenAI-compatible") == 0)
	{
		const gchar *h = (host && *host) ? host : "localhost:11434";
		if (g_str_has_prefix(h, "http://") || g_str_has_prefix(h, "https://"))
			url = g_strdup_printf("%s/v1/models", h);
		else
			url = g_strdup_printf("http://%s/v1/models", h);
	}

	if (url)
	{
		DBG_FMT_LOG("checking models from URL: %s", url);
		msg = soup_message_new("GET", url);
		if (g_strcmp0(provider, "OpenAI") == 0 || g_strcmp0(provider, "OpenAI-compatible") == 0 || g_strcmp0(provider, "Kimi") == 0)
		{
			gchar *auth_header = g_strdup_printf("Bearer %s", key ? key : "");
			soup_message_headers_append(soup_message_get_request_headers(msg), "Authorization", auth_header);
			g_free(auth_header);
		}
		else if (g_strcmp0(provider, "Claude") == 0)
		{
			soup_message_headers_append(soup_message_get_request_headers(msg), "x-api-key", key ? key : "");
			soup_message_headers_append(soup_message_get_request_headers(msg), "anthropic-version", "2023-06-01");
		}

		soup_session_send_and_read_async(soup_session, msg, G_PRIORITY_DEFAULT, NULL, update_check_result_cb, msg);
		g_free(url);
	}
}

static void on_provider_changed(GtkComboBox *widget, gpointer user_data)
{
	(void)user_data;
	const gchar *provider = gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(widget));
	if (!provider)
		return;

	gtk_widget_set_sensitive(config_widgets.openai_compatible_host_entry, g_strcmp0(provider, "OpenAI-compatible") == 0);
	gtk_widget_hide(config_widgets.status_icon);

	/* 1. If switching from an existing provider, save whatever key was in entry into dialog_api_keys */
	if (config_widgets.current_provider && config_widgets.api_key_entry &&
	    g_strcmp0(config_widgets.current_provider, provider) != 0)
	{
		const gchar *cur_key = gtk_entry_get_text(GTK_ENTRY(config_widgets.api_key_entry));
		if (config_widgets.dialog_api_keys)
		{
			g_hash_table_insert(config_widgets.dialog_api_keys,
			                    g_strdup(config_widgets.current_provider),
			                    g_strdup(cur_key ? cur_key : ""));
		}
	}

	/* 2. Update current_provider */
	g_free(config_widgets.current_provider);
	config_widgets.current_provider = g_strdup(provider);

	/* 3. Restore the key for the newly selected provider */
	if (config_widgets.api_key_entry)
	{
		const gchar *cached_key = config_widgets.dialog_api_keys ?
			g_hash_table_lookup(config_widgets.dialog_api_keys, provider) : NULL;
		if (cached_key)
		{
			gtk_entry_set_text(GTK_ENTRY(config_widgets.api_key_entry), cached_key);
		}
		else
		{
			gchar *saved_key = get_provider_api_key(provider);
			gtk_entry_set_text(GTK_ENTRY(config_widgets.api_key_entry), saved_key ? saved_key : "");
			if (config_widgets.dialog_api_keys && saved_key)
			{
				g_hash_table_insert(config_widgets.dialog_api_keys,
				                    g_strdup(provider),
				                    g_strdup(saved_key));
			}
			g_free(saved_key);
		}
	}

	GKeyFile *config = g_key_file_new();
	if (config_file)
		g_key_file_load_from_file(config, config_file, G_KEY_FILE_NONE, NULL);
	gchar *key_name = g_strdup_printf("models_%s", provider);
	gchar *models_str = g_key_file_get_string(config, "general", key_name, NULL);
	g_free(key_name);

	/* Check for per-provider saved model */
	gchar *sel_key = g_strdup_printf("selected_model_%s", provider);
	gchar *prov_saved_model = g_key_file_get_string(config, "general", sel_key, NULL);
	g_free(sel_key);

	/* If no per-provider saved model, but provider is the currently active ai_provider, use selected_model */
	if ((!prov_saved_model || !*prov_saved_model) && g_strcmp0(provider, ai_provider) == 0 && selected_model && *selected_model)
	{
		g_free(prov_saved_model);
		prov_saved_model = g_strdup(selected_model);
	}
	DBG_FMT_LOG("on_provider_changed: provider=%s, config_file=%s, models_str=%s, prov_saved_model=%s",
				provider, config_file ? config_file : "(null)",
				models_str ? models_str : "(null)",
				prov_saved_model ? prov_saved_model : "(null)");
	g_key_file_free(config);

	/* Provide default models if none saved yet or empty */
	if (!models_str || !*models_str)
	{
		g_free(models_str);
		models_str = NULL;
		if (g_strcmp0(provider, "Google Gemini") == 0)
			models_str = g_strdup("gemini-2.0-flash,gemini-1.5-pro,gemini-1.5-flash");
		else if (g_strcmp0(provider, "OpenAI") == 0)
			models_str = g_strdup("gpt-4o,gpt-4o-mini,o1,o3-mini,gpt-4-turbo");
		else if (g_strcmp0(provider, "Claude") == 0)
			models_str = g_strdup("claude-3-7-sonnet-20250219,claude-3-5-sonnet-20241022,claude-3-5-haiku-20241022");
		else if (g_strcmp0(provider, "Kimi") == 0)
			models_str = g_strdup("moonshot-v1-8k,moonshot-v1-32k,moonshot-v1-128k,kimi-latest");
		else if (g_strcmp0(provider, "OpenAI-compatible") == 0)
			models_str = g_strdup("llama3.2,mistral,deepseek-r1");
	}

	if (config_widgets.model_selector)
	{
		model_selector_clear(config_widgets.model_selector);
		if (models_str)
		{
			gchar **models = g_strsplit(models_str, ",", -1);
			for (int i = 0; models[i]; i++)
			{
				if (g_strcmp0(models[i], "") != 0)
					model_selector_add_model(config_widgets.model_selector, models[i]);
			}
			g_strfreev(models);
		}

		if (prov_saved_model && *prov_saved_model)
		{
			if (!model_selector_has_model(config_widgets.model_selector, prov_saved_model))
				model_selector_add_model(config_widgets.model_selector, prov_saved_model);
			model_selector_set_active_model(config_widgets.model_selector, prov_saved_model);
		}
		else if (config_widgets.model_selector->all_models)
		{
			model_selector_set_active_model(config_widgets.model_selector, (const gchar*)config_widgets.model_selector->all_models->data);
		}

		model_selector_update_height(config_widgets.model_selector);
		const gchar *cur_sel = model_selector_get_active_model(config_widgets.model_selector);
		update_active_model_id(provider, cur_sel);
	}
	g_free(prov_saved_model);
	g_free(models_str);
	g_free((gpointer)provider);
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

	if (response_id != GTK_RESPONSE_APPLY && response_id != GTK_RESPONSE_OK)
		return;

	if (!config_file)
		return;

	GKeyFile *config = g_key_file_new();
	g_key_file_load_from_file(config, config_file, G_KEY_FILE_NONE, NULL);

	const gchar *provider = gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(config_widgets.provider_combo));
	const gchar *key = gtk_entry_get_text(GTK_ENTRY(config_widgets.api_key_entry));
	const gchar *host = gtk_entry_get_text(GTK_ENTRY(config_widgets.openai_compatible_host_entry));
	const gchar *model = config_widgets.model_selector ?
		model_selector_get_active_model(config_widgets.model_selector) : "";
	const gint timeout = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(config_widgets.timeout_spin));
	const gboolean new_show_in_editor = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(config_widgets.show_in_editor_check));

	if (model_dropdown_max_items < 8)
		model_dropdown_max_items = 8;

	/* Get theme selection */
	gint theme_index = gtk_combo_box_get_active(GTK_COMBO_BOX(config_widgets.theme_combo));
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

	/* Save active entry key into dialog_api_keys */
	if (provider && *provider && config_widgets.dialog_api_keys)
	{
		g_hash_table_insert(config_widgets.dialog_api_keys,
		                    g_strdup(provider),
		                    g_strdup(key ? key : ""));
	}

	g_key_file_set_string(config, "general", "ai_provider", provider ? provider : "");
	g_key_file_remove_key(config, "general", "api_key", NULL);

	if (provider && *provider)
	{
		gchar *prov_key_name = g_strdup_printf("api_key_%s", provider);
		g_key_file_set_string(config, "general", prov_key_name, key ? key : "");
		g_free(prov_key_name);
	}

	if (config_widgets.dialog_api_keys)
	{
		GHashTableIter iter;
		gpointer k_ptr, v_ptr;
		g_hash_table_iter_init(&iter, config_widgets.dialog_api_keys);
		while (g_hash_table_iter_next(&iter, &k_ptr, &v_ptr))
		{
			const gchar *p = (const gchar *)k_ptr;
			const gchar *v = (const gchar *)v_ptr;
			if (p && *p)
			{
				gchar *prov_key_name = g_strdup_printf("api_key_%s", p);
				g_key_file_set_string(config, "general", prov_key_name, v ? v : "");
				g_free(prov_key_name);
			}
		}
	}
	g_key_file_set_string(config, "general", "openai_compatible_host", host ? host : "");
	g_key_file_set_integer(config, "general", "socket_timeout", timeout);
	g_key_file_set_integer(config, "general", "model_dropdown_max_items", model_dropdown_max_items);
	g_key_file_set_boolean(config, "general", "show_in_editor", new_show_in_editor);
	g_key_file_set_string(config, "general", "css_theme", new_theme);

	/* Save custom theme file path if set */
	const gchar *custom_file = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(config_widgets.custom_theme_chooser));
	if (custom_file && *custom_file) {
		g_key_file_set_string(config, "general", "custom_theme_file", custom_file);
	} else if (custom_theme_file) {
		/* Keep existing custom theme file */
		g_key_file_set_string(config, "general", "custom_theme_file", custom_theme_file);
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

	if (provider && *provider && config_widgets.model_selector && config_widgets.model_selector->all_models)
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

	/* Update custom_theme_file if changed */
	if (custom_file && *custom_file) {
		g_free(custom_theme_file);
		custom_theme_file = g_strdup(custom_file);
	}

	g_free(ai_provider);
	g_free(api_key);
	g_free(openai_compatible_host);
	g_free(selected_model);
	g_free(css_theme);

	ai_provider = g_strdup(provider ? provider : "");
	api_key = g_strdup(key ? key : "");
	openai_compatible_host = g_strdup(host ? host : "");
	selected_model = (model && *model) ? g_strdup(model) : g_strdup("");
	css_theme = g_strdup(new_theme);
	update_active_model_id(ai_provider, selected_model);
	socket_timeout = timeout;
	if (soup_session)
		soup_session_set_timeout(soup_session, socket_timeout);

	update_theme_menu_state();
	reload_chat_display();

	if (show_in_editor != new_show_in_editor)
	{
		show_in_editor = new_show_in_editor;
		reparent_chat_panel();
	}
	g_free((gpointer)provider);
}

void save_config(void)
{
	if (!config_file) {
		g_warning("Cannot save config: config_file is NULL");
		return;
	}

	GKeyFile *config = g_key_file_new();
	g_key_file_load_from_file(config, config_file, G_KEY_FILE_NONE, NULL);

	if (ai_provider)
		g_key_file_set_string(config, "general", "ai_provider", ai_provider);
	if (api_key)
	{
		if (ai_provider && *ai_provider)
		{
			gchar *prov_key_name = g_strdup_printf("api_key_%s", ai_provider);
			g_key_file_set_string(config, "general", prov_key_name, api_key);
			g_free(prov_key_name);
		}
	}
	/* Remove obsolete legacy api_key entry if present */
	g_key_file_remove_key(config, "general", "api_key", NULL);
	if (openai_compatible_host)
		g_key_file_set_string(config, "general", "openai_compatible_host", openai_compatible_host);
	if (selected_model)
	{
		g_key_file_set_string(config, "general", "selected_model", selected_model);
		if (ai_provider && *ai_provider)
		{
			gchar *sel_key = g_strdup_printf("selected_model_%s", ai_provider);
			g_key_file_set_string(config, "general", sel_key, selected_model);
			g_free(sel_key);
		}
		update_active_model_id(ai_provider, selected_model);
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
	g_key_file_set_integer(config, "general", "socket_timeout", socket_timeout);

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

	g_free(ai_provider);
	ai_provider = g_key_file_get_string(config, "general", "ai_provider", NULL);
	if (ai_provider == NULL) ai_provider = g_strdup("Google Gemini");

	g_free(api_key);
	api_key = NULL;
	if (ai_provider && *ai_provider)
	{
		gchar *prov_key_name = g_strdup_printf("api_key_%s", ai_provider);
		api_key = g_key_file_get_string(config, "general", prov_key_name, NULL);
		g_free(prov_key_name);
	}
	if (api_key == NULL)
		api_key = g_strdup("");

	g_free(openai_compatible_host);
	openai_compatible_host = g_key_file_get_string(config, "general", "openai_compatible_host", NULL);
	if (openai_compatible_host == NULL) openai_compatible_host = g_strdup("");

	g_free(selected_model);
	selected_model = g_key_file_get_string(config, "general", "selected_model", NULL);
	if ((!selected_model || !*selected_model) && ai_provider && *ai_provider)
	{
		g_free(selected_model);
		gchar *sel_key = g_strdup_printf("selected_model_%s", ai_provider);
		selected_model = g_key_file_get_string(config, "general", sel_key, NULL);
		g_free(sel_key);
	}
	if (selected_model == NULL) selected_model = g_strdup("");
	update_active_model_id(ai_provider, selected_model);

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

	model_dropdown_max_items = g_key_file_get_integer(config, "general", "model_dropdown_max_items", &error);
	if (error) {
		model_dropdown_max_items = 25;
		g_error_free(error);
		error = NULL;
	}
	if (model_dropdown_max_items < 8)
		model_dropdown_max_items = 8;

	show_in_editor = g_key_file_get_boolean(config, "general", "show_in_editor", &error);
	if (error) {
		show_in_editor = FALSE;
		g_error_free(error);
	}

	g_key_file_free(config);
}

void free_configuration(void)
{
	g_free(config_file);
	g_free(ai_provider);
	g_free(api_key);
	g_free(openai_compatible_host);
	g_free(selected_model);
	g_free(css_theme);
	g_free(custom_theme_file);
	g_free(last_system_theme);

	config_file = NULL;
	ai_provider = NULL;
	api_key = NULL;
	openai_compatible_host = NULL;
	selected_model = NULL;
	css_theme = NULL;
	custom_theme_file = NULL;
	last_system_theme = NULL;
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
	g_free(config_widgets.current_provider);
	config_widgets.current_provider = NULL;
	if (config_widgets.dialog_api_keys)
	{
		g_hash_table_destroy(config_widgets.dialog_api_keys);
		config_widgets.dialog_api_keys = NULL;
	}
	memset(&config_widgets, 0, sizeof(config_widgets));
}

GtkWidget *plugin_configure(GtkDialog *dialog)
{
	if (config_file == NULL && geany_data && geany_data->app && geany_data->app->configdir)
	{
		init_configuration();
	}

	config_widgets.current_provider = NULL;
	config_widgets.dialog_api_keys = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);

	/* Pre-load existing per-provider api keys from config file */
	if (config_file)
	{
		GKeyFile *cfg = g_key_file_new();
		if (g_key_file_load_from_file(cfg, config_file, G_KEY_FILE_NONE, NULL))
		{
			gsize num_keys = 0;
			gchar **keys = g_key_file_get_keys(cfg, "general", &num_keys, NULL);
			if (keys)
			{
				for (gsize i = 0; i < num_keys; i++)
				{
					if (g_str_has_prefix(keys[i], "api_key_"))
					{
						const gchar *p = keys[i] + strlen("api_key_");
						gchar *val = g_key_file_get_string(cfg, "general", keys[i], NULL);
						if (val)
						{
							g_hash_table_insert(config_widgets.dialog_api_keys, g_strdup(p), val);
						}
					}
				}
				g_strfreev(keys);
			}
		}
		g_key_file_free(cfg);
	}

	if (ai_provider && *ai_provider && !g_hash_table_contains(config_widgets.dialog_api_keys, ai_provider))
	{
		g_hash_table_insert(config_widgets.dialog_api_keys, g_strdup(ai_provider), g_strdup(api_key ? api_key : ""));
	}

	GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
	GtkWidget *provider_label = gtk_label_new("AI Model Provider:");
	config_widgets.provider_combo = gtk_combo_box_text_new();
	GtkWidget *api_key_label = gtk_label_new("API Key:");
	config_widgets.api_key_entry = gtk_entry_new();
	config_widgets.openai_compatible_host_entry = gtk_entry_new();
	GtkWidget *hbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	config_widgets.check_button = gtk_button_new_with_label("Check");
	config_widgets.status_icon = gtk_image_new();

	GtkWidget *model_label = gtk_label_new("Model:");
	config_widgets.model_selector = model_selector_new();

	GtkWidget *timeout_label = gtk_label_new("AI Response Timeout (seconds, 0 for unlimited):");
	config_widgets.timeout_spin = gtk_spin_button_new_with_range(0, 3600, 1);
	config_widgets.show_in_editor_check = gtk_check_button_new_with_label("Show in Editor Panel");

	GtkWidget *theme_label = gtk_label_new("CSS Theme:");
	config_widgets.theme_combo = gtk_combo_box_text_new();

	gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(config_widgets.provider_combo), "Google Gemini");
	gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(config_widgets.provider_combo), "OpenAI");
	gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(config_widgets.provider_combo), "Claude");
	gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(config_widgets.provider_combo), "Kimi");
	gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(config_widgets.provider_combo), "OpenAI-compatible");

	g_signal_connect(config_widgets.provider_combo, "changed", G_CALLBACK(on_provider_changed), NULL);

	if (g_strcmp0(ai_provider, "OpenAI") == 0)
		gtk_combo_box_set_active(GTK_COMBO_BOX(config_widgets.provider_combo), 1);
	else if (g_strcmp0(ai_provider, "Claude") == 0)
		gtk_combo_box_set_active(GTK_COMBO_BOX(config_widgets.provider_combo), 2);
	else if (g_strcmp0(ai_provider, "Kimi") == 0)
		gtk_combo_box_set_active(GTK_COMBO_BOX(config_widgets.provider_combo), 3);
	else if (g_strcmp0(ai_provider, "OpenAI-compatible") == 0)
		gtk_combo_box_set_active(GTK_COMBO_BOX(config_widgets.provider_combo), 4);
	else
		gtk_combo_box_set_active(GTK_COMBO_BOX(config_widgets.provider_combo), 0);

	/* Explicitly populate the models and api key for the active provider */
	on_provider_changed(GTK_COMBO_BOX(config_widgets.provider_combo), NULL);

	gtk_entry_set_text(GTK_ENTRY(config_widgets.openai_compatible_host_entry), openai_compatible_host ? openai_compatible_host : "");
	gtk_spin_button_set_value(GTK_SPIN_BUTTON(config_widgets.timeout_spin), socket_timeout);
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(config_widgets.show_in_editor_check), show_in_editor);

	/* Populate theme combo */
	gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(config_widgets.theme_combo), "Default (Pico.css auto)");
	gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(config_widgets.theme_combo), "Light");
	gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(config_widgets.theme_combo), "Dark");
	gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(config_widgets.theme_combo), "Custom");

	if (g_strcmp0(css_theme, "theme-light") == 0)
		gtk_combo_box_set_active(GTK_COMBO_BOX(config_widgets.theme_combo), 1);
	else if (g_strcmp0(css_theme, "theme-dark") == 0)
		gtk_combo_box_set_active(GTK_COMBO_BOX(config_widgets.theme_combo), 2);
	else if (g_strcmp0(css_theme, "theme-custom") == 0)
		gtk_combo_box_set_active(GTK_COMBO_BOX(config_widgets.theme_combo), 3);
	else
		gtk_combo_box_set_active(GTK_COMBO_BOX(config_widgets.theme_combo), 0);

	/* Custom theme file chooser */
	GtkWidget *custom_theme_label = gtk_label_new("Custom theme file (CSS):");
	config_widgets.custom_theme_chooser = gtk_file_chooser_button_new(
		"Select Custom Theme CSS File",
		GTK_FILE_CHOOSER_ACTION_OPEN);

	/* Add CSS file filter */
	GtkFileFilter *css_filter = gtk_file_filter_new();
	gtk_file_filter_set_name(css_filter, "CSS Files (*.css)");
	gtk_file_filter_add_pattern(css_filter, "*.css");
	gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(config_widgets.custom_theme_chooser), css_filter);

	GtkFileFilter *all_filter = gtk_file_filter_new();
	gtk_file_filter_set_name(all_filter, "All Files");
	gtk_file_filter_add_pattern(all_filter, "*");
	gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(config_widgets.custom_theme_chooser), all_filter);

	/* Set current custom theme file if exists */
	if (custom_theme_file && *custom_theme_file) {
		gtk_file_chooser_set_filename(GTK_FILE_CHOOSER(config_widgets.custom_theme_chooser),
									   custom_theme_file);
	}

	gtk_box_pack_start(GTK_BOX(vbox), provider_label, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), config_widgets.provider_combo, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), config_widgets.openai_compatible_host_entry, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), api_key_label, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), config_widgets.api_key_entry, FALSE, FALSE, 0);

	gtk_box_pack_start(GTK_BOX(hbox), config_widgets.status_icon, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(hbox), config_widgets.check_button, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), hbox, FALSE, FALSE, 0);

	gtk_box_pack_start(GTK_BOX(vbox), model_label, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), model_selector_get_widget(config_widgets.model_selector), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), timeout_label, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), config_widgets.timeout_spin, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), config_widgets.show_in_editor_check, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), theme_label, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), config_widgets.theme_combo, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), custom_theme_label, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), config_widgets.custom_theme_chooser, FALSE, FALSE, 0);

	g_signal_connect(config_widgets.check_button, "clicked", G_CALLBACK(on_check_button_clicked), NULL);

	g_signal_connect(dialog, "response", G_CALLBACK(on_configure_response), NULL);
	g_signal_connect(dialog, "unmap", G_CALLBACK(on_configure_dialog_unmap), NULL);
	g_signal_connect(vbox, "destroy", G_CALLBACK(on_configure_vbox_destroy), NULL);

	gtk_widget_show_all(vbox);

	return vbox;
}
