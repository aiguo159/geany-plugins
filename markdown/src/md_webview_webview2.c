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
 * Pages are written to files in a private folder that the web view serves
 * as https://PAGE_HOST/ (no size limit as with NavigateToString()), with a
 * <base> pointing to https://DOC_HOST/, the folder of the document, so
 * that its relative URIs (images) work.  The URIs of the navigations are
 * mapped back to file:// URIs for the callbacks.
 */

#define COBJMACROS
#include <string.h>
#include <windows.h>
#include <gtk/gtk.h>
#include <gdk/gdkwin32.h>
#include "WebView2.h"

#include "md_webview.h"

#define BACKEND_KEY "md-webview-backend"
#define PAGE_HOST "geany-preview.invalid"
#define DOC_HOST "geany-document.invalid"
#define PAGE_PREFIX "https://" PAGE_HOST "/"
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

	gchar *page_dir;		/* served as PAGE_HOST */
	guint page_serial;
	gchar *doc_dir;			/* served as DOC_HOST */
	gchar *doc_dir_uri;		/* file:// URI of doc_dir, with a final / */
	gchar *base_uri;		/* of the loaded page */
	gboolean own_nav_pending;	/* md_webview_load_html() navigation not started yet */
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
	g_free(b->pending_html);
	g_free(b->pending_base_uri);
	g_free(b->page_dir);
	g_free(b->doc_dir);
	g_free(b->doc_dir_uri);
	g_free(b->base_uri);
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

/* The IUnknown methods and the vtable of a handler interface */
#define DEFINE_HANDLER(Iface, invoke) \
	static HRESULT STDMETHODCALLTYPE Iface##_query_interface(Iface *This, REFIID riid, void **out) \
	{ \
		if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_##Iface)) { \
			*out = This; \
			handler_add_ref((Handler *) This); \
			return S_OK; \
		} \
		*out = NULL; \
		return E_NOINTERFACE; \
	} \
	static ULONG STDMETHODCALLTYPE Iface##_add_ref(Iface *This) \
	{ \
		return handler_add_ref((Handler *) This); \
	} \
	static ULONG STDMETHODCALLTYPE Iface##_release(Iface *This) \
	{ \
		return handler_release((Handler *) This); \
	} \
	static Iface##Vtbl Iface##_vtbl = { \
		Iface##_query_interface, Iface##_add_ref, Iface##_release, invoke \
	};

#define HANDLER_BACKEND(This) (((Handler *) (This))->b)

static void create_controller(Backend *b);
static void load_now(Backend *b, const gchar *html, const gchar *base_uri);

/* -------------------------------------------------------------------------
 * Events of the web view
 * ---------------------------------------------------------------------- */

/* A URI of the page as the viewer knows it: file:// for the document's
 * folder, the base URI for the page itself */
static gchar *map_uri(Backend *b, const gchar *uri)
{
	if (b->doc_dir_uri && g_str_has_prefix(uri, DOC_PREFIX))
		return g_strconcat(b->doc_dir_uri, uri + strlen(DOC_PREFIX), NULL);
	if (b->base_uri && g_str_has_prefix(uri, PAGE_PREFIX)) {
		const gchar *fragment = strchr(uri, '#');

		return g_strconcat(b->base_uri, fragment ? fragment : "", NULL);
	}
	return g_strdup(uri);
}

static HRESULT STDMETHODCALLTYPE on_web_message(ICoreWebView2WebMessageReceivedEventHandler *This,
	ICoreWebView2 *sender, ICoreWebView2WebMessageReceivedEventArgs *args)
{
	Backend *b = HANDLER_BACKEND(This);
	LPWSTR message_w = NULL;
	gchar *message;

	if (!b->alive || !b->cb.message ||
		FAILED(ICoreWebView2WebMessageReceivedEventArgs_TryGetWebMessageAsString(args, &message_w)))
		return S_OK;
	message = take_utf16(message_w);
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
	BOOL user = FALSE;
	UINT64 id = 0;
	gchar *uri, *mapped;

	if (!b->alive)
		return S_OK;
	ICoreWebView2NavigationStartingEventArgs_get_Uri(args, &uri_w);
	ICoreWebView2NavigationStartingEventArgs_get_NavigationId(args, &id);
	uri = take_utf16(uri_w);

	/* The load of md_webview_load_html() */
	if (b->own_nav_pending && g_str_has_prefix(uri, PAGE_PREFIX)) {
		b->own_nav_pending = FALSE;
		b->own_nav_id = id;
		g_free(uri);
		if (b->cb.load_started)
			b->cb.load_started(b->user_data);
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
	/* Other navigations: links (WebView2 does not tell links from scripts
	 * setting the location, which count as links not clicked by the user) */
	ICoreWebView2NavigationStartingEventArgs_get_IsUserInitiated(args, &user);
	mapped = map_uri(b, uri);
	if (b->cb.navigate && !b->cb.navigate(mapped, type, user != FALSE, b->user_data))
		ICoreWebView2NavigationStartingEventArgs_put_Cancel(args, TRUE);
	g_free(mapped);
	g_free(uri);
	return S_OK;
}
DEFINE_HANDLER(ICoreWebView2NavigationStartingEventHandler, on_navigation_starting)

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

/* No new windows: a link to open in one is for the viewer to open */
static HRESULT STDMETHODCALLTYPE on_new_window(ICoreWebView2NewWindowRequestedEventHandler *This,
	ICoreWebView2 *sender, ICoreWebView2NewWindowRequestedEventArgs *args)
{
	Backend *b = HANDLER_BACKEND(This);
	LPWSTR uri_w = NULL;
	BOOL user = FALSE;
	gchar *uri, *mapped;

	ICoreWebView2NewWindowRequestedEventArgs_put_Handled(args, TRUE);
	if (!b->alive || !b->cb.navigate)
		return S_OK;
	ICoreWebView2NewWindowRequestedEventArgs_get_Uri(args, &uri_w);
	ICoreWebView2NewWindowRequestedEventArgs_get_IsUserInitiated(args, &user);
	uri = take_utf16(uri_w);
	mapped = map_uri(b, uri);
	b->cb.navigate(mapped, MD_WEBVIEW_NAV_NEW_WINDOW, user != FALSE, b->user_data);
	g_free(mapped);
	g_free(uri);
	return S_OK;
}
DEFINE_HANDLER(ICoreWebView2NewWindowRequestedEventHandler, on_new_window)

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
	ICoreWebView2_3 *webview3 = NULL;
	EventRegistrationToken token;
	gpointer h;
	gunichar2 *w;

	if (SUCCEEDED(ICoreWebView2_get_Settings(b->webview, &settings))) {
		ICoreWebView2Settings_put_AreDevToolsEnabled(settings, FALSE);
		ICoreWebView2Settings_put_IsStatusBarEnabled(settings, FALSE);
		ICoreWebView2Settings_Release(settings);
	}

	/* The folder of the pages */
	if (SUCCEEDED(ICoreWebView2_QueryInterface(b->webview, &IID_ICoreWebView2_3, (void **) &webview3))) {
		gunichar2 *host = to_utf16(PAGE_HOST);

		w = to_utf16(b->page_dir);
		ICoreWebView2_3_SetVirtualHostNameToFolderMapping(webview3, host, w,
			COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW);
		ICoreWebView2_3_Release(webview3);
		g_free(w);
		g_free(host);
	} else
		g_warning("Markdown preview: the WebView2 Runtime is too old (no ICoreWebView2_3)");
	/* The document's folder is mapped with the first page */
	g_free(b->doc_dir);
	b->doc_dir = NULL;

	h = handler_new(&ICoreWebView2WebMessageReceivedEventHandler_vtbl, b);
	ICoreWebView2_add_WebMessageReceived(b->webview, h, &token);
	ICoreWebView2WebMessageReceivedEventHandler_Release((ICoreWebView2WebMessageReceivedEventHandler *) h);
	h = handler_new(&ICoreWebView2NavigationStartingEventHandler_vtbl, b);
	ICoreWebView2_add_NavigationStarting(b->webview, h, &token);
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
	if (FAILED(error) || !controller) {
		gchar *message = g_strdup_printf("creating the WebView2 web view failed (0x%lx)",
			(unsigned long) error);
		show_error(b, message);
		g_free(message);
		return S_OK;
	}
	{
		HWND current = b->alive && gtk_widget_get_realized(b->area) ?
			gdk_win32_window_get_handle(gtk_widget_get_window(b->area)) : NULL;

		if (!current || current != b->creating_hwnd) {
			/* Too late, or for a native window that is gone: one for the
			 * current window, if any */
			ICoreWebView2Controller_Close(controller);
			if (current)
				create_controller(b);
			return S_OK;
		}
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

static void on_box_destroy(GtkWidget *box, Backend *b)
{
	b->alive = FALSE;
	release_webview(b);
	if (b->env) {
		ICoreWebView2Environment_Release(b->env);
		b->env = NULL;
	}
}

/* Defined before the page script: how it posts messages.  The script runs
 * at the end of the document (as with WebKit), in the top frame only. */
static const gchar script_head[] =
	"if (window === window.top) {\n"
	"window.geanyMarkdownPost = function (message) {\n"
	"	window.chrome.webview.postMessage(message);\n"
	"};\n"
	"(function () {\n"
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
	b->page_script = g_strconcat(script_head, page_script ? page_script : "", script_tail, NULL);
	b->page_dir = g_build_filename(g_get_user_data_dir(), "geany", "markdown-preview", "pages", NULL);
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

/* Map DOC_HOST to the folder of the page's base URI */
static void map_document_folder(Backend *b, const gchar *base_uri)
{
	gchar *path = base_uri ? g_filename_from_uri(base_uri, NULL, NULL) : NULL;
	gchar *dir = path ? g_path_get_dirname(path) : g_get_current_dir();
	ICoreWebView2_3 *webview3 = NULL;

	if (b->doc_dir && g_strcmp0(dir, b->doc_dir) == 0) {
		g_free(dir);
		g_free(path);
		return;
	}
	g_free(b->doc_dir);
	b->doc_dir = dir;
	g_free(b->doc_dir_uri);
	{
		gchar *dir_uri = g_filename_to_uri(dir, NULL, NULL);

		b->doc_dir_uri = dir_uri ? g_strconcat(dir_uri, g_str_has_suffix(dir_uri, "/") ? "" : "/", NULL) : NULL;
		g_free(dir_uri);
	}
	if (SUCCEEDED(ICoreWebView2_QueryInterface(b->webview, &IID_ICoreWebView2_3, (void **) &webview3))) {
		gunichar2 *host = to_utf16(DOC_HOST), *w = to_utf16(dir);

		ICoreWebView2_3_ClearVirtualHostNameToFolderMapping(webview3, host);
		ICoreWebView2_3_SetVirtualHostNameToFolderMapping(webview3, host, w,
			COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW);
		ICoreWebView2_3_Release(webview3);
		g_free(w);
		g_free(host);
	}
	g_free(path);
}

/* The HTML with a <base> for the document's folder, at the start of the
 * head (before anything that has relative URIs) */
static gchar *add_base(const gchar *html)
{
	static const gchar base[] = "<base href=\"" DOC_PREFIX "\">";
	const gchar *head = NULL, *p;

	for (p = html; (p = strchr(p, '<')) != NULL; p++) {
		if (g_ascii_strncasecmp(p, "<head", 5) == 0 && (p[5] == '>' || g_ascii_isspace(p[5]))) {
			head = strchr(p, '>');
			break;
		}
	}
	if (!head)
		return g_strconcat(base, html, NULL);
	return g_strdup_printf("%.*s%s%s", (gint) (head + 1 - html), html, base, head + 1);
}

static void load_now(Backend *b, const gchar *html, const gchar *base_uri)
{
	gchar *name, *path, *content, *uri;
	gunichar2 *uri_w;
	GError *error = NULL;

	map_document_folder(b, base_uri);
	g_free(b->base_uri);
	b->base_uri = g_strdup(base_uri);

	/* Two files in turn: one may be loading while the next is written */
	b->page_serial++;
	name = g_strdup_printf("page-%u.html", b->page_serial % 2);
	path = g_build_filename(b->page_dir, name, NULL);
	content = add_base(html);
	if (!g_file_set_contents(path, content, -1, &error)) {
		if (b->cb.load_failed)
			b->cb.load_failed(error->message, b->user_data);
		g_error_free(error);
	} else {
		uri = g_strdup_printf(PAGE_PREFIX "%s?%u", name, b->page_serial);
		uri_w = to_utf16(uri);
		b->own_nav_pending = TRUE;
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

void
md_webview_run_script(GtkWidget *view, const gchar *script)
{
	Backend *b = g_object_get_data(G_OBJECT(view), BACKEND_KEY);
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
