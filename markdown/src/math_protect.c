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
 * that a paragraph goes on).  They are Unicode private use characters: no
 * Markdown syntax, and HTML escaping (g_markup_escape_text()) leaves them
 * alone, unlike control characters. */
#define MATH_START "\xee\x80\x80"	/* U+E000 */
#define MATH_END "\xee\x80\x81"		/* U+E001 */
#define MATH_LINE "\xee\x80\x82"	/* U+E002 */
#define MARK_LEN 3

/* Whether the line starting at p is blank */
static gboolean line_is_blank(const gchar *p)
{
	while (*p == ' ' || *p == '\t' || *p == '\r')
		p++;
	return *p == '\n' || *p == '\0';
}

static gboolean is_space(gchar c)
{
	return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

/* The offset of the closing delimiter 'close' of math whose content starts
 * at 'start', or -1: math does not span a blank line or code, and needs some
 * content.  A backslash escapes the next character, except for \] and \)
 * closing \[ and \(. */
static gssize find_close(const gchar *text, const gboolean *code, gsize start,
	const gchar *close)
{
	gsize clen = strlen(close);
	gsize i;

	for (i = start; text[i]; i++)
	{
		if (code[i])
			return -1;
		if (text[i] == '\n' && line_is_blank(text + i + 1))
			return -1;
		if (strncmp(text + i, close, clen) == 0)
		{
			if (i == start)
				return -1;
			if (close[0] == '$' && clen == 1)
			{
				/* An inline $ closes after a non-space, not before a digit */
				if (is_space(text[i - 1]) || g_ascii_isdigit(text[i + 1]))
					continue;
			}
			return i;
		}
		if (text[i] == '\\' && text[i + 1] && text[i + 1] != '\n')
			i++;
	}
	return -1;
}

static void append_placeholder(GString *out, GPtrArray *maths, const gchar *math, gsize len)
{
	gsize i;

	g_string_append_printf(out, MATH_START "%u", maths->len);
	for (i = 0; i < len; i++)
	{
		if (math[i] == '\n')
			g_string_append(out, "\n" MATH_LINE);
	}
	g_string_append(out, MATH_END);
	g_ptr_array_add(maths, g_strndup(math, len));
}

gchar *markdown_protect_math(const gchar *text, GPtrArray *maths)
{
	gboolean *code;
	GString *out;
	gsize i = 0;

	if (!text)
		return g_strdup("");
	/* Nothing to do without math delimiters */
	if (!strchr(text, '$') && !strstr(text, "\\[") && !strstr(text, "\\("))
		return g_strdup(text);

	code = markdown_find_code(text);
	out = g_string_sized_new(strlen(text));
	while (text[i])
	{
		const gchar *close = NULL;
		gsize open_len = 0;
		gssize end;

		if (code[i])
		{
			g_string_append_c(out, text[i++]);
			continue;
		}
		if (text[i] == '\\')
		{
			if (text[i + 1] == '[')
				close = "\\]";
			else if (text[i + 1] == '(')
				close = "\\)";
			else
			{
				/* An escaped character (e.g. \$), or an escaped backslash */
				g_string_append_c(out, text[i++]);
				if (text[i] && !code[i])
					g_string_append_c(out, text[i++]);
				continue;
			}
			open_len = 2;
		}
		else if (text[i] == '$' && text[i + 1] == '$')
		{
			close = "$$";
			open_len = 2;
		}
		else if (text[i] == '$' && text[i + 1] && !is_space(text[i + 1]))
		{
			close = "$";
			open_len = 1;
		}

		if (!close || (end = find_close(text, code, i + open_len, close)) < 0)
		{
			/* No math: a $$ stays together, so that its second $ does not
			 * open inline math */
			gsize n = (text[i] == '$' && text[i + 1] == '$') ? 2 : 1;

			g_string_append_len(out, text + i, n);
			i += n;
			continue;
		}

		end += strlen(close);
		append_placeholder(out, maths, text + i, end - i);
		i = end;
	}
	g_free(code);
	return g_string_free(out, FALSE);
}

gchar *markdown_restore_math(gchar *html, GPtrArray *maths)
{
	GString *out;
	const gchar *p, *start;

	if (!html || maths->len == 0 || !strstr(html, MATH_START))
		return html;

	out = g_string_sized_new(strlen(html));
	p = html;
	while ((start = strstr(p, MATH_START)) != NULL)
	{
		const gchar *q = start + MARK_LEN;
		gchar *num_end;
		guint64 index = g_ascii_strtoull(q, &num_end, 10);

		g_string_append_len(out, p, start - p);
		q = num_end;
		/* The line breaks of the math (the parser may have put spaces or
		 * a carriage return there, too) */
		while (*q == '\n' || *q == '\r' || *q == ' ' || strncmp(q, MATH_LINE, MARK_LEN) == 0)
			q += (*q == '\n' || *q == '\r' || *q == ' ') ? 1 : MARK_LEN;

		if (num_end == start + MARK_LEN || index >= maths->len ||
			strncmp(q, MATH_END, MARK_LEN) != 0)
		{
			/* Not a placeholder of ours: keep it */
			g_string_append_len(out, start, MARK_LEN);
			p = start + MARK_LEN;
			continue;
		}

		{
			gchar *escaped = g_markup_escape_text(g_ptr_array_index(maths, index), -1);
			g_string_append(out, escaped);
			g_free(escaped);
		}
		p = q + MARK_LEN;
	}
	g_string_append(out, p);
	g_free(html);
	return g_string_free(out, FALSE);
}
