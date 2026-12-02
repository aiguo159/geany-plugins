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
	if (!theme_name || !*theme_name)
		return NULL;

	gchar *filename = g_strconcat(theme_name, ".css", NULL);
	gchar *path = NULL;

	/* 1. Try user's config directory first */
	if (geany_data && geany_data->app && geany_data->app->configdir)
	{
		path = g_build_filename(geany_data->app->configdir, "plugins",
		                        "ai-sidekick", "themes", filename, NULL);
		if (g_file_test(path, G_FILE_TEST_EXISTS))
		{
			g_free(filename);
			return path;
		}
		g_free(path);
	}

	/* 2. Try PLUGINDATADIR (defined by build system) */
#ifdef PLUGINDATADIR
	path = g_build_filename(PLUGINDATADIR, filename, NULL);
	if (g_file_test(path, G_FILE_TEST_EXISTS))
	{
		g_free(filename);
		return path;
	}
	g_free(path);
#endif

	/* 3. Try geany_data->app->datadir with both hyphen and underscore */
	if (geany_data && geany_data->app && geany_data->app->datadir)
	{
		path = g_build_filename(geany_data->app->datadir, "geany-plugins", "ai-sidekick", filename, NULL);
		if (g_file_test(path, G_FILE_TEST_EXISTS))
		{
			g_free(filename);
			return path;
		}
		g_free(path);

		path = g_build_filename(geany_data->app->datadir, "geany-plugins", "ai_sidekick", filename, NULL);
		if (g_file_test(path, G_FILE_TEST_EXISTS))
		{
			g_free(filename);
			return path;
		}
		g_free(path);
	}

	/* 4. Common installation directory fallbacks */
	const gchar *const sys_prefixes[] = {
		"/opt/share/geany-plugins/ai-sidekick",
		"/opt/share/geany-plugins/ai_sidekick",
		"/usr/local/share/geany-plugins/ai-sidekick",
		"/usr/share/geany-plugins/ai-sidekick",
		NULL
	};
	for (gint i = 0; sys_prefixes[i] != NULL; i++)
	{
		path = g_build_filename(sys_prefixes[i], filename, NULL);
		if (g_file_test(path, G_FILE_TEST_EXISTS))
		{
			g_free(filename);
			return path;
		}
		g_free(path);
	}

	/* 5. In-tree development/test fallbacks */
	path = g_build_filename("data", filename, NULL);
	if (g_file_test(path, G_FILE_TEST_EXISTS))
	{
		g_free(filename);
		return path;
	}
	g_free(path);

	path = g_build_filename("..", "data", filename, NULL);
	if (g_file_test(path, G_FILE_TEST_EXISTS))
	{
		g_free(filename);
		return path;
	}
	g_free(path);

	g_free(filename);
	return NULL;
}

/* Load CSS content from a theme file */
gchar *load_theme_css(const gchar *theme_name)
{
	if (!theme_name || !*theme_name)
		return g_strdup("");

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
	const gchar *data_theme = "auto";
	const gchar *hljs_style = "atom-one-dark";

	if (g_strcmp0(css_theme, "theme-dark") == 0)
	{
		data_theme = "dark";
		hljs_style = "atom-one-dark";
	}
	else if (g_strcmp0(css_theme, "theme-light") == 0)
	{
		data_theme = "light";
		hljs_style = "github";
	}
	else if (g_strcmp0(css_theme, "theme-custom") == 0)
	{
		if (g_strcmp0(last_system_theme, "theme-light") == 0)
		{
			data_theme = "light";
			hljs_style = "github";
		}
		else
		{
			data_theme = "dark";
			hljs_style = "atom-one-dark";
		}
	}

	GString *header = g_string_sized_new(4096);
	if (g_strcmp0(data_theme, "auto") == 0)
	{
		g_string_append(header, "<!DOCTYPE html><html><head>");
	}
	else
	{
		g_string_append_printf(header, "<!DOCTYPE html><html data-theme='%s'><head>", data_theme);
	}

	g_string_append(header,
		"<meta charset='utf-8'>"
		"<meta name='viewport' content='width=device-width, initial-scale=1'>"
		"<link rel='stylesheet' href='https://cdn.jsdelivr.net/npm/@picocss/pico@2/css/pico.min.css'>");

	g_string_append_printf(header,
		"<link rel='stylesheet' href='https://cdn.jsdelivr.net/gh/highlightjs/cdn-release@11/build/styles/%s.min.css'>",
		hljs_style);

	g_string_append(header,
		"<script src='https://cdn.jsdelivr.net/gh/highlightjs/cdn-release@11/build/highlight.min.js'></script>"

		/* MathJax for mathematical equations: the configuration must be set
		 * before MathJax loads */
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
		"<script src='https://cdn.jsdelivr.net/npm/mathjax@3/es5/tex-mml-chtml.js'></script>"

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
		"  article[data-role='system'] { "
		"    border-left: 4px solid #f5a97f;"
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
		"  /* Dancing dots animation */"
		"  .dancing-dots { display: inline-flex; align-items: center; margin-left: 8px; vertical-align: middle; }"
		"  .dancing-dots circle { fill: var(--primary, #3b82f6); animation: dancingDots 1.4s infinite ease-in-out both; }"
		"  .dancing-dots .dot1 { animation-delay: -0.32s; }"
		"  .dancing-dots .dot2 { animation-delay: -0.16s; }"
		"  .dancing-dots .dot3 { animation-delay: 0s; }"
		"  @keyframes dancingDots {"
		"    0%, 80%, 100% { transform: scale(0.3); opacity: 0.4; }"
		"    40% { transform: scale(1.0); opacity: 1.0; }"
		"  }"
		"  /* Stop and Cancel buttons */"
		"  .stop-btn { display: inline-flex; align-items: center; padding: 2px 8px; margin-left: 10px; font-size: 0.75rem; background: transparent; border: 1px solid var(--muted-color, #888); border-radius: 4px; color: inherit; cursor: pointer; }"
		"  .stop-btn:hover { background: #e53935; border-color: #e53935; color: #fff; }"
		"  .stop-btn .square-icon { display: inline-block; width: 7px; height: 7px; background-color: currentColor; margin-right: 4px; }"
		"  .queue-badge { display: inline-block; font-size: 0.7rem; padding: 1px 6px; margin-left: 8px; background: rgba(128,128,128,0.2); color: var(--muted-color, #888); border-radius: 10px; }"
		"  .cancel-queue-btn { display: inline-block; padding: 2px 8px; margin-left: 8px; font-size: 0.75rem; background: transparent; border: 1px solid var(--muted-color, #888); border-radius: 4px; cursor: pointer; color: var(--muted-color, #888); }"
		"  .cancel-queue-btn:hover { border-color: #e53935; color: #e53935; }"
		"  .aborted-badge { display: inline-block; color: #e53935; font-size: 0.75rem; margin-left: 8px; font-weight: 500; }"
		"  /* Thinking block styles */"
		"  .thinking-block { margin: 0.5rem 0 1rem 0; padding: 0.5rem 0.8rem; background: rgba(128, 128, 128, 0.08); border-left: 3px solid var(--muted-color, #888); border-radius: 4px; font-size: 0.9em; }"
		"  .thinking-block summary { cursor: pointer; font-weight: 600; color: var(--muted-color, #888); user-select: none; margin-bottom: 0.4rem; }"
		"  .thinking-content { font-style: italic; color: var(--muted-color, #888); white-space: pre-wrap; }"
		"  mjx-container[jax='CHTML'][display='true'] { margin: 0.5em 0 !important; }"
		"  .math-block { margin: 0.5em 0; }"
		"</style>");

	/* Load and inject custom theme CSS */
	const gchar *theme = (css_theme && *css_theme) ? css_theme : "theme-default";
	gchar *theme_css = load_theme_css(theme);
	DBG_FMT_LOG("Loading theme: %s (CSS length: %zu)", theme,
	            theme_css ? strlen(theme_css) : 0);
	if (theme_css && *theme_css)
	{
		g_string_append(header, "<style>");
		g_string_append(header, theme_css);
		g_string_append(header, "</style>");
		g_free(theme_css);
	}

	g_string_append(header,
		/* JavaScript enhancements and Bridge */
		"<script>"
		"window.chatBridge = {"
		"  stopAi: function(id) {"
		"    if (window.webkit && window.webkit.messageHandlers && window.webkit.messageHandlers.aiSidekick) {"
		"      window.webkit.messageHandlers.aiSidekick.postMessage(JSON.stringify({action: 'stop', id: id}));"
		"    }"
		"  },"
		"  cancelQueued: function(id) {"
		"    if (window.webkit && window.webkit.messageHandlers && window.webkit.messageHandlers.aiSidekick) {"
		"      window.webkit.messageHandlers.aiSidekick.postMessage(JSON.stringify({action: 'cancel', id: id}));"
		"    }"
		"  }"
		"};"
		"window.chatApp = {"
		"  appendUserMessage: function(id, textHtml, isQueued, timestamp) {"
		"    const article = document.createElement('article');"
		"    article.id = 'msg-' + id;"
		"    article.setAttribute('data-role', 'user');"
		"    let queuedBadge = isQueued ? '<span class=\"queue-badge\" id=\"badge-' + id + '\">Queued</span>' +"
		"      '<button class=\"cancel-queue-btn\" id=\"btn-cancel-' + id + '\" onclick=\"chatBridge.cancelQueued(\\'' + id + '\\')\">Cancel</button>' : '';"
		"    article.innerHTML = '<header><div><strong>You</strong>' + queuedBadge + '</div><small>' + (timestamp || '') + '</small></header>' +"
		"      '<div class=\"message-content\">' + (textHtml || '') + '</div>';"
		"    const target = document.body || document.documentElement;"
		"    if (target) {"
		"      target.appendChild(article);"
		"      chatApp.formatNewBlocks(article);"
		"      window.scrollTo(0, document.body ? document.body.scrollHeight : 0);"
		"    }"
		"  },"
		"  appendAiPlaceholder: function(id, timestamp, senderName) {"
		"    const article = document.createElement('article');"
		"    article.id = 'msg-' + id;"
		"    article.setAttribute('data-role', 'ai');"
		"    const dotsSvg = '<span class=\"dancing-dots\" id=\"dots-' + id + '\"><svg width=\"24\" height=\"12\" viewBox=\"0 0 24 12\"><circle class=\"dot dot1\" cx=\"4\" cy=\"6\" r=\"3\" /><circle class=\"dot dot2\" cx=\"12\" cy=\"6\" r=\"3\" /><circle class=\"dot dot3\" cx=\"20\" cy=\"6\" r=\"3\" /></svg></span>';"
		"    const stopBtn = '<button class=\"stop-btn\" id=\"btn-stop-' + id + '\" onclick=\"chatBridge.stopAi(\\'' + id + '\\')\" title=\"Stop\"><span class=\"square-icon\"></span>Stop</button>';"
		"    const label = senderName || 'AI Assistant';"
		"    article.innerHTML = '<header><div><strong>' + label + '</strong>' + dotsSvg + stopBtn + '</div><small>' + (timestamp || '') + '</small></header><div class=\"message-content\" id=\"content-' + id + '\"></div>';"
		"    const target = document.body || document.documentElement;"
		"    if (target) {"
		"      let userMsg = null;"
		"      if (id.startsWith('a_')) {"
		"        userMsg = document.getElementById('msg-u_' + id.substring(2));"
		"      } else if (id.startsWith('msg_')) {"
		"        const num = parseInt(id.substring(4), 10);"
		"        if (num > 1) {"
		"          userMsg = document.getElementById('msg-msg_' + (num - 1)) || document.getElementById('msg-' + (num - 1));"
		"        }"
		"      }"
		"      if (userMsg && userMsg.nextSibling) {"
		"        target.insertBefore(article, userMsg.nextSibling);"
		"      } else {"
		"        target.appendChild(article);"
		"      }"
		"      window.scrollTo(0, document.body ? document.body.scrollHeight : 0);"
		"    }"
		"  },"
		"  updateAiContent: function(id, chunkHtml) {"
		"    const content = document.getElementById('content-' + id);"
		"    if (content && chunkHtml !== undefined && chunkHtml !== null) {"
		"      content.innerHTML = chunkHtml;"
		"      window.scrollTo(0, document.body ? document.body.scrollHeight : 0);"
		"    }"
		"  },"
		"  finalizeAiMessage: function(id, fullHtml) {"
		"    const dots = document.getElementById('dots-' + id);"
		"    if (dots) dots.remove();"
		"    const stopBtn = document.getElementById('btn-stop-' + id);"
		"    if (stopBtn) stopBtn.remove();"
		"    const article = document.getElementById('msg-' + id);"
		"    if (article) {"
		"      const content = document.getElementById('content-' + id);"
		"      if (content && fullHtml !== undefined && fullHtml !== null && fullHtml !== '') {"
		"        content.innerHTML = fullHtml;"
		"      }"
		"      chatApp.formatNewBlocks(article);"
		"    }"
		"    window.scrollTo(0, document.body ? document.body.scrollHeight : 0);"
		"  },"
		"  abortAiMessage: function(id) {"
		"    const dots = document.getElementById('dots-' + id);"
		"    if (dots) dots.remove();"
		"    const stopBtn = document.getElementById('btn-stop-' + id);"
		"    if (stopBtn) stopBtn.remove();"
		"    const article = document.getElementById('msg-' + id);"
		"    if (article) {"
		"      const headerDiv = article.querySelector('header > div');"
		"      if (headerDiv && !headerDiv.querySelector('.aborted-badge')) {"
		"        const badge = document.createElement('span');"
		"        badge.className = 'aborted-badge';"
		"        badge.textContent = 'Aborted';"
		"        headerDiv.appendChild(badge);"
		"      }"
		"      chatApp.formatNewBlocks(article);"
		"    }"
		"  },"
		"  updateQueuedToActive: function(id) {"
		"    const badge = document.getElementById('badge-' + id);"
		"    if (badge) badge.remove();"
		"    const cancelBtn = document.getElementById('btn-cancel-' + id);"
		"    if (cancelBtn) cancelBtn.remove();"
		"  },"
		"  cancelQueuedMessage: function(id) {"
		"    const badge = document.getElementById('badge-' + id);"
		"    if (badge) {"
		"      badge.textContent = 'Cancelled';"
		"      badge.style.color = '#e53935';"
		"    }"
		"    const cancelBtn = document.getElementById('btn-cancel-' + id);"
		"    if (cancelBtn) cancelBtn.remove();"
		"  },"
		"  formatNewBlocks: function(container) {"
		"    if (window.hljs) {"
		"      container.querySelectorAll('pre code:not(.hljs)').forEach(block => {"
		"        hljs.highlightElement(block);"
		"        if (!block.parentElement.querySelector('.copy-btn')) {"
		"          const btn = document.createElement('button');"
		"          btn.className = 'outline secondary copy-btn';"
		"          btn.textContent = 'Copy';"
		"          btn.onclick = (e) => {"
		"            e.preventDefault();"
		"            navigator.clipboard.writeText(block.textContent).then(() => {"
		"              btn.textContent = 'Copied!';"
		"              setTimeout(() => btn.textContent = 'Copy', 2000);"
		"            });"
		"          };"
		"          block.parentElement.appendChild(btn);"
		"        }"
		"      });"
		"    }"
		"    if (window.MathJax && MathJax.typesetPromise) {"
		"      MathJax.typesetPromise([container]).catch(err => console.log('MathJax error:', err));"
		"    }"
		"  }"
		"};"
		"  document.addEventListener('DOMContentLoaded', () => {"
		"    hljs.highlightAll();"
		"    window.scrollTo(0, document.body.scrollHeight);"
		"  });"
		"</script>"
		"</head><body>"
	);

	/* Only the scripts above may run, not scripts in the messages */
	gchar *restricted = ai_sidekick_html_restrict_scripts(header->str);
	g_string_assign(header, restricted);
	g_free(restricted);
	return header;
}

gchar *ai_sidekick_html_restrict_scripts(const gchar *html)
{
	gchar *nonce = g_uuid_string_random();
	/* All scripts of the template carry the nonce, scripts they load (MathJax
	 * components) are trusted through 'strict-dynamic'.  The CDN is not
	 * trusted as a whole, it serves any package or repository; the paths of
	 * the libraries are for browsers without 'strict-dynamic' */
	gchar *csp = g_strdup_printf(
		"<meta http-equiv='Content-Security-Policy' content=\"script-src 'nonce-%s' 'strict-dynamic' "
		"https://cdn.jsdelivr.net/npm/mathjax@3/ https://cdn.jsdelivr.net/gh/highlightjs/cdn-release@11/; "
		"object-src 'none'; base-uri 'none'; form-action 'none'\">", nonce);
	gchar *nonce_attr = g_strdup_printf(" nonce='%s'", nonce);
	GString *out = g_string_sized_new(strlen(html) + 256);
	const gchar *p = html;
	const gchar *head = strstr(html, "<head>");

	if (head)
	{
		g_string_append_len(out, html, head + 6 - html);
		p = head + 6;
	}
	g_string_append(out, csp);
	/* "<script>" and "<script ...>" */
	for (const gchar *s; (s = strstr(p, "<script")) != NULL; p = s + 7)
	{
		g_string_append_len(out, p, s + 7 - p);
		if (s[7] == '>' || s[7] == ' ')
			g_string_append(out, nonce_attr);
	}
	g_string_append(out, p);

	g_free(nonce_attr);
	g_free(csp);
	g_free(nonce);
	return g_string_free(out, FALSE);
}

static gchar *render_convert_think_tags(const gchar *text)
{
	if (!text || !*text)
		return g_strdup("");

	if (!strstr(text, "<think>"))
		return g_strdup(text);

	GString *out = g_string_sized_new(strlen(text) + 128);
	const gchar *p = text;

	while (*p)
	{
		const gchar *t_start = strstr(p, "<think>");
		if (!t_start)
		{
			g_string_append(out, p);
			break;
		}

		if (t_start > p)
			g_string_append_len(out, p, t_start - p);

		const gchar *t_end = strstr(t_start + 7, "</think>");
		if (t_end)
		{
			g_string_append(out, "<details class=\"thinking-block\"><summary>🧠 Thinking Process</summary><div class=\"thinking-content\">");
			g_string_append_len(out, t_start + 7, t_end - (t_start + 7));
			g_string_append(out, "</div></details>");
			p = t_end + 8;
		}
		else
		{
			g_string_append(out, "<details class=\"thinking-block\"><summary>🧠 Thinking Process</summary><div class=\"thinking-content\">");
			g_string_append(out, t_start + 7);
			g_string_append(out, "</div></details>");
			break;
		}
	}

	return g_string_free(out, FALSE);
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

	gchar *think_converted = render_convert_think_tags(enhanced_markdown);
	g_free(enhanced_markdown);
	enhanced_markdown = think_converted;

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
	                                 EXT_SMART,                    /* Extensions */
	                                 HTML_FORMAT);                 /* Output format */
#endif

	g_free(enhanced_markdown);

	/* Fallback to empty string if processing failed */
	return html_output ? html_output : g_strdup("");
}
