/*
 * test_theme_switching.c
 *
 * Integration test for AI-Sidekick theme path resolution, CSS loading,
 * HTML header generation (data-theme attribute and Highlight.js stylesheet),
 * and theme switching behavior.
 */

#include <glib.h>
#include <gmodule.h>
#include <gtk/gtk.h>
#include <stdio.h>
#include <string.h>

typedef gchar *(*get_theme_path_fn)(const gchar *theme_name);
typedef gchar *(*load_theme_css_fn)(const gchar *theme_name);
typedef GString *(*build_html_header_fn)(void);
typedef void (*chat_apply_theme_fn)(const gchar *theme_name);

int main(int argc, char **argv)
{
	gtk_init(&argc, &argv);

	const gchar *plugin_path = g_getenv("AI_SIDEKICK_SO");
	if (!plugin_path || !*plugin_path)
		plugin_path = "/opt/lib/geany/ai_sidekick.so";
	GModule *mod = g_module_open(plugin_path, G_MODULE_BIND_LOCAL);
	if (!mod)
	{
		fprintf(stderr, "FAIL: Could not load plugin from %s: %s\n",
		        plugin_path, g_module_error());
		return 1;
	}

	get_theme_path_fn get_theme_path = NULL;
	load_theme_css_fn load_theme_css = NULL;
	build_html_header_fn build_html_header = NULL;
	chat_apply_theme_fn chat_apply_theme = NULL;
	gchar **css_theme_ptr = NULL;

	g_module_symbol(mod, "get_theme_path", (gpointer *)&get_theme_path);
	g_module_symbol(mod, "load_theme_css", (gpointer *)&load_theme_css);
	g_module_symbol(mod, "build_html_header", (gpointer *)&build_html_header);
	g_module_symbol(mod, "chat_apply_theme", (gpointer *)&chat_apply_theme);
	g_module_symbol(mod, "css_theme", (gpointer *)&css_theme_ptr);

	if (!get_theme_path || !load_theme_css || !build_html_header || !chat_apply_theme || !css_theme_ptr)
	{
		fprintf(stderr, "FAIL: Missing required symbols in plugin\n");
		g_module_close(mod);
		return 1;
	}

	printf("[TEST 1] Verifying get_theme_path resolution...\n");
	const gchar *themes[] = {"theme-dark", "theme-light", "theme-default"};
	for (int i = 0; i < 3; i++)
	{
		gchar *path = get_theme_path(themes[i]);
		if (!path)
		{
			fprintf(stderr, "FAIL: get_theme_path(%s) returned NULL\n", themes[i]);
			return 1;
		}
		if (!g_file_test(path, G_FILE_TEST_EXISTS))
		{
			fprintf(stderr, "FAIL: get_theme_path(%s) returned non-existent path: %s\n",
			        themes[i], path);
			g_free(path);
			return 1;
		}
		printf("  %s resolved to: %s\n", themes[i], path);
		g_free(path);
	}

	printf("[TEST 2] Verifying load_theme_css content...\n");
	gchar *dark_css = load_theme_css("theme-dark");
	gchar *light_css = load_theme_css("theme-light");
	gchar *default_css = load_theme_css("theme-default");

	if (!dark_css || strlen(dark_css) < 50)
	{
		fprintf(stderr, "FAIL: dark_css is empty or too short (%zu bytes)\n",
		        dark_css ? strlen(dark_css) : 0);
		return 1;
	}
	if (!strstr(dark_css, "#1e1e1e"))
	{
		fprintf(stderr, "FAIL: dark_css does not contain dark background #1e1e1e\n");
		return 1;
	}

	if (!light_css || strlen(light_css) < 50)
	{
		fprintf(stderr, "FAIL: light_css is empty or too short (%zu bytes)\n",
		        light_css ? strlen(light_css) : 0);
		return 1;
	}
	if (!strstr(light_css, "#ffffff"))
	{
		fprintf(stderr, "FAIL: light_css does not contain light background #ffffff\n");
		return 1;
	}

	if (!default_css || strlen(default_css) < 50)
	{
		fprintf(stderr, "FAIL: default_css is empty or too short (%zu bytes)\n",
		        default_css ? strlen(default_css) : 0);
		return 1;
	}
	printf("  Dark CSS: %zu bytes, Light CSS: %zu bytes, Default CSS: %zu bytes\n",
	       strlen(dark_css), strlen(light_css), strlen(default_css));

	g_free(dark_css);
	g_free(light_css);
	g_free(default_css);

	printf("[TEST 3] Verifying build_html_header with Dark Theme...\n");
	g_free(*css_theme_ptr);
	*css_theme_ptr = g_strdup("theme-dark");
	GString *hdr_dark = build_html_header();
	if (!hdr_dark)
	{
		fprintf(stderr, "FAIL: build_html_header returned NULL for dark theme\n");
		return 1;
	}
	if (!strstr(hdr_dark->str, "<html data-theme='dark'>"))
	{
		fprintf(stderr, "FAIL: Dark theme HTML missing data-theme='dark'\n");
		return 1;
	}
	if (!strstr(hdr_dark->str, "atom-one-dark.min.css"))
	{
		fprintf(stderr, "FAIL: Dark theme HTML missing atom-one-dark.min.css\n");
		return 1;
	}
	if (!strstr(hdr_dark->str, "#1e1e1e"))
	{
		fprintf(stderr, "FAIL: Dark theme HTML missing embedded dark CSS rules\n");
		return 1;
	}
	g_string_free(hdr_dark, TRUE);

	printf("[TEST 4] Verifying build_html_header with Light Theme...\n");
	g_free(*css_theme_ptr);
	*css_theme_ptr = g_strdup("theme-light");
	GString *hdr_light = build_html_header();
	if (!hdr_light)
	{
		fprintf(stderr, "FAIL: build_html_header returned NULL for light theme\n");
		return 1;
	}
	if (!strstr(hdr_light->str, "<html data-theme='light'>"))
	{
		fprintf(stderr, "FAIL: Light theme HTML missing data-theme='light'\n");
		return 1;
	}
	if (!strstr(hdr_light->str, "github.min.css"))
	{
		fprintf(stderr, "FAIL: Light theme HTML missing github.min.css\n");
		return 1;
	}
	if (!strstr(hdr_light->str, "#ffffff"))
	{
		fprintf(stderr, "FAIL: Light theme HTML missing embedded light CSS rules\n");
		return 1;
	}
	g_string_free(hdr_light, TRUE);

	printf("[TEST 5] Verifying build_html_header with Default Theme...\n");
	g_free(*css_theme_ptr);
	*css_theme_ptr = g_strdup("theme-default");
	GString *hdr_default = build_html_header();
	if (!hdr_default)
	{
		fprintf(stderr, "FAIL: build_html_header returned NULL for default theme\n");
		return 1;
	}
	if (strstr(hdr_default->str, "data-theme='dark'") || strstr(hdr_default->str, "data-theme='light'"))
	{
		fprintf(stderr, "FAIL: Default theme HTML should not force data-theme dark/light\n");
		return 1;
	}
	g_string_free(hdr_default, TRUE);

	printf("\nAll theme switching tests passed successfully!\n");
	g_module_close(mod);
	return 0;
}
