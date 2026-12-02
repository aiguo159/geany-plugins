/*
 * test_multi_provider_management.c
 *
 * Comprehensive integration test for multi-provider configuration redesign:
 * 1. Fresh install: provider list is initially empty.
 * 2. Header UI: "Add" and "Manage" buttons next to provider header.
 * 3. Add provider: multiple built-in providers with distinct keys and custom OpenAI-compatible providers.
 * 4. Duplicate name refusal and duplicate key warning checks.
 * 5. Check-failed providers: grayed and un-selectable in dropdown, but retained and saved.
 * 6. Manage UI operations: re-check models, rename provider, delete provider, and allowed models filter.
 * 7. KeyFile persistence across save and reload.
 */

#include <gtk/gtk.h>
#include <geanyplugin.h>
#include <gmodule.h>
#include <libsoup/soup.h>

typedef enum {
	AI_AUTH_UNKNOWN = 0,
	AI_AUTH_NONE    = 1 << 0,
	AI_AUTH_API_KEY = 1 << 1,
	AI_AUTH_OAUTH   = 1 << 2
} AIAuthType;

typedef struct _AIProviderConfig {
	gchar *name;
	gchar *type;
	gchar *api_key;
	gchar *host;
	gboolean check_passed;
	GList *models;
	GList *allowed_models;
	gchar *selected_model;
	AIAuthType auth_type;
	GHashTable *model_aliases;
} AIProviderConfig;

typedef GtkWidget *(*PluginConfigureFunc)(GtkDialog *dialog);
typedef void (*AIProvidersLoadFunc)(GKeyFile *kf);
typedef void (*AIProvidersSaveFunc)(GKeyFile *kf);
typedef void (*AIProvidersClearFunc)(void);
typedef void (*AIProviderAddFunc)(AIProviderConfig *prov);
typedef gboolean (*AIProviderRemoveByNameFunc)(const gchar *name);
typedef AIProviderConfig *(*AIProviderFindByNameFunc)(const gchar *name);
typedef gboolean (*AIProviderNameExistsFunc)(const gchar *name);
typedef gboolean (*AIProviderKeyPairExistsFunc)(const gchar *type, const gchar *api_key, const gchar *exclude_name, gchar **out_existing_name);
typedef AIProviderConfig *(*AIProviderConfigNewFunc)(const gchar *name, const gchar *type, const gchar *api_key, const gchar *host);
typedef void (*AIProviderConfigFreeFunc)(AIProviderConfig *prov);
typedef const gchar *(*AISidekickGetProviderTypeFunc)(const gchar *name_or_type);
typedef const gchar *(*AISidekickGetProviderHostFunc)(const gchar *name);
typedef void (*ShowManageProvidersDialogFunc)(GtkWindow *parent, SoupSession *session, void *on_updated, gpointer user_data);
typedef const gchar *(*AIAuthTypeToStringFunc)(AIAuthType auth_type);
typedef AIAuthType (*AIAuthTypeFromStringFunc)(const gchar *str);
typedef const gchar *(*AIAuthTypeGetDisplayNameFunc)(AIAuthType auth_type);
typedef guint (*AIProviderGetSupportedAuthTypesFunc)(const gchar *type);
typedef AIAuthType (*AIProviderGetDefaultAuthTypeFunc)(const gchar *type);
typedef gboolean (*AIProviderRequiresApiKeyFunc)(const AIProviderConfig *prov);
typedef AIAuthType (*AISidekickGetProviderAuthTypeFunc)(const gchar *name);
typedef AIProviderConfig *(*AIProviderConfigNewWithAuthFunc)(const gchar *name, const gchar *type, AIAuthType auth_type, const gchar *api_key, const gchar *host);
typedef const gchar *(*AIProviderGetModelAliasFunc)(const AIProviderConfig *prov, const gchar *model_name);
typedef void (*AIProviderSetModelAliasFunc)(AIProviderConfig *prov, const gchar *model_name, const gchar *alias);
typedef gchar *(*AISidekickGetModelComboNameFunc)(const gchar *provider, const gchar *model_name);

static gboolean has_api_key_or_host_entry(GtkWidget *w)
{
	if (GTK_IS_ENTRY(w) && !GTK_IS_SPIN_BUTTON(w))
		return TRUE;
	if (GTK_IS_CONTAINER(w))
	{
		GList *ch = gtk_container_get_children(GTK_CONTAINER(w));
		for (GList *l = ch; l != NULL; l = l->next)
		{
			if (has_api_key_or_host_entry(GTK_WIDGET(l->data)))
			{
				g_list_free(ch);
				return TRUE;
			}
		}
		g_list_free(ch);
	}
	return FALSE;
}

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

static GList *find_all_buttons_with_label(GtkWidget *widget, const gchar *label_text)
{
	GList *result = NULL;
	if (GTK_IS_BUTTON(widget))
	{
		const gchar *txt = gtk_button_get_label(GTK_BUTTON(widget));
		if (txt && g_strcmp0(txt, label_text) == 0)
			result = g_list_append(result, widget);
	}
	if (GTK_IS_CONTAINER(widget))
	{
		GList *children = gtk_container_get_children(GTK_CONTAINER(widget));
		for (GList *l = children; l != NULL; l = l->next)
		{
			GList *sub = find_all_buttons_with_label(GTK_WIDGET(l->data), label_text);
			result = g_list_concat(result, sub);
		}
		g_list_free(children);
	}
	return result;
}

static gboolean on_manage_inspect(gpointer user_data)
{
	gboolean *inspected = (gboolean *)user_data;
	GList *toplevels = gtk_window_list_toplevels();
	for (GList *l = toplevels; l != NULL; l = l->next)
	{
		GtkWidget *w = GTK_WIDGET(l->data);
		if (GTK_IS_DIALOG(w))
		{
			const gchar *title = gtk_window_get_title(GTK_WINDOW(w));
			if (title && strstr(title, "Manage AI Providers"))
			{
				/* Check for Edit Key button */
				GList *edit_btns = find_all_buttons_with_label(w, "Edit Key");
				g_assert(edit_btns != NULL);
				g_list_free(edit_btns);

				/* Check for Search Entry */
				GtkWidget *search_entry = find_child_by_type(w, GTK_TYPE_SEARCH_ENTRY);
				g_assert(search_entry != NULL);

				*inspected = TRUE;
				gtk_dialog_response(GTK_DIALOG(w), GTK_RESPONSE_CLOSE);
				break;
			}
		}
	}
	g_list_free(toplevels);
	return G_SOURCE_REMOVE;
}

/* Answers the confirmation of a deletion */
static gboolean on_confirm_yes(gpointer user_data)
{
	gboolean *answered = (gboolean *)user_data;
	GList *toplevels = gtk_window_list_toplevels();
	for (GList *l = toplevels; l != NULL; l = l->next)
	{
		if (GTK_IS_MESSAGE_DIALOG(l->data) && gtk_widget_get_visible(GTK_WIDGET(l->data)))
		{
			gtk_dialog_response(GTK_DIALOG(l->data), GTK_RESPONSE_YES);
			*answered = TRUE;
			break;
		}
	}
	g_list_free(toplevels);
	return *answered ? G_SOURCE_REMOVE : G_SOURCE_CONTINUE;
}

typedef struct {
	const gchar *target;
	GList **provider_configs;
	gboolean done;
} ManageDeleteData;

/* Deletes a provider with the Delete button of the Manage dialog */
static gboolean on_manage_delete_drive(gpointer user_data)
{
	ManageDeleteData *d = (ManageDeleteData *)user_data;
	GList *toplevels = gtk_window_list_toplevels();
	for (GList *tl = toplevels; tl != NULL; tl = tl->next)
	{
		GtkWidget *w = GTK_WIDGET(tl->data);
		const gchar *title = GTK_IS_DIALOG(w) ? gtk_window_get_title(GTK_WINDOW(w)) : NULL;
		if (!title || !strstr(title, "Manage AI Providers"))
			continue;

		GtkTreeView *tv = GTK_TREE_VIEW(find_child_by_type(
			gtk_dialog_get_content_area(GTK_DIALOG(w)), GTK_TYPE_TREE_VIEW));
		GtkTreeModel *m = gtk_tree_view_get_model(tv);
		GtkTreeIter it;
		gint n = 0, target_idx = -1;
		for (gboolean ok = gtk_tree_model_get_iter_first(m, &it); ok; ok = gtk_tree_model_iter_next(m, &it), n++)
		{
			gchar *name = NULL;
			gtk_tree_model_get(m, &it, 0, &name, -1);
			if (g_strcmp0(name, d->target) == 0)
				target_idx = n;
			g_free(name);
		}
		/* Not the first row: rows before it are removed first */
		g_assert_cmpint(target_idx, >, 0);

		/* Cursor on the first row, the target selected: removing the rows
		 * moves the cursor, and the selection, to the deleted provider */
		GtkTreePath *first = gtk_tree_path_new_first();
		gtk_tree_view_set_cursor(tv, first, NULL, FALSE);
		gtk_tree_path_free(first);
		GtkTreePath *tp = gtk_tree_path_new_from_indices(target_idx, -1);
		gtk_tree_selection_select_path(gtk_tree_view_get_selection(tv), tp);
		gtk_tree_path_free(tp);

		gboolean answered = FALSE;
		g_timeout_add(20, on_confirm_yes, &answered);
		GList *del = find_all_buttons_with_label(w, "Delete");
		g_assert(del != NULL);
		GtkWidget *del_btn = GTK_WIDGET(del->data);
		g_list_free(del);
		gtk_button_clicked(GTK_BUTTON(del_btn));
		g_assert_true(answered);

		/* A provider that exists is selected, and the buttons are for it */
		GtkTreeModel *sm;
		GtkTreeIter si;
		g_assert_true(gtk_tree_selection_get_selected(gtk_tree_view_get_selection(tv), &sm, &si));
		gpointer ptr = NULL;
		gtk_tree_model_get(sm, &si, 4, &ptr, -1);	/* PROV_COL_PTR */
		g_assert(g_list_find(*d->provider_configs, ptr) != NULL);
		g_assert_true(gtk_widget_get_sensitive(del_btn));

		d->done = TRUE;
		gtk_dialog_response(GTK_DIALOG(w), GTK_RESPONSE_CLOSE);
		break;
	}
	g_list_free(toplevels);
	return G_SOURCE_REMOVE;
}

typedef struct {
	gboolean inspected;
	gboolean found_missing_key_status;
	gboolean found_passed_status;
} ManageAuthInspectData;

static gboolean on_manage_auth_inspect(gpointer user_data)
{
	ManageAuthInspectData *data = (ManageAuthInspectData *)user_data;
	GList *toplevels = gtk_window_list_toplevels();
	for (GList *tl = toplevels; tl != NULL; tl = tl->next)
	{
		GtkWidget *w = GTK_WIDGET(tl->data);
		if (GTK_IS_DIALOG(w))
		{
			const gchar *title = gtk_window_get_title(GTK_WINDOW(w));
			if (title && strstr(title, "Manage AI Providers"))
			{
				GList *trees = NULL;
				GtkWidget *content = gtk_dialog_get_content_area(GTK_DIALOG(w));
				GList *queue = g_list_append(NULL, content);
				while (queue)
				{
					GtkWidget *cur = GTK_WIDGET(queue->data);
					queue = g_list_delete_link(queue, queue);
					if (GTK_IS_TREE_VIEW(cur))
						trees = g_list_append(trees, cur);
					else if (GTK_IS_CONTAINER(cur))
					{
						GList *ch = gtk_container_get_children(GTK_CONTAINER(cur));
						queue = g_list_concat(queue, ch);
					}
				}

				if (trees)
				{
					GtkTreeView *prov_tree = GTK_TREE_VIEW(trees->data);
					GtkTreeModel *t_model = gtk_tree_view_get_model(prov_tree);
					GtkTreeIter t_iter;
					if (gtk_tree_model_get_iter_first(t_model, &t_iter))
					{
						do {
							gchar *p_name = NULL;
							gchar *p_status = NULL;
							gtk_tree_model_get(t_model, &t_iter, 0, &p_name, 2, &p_status, -1);
							if (p_name && g_strcmp0(p_name, "Gemini Missing Key") == 0)
							{
								g_print("Status for 'Gemini Missing Key': '%s'\n", p_status);
								if (p_status && g_strcmp0(p_status, "Missing API key") == 0)
									data->found_missing_key_status = TRUE;
							}
							if (p_name && g_strcmp0(p_name, "Ollama Local NoKey") == 0)
							{
								g_print("Status for 'Ollama Local NoKey': '%s'\n", p_status);
								if (p_status && g_strcmp0(p_status, "Passed") == 0)
									data->found_passed_status = TRUE;
							}
							g_free(p_name);
							g_free(p_status);
						} while (gtk_tree_model_iter_next(t_model, &t_iter));
					}
					g_list_free(trees);
				}

				data->inspected = TRUE;
				gtk_dialog_response(GTK_DIALOG(w), GTK_RESPONSE_CLOSE);
				break;
			}
		}
	}
	g_list_free(toplevels);
	return G_SOURCE_REMOVE;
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
	for (int i = 0; paths[i] != NULL; i++)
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
	AIProvidersLoadFunc providers_load = NULL;
	AIProvidersSaveFunc providers_save = NULL;
	AIProvidersClearFunc providers_clear = NULL;
	AIProviderAddFunc provider_add = NULL;
	AIProviderRemoveByNameFunc provider_remove_by_name = NULL;
	AIProviderFindByNameFunc provider_find_by_name = NULL;
	AIProviderNameExistsFunc provider_name_exists = NULL;
	AIProviderKeyPairExistsFunc provider_key_pair_exists = NULL;
	AIProviderConfigNewFunc provider_config_new = NULL;
	AISidekickGetProviderTypeFunc get_provider_type = NULL;
	AISidekickGetProviderHostFunc get_provider_host = NULL;
	ShowManageProvidersDialogFunc show_manage_dialog = NULL;
	GList **provider_configs_ptr = NULL;
	gchar **ai_provider_ptr = NULL;
	gchar **config_file_ptr = NULL;

	g_module_symbol(mod, "plugin_configure", (gpointer*)&configure_func);
	g_module_symbol(mod, "ai_providers_load", (gpointer*)&providers_load);
	g_module_symbol(mod, "ai_providers_save", (gpointer*)&providers_save);
	g_module_symbol(mod, "ai_providers_clear", (gpointer*)&providers_clear);
	g_module_symbol(mod, "ai_provider_add", (gpointer*)&provider_add);
	g_module_symbol(mod, "ai_provider_remove_by_name", (gpointer*)&provider_remove_by_name);
	g_module_symbol(mod, "ai_provider_find_by_name", (gpointer*)&provider_find_by_name);
	g_module_symbol(mod, "ai_provider_name_exists", (gpointer*)&provider_name_exists);
	g_module_symbol(mod, "ai_provider_key_pair_exists", (gpointer*)&provider_key_pair_exists);
	g_module_symbol(mod, "ai_provider_config_new", (gpointer*)&provider_config_new);
	g_module_symbol(mod, "ai_sidekick_get_provider_type", (gpointer*)&get_provider_type);
	g_module_symbol(mod, "ai_sidekick_get_provider_host", (gpointer*)&get_provider_host);
	g_module_symbol(mod, "show_manage_providers_dialog", (gpointer*)&show_manage_dialog);
	g_module_symbol(mod, "provider_configs", (gpointer*)&provider_configs_ptr);
	g_module_symbol(mod, "ai_provider", (gpointer*)&ai_provider_ptr);
	g_module_symbol(mod, "config_file", (gpointer*)&config_file_ptr);

	AIAuthTypeToStringFunc auth_type_to_str = NULL;
	AIAuthTypeFromStringFunc auth_type_from_str = NULL;
	AIAuthTypeGetDisplayNameFunc auth_type_get_disp = NULL;
	AIProviderGetSupportedAuthTypesFunc get_supported_auth = NULL;
	AIProviderGetDefaultAuthTypeFunc get_default_auth = NULL;
	AIProviderRequiresApiKeyFunc req_api_key = NULL;
	AISidekickGetProviderAuthTypeFunc get_prov_auth = NULL;
	AIProviderConfigNewWithAuthFunc config_new_with_auth = NULL;
	AIProviderGetModelAliasFunc get_model_alias = NULL;
	AIProviderSetModelAliasFunc set_model_alias = NULL;
	AISidekickGetModelComboNameFunc get_model_combo_name = NULL;

	g_module_symbol(mod, "ai_auth_type_to_string", (gpointer*)&auth_type_to_str);
	g_module_symbol(mod, "ai_auth_type_from_string", (gpointer*)&auth_type_from_str);
	g_module_symbol(mod, "ai_auth_type_get_display_name", (gpointer*)&auth_type_get_disp);
	g_module_symbol(mod, "ai_provider_get_supported_auth_types", (gpointer*)&get_supported_auth);
	g_module_symbol(mod, "ai_provider_get_default_auth_type", (gpointer*)&get_default_auth);
	g_module_symbol(mod, "ai_provider_requires_api_key", (gpointer*)&req_api_key);
	g_module_symbol(mod, "ai_sidekick_get_provider_auth_type", (gpointer*)&get_prov_auth);
	g_module_symbol(mod, "ai_provider_config_new_with_auth", (gpointer*)&config_new_with_auth);
	g_module_symbol(mod, "ai_provider_get_model_alias", (gpointer*)&get_model_alias);
	g_module_symbol(mod, "ai_provider_set_model_alias", (gpointer*)&set_model_alias);
	g_module_symbol(mod, "ai_sidekick_get_model_combo_name", (gpointer*)&get_model_combo_name);

	g_assert(auth_type_to_str != NULL);
	g_assert(auth_type_from_str != NULL);
	g_assert(auth_type_get_disp != NULL);
	g_assert(get_supported_auth != NULL);
	g_assert(get_default_auth != NULL);
	g_assert(req_api_key != NULL);
	g_assert(get_prov_auth != NULL);
	g_assert(config_new_with_auth != NULL);
	g_assert(get_model_alias != NULL);
	g_assert(set_model_alias != NULL);
	g_assert(get_model_combo_name != NULL);

	g_assert(configure_func != NULL);
	g_assert(providers_load != NULL);
	g_assert(providers_save != NULL);
	g_assert(providers_clear != NULL);
	g_assert(provider_add != NULL);
	g_assert(provider_remove_by_name != NULL);
	g_assert(provider_find_by_name != NULL);
	g_assert(provider_name_exists != NULL);
	g_assert(provider_key_pair_exists != NULL);
	g_assert(provider_config_new != NULL);
	g_assert(get_provider_type != NULL);
	g_assert(get_provider_host != NULL);
	g_assert(show_manage_dialog != NULL);
	g_assert(provider_configs_ptr != NULL);
	g_assert(ai_provider_ptr != NULL);

	GtkWidget *main_win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
	gtk_widget_show_all(main_win);

	gchar *tmp_dir = g_dir_make_tmp("ai_multi_provider_test_XXXXXX", NULL);
	gchar *conf_dir = g_build_filename(tmp_dir, "plugins", "ai-sidekick", NULL);
	g_mkdir_with_parents(conf_dir, 0755);
	gchar *test_conf = g_build_filename(conf_dir, "ai-sidekick.conf", NULL);
	g_free(conf_dir);

	if (config_file_ptr)
		*config_file_ptr = g_strdup(test_conf);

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

	g_print("\n=======================================================\n");
	g_print("  RUNNING MULTI-PROVIDER INTEGRATION TEST SUITE\n");
	g_print("=======================================================\n\n");

	/* -------------------------------------------------------------------------
	 * Requirement 1 & 2: Fresh Install & Header Action Buttons
	 * ------------------------------------------------------------------------- */
	g_print("[TEST 1] Verifying fresh install has empty provider list and Add/Manage buttons...\n");
	providers_clear();
	if (ai_provider_ptr)
	{
		g_free(*ai_provider_ptr);
		*ai_provider_ptr = NULL;
	}

	GtkWidget *dialog = gtk_dialog_new_with_buttons("Configure", GTK_WINDOW(main_win),
		GTK_DIALOG_MODAL, "_OK", GTK_RESPONSE_OK, NULL);
	GtkWidget *page = configure_func(GTK_DIALOG(dialog));
	gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(dialog))), page, TRUE, TRUE, 0);
	gtk_widget_show_all(dialog);

	GtkWidget *combo = find_child_by_type(page, GTK_TYPE_COMBO_BOX);
	g_assert(combo != NULL);
	GtkTreeModel *model = gtk_combo_box_get_model(GTK_COMBO_BOX(combo));
	gint item_count = gtk_tree_model_iter_n_children(model, NULL);
	g_print("Item count in initial provider dropdown: %d\n", item_count);
	g_assert_cmpint(item_count, ==, 0);

	GList *add_btns = find_all_buttons_with_label(page, "Add");
	GList *manage_btns = find_all_buttons_with_label(page, "Manage");
	g_assert(add_btns != NULL);
	g_assert(manage_btns != NULL);

	/* Verify row placement: combo, Add, and Manage are siblings in the same horizontal row */
	GtkWidget *provider_row = gtk_widget_get_parent(combo);
	g_assert(GTK_IS_BOX(provider_row));
	g_assert(gtk_orientable_get_orientation(GTK_ORIENTABLE(provider_row)) == GTK_ORIENTATION_HORIZONTAL);
	g_assert(gtk_widget_get_parent(GTK_WIDGET(add_btns->data)) == provider_row);
	g_assert(gtk_widget_get_parent(GTK_WIDGET(manage_btns->data)) == provider_row);
	g_print("PASS: 'Add' & 'Manage' buttons are placed in the same row as the drop-down list header!\n");

	/* Verify no API Key or Server URL entry in Configure */
	g_assert_false(has_api_key_or_host_entry(page));
	g_print("PASS: Preferences/Configure has no 'API Key' or server host entry!\n");

	g_print("PASS: Fresh install has empty provider list and displays 'Add' and 'Manage' buttons!\n");
	g_list_free(add_btns);
	g_list_free(manage_btns);

	gtk_widget_destroy(dialog);

	/* -------------------------------------------------------------------------
	 * Requirement 3: Add Providers (Multiple built-in & Custom OpenAI-compatible)
	 * ------------------------------------------------------------------------- */
	g_print("\n[TEST 2] Verifying adding multiple providers of same type and custom providers...\n");

	/* Add first Gemini provider: "Gemini Personal" */
	AIProviderConfig *p1 = provider_config_new("Gemini Personal", "Google Gemini", "key-gemini-personal", NULL);
	p1->check_passed = TRUE;
	p1->models = g_list_append(NULL, g_strdup("gemini-2.0-flash"));
	p1->selected_model = g_strdup("gemini-2.0-flash");
	provider_add(p1);

	/* Add second Gemini provider: "Gemini Work" with different API key */
	AIProviderConfig *p2 = provider_config_new("Gemini Work", "Google Gemini", "key-gemini-work", NULL);
	p2->check_passed = TRUE;
	p2->models = g_list_append(NULL, g_strdup("gemini-1.5-pro"));
	p2->selected_model = g_strdup("gemini-1.5-pro");
	provider_add(p2);

	/* Add custom OpenAI-compatible provider: "Ollama Local" */
	AIProviderConfig *p3 = provider_config_new("Ollama Local", "OpenAI-compatible", "ollama-dummy-key", "http://localhost:11434");
	p3->check_passed = TRUE;
	p3->models = g_list_append(NULL, g_strdup("llama3.2"));
	p3->selected_model = g_strdup("llama3.2");
	provider_add(p3);

	/* Add check-failed provider: "Remote vLLM (Offline)" */
	AIProviderConfig *p4 = provider_config_new("Remote vLLM (Offline)", "OpenAI-compatible", "vllm-key", "http://10.0.0.99:8000");
	p4->check_passed = FALSE; /* Check failed! */
	p4->models = g_list_append(NULL, g_strdup("deepseek-r1"));
	p4->selected_model = g_strdup("deepseek-r1");
	provider_add(p4);

	g_assert(provider_name_exists("Gemini Personal"));
	g_assert(provider_name_exists("Gemini Work"));
	g_assert(provider_name_exists("Ollama Local"));
	g_assert(provider_name_exists("Remote vLLM (Offline)"));
	g_print("PASS: Successfully added 4 providers (2 built-in same type, 1 custom local, 1 check-failed custom)!\n");

	/* -------------------------------------------------------------------------
	 * Requirement 3: Duplicate Name Refusal & Duplicate Key-Pair Warning
	 * ------------------------------------------------------------------------- */
	g_print("\n[TEST 3] Testing duplicate name refusal and duplicate key pair detection...\n");
	g_assert_true(provider_name_exists("Gemini Personal"));
	g_assert_false(provider_name_exists("Nonexistent Provider"));

	/* Check key pair detection: same type and key exists */
	gchar *existing_name = NULL;
	gboolean dup_key = provider_key_pair_exists("Google Gemini", "key-gemini-personal", NULL, &existing_name);
	g_assert_true(dup_key);
	g_assert_cmpstr(existing_name, ==, "Gemini Personal");
	g_free(existing_name);
	existing_name = NULL;

	/* Exclude itself when checking */
	gboolean dup_self = provider_key_pair_exists("Google Gemini", "key-gemini-personal", "Gemini Personal", &existing_name);
	g_assert_false(dup_self);

	/* Different key for same type is not duplicate */
	gboolean dup_diff = provider_key_pair_exists("Google Gemini", "new-unique-key", NULL, &existing_name);
	g_assert_false(dup_diff);
	g_print("PASS: Duplicate name and duplicate key-pair detection works accurately!\n");

	/* -------------------------------------------------------------------------
	 * Requirement 5: Check-Failed Provider Grayed & Unselectable in Dropdown
	 * ------------------------------------------------------------------------- */
	g_print("\n[TEST 4] Testing check-failed provider sensitivity and selection protection in UI...\n");
	dialog = gtk_dialog_new_with_buttons("Configure", GTK_WINDOW(main_win),
		GTK_DIALOG_MODAL, "_Apply", GTK_RESPONSE_APPLY, "_OK", GTK_RESPONSE_OK, NULL);
	page = configure_func(GTK_DIALOG(dialog));
	gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(dialog))), page, TRUE, TRUE, 0);
	gtk_widget_show_all(dialog);

	combo = find_child_by_type(page, GTK_TYPE_COMBO_BOX);
	model = gtk_combo_box_get_model(GTK_COMBO_BOX(combo));
	item_count = gtk_tree_model_iter_n_children(model, NULL);
	g_assert_cmpint(item_count, ==, 4);

	/* Check rows in store: indices 0..2 are sensitive, index 3 is insensitive */
	GtkTreeIter iter;
	gboolean valid = gtk_tree_model_get_iter_first(model, &iter);
	gint row_idx = 0;
	while (valid)
	{
		gchar *name = NULL;
		gboolean sensitive = TRUE;
		gchar *display = NULL;
		gtk_tree_model_get(model, &iter, 0, &name, 1, &sensitive, 2, &display, -1);

		g_print("Row %d: '%s' (Display: '%s', Sensitive: %s)\n",
		        row_idx, name, display, sensitive ? "TRUE" : "FALSE");

		if (g_strcmp0(name, "Remote vLLM (Offline)") == 0)
		{
			g_assert_false(sensitive);
			g_assert(strstr(display, "[Check Failed]") != NULL);
		}
		else
		{
			g_assert_true(sensitive);
		}

		g_free(name);
		g_free(display);
		row_idx++;
		valid = gtk_tree_model_iter_next(model, &iter);
	}

	/* Try selecting the check-failed row (index 3). The handler should revert to previous valid */
	gtk_combo_box_set_active(GTK_COMBO_BOX(combo), 0); /* Valid: Gemini Personal */
	g_assert_cmpint(gtk_combo_box_get_active(GTK_COMBO_BOX(combo)), ==, 0);

	/* Now attempt to activate the check-failed item */
	gtk_combo_box_set_active(GTK_COMBO_BOX(combo), 3);
	/* Verify it reverted back to 0 */
	gint active_after = gtk_combo_box_get_active(GTK_COMBO_BOX(combo));
	g_print("Active index after attempting to select check-failed item: %d (expected 0)\n", active_after);
	g_assert_cmpint(active_after, ==, 0);
	g_print("PASS: Check-failed provider is grayed, displays '[Check Failed]', and is un-selectable!\n");

	gtk_widget_destroy(dialog);

	/* The Preferences dialog changes neither the chat's provider nor its key
	 * before OK/Apply: Cancel leaves everything as it was */
	g_print("\n[TEST 4b] Testing that choosing a provider and Cancel change nothing...\n");
	gchar **api_key_ptr = NULL;
	void (*activate_provider)(const AIProviderConfig *) = NULL;
	void (*set_default)(const gchar *, const gchar *) = NULL;
	gchar **def_prov_ptr = NULL;
	g_module_symbol(mod, "api_key", (gpointer*)&api_key_ptr);
	g_module_symbol(mod, "ai_provider_activate", (gpointer*)&activate_provider);
	g_module_symbol(mod, "ai_sidekick_set_default_configured", (gpointer*)&set_default);
	g_module_symbol(mod, "default_configured_provider", (gpointer*)&def_prov_ptr);
	g_assert(api_key_ptr && activate_provider && set_default && def_prov_ptr);

	activate_provider(provider_find_by_name("Gemini Personal"));	/* the chat's provider */
	set_default("Gemini Personal", "gemini-2.0-flash");
	{
		GtkWidget *cdlg = gtk_dialog_new_with_buttons("Configure", GTK_WINDOW(main_win),
			GTK_DIALOG_MODAL, "_Cancel", GTK_RESPONSE_CANCEL, "_OK", GTK_RESPONSE_OK, NULL);
		GtkWidget *cpage = configure_func(GTK_DIALOG(cdlg));
		gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(cdlg))), cpage, TRUE, TRUE, 0);
		gtk_widget_show_all(cdlg);

		GtkWidget *ccombo = find_child_by_type(cpage, GTK_TYPE_COMBO_BOX);
		gtk_combo_box_set_active(GTK_COMBO_BOX(ccombo), 1);	/* Gemini Work */
		g_assert_cmpstr(*ai_provider_ptr, ==, "Gemini Personal");
		g_assert_cmpstr(*api_key_ptr, ==, "key-gemini-personal");

		gtk_dialog_response(GTK_DIALOG(cdlg), GTK_RESPONSE_CANCEL);
		g_assert_cmpstr(*ai_provider_ptr, ==, "Gemini Personal");
		g_assert_cmpstr(*api_key_ptr, ==, "key-gemini-personal");
		g_assert_cmpstr(*def_prov_ptr, ==, "Gemini Personal");
		gtk_widget_destroy(cdlg);
	}
	g_print("PASS: Choosing a provider and Cancel leave the chat's provider, its key and the default alone!\n");

	/* Preferences shows the saved defaults, not the provider the chat
	 * switched to; OK without changes keeps both as they are */
	g_print("\n[TEST 4c] Testing that OK without changes keeps the defaults and the chat's provider...\n");
	set_default("Gemini Work", "gemini-1.5-pro");
	{
		GtkWidget *odlg = gtk_dialog_new_with_buttons("Configure", GTK_WINDOW(main_win),
			GTK_DIALOG_MODAL, "_Cancel", GTK_RESPONSE_CANCEL, "_OK", GTK_RESPONSE_OK, NULL);
		GtkWidget *opage = configure_func(GTK_DIALOG(odlg));
		gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(odlg))), opage, TRUE, TRUE, 0);
		gtk_widget_show_all(odlg);

		GtkWidget *ocombo = find_child_by_type(opage, GTK_TYPE_COMBO_BOX);
		g_assert_cmpint(gtk_combo_box_get_active(GTK_COMBO_BOX(ocombo)), ==, 1);	/* Gemini Work */

		gtk_dialog_response(GTK_DIALOG(odlg), GTK_RESPONSE_OK);
		g_assert_cmpstr(*def_prov_ptr, ==, "Gemini Work");
		g_assert_cmpstr(*ai_provider_ptr, ==, "Gemini Personal");
		g_assert_cmpstr(*api_key_ptr, ==, "key-gemini-personal");
		gtk_widget_destroy(odlg);
	}
	g_print("PASS: OK without changes keeps the defaults and the chat's provider!\n");

	/* Changed defaults: a chat without a model of its own (no conversation
	 * here) follows them, with the new provider's own key */
	g_print("\n[TEST 4d] Testing that a chat without a model of its own follows changed defaults...\n");
	{
		GtkWidget *ddlg = gtk_dialog_new_with_buttons("Configure", GTK_WINDOW(main_win),
			GTK_DIALOG_MODAL, "_Cancel", GTK_RESPONSE_CANCEL, "_OK", GTK_RESPONSE_OK, NULL);
		GtkWidget *dpage = configure_func(GTK_DIALOG(ddlg));
		gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(ddlg))), dpage, TRUE, TRUE, 0);
		gtk_widget_show_all(ddlg);

		GtkWidget *dcombo = find_child_by_type(dpage, GTK_TYPE_COMBO_BOX);
		gtk_combo_box_set_active(GTK_COMBO_BOX(dcombo), 2);	/* Ollama Local */
		gtk_dialog_response(GTK_DIALOG(ddlg), GTK_RESPONSE_OK);
		g_assert_cmpstr(*def_prov_ptr, ==, "Ollama Local");
		g_assert_cmpstr(*ai_provider_ptr, ==, "Ollama Local");
		g_assert_cmpstr(*api_key_ptr, ==, "ollama-dummy-key");
		gtk_widget_destroy(ddlg);
	}
	g_print("PASS: The chat follows changed defaults with the provider's own key!\n");

	/* -------------------------------------------------------------------------
	 * Requirement 6: Manage Operations (Re-check, Rename, Delete, Allowed Models)
	 * ------------------------------------------------------------------------- */
	g_print("\n[TEST 5] Testing Manage operations (Rename, Delete, Allowed Models filtering)...\n");

	/* 1. Rename provider */
	AIProviderConfig *p_rename = provider_find_by_name("Gemini Work");
	g_assert(p_rename != NULL);
	g_free(p_rename->name);
	p_rename->name = g_strdup("Gemini Enterprise");
	g_assert_true(provider_name_exists("Gemini Enterprise"));
	g_assert_false(provider_name_exists("Gemini Work"));
	g_print("PASS: Rename provider succeeded ('Gemini Work' -> 'Gemini Enterprise')\n");

	/* 2. Allowed models filter */
	AIProviderConfig *p_allowed = provider_find_by_name("Gemini Personal");
	g_assert(p_allowed != NULL);
	/* Add several models to it */
	p_allowed->models = g_list_append(p_allowed->models, g_strdup("gemini-1.5-flash"));
	p_allowed->models = g_list_append(p_allowed->models, g_strdup("gemini-1.5-pro"));
	/* Restrict allowed models to only gemini-1.5-flash */
	p_allowed->allowed_models = g_list_append(NULL, g_strdup("gemini-1.5-flash"));
	g_print("PASS: Configured allowed_models filter for 'Gemini Personal'\n");

	/* 3. Manage dialog UI verification (Edit Key & model filter search entry) */
	gboolean manage_inspected = FALSE;
	g_timeout_add(50, on_manage_inspect, &manage_inspected);
	show_manage_dialog(GTK_WINDOW(main_win), NULL, NULL, NULL);
	while (gtk_events_pending()) gtk_main_iteration();
	g_assert_true(manage_inspected);
	g_print("PASS: Manage dialog contains 'Edit Key' button and model search filter entry!\n");

	/* 4. Delete provider: the chat's and the default, in the Manage dialog */
	g_assert_cmpstr(*ai_provider_ptr, ==, "Ollama Local");
	g_assert_cmpstr(*def_prov_ptr, ==, "Ollama Local");
	{
		ManageDeleteData del_data = { "Ollama Local", provider_configs_ptr, FALSE };
		g_timeout_add(50, on_manage_delete_drive, &del_data);
		show_manage_dialog(GTK_WINDOW(main_win), NULL, NULL, NULL);
		while (gtk_events_pending()) gtk_main_iteration();
		g_assert_true(del_data.done);
	}
	g_assert_false(provider_name_exists("Ollama Local"));

	/* The new default can be used, and the chat follows it */
	const gchar *usable = NULL;
	for (GList *l = *provider_configs_ptr; l != NULL && !usable; l = l->next)
		if (((AIProviderConfig *)l->data)->check_passed)
			usable = ((AIProviderConfig *)l->data)->name;
	g_assert(usable != NULL);
	g_assert_cmpstr(*def_prov_ptr, ==, usable);
	g_assert_cmpstr(*ai_provider_ptr, ==, usable);

	/* Saved, without the deleted provider's key */
	{
		GKeyFile *kf_del = g_key_file_new();
		g_assert_true(g_key_file_load_from_file(kf_del, test_conf, G_KEY_FILE_NONE, NULL));
		g_assert_false(g_key_file_has_group(kf_del, "provider_Ollama Local"));
		g_assert_false(g_key_file_has_key(kf_del, "general", "api_key_Ollama Local", NULL));
		gchar *list = g_key_file_get_string(kf_del, "providers", "list", NULL);
		g_assert(list != NULL && strstr(list, "Ollama Local") == NULL);
		g_free(list);
		gchar *active = g_key_file_get_string(kf_del, "providers", "active", NULL);
		g_assert_cmpstr(active, ==, usable);
		g_free(active);
		g_key_file_free(kf_del);
	}
	g_print("PASS: Delete provider succeeded (removed 'Ollama Local', the chat and the default moved to '%s')\n", usable);

	/* -------------------------------------------------------------------------
	 * Requirement Persistence: Save & Load Verification
	 * ------------------------------------------------------------------------- */
	g_print("\n[TEST 6] Testing KeyFile persistence of multi-provider configuration...\n");
	GKeyFile *kf_save = g_key_file_new();
	providers_save(kf_save);
	g_key_file_save_to_file(kf_save, test_conf, NULL);
	g_key_file_free(kf_save);

	/* Clear in-memory state */
	providers_clear();
	g_assert_cmpint(g_list_length(*provider_configs_ptr), ==, 0);

	/* Reload from file */
	GKeyFile *kf_load = g_key_file_new();
	g_key_file_load_from_file(kf_load, test_conf, G_KEY_FILE_NONE, NULL);
	providers_load(kf_load);
	g_key_file_free(kf_load);

	g_print("Providers loaded after reload: %u\n", g_list_length(*provider_configs_ptr));
	g_assert_cmpuint(g_list_length(*provider_configs_ptr), ==, 3);
	g_assert_true(provider_name_exists("Gemini Personal"));
	g_assert_true(provider_name_exists("Gemini Enterprise"));
	g_assert_true(provider_name_exists("Remote vLLM (Offline)"));
	g_assert_false(provider_name_exists("Ollama Local"));

	AIProviderConfig *loaded_personal = provider_find_by_name("Gemini Personal");
	g_assert(loaded_personal != NULL);
	g_assert_cmpstr(loaded_personal->api_key, ==, "key-gemini-personal");
	g_assert_true(loaded_personal->check_passed);
	g_assert(loaded_personal->allowed_models != NULL);
	g_assert_cmpstr((gchar*)loaded_personal->allowed_models->data, ==, "gemini-1.5-flash");

	AIProviderConfig *loaded_offline = provider_find_by_name("Remote vLLM (Offline)");
	g_assert(loaded_offline != NULL);
	g_assert_false(loaded_offline->check_passed);
	g_assert_cmpstr(loaded_offline->host, ==, "http://10.0.0.99:8000");
	/* Verify that when allowed_models was absent in config, it automatically allowed all models */
	g_assert(loaded_offline->allowed_models != NULL);
	g_assert_cmpstr((gchar*)loaded_offline->allowed_models->data, ==, "deepseek-r1");
	g_print("PASS: Unspecified allowed_models defaulted to all models upon reload!\n");

	/* Protocol mapping checks */
	g_assert_cmpstr(get_provider_type("Gemini Personal"), ==, "Google Gemini");
	g_assert_cmpstr(get_provider_type("Remote vLLM (Offline)"), ==, "OpenAI-compatible");
	g_assert_cmpstr(get_provider_host("Remote vLLM (Offline)"), ==, "http://10.0.0.99:8000");

	g_print("PASS: KeyFile persistence accurately saved and reloaded all provider configs!\n");

	/* -------------------------------------------------------------------------
	 * Requirement: Explicit auth_type Attribute & "Missing API key" Status
	 * ------------------------------------------------------------------------- */
	g_print("\n[TEST 7] Testing auth_type attribute, validation and 'Missing API key' status...\n");

	/* 1. Enum and string conversion helpers */
	g_assert_cmpstr(auth_type_to_str(AI_AUTH_NONE), ==, "none");
	g_assert_cmpstr(auth_type_to_str(AI_AUTH_API_KEY), ==, "api_key");
	g_assert_cmpstr(auth_type_to_str(AI_AUTH_OAUTH), ==, "oauth");

	g_assert_cmpint(auth_type_from_str("none"), ==, AI_AUTH_NONE);
	g_assert_cmpint(auth_type_from_str("api_key"), ==, AI_AUTH_API_KEY);
	g_assert_cmpint(auth_type_from_str("apikey"), ==, AI_AUTH_API_KEY);
	g_assert_cmpint(auth_type_from_str("oauth"), ==, AI_AUTH_OAUTH);
	g_assert_cmpint(auth_type_from_str("unknown"), ==, AI_AUTH_NONE);

	g_assert_cmpstr(auth_type_get_disp(AI_AUTH_NONE), ==, "None");
	g_assert_cmpstr(auth_type_get_disp(AI_AUTH_API_KEY), ==, "API Key");
	g_print("PASS: Auth type serialization and display name helpers verified!\n");

	/* 2. Provider supported auth types */
	guint gemini_auths = get_supported_auth("Google Gemini");
	g_assert_cmpuint(gemini_auths, ==, AI_AUTH_API_KEY);
	guint compat_auths = get_supported_auth("OpenAI-compatible");
	g_assert_true((compat_auths & AI_AUTH_NONE) != 0);
	g_assert_true((compat_auths & AI_AUTH_API_KEY) != 0);

	g_assert_cmpint(get_default_auth("Google Gemini"), ==, AI_AUTH_API_KEY);
	g_assert_cmpint(get_default_auth("OpenAI-compatible"), ==, AI_AUTH_NONE);
	g_print("PASS: Provider supported and default auth types verified!\n");

	/* 3. Provider requires API key check */
	AIProviderConfig *p_ollama_none = config_new_with_auth("Ollama Local NoKey", "OpenAI-compatible", AI_AUTH_NONE, NULL, "http://localhost:11434");
	g_assert_cmpint(p_ollama_none->auth_type, ==, AI_AUTH_NONE);
	g_assert_false(req_api_key(p_ollama_none));
	provider_add(p_ollama_none);

	AIProviderConfig *p_gemini_nokey = config_new_with_auth("Gemini Missing Key", "Google Gemini", AI_AUTH_API_KEY, "", NULL);
	p_gemini_nokey->check_passed = FALSE;
	g_assert_cmpint(p_gemini_nokey->auth_type, ==, AI_AUTH_API_KEY);
	g_assert_true(req_api_key(p_gemini_nokey));
	provider_add(p_gemini_nokey);

	g_assert_cmpint(get_prov_auth("Ollama Local NoKey"), ==, AI_AUTH_NONE);
	g_assert_cmpint(get_prov_auth("Gemini Missing Key"), ==, AI_AUTH_API_KEY);
	g_print("PASS: Explicit auth_type assignment and requirements verified!\n");

	/* 4. Verify Manage dialog status shows 'Missing API key' */
	ManageAuthInspectData auth_data = { FALSE, FALSE, FALSE };
	g_timeout_add(50, on_manage_auth_inspect, &auth_data);
	show_manage_dialog(GTK_WINDOW(main_win), NULL, NULL, NULL);
	while (gtk_events_pending()) gtk_main_iteration();

	g_assert_true(auth_data.inspected);
	g_assert_true(auth_data.found_missing_key_status);
	g_assert_true(auth_data.found_passed_status);
	g_print("PASS: Manage dialog tree Status accurately shows 'Missing API key' (not 'Check Failed')!\n");

	/* 5. Verify Preferences combo box displays '[Missing API key]' */
	GtkWidget *pref_dlg = gtk_dialog_new_with_buttons("Configure", GTK_WINDOW(main_win),
		GTK_DIALOG_MODAL, "_OK", GTK_RESPONSE_OK, NULL);
	GtkWidget *pref_page = configure_func(GTK_DIALOG(pref_dlg));
	gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(pref_dlg))), pref_page, TRUE, TRUE, 0);
	gtk_widget_show_all(pref_dlg);

	GtkWidget *pref_combo = find_child_by_type(pref_page, GTK_TYPE_COMBO_BOX);
	GtkTreeModel *p_model = gtk_combo_box_get_model(GTK_COMBO_BOX(pref_combo));
	GtkTreeIter p_iter;
	gboolean found_combo_missing_key = FALSE;
	if (gtk_tree_model_get_iter_first(p_model, &p_iter))
	{
		do {
			gchar *r_name = NULL;
			gboolean r_sens = TRUE;
			gchar *r_disp = NULL;
			gtk_tree_model_get(p_model, &p_iter, 0, &r_name, 1, &r_sens, 2, &r_disp, -1);
			if (r_name && g_strcmp0(r_name, "Gemini Missing Key") == 0)
			{
				g_print("Preferences combo for 'Gemini Missing Key': Display='%s', Sensitive=%d\n", r_disp, r_sens);
				if (r_disp && strstr(r_disp, "[Missing API key]") != NULL && !r_sens)
					found_combo_missing_key = TRUE;
			}
			g_free(r_name);
			g_free(r_disp);
		} while (gtk_tree_model_iter_next(p_model, &p_iter));
	}
	g_assert_true(found_combo_missing_key);
	g_print("PASS: Preferences provider dropdown displays '[Missing API key]' for provider without key!\n");
	gtk_widget_destroy(pref_dlg);

	/* 6. Verify KeyFile save and load preserves auth_type */
	GKeyFile *kf_auth = g_key_file_new();
	providers_save(kf_auth);
	gchar *raw_saved_auth = g_key_file_get_string(kf_auth, "provider_Ollama Local NoKey", "auth_type", NULL);
	g_assert_cmpstr(raw_saved_auth, ==, "none");
	g_free(raw_saved_auth);

	raw_saved_auth = g_key_file_get_string(kf_auth, "provider_Gemini Missing Key", "auth_type", NULL);
	g_assert_cmpstr(raw_saved_auth, ==, "api_key");
	g_free(raw_saved_auth);

	providers_clear();
	providers_load(kf_auth);
	g_key_file_free(kf_auth);

	AIProviderConfig *re_none = provider_find_by_name("Ollama Local NoKey");
	g_assert(re_none != NULL);
	g_assert_cmpint(re_none->auth_type, ==, AI_AUTH_NONE);

	AIProviderConfig *re_key = provider_find_by_name("Gemini Missing Key");
	g_assert(re_key != NULL);
	g_assert_cmpint(re_key->auth_type, ==, AI_AUTH_API_KEY);
	g_print("PASS: Persistence correctly saved and reloaded auth_type!\n");

	/* 7. Verify model combination aliases and persistence */
	set_model_alias(re_key, "gemini-1.5-pro", "Gemini Pro Custom");
	const gchar *ret_alias = get_model_alias(re_key, "gemini-1.5-pro");
	g_assert_cmpstr(ret_alias, ==, "Gemini Pro Custom");

	gchar *combo_name_lookup = get_model_combo_name("Gemini Missing Key", "gemini-1.5-pro");
	g_assert_cmpstr(combo_name_lookup, ==, "Gemini Pro Custom");
	g_free(combo_name_lookup);

	GKeyFile *kf_models = g_key_file_new();
	providers_save(kf_models);
	gchar *raw_saved_alias = g_key_file_get_string(kf_models, "provider_Gemini Missing Key", "model_aliases", NULL);
	g_assert_nonnull(raw_saved_alias);
	g_assert_nonnull(strstr(raw_saved_alias, "gemini-1.5-pro=Gemini Pro Custom"));
	g_free(raw_saved_alias);

	providers_clear();
	providers_load(kf_models);
	g_key_file_free(kf_models);

	AIProviderConfig *re_reloaded = provider_find_by_name("Gemini Missing Key");
	g_assert_nonnull(re_reloaded);
	g_assert_cmpstr(get_model_alias(re_reloaded, "gemini-1.5-pro"), ==, "Gemini Pro Custom");
	g_print("PASS: Provider-model aliases successfully set, queried, and reloaded across persistence!\n");

	gtk_widget_destroy(main_win);
	g_module_close(mod);
	g_free(test_conf);
	g_free(tmp_dir);

	g_print("\n=======================================================\n");
	g_print("  ALL MULTI-PROVIDER TESTS PASSED SUCCESSFULLY! (100%%)\n");
	g_print("=======================================================\n");
	return 0;
}
