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

#include "config.h"
#include <string.h>
#include <gtk/gtk.h>
#include <webkit2/webkit2.h>
#include <geanyplugin.h>
#ifndef FULL_PRICE
# include <mkdio.h>
#else
# include "markdown_lib.h"
#endif
#include "table_processor.h"
#include "footnote_processor.h"
#include "scroll_sync.h"
#include "html_post_processor.h"
#include "viewer.h"
#include "conf.h"

/* For JSC (JavaScriptCore) support */
#include <jsc/jsc.h>

#define MD_ENC_MAX 256

enum
{
  PROP_0,
  PROP_CONFIG,
  PROP_TEXT,
  PROP_ENCODING,
  N_PROPERTIES
};

struct _MarkdownViewerPrivate
{
  MarkdownConfig *conf;
  gulong load_handle;
  guint update_handle;
  gulong prop_handle;
  GString *text;
  gchar enc[MD_ENC_MAX];
  gdouble vscroll_pos;
  gdouble hscroll_pos;
  ScrollSyncManager *scroll_sync; /* Scroll synchronization manager */
};

static void markdown_viewer_finalize (GObject *object);
static void on_script_message_received(WebKitUserContentManager *manager,
                                       WebKitJavascriptResult   *result,
                                       MarkdownViewer           *self);

static GParamSpec *viewer_props[N_PROPERTIES] = { NULL };

G_DEFINE_TYPE (MarkdownViewer, markdown_viewer, WEBKIT_TYPE_WEB_VIEW)

static GString *
update_internal_text(MarkdownViewer *self, const gchar *val)
{
  if (!self->priv->text) {
    self->priv->text = g_string_new(val);
  } else {
    gsize len = strlen(val);
    g_string_overwrite_len(self->priv->text, 0, val, len);
    g_string_truncate(self->priv->text, len);
  }
  /* TODO: queue re-draw */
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
    case PROP_ENCODING:
      strncpy(self->priv->enc, g_value_get_string(value), MD_ENC_MAX-1);
      self->priv->enc[MD_ENC_MAX-1] = '\0';  /* add 0 if MD_ENC_MAX exceeded */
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
      g_value_set_string(value, self->priv->text->str);
      break;
    case PROP_ENCODING:
      g_value_set_string(value, self->priv->enc);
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
  viewer_props[PROP_ENCODING] = g_param_spec_string("encoding", "TextEncoding",
    "The encoding of the Markdown text", "UTF-8", G_PARAM_READWRITE);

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

  /* Clean up scroll sync */
  if (self->priv->scroll_sync) {
    scroll_sync_manager_free(self->priv->scroll_sync);
    self->priv->scroll_sync = NULL;
  }

  if (self->priv->conf) {
    g_signal_handler_disconnect(self->priv->conf, self->priv->prop_handle);
    g_object_unref(self->priv->conf);
  }
  if (self->priv->text) {
    g_string_free(self->priv->text, TRUE);
  }
  G_OBJECT_CLASS(markdown_viewer_parent_class)->finalize(object);
}

static void
markdown_viewer_init(MarkdownViewer *self)
{
  self->priv = G_TYPE_INSTANCE_GET_PRIVATE(self, MARKDOWN_TYPE_VIEWER, MarkdownViewerPrivate);

  /* Initialize scroll sync manager */
  self->priv->scroll_sync = scroll_sync_manager_new(WEBKIT_WEB_VIEW(self));
}


GtkWidget *
markdown_viewer_new(MarkdownConfig *conf)
{
  MarkdownViewer *self;
  WebKitUserContentManager *content_manager;

  self = g_object_new(MARKDOWN_TYPE_VIEWER, "config", conf, NULL);

  /* Cause the view to be updated whenever the config changes. */
  self->priv->prop_handle = g_signal_connect_swapped(self->priv->conf, "notify",
      G_CALLBACK(markdown_viewer_queue_update), self);

  /* Register script message handler for preview-to-editor sync */
  /* This must be done after g_object_new() so the WebView is fully constructed */
  content_manager = webkit_web_view_get_user_content_manager(WEBKIT_WEB_VIEW(self));
  if (content_manager) {
    webkit_user_content_manager_register_script_message_handler(content_manager, "scrollSync");
    g_signal_connect(content_manager, "script-message-received::scrollSync",
                     G_CALLBACK(on_script_message_received), self);
  }

  return GTK_WIDGET(self);
}

static void
replace_all(MarkdownViewer *self,
            GString *haystack,
            const gchar *needle,
            const gchar *replacement)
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

static gchar *
template_replace(MarkdownViewer *self, const gchar *html_text)
{
  MarkdownConfigViewPos view_pos;
  guint font_point_size = 0, code_font_point_size = 0;
  gchar *font_name = NULL, *code_font_name = NULL;
  gchar *bg_color = NULL, *fg_color = NULL;
  gchar font_pt_size[10] = { 0 };
  gchar code_font_pt_size[10] = { 0 };
  GString *tmpl;

  { /* Read all the configuration settings into strings */
    g_object_get(self->priv->conf,
                 "view-pos", &view_pos,
                 "font-name", &font_name,
                 "code-font-name", &code_font_name,
                 "font-point-size", &font_point_size,
                 "code-font-point-size", &code_font_point_size,
                 "bg-color", &bg_color,
                 "fg-color", &fg_color,
                 NULL);
    g_snprintf(font_pt_size, 10, "%d", font_point_size);
    g_snprintf(code_font_pt_size, 10, "%d", code_font_point_size);
  }

  /* Load the template into a GString to be modified in place */
  tmpl = g_string_new(markdown_config_get_template_text(self->priv->conf));

  replace_all(self, tmpl, "@@font_name@@", font_name);
  replace_all(self, tmpl, "@@code_font_name@@", code_font_name);
  replace_all(self, tmpl, "@@font_point_size@@", font_pt_size);
  replace_all(self, tmpl, "@@code_font_point_size@@", code_font_pt_size);
  replace_all(self, tmpl, "@@bg_color@@", bg_color);
  replace_all(self, tmpl, "@@fg_color@@", fg_color);
  replace_all(self, tmpl, "@@markdown@@", html_text);

  g_free(font_name);
  g_free(code_font_name);
  g_free(bg_color);
  g_free(fg_color);

  return g_string_free(tmpl, FALSE);
}

static gboolean
push_scroll_pos(MarkdownViewer *self)
{
  GtkWidget *parent;
  gboolean pushed = FALSE;

  parent = gtk_widget_get_parent(GTK_WIDGET(self));
  if (GTK_IS_SCROLLED_WINDOW(parent)) {
    GtkAdjustment *adj;
    adj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(parent));
    self->priv->vscroll_pos = gtk_adjustment_get_value(adj);
    adj = gtk_scrolled_window_get_hadjustment(GTK_SCROLLED_WINDOW(parent));
    self->priv->hscroll_pos = gtk_adjustment_get_value(adj);
    pushed = TRUE;
  }

  return pushed;
}

static gboolean
pop_scroll_pos(MarkdownViewer *self)
{
  GtkWidget *parent = gtk_widget_get_parent(GTK_WIDGET(self));
  if (!GTK_IS_SCROLLED_WINDOW(parent))
    return FALSE;

  /* Restore the scroll position directly.  Do NOT call gtk_main_iteration()
   * here: this function runs inside the load-changed signal handler, and
   * draining the event queue re-entrantly can fire another load-changed event
   * before we return, recursively calling pop_scroll_pos and causing cascading
   * HTML reloads that make the preview scroll nonstop. */
  GtkAdjustment *adj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(parent));
  gtk_adjustment_set_value(adj, self->priv->vscroll_pos);
  adj = gtk_scrolled_window_get_hadjustment(GTK_SCROLLED_WINDOW(parent));
  gtk_adjustment_set_value(adj, self->priv->hscroll_pos);
  return TRUE;
}

static void
on_webview_load_changed(MarkdownViewer  *self,
                        WebKitLoadEvent  load_event,
                        WebKitWebView   *web_view)
{
  /* When the webkit is done loading, reset the scroll position. */
  if (load_event == WEBKIT_LOAD_FINISHED) {
    pop_scroll_pos(self);

    /* Inject MathJax support if enabled in config */
    if (markdown_config_get_enable_mathjax(self->priv->conf)) {
      gchar *mathjax_url = markdown_config_get_mathjax_url(self->priv->conf);
      gchar *mathjax_script = g_strdup_printf(
        "if (!document.getElementById('mathjax-script')) {"
        "  var script = document.createElement('script');"
        "  script.id = 'mathjax-script';"
        "  script.async = true;"
        "  script.src = '%s';"
        "  document.head.appendChild(script);"
        "}", mathjax_url);
      webkit_web_view_evaluate_javascript(web_view, mathjax_script, -1,
                                         NULL, NULL, NULL, NULL, NULL);
      g_free(mathjax_script);
      g_free(mathjax_url);
    }

    /* Inject JavaScript to handle clicks on elements with scroll sync IDs */
    const gchar *click_handler_script =
      "document.addEventListener('click', function(event) {"
      "  var target = event.target;"
      "  while (target && target !== document) {"
      "    var syncId = target.getAttribute('data-sync-id');"
      "    if (syncId) {"
      "      window.webkit.messageHandlers.scrollSync.postMessage(syncId);"
      "      break;"
      "    }"
      "    target = target.parentElement;"
      "  }"
      "}, false);";

    webkit_web_view_evaluate_javascript(web_view, click_handler_script, -1,
                                       NULL, NULL, NULL, NULL, NULL);
  }
}

/**
 * Handle messages from JavaScript (preview clicks)
 */
static void
on_script_message_received(WebKitUserContentManager *manager,
                          WebKitJavascriptResult   *result,
                          MarkdownViewer           *self)
{
  JSCValue *value = webkit_javascript_result_get_js_value(result);

  if (jsc_value_is_string(value)) {
    gchar *element_id = jsc_value_to_string(value);

    /* Trigger preview-to-editor sync */
    if (self->priv->scroll_sync) {
      scroll_sync_preview_to_editor(self->priv->scroll_sync, element_id);
    }

    g_free(element_id);
  }
}

/**
 * Get the HTML for the current markdown text with optional scroll markers
 * @param self The MarkdownViewer instance
 * @param with_markers TRUE to include scroll sync markers, FALSE to omit them
 * @return The generated HTML string (must be freed by caller)
 */
gchar *
markdown_viewer_get_html_ex(MarkdownViewer *self, gboolean with_markers)
{
  gchar *md_as_html, *html = NULL;

  /* Ensure the internal buffer is created */
  if (!self->priv->text) {
    update_internal_text(self, "");
  }

  {
    gchar *enhanced_markdown = NULL;

    /* Step 1: Process footnotes and tables comprehensively */
    if (footnote_processor_contains_footnotes(self->priv->text->str) ||
        markdown_contains_tables(self->priv->text->str)) {
      enhanced_markdown = markdown_to_html_with_tables(self->priv->text->str, 0);
    } else {
      enhanced_markdown = g_strdup(self->priv->text->str);
    }

#ifndef FULL_PRICE  /* this version using Discount markdown library
                     * is faster but may invoke endless discussions
                     * about the GPL and licenses similar to (but the
                     * same as) the old BSD 4-clause license being
                     * incompatible */
    MMIOT *doc;
    doc = mkd_string(enhanced_markdown, strlen(enhanced_markdown), 0);
    mkd_compile(doc, 0);
    if (mkd_document(doc, &md_as_html) != EOF) {
      gchar *html_anchored = html_process_anchor_ids(md_as_html);
      gchar *html_headed   = html_add_heading_anchor_ids(html_anchored);
      g_free(html_anchored);
      if (with_markers) {
        /* Add scroll sync IDs to HTML elements */
        gchar *html_with_ids = html_add_scroll_sync_ids(html_headed);
        html = template_replace(self, html_with_ids);

        /* Update scroll sync line mappings */
        /* IMPORTANT: Use original markdown text, not enhanced_markdown, because
         * enhanced_markdown has footnote definitions removed, which shifts line numbers */
        if (self->priv->scroll_sync) {
          scroll_sync_build_line_mapping(self->priv->scroll_sync, self->priv->text->str, html_with_ids);
        }

        g_free(html_with_ids);
      } else {
        /* Export without markers */
        html = template_replace(self, html_headed);
      }
      g_free(html_headed);
    }
    mkd_cleanup(doc);
#else /* this version is slower but is unquestionably GPL-friendly
       * and the lib also has much more readable/maintainable code */

    md_as_html = markdown_to_string(enhanced_markdown, 0, HTML_FORMAT);
    if (md_as_html) {
      gchar *html_anchored = html_process_anchor_ids(md_as_html);
      gchar *html_headed   = html_add_heading_anchor_ids(html_anchored);
      g_free(html_anchored);
      if (with_markers) {
        /* Add scroll sync IDs to HTML elements */
        gchar *html_with_ids = html_add_scroll_sync_ids(html_headed);
        html = template_replace(self, html_with_ids);

        /* Update scroll sync line mappings */
        /* IMPORTANT: Use original markdown text, not enhanced_markdown, because
         * enhanced_markdown has footnote definitions removed, which shifts line numbers */
        if (self->priv->scroll_sync) {
          scroll_sync_build_line_mapping(self->priv->scroll_sync, self->priv->text->str, html_with_ids);
        }

        g_free(html_with_ids);
      } else {
        /* Export without markers */
        html = template_replace(self, html_headed);
      }
      g_free(html_headed);
      g_free(md_as_html); /* TODO: become 100% convinced this wasn't
                           * malloc()'d outside of GLIB functions with
                           * libc allocator (probably same anyway). */
    }
#endif

    g_free(enhanced_markdown);
  }

  return html;
}

/**
 * Get the HTML for the current markdown text (with scroll markers for preview)
 * @param self The MarkdownViewer instance
 * @return The generated HTML string (must be freed by caller)
 */
gchar *
markdown_viewer_get_html(MarkdownViewer *self)
{
  /* Always include markers for preview */
  return markdown_viewer_get_html_ex(self, TRUE);
}

static gboolean
markdown_viewer_update_view(MarkdownViewer *self)
{
  gchar *html = markdown_viewer_get_html(self);

  push_scroll_pos(self);

  if (html) {
    gchar *base_path;
    gchar *base_uri; /* A file URI not a path URI; last component is stripped */
    GError *error = NULL;
    GeanyDocument *doc = document_get_current();

    /* If the current document has a known path (ie. is saved), use that,
     * substituting the file's basename for `index.html`. */
    if (DOC_VALID(doc) && doc->real_path != NULL) {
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

    /* Connect a signal handler (only needed once) to restore the scroll
     * position once the webview is reloaded. */
    if (self->priv->load_handle == 0) {
      self->priv->load_handle =
        g_signal_connect_swapped(WEBKIT_WEB_VIEW(self), "load-changed",
          G_CALLBACK(on_webview_load_changed), self);
    }

    webkit_web_view_load_html(WEBKIT_WEB_VIEW(self), html, base_uri);

    g_free(base_uri);
    g_free(html);
  }

  if (self->priv->update_handle != 0) {
    g_source_remove(self->priv->update_handle);
  }
  self->priv->update_handle = 0;

  return FALSE; /* When used as an idle handler, says to remove the source */
}

void
markdown_viewer_queue_update(MarkdownViewer *self)
{
  g_return_if_fail(MARKDOWN_IS_VIEWER(self));
  if (self->priv->update_handle == 0) {
    self->priv->update_handle = g_idle_add(
      (GSourceFunc) markdown_viewer_update_view, self);
  }
}

void
markdown_viewer_set_markdown(MarkdownViewer *self, const gchar *text, const gchar *encoding)
{
  g_return_if_fail(MARKDOWN_IS_VIEWER(self));
  g_object_set(self, "text", text, "encoding", encoding, NULL);
  markdown_viewer_queue_update(self);
}

/**
 * Enable scroll synchronization between editor and preview
 */
void
markdown_viewer_enable_scroll_sync(MarkdownViewer *self, GeanyEditor *editor)
{
  g_return_if_fail(MARKDOWN_IS_VIEWER(self));
  g_return_if_fail(editor != NULL);

  if (self->priv->scroll_sync) {
    /* Enable both directions of sync */
    scroll_sync_enable_editor_to_preview(self->priv->scroll_sync, editor);
    scroll_sync_enable_preview_to_editor(self->priv->scroll_sync);
  }
}

/**
 * Disable scroll synchronization
 */
void
markdown_viewer_disable_scroll_sync(MarkdownViewer *self)
{
  g_return_if_fail(MARKDOWN_IS_VIEWER(self));

  if (self->priv->scroll_sync) {
    scroll_sync_disable_all(self->priv->scroll_sync);
  }
}

/**
 * Manually synchronize preview to a specific line number
 */
void
markdown_viewer_sync_to_line(MarkdownViewer *self, gint line_number)
{
  g_return_if_fail(MARKDOWN_IS_VIEWER(self));

  if (self->priv->scroll_sync) {
    scroll_sync_handle_cursor_change(self->priv->scroll_sync, line_number);
  }
}
