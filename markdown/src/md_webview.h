/*
 * md_webview.h - A thin layer over the web engine of the Markdown preview:
 *                WebKitGTK (md_webview_webkit.c) or, on Windows, WebView2
 *                (md_webview_webview2.c)
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef MARKDOWN_MD_WEBVIEW_H
#define MARKDOWN_MD_WEBVIEW_H

#include <gtk/gtk.h>

G_BEGIN_DECLS

typedef enum
{
	MD_WEBVIEW_NAV_LINK,		/* a link was activated (by the user or a script) */
	MD_WEBVIEW_NAV_HISTORY,		/* reload, back or forward */
	MD_WEBVIEW_NAV_NEW_WINDOW,	/* a link to open in a new window */
	MD_WEBVIEW_NAV_OTHER		/* anything else, e.g. a script setting the
					 * location, or md_webview_load_html() */
} MdWebViewNavType;

typedef struct
{
	/* A message of the page script, posted with
	 * window.geanyMarkdownPost(string), which the backend defines */
	void (*message)(const gchar *message, gpointer user_data);
	/* Whether to let the page navigate to 'uri'.  'user_click': the user
	 * activated a link (with the mouse or keyboard), not a script */
	gboolean (*navigate)(const gchar *uri, MdWebViewNavType type, gboolean user_click,
		gpointer user_data);
	/* A load started, finished, or failed (e.g. replaced by another load,
	 * before that one starts) */
	void (*load_started)(gpointer user_data);
	void (*load_finished)(gpointer user_data);
	void (*load_failed)(const gchar *message, gpointer user_data);
	/* The process of the page terminated: the page is gone */
	void (*crashed)(gpointer user_data);
} MdWebViewCallbacks;

/**
 * Create the web view widget.  It scrolls by itself.
 * @param page_script Script run in each loaded page when its document is
 *        loaded (before the load finishes)
 * @param callbacks Callbacks (copied), each may be NULL
 * @param user_data Data of the callbacks
 * @return The widget
 */
GtkWidget *md_webview_new(const gchar *page_script, const MdWebViewCallbacks *callbacks,
	gpointer user_data);

/**
 * Load a page from HTML.
 * @param view A widget from md_webview_new()
 * @param html The HTML of the page
 * @param base_uri URI that relative URIs of the page are resolved against
 *        (file:// URI of a file in the document's directory)
 */
void md_webview_load_html(GtkWidget *view, const gchar *html, const gchar *base_uri);

/**
 * Run JavaScript in the page, asynchronously, ignoring its result.
 */
void md_webview_run_script(GtkWidget *view, const gchar *script);

/**
 * @param text Valid UTF-8
 * @return A JavaScript string literal of 'text', for md_webview_run_script()
 */
gchar *md_webview_js_string(const gchar *text);

G_END_DECLS

#endif /* MARKDOWN_MD_WEBVIEW_H */
