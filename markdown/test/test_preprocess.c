/*
 * test_preprocess.c - Tables and footnotes (markdown_preprocess())
 *
 * Tables and footnotes are converted to HTML before the Markdown parser
 * runs; these tests check the conversion and the result after parsing.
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

/* Check that 'text' contains each of the NULL-terminated 'expected' strings,
 * in this order */
static void expect_in_order(const char *label, const gchar *text, const gchar **expected)
{
	const gchar *p = text;

	for (; *expected; expected++) {
		const gchar *found = strstr(p, *expected);
		gchar *name = g_strdup_printf("%s: %s", label, *expected);
		gchar *detail = g_strdup_printf("--- text ---\n%s", text);

		check(name, found != NULL, detail);
		g_free(name);
		g_free(detail);
		if (found)
			p = found + strlen(*expected);
	}
}

static gint count(const gchar *text, const gchar *what)
{
	gint n = 0;

	while ((text = strstr(text, what)) != NULL) {
		n++;
		text += strlen(what);
	}
	return n;
}

static void test_table_detection(void)
{
	check("table", markdown_contains_tables("| A | B |\n|---|---|\n| 1 | 2 |"), NULL);
	check("table without outer pipes", markdown_contains_tables("A | B\n--- | ---\n1 | 2\n"), NULL);
	check("table after text", markdown_contains_tables("# Title\n\nText\n\n| A |\n|:-:|\n"), NULL);
	check("plain text", !markdown_contains_tables("Just regular text"), NULL);
	check("heading", !markdown_contains_tables("# Header\n\nParagraph"), NULL);
	check("no delimiter row", !markdown_contains_tables("| Not a table because no separator"), NULL);
	check("setext heading", !markdown_contains_tables("a | b\n---\n"), NULL);
	check("column count mismatch", !markdown_contains_tables("| a | b |\n|---|\n"), NULL);
	check("NULL", !markdown_contains_tables(NULL), NULL);
}

static void test_table_cells(void)
{
	const gchar *md =
		"| Feature | Status | Notes |\n"
		"|---------|--------:|:-----:|\n"
		"| **Bold** | *it* | `code` |\n"
		"| [Link](http://e.com) | ~~s~~ | $x^2 + y^2$ |\n"
		"| $$\\frac{\\partial f}{\\partial x}$$ | **B** with $\\alpha + \\beta$ |\n";
	const gchar *expected[] = {
		"<table class=\"markdown-table\"><thead><tr><th>Feature</th>"
			"<th style=\"text-align: right\">Status</th>"
			"<th style=\"text-align: center\">Notes</th></tr></thead>",
		"<tbody>",
		"<tr><td><strong>Bold</strong></td>"
			"<td style=\"text-align: right\"><em>it</em></td>"
			"<td style=\"text-align: center\"><code>code</code></td></tr>",
		"<tr><td><a href=\"http://e.com\">Link</a></td>"
			"<td style=\"text-align: right\"><del>s</del></td>"
			"<td style=\"text-align: center\">$x^2 + y^2$</td></tr>",
		/* math is left for MathJax; a missing cell is added */
		"<tr><td>$$\\frac{\\partial f}{\\partial x}$$</td>"
			"<td style=\"text-align: right\"><strong>B</strong> with $\\alpha + \\beta$</td>"
			"<td style=\"text-align: center\"></td></tr></tbody></table>",
		NULL
	};
	gchar *pre = markdown_preprocess(md, FALSE);
	gchar *html;

	expect_in_order("table cells", pre, expected);
	check("no data-line without source lines", strstr(pre, "data-line") == NULL, pre);

	/* The table passes the parser unchanged */
	html = markdown_to_string(pre, 0, HTML_FORMAT);
	expect_in_order("table after parsing", html, expected);
	g_free(html);
	g_free(pre);

	/* markdown_to_html_with_tables() is the same without source lines */
	pre = markdown_to_html_with_tables(md, 0);
	expect_in_order("markdown_to_html_with_tables", pre, expected);
	g_free(pre);
}

static void test_footnote_numbering(void)
{
	/* Numbers follow the first reference, not the definitions; a repeated
	 * reference keeps its number */
	const gchar *md =
		"First[^alpha] and second[^beta] and first again[^alpha].\n"
		"\n"
		"[^beta]: Beta footnote\n"
		"[^alpha]: Alpha **bold** `c` [l](http://x)\n";
	const gchar *expected[] = {
		"First<sup><a href=\"#fn:1\" id=\"fnref:1\">1</a></sup>",
		"second<sup><a href=\"#fn:2\" id=\"fnref:2\">2</a></sup>",
		"again<sup><a href=\"#fn:1\"",
		"<div class=\"footnotes\">",
		/* inline formatting in footnotes */
		"<li id=\"fn:1\">Alpha <strong>bold</strong> <code>c</code> <a href=\"http://x\">l</a> "
			"<a href=\"#fnref:1\" class=\"footnote-backref\">",
		"<li id=\"fn:2\">Beta footnote ",
		"</ol>\n</div>",
		NULL
	};
	gchar *pre = markdown_preprocess(md, FALSE);
	gchar *html = markdown_to_string(pre, 0, HTML_FORMAT);

	expect_in_order("footnote numbering", html, expected);
	check("definitions removed from the text", strstr(pre, "[^beta]:") == NULL, pre);
	check("one footnote section", count(html, "class=\"footnotes\"") == 1, html);
	g_free(html);
	g_free(pre);
}

static void test_footnotes_in_tables(void)
{
	/* References are numbered in reading order, inside and outside tables */
	const gchar *md =
		"Text with footnote[^outside].\n"
		"\n"
		"| Header 1 | Header 2 |\n"
		"|----------|----------|\n"
		"| Cell[^inside] | Regular |\n"
		"\n"
		"More text[^last].\n"
		"\n"
		"[^last]: Last footnote\n"
		"[^inside]: Inside footnote\n"
		"[^outside]: Outside footnote\n";
	const gchar *expected[] = {
		"footnote<sup><a href=\"#fn:1\"",
		"<td>Cell<sup><a href=\"#fn:2\" id=\"fnref:2\">2</a></sup></td>",
		"text<sup><a href=\"#fn:3\"",
		"<li id=\"fn:1\">Outside footnote",
		"<li id=\"fn:2\">Inside footnote",
		"<li id=\"fn:3\">Last footnote",
		NULL
	};
	gchar *pre = markdown_preprocess(md, FALSE);
	gchar *html = markdown_to_string(pre, 0, HTML_FORMAT);

	expect_in_order("footnotes in tables", html, expected);
	g_free(html);
	g_free(pre);
}

static void test_footnote_references(void)
{
	/* Reference-style links in footnotes, multi-line footnotes */
	const gchar *md =
		"Note[^1] here[^2].\n"
		"\n"
		"[^1]: Check [documentation][docs] and [x][missing].\n"
		"[^2]: Second\n"
		"line two.\n"
		"\n"
		"[docs]: https://example.com\n";
	const gchar *expected[] = {
		"<li id=\"fn:1\">Check <a href=\"https://example.com\">documentation</a> and [x][missing].",
		"<li id=\"fn:2\">Second\nline two. ",
		NULL
	};
	gchar *pre = markdown_preprocess(md, FALSE);
	gchar *html = markdown_to_string(pre, 0, HTML_FORMAT);

	expect_in_order("footnote references", html, expected);
	check("reference definition not printed", strstr(html, "[docs]") == NULL, html);
	g_free(html);
	g_free(pre);

	/* A reference without a definition gets no footnote section */
	pre = markdown_preprocess("Text[^nodef].\n", FALSE);
	check("no section without definitions", strstr(pre, "footnotes") == NULL, pre);
	g_free(pre);

	check("contains footnotes", footnote_processor_contains_footnotes("a[^1]"), NULL);
	check("contains no footnotes", !footnote_processor_contains_footnotes("a [b] c"), NULL);
}

/* Convert like the preview does (without source lines) */
static gchar *to_html(const gchar *md)
{
	gchar *pre = markdown_preprocess(md, FALSE);
	gchar *html = markdown_to_string(pre, 0, HTML_FORMAT);

	g_free(pre);
	return html;
}

static void test_inline_formatting(void)
{
	/* Code is escaped and not formatted, URLs are not formatted, images,
	 * autolinks */
	const gchar *md =
		"| A | B | C | D |\n"
		"|---|---|---|---|\n"
		"| `Vec<T>` | `a*b*c` | ![ci](x.svg) | <https://e.com> |\n"
		"| [![CI](b.svg)](https://ci) | [u](http://x/a*b*c \"T\") | <me@e.com> | **`x`** |\n"
		"| ![a `<c>` b](i.png) | | | |\n"
		"\n"
		"X[^1].\n"
		"\n"
		"[^1]: Use `Vec<T>`, `a_b_c` and [l](http://x/a_b_c_d).\n";
	const gchar *expected[] = {
		"<td><code>Vec&lt;T&gt;</code></td><td><code>a*b*c</code></td>"
			"<td><img src=\"x.svg\" alt=\"ci\"/></td>"
			"<td><a href=\"https://e.com\">https://e.com</a></td>",
		"<td><a href=\"https://ci\"><img src=\"b.svg\" alt=\"CI\"/></a></td>"
			"<td><a href=\"http://x/a*b*c\" title=\"T\">u</a></td>"
			"<td><a href=\"mailto:me@e.com\">me@e.com</a></td>"
			"<td><strong><code>x</code></strong></td>",
		/* code in alt text is plain text */
		"<td><img src=\"i.png\" alt=\"a &lt;c&gt; b\"/></td>",
		"<li id=\"fn:1\">Use <code>Vec&lt;T&gt;</code>, <code>a_b_c</code> and "
			"<a href=\"http://x/a_b_c_d\">l</a>. <a href=\"#fnref:1\"",
		NULL
	};
	gchar *html = to_html(md);

	expect_in_order("inline formatting", html, expected);
	g_free(html);
}

static void test_footnote_labels(void)
{
	/* "[^" without a label is not a footnote; it neither reaches to a ']'
	 * on a later line nor swallows the text in between */
	const gchar *md =
		"Typing a note[^\n"
		"Second line with [a link](http://x).\n"
		"\n"
		"## Heading\n"
		"\n"
		"Note[^n].\n"
		"\n"
		"[^n]: real note\n";
	const gchar *expected[] = {
		"Typing a note[^\nSecond line with <a href=\"http://x\">a link</a>.</p>",
		"<h2>Heading</h2>",
		"Note<sup><a href=\"#fn:1\"",
		"<li id=\"fn:1\">real note ",
		NULL
	};
	gchar *pre = markdown_preprocess(md, FALSE);
	gchar *html = markdown_to_string(pre, 0, HTML_FORMAT);

	check("unfinished reference kept", g_str_has_prefix(pre,
		"Typing a note[^\nSecond line with [a link](http://x).\n\n## Heading\n"), pre);
	expect_in_order("footnote labels", html, expected);
	g_free(html);
	g_free(pre);

	md = "A class like [^ negates.\nSee [the docs](x) for more.\n";
	check("[^ with a blank is no footnote", !footnote_processor_contains_footnotes(md), NULL);
	pre = markdown_preprocess(md, FALSE);
	check("[^ with a blank is left alone", strcmp(pre, md) == 0, pre);
	g_free(pre);
}

static void test_footnotes_in_code(void)
{
	/* Indented code blocks, also in list items, are left alone; indented
	 * paragraphs of list items are not code */
	const gchar *md = "Strip:\n\n    s = re.sub(r\"[^a-z]\", \"\", s)\n";
	gchar *pre = markdown_preprocess(md, FALSE);

	check("indented code left alone", strcmp(pre, md) == 0, pre);
	g_free(pre);

	md = "- item\n"
		"\n"
		"        x = \"[^1]\"\n"
		"\n"
		"    more[^1]\n"
		"- fence:\n"
		"    ```\n"
		"    [^1]\n"
		"    ```\n"
		"\n"
		"\t\tt = \"[^1]\"\n"
		"\n"
		"Text[^1].\n"
		"\n"
		"[^1]: Note\n";
	pre = markdown_preprocess(md, FALSE);
	check("code in a list item left alone", strstr(pre, "\n        x = \"[^1]\"\n") != NULL, pre);
	check("paragraph in a list item", strstr(pre, "\n    more<sup><a href=\"#fn:1\"") != NULL, pre);
	check("fence in a list item left alone", strstr(pre, "\n    [^1]\n") != NULL, pre);
	check("tab indented code left alone", strstr(pre, "\n\t\tt = \"[^1]\"\n") != NULL, pre);
	check("reference after the list", strstr(pre, "Text<sup><a href=\"#fn:1\"") != NULL, pre);
	g_free(pre);

	/* Code blocks without a blank line before them (after a heading, a
	 * rule or a fence), after a list and a fence, and in block quotes */
	md = "# Head\n"
		"    a = \"[^1]\"\n"
		"```\n"
		"x\n"
		"```\n"
		"    b = \"[^1]\"\n"
		"- Linux\n"
		"\n"
		"```sh\n"
		"make\n"
		"```\n"
		"\n"
		"    c = \"[^1]\"\n"
		"\n"
		"> quoted\n"
		">\n"
		">     d = \"[^1]\"\n"
		"\n"
		"Text[^1].\n"
		"\n"
		"[^1]: Note\n";
	pre = markdown_preprocess(md, FALSE);
	check("code after a heading left alone", strstr(pre, "\n    a = \"[^1]\"\n") != NULL, pre);
	check("code after a fence left alone", strstr(pre, "\n    b = \"[^1]\"\n") != NULL, pre);
	check("code after a list and a fence left alone", strstr(pre, "\n    c = \"[^1]\"\n") != NULL, pre);
	check("code in a quote left alone", strstr(pre, "\n>     d = \"[^1]\"\n") != NULL, pre);
	check("reference numbered 1", strstr(pre, "Text<sup><a href=\"#fn:1\"") != NULL, pre);
	g_free(pre);

	/* An indented line continuing a paragraph is not code */
	pre = markdown_preprocess("Some text\n    more[^1]\n\n[^1]: Note\n", FALSE);
	check("lazy paragraph line", strstr(pre, "more<sup>") != NULL, pre);
	g_free(pre);

	/* Block quotes end at a blank line without '>' followed by a line
	 * without '>'; they go on over blank lines before a '>' line and with
	 * lazy lines after a '>' line */
	{
		static const struct { const gchar *md, *expected; } cases[] = {
			/* code after a quoted list */
			{ "> - quoted item\n\n    x = a[^1];\n", "\n    x = a[^1];\n" },
			/* paragraph of a quoted list item, after a blank line */
			{ "> - quoted item\n\n>     para[^1]\n", ">     para<sup>" },
			/* lazy line of a quoted list item */
			{ "> - quoted item\n>\n    lazy[^1]\n", "    lazy<sup>" },
			/* code in a quote in a list item */
			{ "- item\n\n    > Quoted:\n    >\n    >     code a[^1]\n", ">     code a[^1]\n" },
			/* a tab after '> ' is expanded first: a paragraph */
			{ "> \tquoted[^1]\n", "quoted<sup>" },
			/* a rule needs a blank line after it: no code after it */
			{ "text\n\n---\n    more[^1]\n", "    more<sup>" },
			/* code after a setext heading */
			{ "Title\n---\n    code[^1]\n", "\n    code[^1]\n" },
			/* an indented underline is no setext underline */
			{ "Title\n  --\n    more[^1]\n", "    more<sup>" },
			/* a lazy line of a quote in a list item is quote text */
			{ "- item\n\n    > quote\n    >\n    lazy[^1]\n", "    lazy<sup>" },
			/* a heading lazily continuing a list item: code after it */
			{ "- item\n## Usage\n        call(a[^1])\n", "\n        call(a[^1])\n" },
			/* an item at its column continues a quote begun after a blank line */
			{ "* a\n\n    > b\n    * c\n\n        d[^1]\n", "\n        d[^1]\n" },
			/* a list item at a deeper level ends a quote lazily continuing a
			 * list item left of its content */
			{ "- Install\n    * Linux\n    > Note\n        - Debian\n\n            Use apt[^1].\n", "Use apt<sup>" },
			/* after a blank line, a quote at an outer level starts anew */
			{ "- item\n    > in item\n\n>     code[^1] in a quote\n", ">     code[^1] in a quote\n" },
			{ "- item\n    > in item\n\n> Quote line one\n>     continued[^1] here\n", "continued<sup>" },
			/* ... also with a line of just '>' */
			{ "- Item\n\n    > A quote in the item.\n\n>\n>     int a[^1];\n> Text.\n", ">     int a[^1];\n" },
			/* a heading needs text */
			{ "- Item\n#\n        more[^1]\n", "more<sup>" },
			/* the next list item ends a quote in a list item */
			{ "- item\n    - nested\n        > quote\n        >\n    - nested 2[^1]\n", "nested 2<sup>" },
		};
		guint k;

		for (k = 0; k < G_N_ELEMENTS(cases); k++) {
			gchar *doc = g_strconcat(cases[k].md, "\nText[^1].\n\n[^1]: Note\n", NULL);
			gchar *label = g_strdup_printf("quotes and blocks %u", k);

			pre = markdown_preprocess(doc, FALSE);
			check(label, strstr(pre, cases[k].expected) != NULL, pre);
			g_free(label);
			g_free(pre);
			g_free(doc);
		}
	}
}

static void test_footnote_definition_end(void)
{
	/* A definition ends at a blank line and at the start of another block */
	const gchar *md =
		"Text[^1] and[^2].\n"
		"\n"
		"[^1]: Source.\n"
		"## Next section\n"
		"- point one\n"
		"\n"
		"[^2]: See docs.\n"
		"[docs]: https://e.com\n";
	const gchar *expected[] = {
		"<h2>Next section</h2>",
		"<li>point one</li>",
		"<div class=\"footnotes\">",
		"<li id=\"fn:1\">Source. <a href=\"#fnref:1\"",
		"<li id=\"fn:2\">See docs. <a href=\"#fnref:2\"",
		NULL
	};
	gchar *pre = markdown_preprocess(md, FALSE);
	gchar *html = markdown_to_string(pre, 0, HTML_FORMAT);

	expect_in_order("footnote definition end", html, expected);
	check("definition line left empty", strstr(pre, ".\n\n\n## Next section\n- point one\n") != NULL, pre);
	g_free(html);
	g_free(pre);

	/* CRLF: blank lines end the definition */
	md = "Text[^1] here.\r\n\r\n[^1]: The note.\r\n\r\nMore text\r\n\r\n# Heading\r\n";
	{
		const gchar *expected_crlf[] = {
			"<p>More text</p>",
			"<h1>Heading</h1>",
			"<div class=\"footnotes\">",
			"<li id=\"fn:1\">The note. <a href=\"#fnref:1\"",
			NULL
		};
		html = to_html(md);
		expect_in_order("CRLF footnote", html, expected_crlf);
		g_free(html);
	}

	/* CRLF: a blank line ends a stray backtick's paragraph */
	md = "A `stray\r\n\r\nLater[^1] has `code`.\r\n\r\n[^1]: Note\r\n";
	pre = markdown_preprocess(md, FALSE);
	check("CRLF blank line ends a code span", strstr(pre, "Later<sup>") != NULL, pre);
	g_free(pre);
}

static void test_footnote_definition_first(void)
{
	/* Numbers follow the references even if a definition comes first */
	const gchar *md =
		"[^b]: B note\n"
		"\n"
		"First ref[^a], second ref[^b].\n"
		"\n"
		"[^a]: A note\n";
	const gchar *expected[] = {
		"First ref<sup><a href=\"#fn:1\"",
		"second ref<sup><a href=\"#fn:2\"",
		"<li id=\"fn:1\">A note",
		"<li id=\"fn:2\">B note",
		NULL
	};
	gchar *html = to_html(md);

	expect_in_order("definition first", html, expected);
	g_free(html);
}

int main(void)
{
	test_table_detection();
	test_table_cells();
	test_footnote_numbering();
	test_footnotes_in_tables();
	test_footnote_references();
	test_inline_formatting();
	test_footnote_labels();
	test_footnotes_in_code();
	test_footnote_definition_end();
	test_footnote_definition_first();

	printf("%d passed, %d failed\n", passed, failed);
	return failed > 0 ? 1 : 0;
}
