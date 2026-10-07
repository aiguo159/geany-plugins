#include <gtk/gtk.h>
#include <geanyplugin.h>
#include <gmodule.h>
#include <glib.h>
#include <glib/gstdio.h>

typedef GtkWidget *(*PluginConfigureFunc)(GtkDialog *dialog);

static GtkWidget *find_child_by_type(GtkWidget *widget, GType type)
{
	if (g_type_is_a(G_OBJECT_TYPE(widget), type))
		return widget;
	if (GTK_IS_CONTAINER(widget))
	{
		GList *children = gtk_container_get_children(GTK_CONTAINER(widget));
		for (GList *l = children; l != NULL; l = l->next)
		{
			GtkWidget *found = find_child_by_type(GTK_WIDGET(l->data), type);
			if (found)
			{
				g_list_free(children);
				return found;
			}
		}
		g_list_free(children);
	}
	return NULL;
}

static void send_widget_click(GtkWidget *w, gdouble x, gdouble y)
{
	GdkEvent *event = gdk_event_new(GDK_BUTTON_PRESS);
	event->button.window = g_object_ref(gtk_widget_get_window(w));
	event->button.send_event = FALSE;
	event->button.time = GDK_CURRENT_TIME;
	event->button.x = x;
	event->button.y = y;
	event->button.axes = NULL;
	event->button.state = 0;
	event->button.button = 1;
	event->button.device = gdk_seat_get_pointer(gdk_display_get_default_seat(gdk_display_get_default()));
	event->button.x_root = 100;
	event->button.y_root = 100;

	gtk_main_do_event(event);
	gdk_event_free(event);

	while (gtk_events_pending()) gtk_main_iteration();

	event = gdk_event_new(GDK_BUTTON_RELEASE);
	event->button.window = g_object_ref(gtk_widget_get_window(w));
	event->button.send_event = FALSE;
	event->button.time = GDK_CURRENT_TIME;
	event->button.x = x;
	event->button.y = y;
	event->button.axes = NULL;
	event->button.state = 0;
	event->button.button = 1;
	event->button.device = gdk_seat_get_pointer(gdk_display_get_default_seat(gdk_display_get_default()));
	event->button.x_root = 100;
	event->button.y_root = 100;

	gtk_main_do_event(event);
	gdk_event_free(event);

	while (gtk_events_pending()) gtk_main_iteration();
}

static gboolean find_widget_by_text(GtkWidget *widget, const gchar *text)
{
	if (GTK_IS_LABEL(widget))
	{
		const gchar *lbl = gtk_label_get_text(GTK_LABEL(widget));
		if (lbl && strstr(lbl, text))
			return TRUE;
	}
	if (GTK_IS_CONTAINER(widget))
	{
		GList *children = gtk_container_get_children(GTK_CONTAINER(widget));
		for (GList *l = children; l != NULL; l = l->next)
		{
			if (find_widget_by_text(GTK_WIDGET(l->data), text))
			{
				g_list_free(children);
				return TRUE;
			}
		}
		g_list_free(children);
	}
	return FALSE;
}

static void print_widget_tree(GtkWidget *w, int depth)
{
	for (int i = 0; i < depth; i++) g_print("  ");
	g_print("- %s (%p)\n", G_OBJECT_TYPE_NAME(w), w);
	if (GTK_IS_CONTAINER(w))
	{
		GList *ch = gtk_container_get_children(GTK_CONTAINER(w));
		for (GList *l = ch; l != NULL; l = l->next)
			print_widget_tree(GTK_WIDGET(l->data), depth + 1);
		g_list_free(ch);
	}
}

int main(int argc, char *argv[])
{
	gtk_init(&argc, &argv);

	const char *paths[] = {
		g_getenv("AI_SIDEKICK_SO"),
		"/home/afei/osx/geany-ex/bld-geany-plugins/ai-sidekick/src/.libs/ai_sidekick.so",
		"/opt/lib/geany/ai_sidekick.so",
		"../src/.libs/ai_sidekick.so",
		"src/.libs/ai_sidekick.so",
		NULL
	};
	GModule *mod = NULL;
	for (int i = 0; i < (int)(sizeof(paths) / sizeof(paths[0])); i++)
	{
		if (!paths[i] || !*paths[i])
			continue;
		mod = g_module_open(paths[i], G_MODULE_BIND_LAZY);
		if (mod)
			break;
	}
	if (!mod)
	{
		g_printerr("Failed to open module ai_sidekick.so: %s\n", g_module_error());
		return 1;
	}

	PluginConfigureFunc configure_func = NULL;
	g_module_symbol(mod, "plugin_configure", (gpointer*)&configure_func);
	g_assert(configure_func != NULL);

	/* Setup simulated Geany environment */
	gchar *temp_dir = g_dir_make_tmp("ai_sidekick_test_XXXXXX", NULL);
	gchar *conf_dir = g_build_filename(temp_dir, "plugins", "ai-sidekick", NULL);
	g_mkdir_with_parents(conf_dir, 0755);

	gchar *test_conf = g_build_filename(conf_dir, "ai-sidekick.conf", NULL);
	const gchar *initial_conf =
		"[general]\n"
		"ai_provider=OpenAI\n"
		"model_dropdown_max_items=35\n"
		"selected_model=gpt-4o\n"
		"selected_model_OpenAI=gpt-4o\n";
	g_file_set_contents(test_conf, initial_conf, -1, NULL);

	GeanyApp *app = g_new0(GeanyApp, 1);
	app->configdir = temp_dir;

	GeanyMainWidgets *main_widgets = g_new0(GeanyMainWidgets, 1);
	GtkWidget *main_win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
	gtk_widget_set_size_request(main_win, 1024, 768);
	gtk_widget_show_all(main_win);
	main_widgets->window = main_win;

	GeanyData *gdata = g_new0(GeanyData, 1);
	gdata->app = app;
	gdata->main_widgets = main_widgets;

	GeanyData **p_geany_data = NULL;
	g_module_symbol(mod, "geany_data", (gpointer*)&p_geany_data);
	if (p_geany_data)
		*p_geany_data = gdata;

	g_print("=== TEST 1: Check hidden configurable and UI removal ===\n");
	GtkWidget *dialog = gtk_dialog_new_with_buttons(
		"AI Sidekick Preferences",
		GTK_WINDOW(main_win),
		GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
		"_Cancel", GTK_RESPONSE_CANCEL,
		"_Apply", GTK_RESPONSE_APPLY,
		"_OK", GTK_RESPONSE_OK,
		NULL);

	GtkWidget *content_area = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
	GtkWidget *cfg_widget = configure_func(GTK_DIALOG(dialog));
	gtk_container_add(GTK_CONTAINER(content_area), cfg_widget);
	gtk_widget_show_all(dialog);

	while (gtk_events_pending()) gtk_main_iteration();

	/* Verify "Model Dropdown Max Items" is NOT in the UI */
	gboolean has_max_items_label = find_widget_by_text(cfg_widget, "Model Dropdown Max Items");
	g_print("Has 'Model Dropdown Max Items' in UI: %d\n", has_max_items_label);
	g_assert(!has_max_items_label);
	g_print("PASS: 'Model Dropdown Max Items' input is removed from UI!\n");

	/* Verify "Show in Editor Panel" is NOT in the UI */
	gboolean has_show_in_editor = find_widget_by_text(cfg_widget, "Show in Editor Panel");
	g_print("Has 'Show in Editor Panel' in UI: %d\n", has_show_in_editor);
	g_assert(!has_show_in_editor);
	g_print("PASS: 'Show in Editor Panel' checkbox is removed from UI!\n");

	/* Verify "Fonts & Sizes" frame is present in UI */
	gboolean has_fonts_frame = find_widget_by_text(cfg_widget, "Fonts & Sizes");
	g_print("Has 'Fonts & Sizes' in UI: %d\n", has_fonts_frame);
	g_assert(has_fonts_frame);
	g_print("PASS: 'Fonts & Sizes' frame is present in UI!\n");

	/* Verify "Default model:" label is present in UI */
	gboolean has_default_model_label = find_widget_by_text(cfg_widget, "Default model:");
	g_print("Has 'Default model:' in UI: %d\n", has_default_model_label);
	g_assert(has_default_model_label);
	g_print("PASS: 'Default model:' label is present in Preferences dialog!\n");

	GtkWidget *model_btn = find_child_by_type(cfg_widget, GTK_TYPE_TOGGLE_BUTTON);
	g_assert(model_btn != NULL);
	g_print("Found ModelSelector header button: %p\n", model_btn);

	g_print("\n=== TEST 2: Open dropdown, test Close 'X' button ===\n");
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(model_btn), TRUE);
	while (gtk_events_pending()) gtk_main_iteration();
	g_assert(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(model_btn)) == TRUE);

	/* List all toplevels */
	GList *toplevels = gtk_window_list_toplevels();
	GtkWidget *popup_win = NULL;
	for (GList *l = toplevels; l != NULL; l = l->next)
	{
		g_print("Toplevel: %s (%p), type: %d, visible: %d\n",
		        G_OBJECT_TYPE_NAME(l->data), l->data,
		        gtk_window_get_window_type(GTK_WINDOW(l->data)),
		        gtk_widget_get_visible(GTK_WIDGET(l->data)));
		if (GTK_IS_WINDOW(l->data) &&
		    gtk_window_get_window_type(GTK_WINDOW(l->data)) == GTK_WINDOW_POPUP &&
		    gtk_widget_get_visible(GTK_WIDGET(l->data)))
		{
			popup_win = GTK_WIDGET(l->data);
		}
	}
	g_list_free(toplevels);
	g_assert(popup_win != NULL);
	g_print("Selected popup window: %p\n", popup_win);
	print_widget_tree(popup_win, 0);

	/* Search for refresh and close buttons inside popup_win */
	GtkWidget *search_entry = NULL;
	GtkWidget *close_x_btn = NULL;
	GtkWidget *refresh_btn = NULL;
	GList *queue = g_list_append(NULL, popup_win);
	while (queue)
	{
		GtkWidget *curr = GTK_WIDGET(queue->data);
		queue = g_list_delete_link(queue, queue);
		if (GTK_IS_ENTRY(curr))
			search_entry = curr;
		if (GTK_IS_BUTTON(curr) && !GTK_IS_TOGGLE_BUTTON(curr))
		{
			const gchar *tooltip = gtk_widget_get_tooltip_text(curr);
			if (tooltip && strstr(tooltip, "Close"))
				close_x_btn = curr;
			else if (tooltip && strstr(tooltip, "Refresh"))
				refresh_btn = curr;
		}
		if (GTK_IS_CONTAINER(curr))
		{
			GList *ch = gtk_container_get_children(GTK_CONTAINER(curr));
			for (GList *l = ch; l != NULL; l = l->next)
				queue = g_list_append(queue, l->data);
			g_list_free(ch);
		}
	}
	g_assert(search_entry != NULL);
	g_assert(close_x_btn != NULL);
	g_assert(refresh_btn != NULL);
	g_print("Found search entry (%p), Refresh button (%p) and Close 'X' button (%p)!\n",
	        search_entry, refresh_btn, close_x_btn);

	/* Verify ordering: Refresh button is before Close button */
	GtkWidget *filter_box = gtk_widget_get_parent(close_x_btn);
	g_assert(filter_box != NULL);
	g_assert(gtk_widget_get_parent(refresh_btn) == filter_box);
	GList *fb_children = gtk_container_get_children(GTK_CONTAINER(filter_box));
	gint refresh_pos = g_list_index(fb_children, refresh_btn);
	gint close_pos = g_list_index(fb_children, close_x_btn);
	g_list_free(fb_children);
	g_assert_cmpint(refresh_pos, <, close_pos);
	g_print("PASS: Refresh button is positioned in front of Close button!\n");

	/* Click Close 'X' button */
	g_print("Clicking Close 'X' button...\n");
	gtk_button_clicked(GTK_BUTTON(close_x_btn));
	while (gtk_events_pending()) gtk_main_iteration();

	g_print("Model button active after clicking 'X': %d\n",
	        gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(model_btn)));
	g_assert(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(model_btn)) == FALSE);
	g_print("PASS: Close 'X' button closed the dropdown list!\n");

	g_print("\n=== TEST 3: Open dropdown, test clicking Header button to close ===\n");
	/* Open again */
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(model_btn), TRUE);
	while (gtk_events_pending()) gtk_main_iteration();
	g_assert(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(model_btn)) == TRUE);

	/* Send a click directly to model_btn while dropdown is open */
	g_print("Simulating click on header button while open...\n");
	send_widget_click(model_btn, 20, 10);
	while (gtk_events_pending()) gtk_main_iteration();

	g_print("Model button active after clicking header: %d\n",
	        gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(model_btn)));
	g_assert(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(model_btn)) == FALSE);
	g_print("PASS: Clicking header button closed the dropdown list!\n");

	g_print("\n=== TEST 4: Click Header button again to re-open ===\n");
	gtk_button_clicked(GTK_BUTTON(model_btn));
	while (gtk_events_pending()) gtk_main_iteration();

	g_print("Model button active after clicking header again: %d\n",
	        gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(model_btn)));
	g_assert(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(model_btn)) == TRUE);
	g_print("PASS: Clicking header button reopened the dropdown list!\n");

	/* Close it with Close 'X' button */
	gtk_button_clicked(GTK_BUTTON(close_x_btn));
	while (gtk_events_pending()) gtk_main_iteration();
	g_assert(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(model_btn)) == FALSE);

	g_print("\n=== TEST 5: Save dialog and verify config persistence ===\n");
	gtk_dialog_response(GTK_DIALOG(dialog), GTK_RESPONSE_OK);
	while (gtk_events_pending()) gtk_main_iteration();

	/* Read back config */
	GKeyFile *kf = g_key_file_new();
	g_key_file_load_from_file(kf, test_conf, G_KEY_FILE_NONE, NULL);
	gint saved_max = g_key_file_get_integer(kf, "general", "model_dropdown_max_items", NULL);
	g_print("Saved model_dropdown_max_items in config: %d (expected 35)\n", saved_max);
	g_assert(saved_max == 35);
	g_key_file_free(kf);
	g_print("PASS: Configurable preserved value 35 in config file!\n");

	gtk_widget_destroy(dialog);
	gtk_widget_destroy(main_win);
	while (gtk_events_pending()) gtk_main_iteration();

	g_free(test_conf);
	g_free(conf_dir);
	g_free(temp_dir);
	g_free(app);
	g_free(main_widgets);
	g_free(gdata);
	g_module_close(mod);

	g_print("\n=== ALL IMPROVEMENT TESTS PASSED WITH 100%% SUCCESS! ===\n");
	return 0;
}
