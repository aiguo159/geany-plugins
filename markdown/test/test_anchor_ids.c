/*
 * test_anchor_ids.c - Tests for {#anchor-id} processing in headings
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

	printf("=== {#anchor-id} processing tests ===\n\n");

	/* Basic cases */
	out = html_process_anchor_ids("<h1>My Title {#my-title}</h1>");
	check("h1 basic", out, "<h1 id=\"my-title\">My Title</h1>");
	g_free(out);

	out = html_process_anchor_ids("<h2>Section {#sec-1}</h2>");
	check("h2 basic", out, "<h2 id=\"sec-1\">Section</h2>");
	g_free(out);

	out = html_process_anchor_ids("<h6>Deep {#deep}</h6>");
	check("h6 basic", out, "<h6 id=\"deep\">Deep</h6>");
	g_free(out);

	/* Whitespace around {#id} */
	out = html_process_anchor_ids("<h2>Heading  {#spaced}  </h2>");
	check("trailing whitespace around id", out, "<h2 id=\"spaced\">Heading</h2>");
	g_free(out);

	/* ID with digits and hyphens */
	out = html_process_anchor_ids("<h3>Section 2.1 {#sec-2-1}</h3>");
	check("id with digits and hyphens", out, "<h3 id=\"sec-2-1\">Section 2.1</h3>");
	g_free(out);

	/* ID starting with digit (Pandoc auto-generates these, e.g. "2.1 Title" -> "21-title") */
	out = html_process_anchor_ids("<h3>2.1 Splitting panels {#21-splitting-panels}</h3>");
	check("id starts with digit", out, "<h3 id=\"21-splitting-panels\">2.1 Splitting panels</h3>");
	g_free(out);

	/* ID with underscores */
	out = html_process_anchor_ids("<h2>My Heading {#my_heading}</h2>");
	check("id with underscores", out, "<h2 id=\"my_heading\">My Heading</h2>");
	g_free(out);

	/* Multiple headings in one pass */
	out = html_process_anchor_ids(
		"<h1>First {#first}</h1>\n<p>text</p>\n<h2>Second {#second}</h2>");
	check("multiple headings", out,
		"<h1 id=\"first\">First</h1>\n<p>text</p>\n<h2 id=\"second\">Second</h2>");
	g_free(out);

	/* Cross-heading bug: <h3>Panel</h3>...<h3>2.1 Splitting panels {#21-sp}</h3>
	 * The regex approach used to match Panel's <h3> as the opening tag and span
	 * across the intermediate content all the way to {#21-sp}.  The id must land
	 * on "2.1 Splitting panels", not on "Panel". */
	out = html_process_anchor_ids(
		"<h2>1. Concepts</h2>\n"
		"<h3>Panel</h3>\n"
		"<h2>2. User Guide</h2>\n"
		"<h3>2.1 Splitting panels {#21-splitting-panels}</h3>");
	check("anchor on correct heading (cross-heading bug)",
		out,
		"<h2>1. Concepts</h2>\n"
		"<h3>Panel</h3>\n"
		"<h2>2. User Guide</h2>\n"
		"<h3 id=\"21-splitting-panels\">2.1 Splitting panels</h3>");
	g_free(out);

	/* No anchor — leave unchanged */
	out = html_process_anchor_ids("<h1>No anchor here</h1>");
	check("no anchor unchanged", out, "<h1>No anchor here</h1>");
	g_free(out);

	/* Heading with inline formatting */
	out = html_process_anchor_ids("<h2><strong>Bold</strong> Heading {#bold-h}</h2>");
	check("inline formatting", out, "<h2 id=\"bold-h\"><strong>Bold</strong> Heading</h2>");
	g_free(out);

	/* Already has id= attribute — must not be processed (no double-id) */
	out = html_process_anchor_ids("<h2 id=\"existing\">content {#new}</h2>");
	check("existing id not double-processed", out, "<h2 id=\"existing\">content {#new}</h2>");
	g_free(out);

	/* Non-heading tags — not affected */
	out = html_process_anchor_ids("<p>Paragraph {#not-heading}</p>");
	check("non-heading untouched", out, "<p>Paragraph {#not-heading}</p>");
	g_free(out);

	/* Empty content */
	out = html_process_anchor_ids(NULL);
	check("NULL input", out, "");
	g_free(out);

	out = html_process_anchor_ids("");
	check("empty input", out, "");
	g_free(out);

	/* Scroll sync interplay: the data-line attribute of the parser is kept */
	out = html_process_anchor_ids("<h2 data-line=\"3\">Section {#my-sec}</h2>");
	check("data-line kept", out, "<h2 data-line=\"3\" id=\"my-sec\">Section</h2>");
	g_free(out);

	printf("\n%d passed, %d failed\n", passed, failed);
	return failed > 0 ? 1 : 0;
}
