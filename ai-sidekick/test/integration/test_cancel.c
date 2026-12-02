#include <gtk/gtk.h>
#include <gmodule.h>

typedef struct {
	gboolean debug_mode;
	const gchar *configdir;
} GeanyApp;

typedef struct {
	GtkWidget *window;
	GtkWidget *notebook;
	GtkWidget *message_window_notebook;
	GtkWidget *tools_menu;
} GeanyMainWidgets;

typedef struct {
	GeanyApp *app;
	GeanyMainWidgets *main_widgets;
} GeanyData;

typedef GtkWidget *(*PluginConfigureFunc)(GtkDialog *dialog);

static GtkWidget *g_main_win = NULL;
static GtkWidget *g_dialog = NULL;
static GtkWidget *g_btn = NULL;
static PluginConfigureFunc configure_func = NULL;

static GtkWidget *find_toggle_button(GtkWidget *widget)
{
	if (GTK_IS_TOGGLE_BUTTON(widget))
		return widget;
	if (GTK_IS_CONTAINER(widget))
	{
		GList *children = gtk_container_get_children(GTK_CONTAINER(widget));
		for (GList *l = children; l != NULL; l = l->next)
		{
			GtkWidget *found = find_toggle_button(GTK_WIDGET(l->data));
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

static gboolean test1_step1(gpointer user_data)
{
	(void)user_data;
	g_btn = find_toggle_button(g_dialog);
	g_assert(g_btn != NULL);
	g_print("Test 1 - Step 1: Opening model dropdown...\n");
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(g_btn), TRUE);
	return G_SOURCE_REMOVE;
}

static gboolean test1_step2(gpointer user_data)
{
	(void)user_data;
	g_print("Test 1 - Step 2: Closing model dropdown...\n");
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(g_btn), FALSE);
	return G_SOURCE_REMOVE;
}

static gboolean test1_step3(gpointer user_data)
{
	(void)user_data;
	g_print("Test 1 - Step 3: Clicking CANCEL on dialog...\n");
	gtk_dialog_response(GTK_DIALOG(g_dialog), GTK_RESPONSE_CANCEL);
	return G_SOURCE_REMOVE;
}

static gboolean test2_step1(gpointer user_data)
{
	(void)user_data;
	g_btn = find_toggle_button(g_dialog);
	g_assert(g_btn != NULL);
	g_print("Test 2 - Step 1: Opening model dropdown...\n");
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(g_btn), TRUE);
	return G_SOURCE_REMOVE;
}

static gboolean test2_step2(gpointer user_data)
{
	(void)user_data;
	g_print("Test 2 - Step 2: Clicking CANCEL while dropdown is STILL OPEN...\n");
	gtk_dialog_response(GTK_DIALOG(g_dialog), GTK_RESPONSE_CANCEL);
	return G_SOURCE_REMOVE;
}

static void run_dialog_test(int test_num)
{
	g_print("\n=== STARTING TEST %d ===\n", test_num);
	g_dialog = gtk_dialog_new_with_buttons("Configure Plugins", GTK_WINDOW(g_main_win),
		GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
		"_Apply", GTK_RESPONSE_APPLY,
		"_Cancel", GTK_RESPONSE_CANCEL,
		"_OK", GTK_RESPONSE_OK, NULL);
	gtk_window_set_default_size(GTK_WINDOW(g_dialog), 600, 500);

	GtkWidget *content_area = gtk_dialog_get_content_area(GTK_DIALOG(g_dialog));
	GtkWidget *page = configure_func(GTK_DIALOG(g_dialog));
	gtk_box_pack_start(GTK_BOX(content_area), page, TRUE, TRUE, 0);

	gtk_widget_show_all(g_dialog);

	if (test_num == 1)
	{
		g_timeout_add(100, test1_step1, NULL);
		g_timeout_add(250, test1_step2, NULL);
		g_timeout_add(400, test1_step3, NULL);
	}
	else if (test_num == 2)
	{
		g_timeout_add(100, test2_step1, NULL);
		g_timeout_add(250, test2_step2, NULL);
	}

	gint res = gtk_dialog_run(GTK_DIALOG(g_dialog));
	g_print("Dialog run returned: %d\n", res);
	g_assert_cmpint(res, ==, GTK_RESPONSE_CANCEL);

	g_print("Destroying dialog...\n");
	gtk_widget_destroy(g_dialog);
	g_dialog = NULL;
	g_print("=== TEST %d PASSED CLEANLY! ===\n\n", test_num);
}

int main(int argc, char *argv[])
{
	gtk_init(&argc, &argv);

	const char *paths[] = {
		g_getenv("AI_SIDEKICK_SO"),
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

	g_module_symbol(mod, "plugin_configure", (gpointer*)&configure_func);

	g_main_win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
	gtk_window_set_default_size(GTK_WINDOW(g_main_win), 1024, 768);
	gtk_widget_show_all(g_main_win);

	/* A configuration directory of the test's own, not the user's */
	gchar *tmp_config_dir = g_dir_make_tmp("ai_sidekick_cancel_XXXXXX", NULL);
	GeanyApp app = { .configdir = tmp_config_dir };
	GeanyMainWidgets main_widgets = {
		.window = g_main_win,
		.notebook = gtk_notebook_new(),
		.message_window_notebook = gtk_notebook_new(),
		.tools_menu = gtk_menu_new()
	};
	GeanyData gdata = {
		.app = &app,
		.main_widgets = &main_widgets
	};

	GeanyData **geany_data_sym = NULL;
	if (g_module_symbol(mod, "geany_data", (gpointer*)&geany_data_sym) && geany_data_sym)
	{
		*geany_data_sym = &gdata;
	}

	run_dialog_test(1);
	run_dialog_test(2);

	gtk_widget_destroy(g_main_win);
	g_print("ALL TESTS PASSED!\n");
	return 0;
}
