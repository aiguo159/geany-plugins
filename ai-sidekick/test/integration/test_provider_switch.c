#include <geanyplugin.h>
#include <gmodule.h>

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

static const gchar *get_model_label(GtkWidget *toggle_btn)
{
	GtkWidget *lbl = find_child_by_type(toggle_btn, GTK_TYPE_LABEL);
	return lbl ? gtk_label_get_text(GTK_LABEL(lbl)) : "";
}

static GtkWidget *find_api_key_entry(GtkWidget *widget)
{
	if (GTK_IS_CONTAINER(widget))
	{
		GList *children = gtk_container_get_children(GTK_CONTAINER(widget));
		GtkWidget *prev = NULL;
		for (GList *l = children; l != NULL; l = l->next)
		{
			GtkWidget *child = GTK_WIDGET(l->data);
			if (GTK_IS_ENTRY(child) && prev && GTK_IS_LABEL(prev))
			{
				const gchar *txt = gtk_label_get_text(GTK_LABEL(prev));
				if (txt && strstr(txt, "API Key"))
				{
					g_list_free(children);
					return child;
				}
			}
			GtkWidget *found = find_api_key_entry(child);
			if (found)
			{
				g_list_free(children);
				return found;
			}
			prev = child;
		}
		g_list_free(children);
	}
	return NULL;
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

	PluginConfigureFunc configure_func = NULL;
	g_module_symbol(mod, "plugin_configure", (gpointer*)&configure_func);
	g_assert(configure_func != NULL);

	typedef gchar *(*GetProviderApiKeyFunc)(const gchar *provider);
	typedef void (*SaveProviderApiKeyFunc)(const gchar *provider, const gchar *key);

	GetProviderApiKeyFunc get_api_key_func = NULL;
	SaveProviderApiKeyFunc save_api_key_func = NULL;
	g_module_symbol(mod, "get_provider_api_key", (gpointer*)&get_api_key_func);
	g_module_symbol(mod, "save_provider_api_key", (gpointer*)&save_api_key_func);
	g_assert(get_api_key_func != NULL);
	g_assert(save_api_key_func != NULL);

	GtkWidget *main_win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
	gtk_window_set_default_size(GTK_WINDOW(main_win), 1024, 768);
	gtk_widget_show_all(main_win);

	gchar *tmp_dir = g_dir_make_tmp("ai_sidekick_test_XXXXXX", NULL);
	gchar *conf_dir = g_build_filename(tmp_dir, "plugins", "ai-sidekick", NULL);
	g_mkdir_with_parents(conf_dir, 0755);
	gchar *test_conf = g_build_filename(conf_dir, "ai-sidekick.conf", NULL);
	g_free(conf_dir);

	/* Set up initial config: OpenAI with gpt-5.6-luna and API key */
	GKeyFile *kf = g_key_file_new();
	g_key_file_set_string(kf, "general", "ai_provider", "OpenAI");
	g_key_file_set_string(kf, "general", "api_key_OpenAI", "sk-openai-test-key");
	g_key_file_set_string(kf, "general", "selected_model", "gpt-5.6-luna");
	g_key_file_set_string(kf, "general", "selected_model_OpenAI", "gpt-5.6-luna");
	g_key_file_set_string(kf, "general", "models_OpenAI", "gpt-5.6-luna,gpt-4o,gpt-4o-mini");
	g_key_file_save_to_file(kf, test_conf, NULL);
	g_key_file_free(kf);

	gchar **config_file_sym = NULL;
	if (g_module_symbol(mod, "config_file", (gpointer*)&config_file_sym) && config_file_sym)
	{
		*config_file_sym = g_strdup(test_conf);
	}

	gchar **ai_provider_sym = NULL;
	if (g_module_symbol(mod, "ai_provider", (gpointer*)&ai_provider_sym) && ai_provider_sym)
	{
		*ai_provider_sym = g_strdup("OpenAI");
	}

	gchar **api_key_sym = NULL;
	if (g_module_symbol(mod, "api_key", (gpointer*)&api_key_sym) && api_key_sym)
	{
		*api_key_sym = g_strdup("sk-openai-test-key");
	}

	gchar **selected_model_sym = NULL;
	if (g_module_symbol(mod, "selected_model", (gpointer*)&selected_model_sym) && selected_model_sym)
	{
		*selected_model_sym = g_strdup("gpt-5.6-luna");
	}

	GeanyApp app = { .configdir = tmp_dir };
	GeanyMainWidgets main_widgets = {
		.window = main_win,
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

	g_print("Creating preferences dialog...\n");
	GtkWidget *dialog = gtk_dialog_new_with_buttons("Configure Plugins", GTK_WINDOW(main_win),
		GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
		"_Apply", GTK_RESPONSE_APPLY,
		"_Cancel", GTK_RESPONSE_CANCEL,
		"_OK", GTK_RESPONSE_OK, NULL);
	gtk_window_set_default_size(GTK_WINDOW(dialog), 600, 500);

	GtkWidget *content_area = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
	GtkWidget *page = configure_func(GTK_DIALOG(dialog));
	gtk_box_pack_start(GTK_BOX(content_area), page, TRUE, TRUE, 0);
	gtk_widget_show_all(dialog);

	GtkWidget *combo = find_child_by_type(page, GTK_TYPE_COMBO_BOX);
	GtkWidget *toggle_btn = find_child_by_type(page, GTK_TYPE_TOGGLE_BUTTON);
	GtkWidget *key_entry = find_api_key_entry(page);

	g_assert(combo != NULL);
	g_assert(toggle_btn != NULL);
	/* Requirement 1: In Preferences/Configure, there is no need to show the API Key */
	g_assert(key_entry == NULL);

	/* Set provider to OpenAI (index 1) */
	g_print("test_conf path: %s\n", test_conf);
	g_print("Setting provider combo to OpenAI (index 1)...\n");
	gtk_combo_box_set_active(GTK_COMBO_BOX(combo), 1);

	/* Check state: OpenAI with gpt-5.6-luna and sk-openai-test-key */
	const gchar *cur_label = get_model_label(toggle_btn);
	gchar *cur_key = get_api_key_func("OpenAI");
	g_print("Active model for OpenAI: %s\n", cur_label);
	g_print("Active API key for OpenAI: %s\n", cur_key);
	g_assert_cmpstr(cur_label, ==, "gpt-5.6-luna");
	g_assert_cmpstr(cur_key, ==, "sk-openai-test-key");
	g_free(cur_key);

	/* Step 1: Change provider combo to OpenAI-compatible (index 4) */
	g_print("Step 1: Changing provider combo to OpenAI-compatible...\n");
	gtk_combo_box_set_active(GTK_COMBO_BOX(combo), 4);

	/* Verify gpt-5.6-luna is NOT active in OpenAI-compatible */
	cur_label = get_model_label(toggle_btn);
	cur_key = get_api_key_func("OpenAI-compatible");
	g_print("Active model after changing to OpenAI-compatible: %s\n", cur_label);
	g_print("API key for OpenAI-compatible (unconfigured): '%s'\n", cur_key);
	g_assert_cmpstr(cur_label, !=, "gpt-5.6-luna");
	g_assert_cmpstr(cur_label, ==, "llama3.2");
	g_assert_cmpstr(cur_key, ==, "");
	g_free(cur_key);
	g_print("PASS: gpt-5.6-luna was NOT used as active model for OpenAI-compatible!\n");

	/* Configure key for OpenAI-compatible */
	save_api_key_func("OpenAI-compatible", "compat-key-777");

	/* Step 2: Change provider combo to Claude (index 2) */
	g_print("\nStep 2: Changing provider combo to Claude...\n");
	gtk_combo_box_set_active(GTK_COMBO_BOX(combo), 2);
	cur_label = get_model_label(toggle_btn);
	cur_key = get_api_key_func("Claude");
	g_print("Active model for Claude: %s\n", cur_label);
	g_print("API key for Claude (unconfigured): '%s'\n", cur_key);
	g_assert_cmpstr(cur_label, !=, "gpt-5.6-luna");
	g_assert_cmpstr(cur_label, ==, "claude-3-7-sonnet-20250219");
	g_assert_cmpstr(cur_key, ==, "");
	g_free(cur_key);
	g_print("PASS: Claude has its own default active model!\n");

	/* Configure key for Claude */
	save_api_key_func("Claude", "sk-ant-claude-888");

	/* Step 3: Switch back to OpenAI (index 1) */
	g_print("\nStep 3: Switching combo back to OpenAI...\n");
	gtk_combo_box_set_active(GTK_COMBO_BOX(combo), 1);
	cur_label = get_model_label(toggle_btn);
	cur_key = get_api_key_func("OpenAI");
	g_print("Active model after switching back to OpenAI: %s\n", cur_label);
	g_print("Restored API key for OpenAI: %s\n", cur_key);
	g_assert_cmpstr(cur_label, ==, "gpt-5.6-luna");
	g_assert_cmpstr(cur_key, ==, "sk-openai-test-key");
	g_free(cur_key);
	g_print("PASS: OpenAI retained gpt-5.6-luna and restored sk-openai-test-key!\n");

	/* Switch to Claude: verify sk-ant-claude-888 is restored */
	g_print("\nSwitching combo back to Claude...\n");
	gtk_combo_box_set_active(GTK_COMBO_BOX(combo), 2);
	cur_key = get_api_key_func("Claude");
	g_print("Restored API key for Claude: %s\n", cur_key);
	g_assert_cmpstr(cur_key, ==, "sk-ant-claude-888");
	g_free(cur_key);
	g_print("PASS: Claude restored key sk-ant-claude-888!\n");

	/* Step 4: Switch to OpenAI-compatible and save */
	g_print("\nStep 4: Switching to OpenAI-compatible and saving via OK...\n");
	gtk_combo_box_set_active(GTK_COMBO_BOX(combo), 4);
	cur_key = get_api_key_func("OpenAI-compatible");
	g_print("Restored API key for OpenAI-compatible: %s\n", cur_key);
	g_assert_cmpstr(cur_key, ==, "compat-key-777");
	g_free(cur_key);
	g_print("PASS: OpenAI-compatible restored key compat-key-777!\n");

	gtk_dialog_response(GTK_DIALOG(dialog), GTK_RESPONSE_OK);
	gtk_widget_destroy(dialog);

	/* Verify saved config file */
	GKeyFile *saved_kf = g_key_file_new();
	g_key_file_load_from_file(saved_kf, test_conf, G_KEY_FILE_NONE, NULL);
	gchar *saved_provider = g_key_file_get_string(saved_kf, "general", "ai_provider", NULL);
	gchar *saved_active_model = g_key_file_get_string(saved_kf, "general", "selected_model", NULL);
	gchar *saved_compat_model = g_key_file_get_string(saved_kf, "general", "selected_model_OpenAI-compatible", NULL);
	gchar *saved_openai_model = g_key_file_get_string(saved_kf, "general", "selected_model_OpenAI", NULL);
	gboolean has_legacy_api_key = g_key_file_has_key(saved_kf, "general", "api_key", NULL);
	gchar *saved_compat_key = g_key_file_get_string(saved_kf, "general", "api_key_OpenAI-compatible", NULL);
	gchar *saved_openai_key = g_key_file_get_string(saved_kf, "general", "api_key_OpenAI", NULL);
	gchar *saved_claude_key = g_key_file_get_string(saved_kf, "general", "api_key_Claude", NULL);

	g_print("Saved provider: %s\n", saved_provider);
	g_print("Saved active model: %s\n", saved_active_model);
	g_print("Saved OpenAI-compatible model: %s\n", saved_compat_model);
	g_print("Saved OpenAI model: %s\n", saved_openai_model);
	g_print("Has legacy 'api_key' in saved config: %s\n", has_legacy_api_key ? "yes" : "no");
	g_print("Saved OpenAI-compatible API key: %s\n", saved_compat_key);
	g_print("Saved OpenAI API key: %s\n", saved_openai_key);
	g_print("Saved Claude API key: %s\n", saved_claude_key);

	g_assert_cmpstr(saved_provider, ==, "OpenAI-compatible");
	g_assert_cmpstr(saved_active_model, ==, "llama3.2");
	g_assert_cmpstr(saved_compat_model, ==, "llama3.2");
	g_assert_cmpstr(saved_openai_model, ==, "gpt-5.6-luna");
	g_assert_false(has_legacy_api_key);
	g_assert_cmpstr(saved_compat_key, ==, "compat-key-777");
	g_assert_cmpstr(saved_openai_key, ==, "sk-openai-test-key");
	g_assert_cmpstr(saved_claude_key, ==, "sk-ant-claude-888");

	g_key_file_free(saved_kf);

	/* Step 5: Re-open preferences dialog */
	g_print("\nStep 5: Re-opening preferences dialog...\n");
	dialog = gtk_dialog_new_with_buttons("Configure Plugins", GTK_WINDOW(main_win),
		GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
		"_Apply", GTK_RESPONSE_APPLY,
		"_Cancel", GTK_RESPONSE_CANCEL,
		"_OK", GTK_RESPONSE_OK, NULL);
	content_area = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
	page = configure_func(GTK_DIALOG(dialog));
	gtk_box_pack_start(GTK_BOX(content_area), page, TRUE, TRUE, 0);
	gtk_widget_show_all(dialog);

	combo = find_child_by_type(page, GTK_TYPE_COMBO_BOX);
	toggle_btn = find_child_by_type(page, GTK_TYPE_TOGGLE_BUTTON);
	key_entry = find_api_key_entry(page);
	g_assert(key_entry == NULL);

	cur_label = get_model_label(toggle_btn);
	cur_key = get_api_key_func("OpenAI-compatible");
	g_print("Initial active model on re-open: %s\n", cur_label);
	g_print("Initial active API key on re-open: %s\n", cur_key);
	g_assert_cmpstr(cur_label, ==, "llama3.2");
	g_assert_cmpstr(cur_key, ==, "compat-key-777");
	g_free(cur_key);

	/* Switch to OpenAI: verify gpt-5.6-luna and sk-openai-test-key are restored */
	gtk_combo_box_set_active(GTK_COMBO_BOX(combo), 1);
	cur_label = get_model_label(toggle_btn);
	cur_key = get_api_key_func("OpenAI");
	g_print("Active model after switching to OpenAI: %s\n", cur_label);
	g_print("Active API key after switching to OpenAI: %s\n", cur_key);
	g_assert_cmpstr(cur_label, ==, "gpt-5.6-luna");
	g_assert_cmpstr(cur_key, ==, "sk-openai-test-key");
	g_free(cur_key);

	/* Switch to Claude: verify sk-ant-claude-888 is restored */
	gtk_combo_box_set_active(GTK_COMBO_BOX(combo), 2);
	cur_key = get_api_key_func("Claude");
	g_print("Active API key after switching to Claude: %s\n", cur_key);
	g_assert_cmpstr(cur_key, ==, "sk-ant-claude-888");
	g_free(cur_key);

	/* Switch back to OpenAI-compatible: verify llama3.2 and compat-key-777 are restored */
	gtk_combo_box_set_active(GTK_COMBO_BOX(combo), 4);
	cur_label = get_model_label(toggle_btn);
	cur_key = get_api_key_func("OpenAI-compatible");
	g_print("Active model after switching back to OpenAI-compatible: %s\n", cur_label);
	g_print("Active API key after switching back to OpenAI-compatible: %s\n", cur_key);
	g_assert_cmpstr(cur_label, ==, "llama3.2");
	g_assert_cmpstr(cur_key, ==, "compat-key-777");
	g_free(cur_key);

	gtk_dialog_response(GTK_DIALOG(dialog), GTK_RESPONSE_CANCEL);
	gtk_widget_destroy(dialog);
	gtk_widget_destroy(main_win);

	g_print("\n=== ALL PROVIDER SWITCHING TESTS PASSED PERFECTLY! ===\n");
	return 0;
}
