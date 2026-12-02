/*
 * viewer.h - Part of the Geany Markdown plugin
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

#ifndef MARKDOWN_VIEWER_H
#define MARKDOWN_VIEWER_H 1

#include <gtk/gtk.h>
#include <geanyplugin.h>

G_BEGIN_DECLS

#include "conf.h"

#define MARKDOWN_TYPE_VIEWER             (markdown_viewer_get_type ())
#define MARKDOWN_VIEWER(obj)             (G_TYPE_CHECK_INSTANCE_CAST ((obj), MARKDOWN_TYPE_VIEWER, MarkdownViewer))
#define MARKDOWN_VIEWER_CLASS(klass)     (G_TYPE_CHECK_CLASS_CAST ((klass), MARKDOWN_TYPE_VIEWER, MarkdownViewerClass))
#define MARKDOWN_IS_VIEWER(obj)          (G_TYPE_CHECK_INSTANCE_TYPE ((obj), MARKDOWN_TYPE_VIEWER))
#define MARKDOWN_IS_VIEWER_CLASS(klass)  (G_TYPE_CHECK_CLASS_TYPE ((klass), MARKDOWN_TYPE_VIEWER))
#define MARKDOWN_VIEWER_GET_CLASS(obj)   (G_TYPE_INSTANCE_GET_CLASS ((obj), MARKDOWN_TYPE_VIEWER, MarkdownViewerClass))

typedef struct _MarkdownViewer         MarkdownViewer;
typedef struct _MarkdownViewerClass    MarkdownViewerClass;
typedef struct _MarkdownViewerPrivate  MarkdownViewerPrivate;

/* A box with the web view of the preview (see md_webview.h) */
struct _MarkdownViewer
{
  GtkBox parent;
  MarkdownViewerPrivate *priv;
};

struct _MarkdownViewerClass
{
  GtkBoxClass parent_class;
};

GType markdown_viewer_get_type(void);
GtkWidget *markdown_viewer_new(MarkdownConfig *conf);
void markdown_viewer_set_markdown(MarkdownViewer *self, const gchar *text);
void markdown_viewer_queue_update(MarkdownViewer *self);
gchar *markdown_viewer_get_html_ex(MarkdownViewer *self, gboolean with_markers);

/* Document shown in the preview */
void markdown_viewer_set_document(MarkdownViewer *self, GeanyDocument *doc);
GeanyDocument *markdown_viewer_get_document(MarkdownViewer *self);

/* Scroll synchronization: the editor of the shown document scrolled or its
 * caret moved */
void markdown_viewer_editor_moved(MarkdownViewer *self, gboolean caret_moved);

G_END_DECLS

#endif /* __MARKDOWNVIEWER_H__ */
