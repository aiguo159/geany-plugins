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

/* Test enhanced index feature */
static void test_enhanced_index_feature() {
	printf("\n=== Testing Enhanced Index Feature ===\n");

	/* Test 1: Basic index with plain text */
	run_test("index_plain_text",
			 "This is algorithms\\index{algorithms} text.",
			 "<a id=\"idx-algorithms\" class=\"index-term\">algorithms</a>",
			 "Plain text should be wrapped with semantic anchor");

	/* Test 2: Index with bold formatting */
	run_test("index_bold_text",
			 "This is **algorithms**\\index{algorithms} text.",
			 "<a id=\"idx-algorithms\" class=\"index-term\"><strong>algorithms</strong></a>",
			 "Bold text should be wrapped with anchor preserving formatting");

	/* Test 3: Index with italic formatting */
	run_test("index_italic_text",
			 "This is *data structures*\\index{data structures} text.",
			 "<a id=\"idx-data-structures\" class=\"index-term\"><em>data structures</em></a>",
			 "Italic text should be wrapped with anchor preserving formatting");

	/* Test 4: Index with triple star formatting */
	run_test("index_triple_star",
			 "This is ***important***\\index{important} text.",
			 "<a id=\"idx-important\" class=\"index-term\"><em><strong>important</strong></em></a>",
			 "Triple star text should be wrapped with anchor preserving formatting");

	/* Test 5: Index generation at end */
	run_test("index_generation",
			 "Text algorithms\\index{algorithms} and data\\index{data}.",
			 "<h2 id=\"index\">Index</h2>",
			 "Index section should be generated at document end");

	/* Test 6: Index entries with links */
	run_test("index_entries_with_links",
			 "Text algorithms\\index{algorithms} more text.",
			 "<li><a href=\"#idx-algorithms\">algorithms</a></li>",
			 "Index should contain entries with links to anchors");

	/* Test 7: Multiple occurrences of same term */
	run_test("multiple_index_occurrences",
			 "First algorithms\\index{algorithms} and second algorithms\\index{algorithms}.",
			 "<a id=\"idx-algorithms\" class=\"index-term\">algorithms</a>",
			 "Multiple occurrences should create multiple anchors");

	/* Test 8: Underscore emphasis variants */
	run_test("index_underscore_emphasis",
			 "This is __bold__\\index{bold} and _italic_\\index{italic}.",
			 "<a id=\"idx-bold\" class=\"index-term\"><strong>bold</strong></a>",
			 "Underscore bold should work with index");

	run_test("index_underscore_italic",
			 "This is __bold__\\index{bold} and _italic_\\index{italic}.",
			 "<a id=\"idx-italic\" class=\"index-term\"><em>italic</em></a>",
			 "Underscore italic should work with index");

	/* Test 9: Special characters in index terms */
	run_test("index_special_chars",
			 "Language C++\\index{C++} is popular.",
			 "<a id=\"idx-cplusplus\" class=\"index-term\">C++</a>",
			 "Special characters should be handled in anchor IDs (+ becomes plus)");

	/* Test 10: Index terms - captures word immediately before index */
	run_test("index_single_word_capture",
			 "Topic machine learning\\index{machine learning} is hot.",
			 "<a id=\"idx-machine-learning\" class=\"index-term\">learning</a>",
			 "Index captures the word immediately before \\index{}, not the full phrase");
}

/* Print test summary */
static void print_summary() {
	printf("\n==================================================\n");
	printf("INDEX FEATURE TEST SUMMARY\n");
	printf("==================================================\n");
	printf("Total tests: %d\n", results.total);
	printf("Passed: %d\n", results.passed);
	printf("Failed: %d\n", results.failed);
	printf("Success rate: %.1f%%\n",
		   results.total > 0 ? (results.passed * 100.0 / results.total) : 0.0);

	if (results.failed == 0) {
		printf("🎉 All index tests passed!\n");
	} else {
		printf("⚠️  Some index tests failed. Please review the output above.\n");
	}
}

int main() {
	printf("Enhanced Index Feature Unit Tests\n");
	printf("Testing LaTeX-style \\index{term} functionality\n\n");

	test_enhanced_index_feature();

	print_summary();

	return (results.failed == 0) ? 0 : 1;
}