/*
 * test_source_lines.c - Source line tracking used by scroll sync
 *
 * Checks that the HTML generated for the preview tags block elements with
 * the right source lines (data-line / data-line-end), and that the footnote
 * and table pre-processing keeps the line numbers of the text.
 *
 * Build: make      (needs the peg-markdown library of a plugin build, see Makefile)
 */

#include <stdio.h>
#include <string.h>
#include <glib.h>
#include "markdown_lib.h"
#include "table_processor.h"
#include "footnote_processor.h"

static int passed = 0, failed = 0;

static void check(const char *label, gboolean ok, const char *detail)
{
	if (ok) {
		passed++;
	} else {
		failed++;
		printf("FAIL: %s\n%s\n", label, detail ? detail : "");
	}
}

static gint count_lines(const gchar *text)
{
	gint n = 1;
	for (; *text; text++)
		if (*text == '\n')
			n++;
	return n;
}

static gchar *render(const gchar *markdown)
{
	gchar *pre = markdown_preprocess(markdown, TRUE);
	gchar *html = markdown_to_string(pre, EXT_SOURCE_LINES, HTML_FORMAT);
	g_free(pre);
	return html;
}

/* Check that 'html' contains each of the NULL-terminated 'expected' strings,
 * in this order */
static void expect_in_order(const char *label, const gchar *html, const gchar **expected)
{
	const gchar *p = html;
	for (; *expected; expected++) {
		const gchar *found = strstr(p, *expected);
		gchar *what = g_strdup_printf("  missing (in order): %s\n--- html ---\n%s", *expected, html);
		gchar *name = g_strdup_printf("%s: %s", label, *expected);
		check(name, found != NULL, what);
		g_free(what);
		g_free(name);
		if (found)
			p = found + strlen(*expected);
	}
}

static void test_blocks(void)
{
	const gchar *md =
		"# Title\n"			/* 1 */
		"\n"
		"Intro paragraph line one\n"	/* 3 */
		"continues here.\n"		/* 4 */
		"\n"
		"- alpha\n"			/* 6 */
		"- beta\n"			/* 7 */
		"    - nested\n"		/* 8 */
		"\n"
		"> quote one\n"			/* 10 */
		"> quote two\n"			/* 11 */
		">\n"
		"> quote para two\n"		/* 13 */
		"\n"
		"    indented code\n"		/* 15 */
		"    more code\n"		/* 16 */
		"\n"
		"```\n"				/* 18 */
		"fenced\n"
		"```\n"				/* 20 */
		"Setext\n"			/* 21 */
		"------\n"			/* 22 */
		"\n"
		"***\n"				/* 24 */
		"\n"
		"<div class=\"x\">\n"		/* 26 */
		"raw\n"
		"</div>\n"			/* 28 */
		"\n"
		"Text before list:\n"		/* 30 */
		"1. one\n"			/* 31 */
		"2. two\n";			/* 32 */
	const gchar *expected[] = {
		"<h1 data-line=\"1\">Title</h1>",
		"<p data-line=\"3\" data-line-end=\"4\">Intro",
		"<ul data-line=\"6\" data-line-end=\"8\">",
		"<li data-line=\"6\">alpha</li>",
		"<li data-line=\"7\" data-line-end=\"8\">beta",
		"<ul data-line=\"8\">",
		"<li data-line=\"8\">nested</li>",
		"<blockquote data-line=\"10\" data-line-end=\"13\">",
		"<p data-line=\"10\" data-line-end=\"11\">quote one",
		"<p data-line=\"13\">quote para two</p>",
		"<pre data-line=\"15\" data-line-end=\"16\"><code>indented code",
		"<pre data-line=\"18\" data-line-end=\"20\"><code>fenced",
		"<h2 data-line=\"21\" data-line-end=\"22\">Setext</h2>",
		"<hr data-line=\"24\" />",
		"<div data-line=\"26\" data-line-end=\"28\" class=\"x\">",
		/* a paragraph directly followed by a list is still a paragraph */
		"<p data-line=\"30\">Text before list:</p>",
		"<ol data-line=\"31\" data-line-end=\"32\">",
		"<li data-line=\"31\">one</li>",
		"<li data-line=\"32\">two</li>",
		NULL
	};
	gchar *html = render(md);

	expect_in_order("blocks", html, expected);
	g_free(html);

	/* No attributes without EXT_SOURCE_LINES (export without markers) */
	html = markdown_to_string((gchar *) md, 0, HTML_FORMAT);
	check("no data-line without EXT_SOURCE_LINES", strstr(html, "data-line") == NULL, html);
	g_free(html);
}

static void test_line_endings(void)
{
	const gchar *expected[] = {
		"<p data-line=\"1\">one</p>",
		"<p data-line=\"3\" data-line-end=\"4\">two",
		"<h2 data-line=\"6\">three</h2>",
		NULL
	};
	gchar *html;

	html = render("one\r\n\r\ntwo\r\nlines\r\n\r\n## three\r\n");
	expect_in_order("CRLF", html, expected);
	g_free(html);

	/* A tab indents by 4 columns: "\ttwo" starts a code block */
	html = render("one\n\n\ttwo\nlines\n\n## three\n");
	check("tab indented code block", strstr(html, "<pre data-line=\"3\"") != NULL, html);
	g_free(html);
}

static void test_tables(void)
{
	const gchar *md =
		"Some text\n"			/* 1 */
		"\n"
		"Table intro\n"			/* 3 */
		"| a | b |\n"			/* 4 */
		"|:--|--:|\n"			/* 5 */
		"| 1 | 2 |\n"			/* 6 */
		"| 3 \\| x |\n"			/* 7 */
		"after\n"			/* 8 */
		"\n"
		"\n"
		"\n"
		"End\n"				/* 12 */
		"```\n"				/* 13 */
		"| not | table |\n"
		"|-----|-------|\n"
		"```\n";
	const gchar *expected[] = {
		"<p data-line=\"1\">Some text</p>",
		"<p data-line=\"3\">Table intro</p>",
		"<table class=\"markdown-table\" data-line=\"4\">",
		"<tr data-line=\"4\"><th style=\"text-align: left\">a</th><th style=\"text-align: right\">b</th></tr>",
		"<tr data-line=\"6\">",
		"<tr data-line=\"7\"><td style=\"text-align: left\">3 | x</td><td style=\"text-align: right\"></td></tr>",
		"</tbody></table>",
		"<p data-line=\"8\">after</p>",
		"<p data-line=\"12\">End</p>",
		"<pre data-line=\"13\"",
		"| not | table |",
		NULL
	};
	gchar *pre = markdown_preprocess(md, TRUE);
	gchar *html;

	check("tables keep the line count", count_lines(pre) == count_lines(md), pre);
	check("blank lines are kept", strstr(pre, "after\n\n\n\nEnd") != NULL, pre);
	g_free(pre);

	html = render(md);
	expect_in_order("tables", html, expected);
	g_free(html);

	check("no table", !markdown_contains_tables("a | b\n---\n"), NULL);
	check("table", markdown_contains_tables("a | b\n--- | ---\n"), NULL);
}

static void test_footnotes(void)
{
	const gchar *md =
		"Text with note[^1].\n"		/* 1 */
		"\n"
		"[^1]: The note,\n"		/* 3 */
		"over two lines.\n"		/* 4 */
		"\n"
		"More text.\n"			/* 6 */
		"\n"
		"`[^1]` in code\n"		/* 8 */
		"\n"
		"```\n"				/* 10 */
		"[^2]: not a definition\n"
		"```\n"
		"Mid-line [^x]: not a definition either\n";	/* 13 */
	const gchar *expected[] = {
		"<p data-line=\"1\">Text with note<sup><a href=\"#fn:1\"",
		"<p data-line=\"6\">More text.</p>",
		"<p data-line=\"8\"><code>[^1]</code> in code</p>",
		"<pre data-line=\"10\" data-line-end=\"12\"><code>[^2]: not a definition",
		"<p data-line=\"13\">Mid-line",
		"<li id=\"fn:1\">The note,",
		NULL
	};
	gchar *pre = footnote_processor_process_document(md);
	gchar *body_end = strstr(pre, "<div class=\"footnotes\">");
	gchar *html;

	check("footnote section present", body_end != NULL, pre);
	if (body_end) {
		/* The section is appended after a blank line */
		gsize body_len = body_end - pre - 2;
		gchar *body = g_strndup(pre, body_len);

		check("blank line before the footnote section", strncmp(pre + body_len, "\n\n", 2) == 0, pre);
		check("footnotes keep the line numbers", count_lines(body) == count_lines(md), pre);
		g_free(body);
	}
	g_free(pre);

	html = render(md);
	expect_in_order("footnotes", html, expected);
	g_free(html);
}

int main(void)
{
	test_blocks();
	test_line_endings();
	test_tables();
	test_footnotes();

	printf("%d passed, %d failed\n", passed, failed);
	return failed > 0 ? 1 : 0;
}
