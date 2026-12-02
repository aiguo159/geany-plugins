/*
 * test_heading_anchor_ids.c - Tests for auto-generated heading anchor IDs
 */

#include <stdio.h>
#include <string.h>
#include <glib.h>
#include "html_post_processor.h"

static int passed = 0;
static int failed = 0;

static void check(const char *label, const char *got, const char *expected)
{
	if (strcmp(got, expected) == 0) {
		printf("  PASS: %s\n", label);
		passed++;
	} else {
		printf("  FAIL: %s\n", label);
		printf("    expected: %s\n", expected);
		printf("    got:      %s\n", got);
		failed++;
	}
}

int main(void)
{
	gchar *out;

	printf("=== auto-generated heading anchor ID tests ===\n\n");

	/* --- Basic slug generation ------------------------------------------ */

	out = html_add_heading_anchor_ids("<h1>Heading One</h1>");
	check("h1 basic slug", out, "<h1 id=\"h-heading-one\">Heading One</h1>");
	g_free(out);

	out = html_add_heading_anchor_ids("<h2>User Guide</h2>");
	check("h2 basic slug", out, "<h2 id=\"h-user-guide\">User Guide</h2>");
	g_free(out);

	out = html_add_heading_anchor_ids("<h6>Deep Section</h6>");
	check("h6 basic slug", out, "<h6 id=\"h-deep-section\">Deep Section</h6>");
	g_free(out);

	/* --- Section number stripping --------------------------------------- */

	out = html_add_heading_anchor_ids("<h2>3. User Guide</h2>");
	check("strip N. prefix", out, "<h2 id=\"h-user-guide\">3. User Guide</h2>");
	g_free(out);

	out = html_add_heading_anchor_ids("<h3>2.1. Splitting Panels</h3>");
	check("strip N.M. prefix", out,
		  "<h3 id=\"h-splitting-panels\">2.1. Splitting Panels</h3>");
	g_free(out);

	out = html_add_heading_anchor_ids("<h3>2.1 Splitting Panels</h3>");
	check("strip N.M prefix (no trailing dot)", out,
		  "<h3 id=\"h-splitting-panels\">2.1 Splitting Panels</h3>");
	g_free(out);

	out = html_add_heading_anchor_ids("<h2>3) Appendix</h2>");
	check("strip N) prefix", out, "<h2 id=\"h-appendix\">3) Appendix</h2>");
	g_free(out);

	out = html_add_heading_anchor_ids("<h2>1.2.3. Deeply Nested</h2>");
	check("strip N.M.P. prefix", out,
		  "<h2 id=\"h-deeply-nested\">1.2.3. Deeply Nested</h2>");
	g_free(out);

	/* --- Punctuation / special chars in slug ---------------------------- */

	out = html_add_heading_anchor_ids("<h2>Hello, World!</h2>");
	check("punctuation collapsed to single hyphen", out,
		  "<h2 id=\"h-hello-world\">Hello, World!</h2>");
	g_free(out);

	out = html_add_heading_anchor_ids("<h2>C++ Programming</h2>");
	check("special chars become hyphens", out,
		  "<h2 id=\"h-c-programming\">C++ Programming</h2>");
	g_free(out);

	out = html_add_heading_anchor_ids("<h2>  Leading spaces  </h2>");
	check("leading/trailing spaces trimmed from slug", out,
		  "<h2 id=\"h-leading-spaces\">  Leading spaces  </h2>");
	g_free(out);

	/* --- Inline HTML in heading ----------------------------------------- */

	out = html_add_heading_anchor_ids("<h2><strong>Bold</strong> Title</h2>");
	check("inline HTML stripped for slug", out,
		  "<h2 id=\"h-bold-title\"><strong>Bold</strong> Title</h2>");
	g_free(out);

	/* --- Duplicate handling: first=no suffix, second=_2, third=_3 ------- */

	out = html_add_heading_anchor_ids(
		"<h2>Introduction</h2>\n"
		"<h3>Introduction</h3>\n"
		"<h4>Introduction</h4>");
	check("duplicates get _2 _3 suffixes", out,
		"<h2 id=\"h-introduction\">Introduction</h2>\n"
		"<h3 id=\"h-introduction_2\">Introduction</h3>\n"
		"<h4 id=\"h-introduction_3\">Introduction</h4>");
	g_free(out);

	/* --- Empty headings ------------------------------------------------- */

	out = html_add_heading_anchor_ids("<h2></h2>");
	check("empty heading -> h-empty", out, "<h2 id=\"h-empty\"></h2>");
	g_free(out);

	out = html_add_heading_anchor_ids("<h2></h2><h3></h3>");
	check("two empty headings -> h-empty, h-empty_2", out,
		  "<h2 id=\"h-empty\"></h2><h3 id=\"h-empty_2\"></h3>");
	g_free(out);

	/* Section number that leaves nothing (e.g. "1.") */
	out = html_add_heading_anchor_ids("<h2>1.</h2>");
	check("section-number-only heading -> h-1", out, "<h2 id=\"h-1\">1.</h2>");
	g_free(out);

	/* --- Skip headings that already have id= ---------------------------- */

	out = html_add_heading_anchor_ids("<h2 id=\"my-id\">Already tagged</h2>");
	check("existing id= not overwritten", out,
		  "<h2 id=\"my-id\">Already tagged</h2>");
	g_free(out);

	/* --- Interaction: {#id} explicit anchors are preserved -------------- */

	{
		/* Simulate the full pipeline: explicit anchor first, then auto-IDs */
		gchar *step1 = html_process_anchor_ids(
			"<h2>Manual {#manual-id}</h2>\n<h2>Auto</h2>");
		gchar *step2 = html_add_heading_anchor_ids(step1);
		g_free(step1);
		check("explicit {#id} preserved, auto fills the rest", step2,
			  "<h2 id=\"manual-id\">Manual</h2>\n<h2 id=\"h-auto\">Auto</h2>");
		g_free(step2);
	}

	/* --- Scroll sync does not overwrite auto-generated IDs -------------- */

	/* The data-line attribute added by the parser for scroll sync is kept */
	out = html_add_heading_anchor_ids("<h2 data-line=\"3\" data-line-end=\"4\">Section</h2>");
	check("data-line kept", out,
		"<h2 data-line=\"3\" data-line-end=\"4\" id=\"h-section\">Section</h2>");
	g_free(out);

	/* --- NULL / empty input --------------------------------------------- */

	out = html_add_heading_anchor_ids(NULL);
	check("NULL input", out, "");
	g_free(out);

	out = html_add_heading_anchor_ids("");
	check("empty input", out, "");
	g_free(out);

	printf("\n%d passed, %d failed\n", passed, failed);
	return failed > 0 ? 1 : 0;
}
