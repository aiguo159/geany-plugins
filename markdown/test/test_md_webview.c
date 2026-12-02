/*
 * test_md_webview.c - Tests of the web view layer of the preview
 * (md_webview.h) with the backend of the build; needs a display
 */

#include <string.h>
#include <gtk/gtk.h>

#include "md_webview.h"

typedef struct
{
	GPtrArray *messages;
	gint loads_finished;
	gchar *nav_uri;
	MdWebViewNavType nav_type;
	gboolean nav_user_click;
} State;

static void on_message(const gchar *message, gpointer user_data)
{
	State *st = user_data;

	g_ptr_array_add(st->messages, g_strdup(message));
}

static gboolean on_navigate(const gchar *uri, MdWebViewNavType type, gboolean user_click,
	gpointer user_data)
{
	State *st = user_data;

	if (type == MD_WEBVIEW_NAV_OTHER)
		return TRUE;	/* the page loads */
	g_free(st->nav_uri);
	st->nav_uri = g_strdup(uri);
	st->nav_type = type;
	st->nav_user_click = user_click;
	return FALSE;
}

static void on_load_finished(gpointer user_data)
{
	State *st = user_data;

	st->loads_finished++;
}

static const MdWebViewCallbacks callbacks = {
	on_message, on_navigate, NULL, on_load_finished, NULL, NULL
};

/* Run the main loop until 'cond' holds or 10 s passed */
#define WAIT_FOR(cond) G_STMT_START { \
	gint64 end = g_get_monotonic_time() + 10 * G_USEC_PER_SEC; \
	while (!(cond) && g_get_monotonic_time() < end) \
		g_main_context_iteration(NULL, FALSE); \
	g_assert_true(cond); \
} G_STMT_END

static gboolean has_message(State *st, const gchar *message)
{
	guint i;

	for (i = 0; i < st->messages->len; i++)
		if (g_strcmp0(g_ptr_array_index(st->messages, i), message) == 0)
			return TRUE;
	return FALSE;
}

int main(int argc, char **argv)
{
	State st = { 0 };
	GtkWidget *win, *view;
	gchar *script;

	gtk_init(&argc, &argv);
	st.messages = g_ptr_array_new_with_free_func(g_free);

	win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
	gtk_window_set_default_size(GTK_WINDOW(win), 400, 300);
	/* The page script posts when the page is there */
	view = md_webview_new("window.geanyMarkdownPost('type=ready&title=' +"
		" encodeURIComponent(document.title));", &callbacks, &st);
	gtk_container_add(GTK_CONTAINER(win), view);
	gtk_widget_show_all(win);

	md_webview_load_html(view,
		"<html><head><title>T &amp; 1</title></head><body>"
		"<a id=\"ext\" href=\"https://example.invalid/x\">x</a></body></html>",
		"file:///tmp/index.html");

	/* The page script ran, the load finished */
	WAIT_FOR(has_message(&st, "type=ready&title=T%20%26%201"));
	WAIT_FOR(st.loads_finished >= 1);
	g_print("page script message and load: ok\n");

	/* A script, with a string escaped as the viewer does */
	md_webview_run_script(view, "window.geanyMarkdownPost('echo=' + \"a\\\"b\\\\c\\n\");");
	WAIT_FOR(has_message(&st, "echo=a\"b\\c\n"));
	g_print("run script: ok\n");

	/* Strings for scripts (the preview's updates): every character comes
	 * through */
	{
		const gchar *text = "q\"uo'te \\ back\nnew\r\tline \x01 \xe2\x80\xa8 \xe2\x80\xa9 "
			"</script> \xc3\xa4\xe2\x82\xac\xf0\x9f\x99\x82 & = ? #";
		gchar *literal = md_webview_js_string(text);

		script = g_strdup_printf("window.geanyMarkdownPost(%s);", literal);
		md_webview_run_script(view, script);
		g_free(script);
		g_free(literal);
		WAIT_FOR(has_message(&st, text));
		g_print("string literal round trip: ok\n");
	}

	/* A link clicked by a script: a link navigation, not by the user, and
	 * the page stays */
	md_webview_run_script(view, "document.getElementById('ext').click();");
	WAIT_FOR(st.nav_uri != NULL);
	g_assert_cmpstr(st.nav_uri, ==, "https://example.invalid/x");
	g_assert_cmpint(st.nav_type, ==, MD_WEBVIEW_NAV_LINK);
	g_assert_false(st.nav_user_click);
	script = g_strdup("window.geanyMarkdownPost('still=' + document.title);");
	md_webview_run_script(view, script);
	g_free(script);
	WAIT_FOR(has_message(&st, "still=T & 1"));
	g_print("script link: blocked, not a user click: ok\n");

	gtk_widget_destroy(win);
	g_ptr_array_unref(st.messages);
	g_free(st.nav_uri);
	return 0;
}
