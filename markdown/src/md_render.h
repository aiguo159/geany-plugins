/*
 * md_render.h - Markdown to HTML, shared by the Markdown and AI-Sidekick
 *               plugins
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef MARKDOWN_MD_RENDER_H
#define MARKDOWN_MD_RENDER_H

#include <glib.h>

G_BEGIN_DECLS

typedef enum
{
	/* data-line (and data-line-end, if longer) attributes on the block
	 * elements: their first (and last) source line, 1-based */
	MD_RENDER_SOURCE_LINES = 1 << 0,
	/* Typographic quotes, dashes and ellipses */
	MD_RENDER_SMART = 1 << 1,
	/* ids on the headings (for links to them) */
	MD_RENDER_HEADING_IDS = 1 << 2
} MdRenderFlags;

/**
 * Convert Markdown to HTML with the Markdown parser chosen at build time
 * (cmark-gfm; or peg-markdown with --enable-peg-markdown, kept for reference
 * only, not maintained nor tested).  Besides the
 * parser's Markdown: tables, footnotes, fenced code blocks, and TeX math
 * that is left alone for MathJax (see math_protect.h).  Raw HTML is kept.
 * @param markdown Markdown text (may be NULL)
 * @param flags MdRenderFlags
 * @return The HTML, must be freed with g_free()
 */
gchar *md_render_html(const gchar *markdown, MdRenderFlags flags);

/**
 * @return The name of the Markdown parser of the build
 */
const gchar *md_render_parser_name(void);

G_END_DECLS

#endif /* MARKDOWN_MD_RENDER_H */
