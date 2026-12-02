/*
 * md_render.c - Markdown to HTML, shared by the Markdown and AI-Sidekick
 *               plugins
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include <string.h>
#include <glib.h>

#include "html_post_processor.h"
#include "math_protect.h"
#include "md_render.h"

#ifdef MD_PARSER_PEG
/* peg-markdown: a fallback, not maintained for new features */
# include "markdown_lib.h"
# include "table_processor.h"

static gchar *parse(const gchar *text, MdRenderFlags flags)
{
	gint extensions = 0;
	gchar *pre, *html;

	if (flags & MD_RENDER_SOURCE_LINES)
		extensions |= EXT_SOURCE_LINES;
	if (flags & MD_RENDER_SMART)
		extensions |= EXT_SMART;

	/* The parser knows no footnotes and tables: converted first, keeping
	 * the line numbers */
	pre = markdown_preprocess(text, (flags & MD_RENDER_SOURCE_LINES) != 0);
	html = markdown_to_string(pre, extensions, HTML_FORMAT);
	g_free(pre);
	return html ? html : g_strdup("");
}

const gchar *md_render_parser_name(void)
{
	return "peg-markdown";
}
#else
# error "No Markdown parser: define MD_PARSER_PEG"
#endif

gchar *md_render_html(const gchar *markdown, MdRenderFlags flags)
{
	GPtrArray *maths = g_ptr_array_new_with_free_func(g_free);
	gchar *protected, *html;

	protected = markdown_protect_math(markdown ? markdown : "", maths);
	html = parse(protected, flags);
	g_free(protected);
	html = markdown_restore_math(html, maths);
	g_ptr_array_unref(maths);

	if (flags & MD_RENDER_HEADING_IDS)
	{
		gchar *anchored = html_process_anchor_ids(html);

		g_free(html);
		html = html_add_heading_anchor_ids(anchored);
		g_free(anchored);
	}
	return html;
}
