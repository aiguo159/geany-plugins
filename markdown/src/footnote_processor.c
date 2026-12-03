/*
 * footnote_processor.c - Comprehensive footnote processing for Geany markdown
 *
 * This module provides proper footnote functionality for markdown processing.
 *
 * Copyright 2024 The Geany contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "footnote_processor.h"
#include <string.h>
#include <stdlib.h>

/* A footnote */
typedef struct {
	gchar *id;		/* Original footnote ID (e.g., "note1") */
	gint number;		/* Assigned number (1, 2, 3, ...) */
	gchar *content;		/* Footnote content text */
} FootnoteInfo;

/* Footnote processor context */
typedef struct {
	GHashTable *footnotes;		/* Map of id -> FootnoteInfo */
	GPtrArray *ordered_footnotes;	/* Ordered list of footnotes by appearance */
	gint next_number;		/* Next footnote number to assign */
	GHashTable *references;		/* Map of reference id -> URL for reference-style links */
} FootnoteProcessor;

/* A footnote reference "[^label]".  Labels cannot contain blanks (as in
 * pandoc), so that "[^" in prose or in a reference being typed does not
 * reach to some ']' further on, possibly lines later. */
#define FOOTNOTE_REF_PATTERN "\\[\\^([^\\]\\s]+)\\]"

/* Length of the footnote label at 'p' (just after "[^") up to the closing
 * ']', or 0 if there is no valid label there */
static gsize footnote_label_len(const gchar *p)
{
	gsize n = 0;

	while (p[n] && p[n] != ']' && !g_ascii_isspace(p[n]))
		n++;
	return (n > 0 && p[n] == ']') ? n : 0;
}

/* Indentation in columns of [p, end), which starts at column 'col' of its
 * line: tabs advance to the next multiple of 4 of the line, as the parser
 * expands them.  *first is set to the first non-blank character. */
static gint line_indent_at(const gchar *p, const gchar *end, gint col, const gchar **first)
{
	gint c = col;

	for (; p < end && (*p == ' ' || *p == '\t'); p++)
		c = *p == '\t' ? c + 4 - c % 4 : c + 1;
	*first = p;
	return c - col;
}

/* Indentation in columns of the line [p, end) */
static gint line_indent(const gchar *p, const gchar *end, const gchar **first)
{
	return line_indent_at(p, end, 0, first);
}

/* Whether [p, end) (a line without its indentation) is a horizontal rule
 * such as "---" or "* * *" */
static gboolean is_rule(const gchar *p, const gchar *end)
{
	gchar c = p < end ? *p : '\0';
	gint n = 0;

	if (c != '-' && c != '*' && c != '_')
		return FALSE;
	for (; p < end; p++)
	{
		if (*p == c)
			n++;
		else if (*p != ' ' && *p != '\t')
			return FALSE;
	}
	return n >= 3;
}

/* Whether [p, end) (a line without its indentation) starts a list item */
static gboolean is_list_item(const gchar *p, const gchar *end)
{
	const gchar *q = p;

	if (is_rule(p, end))
		return FALSE;
	if (q < end && (*q == '-' || *q == '*' || *q == '+'))
		q++;
	else
	{
		while (q < end && g_ascii_isdigit(*q))
			q++;
		if (q == p || q >= end || *q != '.')
			return FALSE;
		q++;
	}
	return q < end && (*q == ' ' || *q == '\t');
}

/* Whether 'line' ends a footnote definition that runs up to the line before
 * it: a blank line, or a line that starts another block (another footnote,
 * a reference definition, a heading, a quote, a fence, a table, a list or a
 * rule).  Other lines, in particular indented ones, continue the footnote. */
static gboolean starts_block(const gchar *line)
{
	const gchar *end = line + strcspn(line, "\r\n");
	const gchar *p;

	line_indent(line, end, &p);
	if (p == end)
		return TRUE;
	if (p != line)
		return FALSE;
	if (*p == '[')
	{
		const gchar *close = memchr(p, ']', end - p);
		return close && close + 1 < end && close[1] == ':';
	}
	return *p == '#' || *p == '>' || *p == '|' || g_str_has_prefix(p, "```") ||
		is_list_item(p, end) || is_rule(p, end);
}

/* Placeholders are "\x02<index>\x03": the control characters do not occur in
 * Markdown text, and the formatting rules do not match digits */
#define PLACEHOLDER_START '\x02'
#define PLACEHOLDER_END '\x03'

/* Append a placeholder for 'html' (which is taken over) */
static void append_placeholder(GString *out, GPtrArray *spans, gchar *html)
{
	g_string_append_printf(out, "%c%u%c", PLACEHOLDER_START, spans->len, PLACEHOLDER_END);
	g_ptr_array_add(spans, html);
}

gchar *markdown_protect_code_spans(const gchar *text, GPtrArray *spans)
{
	GString *out = g_string_sized_new(strlen(text));
	const gchar *p = text;

	while (*p)
	{
		const gchar *close;
		gsize n;

		if (*p == '\\' && p[1] == '`')
		{
			g_string_append_len(out, p, 2);
			p += 2;
			continue;
		}
		if (*p != '`')
		{
			g_string_append_c(out, *p++);
			continue;
		}

		/* A run of n backticks up to the next run of exactly n */
		n = strspn(p, "`");
		for (close = strchr(p + n, '`'); close; close = strchr(close, '`'))
		{
			gsize m = strspn(close, "`");

			if (m == n)
				break;
			close += m;
		}
		if (!close)
		{
			g_string_append_len(out, p, n);
			p += n;
			continue;
		}

		{
			gchar *content = g_strndup(p + n, close - p - n);
			gchar *escaped = g_markup_escape_text(g_strstrip(content), -1);

			append_placeholder(out, spans, g_strconcat("<code>", escaped, "</code>", NULL));
			g_free(escaped);
			g_free(content);
		}
		p = close + n;
	}
	return g_string_free(out, FALSE);
}

/* Fetch a group of a match ("" if it did not take part in the match) as
 * text escaped for HTML.  Protected code spans in it become their text. */
static gchar *fetch_escaped(const GMatchInfo *info, gint group, GPtrArray *spans)
{
	gchar *s = g_match_info_fetch(info, group);
	GString *out = g_string_new(NULL);
	const gchar *p = s ? s : "";

	while (*p)
	{
		const gchar *next = strchr(p, PLACEHOLDER_START);
		gchar *escaped, *end;
		guint64 n;

		escaped = g_markup_escape_text(p, next ? next - p : -1);
		g_string_append(out, escaped);
		g_free(escaped);
		if (!next)
			break;

		n = g_ascii_strtoull(next + 1, &end, 10);
		if (end > next + 1 && *end == PLACEHOLDER_END && n < spans->len)
		{
			const gchar *html = g_ptr_array_index(spans, n);

			/* "<code>escaped text</code>" */
			if (g_str_has_prefix(html, "<code>") && g_str_has_suffix(html, "</code>"))
				g_string_append_len(out, html + 6, strlen(html) - 13);
			p = end + 1;
		}
		else
			p = next + 1;
	}
	g_free(s);
	return g_string_free(out, FALSE);
}

/* Optional title attribute for title "group" */
static gchar *fetch_title_attribute(const GMatchInfo *info, gint group, GPtrArray *spans)
{
	gchar *title = fetch_escaped(info, group, spans);
	gchar *attr = *title ? g_strdup_printf(" title=\"%s\"", title) : g_strdup("");

	g_free(title);
	return attr;
}

static gboolean protect_image(const GMatchInfo *info, GString *out, gpointer spans)
{
	gchar *alt = fetch_escaped(info, 1, spans);
	gchar *src = fetch_escaped(info, 2, spans);
	gchar *title = fetch_title_attribute(info, 3, spans);

	append_placeholder(out, spans, g_strdup_printf("<img src=\"%s\" alt=\"%s\"%s/>", src, alt, title));
	g_free(alt);
	g_free(src);
	g_free(title);
	return FALSE;
}

static gboolean protect_link(const GMatchInfo *info, GString *out, gpointer spans)
{
	gchar *text = g_match_info_fetch(info, 1);
	gchar *href = fetch_escaped(info, 2, spans);
	gchar *title = fetch_title_attribute(info, 3, spans);

	append_placeholder(out, spans, g_strdup_printf("<a href=\"%s\"%s>", href, title));
	g_string_append(out, text);
	g_string_append(out, "</a>");
	g_free(text);
	g_free(href);
	g_free(title);
	return FALSE;
}

static gboolean protect_autolink(const GMatchInfo *info, GString *out, gpointer spans)
{
	gchar *uri = fetch_escaped(info, 1, spans);

	append_placeholder(out, spans, g_strdup_printf("<a href=\"%s\">%s</a>", uri, uri));
	g_free(uri);
	return FALSE;
}

static gboolean protect_email(const GMatchInfo *info, GString *out, gpointer spans)
{
	gchar *address = fetch_escaped(info, 1, spans);

	append_placeholder(out, spans, g_strdup_printf("<a href=\"mailto:%s\">%s</a>", address, address));
	g_free(address);
	return FALSE;
}

gchar *markdown_protect_links(const gchar *text, GPtrArray *spans)
{
	static const struct
	{
		const gchar *pattern;
		GRegexEvalCallback protect;
	}
	rules[] = {
		/* Images first, they can be the text of a link */
		{ "!\\[([^\\]]*)\\]\\(\\s*([^)\\s]+)(?:\\s+\"([^\"]*)\")?\\s*\\)", protect_image },
		{ "\\[([^\\]]+)\\]\\(\\s*([^)\\s]+)(?:\\s+\"([^\"]*)\")?\\s*\\)", protect_link },
		{ "<(https?://[^>\\s]+)>", protect_autolink },
		{ "<(?:mailto:)?([^@>\\s]+@[^@>\\s]+\\.[^@>\\s]+)>", protect_email }
	};
	gchar *result = g_strdup(text);
	guint i;

	for (i = 0; i < G_N_ELEMENTS(rules); i++)
	{
		GRegex *regex = g_regex_new(rules[i].pattern, 0, 0, NULL);
		gchar *replaced;

		if (!regex)
			continue;
		replaced = g_regex_replace_eval(regex, result, -1, 0, 0, rules[i].protect, spans, NULL);
		g_regex_unref(regex);
		if (replaced)
		{
			g_free(result);
			result = replaced;
		}
	}
	return result;
}

gchar *markdown_restore_protected(gchar *text, GPtrArray *spans)
{
	GString *out;
	const gchar *p;

	if (spans->len == 0)
		return text;

	out = g_string_sized_new(strlen(text));
	for (p = text; *p; )
	{
		if (*p == PLACEHOLDER_START)
		{
			gchar *end;
			guint64 n = g_ascii_strtoull(p + 1, &end, 10);

			if (end > p + 1 && *end == PLACEHOLDER_END && n < spans->len)
			{
				g_string_append(out, g_ptr_array_index(spans, n));
				p = end + 1;
				continue;
			}
		}
		g_string_append_c(out, *p++);
	}
	g_free(text);
	return g_string_free(out, FALSE);
}

/* Replace all matches of 'pattern' in 'text', which is freed */
static gchar *replace_all_matches(gchar *text, const gchar *pattern, const gchar *replacement)
{
	GRegex *regex = g_regex_new(pattern, 0, 0, NULL);
	gchar *result;

	if (!regex)
		return text;
	result = g_regex_replace(regex, text, -1, 0, replacement, 0, NULL);
	g_regex_unref(regex);
	if (!result)
		return text;
	g_free(text);
	return result;
}

/* Split the line [line, end) into block quote markers and content: a '>'
 * at the indentation of the enclosing block ('base', or for a new quote any
 * list level up to it if 'any_level') followed by an optional space, and
 * nested '>' right after it.  Sets *first to the first non-blank character
 * of the content, *indent to the content's indentation (tabs are expanded
 * before the parser removes the markers, so a tab can supply the optional
 * space) and *level to the indentation of the first '>'.  Returns the
 * number of markers. */
static gint split_quote_line(const gchar *line, const gchar *end, gint base, gboolean any_level,
	const gchar **first, gint *indent, gint *level)
{
	const gchar *p;
	gint col = line_indent_at(line, end, 0, &p);
	gint content_col = 0, depth = 0;

	*level = col;
	if (p < end && *p == '>' && (col == base || (any_level && col < base && col % 4 == 0)))
	{
		gboolean tab_space = FALSE;

		while (p < end && *p == '>')
		{
			p++;
			col++;
			depth++;
			if (p < end && *p == ' ')
			{
				p++;
				col++;
			}
			else if (p < end && *p == '\t')
			{
				tab_space = TRUE;
				break;
			}
		}
		content_col = col + (tab_space ? 1 : 0);
	}
	else
	{
		p = line;
		col = 0;
	}
	*indent = col + line_indent_at(p, end, col, first) - content_col;
	return depth;
}

/* The character of the code fence that [p, end) (a line without its
 * indentation) opens or closes: '`' or '~' (cmark-gfm also knows ~~~
 * fences), or 0 */
static gchar fence_char(const gchar *p, const gchar *end)
{
	if (end - p >= 3 && (strncmp(p, "```", 3) == 0 || strncmp(p, "~~~", 3) == 0))
		return *p;
	return 0;
}

/* The length of the fence that opens code at [p, end), or 0: a backtick
 * fence has no backtick after it (```x``` is inline code) */
static gsize fence_open_len(const gchar *p, const gchar *end)
{
	const gchar *q = p;

	if (!fence_char(p, end))
		return 0;
	while (q < end && *q == *p)
		q++;
	if (*p == '`' && memchr(q, '`', end - q))
		return 0;
	return q - p;
}

/* Whether [p, end) closes the code of a fence of 'c' and length 'len': at
 * least as long, with nothing after it */
static gboolean fence_closes(const gchar *p, const gchar *end, gchar c, gsize len)
{
	const gchar *q = p;

	while (q < end && *q == c)
		q++;
	if ((gsize) (q - p) < len)
		return FALSE;
	while (q < end && (*q == ' ' || *q == '\t'))
		q++;
	return q == end;
}

/* Whether [p, end) (a line at the start of its block's content) ends a
 * block of its own, after which an indented line starts a code block as
 * after a blank line: an ATX heading, or a setext underline below text,
 * with nothing after it.  (A rule needs a blank line after it.) */
static gboolean is_line_block(const gchar *p, const gchar *end, gboolean after_text)
{
	const gchar *q = p;

	if (p < end && *p == '#')
	{
		/* A heading needs some text */
		while (q < end && (*q == '#' || *q == ' ' || *q == '\t'))
			q++;
		return q < end;
	}
	if (!after_text || p >= end || (*p != '=' && *p != '-'))
		return FALSE;
	while (q < end && *q == *p)
		q++;
	return q == end;
}

/* Find the parts of 'text' that are code (see footnote_processor.h) */
gboolean *markdown_find_code(const gchar *text)
{
	gsize len = strlen(text);
	gboolean *code = g_new0(gboolean, len + 1);
	/* The character of the open fence, closed by the same one */
	gchar in_fence = 0;
	gsize fence_len = 0;
	/* The start of the text counts as following a blank line */
	gboolean prev_blank = TRUE;
	/* Whether the previous line is paragraph or list item text, which an
	 * indented line continues instead of starting a code block */
	gboolean prev_text = FALSE;
	/* Indentation that makes an indented code block: 4 columns, plus 4 per
	 * level of list nesting (list items are parsed with their content
	 * indentation removed) */
	gint code_indent = 4;
	/* Block quotes: their content is parsed on its own.  A quote goes on
	 * over blank lines and lazy lines without '>' after its lines; a line
	 * without '>' after a blank line without '>' ends it. */
	gboolean in_quote = FALSE, prev_unmarked_blank = FALSE, quote_after_blank = FALSE;
	gint quote_depth = 0, quote_level = 0, outer_code_indent = 4;
	gsize i = 0;

	while (i < len)
	{
		const gchar *line = text + i;
		const gchar *eol = strchr(line, '\n');
		const gchar *end, *first;
		gboolean blank, line_block, is_code = FALSE;
		gint indent, depth, level;

		if (!eol)
			eol = text + len;
		end = eol;
		if (end > line && end[-1] == '\r')
			end--;
		depth = split_quote_line(line, end, in_quote ? quote_level : code_indent - 4,
			!in_quote, &first, &indent, &level);
		blank = first == end;

		/* After a blank line without '>', a line without the quote's '>'
		 * ends the quote; it may start another one at an outer level */
		if (!in_fence && in_quote && depth == 0 && !blank && prev_unmarked_blank)
		{
			in_quote = FALSE;
			code_indent = outer_code_indent;
			depth = split_quote_line(line, end, code_indent - 4, TRUE, &first, &indent, &level);
			blank = first == end;
		}

		if (!in_fence && depth > 0 && (!in_quote || depth > quote_depth))
		{
			/* A new quote, or a nested one: its blocks start anew */
			if (!in_quote)
			{
				/* After a blank line the quote is at the list level of its
				 * indentation, else in the current list item */
				outer_code_indent = prev_blank ? (level / 4 + 1) * 4 : code_indent;
				quote_level = level;
				quote_after_blank = prev_blank;
			}
			code_indent = 4;
			prev_blank = TRUE;
			prev_text = FALSE;
		}
		else if (!in_fence && depth == 0 && in_quote && !blank)
		{
			if (quote_level > 0 && is_list_item(first, end) &&
				indent < (quote_after_blank ? quote_level : outer_code_indent))
			{
				/* The end of the quote at a list item outside of the
				 * content the quote is part of: that of the list item it
				 * is in after a blank line, else the list level it lazily
				 * continues */
				in_quote = FALSE;
				code_indent = outer_code_indent;
			}
			else
			{
				/* A lazy line of the quote, in the content of the list
				 * item the quote is in */
				indent = MAX(0, indent - quote_level);
			}
		}
		if (!in_fence && depth > 0)
		{
			in_quote = TRUE;
			quote_depth = depth;
		}

		if (in_fence)
		{
			is_code = TRUE;
			if (!blank && indent < code_indent && fence_closes(first, end, in_fence, fence_len))
				in_fence = 0;
		}
		else if (blank)
			;
		else if (indent >= code_indent)
		{
			/* Code, unless it continues the text of the previous line */
			is_code = !prev_text;
		}
		else
		{
			/* A list item opens a nesting level; other blocks after a blank
			 * line belong to the list item their indentation belongs to,
			 * or to no list if not indented */
			const gchar *content = first;

			if (is_list_item(first, end))
				code_indent = (indent / 4 + 2) * 4;
			else if (prev_blank)
				code_indent = (indent / 4 + 1) * 4;
			/* A fence may open on the line of a list item ("- ```sh") */
			while (is_list_item(content, end))
			{
				content += strcspn(content, " \t");
				while (content < end && (*content == ' ' || *content == '\t'))
					content++;
			}
			if ((fence_len = fence_open_len(content, end)) > 0)
			{
				in_fence = *content;
				is_code = TRUE;
			}
		}

		if (is_code)
		{
			gsize j, stop = MIN((gsize) (eol - text) + 1, len);

			for (j = i; j < stop; j++)
				code[j] = TRUE;
		}
		/* At the start of the content of a block: a list level removes at
		 * most 4 columns, lines are lazy at lower levels */
		line_block = !blank && indent % 4 == 0 && indent <= code_indent - 4 &&
			is_line_block(first, end, prev_text);
		prev_text = !blank && !is_code && !line_block;
		prev_blank = blank;
		prev_unmarked_blank = blank && depth == 0;
		i = eol - text + 1;
	}

	/* Inline code spans: a run of N backticks up to the next run of exactly
	 * N backticks in the same paragraph */
	for (i = 0; i < len; )
	{
		gsize n = 0, j;

		if (code[i] || text[i] != '`')
		{
			if (text[i] == '\\' && text[i + 1] == '`')
				i++;
			i++;
			continue;
		}
		while (i + n < len && text[i + n] == '`')
			n++;
		for (j = i + n; j < len && !code[j]; j++)
		{
			if (text[j] == '\n')
			{
				/* a blank line ends the paragraph */
				gsize k = j + 1;
				while (k < len && (text[k] == ' ' || text[k] == '\t' || text[k] == '\r'))
					k++;
				if (k >= len || text[k] == '\n')
					break;
			}
			else if (text[j] == '`')
			{
				gsize m = 0;
				while (j + m < len && text[j + m] == '`')
					m++;
				if (m == n)
				{
					gsize k;
					for (k = i; k < j + m; k++)
						code[k] = TRUE;
					break;
				}
				j += m - 1;
			}
		}
		i += n;
		while (i < len && code[i])
			i++;
	}

	return code;
}

/**
 * Create a new footnote info structure
 */
static FootnoteInfo* footnote_info_new(const gchar *id, const gchar *content)
{
	FootnoteInfo *info = g_new0(FootnoteInfo, 1);
	info->id = g_strdup(id);
	info->content = g_strdup(content);
	info->number = 0;
	return info;
}

/**
 * Free footnote info structure
 */
static void footnote_info_free(FootnoteInfo *info)
{
	if (info) {
		g_free(info->id);
		g_free(info->content);
		g_free(info);
	}
}

/**
 * Create a new footnote processor
 */
static FootnoteProcessor* footnote_processor_new(void)
{
	FootnoteProcessor *processor = g_new0(FootnoteProcessor, 1);
	processor->footnotes = g_hash_table_new_full(g_str_hash, g_str_equal,
												 g_free, (GDestroyNotify)footnote_info_free);
	processor->ordered_footnotes = g_ptr_array_new();
	processor->references = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	processor->next_number = 1;
	return processor;
}

/**
 * Free footnote processor
 */
static void footnote_processor_free(FootnoteProcessor *processor)
{
	if (processor) {
		g_hash_table_destroy(processor->footnotes);
		g_ptr_array_free(processor->ordered_footnotes, TRUE);
		g_hash_table_destroy(processor->references);
		g_free(processor);
	}
}

/**
 * Check if text contains footnote references or definitions
 */
gboolean footnote_processor_contains_footnotes(const gchar *text)
{
	/* Footnote references [^id], which includes definitions [^id]: content */
	return text != NULL && g_regex_match_simple(FOOTNOTE_REF_PATTERN, text, 0, 0);
}

/**
 * Process footnote references in text
 */
static gchar* footnote_processor_process_references(FootnoteProcessor *processor, const gchar *text)
{
	if (!processor || !text)
		return g_strdup(text ? text : "");

	GString *result = g_string_new("");
	GRegex *ref_regex = g_regex_new(FOOTNOTE_REF_PATTERN, 0, 0, NULL);

	if (!ref_regex) {
		g_string_append(result, text);
		return g_string_free(result, FALSE);
	}

	GMatchInfo *match_info;
	gint last_pos = 0;
	gboolean *code = markdown_find_code(text);

	if (g_regex_match_full(ref_regex, text, -1, 0, 0, &match_info, NULL)) {
		do {
			gint start_pos, end_pos;
			g_match_info_fetch_pos(match_info, 0, &start_pos, &end_pos);

			/* Leave references in code alone */
			if (code[start_pos])
				continue;

			/* Add text before the match */
			g_string_append_len(result, text + last_pos, start_pos - last_pos);

			/* Get the footnote ID */
			gchar *footnote_id = g_match_info_fetch(match_info, 1);

			/* Look up footnote info (should already exist from pre-scan) */
			FootnoteInfo *info = g_hash_table_lookup(processor->footnotes, footnote_id);
			if (!info) {
				/* Fallback: create new footnote entry if somehow missed in pre-scan */
				info = footnote_info_new(footnote_id, "");
				info->number = processor->next_number++;

				gchar *key = g_strdup(footnote_id);
				g_hash_table_insert(processor->footnotes, key, info);
				g_ptr_array_add(processor->ordered_footnotes, info);
			}

			/* Replace with numbered reference */
			g_string_append_printf(result, "<sup><a href=\"#fn:%d\" id=\"fnref:%d\">%d</a></sup>",
								  info->number, info->number, info->number);

			g_free(footnote_id);
			last_pos = end_pos;

		} while (g_match_info_next(match_info, NULL));
	}

	/* Add remaining text */
	g_string_append(result, text + last_pos);

	g_match_info_free(match_info);
	g_regex_unref(ref_regex);
	g_free(code);

	return g_string_free(result, FALSE);
}

/**
 * Parse reference definitions from text and store in processor
 * Handles definitions like: [ref]: http://example.com "Optional Title"
 */
static void footnote_processor_parse_references(FootnoteProcessor *processor, const gchar *text)
{
	if (!processor || !text)
		return;

	GRegex *ref_regex;
	GMatchInfo *match_info;
	GError *error = NULL;

	/* Match reference definitions: [ref]: url "optional title" */
	ref_regex = g_regex_new("^\\s*\\[([^\\]]+)\\]:\\s*([^\\s]+)(?:\\s+[\"']([^\"']*)[\"'])?\\s*$",
						   G_REGEX_MULTILINE, 0, &error);

	if (!ref_regex || error) {
		if (error) g_error_free(error);
		if (ref_regex) g_regex_unref(ref_regex);
		return;
	}

	if (g_regex_match(ref_regex, text, 0, &match_info)) {
		do {
			gchar *ref_id = g_match_info_fetch(match_info, 1);
			gchar *ref_url = g_match_info_fetch(match_info, 2);

			if (ref_id && ref_url) {
				/* Store the reference definition */
				g_hash_table_insert(processor->references,
								   g_strdup(ref_id), g_strdup(ref_url));
			}

			g_free(ref_id);
			g_free(ref_url);
		} while (g_match_info_next(match_info, NULL));
	}

	g_match_info_free(match_info);
	g_regex_unref(ref_regex);
}

/**
 * Process reference-style links in text using stored reference definitions
 * This handles [text][ref] syntax in main document content
 */
static gchar* footnote_processor_resolve_references(FootnoteProcessor *processor, const gchar *text)
{
	if (!processor || !text)
		return g_strdup(text ? text : "");

	GRegex *regex;
	GMatchInfo *match_info;
	GError *error = NULL;

	/* Process reference-style links [text][ref] */
	regex = g_regex_new("\\[([^\\]]+)\\]\\[([^\\]]+)\\]", 0, 0, &error);
	if (!regex || error) {
		if (error) g_error_free(error);
		if (regex) g_regex_unref(regex);
		return g_strdup(text);
	}

	GString *result = g_string_new("");
	const gchar *text_ptr = text;
	gint last_pos = 0;
	gboolean *code = markdown_find_code(text);

	if (g_regex_match(regex, text, 0, &match_info)) {
		do {
			gint start_pos, end_pos;
			g_match_info_fetch_pos(match_info, 0, &start_pos, &end_pos);

			/* Leave links in code alone */
			if (code[start_pos])
				continue;

			/* Add text before this match */
			g_string_append_len(result, text_ptr + last_pos, start_pos - last_pos);

			gchar *link_text = g_match_info_fetch(match_info, 1);
			gchar *ref_id = g_match_info_fetch(match_info, 2);

			/* Look up the reference URL */
			const gchar *ref_url = NULL;
			if (processor->references) {
				ref_url = g_hash_table_lookup(processor->references, ref_id);
			}

			if (ref_url) {
				/* Replace with proper link - use markdown format for main content */
				g_string_append_printf(result, "[%s](%s)", link_text, ref_url);
			} else {
				/* Reference not found, keep original text */
				g_string_append_printf(result, "[%s][%s]", link_text, ref_id);
			}

			g_free(link_text);
			g_free(ref_id);
			last_pos = end_pos;
		} while (g_match_info_next(match_info, NULL));
	}

	/* Add remaining text */
	g_string_append(result, text_ptr + last_pos);

	g_match_info_free(match_info);
	g_regex_unref(regex);
	g_free(code);

	return g_string_free(result, FALSE);
}

/**
 * Extract footnote definitions from text (supports multi-line footnotes)
 */
static gchar* footnote_processor_extract_definitions(FootnoteProcessor *processor, const gchar *text)
{
	if (!processor || !text)
		return g_strdup(text ? text : "");

	/* Parse reference definitions if not already done */
	footnote_processor_parse_references(processor, text);

	GString *result = g_string_new("");
	const gchar *ptr = text;
	gboolean *code = markdown_find_code(text);

	while (*ptr) {
		/* Look for footnote definition start (only at the start of a line,
		 * outside of code blocks) */
		if ((ptr == text || ptr[-1] == '\n') && !code[ptr - text] &&
			g_str_has_prefix(ptr, "[^") && footnote_label_len(ptr + 2) > 0) {
			const gchar *id_start = ptr + 2;
			const gchar *id_end = id_start + footnote_label_len(id_start);

			if (*(id_end + 1) == ':') {
				/* Found footnote definition */
				gsize id_len = id_end - id_start;
				gchar *footnote_id = g_strndup(id_start, id_len);

				/* Extract content (everything until next footnote or end) */
				const gchar *content_start = id_end + 2;
				while (*content_start == ' ' || *content_start == '\t') {
					content_start++; /* Skip initial whitespace */
				}

				const gchar *content_end = content_start;
				const gchar *next_line = content_start;

				/* Find the end of this footnote definition */
				while (*next_line) {
					const gchar *line_end = strchr(next_line, '\n');
					if (!line_end) {
						/* Last line */
						content_end = next_line + strlen(next_line);
						break;
					}

					const gchar *next_line_start = line_end + 1;

					/* The footnote ends at a blank line and at a line that
					 * starts another block (e.g. the next footnote) */
					if (starts_block(next_line_start)) {
						content_end = line_end;
						break;
					}

					content_end = line_end;
					next_line = next_line_start;
				}

				gsize content_len = content_end - content_start;
				gchar *footnote_content = g_strndup(content_start, content_len);

				/* Clean up content (trim trailing whitespace) */
				g_strstrip(footnote_content);

				/* Update existing footnote or create new one */
				FootnoteInfo *info = g_hash_table_lookup(processor->footnotes, footnote_id);
				if (info) {
					g_free(info->content);
					info->content = g_strdup(footnote_content);
				} else {
					info = footnote_info_new(footnote_id, footnote_content);
					info->number = processor->next_number++;

					gchar *key = g_strdup(footnote_id);
					g_hash_table_insert(processor->footnotes, key, info);
					g_ptr_array_add(processor->ordered_footnotes, info);
				}

				g_free(footnote_id);
				g_free(footnote_content);

				/* Skip to after this footnote definition, leaving its lines
				 * empty so that the line numbers of the text do not change
				 * (scroll sync relies on them). */
				const gchar *def_start = ptr;
				ptr = content_end;
				if (*ptr == '\n') ptr++;
				for (const gchar *q = def_start; q < ptr; q++) {
					if (*q == '\n')
						g_string_append_c(result, '\n');
				}
				continue;
			}
		}

		/* Not a footnote definition, copy character */
		g_string_append_c(result, *ptr);
		ptr++;
	}

	g_free(code);
	return g_string_free(result, FALSE);
}

/* Resolve the reference-style links [text][ref] of a footnote into inline
 * links [text](url); unknown references are left as they are */
static gchar *resolve_footnote_references(FootnoteProcessor *processor, gchar *text)
{
	GRegex *regex = g_regex_new("\\[([^\\]]+)\\]\\[([^\\]]+)\\]", 0, 0, NULL);
	GMatchInfo *match_info;
	GString *out;
	gint last_pos = 0;

	if (!regex)
		return text;

	out = g_string_new(NULL);
	if (g_regex_match(regex, text, 0, &match_info)) {
		do {
			gint start_pos, end_pos;
			gchar *ref_id = g_match_info_fetch(match_info, 2);
			const gchar *ref_url = g_hash_table_lookup(processor->references, ref_id);

			g_match_info_fetch_pos(match_info, 0, &start_pos, &end_pos);
			g_string_append_len(out, text + last_pos, start_pos - last_pos);
			if (ref_url) {
				gchar *link_text = g_match_info_fetch(match_info, 1);

				g_string_append_printf(out, "[%s](%s)", link_text, ref_url);
				g_free(link_text);
			} else {
				g_string_append_len(out, text + start_pos, end_pos - start_pos);
			}
			g_free(ref_id);
			last_pos = end_pos;
		} while (g_match_info_next(match_info, NULL));
	}
	g_match_info_free(match_info);
	g_regex_unref(regex);

	g_string_append(out, text + last_pos);
	g_free(text);
	return g_string_free(out, FALSE);
}

/**
 * Process inline markdown formatting within footnote content
 */
static gchar* process_footnote_content(FootnoteProcessor *processor, const gchar *content)
{
	static const gchar *const rules[][2] = {
		{ "\\*\\*([^*]+)\\*\\*", "<strong>\\1</strong>" },
		{ "__([^_]+)__", "<strong>\\1</strong>" },
		{ "(?<!\\*)\\*([^*]+)\\*(?!\\*)", "<em>\\1</em>" },
		{ "(?<!_)_([^_]+)_(?!_)", "<em>\\1</em>" },
		{ "~~([^~]+)~~", "<del>\\1</del>" },
		/* Line breaks (two spaces at the end of a line) */
		{ "  \\r?\\n", "<br/>\\n" }
	};
	GPtrArray *spans;
	gchar *text, *result;
	guint i;

	if (!content || !*content)
		return g_strdup("");

	/* Code and links first: no formatting in code and in URLs */
	spans = g_ptr_array_new_with_free_func(g_free);
	text = markdown_protect_code_spans(content, spans);
	text = resolve_footnote_references(processor, text);
	result = markdown_protect_links(text, spans);
	g_free(text);

	for (i = 0; i < G_N_ELEMENTS(rules); i++)
		result = replace_all_matches(result, rules[i][0], rules[i][1]);

	result = markdown_restore_protected(result, spans);
	g_ptr_array_unref(spans);
	return result;
}

/**
 * Generate HTML for all collected footnotes
 */
static gchar* footnote_processor_generate_html(FootnoteProcessor *processor)
{
	if (!processor || processor->ordered_footnotes->len == 0)
		return g_strdup("");

	/* Check if we have any footnotes with actual content */
	gboolean has_content = FALSE;
	for (guint i = 0; i < processor->ordered_footnotes->len; i++) {
		FootnoteInfo *info = g_ptr_array_index(processor->ordered_footnotes, i);
		if (info->content && *info->content) {
			has_content = TRUE;
			break;
		}
	}

	/* Don't generate HTML if no footnotes have content */
	if (!has_content) {
		return g_strdup("");
	}

	/* Start with a blank line so that the block is not glued to the last
	 * paragraph of the text when the text does not end with a newline. */
	GString *html = g_string_new("\n\n<div class=\"footnotes\">\n<hr/>\n<ol>\n");

	for (guint i = 0; i < processor->ordered_footnotes->len; i++) {
		FootnoteInfo *info = g_ptr_array_index(processor->ordered_footnotes, i);

		if (info->content && *info->content) {
			/* Process markdown formatting in footnote content */
			gchar *formatted_content = process_footnote_content(processor, info->content);
			g_string_append_printf(html,
				"<li id=\"fn:%d\">%s <a href=\"#fnref:%d\" class=\"footnote-backref\">↩</a></li>\n",
				info->number, formatted_content, info->number);
			g_free(formatted_content);
		}
	}

	g_string_append(html, "</ol>\n</div>\n");

	return g_string_free(html, FALSE);
}

/**
 * Process a complete markdown document with footnotes
 */
gchar* footnote_processor_process_document(const gchar *markdown_text)
{
	if (!markdown_text)
		return g_strdup("");

	/* Check if document contains footnotes */
	if (!footnote_processor_contains_footnotes(markdown_text))
		return g_strdup(markdown_text);

	FootnoteProcessor *processor = footnote_processor_new();

	/* Step 1: Parse reference definitions first */
	footnote_processor_parse_references(processor, markdown_text);

	/* Step 2: First pass - scan for all footnote references to establish numbering order */
	GRegex *ref_regex = g_regex_new(FOOTNOTE_REF_PATTERN, 0, 0, NULL);
	if (ref_regex) {
		GMatchInfo *match_info;
		gboolean *code = markdown_find_code(markdown_text);
		if (g_regex_match_full(ref_regex, markdown_text, -1, 0, 0, &match_info, NULL)) {
			do {
				gint start_pos, end_pos;
				g_match_info_fetch_pos(match_info, 0, &start_pos, &end_pos);
				if (code[start_pos])
					continue;
				/* Definitions do not count, the numbers follow the
				 * references even if a definition comes first */
				if ((start_pos == 0 || markdown_text[start_pos - 1] == '\n') &&
					markdown_text[end_pos] == ':')
					continue;

				gchar *footnote_id = g_match_info_fetch(match_info, 1);

				/* Only create numbering for footnote if it's not already processed */
				FootnoteInfo *info = g_hash_table_lookup(processor->footnotes, footnote_id);
				if (!info) {
					info = footnote_info_new(footnote_id, "");
					info->number = processor->next_number++;

					gchar *key = g_strdup(footnote_id);
					g_hash_table_insert(processor->footnotes, key, info);
					g_ptr_array_add(processor->ordered_footnotes, info);
				}

				g_free(footnote_id);
			} while (g_match_info_next(match_info, NULL));
		}
		g_match_info_free(match_info);
		g_regex_unref(ref_regex);
		g_free(code);
	}

	/* Step 2: Extract footnote definitions and update content */
	gchar *text_without_definitions = footnote_processor_extract_definitions(processor, markdown_text);

	/* Step 3: Process footnote references with the established numbering */
	gchar *text_with_numbered_refs = footnote_processor_process_references(processor, text_without_definitions);

	/* Step 4: Process reference-style links in main document content */
	gchar *text_with_resolved_refs = footnote_processor_resolve_references(processor, text_with_numbered_refs);

	/* Step 5: Generate footnote section */
	gchar *footnote_html = footnote_processor_generate_html(processor);

	/* Step 6: Combine main content with footnotes */
	gchar *result = g_strconcat(text_with_resolved_refs, footnote_html, NULL);

	/* Cleanup */
	g_free(text_without_definitions);
	g_free(text_with_numbered_refs);
	g_free(text_with_resolved_refs);
	g_free(footnote_html);
	footnote_processor_free(processor);

	return result;
}