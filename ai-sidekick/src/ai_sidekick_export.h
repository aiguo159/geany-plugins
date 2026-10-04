/*
 *      ai_sidekick_export.h
 *
 *      Copyright 2026 Your Name <your.email@example.com>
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

#ifndef AI_SIDEKICK_EXPORT_H
#define AI_SIDEKICK_EXPORT_H

#include <glib.h>
#include <gtk/gtk.h>

G_BEGIN_DECLS

/* Detect if a string contains LaTeX math syntax ($$..$$ or $..$) */
gboolean ai_sidekick_has_math(const gchar *text);

/* Generate a full standalone HTML document with KaTeX / MathJax and styling */
gchar   *ai_sidekick_render_html_document(const gchar *markdown_body, const gchar *title);

/* Render a full multi-turn conversation into a themed standalone HTML document */
gchar   *ai_sidekick_render_html_conversation(GList *messages, const gchar *title);

/* Normalize math delimiters: converts \[...\] to $$...$$ and \(...\) to $...$ */
gchar   *ai_sidekick_normalize_math_delimiters(const gchar *text);

/* Normalize math in thought process: enclose equations in $ or $$ */
gchar   *ai_sidekick_normalize_thought_math(const gchar *text);

/* Render a full multi-turn conversation into Markdown */
gchar   *ai_sidekick_render_markdown_conversation(GList *messages, const gchar *title);

/* Export content to a temporary HTML file and open in default system browser */
gboolean ai_sidekick_export_and_open_browser(GtkWindow *parent, const gchar *markdown_body, const gchar *title);

/* Export a full conversation to a temporary HTML file and open in default system browser */
gboolean ai_sidekick_export_conversation_and_open_browser(GtkWindow *parent, GList *messages, const gchar *title);

/* Export conversation to user-selected file with file chooser dialog (format "md" or "html") */
gboolean ai_sidekick_export_conversation_to_file(GtkWindow *parent, gint64 conversation_id, const gchar *format);

G_END_DECLS

#endif /* AI_SIDEKICK_EXPORT_H */
