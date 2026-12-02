/*
 * footnote_processor.h - Comprehensive footnote processing for Geany markdown
 *
 * This header provides proper footnote functionality including:
 * - Footnote reference numbering ([^id] -> [^1], [^2], etc.)
 * - Footnote collection and placement at document end
 * - Proper formatting with line breaks
 * - Support for both table and document contexts
 *
 * Copyright 2024 The Geany contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef FOOTNOTE_PROCESSOR_H
#define FOOTNOTE_PROCESSOR_H

#include <glib.h>

G_BEGIN_DECLS

/**
 * Check if text contains footnote references or definitions
 * @param text The text to check
 * @return TRUE if footnotes are found, FALSE otherwise
 */
gboolean footnote_processor_contains_footnotes(const gchar *text);

/**
 * Process a complete markdown document with footnotes
 * @param markdown_text The complete markdown text
 * @return Enhanced markdown with proper footnote processing, must be freed with g_free()
 */
gchar* footnote_processor_process_document(const gchar *markdown_text);

/*
 * Inline formatting of footnotes and table cells, which the Markdown parser
 * does not see: code spans and links are converted to HTML first and
 * replaced by placeholders, so that the emphasis rules applied afterwards
 * neither change code nor URLs.
 */

/**
 * Convert the inline code spans of a text to HTML (with escaped content)
 * and replace them by placeholders.
 * @param text Inline Markdown text
 * @param spans Array of strings with g_free() as free function, receives
 *        the HTML of the placeholders
 * @return The text with placeholders, must be freed with g_free()
 */
gchar *markdown_protect_code_spans(const gchar *text, GPtrArray *spans);

/**
 * Convert images, links ([text](url "title")) and autolinks (<http://...>,
 * <user@host>) to HTML, replacing the tags by placeholders.  The text of
 * links stays in the text, so that it can still be formatted.
 * @param text Inline Markdown text, e.g. from markdown_protect_code_spans()
 * @param spans As for markdown_protect_code_spans()
 * @return The text with placeholders, must be freed with g_free()
 */
gchar *markdown_protect_links(const gchar *text, GPtrArray *spans);

/**
 * Find the parts of 'text' that are code: fenced (``` and ~~~) and indented
 * code blocks (also in list items and block quotes) and inline code spans.
 * Footnote, reference and math syntax must be left alone there.
 * @param text Markdown text
 * @return An array of strlen(text) + 1 flags, TRUE for bytes inside code,
 *         must be freed with g_free()
 */
gboolean *markdown_find_code(const gchar *text);

/**
 * Replace placeholders by their HTML.
 * @param text Text with placeholders, freed by this function
 * @param spans The HTML of the placeholders
 * @return The text with the HTML, must be freed with g_free()
 */
gchar *markdown_restore_protected(gchar *text, GPtrArray *spans);

G_END_DECLS

#endif /* FOOTNOTE_PROCESSOR_H */