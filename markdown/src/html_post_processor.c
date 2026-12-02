/*
 * html_post_processor.c - HTML post-processing (heading anchor IDs)
 *
 * Copyright 2024 The Geany contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "html_post_processor.h"
#include <string.h>

/**
 * Process {#anchor-id} syntax in headings (Pandoc/PHP Markdown Extra style).
 *
 * Converts e.g. <h2>My Heading {#my-id}</h2>
 *           to  <h2 id="my-id">My Heading</h2>
 *
 * The {#id} must be the last non-whitespace content in the heading.
 * Call this before html_add_heading_anchor_ids() so that headings with
 * user-defined IDs keep them.
 */
gchar* html_process_anchor_ids(const gchar *html_content)
{
	if (!html_content)
		return g_strdup("");

	GString *result = g_string_new(NULL);
	const gchar *p = html_content;

	while (*p) {
		/* Detect heading opening tag: <h1...<h6, with or without attributes */
		if (p[0] == '<' && p[1] == 'h' &&
			p[2] >= '1' && p[2] <= '6' &&
			(p[3] == '>' || p[3] == ' ')) {

			const gchar *open_end = strchr(p + 3, '>');
			if (!open_end) {
				/* Malformed tag, copy the rest verbatim */
				g_string_append(result, p);
				break;
			}

			/* Skip headings that already carry an id= attribute */
			if (g_strstr_len(p, open_end - p, " id=") != NULL) {
				g_string_append_len(result, p, open_end - p + 1);
				p = open_end + 1;
				continue;
			}

			/* Build the expected closing tag for this heading level */
			char close_tag[8];
			g_snprintf(close_tag, sizeof(close_tag), "</h%c>", p[2]);

			/* Find the FIRST matching closing tag — headings never nest,
			 * so this is always the correct one for the current heading. */
			const gchar *content_start = open_end + 1;
			const gchar *close = strstr(content_start, close_tag);

			if (!close) {
				/* No close tag found, emit the opening tag and move on */
				g_string_append_len(result, p, open_end - p + 1);
				p = open_end + 1;
				continue;
			}

			/* Scan the content backwards for a trailing {#id} pattern */
			const gchar *scan = close - 1;
			while (scan >= content_start && g_ascii_isspace(*scan))
				scan--;

			gchar *anchor_id = NULL;
			gsize stripped_len = close - content_start;

			if (scan >= content_start && *scan == '}') {
				const gchar *rbrace = scan;
				scan--;
				while (scan >= content_start && *scan != '{')
					scan--;
				/* Require '{' immediately followed by '#' */
				if (scan >= content_start && scan[1] == '#') {
					gsize id_len = rbrace - scan - 2; /* chars between {# and } */
					if (id_len > 0) {
						anchor_id = g_strndup(scan + 2, id_len);
						/* Trim the {#id} and any preceding whitespace from content */
						stripped_len = scan - content_start;
						while (stripped_len > 0 &&
							   g_ascii_isspace(content_start[stripped_len - 1]))
							stripped_len--;
					}
				}
			}

			if (anchor_id) {
				/* Emit <hN id="anchor_id"> (insert before the closing '>') */
				g_string_append_len(result, p, open_end - p); /* "<hN" */
				g_string_append_printf(result, " id=\"%s\">", anchor_id);
				g_string_append_len(result, content_start, stripped_len);
				g_string_append(result, close_tag);
				g_free(anchor_id);
				p = close + strlen(close_tag);
			} else {
				/* No {#id} found — emit the opening tag and let the main loop
				 * continue from content_start so the content is processed normally */
				g_string_append_len(result, p, open_end - p + 1);
				p = open_end + 1;
			}
			continue;
		}

		g_string_append_c(result, *p++);
	}

	return g_string_free(result, FALSE);
}

/* --- helpers for html_add_heading_anchor_ids -------------------------------- */

/**
 * Skip a leading section number in heading text.
 * Handles patterns like "3. ", "2.1. ", "2.1 ", "3) ".
 * Returns a pointer past the number+separator, or the original pointer if no
 * section number is found.
 */
static const gchar *skip_section_number(const gchar *text)
{
	const gchar *p = text;

	if (!p || !g_ascii_isdigit(*p))
		return text;

	/* Consume the first group of digits */
	while (g_ascii_isdigit(*p)) p++;

	/* Consume any further ".digits" sub-groups (e.g. ".1" in "2.1") */
	while (*p == '.' && g_ascii_isdigit(p[1])) {
		p++;
		while (g_ascii_isdigit(*p)) p++;
	}

	/* Consume an optional trailing '.' or ')' */
	if (*p == '.' || *p == ')') p++;

	/* There must be at least one space after the number */
	if (!g_ascii_isspace(*p))
		return text;

	while (g_ascii_isspace(*p)) p++;
	return p;
}

/**
 * Build a slug from the HTML content of a heading:
 *   1. Strip HTML tags
 *   2. Skip any leading section number ("3. ", "2.1 ", …)
 *   3. Lowercase, map non-alphanumeric runs to '-', trim trailing '-'
 *   4. Prepend "h-"; use "h-empty" when nothing remains
 */
static gchar *make_heading_slug(const gchar *html_content)
{
	/* Step 1 — strip HTML tags, collapse entities to a single space */
	GString *text = g_string_new(NULL);
	const gchar *p = html_content;
	while (*p) {
		if (*p == '<') {
			const gchar *end = strchr(p + 1, '>');
			p = end ? end + 1 : p + 1;
		} else if (*p == '&') {
			const gchar *semi = strchr(p + 1, ';');
			if (semi && (semi - p) < 10) {
				g_string_append_c(text, ' ');
				p = semi + 1;
			} else {
				g_string_append_c(text, *p++);
			}
		} else {
			g_string_append_c(text, *p++);
		}
	}

	/* Step 2 — skip leading section number */
	const gchar *slug_start = skip_section_number(text->str);

	/* Step 3 — build slug */
	gchar *lower = g_ascii_strdown(slug_start, -1);
	GString *slug = g_string_new(NULL);
	for (const gchar *c = lower; *c; c++) {
		if (g_ascii_isalnum(*c)) {
			g_string_append_c(slug, *c);
		} else if (slug->len > 0 && slug->str[slug->len - 1] != '-') {
			g_string_append_c(slug, '-');
		}
	}
	g_free(lower);
	g_string_free(text, TRUE);

	/* Trim trailing '-' */
	while (slug->len > 0 && slug->str[slug->len - 1] == '-')
		g_string_truncate(slug, slug->len - 1);

	/* Step 4 — prepend "h-", use "h-empty" when slug is empty */
	if (slug->len == 0)
		g_string_append(slug, "h-empty");
	else
		g_string_prepend(slug, "h-");

	return g_string_free(slug, FALSE);
}

/**
 * Auto-generate semantic anchor IDs for all headings that do not already
 * carry an id= attribute.
 *
 * ID format:
 *   "## Heading One"      -> id="h-heading-one"
 *   "## 3. User Guide"    -> id="h-user-guide"   (section number stripped)
 *   second "## Heading One" -> id="h-heading-one_2"
 *   third               -> id="h-heading-one_3"  …and so on
 *   heading with no text -> id="h-empty" / "h-empty_2" …
 *
 * Call after html_process_anchor_ids() (so {#id} headings are already
 * tagged and skipped here).
 */
gchar* html_add_heading_anchor_ids(const gchar *html_content)
{
	if (!html_content)
		return g_strdup("");

	GHashTable *seen = g_hash_table_new_full(g_str_hash, g_str_equal,
											  g_free, NULL);
	GString *result = g_string_new(NULL);
	const gchar *p = html_content;

	while (*p) {
		/* Detect heading opening tag */
		if (p[0] == '<' && p[1] == 'h' &&
			p[2] >= '1' && p[2] <= '6' &&
			(p[3] == '>' || p[3] == ' ')) {

			const gchar *open_end = strchr(p + 3, '>');
			if (!open_end) {
				g_string_append(result, p);
				break;
			}

			/* Skip headings that already have id= (set by {#id} processing) */
			if (g_strstr_len(p, open_end - p, " id=") != NULL) {
				g_string_append_len(result, p, open_end - p + 1);
				p = open_end + 1;
				continue;
			}

			char close_tag[8];
			g_snprintf(close_tag, sizeof(close_tag), "</h%c>", p[2]);
			const gchar *content_start = open_end + 1;
			const gchar *close = strstr(content_start, close_tag);

			if (!close) {
				g_string_append_len(result, p, open_end - p + 1);
				p = open_end + 1;
				continue;
			}

			/* Generate the base slug from the heading's HTML content */
			gchar *content = g_strndup(content_start, close - content_start);
			gchar *base_id  = make_heading_slug(content);
			g_free(content);

			/* Resolve duplicates: first occurrence has no suffix,
			 * subsequent ones get _2, _3, … */
			gpointer val   = g_hash_table_lookup(seen, base_id);
			gint    count  = val ? GPOINTER_TO_INT(val) : 0;
			count++;
			g_hash_table_insert(seen, g_strdup(base_id), GINT_TO_POINTER(count));

			gchar *final_id = (count == 1)
				? g_strdup(base_id)
				: g_strdup_printf("%s_%d", base_id, count);
			g_free(base_id);

			/* Emit <hN id="final_id">content</hN> */
			g_string_append_len(result, p, open_end - p); /* "<hN" */
			g_string_append_printf(result, " id=\"%s\">", final_id);
			g_string_append_len(result, content_start, close - content_start);
			g_string_append(result, close_tag);
			g_free(final_id);
			p = close + strlen(close_tag);
			continue;
		}

		g_string_append_c(result, *p++);
	}

	g_hash_table_destroy(seen);
	return g_string_free(result, FALSE);
}
