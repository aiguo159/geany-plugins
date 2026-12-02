/*
 * table_processor.h - GitHub-flavored Markdown table processing for Geany
 *
 * This header provides table enhancement functionality that works with
 * any markdown backend (PEG-markdown, Discount, etc.) by converting markdown
 * table syntax to HTML tables before the text is parsed.
 *
 * Copyright 2024 The Geany contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef TABLE_PROCESSOR_H
#define TABLE_PROCESSOR_H

#include <glib.h>

G_BEGIN_DECLS

/**
 * Check if markdown text contains table syntax
 * @param markdown_text The original markdown text
 * @return TRUE if table syntax is detected, FALSE otherwise
 */
gboolean markdown_contains_tables(const gchar *markdown_text);

/**
 * Enhanced markdown to HTML conversion with table support
 * @param markdown_text The markdown text to convert
 * @param extensions Extension flags for markdown processing
 * @return HTML with table support, must be freed with g_free()
 */
gchar* markdown_to_html_with_tables(const gchar *markdown_text, gint extensions);

/**
 * Pre-process Markdown text for the Markdown parser: footnotes and tables
 * are converted to HTML.  Line numbers of the text are preserved, so that
 * the parser's source lines refer to the original text.
 * @param markdown_text The markdown text to convert
 * @param with_source_lines Add data-line="N" attributes to generated tables
 * @return Pre-processed Markdown text, must be freed with g_free()
 */
gchar *markdown_preprocess(const gchar *markdown_text, gboolean with_source_lines);

G_END_DECLS

#endif /* TABLE_PROCESSOR_H */