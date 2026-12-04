/*
 * md_render.c - Markdown to HTML, shared by the Markdown and AI-Sidekick
 *               plugins
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include <stdio.h>
#include <string.h>
#include <glib.h>

#include "html_post_processor.h"
#include "math_protect.h"
#include "md_render.h"

#ifdef MD_PARSER_PEG
/* peg-markdown (--enable-peg-markdown): kept for reference only, not
 * maintained nor tested */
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
/* cmark-gfm (MD_PARSER_CMARK_GFM): CommonMark with GitHub's extensions */
# include "cmark-gfm.h"
# include "cmark-gfm-core-extensions.h"

/* The GitHub Flavored Markdown extensions (footnotes are an option) */
static const gchar *const extension_names[] = {
	"table", "strikethrough", "autolink", "tasklist", NULL
};

/* Replace cmark's data-sourcepos="L1:C1-L2:C2" by data-line="L1" and, if
 * L2 > L1, data-line-end="L2" (the attributes of peg-markdown, which the
 * preview's scroll sync uses).  The footnotes are at the end of the page,
 * their lines in the middle of the source: they get none. */
static gchar *normalize_source_lines(gchar *html)
{
	static const gchar attr[] = " data-sourcepos=\"";
	const gchar *footnotes = strstr(html, "<section class=\"footnotes\"");
	GString *out = g_string_sized_new(strlen(html));
	const gchar *p = html, *a;

	while ((a = strstr(p, attr)) != NULL)
	{
		const gchar *v = a + strlen(attr);
		const gchar *close = strchr(v, '"');
		gint line, line_end;

		g_string_append_len(out, p, a - p);
		if (!close)
		{
			p = a;
			break;
		}
		if ((!footnotes || a < footnotes) &&
			sscanf(v, "%d:%*d-%d:%*d", &line, &line_end) == 2 && line > 0)
		{
			g_string_append_printf(out, " data-line=\"%d\"", line);
			if (line_end > line)
				g_string_append_printf(out, " data-line-end=\"%d\"", line_end);
		}
		p = close + 1;
	}
	g_string_append(out, p);
	g_free(html);
	return g_string_free(out, FALSE);
}

static gchar *parse(const gchar *text, MdRenderFlags flags)
{
	/* Raw HTML is kept, as by peg-markdown: the preview shows the user's
	 * own documents, AI-Sidekick's page allows no scripts of its own */
	int options = CMARK_OPT_UNSAFE | CMARK_OPT_FOOTNOTES;
	const gchar *const *name;
	cmark_parser *parser;
	cmark_node *doc;
	char *out;
	gchar *html;

	if (flags & MD_RENDER_SOURCE_LINES)
		options |= CMARK_OPT_SOURCEPOS;
	if (flags & MD_RENDER_SMART)
		options |= CMARK_OPT_SMART;

	cmark_gfm_core_extensions_ensure_registered();
	parser = cmark_parser_new(options);
	for (name = extension_names; *name; name++)
	{
		cmark_syntax_extension *ext = cmark_find_syntax_extension(*name);

		if (ext)
			cmark_parser_attach_syntax_extension(parser, ext);
	}
	cmark_parser_feed(parser, text, strlen(text));
	doc = cmark_parser_finish(parser);
	out = cmark_render_html(doc, options, cmark_parser_get_syntax_extensions(parser));
	html = g_strdup(out ? out : "");
	cmark_get_default_mem_allocator()->free(out);
	cmark_node_free(doc);
	cmark_parser_free(parser);

	if (flags & MD_RENDER_SOURCE_LINES)
		html = normalize_source_lines(html);
	return html;
}

const gchar *md_render_parser_name(void)
{
	return "cmark-gfm";
}
#endif

/* The text with a line feed for each lone carriage return (line ends of
 * old Mac files, which the parser and the viewer take as line breaks too),
 * or NULL if it has none */
static gchar *normalize_line_ends(const gchar *text)
{
	const gchar *p;
	gchar *copy, *q;

	for (p = strchr(text, '\r'); p && p[1] == '\n'; p = strchr(p + 1, '\r'))
		;
	if (!p)
		return NULL;
	copy = g_strdup(text);
	for (q = copy; (q = strchr(q, '\r')) != NULL; q++)
	{
		if (q[1] != '\n')
			*q = '\n';
	}
	return copy;
}

gchar *md_render_html(const gchar *markdown, MdRenderFlags flags)
{
	GPtrArray *maths = g_ptr_array_new_with_free_func(g_free);
	gchar *normalized = normalize_line_ends(markdown ? markdown : "");
	gchar *protected, *html;

	protected = markdown_protect_math(normalized ? normalized : markdown ? markdown : "", maths);
	g_free(normalized);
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
