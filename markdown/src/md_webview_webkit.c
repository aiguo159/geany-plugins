/*
 * md_webview_webkit.c - The web engine of the Markdown preview: WebKitGTK
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include <string.h>
#include <gtk/gtk.h>
#include <webkit2/webkit2.h>

#include "md_webview.h"

#define MESSAGE_HANDLER "geanyMarkdown"
#define BACKEND_KEY "md-webview-backend"

typedef struct
{
	MdWebViewCallbacks cb;
	gpointer user_data;
} Backend;

/* Defined before the page script: how it posts messages */
static const gchar post_function[] =
	"window.geanyMarkdownPost = function (message) {\n"
	"	window.webkit.messageHandlers." MESSAGE_HANDLER ".postMessage(message);\n"
	"};\n";

static void
on_script_message_received(WebKitUserContentManager *manager,
                           WebKitJavascriptResult   *result,
                           Backend                  *b)
{
	JSCValue *value = webkit_javascript_result_get_js_value(result);
	gchar *message;

	if (!b->cb.message || !jsc_value_is_string(value))
		return;
	message = jsc_value_to_string(value);
	b->cb.message(message, b->user_data);
	g_free(message);
}

static gboolean
on_decide_policy(WebKitWebView            *web_view,
                 WebKitPolicyDecision     *decision,
                 WebKitPolicyDecisionType  type,
                 Backend                  *b)
{
	WebKitNavigationAction *action;
	MdWebViewNavType nav;
	const gchar *uri;

	if (!b->cb.navigate || (type != WEBKIT_POLICY_DECISION_TYPE_NAVIGATION_ACTION &&
		type != WEBKIT_POLICY_DECISION_TYPE_NEW_WINDOW_ACTION))
		return FALSE;

	action = webkit_navigation_policy_decision_get_navigation_action(
		WEBKIT_NAVIGATION_POLICY_DECISION(decision));
	if (type == WEBKIT_POLICY_DECISION_TYPE_NEW_WINDOW_ACTION)
		nav = MD_WEBVIEW_NAV_NEW_WINDOW;
	else {
		switch (webkit_navigation_action_get_navigation_type(action)) {
			case WEBKIT_NAVIGATION_TYPE_RELOAD:
			case WEBKIT_NAVIGATION_TYPE_BACK_FORWARD:
				nav = MD_WEBVIEW_NAV_HISTORY;
				break;
			case WEBKIT_NAVIGATION_TYPE_LINK_CLICKED:
				nav = MD_WEBVIEW_NAV_LINK;
				break;
			default:
				nav = MD_WEBVIEW_NAV_OTHER;
				break;
		}
	}
	uri = webkit_uri_request_get_uri(webkit_navigation_action_get_request(action));

	/* Scripts can activate links too, but only with mouse button 0
	 * (keyboard activation and the context menu's Open Link have one) */
	if (!b->cb.navigate(uri, nav, webkit_navigation_action_get_mouse_button(action) != 0,
		b->user_data)) {
		webkit_policy_decision_ignore(decision);
		return TRUE;
	}
	return FALSE;
}

/* Remove the navigation items from the context menu: the page is not a
 * location that can be reloaded or gone back to.  Opening in a new window
 * and downloading are not supported either. */
static gboolean
on_context_menu(WebKitWebView       *web_view,
                WebKitContextMenu   *menu,
                GdkEvent            *event,
                WebKitHitTestResult *hit_test_result,
                Backend             *b)
{
	GList *items = g_list_copy(webkit_context_menu_get_items(menu));
	GList *node;

	for (node = items; node; node = node->next) {
		WebKitContextMenuItem *item = node->data;

		switch (webkit_context_menu_item_get_stock_action(item)) {
			case WEBKIT_CONTEXT_MENU_ACTION_GO_BACK:
			case WEBKIT_CONTEXT_MENU_ACTION_GO_FORWARD:
			case WEBKIT_CONTEXT_MENU_ACTION_STOP:
			case WEBKIT_CONTEXT_MENU_ACTION_RELOAD:
			case WEBKIT_CONTEXT_MENU_ACTION_OPEN_LINK_IN_NEW_WINDOW:
			case WEBKIT_CONTEXT_MENU_ACTION_DOWNLOAD_LINK_TO_DISK:
			case WEBKIT_CONTEXT_MENU_ACTION_OPEN_IMAGE_IN_NEW_WINDOW:
			case WEBKIT_CONTEXT_MENU_ACTION_DOWNLOAD_IMAGE_TO_DISK:
			case WEBKIT_CONTEXT_MENU_ACTION_OPEN_FRAME_IN_NEW_WINDOW:
			case WEBKIT_CONTEXT_MENU_ACTION_OPEN_VIDEO_IN_NEW_WINDOW:
			case WEBKIT_CONTEXT_MENU_ACTION_OPEN_AUDIO_IN_NEW_WINDOW:
			case WEBKIT_CONTEXT_MENU_ACTION_DOWNLOAD_VIDEO_TO_DISK:
			case WEBKIT_CONTEXT_MENU_ACTION_DOWNLOAD_AUDIO_TO_DISK:
				webkit_context_menu_remove(menu, item);
				break;
			default:
				break;
		}
	}
	g_list_free(items);
	return FALSE;
}

static void
on_load_changed(WebKitWebView *web_view, WebKitLoadEvent load_event, Backend *b)
{
	if (load_event == WEBKIT_LOAD_STARTED && b->cb.load_started)
		b->cb.load_started(b->user_data);
	else if (load_event == WEBKIT_LOAD_FINISHED && b->cb.load_finished)
		b->cb.load_finished(b->user_data);
}

static gboolean
on_load_failed(WebKitWebView *web_view, WebKitLoadEvent load_event,
               gchar *failing_uri, GError *error, Backend *b)
{
	if (b->cb.load_failed)
		b->cb.load_failed(error ? error->message : "", b->user_data);
	return FALSE;
}

static void
on_web_process_terminated(WebKitWebView                     *web_view,
                          WebKitWebProcessTerminationReason  reason,
                          Backend                           *b)
{
	if (b->cb.crashed)
		b->cb.crashed(b->user_data);
}

GtkWidget *
md_webview_new(const gchar *page_script, const MdWebViewCallbacks *callbacks, gpointer user_data)
{
	GtkWidget *view = webkit_web_view_new();
	WebKitUserContentManager *content_manager;
	Backend *b = g_new0(Backend, 1);

	b->cb = *callbacks;
	b->user_data = user_data;
	g_object_set_data_full(G_OBJECT(view), BACKEND_KEY, b, g_free);

	content_manager = webkit_web_view_get_user_content_manager(WEBKIT_WEB_VIEW(view));
	if (content_manager) {
		gchar *script_text = g_strconcat(post_function, page_script ? page_script : "", NULL);
		WebKitUserScript *script = webkit_user_script_new(script_text,
			WEBKIT_USER_CONTENT_INJECT_TOP_FRAME, WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_END,
			NULL, NULL);

		webkit_user_content_manager_add_script(content_manager, script);
		webkit_user_script_unref(script);
		g_free(script_text);

		webkit_user_content_manager_register_script_message_handler(content_manager,
			MESSAGE_HANDLER);
		g_signal_connect(content_manager, "script-message-received::" MESSAGE_HANDLER,
			G_CALLBACK(on_script_message_received), b);
	}

	g_signal_connect(view, "decide-policy", G_CALLBACK(on_decide_policy), b);
	g_signal_connect(view, "context-menu", G_CALLBACK(on_context_menu), b);
	g_signal_connect(view, "load-changed", G_CALLBACK(on_load_changed), b);
	g_signal_connect(view, "load-failed", G_CALLBACK(on_load_failed), b);
	g_signal_connect(view, "web-process-terminated", G_CALLBACK(on_web_process_terminated), b);

	return view;
}

void
md_webview_load_html(GtkWidget *view, const gchar *html, const gchar *base_uri)
{
	webkit_web_view_load_html(WEBKIT_WEB_VIEW(view), html, base_uri);
}

void
md_webview_run_script(GtkWidget *view, const gchar *script)
{
	webkit_web_view_evaluate_javascript(WEBKIT_WEB_VIEW(view), script, -1,
		NULL, NULL, NULL, NULL, NULL);
}
