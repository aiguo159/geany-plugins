/*
 * test_md_render.c - Tests of md_render_html() and the math protection, for
 * the Markdown parser of the build (the assertions hold for all of them)
 */

#include <stdlib.h>
#include <string.h>
#include <glib.h>

#include "math_protect.h"
#include "md_render.h"

static gchar *render(const gchar *md, MdRenderFlags flags)
{
	gchar *html = md_render_html(md, flags);

	g_assert_nonnull(html);
	return html;
}

/* Whether 'html' contains 'needle' */
static void assert_has(const gchar *html, const gchar *needle)
{
	if (!strstr(html, needle))
		g_error("expected \"%s\" in:\n%s", needle, html);
}

static void assert_not_has(const gchar *html, const gchar *needle)
{
	if (strstr(html, needle))
		g_error("did not expect \"%s\" in:\n%s", needle, html);
}

/* The data-line of the element whose content starts with 'text' */
static gint line_of(const gchar *html, const gchar *text)
{
	const gchar *t = strstr(html, text);
	const gchar *tag, *attr = NULL;

	g_assert_nonnull(t);
	tag = g_strrstr_len(html, t - html, "<");
	/* The innermost element starting a line: the tag before the text,
	 * else the one before that (<li><p>...) */
	while (tag && !(attr = g_strstr_len(tag, t - tag, "data-line=\"")))
		tag = tag > html ? g_strrstr_len(html, tag - html, "<") : NULL;
	g_assert_nonnull(tag);
	return atoi(attr + strlen("data-line=\""));
}

static void test_math_left_alone(void)
{
	gchar *html;

	/* Underscores, asterisks and backslashes stay TeX */
	html = render("Inline $x_1 + y_2$ and *emphasis*.\n", 0);
	assert_has(html, "$x_1 + y_2$");
	assert_has(html, "<em>emphasis</em>");
	g_free(html);

	html = render("Display:\n\n$$\n\\begin{bmatrix}\n1 & 2 \\\\\n3 & 4\n\\end{bmatrix}\n$$\n", 0);
	assert_has(html, "$$\n\\begin{bmatrix}\n1 &amp; 2 \\\\\n3 &amp; 4\n\\end{bmatrix}\n$$");
	g_free(html);

	html = render("Brackets \\[ a_1 \\\\ b_2 \\] and parens \\(c_3\\).\n", 0);
	assert_has(html, "\\[ a_1 \\\\ b_2 \\]");
	assert_has(html, "\\(c_3\\)");
	g_free(html);

	/* Escaped for HTML */
	html = render("$a<b$\n", 0);
	assert_has(html, "$a&lt;b$");
	g_free(html);
}

static void test_no_math(void)
{
	gchar *html;

	/* Prices: the closing $ follows a space */
	html = render("It costs $5 and $10 *now*.\n", 0);
	assert_has(html, "$5 and $10 <em>now</em>");
	g_free(html);

	/* Escaped dollars */
	html = render("\\$x_1\\$ and _y_\n", 0);
	assert_has(html, "<em>y</em>");
	g_free(html);

	/* Code is code */
	html = render("Code `$x_1$` and\n\n```\n$$ a_1 $$\n```\n", 0);
	assert_has(html, "<code>$x_1$</code>");
	assert_has(html, "$$ a_1 $$");
	g_free(html);

	/* Math does not span a blank line */
	html = render("A $a_1\n\nb_2$ c\n", 0);
	assert_not_has(html, "$a_1\n\nb_2$");
	g_free(html);
}

static void test_math_keeps_lines(void)
{
	/* The lines after multi-line math keep their numbers */
	const gchar *md =
		"# Title\n"			/* 1 */
		"\n"				/* 2 */
		"$$\n"				/* 3 */
		"a_1 \\\\\n"			/* 4 */
		"b_2\n"				/* 5 */
		"$$\n"				/* 6 */
		"\n"				/* 7 */
		"After the math\n";		/* 8 */
	gchar *html = render(md, MD_RENDER_SOURCE_LINES);

	g_assert_cmpint(line_of(html, "Title"), ==, 1);
	g_assert_cmpint(line_of(html, "After the math"), ==, 8);
	g_free(html);
}

static void test_features(void)
{
	gchar *html;

	html = render("| A | B |\n|:--|--:|\n| $x_1$ | 2 |\n", 0);
	assert_has(html, "<table");
	assert_has(html, "$x_1$");
	g_free(html);

	html = render("Text[^1].\n\n[^1]: The note.\n", 0);
	assert_has(html, "The note.");
	assert_not_has(html, "[^1]");
	g_free(html);

	html = render("```c\nint *p = &x;\n```\n", 0);
	assert_has(html, "<pre><code");
	assert_has(html, "int *p = &amp;x;");
	g_free(html);

	html = render("## A heading\n", MD_RENDER_HEADING_IDS);
	assert_has(html, "id=\"");
	g_free(html);

	/* Raw HTML is kept; CommonMark converts Markdown between blank lines
	 * in it, peg-markdown (like Markdown.pl) not in a block tag like div */
	html = render("<div class=\"x\">\n\nSome *text*\n\n</div>\n", 0);
	assert_has(html, "<div class=\"x\">");
#ifndef MD_PARSER_PEG
	assert_has(html, "<em>text</em>");
#endif
	g_free(html);
}

static void test_protect_restore(void)
{
	GPtrArray *maths = g_ptr_array_new_with_free_func(g_free);
	gchar *text = markdown_protect_math("x $a$ y\n$$\nb\n$$\n", maths);

	g_assert_cmpuint(maths->len, ==, 2);
	g_assert_cmpstr(g_ptr_array_index(maths, 0), ==, "$a$");
	g_assert_cmpstr(g_ptr_array_index(maths, 1), ==, "$$\nb\n$$");
	/* The same number of lines */
	{
		gchar **lines = g_strsplit(text, "\n", -1);
		g_assert_cmpint(g_strv_length(lines), ==, 5);
		g_strfreev(lines);
	}
	text = markdown_restore_math(text, maths);
	g_assert_cmpstr(text, ==, "x $a$ y\n$$\nb\n$$\n");
	g_free(text);
	g_ptr_array_unref(maths);
}

int main(int argc, char **argv)
{
	g_test_init(&argc, &argv, NULL);
	g_print("Markdown parser: %s\n", md_render_parser_name());
	g_test_add_func("/md_render/math_left_alone", test_math_left_alone);
	g_test_add_func("/md_render/no_math", test_no_math);
	g_test_add_func("/md_render/math_keeps_lines", test_math_keeps_lines);
	g_test_add_func("/md_render/features", test_features);
	g_test_add_func("/md_render/protect_restore", test_protect_restore);
	return g_test_run();
}
