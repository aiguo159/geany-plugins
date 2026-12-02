/*
 * table_processor.c - GitHub-flavored Markdown table processing for Geany
 *
 * Tables are converted to HTML before the Markdown text is handed to the
 * Markdown parser, which passes HTML blocks through unchanged.
 *
 * The conversion keeps the line structure of the text: every source line
 * of a table becomes exactly one line of HTML, and all other lines are
 * copied verbatim.  Line numbers therefore stay valid for scroll sync, and
 * the table elements can carry their own source lines (data-line).
 *
 * Copyright 2024 The Geany contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "table_processor.h"
#include "footnote_processor.h"
#include <string.h>
#include <stdlib.h>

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

/**
 * Process inline markdown formatting within a table cell.  Footnote
 * references were already converted at document level.
 */
static gchar* process_cell_markdown(const gchar *cell_text)
{
	static const gchar *const rules[][2] = {
		{ "\\*\\*([^*]+)\\*\\*", "<strong>\\1</strong>" },
		{ "__([^_]+)__", "<strong>\\1</strong>" },
		{ "(?<!\\*)\\*([^*]+)\\*(?!\\*)", "<em>\\1</em>" },
		{ "~~([^~]+)~~", "<del>\\1</del>" },
		/* Manual line breaks */
		{ "<br>", "<br/>" }
	};
	GPtrArray *spans;
	gchar *text, *result;
	guint i;

	if (!cell_text || !*cell_text)
		return g_strdup("");

	/* Code and links first: no formatting in code and in URLs */
	spans = g_ptr_array_new_with_free_func(g_free);
	text = markdown_protect_code_spans(cell_text, spans);
	result = markdown_protect_links(text, spans);
	g_free(text);

	for (i = 0; i < G_N_ELEMENTS(rules); i++)
		result = replace_all_matches(result, rules[i][0], rules[i][1]);

	result = markdown_restore_protected(result, spans);
	g_ptr_array_unref(spans);
	return result;
}

typedef enum
{
	TABLE_ALIGN_NONE,
	TABLE_ALIGN_LEFT,
	TABLE_ALIGN_CENTER,
	TABLE_ALIGN_RIGHT
} TableAlign;

/* A line of the text, without its line terminator */
typedef struct
{
	const gchar *text;
	gsize len;
	const gchar *eol;	/* "\n", "\r\n", "\r" or "" */
	gsize eol_len;
} TextLine;

static GArray *split_lines(const gchar *text)
{
	GArray *lines = g_array_new(FALSE, FALSE, sizeof(TextLine));
	const gchar *p = text;

	while (*p)
	{
		TextLine line;
		const gchar *q = p;

		while (*q && *q != '\n' && *q != '\r')
			q++;
		line.text = p;
		line.len = q - p;
		line.eol = q;
		if (q[0] == '\r' && q[1] == '\n')
			line.eol_len = 2;
		else if (q[0] == '\n' || q[0] == '\r')
			line.eol_len = 1;
		else
			line.eol_len = 0;
		g_array_append_val(lines, line);
		p = q + line.eol_len;
	}
	return lines;
}

static gint line_indent(const TextLine *line)
{
	gint indent = 0;
	gsize i;

	for (i = 0; i < line->len; i++)
	{
		if (line->text[i] == ' ')
			indent++;
		else if (line->text[i] == '\t')
			indent += 4 - indent % 4;
		else
			break;
	}
	return indent;
}

static gboolean line_is_blank(const TextLine *line)
{
	gsize i;

	for (i = 0; i < line->len; i++)
		if (!g_ascii_isspace(line->text[i]))
			return FALSE;
	return TRUE;
}

/* Whether the line opens or closes a ``` code fence (the Markdown parser
 * only knows backtick fences). */
static gboolean line_is_fence(const TextLine *line)
{
	gint indent = line_indent(line);
	gsize i;

	if (indent > 3)
		return FALSE;
	for (i = 0; i < line->len && (line->text[i] == ' ' || line->text[i] == '\t'); i++);
	return line->len - i >= 3 && strncmp(line->text + i, "```", 3) == 0;
}

/* Split a table row into trimmed cells.  Leading and trailing pipes are
 * optional and "\|" is a literal pipe.  Returns NULL if the line contains no
 * unescaped pipe at all, i.e. it cannot be a table row. */
static GPtrArray *split_row(const TextLine *line)
{
	const gchar *p = line->text;
	const gchar *end = line->text + line->len;
	gboolean has_pipe = FALSE;
	GPtrArray *cells;
	GString *cell;

	while (p < end && g_ascii_isspace(*p))
		p++;
	while (end > p && g_ascii_isspace(end[-1]))
		end--;
	if (p < end && *p == '|')
	{
		p++;
		has_pipe = TRUE;
	}
	if (end > p && end[-1] == '|' && !(end - 1 > p && end[-2] == '\\'))
	{
		end--;
		has_pipe = TRUE;
	}

	cells = g_ptr_array_new_with_free_func(g_free);
	cell = g_string_new(NULL);
	for (; p < end; p++)
	{
		if (*p == '\\' && p + 1 < end && p[1] == '|')
		{
			g_string_append_c(cell, '|');
			p++;
		}
		else if (*p == '|')
		{
			has_pipe = TRUE;
			g_ptr_array_add(cells, g_strstrip(g_string_free(cell, FALSE)));
			cell = g_string_new(NULL);
		}
		else
			g_string_append_c(cell, *p);
	}
	g_ptr_array_add(cells, g_strstrip(g_string_free(cell, FALSE)));

	if (!has_pipe)
	{
		g_ptr_array_unref(cells);
		return NULL;
	}
	return cells;
}

/* Parse a delimiter row such as "| :--- | :---: | ---: |".  Returns the
 * column alignments, or NULL if the line is not a delimiter row. */
static GArray *parse_delimiter_row(const TextLine *line)
{
	GPtrArray *cells;
	GArray *aligns;
	guint i;

	if (line_indent(line) > 3)
		return NULL;
	cells = split_row(line);
	if (cells == NULL)
		return NULL;

	aligns = g_array_new(FALSE, FALSE, sizeof(TableAlign));
	for (i = 0; i < cells->len; i++)
	{
		const gchar *c = g_ptr_array_index(cells, i);
		gsize n = strlen(c);
		gboolean left = n > 0 && c[0] == ':';
		gboolean right = n > 1 && c[n - 1] == ':';
		const gchar *d = c + (left ? 1 : 0);
		const gchar *dend = c + n - (right ? 1 : 0);
		TableAlign align;

		if (d >= dend)
			break;
		while (d < dend && *d == '-')
			d++;
		if (d != dend)
			break;
		align = left && right ? TABLE_ALIGN_CENTER :
			left ? TABLE_ALIGN_LEFT : right ? TABLE_ALIGN_RIGHT : TABLE_ALIGN_NONE;
		g_array_append_val(aligns, align);
	}

	if (i < cells->len)
	{
		g_array_unref(aligns);
		aligns = NULL;
	}
	g_ptr_array_unref(cells);
	return aligns;
}

/* Whether lines[i] starts a table, i.e. is a header row followed by a
 * delimiter row with the same number of columns. */
static GArray *table_starts_at(GArray *lines, guint i)
{
	TextLine *line = &g_array_index(lines, TextLine, i);
	GPtrArray *header;
	GArray *aligns;

	if (i + 1 >= lines->len || line_indent(line) > 3 || line_is_blank(line))
		return NULL;
	aligns = parse_delimiter_row(&g_array_index(lines, TextLine, i + 1));
	if (aligns == NULL)
		return NULL;
	header = split_row(line);
	if (header == NULL || header->len != aligns->len)
	{
		if (header)
			g_ptr_array_unref(header);
		g_array_unref(aligns);
		return NULL;
	}
	g_ptr_array_unref(header);
	return aligns;
}

static void append_row(GString *out, const TextLine *line, GArray *aligns,
	gboolean header, gint line_number)
{
	static const gchar *align_names[] = { NULL, "left", "center", "right" };
	const gchar *tag = header ? "th" : "td";
	GPtrArray *cells = split_row(line);
	guint i;

	g_string_append(out, "<tr");
	if (line_number > 0)
		g_string_append_printf(out, " data-line=\"%d\"", line_number);
	g_string_append_c(out, '>');

	/* As in GFM, the header defines the number of columns: excess cells are
	 * ignored and missing cells are left empty. */
	for (i = 0; i < aligns->len; i++)
	{
		TableAlign align = g_array_index(aligns, TableAlign, i);
		const gchar *raw = (cells && i < cells->len) ? g_ptr_array_index(cells, i) : "";
		gchar *content = process_cell_markdown(raw);

		g_string_append_printf(out, "<%s", tag);
		if (align != TABLE_ALIGN_NONE)
			g_string_append_printf(out, " style=\"text-align: %s\"", align_names[align]);
		g_string_append_printf(out, ">%s</%s>", content, tag);
		g_free(content);
	}
	g_string_append(out, "</tr>");

	if (cells)
		g_ptr_array_unref(cells);
}

/* Convert lines [first, last] (a header row, a delimiter row and body rows)
 * into HTML, producing exactly one line of output per line of input. */
static void append_table(GString *out, GArray *lines, guint first, guint last,
	GArray *aligns, gboolean with_source_lines)
{
	guint i;

	for (i = first; i <= last; i++)
	{
		TextLine *line = &g_array_index(lines, TextLine, i);
		gint line_number = with_source_lines ? (gint) i + 1 : 0;

		if (i == first)
		{
			g_string_append(out, "<table class=\"markdown-table\"");
			if (line_number > 0)
				g_string_append_printf(out, " data-line=\"%d\"", line_number);
			g_string_append(out, "><thead>");
			append_row(out, line, aligns, TRUE, line_number);
			g_string_append(out, "</thead>");
		}
		else if (i == first + 1)
			g_string_append(out, "<tbody>");
		else
			append_row(out, line, aligns, FALSE, line_number);

		if (i == last)
			g_string_append(out, "</tbody></table>");
		g_string_append_len(out, line->eol, line->eol_len);
	}
}

/**
 * Check if markdown text contains table syntax
 */
gboolean markdown_contains_tables(const gchar *markdown_text)
{
	GArray *lines;
	gboolean found = FALSE;
	guint i;

	if (!markdown_text || !strchr(markdown_text, '|'))
		return FALSE;

	lines = split_lines(markdown_text);
	for (i = 0; i + 1 < lines->len && !found; i++)
	{
		GArray *aligns = table_starts_at(lines, i);
		if (aligns)
		{
			found = TRUE;
			g_array_unref(aligns);
		}
	}
	g_array_unref(lines);
	return found;
}

/**
 * Replace the tables of a Markdown text by HTML, keeping all line numbers.
 */
static gchar *convert_tables(const gchar *text, gboolean with_source_lines)
{
	GArray *lines = split_lines(text);
	GString *out = g_string_sized_new(strlen(text) + 256);
	gboolean in_fence = FALSE;
	guint i = 0;

	while (i < lines->len)
	{
		TextLine *line = &g_array_index(lines, TextLine, i);
		GArray *aligns;

		if (line_is_fence(line))
			in_fence = !in_fence;
		else if (!in_fence && (aligns = table_starts_at(lines, i)) != NULL)
		{
			guint last = i + 1;
			GPtrArray *row;

			/* Body rows: up to a blank line or a line without any pipe */
			while (last + 1 < lines->len)
			{
				TextLine *next = &g_array_index(lines, TextLine, last + 1);
				if (line_is_blank(next) || line_is_fence(next) || (row = split_row(next)) == NULL)
					break;
				g_ptr_array_unref(row);
				last++;
			}
			append_table(out, lines, i, last, aligns, with_source_lines);
			g_array_unref(aligns);
			i = last + 1;
			continue;
		}

		g_string_append_len(out, line->text, line->len);
		g_string_append_len(out, line->eol, line->eol_len);
		i++;
	}

	g_array_unref(lines);
	return g_string_free(out, FALSE);
}

/**
 * Enhanced markdown to HTML conversion with table and footnote support
 * This processes footnotes first, then tables
 */
gchar* markdown_to_html_with_tables(const gchar *markdown_text, gint extensions)
{
	(void) extensions;
	return markdown_preprocess(markdown_text, FALSE);
}

gchar *markdown_preprocess(const gchar *markdown_text, gboolean with_source_lines)
{
	gchar *footnote_processed;
	gchar *result;

	if (!markdown_text)
		return g_strdup("");

	/* Step 1: Process footnotes first (document-wide) */
	footnote_processed = footnote_processor_process_document(markdown_text);

	/* Step 2: Replace tables by HTML */
	if (!markdown_contains_tables(footnote_processed))
		return footnote_processed;

	result = convert_tables(footnote_processed, with_source_lines);
	g_free(footnote_processed);
	return result;
}
