/*
 * md_webview_webview2.c - The web engine of the Markdown preview on Windows:
 *                         Microsoft Edge WebView2
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * WebView2.h is of the WebView2 SDK (NuGet package Microsoft.Web.WebView2,
 * see build/ci_mingw64_geany_plugins.sh); its WebView2Loader.dll is
 * installed with the plugin and loaded at run time, and runs
 * the WebView2 Runtime of Windows.  The web view lives in a native child
 * window of the widget.
 *
 * Pages are written to files (UTF-8, with a BOM) in a private folder of the
 * web view that it serves as https://<page host>/ (no size limit as with
 * NavigateToString()), with a <base> for the document on https://DOC_HOST/,
 * which serves the root (drive) of the document's folder, so that its
 * relative URIs (images, also ../) work.  The page and the document's files
 * are of different origins, and the hosts deny requests that need CORS: the
 * scripts of the page can show the files (as images...), not read them.  A
 * page from DOC_HOST could read the whole drive: nothing from there is
 * loaded as a page (top level navigations, frames are cancelled, objects
 * blocked by the page's Content-Security-Policy).  Each page gets a page
 * host of its own (a new origin in PAGE_DOMAIN, the same site, which shares
 * the cache): the scripts of a document cannot read the pages of others
 * (the base URI of the viewer is the same for the documents of a folder).
 * No permissions (camera, location...) are given.  The URIs of the navigations
 * are mapped back to file:// URIs for the callbacks.
 *
 * WebView2 does not tell links the user clicked from scripts opening links
 * in click handlers: the script of the backend in the page reports user
 * clicks on links with a token that the document's scripts do not know,
 * other navigations count as not clicked by the user.
 */

#define COBJMACROS
#include <string.h>
#include <windows.h>
#include <glib/gstdio.h>
#include <gtk/gtk.h>
#include <gdk/gdkwin32.h>
#include "WebView2.h"

#include "md_webview.h"

#define BACKEND_KEY "md-webview-backend"
#define PAGE_DOMAIN "geany-preview.invalid"	/* of the page hosts */
#define DOC_HOST "geany-document.invalid"
#define DOC_PREFIX "https://" DOC_HOST "/"

typedef HRESULT (STDAPICALLTYPE *CreateEnvironmentFunc)(PCWSTR browser_folder,
	PCWSTR user_data_folder, ICoreWebView2EnvironmentOptions *options,
	ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler *handler);

typedef struct Backend
{
	gint refs;
	gboolean alive;			/* the widget exists */
	GtkWidget *box;			/* the widget: area, or the error label */
	GtkWidget *area;		/* its native window holds the web view */
	MdWebViewCallbacks cb;
	gpointer user_data;
	gchar *page_script;		/* the page script, as run by the web view */

	ICoreWebView2Environment *env;
	ICoreWebView2Controller *controller;
	ICoreWebView2 *webview;
	gboolean creating;		/* environment or controller being created */
	HWND creating_hwnd;		/* native window of the controller being created */
	gboolean ready;			/* web view set up, page script added */
	gboolean had_page;		/* a page was loaded into the web view */

	gchar *pending_html;		/* page to load once ready */
	gchar *pending_base_uri;

	gchar *token;			/* of the link clicks the page script reports */
	gchar *page_dir;		/* served as the page host, of this web view */
	guint page_serial;
	gchar *page_host;		/* of the page (NULL: none yet) */
	gchar *page_prefix;		/* https://<page_host>/ */
	guint host_serial;
	gchar *doc_root;		/* root of the document's folder, served as DOC_HOST */
	gchar *doc_root_uri;		/* its file:// URI, with a final / */
	gchar *doc_base;		/* the <base> of the page, on DOC_HOST */
	gchar *base_uri;		/* of the loaded page */
	gchar *own_nav_uri;		/* of the last md_webview_load_html(), until it starts */
	UINT64 own_nav_id;		/* its navigation */
} Backend;

static Backend *backend_ref(Backend *b)
{
	b->refs++;
	return b;
}

static void backend_unref(Backend *b)
{
	if (--b->refs > 0)
		return;
	g_free(b->page_script);
	g_free(b->token);
	g_free(b->pending_html);
	g_free(b->pending_base_uri);
	g_free(b->page_dir);
	g_free(b->page_host);
	g_free(b->page_prefix);
	g_free(b->doc_root);
	g_free(b->doc_root_uri);
	g_free(b->doc_base);
	g_free(b->base_uri);
	g_free(b->own_nav_uri);
	g_free(b);
}

static gunichar2 *to_utf16(const gchar *s)
{
	return g_utf8_to_utf16(s ? s : "", -1, NULL, NULL, NULL);
}

/* A string the web view allocated (CoTaskMemAlloc()), freed */
static gchar *take_utf16(LPWSTR s)
{
	gchar *utf8 = s ? g_utf16_to_utf8((const gunichar2 *) s, -1, NULL, NULL, NULL) : NULL;

	if (s)
		CoTaskMemFree(s);
	return utf8 ? utf8 : g_strdup("");
}

/* -------------------------------------------------------------------------
 * COM handler objects: IUnknown and Invoke().  Each holds a reference to
 * the backend, whose 'alive' tells whether the widget still exists.
 * ---------------------------------------------------------------------- */

typedef struct
{
	const void *vtbl;
	LONG refs;
	Backend *b;
} Handler;

static ULONG handler_add_ref(Handler *h)
{
	return (ULONG) InterlockedIncrement(&h->refs);
}

static ULONG handler_release(Handler *h)
{
	LONG refs = InterlockedDecrement(&h->refs);

	if (refs == 0) {
		backend_unref(h->b);
		g_free(h);
	}
	return (ULONG) refs;
}

static gpointer handler_new(const void *vtbl, Backend *b)
{
	Handler *h = g_new0(Handler, 1);

	h->vtbl = vtbl;
	h->refs = 1;
	h->b = backend_ref(b);
	return h;
}

/* The IUnknown methods and the vtable 'name'_vtbl of a handler interface */
#define DEFINE_NAMED_HANDLER(Iface, name, invoke) \
	static HRESULT STDMETHODCALLTYPE name##_query_interface(Iface *This, REFIID riid, void **out) \
	{ \
		if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_##Iface)) { \
			*out = This; \
			handler_add_ref((Handler *) This); \
			return S_OK; \
		} \
		*out = NULL; \
		return E_NOINTERFACE; \
	} \
	static ULONG STDMETHODCALLTYPE name##_add_ref(Iface *This) \
	{ \
		return handler_add_ref((Handler *) This); \
	} \
	static ULONG STDMETHODCALLTYPE name##_release(Iface *This) \
	{ \
		return handler_release((Handler *) This); \
	} \
	static Iface##Vtbl name##_vtbl = { \
		name##_query_interface, name##_add_ref, name##_release, invoke \
	};
#define DEFINE_HANDLER(Iface, invoke) DEFINE_NAMED_HANDLER(Iface, Iface, invoke)

#define HANDLER_BACKEND(This) (((Handler *) (This))->b)

static void create_controller(Backend *b);
static void load_now(Backend *b, const gchar *html, const gchar *base_uri);
static void run_script(Backend *b, const gchar *script);

/* -------------------------------------------------------------------------
 * Events of the web view
 * ---------------------------------------------------------------------- */

/* Whether the URIs 'a' and 'b' (up to 'b_len') are the same but for the
 * escaping (of GLib and of the web view) */
static gboolean same_uri(const gchar *a, const gchar *b, gsize b_len)
{
	gchar *b_part = g_strndup(b, b_len);
	gchar *a_raw = g_uri_unescape_string(a, NULL), *b_raw = g_uri_unescape_string(b_part, NULL);
	gboolean same = a_raw && b_raw && strcmp(a_raw, b_raw) == 0;

	g_free(b_raw);
	g_free(a_raw);
	g_free(b_part);
	return same;
}

/* A URI of the page as the viewer knows it: file:// for the files on
 * DOC_HOST, exactly the base URI for the document and the page itself */
static gchar *map_uri(Backend *b, const gchar *uri)
{
	const gchar *fragment = strchr(uri, '#');

	if (b->doc_root_uri && g_str_has_prefix(uri, DOC_PREFIX)) {
		const gchar *rest = uri + strlen(DOC_PREFIX);
		gchar *mapped = g_strconcat(b->doc_root_uri, rest, NULL);

		if (b->base_uri && same_uri(b->base_uri, mapped,
			strlen(b->doc_root_uri) + (fragment ? (gsize) (fragment - rest) : strlen(rest)))) {
			g_free(mapped);
			mapped = g_strconcat(b->base_uri, fragment ? fragment : "", NULL);
		}
		return mapped;
	}
	if (b->base_uri && b->page_prefix && g_str_has_prefix(uri, b->page_prefix))
		return g_strconcat(b->base_uri, fragment ? fragment : "", NULL);
	return g_strdup(uri);
}

/* Whether 'uri' is on a page host or DOC_HOST (both map http and https) */
static gboolean is_local_host(const gchar *uri)
{
	const gchar *p = strstr(uri, "://"), *host, *end;
	gsize len;

	if (!p || (p - uri != 4 && p - uri != 5) ||
		(g_ascii_strncasecmp(uri, "http:", 5) != 0 && g_ascii_strncasecmp(uri, "https:", 6) != 0))
		return FALSE;
	host = p + 3;
	end = host + strcspn(host, "/?#");
	/* Without user info and port */
	for (p = host; p < end; p++) {
		if (*p == '@')
			host = p + 1;
	}
	for (p = host; p < end && *p != ':'; p++)
		;
	len = p - host;
	if (len == strlen(DOC_HOST) && g_ascii_strncasecmp(host, DOC_HOST, len) == 0)
		return TRUE;
	/* PAGE_DOMAIN, or a host in it */
	return (len == strlen(PAGE_DOMAIN) || (len > strlen(PAGE_DOMAIN) && p[-strlen(PAGE_DOMAIN) - 1] == '.')) &&
		g_ascii_strncasecmp(p - strlen(PAGE_DOMAIN), PAGE_DOMAIN, strlen(PAGE_DOMAIN)) == 0;
}

/* Scroll to the element of a fragment of the page */
static void scroll_to_fragment(Backend *b, const gchar *fragment)
{
	gchar *id = md_webview_js_string(fragment);
	gchar *script = g_strconcat("(function (id) {\n"
		"	try {\n"
		"		id = decodeURIComponent(id);\n"
		"	} catch (e) {\n"
		"	}\n"
		"	var target = document.getElementById(id) || document.getElementsByName(id)[0];\n"
		"	if (target)\n"
		"		target.scrollIntoView({ block: 'start' });\n"
		"})(", id, ");", NULL);

	run_script(b, script);
	g_free(script);
	g_free(id);
}

/* Ask the viewer whether to let the web view navigate to 'uri'.  A link to
 * a fragment of the page itself that it allows is scrolled to here: the web
 * view would load the document from DOC_HOST.  Nothing on a page host or
 * DOC_HOST is loaded as a page (see the start). */
static gboolean decide_navigation(Backend *b, const gchar *uri, MdWebViewNavType type, gboolean user)
{
	gchar *mapped = map_uri(b, uri);
	const gchar *hash = strchr(mapped, '#');
	gboolean allow = !b->cb.navigate || b->cb.navigate(mapped, type, user, b->user_data);

	if (allow && hash && b->base_uri && strlen(b->base_uri) == (gsize) (hash - mapped) &&
		strncmp(mapped, b->base_uri, hash - mapped) == 0) {
		scroll_to_fragment(b, hash + 1);
		allow = FALSE;
	}
	g_free(mapped);
	return allow && !is_local_host(uri);
}

/* Messages of the page script, and "\x01link=<token>=<uri>" of a link the
 * user clicked from the backend's script (see script_head) */
static HRESULT STDMETHODCALLTYPE on_web_message(ICoreWebView2WebMessageReceivedEventHandler *This,
	ICoreWebView2 *sender, ICoreWebView2WebMessageReceivedEventArgs *args)
{
	Backend *b = HANDLER_BACKEND(This);
	LPWSTR message_w = NULL;
	gchar *message;

	if (!b->alive ||
		FAILED(ICoreWebView2WebMessageReceivedEventArgs_TryGetWebMessageAsString(args, &message_w)))
		return S_OK;
	message = take_utf16(message_w);
	if (message[0] == '\x01') {
		const gchar *link = message + 1;
		gsize n = strlen(b->token);

		if (g_str_has_prefix(link, "link=") && strncmp(link + 5, b->token, n) == 0 &&
			link[5 + n] == '=')
			decide_navigation(b, link + 6 + n, MD_WEBVIEW_NAV_LINK, TRUE);
	} else if (b->cb.message)
		b->cb.message(message, b->user_data);
	g_free(message);
	return S_OK;
}
DEFINE_HANDLER(ICoreWebView2WebMessageReceivedEventHandler, on_web_message)

static HRESULT STDMETHODCALLTYPE on_navigation_starting(ICoreWebView2NavigationStartingEventHandler *This,
	ICoreWebView2 *sender, ICoreWebView2NavigationStartingEventArgs *args)
{
	Backend *b = HANDLER_BACKEND(This);
	ICoreWebView2NavigationStartingEventArgs3 *args3 = NULL;
	MdWebViewNavType type = MD_WEBVIEW_NAV_LINK;
	LPWSTR uri_w = NULL;
	UINT64 id = 0;
	gchar *uri;

	if (!b->alive)
		return S_OK;
	ICoreWebView2NavigationStartingEventArgs_get_Uri(args, &uri_w);
	ICoreWebView2NavigationStartingEventArgs_get_NavigationId(args, &id);
	uri = take_utf16(uri_w);

	/* The load of md_webview_load_html() (each has its own URI); not
	 * others of the pages (reload, back, forward, a replaced load) */
	if (b->own_nav_uri && strcmp(uri, b->own_nav_uri) == 0) {
		g_free(b->own_nav_uri);
		b->own_nav_uri = NULL;
		b->own_nav_id = id;
		if (b->cb.load_started)
			b->cb.load_started(b->user_data);
		g_free(uri);
		return S_OK;
	}

	if (SUCCEEDED(ICoreWebView2NavigationStartingEventArgs_QueryInterface(args,
		&IID_ICoreWebView2NavigationStartingEventArgs3, (void **) &args3))) {
		COREWEBVIEW2_NAVIGATION_KIND kind = COREWEBVIEW2_NAVIGATION_KIND_NEW_DOCUMENT;

		ICoreWebView2NavigationStartingEventArgs3_get_NavigationKind(args3, &kind);
		ICoreWebView2NavigationStartingEventArgs3_Release(args3);
		if (kind == COREWEBVIEW2_NAVIGATION_KIND_RELOAD ||
			kind == COREWEBVIEW2_NAVIGATION_KIND_BACK_OR_FORWARD)
			type = MD_WEBVIEW_NAV_HISTORY;
	}
	/* Other navigations: links, not clicked by the user (those come as
	 * messages and do not navigate) */
	if (!decide_navigation(b, uri, type, FALSE))
		ICoreWebView2NavigationStartingEventArgs_put_Cancel(args, TRUE);
	g_free(uri);
	return S_OK;
}
DEFINE_HANDLER(ICoreWebView2NavigationStartingEventHandler, on_navigation_starting)

/* Frames: not from a page host or DOC_HOST (see the start) */
static HRESULT STDMETHODCALLTYPE on_frame_navigation_starting(ICoreWebView2NavigationStartingEventHandler *This,
	ICoreWebView2 *sender, ICoreWebView2NavigationStartingEventArgs *args)
{
	LPWSTR uri_w = NULL;
	gchar *uri;

	ICoreWebView2NavigationStartingEventArgs_get_Uri(args, &uri_w);
	uri = take_utf16(uri_w);
	if (is_local_host(uri))
		ICoreWebView2NavigationStartingEventArgs_put_Cancel(args, TRUE);
	g_free(uri);
	return S_OK;
}
DEFINE_NAMED_HANDLER(ICoreWebView2NavigationStartingEventHandler, frame_navigation_starting,
	on_frame_navigation_starting)

static HRESULT STDMETHODCALLTYPE on_navigation_completed(ICoreWebView2NavigationCompletedEventHandler *This,
	ICoreWebView2 *sender, ICoreWebView2NavigationCompletedEventArgs *args)
{
	Backend *b = HANDLER_BACKEND(This);
	BOOL success = FALSE;
	UINT64 id = 0;

	ICoreWebView2NavigationCompletedEventArgs_get_NavigationId(args, &id);
	/* Only the page's own load: not one it replaced */
	if (!b->alive || id != b->own_nav_id)
		return S_OK;
	ICoreWebView2NavigationCompletedEventArgs_get_IsSuccess(args, &success);
	if (success) {
		if (b->cb.load_finished)
			b->cb.load_finished(b->user_data);
	} else if (b->cb.load_failed) {
		COREWEBVIEW2_WEB_ERROR_STATUS status = COREWEBVIEW2_WEB_ERROR_STATUS_UNKNOWN;
		gchar *message;

		ICoreWebView2NavigationCompletedEventArgs_get_WebErrorStatus(args, &status);
		message = g_strdup_printf("WebView2 navigation failed (%d)", (gint) status);
		b->cb.load_failed(message, b->user_data);
		g_free(message);
	}
	return S_OK;
}
DEFINE_HANDLER(ICoreWebView2NavigationCompletedEventHandler, on_navigation_completed)

/* No new windows: a link to open in one is for the viewer (not clicked by
 * the user, see on_navigation_starting()) */
static HRESULT STDMETHODCALLTYPE on_new_window(ICoreWebView2NewWindowRequestedEventHandler *This,
	ICoreWebView2 *sender, ICoreWebView2NewWindowRequestedEventArgs *args)
{
	Backend *b = HANDLER_BACKEND(This);
	LPWSTR uri_w = NULL;
	gchar *uri;

	ICoreWebView2NewWindowRequestedEventArgs_put_Handled(args, TRUE);
	if (!b->alive)
		return S_OK;
	ICoreWebView2NewWindowRequestedEventArgs_get_Uri(args, &uri_w);
	uri = take_utf16(uri_w);
	decide_navigation(b, uri, MD_WEBVIEW_NAV_NEW_WINDOW, FALSE);
	g_free(uri);
	return S_OK;
}
DEFINE_HANDLER(ICoreWebView2NewWindowRequestedEventHandler, on_new_window)

/* No downloads (e.g. of a link that a script activates) */
static HRESULT STDMETHODCALLTYPE on_download_starting(ICoreWebView2DownloadStartingEventHandler *This,
	ICoreWebView2 *sender, ICoreWebView2DownloadStartingEventArgs *args)
{
	ICoreWebView2DownloadStartingEventArgs_put_Cancel(args, TRUE);
	return S_OK;
}
DEFINE_HANDLER(ICoreWebView2DownloadStartingEventHandler, on_download_starting)

/* No permissions (camera, microphone, location, notifications, clipboard
 * reading...): the document's scripts would ask the user for them */
static HRESULT STDMETHODCALLTYPE on_permission_requested(ICoreWebView2PermissionRequestedEventHandler *This,
	ICoreWebView2 *sender, ICoreWebView2PermissionRequestedEventArgs *args)
{
	ICoreWebView2PermissionRequestedEventArgs_put_State(args, COREWEBVIEW2_PERMISSION_STATE_DENY);
	return S_OK;
}
DEFINE_HANDLER(ICoreWebView2PermissionRequestedEventHandler, on_permission_requested)

static void release_webview(Backend *b)
{
	b->ready = FALSE;
	if (b->webview) {
		ICoreWebView2_Release(b->webview);
		b->webview = NULL;
	}
	if (b->controller) {
		ICoreWebView2Controller_Close(b->controller);
		ICoreWebView2Controller_Release(b->controller);
		b->controller = NULL;
	}
}

/* The page is gone: the viewer loads it again */
static void page_gone(Backend *b)
{
	if (b->had_page && b->cb.crashed) {
		b->had_page = FALSE;
		b->cb.crashed(b->user_data);
	}
}

static HRESULT STDMETHODCALLTYPE on_process_failed(ICoreWebView2ProcessFailedEventHandler *This,
	ICoreWebView2 *sender, ICoreWebView2ProcessFailedEventArgs *args)
{
	Backend *b = HANDLER_BACKEND(This);
	COREWEBVIEW2_PROCESS_FAILED_KIND kind = COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_EXITED;

	if (!b->alive)
		return S_OK;
	ICoreWebView2ProcessFailedEventArgs_get_ProcessFailedKind(args, &kind);
	if (kind == COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED) {
		/* The web view is gone: a new one, in a new environment */
		release_webview(b);
		if (b->env) {
			ICoreWebView2Environment_Release(b->env);
			b->env = NULL;
		}
		if (gtk_widget_get_realized(b->area))
			create_controller(b);
		page_gone(b);
	} else if (kind == COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_EXITED)
		page_gone(b);
	return S_OK;
}
DEFINE_HANDLER(ICoreWebView2ProcessFailedEventHandler, on_process_failed)

static HRESULT STDMETHODCALLTYPE on_script_executed(ICoreWebView2ExecuteScriptCompletedHandler *This,
	HRESULT error, LPCWSTR result)
{
	return S_OK;
}
DEFINE_HANDLER(ICoreWebView2ExecuteScriptCompletedHandler, on_script_executed)

/* -------------------------------------------------------------------------
 * Creation of the web view
 * ---------------------------------------------------------------------- */

static void show_error(Backend *b, const gchar *message)
{
	GtkWidget *label;

	g_warning("Markdown preview: %s", message);
	if (!b->alive)
		return;
	gtk_widget_hide(b->area);
	label = gtk_label_new(message);
	gtk_label_set_line_wrap(GTK_LABEL(label), TRUE);
	gtk_box_pack_start(GTK_BOX(b->box), label, TRUE, TRUE, 0);
	gtk_widget_show(label);
}

static void update_bounds(Backend *b)
{
	GtkAllocation alloc;
	gint scale;
	RECT bounds;

	if (!b->controller)
		return;
	gtk_widget_get_allocation(b->area, &alloc);
	scale = gtk_widget_get_scale_factor(b->area);
	bounds.left = 0;
	bounds.top = 0;
	bounds.right = alloc.width * scale;
	bounds.bottom = alloc.height * scale;
	ICoreWebView2Controller_put_Bounds(b->controller, bounds);
}

static HRESULT STDMETHODCALLTYPE on_script_added(ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler *This,
	HRESULT error, LPCWSTR id)
{
	Backend *b = HANDLER_BACKEND(This);

	if (!b->alive || !b->webview)
		return S_OK;
	if (FAILED(error))
		g_warning("Markdown preview: adding the page script failed (0x%lx)", (unsigned long) error);
	/* Pages load with the script from now on */
	b->ready = TRUE;
	if (b->pending_html) {
		gchar *html = b->pending_html, *base_uri = b->pending_base_uri;

		b->pending_html = b->pending_base_uri = NULL;
		load_now(b, html, base_uri);
		g_free(html);
		g_free(base_uri);
	}
	return S_OK;
}
DEFINE_HANDLER(ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler, on_script_added)

static void set_up_webview(Backend *b)
{
	ICoreWebView2Settings *settings = NULL;
	ICoreWebView2Settings3 *settings3 = NULL;
	ICoreWebView2_3 *webview3 = NULL;
	ICoreWebView2_4 *webview4 = NULL;
	EventRegistrationToken token;
	gpointer h;
	gunichar2 *w;

	if (SUCCEEDED(ICoreWebView2_get_Settings(b->webview, &settings))) {
		ICoreWebView2Settings_put_AreDevToolsEnabled(settings, FALSE);
		ICoreWebView2Settings_put_IsStatusBarEnabled(settings, FALSE);
		/* No keys of the browser (reload, back, find, print...), as with
		 * WebKit; editing keys (copy...) stay */
		if (SUCCEEDED(ICoreWebView2Settings_QueryInterface(settings, &IID_ICoreWebView2Settings3,
			(void **) &settings3))) {
			ICoreWebView2Settings3_put_AreBrowserAcceleratorKeysEnabled(settings3, FALSE);
			ICoreWebView2Settings3_Release(settings3);
		}
		ICoreWebView2Settings_Release(settings);
	}

	if (SUCCEEDED(ICoreWebView2_QueryInterface(b->webview, &IID_ICoreWebView2_3, (void **) &webview3)))
		ICoreWebView2_3_Release(webview3);
	else
		g_warning("Markdown preview: the WebView2 Runtime is too old (no ICoreWebView2_3)");
	/* The folder of the pages and the document's folder are mapped with
	 * the first page */
	g_free(b->doc_root);
	b->doc_root = NULL;

	h = handler_new(&ICoreWebView2WebMessageReceivedEventHandler_vtbl, b);
	ICoreWebView2_add_WebMessageReceived(b->webview, h, &token);
	ICoreWebView2WebMessageReceivedEventHandler_Release((ICoreWebView2WebMessageReceivedEventHandler *) h);
	h = handler_new(&ICoreWebView2NavigationStartingEventHandler_vtbl, b);
	ICoreWebView2_add_NavigationStarting(b->webview, h, &token);
	ICoreWebView2NavigationStartingEventHandler_Release((ICoreWebView2NavigationStartingEventHandler *) h);
	h = handler_new(&frame_navigation_starting_vtbl, b);
	ICoreWebView2_add_FrameNavigationStarting(b->webview, h, &token);
	ICoreWebView2NavigationStartingEventHandler_Release((ICoreWebView2NavigationStartingEventHandler *) h);
	h = handler_new(&ICoreWebView2NavigationCompletedEventHandler_vtbl, b);
	ICoreWebView2_add_NavigationCompleted(b->webview, h, &token);
	ICoreWebView2NavigationCompletedEventHandler_Release((ICoreWebView2NavigationCompletedEventHandler *) h);
	h = handler_new(&ICoreWebView2NewWindowRequestedEventHandler_vtbl, b);
	ICoreWebView2_add_NewWindowRequested(b->webview, h, &token);
	ICoreWebView2NewWindowRequestedEventHandler_Release((ICoreWebView2NewWindowRequestedEventHandler *) h);
	h = handler_new(&ICoreWebView2ProcessFailedEventHandler_vtbl, b);
	ICoreWebView2_add_ProcessFailed(b->webview, h, &token);
	ICoreWebView2ProcessFailedEventHandler_Release((ICoreWebView2ProcessFailedEventHandler *) h);
	h = handler_new(&ICoreWebView2PermissionRequestedEventHandler_vtbl, b);
	ICoreWebView2_add_PermissionRequested(b->webview, h, &token);
	ICoreWebView2PermissionRequestedEventHandler_Release((ICoreWebView2PermissionRequestedEventHandler *) h);
	if (SUCCEEDED(ICoreWebView2_QueryInterface(b->webview, &IID_ICoreWebView2_4, (void **) &webview4))) {
		h = handler_new(&ICoreWebView2DownloadStartingEventHandler_vtbl, b);
		ICoreWebView2_4_add_DownloadStarting(webview4, h, &token);
		ICoreWebView2DownloadStartingEventHandler_Release((ICoreWebView2DownloadStartingEventHandler *) h);
		ICoreWebView2_4_Release(webview4);
	}

	w = to_utf16(b->page_script);
	h = handler_new(&ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler_vtbl, b);
	ICoreWebView2_AddScriptToExecuteOnDocumentCreated(b->webview, w, h);
	ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler_Release(
		(ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler *) h);
	g_free(w);
}

static HRESULT STDMETHODCALLTYPE on_controller_created(ICoreWebView2CreateCoreWebView2ControllerCompletedHandler *This,
	HRESULT error, ICoreWebView2Controller *controller)
{
	Backend *b = HANDLER_BACKEND(This);

	b->creating = FALSE;
	{
		HWND current = b->alive && gtk_widget_get_realized(b->area) ?
			gdk_win32_window_get_handle(gtk_widget_get_window(b->area)) : NULL;

		if (!current || current != b->creating_hwnd) {
			/* Too late, or for a native window that is gone (whether it
			 * failed or not): one for the current window, if any */
			if (SUCCEEDED(error) && controller)
				ICoreWebView2Controller_Close(controller);
			if (current)
				create_controller(b);
			return S_OK;
		}
	}
	if (FAILED(error) || !controller) {
		gchar *message = g_strdup_printf("creating the WebView2 web view failed (0x%lx)",
			(unsigned long) error);
		show_error(b, message);
		g_free(message);
		return S_OK;
	}

	ICoreWebView2Controller_AddRef(controller);
	b->controller = controller;
	if (FAILED(ICoreWebView2Controller_get_CoreWebView2(controller, &b->webview))) {
		release_webview(b);
		show_error(b, "creating the WebView2 web view failed");
		return S_OK;
	}
	update_bounds(b);
	ICoreWebView2Controller_put_IsVisible(controller, gtk_widget_get_mapped(b->area));
	set_up_webview(b);
	return S_OK;
}
DEFINE_HANDLER(ICoreWebView2CreateCoreWebView2ControllerCompletedHandler, on_controller_created)

static HRESULT STDMETHODCALLTYPE on_environment_created(ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler *This,
	HRESULT error, ICoreWebView2Environment *env)
{
	Backend *b = HANDLER_BACKEND(This);

	b->creating = FALSE;
	if (FAILED(error) || !env) {
		gchar *message = g_strdup_printf("the WebView2 Runtime is not available (0x%lx): "
			"install it from https://developer.microsoft.com/microsoft-edge/webview2/",
			(unsigned long) error);
		show_error(b, message);
		g_free(message);
		return S_OK;
	}
	if (!b->alive)
		return S_OK;
	ICoreWebView2Environment_AddRef(env);
	b->env = env;
	if (gtk_widget_get_realized(b->area))
		create_controller(b);
	return S_OK;
}
DEFINE_HANDLER(ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler, on_environment_created)

static void create_environment(Backend *b)
{
	static CreateEnvironmentFunc create_env = NULL;
	gchar *data_dir;
	gunichar2 *data_dir_w;
	gpointer h;
	HRESULT hr;

	if (!create_env) {
		HMODULE loader = LoadLibraryW(L"WebView2Loader.dll");

		if (loader)
			create_env = (CreateEnvironmentFunc) (void (*)(void)) GetProcAddress(loader,
				"CreateCoreWebView2EnvironmentWithOptions");
		if (!create_env) {
			show_error(b, "WebView2Loader.dll was not found");
			return;
		}
	}

	/* A folder of the user: the default one beside geany.exe is not
	 * writable */
	data_dir = g_build_filename(g_get_user_data_dir(), "geany", "markdown-preview", "webview2", NULL);
	g_mkdir_with_parents(data_dir, 0700);
	data_dir_w = to_utf16(data_dir);
	h = handler_new(&ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler_vtbl, b);
	b->creating = TRUE;
	hr = create_env(NULL, data_dir_w, NULL, h);
	ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler_Release(
		(ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler *) h);
	if (FAILED(hr)) {
		gchar *message = g_strdup_printf("the WebView2 Runtime is not available (0x%lx): "
			"install it from https://developer.microsoft.com/microsoft-edge/webview2/",
			(unsigned long) hr);
		b->creating = FALSE;
		show_error(b, message);
		g_free(message);
	}
	g_free(data_dir_w);
	g_free(data_dir);
}

/* The web view, in the native window of the area */
static void create_controller(Backend *b)
{
	HWND hwnd;
	gpointer h;

	if (b->creating || b->controller)
		return;
	if (!b->env) {
		create_environment(b);
		return;
	}
	hwnd = gdk_win32_window_get_handle(gtk_widget_get_window(b->area));
	h = handler_new(&ICoreWebView2CreateCoreWebView2ControllerCompletedHandler_vtbl, b);
	b->creating = TRUE;
	b->creating_hwnd = hwnd;
	if (FAILED(ICoreWebView2Environment_CreateCoreWebView2Controller(b->env, hwnd, h)))
		b->creating = FALSE;
	ICoreWebView2CreateCoreWebView2ControllerCompletedHandler_Release(
		(ICoreWebView2CreateCoreWebView2ControllerCompletedHandler *) h);
}

/* -------------------------------------------------------------------------
 * The widget
 * ---------------------------------------------------------------------- */

static void on_area_realize(GtkWidget *area, Backend *b)
{
	gdk_window_ensure_native(gtk_widget_get_window(area));
	create_controller(b);
}

/* The native window is gone, and the web view with it */
static void on_area_unrealize(GtkWidget *area, Backend *b)
{
	release_webview(b);
	page_gone(b);
}

static void on_area_size_allocate(GtkWidget *area, GdkRectangle *alloc, Backend *b)
{
	update_bounds(b);
}

static void on_area_map(GtkWidget *area, Backend *b)
{
	if (b->controller)
		ICoreWebView2Controller_put_IsVisible(b->controller, TRUE);
}

static void on_area_unmap(GtkWidget *area, Backend *b)
{
	if (b->controller)
		ICoreWebView2Controller_put_IsVisible(b->controller, FALSE);
}

/* The web view paints the window */
static gboolean on_area_draw(GtkWidget *area, cairo_t *cr, Backend *b)
{
	return TRUE;
}

/* Remove a folder of pages (page-N.html) */
static void remove_page_dir(const gchar *path)
{
	GDir *dir = g_dir_open(path, 0, NULL);
	const gchar *name;

	if (!dir)
		return;
	while ((name = g_dir_read_name(dir)) != NULL) {
		if (g_str_has_prefix(name, "page-") && g_str_has_suffix(name, ".html")) {
			gchar *file = g_build_filename(path, name, NULL);

			g_remove(file);
			g_free(file);
		}
	}
	g_dir_close(dir);
	g_rmdir(path);
}

/* Remove the folders of pages (<pid>-<n>) of the processes that are gone
 * (Geany crashed) */
static void remove_stale_page_dirs(const gchar *pages)
{
	GDir *dir = g_dir_open(pages, 0, NULL);
	const gchar *name;

	if (!dir)
		return;
	while ((name = g_dir_read_name(dir)) != NULL) {
		gchar *end;
		guint64 pid = g_ascii_strtoull(name, &end, 10);
		HANDLE process;

		if (end == name || (*end != '-' && *end != '\0') || pid == GetCurrentProcessId() ||
			pid > G_MAXUINT32)
			continue;
		process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD) pid);
		if (process)
			CloseHandle(process);
		else if (GetLastError() != ERROR_ACCESS_DENIED) {
			/* (Access denied: a process of another user) */
			gchar *path = g_build_filename(pages, name, NULL);

			remove_page_dir(path);
			g_free(path);
		}
	}
	g_dir_close(dir);
}

static void on_box_destroy(GtkWidget *box, Backend *b)
{
	b->alive = FALSE;
	remove_page_dir(b->page_dir);
	release_webview(b);
	if (b->env) {
		ICoreWebView2Environment_Release(b->env);
		b->env = NULL;
	}
}

/* Run before the page script, when the document is created (before its
 * scripts): how the page script posts messages, and the report of the
 * links the user clicks (trusted events) with the token (between
 * script_head and script_link), which the document's scripts do not see.
 * The functions it uses are taken before they run (they can change those
 * of the DOM).  Links within the page (#...) are for the page script.  The
 * page script runs at the end of the document (as with WebKit).  In the
 * top frame only. */
static const gchar script_head[] =
	"if (window === window.top) {\n"
	"(function () {\n"
	"	var webview = window.chrome.webview;\n"
	"	var post = webview.postMessage.bind(webview);\n"
	"	var apply = Reflect.apply;\n"
	"	var getter = function (proto, name) {\n"
	"		return Object.getOwnPropertyDescriptor(proto, name).get;\n"
	"	};\n"
	"	var eventTarget = getter(Event.prototype, 'target');\n"
	"	var mouseButton = getter(MouseEvent.prototype, 'button');\n"
	"	var preventDefault = Event.prototype.preventDefault;\n"
	"	var closest = Element.prototype.closest;\n"
	"	var getAttribute = Element.prototype.getAttribute;\n"
	"	var baseURI = getter(Node.prototype, 'baseURI');\n"
	"	var NewURL = URL;\n"
	"	var urlHref = getter(URL.prototype, 'href');\n"
	"	var token = ";
static const gchar script_link[] =
	";\n"
	"	var onLinkClicked = function (ev, middle) {\n"
	"		var link, href, uri;\n"
	"		if (!ev.isTrusted)\n"
	"			return;\n"
	"		try {\n"
	"			link = apply(closest, apply(eventTarget, ev, []), ['a[href], area[href]']);\n"
	"		} catch (e) {\n"
	"			return;\n"
	"		}\n"
	"		if (!link)\n"
	"			return;\n"
	"		href = apply(getAttribute, link, ['href']);\n"
	"		if (href[0] === '#' && !middle)\n"
	"			return;\n"
	"		apply(preventDefault, ev, []);\n"
	"		try {\n"
	"			uri = apply(urlHref, new NewURL(href, apply(baseURI, document, [])), []);\n"
	"		} catch (e) {\n"
	"			return;\n"
	"		}\n"
	"		post('\\u0001link=' + token + '=' + uri);\n"
	"	};\n"
	"	window.addEventListener('click', function (ev) {\n"
	"		onLinkClicked(ev, false);\n"
	"	}, true);\n"
	"	window.addEventListener('auxclick', function (ev) {\n"
	"		if (apply(mouseButton, ev, []) === 1)\n"
	"			onLinkClicked(ev, true);\n"
	"	}, true);\n"
	"	window.geanyMarkdownPost = function (message) {\n"
	"		post(message);\n"
	"	};\n"
	"	var run = function () {\n";
static const gchar script_tail[] =
	"\n	};\n"
	"	if (document.readyState === 'loading')\n"
	"		document.addEventListener('DOMContentLoaded', run);\n"
	"	else\n"
	"		run();\n"
	"})();\n"
	"}\n";

GtkWidget *
md_webview_new(const gchar *page_script, const MdWebViewCallbacks *callbacks, gpointer user_data)
{
	static gboolean com_initialized = FALSE;
	Backend *b = g_new0(Backend, 1);

	/* WebView2 needs a single-threaded apartment on the GUI thread */
	if (!com_initialized) {
		HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);

		if (FAILED(hr) && hr != RPC_E_CHANGED_MODE)
			g_warning("Markdown preview: CoInitializeEx() failed (0x%lx)", (unsigned long) hr);
		com_initialized = TRUE;
	}

	b->refs = 1;
	b->alive = TRUE;
	b->cb = *callbacks;
	b->user_data = user_data;
	b->token = g_uuid_string_random();
	{
		gchar *token = md_webview_js_string(b->token);

		b->page_script = g_strconcat(script_head, token, script_link,
			page_script ? page_script : "", script_tail, NULL);
		g_free(token);
	}
	/* A folder of this web view: other web views and Geany instances write
	 * their own */
	{
		static guint serial = 0;
		gchar *pages = g_build_filename(g_get_user_data_dir(), "geany", "markdown-preview",
			"pages", NULL);
		gchar *name = g_strdup_printf("%lu-%u", (unsigned long) GetCurrentProcessId(), serial++);

		if (serial == 1)
			remove_stale_page_dirs(pages);
		b->page_dir = g_build_filename(pages, name, NULL);
		g_free(name);
		g_free(pages);
	}
	g_mkdir_with_parents(b->page_dir, 0700);

	b->box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	b->area = gtk_drawing_area_new();
	gtk_widget_set_can_focus(b->area, TRUE);
	gtk_box_pack_start(GTK_BOX(b->box), b->area, TRUE, TRUE, 0);
	gtk_widget_show(b->area);
	g_object_set_data_full(G_OBJECT(b->box), BACKEND_KEY, b, (GDestroyNotify) backend_unref);

	g_signal_connect(b->area, "realize", G_CALLBACK(on_area_realize), b);
	g_signal_connect(b->area, "unrealize", G_CALLBACK(on_area_unrealize), b);
	g_signal_connect(b->area, "size-allocate", G_CALLBACK(on_area_size_allocate), b);
	g_signal_connect(b->area, "map", G_CALLBACK(on_area_map), b);
	g_signal_connect(b->area, "unmap", G_CALLBACK(on_area_unmap), b);
	g_signal_connect(b->area, "draw", G_CALLBACK(on_area_draw), b);
	g_signal_connect(b->box, "destroy", G_CALLBACK(on_box_destroy), b);

	return b->box;
}

/* The <base> of the page: the base URI on DOC_HOST, which serves the root
 * (drive) of the document's folder (relative URIs can go up from there) */
static void map_document_folder(Backend *b, const gchar *base_uri)
{
	gchar *path = base_uri ? g_filename_from_uri(base_uri, NULL, NULL) : NULL;
	gchar *dir = path ? g_path_get_dirname(path) : g_get_current_dir();
	gchar *name = path ? g_path_get_basename(path) : g_strdup("index.html");
	const gchar *rel = g_path_skip_root(dir);
	gchar *root = rel ? g_strndup(dir, rel - dir) : g_strdup(dir);
	gchar *rel_path = g_strdelimit(g_strdup(rel ? rel : ""), "\\", '/');
	gchar *rel_escaped = g_uri_escape_string(rel_path, "/", FALSE);
	gchar *name_escaped = g_uri_escape_string(name, NULL, FALSE);
	gchar *root_uri = g_filename_to_uri(root, NULL, NULL);
	gchar *root_dir_uri = root_uri ?
		g_strconcat(root_uri, g_str_has_suffix(root_uri, "/") ? "" : "/", NULL) : NULL;
	gchar *file_uri = path ? g_filename_to_uri(path, NULL, NULL) : NULL;
	ICoreWebView2_3 *webview3 = NULL;

	g_free(b->doc_base);
	/* Escaped as the base URI is, which map_uri() maps back */
	if (file_uri && root_dir_uri && g_str_has_prefix(file_uri, root_dir_uri))
		b->doc_base = g_strconcat(DOC_PREFIX, file_uri + strlen(root_dir_uri), NULL);
	else
		b->doc_base = g_strconcat(DOC_PREFIX, rel_escaped, *rel_escaped ? "/" : "", name_escaped, NULL);

	if (!b->doc_root || g_strcmp0(root, b->doc_root) != 0) {
		g_free(b->doc_root_uri);
		b->doc_root_uri = g_strdup(root_dir_uri);
		if (SUCCEEDED(ICoreWebView2_QueryInterface(b->webview, &IID_ICoreWebView2_3, (void **) &webview3))) {
			gunichar2 *host = to_utf16(DOC_HOST), *w = to_utf16(root);

			ICoreWebView2_3_ClearVirtualHostNameToFolderMapping(webview3, host);
			ICoreWebView2_3_SetVirtualHostNameToFolderMapping(webview3, host, w,
				COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_DENY_CORS);
			ICoreWebView2_3_Release(webview3);
			g_free(w);
			g_free(host);
		}
		g_free(b->doc_root);
		b->doc_root = root;
		root = NULL;
	}
	g_free(root);
	g_free(file_uri);
	g_free(root_dir_uri);
	g_free(root_uri);
	g_free(name_escaped);
	g_free(rel_escaped);
	g_free(rel_path);
	g_free(name);
	g_free(dir);
	g_free(path);
}

/* Where the head of the page starts: after the doctype (before it, the page
 * would be in quirks mode) and what may come before it, else at the start
 * (not after a <head> tag, which may be one of the document) */
static const gchar *head_start(const gchar *html)
{
	const gchar *p = html, *end;

	for (;;) {
		while (g_ascii_isspace(*p))
			p++;
		if (strncmp(p, "<!--", 4) == 0 && (end = strstr(p + 4, "-->")) != NULL)
			p = end + 3;
		else if (strncmp(p, "<?", 2) == 0 && (end = strchr(p, '>')) != NULL)
			p = end + 1;
		else
			break;
	}
	if (g_ascii_strncasecmp(p, "<!doctype", 9) == 0 && (end = strchr(p, '>')) != NULL)
		return end + 1;
	return html;
}

/* The HTML with a <base> for the document and a Content-Security-Policy
 * without objects (see the start), at the start of the head (before
 * anything that has relative URIs or objects; the parser puts them into
 * the head of the page).  Without a BOM of its own (the page file has one,
 * two would put the page in quirks mode). */
static gchar *add_head(const gchar *html, const gchar *base_href)
{
	gchar *href = g_markup_escape_text(base_href, -1);
	const gchar *head;
	gchar *result;

	if (g_str_has_prefix(html, "\xef\xbb\xbf"))
		html += 3;
	head = head_start(html);
	result = g_strdup_printf("%.*s<meta http-equiv=\"Content-Security-Policy\" "
		"content=\"object-src 'none'\"><base href=\"%s\">%s",
		(gint) (head - html), html, href, head);
	g_free(href);
	return result;
}

/* A page host of its own for the next page (see the start): the previous
 * one and its pages are gone */
static void new_page_host(Backend *b)
{
	ICoreWebView2_3 *webview3 = NULL;
	gboolean mapped = SUCCEEDED(ICoreWebView2_QueryInterface(b->webview, &IID_ICoreWebView2_3,
		(void **) &webview3));

	if (b->page_host && mapped) {
		gunichar2 *host = to_utf16(b->page_host);

		ICoreWebView2_3_ClearVirtualHostNameToFolderMapping(webview3, host);
		g_free(host);
	}
	remove_page_dir(b->page_dir);
	g_mkdir_with_parents(b->page_dir, 0700);

	g_free(b->page_host);
	g_free(b->page_prefix);
	b->page_host = g_strdup_printf("p%u-%08x." PAGE_DOMAIN, ++b->host_serial, g_random_int());
	b->page_prefix = g_strconcat("https://", b->page_host, "/", NULL);
	if (mapped) {
		gunichar2 *host = to_utf16(b->page_host), *w = to_utf16(b->page_dir);

		ICoreWebView2_3_SetVirtualHostNameToFolderMapping(webview3, host, w,
			COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_DENY_CORS);
		ICoreWebView2_3_Release(webview3);
		g_free(w);
		g_free(host);
	}
}

static void load_now(Backend *b, const gchar *html, const gchar *base_uri)
{
	gchar *name, *path, *content, *uri;
	gunichar2 *uri_w;
	GError *error = NULL;

	map_document_folder(b, base_uri);
	g_free(b->base_uri);
	b->base_uri = g_strdup(base_uri);
	new_page_host(b);

	/* A file of its own (the previous one is gone with its page host) */
	b->page_serial++;
	name = g_strdup_printf("page-%u.html", b->page_serial);
	path = g_build_filename(b->page_dir, name, NULL);
	/* UTF-8, as the page may not say (WebKit took it for granted) */
	{
		gchar *based = add_head(html, b->doc_base);

		content = g_strconcat("\xef\xbb\xbf", based, NULL);
		g_free(based);
	}
	g_mkdir_with_parents(b->page_dir, 0700);
	if (!g_file_set_contents(path, content, -1, &error)) {
		if (b->cb.load_failed)
			b->cb.load_failed(error->message, b->user_data);
		g_error_free(error);
	} else {
		uri = g_strdup_printf("%s%s?%u", b->page_prefix, name, b->page_serial);
		uri_w = to_utf16(uri);
		g_free(b->own_nav_uri);
		b->own_nav_uri = g_strdup(uri);
		b->had_page = TRUE;
		ICoreWebView2_Navigate(b->webview, uri_w);
		g_free(uri_w);
		g_free(uri);
	}
	g_free(content);
	g_free(path);
	g_free(name);
}

void
md_webview_load_html(GtkWidget *view, const gchar *html, const gchar *base_uri)
{
	Backend *b = g_object_get_data(G_OBJECT(view), BACKEND_KEY);

	if (!b->ready) {
		/* Loaded when the web view is ready */
		g_free(b->pending_html);
		g_free(b->pending_base_uri);
		b->pending_html = g_strdup(html);
		b->pending_base_uri = g_strdup(base_uri);
		return;
	}
	load_now(b, html, base_uri);
}

static void run_script(Backend *b, const gchar *script)
{
	gunichar2 *w;
	gpointer h;

	if (!b->ready)
		return;		/* no page to run it in */
	w = to_utf16(script);
	h = handler_new(&ICoreWebView2ExecuteScriptCompletedHandler_vtbl, b);
	ICoreWebView2_ExecuteScript(b->webview, w, h);
	ICoreWebView2ExecuteScriptCompletedHandler_Release((ICoreWebView2ExecuteScriptCompletedHandler *) h);
	g_free(w);
}

void
md_webview_run_script(GtkWidget *view, const gchar *script)
{
	run_script(g_object_get_data(G_OBJECT(view), BACKEND_KEY), script);
}
