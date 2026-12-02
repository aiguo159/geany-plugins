#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <glib.h>
#include <assert.h>
#include "markdown_lib.h"

/* Test result structure */
typedef struct {
	int passed;
	int failed;
	int total;
} TestResults;

/* Global test results */
static TestResults results = {0, 0, 0};

/* Helper function to check if a string contains a substring */
static int contains_string(const char *haystack, const char *needle) {
	return strstr(haystack, needle) != NULL;
}

/* Helper function to run a test */
static void run_test(const char *test_name, const char *markdown_input,
					 const char *expected_html, const char *description) {
	printf("Running test: %s\n", test_name);
	printf("Description: %s\n", description);

	GString *output = markdown_to_g_string((char*)markdown_input, 0, HTML_FORMAT);

	if (contains_string(output->str, expected_html)) {
		printf("✅ PASS: Found expected HTML: %s\n", expected_html);
		results.passed++;
	} else {
		printf("❌ FAIL: Expected HTML not found: %s\n", expected_html);
		printf("Generated HTML:\n%s\n", output->str);
		results.failed++;
	}
	results.total++;

	g_string_free(output, TRUE);
	printf("---\n");
}

/* Helper function to run a negative test (ensure something is NOT present) */
static void run_negative_test(const char *test_name, const char *markdown_input,
							 const char *unexpected_html, const char *description) {
	printf("Running negative test: %s\n", test_name);
	printf("Description: %s\n", description);

	GString *output = markdown_to_g_string((char*)markdown_input, 0, HTML_FORMAT);

	if (!contains_string(output->str, unexpected_html)) {
		printf("✅ PASS: Correctly did not find: %s\n", unexpected_html);
		results.passed++;
	} else {
		printf("❌ FAIL: Unexpectedly found: %s\n", unexpected_html);
		printf("Generated HTML:\n%s\n", output->str);
		results.failed++;
	}
	results.total++;

	g_string_free(output, TRUE);
	printf("---\n");
}

/* Test 1: Fenced code blocks without preceding empty line */
static void test_fenced_code_blocks() {
	printf("\n=== Testing Fenced Code Blocks (``` without preceding empty line) ===\n");

	/* Test 1a: Code block immediately after text */
	run_test("fenced_code_no_empty_line",
			 "Some text\n```\ncode here\n```",
			 "<pre><code>code here\n</code></pre>",
			 "Code block should be recognized even without empty line before ```");

	/* Test 1b: Code block with language specification */
	run_test("fenced_code_with_language",
			 "Text before\n```python\nprint('hello')\n```",
			 "<pre><code>print('hello')\n</code></pre>",
			 "Code block with language should work without empty line");

	/* Test 1c: Multiple code blocks */
	run_test("multiple_fenced_code_blocks",
			 "Text\n```\ncode1\n```\nMore text\n```\ncode2\n```",
			 "<pre><code>code1\n</code></pre>",
			 "First code block should be recognized");

	run_test("multiple_fenced_code_blocks_second",
			 "Text\n```\ncode1\n```\nMore text\n```\ncode2\n```",
			 "<pre><code>code2\n</code></pre>",
			 "Second code block should be recognized");

	/* Test 1d: Ensure ``` doesn't become part of paragraph */
	run_negative_test("fenced_code_not_in_paragraph",
					 "Some text\n```\ncode here\n```",
					 "<p>Some text\n```",
					 "``` should not be treated as part of paragraph text");
}

/* Test 2: Triple star emphasis (***bold italic***) */
static void test_triple_star_emphasis() {
	printf("\n=== Testing Triple Star Emphasis (***bold italic***) ===\n");

	/* Test 2a: Basic triple star */
	run_test("triple_star_basic",
			 "This is ***bold italic*** text.",
			 "<em><strong>bold italic</strong></em>",
			 "***text*** should render as nested em and strong tags");

	/* Test 2b: Triple star at start of paragraph */
	run_test("triple_star_start",
			 "***Important*** notice here.",
			 "<em><strong>Important</strong></em>",
			 "***text*** at start should work correctly");

	/* Test 2c: Triple star at end of paragraph */
	run_test("triple_star_end",
			 "This is ***very important***.",
			 "<em><strong>very important</strong></em>",
			 "***text*** at end should work correctly");

	/* Test 2d: Multiple triple stars in same paragraph */
	run_test("multiple_triple_stars",
			 "Both ***first*** and ***second*** are emphasized.",
			 "<em><strong>first</strong></em>",
			 "First ***text*** should be properly formatted");

	run_test("multiple_triple_stars_second",
			 "Both ***first*** and ***second*** are emphasized.",
			 "<em><strong>second</strong></em>",
			 "Second ***text*** should be properly formatted");

	/* Test 2e: Ensure trailing * is not left behind */
	run_negative_test("no_trailing_asterisk",
					 "This is ***bold italic*** text.",
					 "bold italic</em></strong>* text",
					 "No trailing asterisk should remain after closing tags");

	/* Test 2f: Ensure it doesn't break subsequent parsing */
	run_test("triple_star_with_following_text",
			 "***Bold italic*** followed by *regular italic*.",
			 "<em>regular italic</em>",
			 "Regular emphasis after triple star should still work");
}

/* Test 3: Combined tests - fenced code and emphasis together */
static void test_combined_features() {
	printf("\n=== Testing Combined Features ===\n");

	/* Test 3a: Code block after emphasis */
	run_test("emphasis_then_code",
			 "***Important*** code:\n```\nsome code\n```",
			 "<em><strong>Important</strong></em>",
			 "Emphasis should work before code block");

	run_test("emphasis_then_code_block",
			 "***Important*** code:\n```\nsome code\n```",
			 "<pre><code>some code\n</code></pre>",
			 "Code block should work after emphasis");

	/* Test 3b: Emphasis in text before code block */
	run_test("text_with_emphasis_before_code",
			 "Here's ***bold italic*** and then\n```\ncode block\n```",
			 "<em><strong>bold italic</strong></em>",
			 "Emphasis in text before code should work");
}

/* Test 4: Edge cases and regression tests */
static void test_edge_cases() {
	printf("\n=== Testing Edge Cases ===\n");

	/* Test 4a: Empty code block */
	run_test("empty_code_block",
			 "Text\n```\n```",
			 "<pre><code></code></pre>",
			 "Empty code block should be handled");

	/* Test 4b: Single line code block */
	run_test("single_line_code",
			 "Text\n```\nsingle line\n```",
			 "<pre><code>single line\n</code></pre>",
			 "Single line code block should work");

	/* Test 4c: Triple star with spaces */
	run_test("triple_star_spaces",
			 "Text *** spaced *** text",
			 "*** spaced ***",
			 "Triple stars with spaces should not be emphasized (stay as literal)");

	/* Test 4d: Nested emphasis combinations */
	run_test("nested_emphasis_complex",
			 "***Bold italic*** and **just bold** and *just italic*",
			 "<em><strong>Bold italic</strong></em>",
			 "Triple star should work with other emphasis in same paragraph");

	run_test("nested_emphasis_bold",
			 "***Bold italic*** and **just bold** and *just italic*",
			 "<strong>just bold</strong>",
			 "Double star should work after triple star");

	run_test("nested_emphasis_italic",
			 "***Bold italic*** and **just bold** and *just italic*",
			 "<em>just italic</em>",
			 "Single star should work after other emphasis");
}

/* Print test summary */
/* A fence, list, quote, heading or table right after a line of text ends a
 * paragraph; in a list item the text stays plain, as in tight lists */
static void test_paragraph_interruption() {
	printf("=== Testing Paragraph Interruption ===\n");

	run_test("Paragraph before fence",
			 "Para\n```\ncode\n```\n",
			 "<p>Para</p>",
			 "Text followed directly by a fence is a paragraph");

	run_test("Tight list item with fence",
			 "- item with fence\n    ```\n    code\n    ```\n- after\n",
			 "<li>item with fence",
			 "The text of a tight list item is not wrapped in <p>");

	run_negative_test("Tight list item with fence, no paragraph",
					  "- item with fence\n    ```\n    code\n    ```\n- after\n",
					  "<p>item with fence",
					  "The fence does not turn the item text into a paragraph");

	run_test("Loose list item paragraph before fence",
			 "- item\n\n    para\n    ```\n    code\n    ```\n\n- b\n",
			 "<p>para</p>",
			 "Loose list items keep their paragraphs");

	/* The references of the previous document were freed: twice */
	run_test("Reference label with a reference link",
			 "See [t][r].\n\n[r]: http://x\n[[t][r]]: http://y\n",
			 "<a href=\"http://x\">t</a>",
			 "Label parsing does not use freed references");
	run_test("Reference label with a reference link, again",
			 "See [t][r].\n\n[r]: http://x\n[[t][r]]: http://y\n",
			 "<a href=\"http://x\">t</a>",
			 "Label parsing does not use freed references");

	run_negative_test("Bullet indented 4 spaces under a paragraph",
					  "Intro:\n    - item\n",
					  "<pre>",
					  "A bullet indented 4 spaces continues the paragraph");

	/* Byte 0xFF (e.g. a file opened without encoding) is no end of input,
	 * which made the parser abort */
	run_test("Byte 0xFF",
			 "*`\n`\n\xff*",
			 "\xff",
			 "The parser reads byte 0xFF as text");

	run_test("Block quote paragraph before fence",
			 "> quoted\n> ```\n> code\n> ```\n",
			 "<p>quoted</p>",
			 "Paragraphs in block quotes are interrupted too");
}

static void print_summary() {
	printf("\n==================================================\n");
	printf("TEST SUMMARY\n");
	printf("==================================================\n");
	printf("Total tests: %d\n", results.total);
	printf("Passed: %d\n", results.passed);
	printf("Failed: %d\n", results.failed);
	printf("Success rate: %.1f%%\n",
		   results.total > 0 ? (results.passed * 100.0 / results.total) : 0.0);

	if (results.failed == 0) {
		printf("🎉 All tests passed!\n");
	} else {
		printf("⚠️  Some tests failed. Please review the output above.\n");
	}
}

int main() {
	printf("Markdown Enhancement Unit Tests\n");
	printf("Testing fixes for:\n");
	printf("1. Fenced code blocks (```) without preceding empty line\n");
	printf("2. Triple star emphasis (***bold italic***)\n\n");

	test_fenced_code_blocks();
	test_triple_star_emphasis();
	test_combined_features();
	test_edge_cases();
	test_paragraph_interruption();

	print_summary();

	return (results.failed == 0) ? 0 : 1;
}