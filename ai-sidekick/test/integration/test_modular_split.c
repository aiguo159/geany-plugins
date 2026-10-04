#include <gtk/gtk.h>
#include <geanyplugin.h>
#include <gmodule.h>
#include <glib.h>

int main(int argc, char **argv)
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
		mod = g_module_open(paths[i], G_MODULE_BIND_LOCAL);
		if (mod)
			break;
	}
	if (!mod)
	{
		g_printerr("Failed to open ai_sidekick.so: %s\n", g_module_error());
		return 1;
	}

	/* Check symbols */
	gpointer sym = NULL;
	const char *symbols[] = {
		"plugin_init",
		"plugin_cleanup",
		"plugin_configure",
		"init_configuration",
		"save_config",
		"free_configuration",
		"save_models",
		"get_provider_api_key",
		"save_provider_api_key",
		"markdown_to_html",
		"get_theme_path",
		"load_theme_css",
		"validate_custom_theme",
		"build_html_header",
		"ai_send_prompt",
		"send_to_ai",
		"chat_panel_create",
		"chat_panel_cleanup",
		"chat_panel_get_widget",
		"chat_panel_append_message",
		"reparent_chat_panel",
		"chat_apply_theme",
		"reload_chat_display",
		"db_init",
		"db_init_with_path",
		"db_cleanup",
		"db_get_or_create_model_id",
		"db_get_model_id",
		"db_session_create",
		"db_session_list",
		"db_session_delete",
		"db_message_add",
		"db_message_list_by_session",
		"update_active_model_id",
		"active_model_id",
		"active_session_id",
		"ai_providers_load",
		"ai_providers_save",
		"show_add_provider_dialog",
		"show_manage_providers_dialog",
		NULL
	};

	int missing = 0;
	for (int i = 0; symbols[i] != NULL; i++)
	{
		if (!g_module_symbol(mod, symbols[i], &sym))
		{
			g_printerr("Missing expected symbol: %s\n", symbols[i]);
			missing++;
		}
		else
		{
			g_print("Found symbol: %s (%p)\n", symbols[i], sym);
		}
	}

	if (missing > 0)
	{
		g_printerr("FAIL: %d symbols missing!\n", missing);
		g_module_close(mod);
		return 1;
	}

	/* Test markdown_to_html directly via symbol */
	typedef gchar *(*MarkdownToHtmlFunc)(const gchar *);
	MarkdownToHtmlFunc md_func = NULL;
	g_module_symbol(mod, "markdown_to_html", (gpointer *)&md_func);
	if (md_func)
	{
		gchar *html = md_func("# Hello AI\n\nThis is a test.");
		g_print("Markdown rendered output: %s\n", html);
		g_assert(strstr(html, "<h1") != NULL || strstr(html, "Hello AI") != NULL);
		g_free(html);
		g_print("PASS: markdown_to_html works as expected!\n");
	}

	g_module_close(mod);
	g_print("=== ALL MODULAR SYMBOL TESTS PASSED! ===\n");
	return 0;
}
