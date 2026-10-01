/*
 *      ai_sidekick_render.c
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

#ifdef HAVE_CONFIG_H
	#include "config.h"
#endif

#include "ai_sidekick.h"
#include "ai_sidekick_pref.h"
#include "ai_sidekick_render.h"

#ifndef FULL_PRICE
# include <mkdio.h>
#else
# include "markdown_lib.h"
#endif
#include "table_processor.h"
#include "footnote_processor.h"

/* Get the full path to a theme CSS file */
gchar *get_theme_path(const gchar *theme_name)
{
	gchar *theme_file = NULL;

	if (!geany_data || !geany_data->app || !geany_data->app->configdir)
		return NULL;

	/* Try user's config directory first */
	gchar *user_theme_dir = g_strconcat(geany_data->app->configdir, G_DIR_SEPARATOR_S,
	                                     "plugins", G_DIR_SEPARATOR_S,
	                                     "ai-sidekick", G_DIR_SEPARATOR_S, "themes", G_DIR_SEPARATOR_S, NULL);
	gchar *user_theme_path = g_strconcat(user_theme_dir, theme_name, ".css", NULL);

	if (g_file_test(user_theme_path, G_FILE_TEST_EXISTS))
	{
		theme_file = user_theme_path;
		g_free(user_theme_dir);
		return theme_file;
	}

	g_free(user_theme_path);
	g_free(user_theme_dir);

	/* Try system data directory */
	gchar *system_theme_path = g_strconcat(PLUGINDATADIR, G_DIR_SEPARATOR_S,
	                                        theme_name, ".css", NULL);

	if (g_file_test(system_theme_path, G_FILE_TEST_EXISTS))
	{
		return system_theme_path;
	}

	g_free(system_theme_path);
	return NULL;
}

/* Load CSS content from a theme file */
gchar *load_theme_css(const gchar *theme_name)
{
	if (!theme_name || !*theme_name)
	{
		g_warning("load_theme_css called with empty theme_name");
		return g_strdup("");
	}

	DBG_FMT_LOG("load_theme_css: theme_name=%s", theme_name);

	gchar *theme_path = NULL;

	/* Handle custom theme - use the custom_theme_file directly */
	if (g_strcmp0(theme_name, "theme-custom") == 0)
	{
		if (custom_theme_file && *custom_theme_file)
		{
			theme_path = g_strdup(custom_theme_file);
		}
		else
		{
			g_warning("Custom theme selected but no file configured");
			return g_strdup("");
		}
	}
	else
	{
		/* System theme - use get_theme_path */
		theme_path = get_theme_path(theme_name);
	}

	if (!theme_path)
	{
		g_warning("Theme file not found: %s", theme_name);
		return g_strdup("");
	}

	DBG_FMT_LOG("Loading theme from: %s", theme_path);

	gchar *css_content = NULL;
	GError *error = NULL;

	if (!g_file_get_contents(theme_path, &css_content, NULL, &error))
	{
		g_warning("Failed to load theme %s: %s", theme_name, error->message);
		g_error_free(error);
		g_free(theme_path);
		return g_strdup("");
	}

	DBG_FMT_LOG("Theme CSS loaded successfully (%zu bytes)", strlen(css_content));
	g_free(theme_path);
	return css_content;
}

/* Validate custom theme file exists and is readable */
gboolean validate_custom_theme(const gchar *filepath)
{
	if (!filepath || !*filepath)
	{
		return FALSE;
	}

	if (!g_file_test(filepath, G_FILE_TEST_EXISTS))
	{
		g_warning("Custom theme file does not exist: %s", filepath);
		return FALSE;
	}

	if (!g_file_test(filepath, G_FILE_TEST_IS_REGULAR))
	{
		g_warning("Custom theme path is not a regular file: %s", filepath);
		return FALSE;
	}

	/* Try to read the file to validate it's accessible */
	gchar *content = NULL;
	GError *error = NULL;
	gboolean result = g_file_get_contents(filepath, &content, NULL, &error);

	if (!result)
	{
		g_warning("Cannot read custom theme file %s: %s", filepath, error->message);
		g_error_free(error);
		return FALSE;
	}

	g_free(content);
	return TRUE;
}

/* Build HTML header with current theme */
GString *build_html_header(void)
{
	GString *header = g_string_new(
		"<!DOCTYPE html><html><head>"
		"<meta charset='utf-8'>"
		"<meta name='viewport' content='width=device-width, initial-scale=1'>"

		/* Pico.css framework for beautiful styling (10KB) */
		"<link rel='stylesheet' href='https://cdn.jsdelivr.net/npm/@picocss/pico@2/css/pico.min.css'>"

		/* Highlight.js for syntax highlighting (6KB core) */
		"<link rel='stylesheet' href='https://cdn.jsdelivr.net/gh/highlightjs/cdn-release@11/build/styles/atom-one-dark.min.css'>"
		"<script src='https://cdn.jsdelivr.net/gh/highlightjs/cdn-release@11/build/highlight.min.js'></script>"

		/* MathJax for mathematical equations */
		"<script src='https://cdn.jsdelivr.net/npm/mathjax@3/es5/tex-mml-chtml.js'></script>"
		"<script>"
		"window.MathJax = {"
		"  tex: {"
		"    inlineMath: [['$', '$'], ['\\\\(', '\\\\)']],"
		"    displayMath: [['$$', '$$'], ['\\\\[', '\\\\]']]"
		"  },"
		"  options: {"
		"    renderActions: {"
		"      addMenu: [0, '', '']"
		"    }"
		"  }"
		"};"
		"</script>"

		/* Custom styles for AI-Sidekick - Base styles */
		"<style>"
		"  body { padding: 1rem; }"
		"  article { margin-bottom: 1rem; max-width: 90%; }"
		"  article[data-role='user'] { "
		"    margin-left: auto;"
		"    border-left: 4px solid var(--primary);"
		"    background: var(--card-background-color);"
		"    padding: 1rem;"
		"    border-radius: var(--border-radius);"
		"  }"
		"  article[data-role='ai'] { "
		"    border-left: 4px solid var(--secondary);"
		"    background: var(--card-background-color);"
		"    padding: 1rem;"
		"    border-radius: var(--border-radius);"
		"  }"
		"  article[data-role='error'] { "
		"    border-left: 4px solid #e53935;"
		"    background: var(--card-background-color);"
		"    padding: 1rem;"
		"    border-radius: var(--border-radius);"
		"  }"
		"  article header { "
		"    margin-bottom: 0.5rem;"
		"    display: flex;"
		"    justify-content: space-between;"
		"    align-items: center;"
		"  }"
		"  article header small { "
		"    color: var(--muted-color);"
		"    font-size: 0.8rem;"
		"  }"
		"  pre { position: relative; margin: 1rem 0; }"
		"  .copy-btn { "
		"    position: absolute;"
		"    top: 0.5rem;"
		"    right: 0.5rem;"
		"    padding: 0.25rem 0.5rem;"
		"    font-size: 0.75rem;"
		"    opacity: 0.7;"
		"    transition: opacity 0.2s;"
		"  }"
		"  .copy-btn:hover { opacity: 1; }"
		"  .message-content { word-wrap: break-word; text-align: left; }"
		"</style>");

	/* Load and inject custom theme CSS */
	gchar *theme_css = load_theme_css(css_theme);
	DBG_FMT_LOG("Loading theme: %s (CSS length: %zu)", css_theme ? css_theme : "NULL",
	            theme_css ? strlen(theme_css) : 0);
	if (theme_css && *theme_css)
	{
		g_string_append(header, "<style>");
		g_string_append(header, theme_css);
		g_string_append(header, "</style>");
		g_free(theme_css);
	}
	else
	{
		g_warning("No theme CSS loaded for: %s", css_theme ? css_theme : "NULL");
	}

	g_string_append(header,
		/* JavaScript enhancements */
		"<script>"
		"  document.addEventListener('DOMContentLoaded', () => {"
		"    // Apply syntax highlighting to all code blocks"
		"    hljs.highlightAll();"
		"    "
		"    // Add copy buttons to code blocks"
		"    document.querySelectorAll('pre code').forEach(block => {"
		"      const btn = document.createElement('button');"
		"      btn.className = 'outline secondary copy-btn';"
		"      btn.textContent = 'Copy';"
		"      btn.onclick = (e) => {"
		"        e.preventDefault();"
		"        navigator.clipboard.writeText(block.textContent).then(() => {"
		"          btn.textContent = 'Copied!';"
		"          setTimeout(() => btn.textContent = 'Copy', 2000);"
		"        });"
		"      };"
		"      block.parentElement.appendChild(btn);"
		"    });"
		"    "
		"    // Auto-scroll to bottom"
		"    window.scrollTo(0, document.body.scrollHeight);"
		"  });"
		"</script>"
		"</head><body>"
	);

	return header;
}

/* Professional markdown-to-HTML converter with table and footnote support */
gchar *markdown_to_html(const gchar *markdown_text)
{
	if (!markdown_text || !*markdown_text)
	{
		return g_strdup("");
	}

	gchar *html_output = NULL;
	gchar *enhanced_markdown = NULL;

	/* Step 1: Pre-process tables and footnotes if needed */
	if (footnote_processor_contains_footnotes(markdown_text) || markdown_contains_tables(markdown_text))
	{
		enhanced_markdown = markdown_to_html_with_tables(markdown_text, 0);
	}
	else
	{
		enhanced_markdown = g_strdup(markdown_text);
	}

#ifndef FULL_PRICE
	/* Use Discount library (same as markdown plugin in fast mode) */
	MMIOT *doc;
	char *mkd_html;

	doc = mkd_string(enhanced_markdown, strlen(enhanced_markdown), 0);
	if (doc)
	{
		mkd_compile(doc, 0);
		if (mkd_document(doc, &mkd_html) != EOF)
		{
			html_output = g_strdup(mkd_html);
		}
		mkd_cleanup(doc);
	}
#else
	/* Use PEG-markdown library (same as markdown plugin in GPL mode) */
	html_output = markdown_to_string((char*)enhanced_markdown,
	                                 EXT_SMART | EXT_FILTER_HTML,  /* Extensions */
	                                 HTML_FORMAT);                 /* Output format */
#endif

	g_free(enhanced_markdown);

	/* Fallback to empty string if processing failed */
	return html_output ? html_output : g_strdup("");
}
