/*
 * math_protect.c - Keep TeX math away from the Markdown parser
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include <string.h>
#include <glib.h>

#include "footnote_processor.h"
#include "math_protect.h"

/* Placeholders are MATH_START <index> MATH_END, with "\n" MATH_LINE before
 * MATH_END for each line break of the math (a line that is not blank, so
 * that a paragraph goes on).  The marks are Unicode private use characters:
 * no Markdown syntax, and HTML escaping (g_markup_escape_text()) leaves them
 * alone, unlike control characters.  For the parser they are like letters;
 * a $ (no Markdown syntax either) next to them is punctuation, as the
 * delimiters of the math are: whether emphasis or quotes next to math open
 * or close depends on that (see guard_side()). */
#define MATH_START "\xee\x80\x80"	/* U+E000 */
#define MATH_END "\xee\x80\x81"		/* U+E001 */
#define MATH_LINE "\xee\x80\x82"	/* U+E002 */
/* After a $ that is no math (a price, \$): restored as <span>$</span>, so
 * that MathJax, which pairs any two $, does not take it for math either */
#define MATH_DOLLAR "\xee\x80\x83"	/* U+E003 */
#define MARK_LEN 3

/* What the search for math knows of a text */
typedef struct
{
	const gchar *text;
	gsize len;
	/* Where no math is looked for: code, raw HTML, autolinks, link
	 * destinations and URLs */
	gboolean *no_math;
	/* The lines of GFM tables (len + 1 flags) */
	guint8 *table_row;
} Scan;

/* HTML element names: tags with them are raw HTML, other "tags" (as in
 * "$<x>$") are text */
static const gchar *const html_elements[] = {
	"a", "abbr", "address", "area", "article", "aside", "audio", "b", "base", "bdi",
	"bdo", "big", "blockquote", "body", "br", "button", "canvas", "caption", "center",
	"cite", "code", "col", "colgroup", "data", "datalist", "dd", "del", "details", "dfn",
	"dialog", "dir", "div", "dl", "dt", "em", "embed", "fieldset", "figcaption", "figure",
	"font", "footer", "form", "frame", "frameset", "h1", "h2", "h3", "h4", "h5", "h6",
	"head", "header", "hgroup", "hr", "html", "i", "iframe", "img", "input", "ins", "kbd",
	"label", "legend", "li", "link", "main", "map", "mark", "math", "menu", "meta",
	"meter", "nav", "nobr", "noframes", "noscript", "object", "ol", "optgroup", "option",
	"output", "p", "param", "picture", "pre", "progress", "q", "rp", "rt", "ruby", "s",
	"samp", "script", "search", "section", "select", "slot", "small", "source", "span",
	"strike", "strong", "style", "sub", "summary", "sup", "svg", "table", "tbody", "td",
	"template", "textarea", "tfoot", "th", "thead", "time", "title", "tr", "track", "tt",
	"u", "ul", "var", "video", "wbr"
};

/* The elements whose content is raw text in an HTML block */
static const gchar *const raw_tags[] = { "script", "style", "pre", "textarea" };

static gboolean is_space(gchar c)
{
	return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

static const gchar *skip_blanks(const gchar *p)
{
	while (*p == ' ' || *p == '\t')
		p++;
	return p;
}

/* p after at most 'max' spaces */
static const gchar *skip_indent(const gchar *p, gint max)
{
	gint n = 0;

	while (*p == ' ' && n < max)
	{
		p++;
		n++;
	}
	return p;
}

/* Whether the line starting at p is blank */
static gboolean line_is_blank(const gchar *p)
{
	while (*p == ' ' || *p == '\t' || *p == '\r')
		p++;
	return *p == '\n' || *p == '\0';
}

/* The end of the line at p: its line break or the end of the text */
static const gchar *line_end(const gchar *p)
{
	return p + strcspn(p, "\n");
}

/* The line at 'line' after its block quote markers ("> > "), with any
 * indentation before the first one (a quote in a list item), at most 3
 * spaces before the others; *depth (if not NULL) receives their number */
static const gchar *skip_quotes(const gchar *line, gint *depth)
{
	const gchar *p = line, *end = line;
	gint n = 0;

	for (;;)
	{
		p = n == 0 ? skip_blanks(p) : skip_indent(p, 3);
		if (*p != '>')
			break;
		p++;
		if (*p == ' ' || *p == '\t')
			p++;
		end = p;
		n++;
	}
	if (depth)
		*depth = n;
	return end;
}

static gsize quote_prefix_len(const gchar *line)
{
	return skip_quotes(line, NULL) - line;
}

/* Whether p (after the indentation of its line) is an ATX heading */
static gboolean is_atx_heading(const gchar *p)
{
	gint n = 0;

	while (p[n] == '#')
		n++;
	return n >= 1 && n <= 6 && (is_space(p[n]) || p[n] == '\0');
}

/* Whether the line at p (after its indentation) is a thematic break */
static gboolean is_thematic_break(const gchar *p)
{
	gchar c = *p;
	gint n = 0;

	if (c != '-' && c != '*' && c != '_')
		return FALSE;
	for (; *p && *p != '\n'; p++)
	{
		if (*p == c)
			n++;
		else if (*p != ' ' && *p != '\t' && *p != '\r')
			return FALSE;
	}
	return n >= 3;
}

/* Whether the line at p (after its indentation) is a setext heading
 * underline or a thematic break */
static gboolean is_rule_line(const gchar *p)
{
	gchar c = *p;
	gint n = 0;

	if (c != '=' && c != '-' && c != '*' && c != '_')
		return FALSE;
	for (; *p && *p != '\n'; p++)
	{
		if (*p == c)
			n++;
		else if (*p != ' ' && *p != '\t' && *p != '\r')
			return FALSE;
	}
	/* One = or - underlines a heading, three * or _ make a break */
	return c == '=' || c == '-' || n >= 3;
}

/* The length of a list item marker at p ("- ", "1. "), or 0 */
static gsize list_marker_len(const gchar *p)
{
	const gchar *q;

	if ((*p == '-' || *p == '*' || *p == '+') && (p[1] == ' ' || p[1] == '\t'))
		return 2;
	for (q = p; g_ascii_isdigit(*q) && q - p < 9; q++)
		;
	if (q > p && (*q == '.' || *q == ')') && (q[1] == ' ' || q[1] == '\t'))
		return q + 2 - p;
	return 0;
}

/* p after its indentation and list item markers: the content of the line */
static const gchar *skip_list_markers(const gchar *p)
{
	gsize n;

	for (p = skip_blanks(p); (n = list_marker_len(p)) > 0; p = skip_blanks(p + n))
		;
	return p;
}

/* The content of the line at 'line', after its container markers: block
 * quote markers and list item markers, in any order ("- > ", "> 1. ");
 * *depth (if not NULL) receives the number of quote markers */
static const gchar *container_content(const gchar *line, gint *depth)
{
	const gchar *p = line;
	gint n = 0;
	gsize len;

	for (;;)
	{
		p = skip_blanks(p);
		if (*p == '>')
		{
			p++;
			if (*p == ' ' || *p == '\t')
				p++;
			n++;
		}
		else if ((len = list_marker_len(p)) > 0)
		{
			p = skip_blanks(p + len);
			/* A task list item's check box */
			if (p[0] == '[' && (p[1] == ' ' || p[1] == 'x' || p[1] == 'X') && p[2] == ']' &&
				(p[3] == ' ' || p[3] == '\t'))
				p += 4;
		}
		else
			break;
	}
	if (depth)
		*depth = n;
	return p;
}

/* Whether the line at p (after its block quote markers) starts a block that
 * inline math does not go on into: a list item, quote, heading, code fence,
 * setext heading underline, thematic break or footnote definition (at any
 * indentation, in list items) */
static gboolean starts_block(const gchar *p)
{
	p = skip_blanks(p);
	if (*p == '>' || is_atx_heading(p) || is_rule_line(p) || list_marker_len(p) > 0)
		return TRUE;
	if (strncmp(p, "```", 3) == 0 || strncmp(p, "~~~", 3) == 0)
		return TRUE;
	if (p[0] == '[' && p[1] == '^')
	{
		const gchar *q = p + 2 + strcspn(p + 2, "]\n");

		return q > p + 2 && q[0] == ']' && q[1] == ':';
	}
	return FALSE;
}

/* The end of the link destination "(...)" at p (before 'end'): without
 * spaces or brackets (which keeps a search for them linear), with
 * balanced parentheses; or NULL */
static const gchar *destination_end(const gchar *p, const gchar *end)
{
	gint depth = 0;

	for (; p < end; p++)
	{
		if (*p == '\\' && p + 1 < end)
			p++;
		else if (is_space(*p) || *p == '[' || *p == ']')
			return NULL;
		else if (*p == '(')
			depth++;
		else if (*p == ')' && --depth == 0)
			return p + 1;
	}
	return NULL;
}

/* Whether [p, end) is links only ("[1](#ref-1), [2](#ref-2)", "[Prev](p) -
 * [Next](n)") */
static gboolean is_links(const gchar *p, const gchar *end)
{
	while (p < end)
	{
		gint depth = 0;

		if (*p != '[')
			return FALSE;
		/* The text, up to its ] */
		for (; p < end; p++)
		{
			if (*p == '\\' && p + 1 < end)
				p++;
			else if (*p == '[')
				depth++;
			else if (*p == ']' && --depth == 0)
				break;
		}
		if (p + 1 >= end || p[1] != '(' || !(p = destination_end(p + 1, end)))
			return FALSE;
		while (p < end && (is_space(*p) || strchr(",;|/-", *p)))
			p++;
	}
	return TRUE;
}

/* Whether math between \[ \] looks like TeX, not like brackets escaped in
 * Markdown ("see \[1\]", "\[[1](#ref-1)\]", "\[\[Prototype\]\]"): with a TeX
 * character or command, not links only (as "[X,Y](f) = ..." is TeX), not
 * escaped brackets in it (display math does not nest) */
static gboolean looks_like_tex(const gchar *content, gsize len)
{
	gsize i;

	while (len > 0 && is_space(*content))
	{
		content++;
		len--;
	}
	while (len > 0 && is_space(content[len - 1]))
		len--;
	if (len > 3 && is_links(content, content + len))
		return FALSE;
	for (i = 0; i < len; i++)
	{
		if (content[i] == '\\' && i + 1 < len)
		{
			gchar next = content[++i];

			if (next == '[' || next == ']')
				return FALSE;
			/* A command or TeX's escape (\\, \{, \%...), else Markdown's
			 * (also \$ but before a number, "\[\$M\]", and \#, \:) */
			if (g_ascii_isalpha(next) || strchr("\\{},;!|%> ", next) ||
				(next == '$' && i + 1 < len && g_ascii_isdigit(content[i + 1])))
				return TRUE;
			continue;
		}
		/* A link destination of a word ("[the guide](getting-started)") */
		if (content[i] == ']' && i + 1 < len && content[i + 1] == '(')
		{
			const gchar *d = destination_end(content + i + 1, content + len);
			const gchar *q;
			gsize letters = 0, word = 0;

			for (q = content + i + 2; d && q < d - 1 && !strchr("\\{^", *q); q++)
			{
				letters = g_ascii_isalpha(*q) ? letters + 1 : 0;
				word = MAX(word, letters);
			}
			if (d && q == d - 1 && word >= 3)
			{
				i = d - content - 1;
				continue;
			}
		}
		if (strchr("^_{}=<>+-*/", content[i]) && content[i])
			return TRUE;
	}
	return FALSE;
}

/* Whether c is whitespace or punctuation for the parser (its rules of
 * emphasis and smart quotes) */
static gboolean is_space_or_punct(gunichar c)
{
	switch (g_unichar_type(c))
	{
		case G_UNICODE_CONNECT_PUNCTUATION:
		case G_UNICODE_DASH_PUNCTUATION:
		case G_UNICODE_CLOSE_PUNCTUATION:
		case G_UNICODE_FINAL_PUNCTUATION:
		case G_UNICODE_INITIAL_PUNCTUATION:
		case G_UNICODE_OTHER_PUNCTUATION:
		case G_UNICODE_OPEN_PUNCTUATION:
			return TRUE;
		default:
			break;
	}
	return c < 128 ? g_ascii_ispunct(c) || g_ascii_isspace(c) : g_unichar_isspace(c);
}

/* Whether a $ goes before (or after) the mark of math or of a $ at 'pos'
 * (the end of the math, if after).  The parser takes a $ for punctuation,
 * the mark for a letter; that decides whether a run of emphasis or quote
 * delimiters next to it can open or close:
 * - a run of * or ~~ opens or closes as next to the delimiter of the math
 *   when there is whitespace or punctuation beyond it ("**（1）**$x$"), as
 *   next to a letter when there is a letter ("得**$x$**");
 * - _ cannot open or close next to a letter, a single ~ or a * before an
 *   ASCII letter or digit is rather an operator ("1~$n$", "2*$x$"): with $,
 *   unless there is a single * on both sides of the math ('emphasized',
 *   "*$n$*th");
 * - a quote before math opens, a ' after it is an apostrophe ("$A$'s"), a
 *   " after it opens a quote before text ("$x$"so""), unless one is open
 *   ('quote_open': ""$x$"的") */
static gboolean guard_side(const gchar *text, gsize pos, gboolean before, gboolean emphasized,
	gboolean quote_open)
{
	const gchar *p = text + pos, *run_start, *run_end, *q;
	gchar next;
	gunichar c;

	if (before)
	{
		for (run_start = p; run_start > text && strchr("*_~'\"", run_start[-1]); run_start--)
			;
		run_end = p;
		next = p > text ? p[-1] : 0;
	}
	else
	{
		for (run_end = p; *run_end && strchr("*_~'\"", *run_end); run_end++)
			;
		run_start = p;
		next = *p;
	}
	if (run_start == run_end)
		return TRUE;
	if (next == '"' || next == '\'')
		return !before && next == '"' && !quote_open;
	if (memchr(run_start, '_', run_end - run_start))
		return TRUE;
	/* What is beyond the run */
	if (before)
		q = run_start > text ? g_utf8_find_prev_char(text, run_start) : NULL;
	else
		q = *run_end ? run_end : NULL;
	if (!q)
		return TRUE;
	c = g_utf8_get_char_validated(q, -1);
	if (run_end - run_start == 1 &&
		(*run_start == '~' || (*run_start == '*' && !emphasized && c < 128 && g_ascii_isalnum(c))))
		return TRUE;
	return is_space_or_punct(c);
}

/* The end of the first occurrence of 'needle' (case-insensitive) after
 * 'from', or the end of the text */
static gsize find_ci(const gchar *text, gsize len, gsize from, const gchar *needle)
{
	gsize n = strlen(needle);
	gsize i;

	for (i = from; i + n <= len; i++)
	{
		if (g_ascii_strncasecmp(text + i, needle, n) == 0)
			return i + n;
	}
	return len;
}

/* The value of no_math in the text of URLs (a $ there is shown) */
#define NO_MATH_URL 2

static void mark_as(gboolean *no_math, gsize from, gsize to, gboolean value)
{
	gsize i;

	for (i = from; i < to; i++)
		no_math[i] = value;
}

static void mark(gboolean *no_math, gsize from, gsize to)
{
	mark_as(no_math, from, to, TRUE);
}

/* The end of an HTML block of raw text at 'i' (a '<' at the start of a
 * block): a script, style, pre or textarea element or a comment, up to the
 * end of the line where it ends (or of the text); or 0 */
static gsize raw_html_block_end(const gchar *text, gsize len, gsize i)
{
	const gchar *p = text + i;
	gsize end = 0;
	guint t;

	if (strncmp(p, "<!--", 4) == 0)
		end = find_ci(text, len, i + 2, "-->");
	for (t = 0; !end && t < G_N_ELEMENTS(raw_tags); t++)
	{
		gsize n = strlen(raw_tags[t]);

		if (g_ascii_strncasecmp(p + 1, raw_tags[t], n) == 0 &&
			(p[n + 1] == '>' || is_space(p[n + 1]) || p[n + 1] == '\0'))
		{
			gchar *close = g_strdup_printf("</%s>", raw_tags[t]);

			end = find_ci(text, len, i + n + 1, close);
			g_free(close);
		}
	}
	return end ? (gsize) (line_end(text + end) - text) : 0;
}

/* The end of an HTML comment in a paragraph at 'i': "<!-->", "<!--->" or up
 * to "-->" in the paragraph; or 0, with *fail set to where the search ended
 * (a comment starting before there does not end either) */
static gsize inline_comment_end(const gchar *text, gsize i, gsize *fail)
{
	const gchar *p = text + i + 4, *q;

	if (p[0] == '>')
		return i + 5;
	if (p[0] == '-' && p[1] == '>')
		return i + 6;
	for (q = p; *q; q++)
	{
		if (q[0] == '-' && q[1] == '-' && q[2] == '>')
			return q + 3 - text;
		if (*q == '\n' && line_is_blank(q + 1))
			break;
	}
	*fail = q - text;
	return 0;
}

/* The end of an autolink at 'i' ("<scheme:...>"), or 0 */
static gsize autolink_end(const gchar *text, gsize i)
{
	const gchar *p = text + i + 1, *q = p;

	if (!g_ascii_isalpha(*q))
		return 0;
	while (g_ascii_isalnum(*q) || *q == '+' || *q == '.' || *q == '-')
		q++;
	if (*q != ':' || q - p < 2 || q - p > 32)
		return 0;
	while (*q && *q != '>' && *q != '<' && (guchar) *q > ' ')
		q++;
	return *q == '>' ? (gsize) (q + 1 - text) : 0;
}

static gboolean is_html_element(const gchar *name, gsize len)
{
	guint i;

	/* A custom element */
	if (memchr(name, '-', len))
		return TRUE;
	for (i = 0; i < G_N_ELEMENTS(html_elements); i++)
	{
		if (strlen(html_elements[i]) == len && g_ascii_strncasecmp(name, html_elements[i], len) == 0)
			return TRUE;
	}
	return FALSE;
}

/* p after spaces, tabs and line breaks in a tag, or NULL at a blank line */
static const gchar *tag_space(const gchar *p)
{
	while (is_space(*p))
	{
		if (*p == '\n' && line_is_blank(p + 1))
			return NULL;
		p++;
	}
	return p;
}

/* The end of an HTML tag at 'i' (a '<'), or 0: an open or closing tag of an
 * HTML element, in CommonMark's syntax ("x<a \\ b>" is no tag), but without
 * a '<' in attribute values (which keeps the search for tags linear) */
static gsize html_tag_end(const gchar *text, gsize i)
{
	const gchar *p = text + i + 1, *name;
	gboolean closing = *p == '/';

	if (closing)
		p++;
	name = p;
	if (!g_ascii_isalpha(*p))
		return 0;
	while (g_ascii_isalnum(*p) || *p == '-')
		p++;
	if (!is_html_element(name, p - name))
		return 0;
	if (closing)
	{
		p = tag_space(p);
		return p && *p == '>' ? (gsize) (p + 1 - text) : 0;
	}
	for (;;)
	{
		const gchar *q = tag_space(p);

		if (!q)
			return 0;
		if (*q == '>')
			return q + 1 - text;
		if (q[0] == '/' && q[1] == '>')
			return q + 2 - text;
		/* An attribute, after a space */
		if (q == p || !(g_ascii_isalpha(*q) || *q == '_' || *q == ':'))
			return 0;
		while (g_ascii_isalnum(*q) || *q == '_' || *q == '.' || *q == ':' || *q == '-')
			q++;
		p = q;
		q = tag_space(q);
		if (!q || *q != '=')
			continue;
		q = tag_space(q + 1);
		if (!q)
			return 0;
		if (*q == '"' || *q == '\'')
		{
			gchar quote = *q;

			for (q++; *q != quote; q++)
			{
				if (!*q || *q == '<' || (*q == '\n' && line_is_blank(q + 1)))
					return 0;
			}
			q++;
		}
		else
		{
			const gchar *value = q;

			while (*q && !is_space(*q) && !strchr("\"'=<>`", *q))
				q++;
			if (q == value)
				return 0;
		}
		p = q;
	}
}

/* Whether 'i' starts a bare URL (GFM's autolink extension): a scheme not
 * after a letter, www. after a space or one of (*_~ (or the start of a cell
 * or quote) */
static gboolean is_bare_url(const gchar *text, gsize i)
{
	const gchar *p = text + i;

	if (g_ascii_strncasecmp(p, "http://", 7) == 0 || g_ascii_strncasecmp(p, "https://", 8) == 0 ||
		g_ascii_strncasecmp(p, "ftp://", 6) == 0)
		return i == 0 || !g_ascii_isalpha(text[i - 1]);
	return g_ascii_strncasecmp(p, "www.", 4) == 0 &&
		(i == 0 || is_space(text[i - 1]) || strchr("(*_~|>", text[i - 1]));
}

/* Whether the link destination [p, end) (with its title) is local:
 * "#anchor", "/x", "./x", "../x", "name.md", "x.png#y" (else it could be
 * math, as "$F[f](x)$" or "$[g](h.x)$") */
static gboolean is_local_destination(const gchar *p, const gchar *end)
{
	const gchar *stop = p, *hash, *q;

	if (p < end && *p == '<')
		p++;
	while (stop < end && !is_space(*stop) && *stop != '>')
		stop++;
	if (stop == p || memchr(p, '\\', stop - p) || memchr(p, '{', stop - p))
		return FALSE;
	if (*p == '#' || *p == '/' || (stop - p >= 2 && strncmp(p, "./", 2) == 0) ||
		(stop - p >= 3 && strncmp(p, "../", 3) == 0))
		return TRUE;
	/* A file name extension: a letter, then letters or digits; with a
	 * name or an extension longer than a letter */
	if ((hash = memchr(p, '#', stop - p)) != NULL)
		stop = hash;
	for (q = stop; q > p && g_ascii_isalnum(q[-1]); q--)
		;
	while (q < stop && !g_ascii_isalpha(*q))
		q++;
	return stop - q >= 1 && stop - q <= 5 && q > p + 1 && q[-1] == '.' &&
		(stop - q >= 2 || q - p >= 3);
}

/* The end of a link destination (and title) at 'i' ("](...)"), with
 * balanced parentheses, in the paragraph, or 0.  *no_math receives whether
 * it is no math: with a math delimiter in it ("?$top=5"), a URL or a local
 * destination (math does not go over a link, "\[[RFC](http://...)\]"), not
 * otherwise ("](" can be in math, as in "$F[f](x)$").  If it is no link, a bare URL in it with
 * a math delimiter may go on after it: up to its end then.  The searches
 * end at the next "](" (also escaped), which keeps them linear. */
static gsize link_destination_end(const gchar *text, gsize i, gboolean *no_math)
{
	gboolean delimiter = FALSE, url = FALSE;
	gint depth = 0;
	gsize j;

	for (j = i + 1; text[j]; j++)
	{
		if ((text[j] == ']' && text[j + 1] == '(') || (text[j] == '\n' && line_is_blank(text + j + 1)))
			break;
		if (text[j] == '\\' && text[j + 1] && text[j + 1] != '\n' && text[j + 1] != ']')
		{
			delimiter |= text[j + 1] == '(' || text[j + 1] == '[';
			j++;
		}
		else if (text[j] == '$')
			delimiter = TRUE;
		else if (text[j] == '(')
			depth++;
		else if (text[j] == ')' && --depth == 0)
			break;
		else
			url |= is_bare_url(text, j);
	}
	if (!text[j] || text[j] != ')' || depth != 0)
		return 0;
	*no_math = delimiter || url || is_local_destination(text + i + 2, text + j);
	for (j++; delimiter && url && text[j] && !is_space(text[j]) && text[j] != '<' &&
		!(text[j] == ']' && text[j + 1] == '('); j++)
		;
	return j;
}

/* The end of the destination of a link reference definition at 'i' (a '['
 * at the start of a block: "[label]: destination", which only a title can
 * follow on its line), or 0; *from receives its start (the label is as in
 * the text, where the links to it are) */
static gsize reference_definition_end(const gchar *text, gsize i, gsize *from)
{
	const gchar *p = text + i;
	const gchar *q = memchr(p, ']', line_end(p) - p), *destination, *after;

	if (!q || q[1] != ':')
		return 0;
	for (q += 2; *q == ' ' || *q == '\t'; q++)
		;
	destination = q;
	while (*q && !is_space(*q))
		q++;
	after = skip_blanks(q);
	if (q == destination || !(line_is_blank(after) || *after == '"' || *after == '\'' || *after == '('))
		return 0;
	*from = destination - text;
	return q - text;
}

/* Elements whose content is no Markdown text (raw text, or of SVG and
 * MathML, the last two), also as inline HTML */
static const gchar *const raw_elements[] = { "script", "style", "textarea", "title", "svg", "math" };

/* The end of the element whose open tag [i, tag_end) is at 'i', if it is one
 * of raw_elements (up to its end tag, or the end of the text), else 0 */
static gsize raw_element_end(const gchar *text, gsize len, gsize i, gsize tag_end)
{
	guint t;

	if (text[i + 1] == '/')
		return 0;
	for (t = 0; t < G_N_ELEMENTS(raw_elements); t++)
	{
		gsize n = strlen(raw_elements[t]);

		if (g_ascii_strncasecmp(text + i + 1, raw_elements[t], n) == 0 && !g_ascii_isalnum(text[i + 1 + n]) &&
			text[i + 1 + n] != '-')
		{
			gchar *close = g_strconcat("</", raw_elements[t], NULL);
			gsize end;

			/* SVG and MathML end with their paragraph too (in the page) */
			if (t >= G_N_ELEMENTS(raw_elements) - 2)
			{
				gsize n_close = strlen(close);

				for (end = tag_end; end < len; end++)
				{
					if (g_ascii_strncasecmp(text + end, close, n_close) == 0)
						break;
					if (text[end] == '\n' && line_is_blank(text + end + 1))
					{
						g_free(close);
						return end;
					}
				}
				end = MIN(end + n_close, len);
			}
			else
				end = find_ci(text, len, tag_end, close);
			g_free(close);
			while (end < len && text[end] != '>')
				end++;
			return MIN(end + 1, len);
		}
	}
	return 0;
}

/* [*p, *end): the line at *p without its indentation and trailing spaces */
static void trim_line(const gchar **p, const gchar **end)
{
	const gchar *e = line_end(*p);

	*p = skip_blanks(*p);
	while (e > *p && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r'))
		e--;
	*end = e;
}

/* The number of cells of the table row [p, end) */
static guint row_cells(const gchar *p, const gchar *end)
{
	guint cells = 1;

	if (p < end && *p == '|')
		p++;
	for (; p < end; p++)
	{
		if (*p == '\\' && p + 1 < end)
			p++;
		else if (*p == '|' && p + 1 < end)
			cells++;
	}
	return cells;
}

/* The number of cells of the table delimiter row [p, end) ("|:--|--:|"), or
 * 0 if it is none */
static guint delimiter_cells(const gchar *p, const gchar *end)
{
	gboolean pipe = FALSE;
	guint cells = 0;

	if (p < end && *p == '|')
	{
		pipe = TRUE;
		p++;
	}
	while (p < end)
	{
		while (p < end && (*p == ' ' || *p == '\t'))
			p++;
		if (p < end && *p == ':')
			p++;
		if (p == end || *p != '-')
			return 0;
		while (p < end && *p == '-')
			p++;
		if (p < end && *p == ':')
			p++;
		while (p < end && (*p == ' ' || *p == '\t'))
			p++;
		cells++;
		if (p < end)
		{
			if (*p != '|')
				return 0;
			pipe = TRUE;
			p++;
		}
	}
	return pipe ? cells : 0;
}

/* Whether all of [p, end) is in code */
static gboolean is_no_math(const Scan *s, const gchar *p, const gchar *end)
{
	for (; p < end; p++)
	{
		if (!s->no_math[p - s->text])
			return FALSE;
	}
	return TRUE;
}

/* Set s->table_row: the lines of GFM tables, a header row, a delimiter row
 * with as many cells, and the rows up to a blank line or another block (in
 * block quotes and list items, without their markers), with s->no_math
 * the code.  The rows after a delimiter row count also if the cells of the
 * header row differ: the parser sees a table after the | in its math is
 * protected. */
static void find_tables(Scan *s)
{
	const gchar *line = s->text, *header = NULL;
	gboolean in_table = FALSE;
	/* The block quote depth and the indentation (after the quote markers)
	 * of the table: a row has them too */
	gint table_depth = 0;
	gsize table_indent = 0;
	/* The content column (after the quote markers) of the list item the
	 * lines are in, 0 if none (after a blank line, a line indented less
	 * ends it) */
	gsize item_column = 0;
	gboolean prev_blank = FALSE;

	s->table_row = g_new0(guint8, s->len + 1);
	while (*line)
	{
		const gchar *eol = line_end(line);
		gint depth;
		const gchar *after_quotes = skip_quotes(line, &depth), *p = after_quotes, *end;
		const gchar *content = container_content(line, NULL), *content_end;
		gboolean blank, other, item;

		trim_line(&p, &end);
		trim_line(&content, &content_end);
		blank = p == end;
		if (!blank && content != p)
			item_column = content - after_quotes;
		else if (!blank && prev_blank && (gsize) (p - after_quotes) < item_column)
			item_column = 0;
		prev_blank = blank;
		/* Code or another block (in a table, a setext underline is a row) */
		other = !blank && (is_no_math(s, p, end) ||
			(starts_block(p) && !(in_table && is_rule_line(p) && !is_thematic_break(p))));
		/* A list item whose content can be a header row */
		item = other && content < content_end && !is_no_math(s, content, content_end) &&
			!starts_block(content);
		if (in_table && (blank || other || depth < table_depth ||
			(gsize) (p - after_quotes) < table_indent))
			in_table = FALSE;
		if (!in_table && header && !other)
		{
			const gchar *hp = container_content(header, NULL), *hend;
			const gchar *header_after_quotes = skip_quotes(header, NULL);
			guint cells = delimiter_cells(p, end);

			trim_line(&hp, &hend);
			if (cells > 0)
			{
				if (cells == row_cells(hp, hend))
					memset(s->table_row + (header - s->text), 1, line - header);
				in_table = TRUE;
				table_depth = depth;
				/* The content column of a list item the table is in
				 * (else up to 3 spaces of a table are its own) */
				if (hp != skip_blanks(header_after_quotes))
					table_indent = MIN((gsize) (p - after_quotes), (gsize) (hp - header_after_quotes));
				else if (item_column > 0 && (gsize) (hp - header_after_quotes) >= item_column)
					table_indent = MIN((gsize) (p - after_quotes), item_column);
				else
					table_indent = 0;
			}
		}
		if (in_table)
			memset(s->table_row + (line - s->text), 1, eol - line);
		header = in_table || blank || (other && !item) ? NULL : line;
		line = *eol ? eol + 1 : eol;
	}
}

/* Set s->no_math: code, raw HTML (HTML blocks of script, style, pre and
 * textarea elements and of comments, inline comments and tags), autolinks,
 * link destinations and bare URLs (a $ in them is no math); and
 * s->table_row */
static void find_no_math(Scan *s)
{
	const gchar *text = s->text;
	/* The line, and where its content starts (once looked for) */
	const gchar *line = text, *block_start = NULL;
	gsize i = 0, comment_fail = 0;

	s->no_math = markdown_find_code(text);
	find_tables(s);
	while (i < s->len)
	{
		const gchar *p = text + i;
		gsize end = 0;
		gboolean url = FALSE, skip = FALSE;

		if (i > 0 && text[i - 1] == '\n')
		{
			line = p;
			block_start = NULL;
		}
		if (s->no_math[i])
		{
			i++;
			continue;
		}
		if ((*p == '<' || *p == '[') && !block_start)
			block_start = container_content(line, NULL);
		if (*p == '<')
		{
			if (p == block_start)
				end = raw_html_block_end(text, s->len, i);
			if (!end && strncmp(p, "<!--", 4) == 0 && i >= comment_fail)
				end = inline_comment_end(text, i, &comment_fail);
			if (!end)
				url = (end = autolink_end(text, i)) > 0;
			if (!end && (end = html_tag_end(text, i)) > 0)
			{
				gsize element_end = raw_element_end(text, s->len, i, end);

				if (element_end)
					end = element_end;
			}
		}
		else if (*p == ']' && p[1] == '(')
		{
			gboolean destination_no_math = FALSE;

			/* (Else it is skipped: no bare URL either, which would go on
			 * after it) */
			end = link_destination_end(text, i, &destination_no_math);
			skip = !destination_no_math;
		}
		else if (*p == '[' && p[1] != '^' && p == block_start)
		{
			gsize from = i;

			end = reference_definition_end(text, i, &from);
			if (end > from)
			{
				/* (The label is looked at as text) */
				mark(s->no_math, from, end);
				i = end;
				continue;
			}
			end = 0;
		}
		else if (is_bare_url(text, i))
		{
			gsize ascii_end;

			/* (In a table row, up to the end of its cell) */
			for (end = i; end < s->len && !is_space(text[end]) && text[end] != '<' &&
				!(text[end] == '|' && s->table_row[end]); end++)
				;
			/* The parser links text after it, as CJK text without a space:
			 * a $ there may be math, as for MathJax without the protection */
			for (ascii_end = i; ascii_end < end && (guchar) text[ascii_end] < 0x80; ascii_end++)
				;
			mark_as(s->no_math, i, ascii_end, NO_MATH_URL);
			mark(s->no_math, ascii_end, end);
			i = end;
			continue;
		}

		if (end > i)
		{
			const gchar *nl = g_strrstr_len(p, end - i, "\n");

			if (!skip)
				mark_as(s->no_math, i, end, url ? NO_MATH_URL : TRUE);
			if (nl)
			{
				line = nl + 1;
				block_start = NULL;
			}
			i = end;
		}
		else
			i++;
	}
}

typedef enum
{
	KIND_DOLLAR,		/* $...$ */
	KIND_DOLLARS,		/* $$...$$ */
	KIND_BRACKET,		/* \[...\] */
	KIND_PAREN,		/* \(...\) */
	N_KINDS
} MathKind;

static const gchar *const closers[N_KINDS] = { "$", "$$", "\\]", "\\)" };

/* What the search for math needs to know of the line of an opener (worked
 * out once per line: its prefix can be long) */
typedef struct
{
	const gchar *line;
	gint depth;		/* of block quotes */
	gsize quote_len;	/* the length of the container markers, if quoted */
	gboolean table_row;
	gboolean one_line;	/* a heading or table row: math ends with it */
	const gchar *content;	/* after the container markers */
	/* The destination of a "[label]: destination" line (math in it is no
	 * definition, see append_placeholder()), else empty */
	const gchar *definition_from, *definition_to;
} LineInfo;

static void get_line_info(const Scan *s, const gchar *line, LineInfo *info)
{
	const gchar *content = container_content(line, &info->depth);
	const gchar *q;

	info->line = line;
	info->content = content;
	info->quote_len = info->depth > 0 ? (gsize) (content - line) : 0;
	info->table_row = s->table_row[line - s->text];
	info->one_line = info->table_row || is_atx_heading(content);
	info->definition_from = info->definition_to = NULL;
	if (content[0] == '[' && content[1] != '^' &&
		(q = memchr(content, ']', line_end(content) - content)) != NULL && q[1] == ':')
	{
		info->definition_from = skip_blanks(q + 2);
		for (q = info->definition_from; *q && !is_space(*q); q++)
			;
		info->definition_to = q;
	}
}

/* Whether the $ at 'i' follows the start of emphasis or of a link's text:
 * a run of * _ ~, or a [, after whitespace or punctuation (whatever the
 * opener of the math: see find_close()), but not a * or _* after what is
 * before a star in TeX ("$x^*$", "$\\|X\\|_*$", "$(ab)*$", "$*$") */
static gboolean opens_after_markup(const gchar *text, gsize i)
{
	const gchar *before;
	gsize k = i;

	if (i > 0 && text[i - 1] == '[')
		k--;
	else
		while (k > 0 && strchr("*_~", text[k - 1]))
			k--;
	if (k == i || k == 0 || !(before = g_utf8_find_prev_char(text, text + k)))
		return FALSE;
	if (((i - k == 1 && text[k] == '*') || (i - k == 2 && text[k] == '_' && text[k + 1] == '*')) &&
		strchr("^_)]}|$'\\", text[k - 1]))
		return FALSE;
	return is_space_or_punct(g_utf8_get_char_validated(before, -1));
}

/* Whether the \ at p is a TeX command or escape, not a hard line break of
 * Markdown (at the end of a line) */
static gboolean is_tex_escape(const gchar *p)
{
	return p[1] && p[1] != '\n' && p[1] != '\r';
}

/* Whether the number at p (digits, with . or , between them) goes on with
 * TeX ("1~000$", "10^4") */
static gboolean number_goes_on_in_tex(const gchar *p)
{
	while (g_ascii_isdigit(*p) || ((*p == '.' || *p == ',') && g_ascii_isdigit(p[1])))
		p++;
	return *p && (strchr("$~^_{", *p) || (*p == '\\' && is_tex_escape(p)));
}

/* Whether a run of 'c' at 'i', at least 'len' long, closes emphasis that
 * math is in ("**$5**"): not after whitespace or what is before a star in
 * TeX, not before $ or {, a _ not before a letter or digit */
static gboolean closes_emphasis(const gchar *text, gsize i, gchar c, gsize len)
{
	gboolean escape;
	gsize n = 0;

	if (i == 0 || text[i - 1] == c)
		return FALSE;
	while (text[i + n] == c)
		n++;
	escape = text[i + n] == '\\' && is_tex_escape(text + i + n);
	return n >= len && !is_space(text[i - 1]) && !strchr("^_{)]}|$'\\", text[i - 1]) &&
		text[i + n] != '$' && text[i + n] != '{' &&
		/* (Not a subscript, operator or tie of TeX: "_$x_\\infty$_",
		 * "*$f*g$*", "~$10~\\mathrm{kg}$", "~$1~000$", "i.e.~$[0,~1]$"; but
		 * a range, "~$5~10，") */
		!((c == '_' || (c == '*' && len == 1)) && (g_ascii_isalnum(text[i + n]) || escape)) &&
		!(c == '~' && len == 1 && (g_ascii_isalpha(text[i + n]) || escape ||
		(g_ascii_isdigit(text[i + n]) &&
		(g_ascii_ispunct(text[i - 1]) || number_goes_on_in_tex(text + i + n)))));
}

/* Whether the character before p ends math content: not whitespace (also
 * a no-break space), an opening bracket or quote ("“$* = e$”", "«$* = p$»"),
 * a $, a tie ("point~$* = p$"), nor CJK text or punctuation (wide), as
 * before an opener, "其中$* = p$" */
static gboolean ends_math_content(const gchar *text, const gchar *p)
{
	const gchar *before;
	gunichar c;
	GUnicodeType type;

	if (p == text || is_space(p[-1]) || strchr("([{\"$~", p[-1]))
		return FALSE;
	if ((guchar) p[-1] < 0x80)
		return TRUE;
	before = g_utf8_find_prev_char(text, p);
	if (!before)
		return FALSE;
	c = g_utf8_get_char_validated(before, -1);
	type = g_unichar_type(c);
	return !g_unichar_iswide(c) && !g_unichar_isspace(c) &&
		type != G_UNICODE_OPEN_PUNCTUATION && type != G_UNICODE_INITIAL_PUNCTUATION;
}

/* Whether the $ at 'i' closes TeX that ends with a star ("$X \\to *$",
 * "$V^**$"), not a $ opening math after the start of emphasis: after a *
 * (or ** after ^ or _), not before what math starts with (but before a
 * hard line break) */
static gboolean closes_tex_star(const Scan *s, gsize i)
{
	const gchar *text = s->text;
	gchar next = text[i + 1];

	if (i < 2 || text[i - 1] != '*' || (text[i - 2] == '*' && (i < 3 || !strchr("^_", text[i - 3]))))
		return FALSE;
	/* After a single *, a $ opening italic math ("*$-20$*": the next $ on
	 * the line, not in code, ends italic math: after its content, not
	 * opening math after markup, before a * that is not the start of math,
	 * as "$*$", "$**", "$*\\alpha", "$*^n$", "$* \\to X$", which closes on
	 * the line) */
	if (text[i - 2] != '*' && next && !is_space(next))
	{
		const gchar *q, *r;

		for (q = text + i + 1; *q && *q != '\n' && *q != '$' && !s->no_math[q - text]; q++)
			;
		if (*q == '$' && !s->no_math[q - text] && q[1] == '*' && ends_math_content(text, q) &&
			!opens_after_markup(text, q - text) &&
			!g_ascii_isalnum(q[2]) && !(q[2] && strchr("$*{", q[2])) &&
			!(q[2] == '\\' && is_tex_escape(q + 2)))
		{
			gboolean r_tex = FALSE;

			/* (Math if it has TeX, up to a $ that looks like the end of TeX:
			 * not an opener as in "($n$", "每股$20$", nor a price, "US$15",
			 * "R$ 100", "15$"; a ^ or _ is TeX as a sub- or superscript, not
			 * as the end of emphasis, "__*$-20$*__", or a footnote, "[^1]") */
			for (r = q + 2; *r && *r != '\n' && *r != '$' && !s->no_math[r - text]; r++)
			{
				if (*r == '[' && r[1] == '^')
				{
					const gchar *e;

					for (e = r + 2; *e && *e != ']' && *e != '\n' && *e != '$'; e++)
						;
					r = *e == ']' ? e : r + 1;
				}
				else if ((*r == '\\' && g_ascii_isalpha(r[1])) || *r == '{' || *r == '}' ||
					((*r == '^' || *r == '_') && r[1] && !is_space(r[1]) && r[1] != '_' &&
					(r == q + 2 || (!is_space(r[-1]) && r[-1] != '_' && r[-1] != '*'))))
					r_tex = TRUE;
			}
			if (!(r_tex && *r == '$' && !s->no_math[r - text] &&
				(g_ascii_isalnum(r[-1]) || strchr(")}]|'!", r[-1])) &&
				!g_ascii_isalnum(r[1]) && !(r[1] == '\\' && is_tex_escape(r + 1))))
				return FALSE;
		}
	}
	return !g_ascii_isalnum(next) && !(next && strchr("({", next)) &&
		!(next == '\\' && is_tex_escape(text + i + 1));
}

/* The offset of the closer of math of 'kind' whose content starts at
 * 'start' (on the line of 'info'), or -1.  *stop is where the
 * search ended.  Math does not span a blank line or a part without math
 * (code, URLs, HTML); does not go on after a heading or table row, nor into
 * one or a nested block quote; inline math not into a line that starts
 * another block, nor over a | of a table row.  A backslash escapes the next
 * character, except for \] and \) closing \[ and \(.  (Where the search
 * ends does not depend on the opener, except that it ends sooner for an
 * opener in a later line or at a lower quote depth, or with less TeX
 * before a $ after a star; and that a $ opener after the start of
 * emphasis ends with it, where later openers in it, before numbers, fail
 * too: so a search from a later opener before where one failed fails
 * too.) */
static gssize find_close(const Scan *s, gsize start, const LineInfo *info, MathKind kind,
	gsize *stop)
{
	const gchar *text = s->text;
	const gchar *close = closers[kind];
	gsize clen = strlen(close);
	gboolean is_inline = kind == KIND_DOLLAR || kind == KIND_PAREN;
	/* Whether the math so far looks like TeX (then a $ after a star closes
	 * it, "$X \\to *$") */
	gboolean tex = FALSE;
	/* The emphasis the math is in, if right after its start ("**$5**"): the
	 * math ends with it */
	gchar emphasis = 0;
	gsize emphasis_len = 0, i;

	if (kind == KIND_DOLLAR && start >= 2 && strchr("*_~", text[start - 2]) &&
		opens_after_markup(text, start - 1))
	{
		emphasis = text[start - 2];
		for (i = start - 1; i > 0 && text[i - 1] == emphasis; i--)
			emphasis_len++;
	}
	for (i = start; text[i]; i++)
	{
		if (s->no_math[i])
			break;
		if (text[i] == '\n')
		{
			gint next_depth;
			const gchar *next = skip_quotes(text + i + 1, NULL);

			/* (Counted as for the opener's line, see get_line_info()) */
			container_content(text + i + 1, &next_depth);

			if (info->one_line || next_depth > info->depth || line_is_blank(next) ||
				s->table_row[i + 1] || is_atx_heading(skip_list_markers(next)) ||
				(is_inline && starts_block(next)))
				break;
			continue;
		}
		if (s->table_row[i] && text[i] == '|')
			break;
		if (emphasis && text[i] == emphasis && closes_emphasis(text, i, emphasis, emphasis_len))
			break;
		if (strncmp(text + i, close, clen) == 0)
		{
			if (i == start)
				break;
			/* An inline $ closes after a non-space (a $ after a space ends
			 * the search, as with Pandoc: "$5 and $n$", and so does one
			 * after the start of emphasis or of a link's text, "costs
			 * $3, **$n$ items**"), not before a digit */
			if (kind == KIND_DOLLAR && (is_space(text[i - 1]) ||
				(opens_after_markup(text, i) && !(tex && closes_tex_star(s, i)))))
				break;
			if (kind == KIND_DOLLAR && g_ascii_isdigit(text[i + 1]))
				continue;
			*stop = i;
			return i;
		}
		if ((text[i] == '\\' && g_ascii_isalpha(text[i + 1])) || strchr("^{}=", text[i]))
			tex = TRUE;
		if (text[i] == '\\' && text[i + 1] && text[i + 1] != '\n')
			i++;
	}
	*stop = i;
	return -1;
}

/* Append a placeholder for the math [math, math + len), which starts on
 * the line of 'info'.  If that has block quote markers, the following lines
 * of the math have them too, which the stored math leaves out.  In a table
 * row, the stored math has | for \|, as GFM unescapes it in cells (with
 * a | in math, a cell would end).  In the destination of "[label]: ...",
 * which find_no_math() found to be none (as in "[1]: $E = m c^2$"), or at
 * the start of a line (which can be the destination of a "[label]:" line
 * before), the placeholder must not look like a destination, which a space
 * and MATH_LINE after its number make sure of. */
static void append_placeholder(GString *out, GPtrArray *maths, const gchar *math, gsize len,
	const LineInfo *info, gboolean guard_before, gboolean guard_after)
{
	GString *stored = g_string_sized_new(len);
	gsize i = 0;

	g_string_append_printf(out, "%s" MATH_START "%u", guard_before ? "$" : "", maths->len);
	if (math == info->content || (math >= info->definition_from && math < info->definition_to))
		g_string_append(out, " " MATH_LINE);
	while (i < len)
	{
		if (info->table_row && math[i] == '\\' && i + 1 < len && math[i + 1] == '|')
			i++;
		g_string_append_c(stored, math[i]);
		if (math[i++] != '\n')
			continue;
		g_string_append_c(out, '\n');
		if (info->quote_len > 0)
		{
			gsize n = MIN(quote_prefix_len(math + i), len - i);

			/* The markers stay for the parser, not in the math */
			g_string_append_len(out, math + i, n);
			i += n;
		}
		else
		{
			/* So does the indentation (in a list item), and in the math */
			g_string_append_len(out, math + i, MIN((gsize) (skip_blanks(math + i) - (math + i)), len - i));
		}
		g_string_append(out, MATH_LINE);
	}
	g_string_append(out, guard_after ? MATH_END "$" : MATH_END);
	g_ptr_array_add(maths, g_string_free(stored, FALSE));
}

gchar *markdown_protect_math(const gchar *text, GPtrArray *maths)
{
	Scan s;
	LineInfo info = { NULL, 0, 0, FALSE, FALSE, NULL, NULL, NULL };
	GString *out;
	const gchar *line;
	/* Where a search for each kind of closer failed: a later opener
	 * before there fails too (see find_close()), which keeps this linear */
	gsize fail_from[N_KINDS] = { 0 }, fail_to[N_KINDS] = { 0 };
	gsize i = 0;
	/* Whether a " is open in the paragraph (see guard_side()) */
	gboolean quote_open = FALSE;

	if (!text)
		return g_strdup("");
	/* Nothing to do without math delimiters */
	if (!strchr(text, '$') && !strstr(text, "\\[") && !strstr(text, "\\("))
		return g_strdup(text);

	s.text = text;
	s.len = strlen(text);
	find_no_math(&s);
	out = g_string_sized_new(s.len);
	line = text;
	while (text[i])
	{
		MathKind kind = N_KINDS;
		gsize open_len = 0, stop = 0;
		gssize end = -1;

		if (i > 0 && text[i - 1] == '\n')
		{
			line = text + i;
			if (line_is_blank(line))
				quote_open = FALSE;
		}
		if (s.no_math[i])
		{
			/* A $ in the text of a URL: not for MathJax either */
			if (text[i] == '$' && s.no_math[i] == NO_MATH_URL)
				g_string_append(out, "$" MATH_DOLLAR);
			else
				g_string_append_c(out, text[i]);
			i++;
			continue;
		}
		if (text[i] == '\\')
		{
			if (text[i + 1] == '[')
				kind = KIND_BRACKET;
			else if (text[i + 1] == '(')
				kind = KIND_PAREN;
			else if (text[i + 1] == '$' && !s.no_math[i + 1])
			{
				g_string_append(out, "\\$" MATH_DOLLAR);
				i += 2;
				continue;
			}
			else
			{
				/* An escaped character, or an escaped backslash */
				g_string_append_c(out, text[i++]);
				if (text[i] && !s.no_math[i])
				{
					if (text[i] == '\n')
						line = text + i + 1;
					g_string_append_c(out, text[i++]);
				}
				continue;
			}
			open_len = 2;
		}
		else if (text[i] == '$' && text[i + 1] == '$')
		{
			kind = KIND_DOLLARS;
			open_len = 2;
		}
		else if (text[i] == '$' && text[i + 1] && !is_space(text[i + 1]))
		{
			kind = KIND_DOLLAR;
			open_len = 1;
		}

		if (kind != N_KINDS && !(i + open_len >= fail_from[kind] && i + open_len < fail_to[kind]))
		{
			if (info.line != line)
				get_line_info(&s, line, &info);
			end = find_close(&s, i + open_len, &info, kind, &stop);
			if (end < 0)
			{
				fail_from[kind] = i + open_len;
				fail_to[kind] = stop;
			}
			else if (kind == KIND_BRACKET && !looks_like_tex(text + i + open_len, end - i - open_len))
				end = -1;
		}

		if (end < 0)
		{
			/* No math: a $$ stays together, so that its second $ does not
			 * open inline math */
			if (text[i] != '$')
			{
				if (text[i] == '"')
					quote_open = !quote_open;
				g_string_append_c(out, text[i++]);
			}
			else
			{
				/* (Without the $ where it would be taken for punctuation) */
				g_string_append(out, guard_side(text, i, TRUE, FALSE, FALSE) ? "$" MATH_DOLLAR : MATH_DOLLAR);
				if (text[++i] == '$' && !s.no_math[i])
				{
					g_string_append(out, "$" MATH_DOLLAR);
					i++;
				}
			}
			continue;
		}

		end += strlen(closers[kind]);
		{
			/* A single * on both sides */
			gboolean emphasized = i > 0 && text[i - 1] == '*' && (i < 2 || text[i - 2] != '*') &&
				text[end] == '*' && text[end + 1] != '*';

			append_placeholder(out, maths, text + i, end - i, &info,
				guard_side(text, i, TRUE, emphasized, quote_open),
				guard_side(text, end, FALSE, emphasized, quote_open));
		}
		{
			/* Go on on the line the math ends on */
			const gchar *nl = g_strrstr_len(text + i, end - i, "\n");

			if (nl)
				line = nl + 1;
		}
		i = end;
	}
	g_free(s.no_math);
	g_free(s.table_row);
	return g_string_free(out, FALSE);
}

/* Drop the $ that the parser left at the end of 'out' (before a mark) */
static void drop_dollar(GString *out)
{
	if (out->len > 0 && out->str[out->len - 1] == '$')
		g_string_truncate(out, out->len - 1);
}

gchar *markdown_restore_math(gchar *html, GPtrArray *maths)
{
	GString *out;
	const gchar *p, *mark;
	/* Placeholders whose parts the parser moved apart (e.g. into two
	 * blocks, at some odd Markdown): their math is put where they start,
	 * the parts after are dropped, so that no text is lost */
	guint broken = 0;
	/* Whether the text before is in a tag (an attribute value) */
	gboolean in_tag = FALSE;

	if (!html || (!strstr(html, "\xee\x80") && !strstr(html, "%EE%80%83")))
		return html;

	out = g_string_sized_new(strlen(html));
	p = html;
	/* The marks are U+E000 to U+E003 */
	while ((mark = strstr(p, "\xee\x80")) != NULL)
	{
		const gchar *before;

		g_string_append_len(out, p, mark - p);
		for (before = mark; before > p && before[-1] != '<' && before[-1] != '>'; before--)
			;
		if (before > p)
			in_tag = before[-1] == '<';
		if (strncmp(mark, MATH_DOLLAR, MARK_LEN) == 0)
		{
			/* The $ before it (or the mark alone), in a span of its own
			 * (not in a tag) */
			if (in_tag)
			{
				if (out->len == 0 || out->str[out->len - 1] != '$')
					g_string_append_c(out, '$');
			}
			else
			{
				drop_dollar(out);
				g_string_append(out, "<span>$</span>");
			}
			p = mark + MARK_LEN;
		}
		else if (strncmp(mark, MATH_START, MARK_LEN) == 0)
		{
			const gchar *q = mark + MARK_LEN;
			gchar *num_end;
			guint64 index = g_ascii_strtoull(q, &num_end, 10);

			if (num_end == mark + MARK_LEN || index >= maths->len)
			{
				/* Not a placeholder of ours: keep it */
				g_string_append_len(out, mark, MARK_LEN);
				p = mark + MARK_LEN;
				continue;
			}
			drop_dollar(out);
			{
				gchar *escaped = g_markup_escape_text(g_ptr_array_index(maths, index), -1);

				g_string_append(out, escaped);
				g_free(escaped);
			}
			/* The line breaks of the math, as the parser left them:
			 * spaces or a carriage return there too, and block quote
			 * markers it took for text (lazy lines) */
			q = num_end;
			for (;;)
			{
				if (*q == '\n' || *q == '\r' || *q == ' ' || *q == '\t')
					q++;
				else if (strncmp(q, MATH_LINE, MARK_LEN) == 0)
					q += MARK_LEN;
				else if (strncmp(q, "&gt;", 4) == 0)
					q += 4;
				else
					break;
			}
			if (strncmp(q, MATH_END, MARK_LEN) == 0)
				p = q + MARK_LEN + (q[MARK_LEN] == '$');
			else
			{
				broken++;
				p = num_end;
			}
		}
		else if (broken > 0 && strncmp(mark, MATH_LINE, MARK_LEN) == 0)
			p = mark + MARK_LEN;
		else if (broken > 0 && strncmp(mark, MATH_END, MARK_LEN) == 0)
		{
			broken--;
			p = mark + MARK_LEN + (mark[MARK_LEN] == '$');
		}
		else
		{
			/* Another character */
			g_string_append_len(out, mark, 2);
			p = mark + 2;
		}
	}
	g_string_append(out, p);
	g_free(html);
	html = g_string_free(out, FALSE);
	/* A dollar mark in a URL the parser linked (percent-encoded in its
	 * href, after the $) */
	if (strstr(html, "%EE%80%83"))
	{
		gchar **parts = g_strsplit(html, "%EE%80%83", -1);

		g_free(html);
		html = g_strjoinv("", parts);
		g_strfreev(parts);
	}
	return html;
}
