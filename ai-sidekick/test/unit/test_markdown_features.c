#include <stdio.h>
#include <glib.h>
#include <gmodule.h>
#include <string.h>

typedef gchar* (*MarkdownToHtmlFunc)(const gchar *);
static MarkdownToHtmlFunc real_markdown_to_html = NULL;
typedef gchar* (*RenderDocumentFunc)(const gchar *, const gchar *);
static RenderDocumentFunc real_render_html_document = NULL;

/* Use the actual markdown_to_html exported by ai_sidekick plugin */
static gchar* professional_markdown_to_html(const gchar *markdown_text)
{
	if (!markdown_text || !*markdown_text)
		return g_strdup("");

	if (!real_markdown_to_html)
	{
		const char *paths[] = {
			g_getenv("AI_SIDEKICK_SO"),
			"/opt/lib/geany/ai_sidekick.so",
			"../src/.libs/ai_sidekick.so",
			"src/.libs/ai_sidekick.so",
			NULL
		};
		GModule *mod = NULL;
		for (int i = 0; i < (int)(sizeof(paths) / sizeof(paths[0])); i++)
		{
			if (!paths[i] || !*paths[i])
				continue;
			mod = g_module_open(paths[i], G_MODULE_BIND_LOCAL);
			if (mod)
				break;
		}
		if (!mod)
		{
			fprintf(stderr, "Failed to load ai_sidekick.so: %s\n", g_module_error());
			return g_strdup("");
		}
		/* The page of View in Browser, export and the rich preview */
		g_module_symbol(mod, "ai_sidekick_render_html_document", (gpointer *)&real_render_html_document);
		if (!g_module_symbol(mod, "markdown_to_html", (gpointer *)&real_markdown_to_html))
		{
			fprintf(stderr, "Failed to resolve symbol markdown_to_html: %s\n", g_module_error());
			return g_strdup("");
		}
	}

	return real_markdown_to_html(markdown_text);
}

int main(void)
{
	printf("🚀 AI Sidekick: Advanced Markdown Features Test\n");
	printf("===============================================\n\n");

	/* Test 1: Basic formatting */
	const char* test1 = "# Main Header\n\nThis is **bold** and *italic* text with `inline code`.";
	gchar* result1 = professional_markdown_to_html(test1);
	printf("✅ Test 1 - Basic Formatting:\n");
	printf("Input:  %s\n", test1);
	printf("Output: %s\n\n", result1);
	g_assert(strstr(result1, "<h1") != NULL);
	g_assert(strstr(result1, "<strong>bold</strong>") != NULL || strstr(result1, "<b>bold</b>") != NULL);
	g_free(result1);

	/* Test 2: Advanced tables */
	const char* test2 =
		"| Feature | Before | After |\n"
		"| --- | --- | --- |\n"
		"| Code Size | ~200 lines | ~25 lines |\n"
		"| Performance | String manipulation | Native C parser |\n";
	gchar* result2 = professional_markdown_to_html(test2);
	printf("✅ Test 2 - Advanced Tables:\n");
	printf("Input:\n%s\n", test2);
	printf("Output:\n%s\n\n", result2);
	g_assert(strstr(result2, "<table") != NULL);
	g_free(result2);

	/* Test 3: Complex document */
	const char* test3 =
		"# Complex Document\n\n"
		"This tests multiple features combined:\n\n"
		"1. Numbered lists\n"
		"2. With **formatting**\n"
		"3. And `code` elements\n\n"
		"> Blockquotes should work properly too\n\n"
		"```c\n"
		"int main() {\n"
		"    printf(\"Hello, World!\\n\");\n"
		"    return 0;\n"
		"}\n"
		"```\n";
	gchar* result3 = professional_markdown_to_html(test3);
	printf("✅ Test 3 - Complex Document:\n");
	printf("Output:\n%s\n\n", result3);
	g_assert(strstr(result3, "<ol>") != NULL || strstr(result3, "<li>") != NULL);
	g_assert(strstr(result3, "<blockquote>") != NULL);
	/* cmark-gfm adds the language: <pre><code class="language-c"> */
	g_assert(strstr(result3, "<pre><code") != NULL);
	g_free(result3);

	/* Test 4: Collapsible thinking block */
	const char* test4 =
		"<think>Step 1: Check inputs\nStep 2: Return optimized result</think>\n"
		"Here is the final answer:\n"
		"```c\nreturn 42;\n```";
	gchar* result4 = professional_markdown_to_html(test4);
	printf("✅ Test 4 - Collapsible Thinking Block:\n");
	printf("Output:\n%s\n\n", result4);
	g_assert(strstr(result4, "<details class=\"thinking-block\">") != NULL);
	g_assert(strstr(result4, "<summary>🧠 Thinking Process</summary>") != NULL);
	g_assert(strstr(result4, "<div class=\"thinking-content\">") != NULL);
	g_assert(strstr(result4, "Step 1: Check inputs") != NULL);
	g_free(result4);

	/* Test 5: the same in the page of View in Browser and the export: the
	 * Markdown of the thinking and of the text after it is converted */
	g_assert(real_render_html_document != NULL);
	gchar *result5 = real_render_html_document(
		"<think>\nThe user asks about **sums**.\n</think>\nThe answer is **42**.\n\nMore *text*.", "T");
	printf("✅ Test 5 - Thinking in the HTML document\n");
	g_assert(strstr(result5, "<details class=\"thinking-block\">") != NULL);
	g_assert(strstr(result5, "<strong>sums</strong>") != NULL);
	g_assert(strstr(result5, "<strong>42</strong>") != NULL);
	g_assert(strstr(result5, "<em>text</em>") != NULL);
	g_free(result5);

	/* Test 6: a code fence left open in the thinking ends with it; \( \)
	 * in the thinking stays, a price does not pair with it */
	gchar *result6 = real_render_html_document(
		"<think>\nLet me write:\n```python\nprint(1)\n</think>\nThe answer is **42**.\n\n"
		"<think>The shirt costs $20, so \\(d = 0.2\\).</think>Done.", "T");
	printf("✅ Test 6 - Open fence and prices in the thinking\n");
	g_assert(strstr(result6, "<strong>42</strong>") != NULL);
	g_assert(strstr(result6, "\\(d = 0.2\\)") != NULL);
	g_assert(strstr(result6, "costs <span>$</span>20") != NULL);
	g_free(result6);

	/* Test 7: an open fence in a list item of the thinking is closed in
	 * it; ```x``` in a line is no fence */
	gchar *result7 = real_render_html_document(
		"<think>\nPlan:\n1. Write the helper:\n   ```python\n   def f(x):\n       return x\n</think>\n\n"
		"The answer is **42**.\n\n<think>```js``` is the tag to use.</think>\nThen **43**.", "T");
	printf("✅ Test 7 - Fences in the thinking\n");
	g_assert(strstr(result7, "<strong>42</strong>") != NULL);
	g_assert(strstr(result7, "<strong>43</strong>") != NULL);
	g_assert(strstr(result7, "&lt;/div&gt;") == NULL);
	g_free(result7);

	/* Test 8: <think> in code of the answer is code */
	gchar *result8 = real_render_html_document(
		"The output looks like this:\n\n```text\n<think>\nreasoning\n</think>\nanswer\n```\n\n"
		"Remove the **thinking** with `<think>` tags, e.g. $x$.", "T");
	printf("✅ Test 8 - <think> in code\n");
	g_assert(strstr(result8, "<details class=\"thinking-block\">") == NULL);
	g_assert(strstr(result8, "&lt;think&gt;\nreasoning") != NULL);
	g_assert(strstr(result8, "<strong>thinking</strong>") != NULL);
	g_free(result8);

	printf("🎉 All markdown feature tests passed successfully!\n");
	return 0;
}