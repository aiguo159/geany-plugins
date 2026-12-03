/*
 * viewer.c - Part of the Geany Markdown plugin
 *
 * Copyright 2012 Matthew Brush <mbrush@codebrainz.ca>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston,
 * MA 02110-1301, USA.
 */

/*
 * The preview page is loaded from the HTML template once per document.
 * Later changes of the Markdown text only replace the content of the page
 * (see update() in the script of scroll_sync.c), which keeps the scroll
 * position and avoids flicker.  The page is reloaded when the template, the
 * settings or the base directory change, and for every change if the
 * document or the template has scripts that need it (see
 * markdown_viewer_update_view()).
 */

#include "config.h"
#include <string.h>
#include <gtk/gtk.h>
#include <geanyplugin.h>
#include "md_render.h"
#include "md_webview.h"
#include "scroll_sync.h"
#include "viewer.h"
#include "conf.h"


#define MD_CONTENT_ID "geany-markdown-content"
#define MD_FALLBACK_TEMPLATE "<html><body>@@markdown@@</body></html>"

enum
{
	PROP_0,
	PROP_CONFIG,
	PROP_TEXT,
	N_PROPERTIES
};

struct _MarkdownViewerPrivate
{
	MarkdownConfig *conf;
	GtkWidget *web;			/* the web view, see md_webview.h */
	gulong prop_handle;
	GString *text;

	/* Document shown in the preview, NULL when showing plain text */
	GeanyDocument *doc;
	guint doc_id;

	/* The loaded page */
	guint page_serial;		/* number of the last page load, the page reports it */
	gboolean page_ready;		/* the page's script is running */
	gchar *page_key;		/* what the loaded or loading page depends on, see build_page_key() */
	gchar *page_base_uri;
	guint page_doc_id;		/* document shown by the page (0: plain text) */
	gboolean update_when_ready;	/* content changed while the page was loading */
	gboolean replacing_load;	/* load_page() was called, its load did not start yet */
	gboolean page_has_script;	/* the content of the loaded page has scripts */
	gint64 terminated_usec;		/* when the web process last terminated */
	gdouble scroll_y;		/* scroll position set by the user, restored on reload */

	/* Pending work */
	guint update_handle;
	guint sync_handle;
	gboolean sync_caret;		/* pending sync should keep the caret visible */
	gint64 render_usec;		/* how long the last update took */

	/* Editor state right after the preview moved the editor, to ignore the
	 * notifications caused by that */
	gboolean moving_editor;		/* the preview is moving the editor right now */
	gboolean expect_editor_state;
	ScrollSyncEditorState expected_editor_state;
};

static void markdown_viewer_finalize(GObject *object);
static gboolean markdown_viewer_update_view(MarkdownViewer *self);

static GParamSpec *viewer_props[N_PROPERTIES] = { NULL };

G_DEFINE_TYPE(MarkdownViewer, markdown_viewer, GTK_TYPE_BOX)

static GString *
update_internal_text(MarkdownViewer *self, const gchar *val)
{
	if (!val)
		val = "";
	if (!self->priv->text) {
		self->priv->text = g_string_new(val);
	} else {
		gsize len = strlen(val);
		g_string_overwrite_len(self->priv->text, 0, val, len);
		g_string_truncate(self->priv->text, len);
	}
	return self->priv->text;
}

static void
markdown_viewer_set_property(GObject *obj, guint prop_id, const GValue *value, GParamSpec *pspec)
{
	MarkdownViewer *self = MARKDOWN_VIEWER(obj);

	switch (prop_id) {
		case PROP_CONFIG:
			if (self->priv->conf) {
				g_object_unref(self->priv->conf);
			}
			self->priv->conf = MARKDOWN_CONFIG(g_value_get_object(value));
			break;
		case PROP_TEXT:
			update_internal_text(self, g_value_get_string(value));
			break;
		default:
			G_OBJECT_WARN_INVALID_PROPERTY_ID(obj, prop_id, pspec);
			break;
	}
}

static void
markdown_viewer_get_property(GObject *obj, guint prop_id, GValue *value, GParamSpec *pspec)
{
	MarkdownViewer *self = MARKDOWN_VIEWER(obj);

	switch (prop_id) {
		case PROP_CONFIG:
			g_value_set_object(value, self->priv->conf);
			break;
		case PROP_TEXT:
			g_value_set_string(value, self->priv->text ? self->priv->text->str : "");
			break;
		default:
			G_OBJECT_WARN_INVALID_PROPERTY_ID(obj, prop_id, pspec);
			break;
	}
}

static void
markdown_viewer_class_init(MarkdownViewerClass *klass)
{
	GObjectClass *g_object_class;
	guint i;

	g_object_class = G_OBJECT_CLASS(klass);
	g_object_class->set_property = markdown_viewer_set_property;
	g_object_class->get_property = markdown_viewer_get_property;
	g_object_class->finalize = markdown_viewer_finalize;
	g_type_class_add_private((gpointer)klass, sizeof(MarkdownViewerPrivate));

	viewer_props[PROP_CONFIG] = g_param_spec_object("config", "Config",
		"MarkdownConfig object", MARKDOWN_TYPE_CONFIG,
		G_PARAM_READWRITE | G_PARAM_CONSTRUCT);
	viewer_props[PROP_TEXT] = g_param_spec_string("text", "MarkdownText",
		"The Markdown text to render", "", G_PARAM_READWRITE);

	for (i = 1 /* skip PROP_0 */; i < N_PROPERTIES; i++) {
		g_object_class_install_property(g_object_class, i, viewer_props[i]);
	}
}

static void
markdown_viewer_finalize(GObject *object)
{
	MarkdownViewer *self;
	g_return_if_fail(MARKDOWN_IS_VIEWER(object));
	self = MARKDOWN_VIEWER(object);

	if (self->priv->update_handle)
		g_source_remove(self->priv->update_handle);
	if (self->priv->sync_handle)
		g_source_remove(self->priv->sync_handle);

	if (self->priv->conf) {
		g_signal_handler_disconnect(self->priv->conf, self->priv->prop_handle);
		g_object_unref(self->priv->conf);
	}
	if (self->priv->text) {
		g_string_free(self->priv->text, TRUE);
	}
	g_free(self->priv->page_key);
	g_free(self->priv->page_base_uri);
	G_OBJECT_CLASS(markdown_viewer_parent_class)->finalize(object);
}

static void
markdown_viewer_init(MarkdownViewer *self)
{
	self->priv = G_TYPE_INSTANCE_GET_PRIVATE(self, MARKDOWN_TYPE_VIEWER, MarkdownViewerPrivate);
	gtk_orientable_set_orientation(GTK_ORIENTABLE(self), GTK_ORIENTATION_VERTICAL);
}

/* The document shown in the preview, or NULL if it was closed */
GeanyDocument *
markdown_viewer_get_document(MarkdownViewer *self)
{
	GeanyDocument *doc = self->priv->doc;

	if (doc && DOC_VALID(doc) && doc->id == self->priv->doc_id)
		return doc;
	return NULL;
}

static gboolean
scroll_sync_enabled(MarkdownViewer *self)
{
	return markdown_config_get_enable_scroll_sync(self->priv->conf);
}

/* The editor of the shown document, if scroll sync is enabled */
static ScintillaObject *
get_sync_sci(MarkdownViewer *self)
{
	GeanyDocument *doc = markdown_viewer_get_document(self);

	if (doc && scroll_sync_enabled(self))
		return doc->editor->sci;
	return NULL;
}

/* Move the editor to follow the preview.  Scintilla may notify about the
 * change right away or later on, and in neither case must the preview be
 * synced back to the editor (see markdown_viewer_editor_moved()). */
static void
move_editor(MarkdownViewer *self, ScintillaObject *sci, gboolean set_caret, gdouble line, gdouble frac)
{
	self->priv->moving_editor = TRUE;
	if (set_caret)
		scroll_sync_goto_line(sci, (gint) line, frac);
	else
		scroll_sync_scroll_editor(sci, line, frac);
	self->priv->moving_editor = FALSE;

	scroll_sync_get_editor_state(sci, &self->priv->expected_editor_state);
	self->priv->expect_editor_state = TRUE;
}

/* Whether a link of the preview may be opened outside of it */
static gboolean
is_openable_uri(const gchar *uri)
{
	static const gchar *const schemes[] = { "http", "https", "ftp", "mailto", "file" };
	gchar *scheme = g_uri_parse_scheme(uri);
	gboolean ok = FALSE;
	guint i;

	for (i = 0; scheme && i < G_N_ELEMENTS(schemes); i++)
		ok |= g_ascii_strcasecmp(scheme, schemes[i]) == 0;
	g_free(scheme);
	return ok;
}

#ifdef G_OS_WIN32
/* Whether Windows would run the file at 'path' when opening it: a program,
 * script or shortcut (as a link of a document from anywhere could point
 * to) */
static gboolean
is_runnable_file(const gchar *path)
{
	static const gchar *const extensions[] = {
		".exe", ".com", ".bat", ".cmd", ".scr", ".pif", ".msi", ".msp", ".cpl", ".msc",
		".lnk", ".url", ".scf", ".hta", ".jar", ".js", ".jse", ".vbs", ".vbe", ".wsf",
		".wsh", ".ps1", ".psm1", ".reg", ".inf", ".application", ".appref-ms"
	};
	const gchar *dot = strrchr(path, '.');
	gboolean runnable = FALSE;
	guint i;

	if (!dot || strpbrk(dot, "\\/"))
		return FALSE;
	for (i = 0; i < G_N_ELEMENTS(extensions) && !runnable; i++)
		runnable = g_ascii_strcasecmp(dot, extensions[i]) == 0;
	/* Also what the system runs as programs */
	if (!runnable && g_getenv("PATHEXT")) {
		gchar **exts = g_strsplit(g_getenv("PATHEXT"), ";", -1);

		for (i = 0; exts[i] && !runnable; i++)
			runnable = *exts[i] && g_ascii_strcasecmp(dot, exts[i]) == 0;
		g_strfreev(exts);
	}
	return runnable;
}
#endif

/* Open a link clicked in the preview */
static void
open_link(const gchar *uri)
{
	if (g_str_has_prefix(uri, "file:")) {
		gchar *no_fragment = g_strdup(uri);
		gchar *hash = strchr(no_fragment, '#');
		gchar *path;

		if (hash)
			*hash = '\0';
		path = g_filename_from_uri(no_fragment, NULL, NULL);
		g_free(no_fragment);
		if (path && g_file_test(path, G_FILE_TEST_IS_REGULAR)) {
			gchar *utf8_path = utils_get_utf8_from_locale(path);
			GeanyFiletype *ft = filetypes_detect_from_file(utf8_path);

			g_free(utf8_path);
			/* Open linked Markdown documents in Geany */
			if (ft && ft->id == GEANY_FILETYPES_MARKDOWN) {
				document_open_file(path, FALSE, NULL, NULL);
				g_free(path);
				return;
			}
#ifdef G_OS_WIN32
			/* Not programs and scripts (Windows would run them): scripts
			 * are opened in Geany */
			if (is_runnable_file(path)) {
				if (ft && ft->id != GEANY_FILETYPES_NONE)
					document_open_file(path, FALSE, NULL, NULL);
				else
					ui_set_statusbar(TRUE, "Markdown preview: not opening the program %s", path);
				g_free(path);
				return;
			}
#endif
		}
		g_free(path);
	}
	utils_open_browser(uri);
}

/* The fields of a message of the page script, "key=value&..." with
 * URI-encoded values (see post() in scroll_sync_get_script()) */
static GHashTable *
parse_page_message(const gchar *message)
{
	GHashTable *fields = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	gchar **pairs = g_strsplit(message, "&", -1);
	gchar **pair;

	for (pair = pairs; *pair; pair++) {
		gchar *eq = strchr(*pair, '=');
		gchar *value;

		if (!eq)
			continue;
		value = g_uri_unescape_string(eq + 1, NULL);
		if (value)
			g_hash_table_insert(fields, g_strndup(*pair, eq - *pair), value);
	}
	g_strfreev(pairs);
	return fields;
}

static gdouble
get_number_field(GHashTable *fields, const gchar *name)
{
	const gchar *value = g_hash_table_lookup(fields, name);

	return value ? g_ascii_strtod(value, NULL) : 0;
}

/* A JavaScript number (no locale) */
static const gchar *
js_number(gchar buf[G_ASCII_DTOSTR_BUF_SIZE], gdouble value)
{
	return g_ascii_dtostr(buf, G_ASCII_DTOSTR_BUF_SIZE, value);
}

static void
run_page_script(MarkdownViewer *self, const gchar *script)
{
	md_webview_run_script(self->priv->web, script);
}

/* Get the editor position to show, or FALSE if the preview should not follow
 * the editor */
static gboolean
get_sync_pos(MarkdownViewer *self, gboolean with_caret, ScrollSyncPos *pos)
{
	ScintillaObject *sci = get_sync_sci(self);

	memset(pos, 0, sizeof *pos);
	if (!sci)
		return FALSE;
	scroll_sync_get_editor_pos(sci, with_caret, pos);
	return TRUE;
}

static gboolean
do_sync(MarkdownViewer *self)
{
	ScrollSyncPos pos;
	gboolean with_caret = self->priv->sync_caret;

	self->priv->sync_handle = 0;
	self->priv->sync_caret = FALSE;

	if (!self->priv->page_ready || !get_sync_pos(self, with_caret, &pos))
		return G_SOURCE_REMOVE;

	{
		gchar line[G_ASCII_DTOSTR_BUF_SIZE], frac[G_ASCII_DTOSTR_BUF_SIZE];
		gchar caret[G_ASCII_DTOSTR_BUF_SIZE];
		gchar *script = g_strdup_printf("geanyMarkdown.sync(%s, %s, %s);",
			js_number(line, pos.line), js_number(frac, pos.frac), js_number(caret, pos.caret));

		run_page_script(self, script);
		g_free(script);
	}
	return G_SOURCE_REMOVE;
}

static void
queue_sync(MarkdownViewer *self, gboolean with_caret)
{
	self->priv->sync_caret |= with_caret;
	/* A pending update syncs as well */
	if (self->priv->update_handle == 0 && self->priv->sync_handle == 0)
		self->priv->sync_handle = g_idle_add((GSourceFunc) do_sync, self);
}

/* The loaded page is no longer usable: the next update loads it again */
static void
forget_page(MarkdownViewer *self)
{
	g_free(self->priv->page_key);
	self->priv->page_key = NULL;
	self->priv->page_ready = FALSE;
}

/* Messages from the page script, see scroll_sync_get_script() */
static void
on_page_message(const gchar *message, gpointer user_data)
{
	MarkdownViewer *self = user_data;
	GHashTable *msg = parse_page_message(message);
	ScintillaObject *sci;
	gchar *type;

	type = g_strdup(g_hash_table_lookup(msg, "type"));
	sci = get_sync_sci(self);
	DBG_FMT_LOG("PREVIEW: message %s", type ? type : "?");

	if (g_strcmp0(type, "ready") == 0) {
		guint serial = (guint) get_number_field(msg, "serial");

		if (serial != self->priv->page_serial) {
			/* A page replaced by a newer load may still report.  A page
			 * without serial is not ours: the preview navigated away (e.g.
			 * a script in the document set the location), so load ours
			 * again with the next update. */
			if (serial == 0)
				forget_page(self);
			g_free(type);
			g_hash_table_unref(msg);
			return;
		}
		self->priv->page_ready = TRUE;
		if (self->priv->update_when_ready) {
			self->priv->update_when_ready = FALSE;
			markdown_viewer_queue_update(self);
		} else if (sci) {
			queue_sync(self, TRUE);
		} else if (self->priv->scroll_y > 0) {
			gchar y[G_ASCII_DTOSTR_BUF_SIZE];
			gchar *script = g_strdup_printf("geanyMarkdown.scrollTo(%s);",
				js_number(y, self->priv->scroll_y));

			run_page_script(self, script);
			g_free(script);
		}
	} else if (g_strcmp0(type, "scroll") == 0) {
		/* The user scrolled the preview */
		self->priv->scroll_y = get_number_field(msg, "y");
		if (sci) {
			move_editor(self, sci, FALSE, get_number_field(msg, "line"),
				get_number_field(msg, "frac"));
		}
	} else if (g_strcmp0(type, "click") == 0) {
		/* The user clicked in the preview: move the caret there */
		if (sci) {
			move_editor(self, sci, TRUE, get_number_field(msg, "line"),
				get_number_field(msg, "frac"));
		}
	}
	g_free(type);
	g_hash_table_unref(msg);
}

/* Keep links from navigating the preview away: open the links the user
 * clicked outside of the preview instead (links within the page are
 * scrolled to by the page script).  Scripts in the document must not open
 * anything, which would start the program handling the URI: they can
 * activate links too, but not as user clicks. */
static gboolean
on_navigate(const gchar *uri, MdWebViewNavType type, gboolean user_click, gpointer user_data)
{
	MarkdownViewer *self = user_data;

	/* Reloading or going back would not load the page from its HTML but
	 * the base URI from disk (index.html in the document's directory); the
	 * context menu has no such items, these come from scripts */
	if (type == MD_WEBVIEW_NAV_HISTORY)
		return FALSE;
	if (type == MD_WEBVIEW_NAV_OTHER)
		return TRUE;

	if (uri && self->priv->page_base_uri && strchr(uri, '#')) {
		gsize len = strchr(uri, '#') - uri;

		if (strlen(self->priv->page_base_uri) == len &&
			strncmp(uri, self->priv->page_base_uri, len) == 0)
			return TRUE;	/* link within the page */
	}

	if (uri && user_click && is_openable_uri(uri))
		open_link(uri);
	else {
		DBG_FMT_LOG("PREVIEW: not opening %s", uri ? uri : "?");
	}
	return FALSE;
}

static void
inject_mathjax(MarkdownViewer *self)
{
	gchar *mathjax_url, *mathjax_script;

	if (!markdown_config_get_enable_mathjax(self->priv->conf))
		return;

	/* Unless the template already loads MathJax */
	mathjax_url = markdown_config_get_mathjax_url(self->priv->conf);
	mathjax_script = g_strdup_printf(
		"if (!document.getElementById('mathjax-script') &&"
		"    !document.querySelector('script[src*=\"mathjax\" i]')) {"
		"  var script = document.createElement('script');"
		"  script.id = 'mathjax-script';"
		"  script.async = true;"
		"  script.src = '%s';"
		"  document.head.appendChild(script);"
		"}", mathjax_url);
	run_page_script(self, mathjax_script);
	g_free(mathjax_script);
	g_free(mathjax_url);
}

static void
on_load_started(gpointer user_data)
{
	MarkdownViewer *self = user_data;

	self->priv->replacing_load = FALSE;	/* the new load started */
}

static void
on_load_finished(gpointer user_data)
{
	MarkdownViewer *self = user_data;

	/* Before the new load started, the end of a load is that of the
	 * replaced one */
	if (self->priv->replacing_load)
		return;

	inject_mathjax(self);

	if (!self->priv->page_ready) {
		/* The script did not start: load the page again next time */
		forget_page(self);
		if (self->priv->update_when_ready)
			markdown_viewer_queue_update(self);
	}
}

static void
on_load_failed(const gchar *message, gpointer user_data)
{
	MarkdownViewer *self = user_data;

	/* A load replaced by load_page() ends (cancelled) before the new load
	 * starts.  That says nothing about the page loading now, and neither does
	 * the end of the load that the web engine may report right after this. */
	if (self->priv->replacing_load) {
		DBG_FMT_LOG("PREVIEW: replaced load ended: %s", message);
		return;
	}

	DBG_FMT_LOG("PREVIEW: load failed: %s", message);
	forget_page(self);
}

/* The page is gone with the web process: load it again.  Not if the process
 * terminated shortly before: it may crash on every load, wait for the next
 * update then. */
static void
on_crashed(gpointer user_data)
{
	MarkdownViewer *self = user_data;
	gint64 now = g_get_monotonic_time();
	gboolean recently = self->priv->terminated_usec > 0 &&
		now - self->priv->terminated_usec < 10 * G_USEC_PER_SEC;

	DBG_STR_LOG("PREVIEW: web process terminated");
	self->priv->terminated_usec = now;
	forget_page(self);
	if (!recently)
		markdown_viewer_queue_update(self);
}

static const MdWebViewCallbacks webview_callbacks = {
	on_page_message,
	on_navigate,
	on_load_started,
	on_load_finished,
	on_load_failed,
	on_crashed
};

GtkWidget *
markdown_viewer_new(MarkdownConfig *conf)
{
	MarkdownViewer *self;

	self = g_object_new(MARKDOWN_TYPE_VIEWER, "config", conf, NULL);

	/* Cause the view to be updated whenever the config changes. */
	self->priv->prop_handle = g_signal_connect_swapped(self->priv->conf, "notify",
		G_CALLBACK(markdown_viewer_queue_update), self);

	self->priv->web = md_webview_new(scroll_sync_get_script(), &webview_callbacks, self);
	gtk_box_pack_start(GTK_BOX(self), self->priv->web, TRUE, TRUE, 0);
	gtk_widget_show(self->priv->web);

	return GTK_WIDGET(self);
}

static void
replace_all(GString *haystack, const gchar *needle, const gchar *replacement)
{
	gchar *ptr;
	gsize needle_len = strlen(needle);
	gsize replacement_len = strlen(replacement);
	goffset offset = 0;

	/* For each occurrence of needle in haystack */
	while ((ptr = strstr(haystack->str + offset, needle)) != NULL) {
		offset = ptr - haystack->str;
		g_string_erase(haystack, offset, needle_len);
		g_string_insert(haystack, offset, replacement);
		offset += replacement_len;
	}
}

/* The page template with the settings filled in; @@markdown@@ is left in */
static gchar *
build_shell(MarkdownViewer *self)
{
	guint font_point_size = 0, code_font_point_size = 0;
	gchar *font_name = NULL, *code_font_name = NULL;
	gchar *bg_color = NULL, *fg_color = NULL;
	gchar font_pt_size[10] = { 0 };
	gchar code_font_pt_size[10] = { 0 };
	const gchar *tmpl_text;
	GString *tmpl;

	g_object_get(self->priv->conf,
		"font-name", &font_name,
		"code-font-name", &code_font_name,
		"font-point-size", &font_point_size,
		"code-font-point-size", &code_font_point_size,
		"bg-color", &bg_color,
		"fg-color", &fg_color,
		NULL);
	g_snprintf(font_pt_size, 10, "%d", font_point_size);
	g_snprintf(code_font_pt_size, 10, "%d", code_font_point_size);

	tmpl_text = markdown_config_get_template_text(self->priv->conf);
	if (!tmpl_text || !strstr(tmpl_text, "@@markdown@@"))
		tmpl_text = MD_FALLBACK_TEMPLATE;
	tmpl = g_string_new(tmpl_text);

	replace_all(tmpl, "@@font_name@@", font_name);
	replace_all(tmpl, "@@code_font_name@@", code_font_name);
	replace_all(tmpl, "@@font_point_size@@", font_pt_size);
	replace_all(tmpl, "@@code_font_point_size@@", code_font_pt_size);
	replace_all(tmpl, "@@bg_color@@", bg_color);
	replace_all(tmpl, "@@fg_color@@", fg_color);

	g_free(font_name);
	g_free(code_font_name);
	g_free(bg_color);
	g_free(fg_color);

	return g_string_free(tmpl, FALSE);
}

/* What the page depends on besides its content: the template with the
 * settings, and MathJax, which is added once the page is loaded */
static gchar *
build_page_key(MarkdownViewer *self, const gchar *shell)
{
	gchar *mathjax_url = markdown_config_get_mathjax_url(self->priv->conf);
	gchar *key = g_strdup_printf("%d %s\n%s",
		markdown_config_get_enable_mathjax(self->priv->conf), mathjax_url ? mathjax_url : "", shell);

	g_free(mathjax_url);
	return key;
}

/* Whether an event handler attribute (onload=, onerror=, ...) starts at p */
static gboolean
is_event_handler(const gchar *p)
{
	const gchar *q = p + 2;

	if (g_ascii_strncasecmp(p, "on", 2) != 0 || !g_ascii_isalpha(*q))
		return FALSE;
	while (g_ascii_isalpha(*q))
		q++;
	while (g_ascii_isspace(*q))
		q++;
	return *q == '=';
}

/* Whether the HTML contains scripts that run when it is set as content:
 * <script>, elements that can run scripts of their own (<iframe>, <object>,
 * <embed>), and event handler attributes.  Looked for byte-wise (the HTML
 * may not be valid UTF-8), erring on the side of finding them, which only
 * costs a reload. */
static gboolean
has_script(const gchar *html)
{
	static const gchar *const elements[] = { "script", "iframe", "object", "embed" };
	const gchar *p, *q;
	guint i;

	/* Tags start with '<' and a letter (other '<' are text); scanning
	 * goes on after the end of each tag, which keeps it linear */
	for (p = strchr(html, '<'); p; p = strchr(p, '<')) {
		if (!g_ascii_isalpha(p[1])) {
			p++;
			continue;
		}
		for (i = 0; i < G_N_ELEMENTS(elements); i++) {
			if (g_ascii_strncasecmp(p + 1, elements[i], strlen(elements[i])) == 0)
				return TRUE;
		}

		/* The attributes up to the end of the tag, read as the HTML parser
		 * does: a name (at least one character, which may be '=' or a
		 * quote), then optionally '=' and a value, quoted or up to the
		 * next blank (quotes and '=' in it are part of it) */
		for (q = p + 1; *q && !g_ascii_isspace(*q) && *q != '/' && *q != '>'; q++);
		while (*q && *q != '>') {
			if (g_ascii_isspace(*q) || *q == '/') {
				q++;
				continue;
			}
			if (is_event_handler(q))
				return TRUE;
			for (q++; *q && !g_ascii_isspace(*q) && *q != '/' && *q != '>' && *q != '='; q++);
			while (g_ascii_isspace(*q))
				q++;
			if (*q != '=')
				continue;
			for (q++; g_ascii_isspace(*q); q++);
			if (*q == '"' || *q == '\'') {
				const gchar *close = strchr(q + 1, *q);

				/* The rest of the text is in the value */
				if (!close)
					return FALSE;
				q = close + 1;
			} else {
				while (*q && !g_ascii_isspace(*q) && *q != '>')
					q++;
			}
		}
		if (!*q)
			break;
		p = q + 1;
	}
	return FALSE;
}

/* Case-insensitive strstr() for ASCII 'needle' */
static const gchar *
find_ascii_nocase(const gchar *haystack, const gchar *needle)
{
	gsize n = strlen(needle);

	for (; *haystack; haystack++) {
		if (g_ascii_strncasecmp(haystack, needle, n) == 0)
			return haystack;
	}
	return NULL;
}

/* Whether the template has scripts that have to run again for new content,
 * so that the page must be reloaded for it: scripts other than MathJax's
 * (the page script re-typesets updates), unless the template handles the
 * "geany-markdown-update" event that the page script dispatches after it
 * replaced the content. */
static gboolean
template_needs_reload(const gchar *shell)
{
	const gchar *p = shell;

	if (strstr(shell, "geany-markdown-update"))
		return FALSE;
	while ((p = find_ascii_nocase(p, "<script")) != NULL) {
		const gchar *end = find_ascii_nocase(p + 7, "</script");
		gchar *script = g_ascii_strdown(p, end ? end - p : -1);
		gboolean mathjax = strstr(script, "mathjax") != NULL;

		g_free(script);
		if (!mathjax)
			return TRUE;
		if (!end)
			break;
		p = end;
	}
	return FALSE;
}

static gchar *
fill_shell(const gchar *shell, const gchar *content)
{
	GString *page = g_string_new(shell);

	replace_all(page, "@@markdown@@", content);
	return g_string_free(page, FALSE);
}

/* Copy the text of the shown document */
static void
refresh_text(MarkdownViewer *self)
{
	GeanyDocument *doc = markdown_viewer_get_document(self);

	if (doc) {
		update_internal_text(self,
			(const gchar *) scintilla_send_message(doc->editor->sci, SCI_GETCHARACTERPOINTER, 0, 0));
	} else if (!self->priv->text) {
		update_internal_text(self, "");
	}
}

static gint
count_lines(const gchar *text)
{
	gint n = 1;

	for (; *text; text++) {
		if (*text == '\n' || (*text == '\r' && text[1] != '\n'))
			n++;
	}
	return n;
}

/* Convert the Markdown text to HTML.  With with_lines, block elements get
 * data-line attributes holding their source lines (for scroll sync). */
static gchar *
render_markdown(MarkdownViewer *self, gboolean with_lines)
{
	refresh_text(self);
	return md_render_html(self->priv->text->str,
		(with_lines ? MD_RENDER_SOURCE_LINES : 0) | MD_RENDER_HEADING_IDS);
}

static gchar *
build_base_uri(MarkdownViewer *self)
{
	GeanyDocument *doc = markdown_viewer_get_document(self);
	gchar *base_path, *base_uri;
	GError *error = NULL;

	/* If the document has a known path (ie. is saved), use that,
	 * substituting the file's basename for `index.html`. */
	if (doc && doc->real_path != NULL) {
		gchar *base_dir = g_path_get_dirname(doc->real_path);
		base_path = g_build_filename(base_dir, "index.html", NULL);
		g_free(base_dir);
	}
	/* Otherwise assume use a file `index.html` in the current working directory. */
	else {
		gchar *cwd = g_get_current_dir();
		base_path = g_build_filename(cwd, "index.html", NULL);
		g_free(cwd);
	}

	base_uri = g_filename_to_uri(base_path, NULL, &error);
	if (base_uri == NULL) {
		g_warning("failed to encode path '%s' as URI: %s", base_path, error->message);
		g_error_free(error);
		base_uri = g_strdup("file://./index.html");
		g_debug("using phony base URI '%s', broken relative paths are likely", base_uri);
	}
	g_free(base_path);
	return base_uri;
}

/**
 * Get the HTML for the current markdown text with optional scroll markers
 * @param self The MarkdownViewer instance
 * @param with_markers TRUE to include the data-line attributes used for
 *        scroll sync, FALSE to omit them
 * @return The generated HTML string (must be freed by caller)
 */
gchar *
markdown_viewer_get_html_ex(MarkdownViewer *self, gboolean with_markers)
{
	gchar *body = render_markdown(self, with_markers);
	gchar *shell = build_shell(self);
	gchar *html = fill_shell(shell, body);

	g_free(body);
	g_free(shell);
	return html;
}

/* Replace the content of the loaded page and show the editor position */
static void
update_page(MarkdownViewer *self, gchar *body, gint n_lines)
{
	ScrollSyncPos pos;

	if (!g_utf8_validate(body, -1, NULL)) {
		gchar *valid = g_utf8_make_valid(body, -1);
		update_page(self, valid, n_lines);
		g_free(valid);
		return;
	}

	get_sync_pos(self, TRUE, &pos);
	{
		gchar line[G_ASCII_DTOSTR_BUF_SIZE], frac[G_ASCII_DTOSTR_BUF_SIZE];
		gchar caret[G_ASCII_DTOSTR_BUF_SIZE];
		gchar *html = md_webview_js_string(body);
		gchar *script = g_strdup_printf("geanyMarkdown.update(%s, %d, %s, %s, %s);",
			html, n_lines, js_number(line, pos.line), js_number(frac, pos.frac),
			js_number(caret, pos.caret));

		run_page_script(self, script);
		g_free(script);
		g_free(html);
	}
}

static void
load_page(MarkdownViewer *self, const gchar *shell, const gchar *key, const gchar *body,
	gint n_lines, const gchar *base_uri)
{
	gchar *content, *html;

	/* The page reports its serial when it is ready, which tells it from a
	 * page it replaces */
	self->priv->page_serial++;
	content = g_strdup_printf("<div id=\"" MD_CONTENT_ID "\" data-lines=\"%d\" data-serial=\"%u\">%s</div>",
		n_lines, self->priv->page_serial, body);
	html = fill_shell(shell, content);

	DBG_FMT_LOG("PREVIEW: loading page %u, base %s", self->priv->page_serial, base_uri);
	self->priv->replacing_load = TRUE;
	self->priv->page_has_script = has_script(body);
	self->priv->page_doc_id = self->priv->doc_id;
	self->priv->page_ready = FALSE;
	self->priv->update_when_ready = FALSE;
	g_free(self->priv->page_key);
	self->priv->page_key = g_strdup(key);
	g_free(self->priv->page_base_uri);
	self->priv->page_base_uri = g_strdup(base_uri);

	md_webview_load_html(self->priv->web, html, base_uri);

	g_free(html);
	g_free(content);
}

static gboolean
markdown_viewer_update_view(MarkdownViewer *self)
{
	MarkdownViewerPrivate *priv = self->priv;
	gint64 start = g_get_monotonic_time();
	gchar *body, *shell, *key, *base_uri;
	gboolean same_page;
	gint n_lines;

	priv->update_handle = 0;

	body = render_markdown(self, TRUE);
	n_lines = count_lines(priv->text->str);
	shell = build_shell(self);
	key = build_page_key(self, shell);
	base_uri = build_base_uri(self);
	/* A new page for another document, so that scripts of the previous one
	 * do not keep running.  Scripts in the document only run when the page
	 * loads, not when its content is replaced, and event handlers run each
	 * time it is replaced: documents with scripts are loaded each time, as
	 * without in-place updates (and once more when the scripts were removed,
	 * to stop them).  So are templates whose scripts process the content. */
	same_page = priv->page_key && g_strcmp0(key, priv->page_key) == 0 &&
		g_strcmp0(base_uri, priv->page_base_uri) == 0 &&
		priv->page_doc_id == priv->doc_id && !priv->page_has_script && !has_script(body) &&
		!template_needs_reload(shell);

	if (same_page && priv->page_ready) {
		update_page(self, body, n_lines);
		/* The update synced the preview */
		if (priv->sync_handle) {
			g_source_remove(priv->sync_handle);
			priv->sync_handle = 0;
		}
		priv->sync_caret = FALSE;
	} else if (same_page) {
		/* Still loading this page: update it once it is ready */
		priv->update_when_ready = TRUE;
	} else {
		load_page(self, shell, key, body, n_lines, base_uri);
	}

	g_free(base_uri);
	g_free(key);
	g_free(shell);
	g_free(body);

	priv->render_usec = g_get_monotonic_time() - start;
	DBG_FMT_LOG("PREVIEW: update took %" G_GINT64_FORMAT " us", priv->render_usec);

	return G_SOURCE_REMOVE;
}

void
markdown_viewer_queue_update(MarkdownViewer *self)
{
	g_return_if_fail(MARKDOWN_IS_VIEWER(self));
	if (self->priv->update_handle == 0) {
		/* Render at most about every second render time for big documents,
		 * to keep typing responsive */
		guint delay_ms = (guint) MIN(self->priv->render_usec / 500, 500);

		if (delay_ms < 20) {
			self->priv->update_handle = g_idle_add(
				(GSourceFunc) markdown_viewer_update_view, self);
		} else {
			self->priv->update_handle = g_timeout_add(delay_ms,
				(GSourceFunc) markdown_viewer_update_view, self);
		}
	}
}

/* Show plain text (Markdown) instead of a document */
void
markdown_viewer_set_markdown(MarkdownViewer *self, const gchar *text)
{
	g_return_if_fail(MARKDOWN_IS_VIEWER(self));
	self->priv->doc = NULL;
	self->priv->doc_id = 0;
	g_object_set(self, "text", text, NULL);
	markdown_viewer_queue_update(self);
}

/**
 * Show a document in the preview.  The preview follows the document's text
 * and, with scroll sync, its editor.
 */
void
markdown_viewer_set_document(MarkdownViewer *self, GeanyDocument *doc)
{
	g_return_if_fail(MARKDOWN_IS_VIEWER(self));
	g_return_if_fail(DOC_VALID(doc));

	if (markdown_viewer_get_document(self) == doc)
		return;

	self->priv->doc = doc;
	self->priv->doc_id = doc->id;
	self->priv->scroll_y = 0;
	self->priv->expect_editor_state = FALSE;
	markdown_viewer_queue_update(self);
}

/**
 * Tell the preview that the editor of the shown document scrolled or that
 * its caret moved.
 */
void
markdown_viewer_editor_moved(MarkdownViewer *self, gboolean caret_moved)
{
	ScintillaObject *sci;

	g_return_if_fail(MARKDOWN_IS_VIEWER(self));

	sci = get_sync_sci(self);
	if (!sci || self->priv->moving_editor)
		return;

	if (self->priv->expect_editor_state) {
		ScrollSyncEditorState state;

		/* Ignore the notifications caused by the preview moving the editor */
		scroll_sync_get_editor_state(sci, &state);
		if (scroll_sync_editor_state_equal(&state, &self->priv->expected_editor_state))
			return;
		self->priv->expect_editor_state = FALSE;
	}
	queue_sync(self, caret_moved);
}
