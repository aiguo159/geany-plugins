/*
 *      test_gtk_viewer_and_export.c
 *
 *      Integration & unit test for pure GTK message viewer, Pango markdown converter,
 *      math detection, and standalone HTML export from ai_sidekick.so.
 */

#include <stdio.h>
#include <string.h>
#include <glib.h>
#include <gmodule.h>
#include <gtk/gtk.h>
#include "../../src/ai_sidekick_viewer.h"
#include "../../src/ai_sidekick_db.h"

typedef gboolean (*AiHasMathFunc)(const gchar *);
typedef gchar *(*AiMarkdownToPangoFunc)(const gchar *);
typedef gchar *(*AiRenderHtmlDocFunc)(const gchar *, const gchar *);
typedef gchar *(*AiRenderHtmlConvFunc)(GList *, const gchar *);
typedef gchar *(*AiNormalizeMathDelimitersFunc)(const gchar *);
typedef gchar *(*AiNormalizeThoughtMathFunc)(const gchar *);
typedef gchar *(*AiRenderMarkdownConvFunc)(GList *, const gchar *);
typedef AiSidekickViewer *(*AiViewerGtkGetFunc)(void);
typedef void (*AiFreeUserMessagesFunc)(GList *);

static AiHasMathFunc fn_has_math = NULL;
static AiMarkdownToPangoFunc fn_markdown_to_pango = NULL;
static AiRenderHtmlDocFunc fn_render_html_doc = NULL;
static AiRenderHtmlConvFunc fn_render_html_conv = NULL;
static AiNormalizeMathDelimitersFunc fn_normalize_math = NULL;
static AiNormalizeThoughtMathFunc fn_normalize_thought_math = NULL;
static AiRenderMarkdownConvFunc fn_render_markdown_conv = NULL;
static AiViewerGtkGetFunc fn_viewer_gtk_get = NULL;
static AiFreeUserMessagesFunc fn_free_user_messages = NULL;

static void init_symbols(void)
{
	const char *paths[] = {
		g_getenv("AI_SIDEKICK_SO"),
		"../src/.libs/ai_sidekick.so",
		"src/.libs/ai_sidekick.so",
		"/home/afei/osx/geany-ex/bld-geany-plugins/ai-sidekick/src/.libs/ai_sidekick.so",
		"/opt/lib/geany/ai_sidekick.so",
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
		exit(1);
	}

	g_assert_true(g_module_symbol(mod, "ai_sidekick_has_math", (gpointer *)&fn_has_math));
	g_assert_true(g_module_symbol(mod, "ai_sidekick_markdown_to_pango", (gpointer *)&fn_markdown_to_pango));
	g_assert_true(g_module_symbol(mod, "ai_sidekick_render_html_document", (gpointer *)&fn_render_html_doc));
	g_assert_true(g_module_symbol(mod, "ai_sidekick_render_html_conversation", (gpointer *)&fn_render_html_conv));
	g_assert_true(g_module_symbol(mod, "ai_sidekick_normalize_math_delimiters", (gpointer *)&fn_normalize_math));
	g_assert_true(g_module_symbol(mod, "ai_sidekick_normalize_thought_math", (gpointer *)&fn_normalize_thought_math));
	g_assert_true(g_module_symbol(mod, "ai_sidekick_render_markdown_conversation", (gpointer *)&fn_render_markdown_conv));
	g_assert_true(g_module_symbol(mod, "ai_sidekick_viewer_gtk_get", (gpointer *)&fn_viewer_gtk_get));
	g_assert_true(g_module_symbol(mod, "ai_sidekick_free_user_messages", (gpointer *)&fn_free_user_messages));
}

static void test_math_detection(void)
{
	/* Display math */
	g_assert_true(fn_has_math("Check this formula: $$\\int_0^1 x^2 dx = \\frac{1}{3}$$"));
	g_assert_true(fn_has_math("\\[ f(x) = x^2 \\]"));
	g_assert_true(fn_has_math("\\( a + b = c \\)"));

	/* Inline math */
	g_assert_true(fn_has_math("We know that $E = mc^2$ holds true."));

	/* Currency should NOT trigger math detection */
	g_assert_false(fn_has_math("This costs $100 today."));
	g_assert_false(fn_has_math("Range is between $10 and $20."));
	g_assert_false(fn_has_math(""));
	g_assert_false(fn_has_math(NULL));
	g_assert_false(fn_has_math("Normal text without any dollar signs."));
}

static void test_pango_markdown_conversion(void)
{
	/* Bold and italic */
	gchar *res = fn_markdown_to_pango("**bold text** and *italic text*");
	g_assert_nonnull(res);
	g_assert_nonnull(strstr(res, "<b>bold text</b>"));
	g_assert_nonnull(strstr(res, "<i>italic text</i>"));
	g_free(res);

	/* Inline code */
	res = fn_markdown_to_pango("Run `git status` now");
	g_assert_nonnull(res);
	g_assert_nonnull(strstr(res, "<tt>"));
	g_assert_nonnull(strstr(res, "git status"));
	g_free(res);

	/* Headings */
	res = fn_markdown_to_pango("# Top Header\nSome regular text.");
	g_assert_nonnull(res);
	g_assert_nonnull(strstr(res, "size=\"x-large\" weight=\"bold\">Top Header</span>"));
	g_free(res);

	/* Link */
	res = fn_markdown_to_pango("Visit [Geany](https://www.geany.org)");
	g_assert_nonnull(res);
	g_assert_nonnull(strstr(res, "<a href=\"https://www.geany.org\">Geany</a>"));
	g_free(res);

	/* HTML entity escaping */
	res = fn_markdown_to_pango("if (a < b && c > d)");
	g_assert_nonnull(res);
	g_assert_nonnull(strstr(res, "&lt;"));
	g_assert_nonnull(strstr(res, "&gt;"));
	g_assert_nonnull(strstr(res, "&amp;&amp;"));
	g_free(res);
}

static void test_math_normalization(void)
{
	/* Display math \[ ... \] -> $$ ... $$ */
	gchar *norm1 = fn_normalize_math("Here is \\[ f(x) = \\int_0^1 x^2 dx \\] equation.");
	g_assert_nonnull(norm1);
	g_assert_cmpstr(norm1, ==, "Here is $$ f(x) = \\int_0^1 x^2 dx $$ equation.");
	g_free(norm1);

	/* Inline math \( ... \) stays (as $...$ it could pair with the $ of a
	 * price), \' ... \' -> \( ... \); empty math stays */
	gchar *norm2 = fn_normalize_math("Given \\( a^2 + b^2 = c^2 \\) and \\' x > 0 \\' at $5, \\'\\'.");
	g_assert_nonnull(norm2);
	g_assert_cmpstr(norm2, ==, "Given \\( a^2 + b^2 = c^2 \\) and \\( x > 0 \\) at $5, \\'\\'.");
	g_free(norm2);

	/* Code block protection: equations inside code fence must remain untouched */
	const gchar *code_md =
		"Normal math: \\[ E=mc^2 \\]\n"
		"```c\n"
		"// Code must NOT be converted\n"
		"char arr\\[10\\];\n"
		"```\n"
		"Another inline: \\( \\alpha + \\beta \\)";
	gchar *norm3 = fn_normalize_math(code_md);
	g_assert_nonnull(norm3);
	g_assert_nonnull(strstr(norm3, "Normal math: $$ E=mc^2 $$"));
	g_assert_nonnull(strstr(norm3, "char arr\\[10\\];"));
	g_assert_nonnull(strstr(norm3, "Another inline: \\( \\alpha + \\beta \\)"));
	g_free(norm3);

	/* Not in inline code; \' ... \' only in a line */
	gchar *norm4 = fn_normalize_math("Use `\\'` to escape, e.g. `'it\\'s'`, or `grep '\\[0-9\\]'`.\nA \\' quote\nand \\' another.");
	g_assert_cmpstr(norm4, ==, "Use `\\'` to escape, e.g. `'it\\'s'`, or `grep '\\[0-9\\]'`.\nA \\' quote\nand \\' another.");
	g_free(norm4);

	/* An unpaired backtick does not reach into a code block */
	gchar *norm5 = fn_normalize_math("MySQL quotes with backticks (`):\n```sql\nSELECT `id` FROM `users`;\n```\n"
		"In Python:\n```python\nprint('It\\'s John\\'s')\nre.compile(r\"\\[0-9\\]+\")\n```\n");
	g_assert_nonnull(strstr(norm5, "print('It\\'s John\\'s')"));
	g_assert_nonnull(strstr(norm5, "re.compile(r\"\\[0-9\\]+\")"));
	g_free(norm5);

	/* Empty or null strings */
	gchar *norm_empty = fn_normalize_math("");
	g_assert_cmpstr(norm_empty, ==, "");
	g_free(norm_empty);

	gchar *norm_null = fn_normalize_math(NULL);
	g_assert_cmpstr(norm_null, ==, "");
	g_free(norm_null);
}

static void test_html_document_render(void)
{
	const gchar *md =
		"# Title\n"
		"<think>Step 1: identify formula\nStep 2: substitute coefficients</think>\n"
		"Here is a formula:\n"
		"$$x = \\frac{-b \\pm \\sqrt{b^2-4ac}}{2a}$$\n";
	gchar *html = fn_render_html_doc(md, "Quadratic Formula");
	g_assert_nonnull(html);
	g_assert_nonnull(strstr(html, "<!DOCTYPE html>"));
	g_assert_nonnull(strstr(html, "MathJax"));
	g_assert_nonnull(strstr(html, "Quadratic Formula"));
	g_assert_nonnull(strstr(html, "AI-Sidekick View"));
	/* Collapsible think block in HTML */
	g_assert_nonnull(strstr(html, "<details class=\"thinking-block\">"));
	g_assert_nonnull(strstr(html, "<summary>🧠 Thinking Process</summary>"));
	/* The thinking is Markdown too: a paragraph in the block */
	{
		const gchar *content = strstr(html, "<div class=\"thinking-content\">");
		const gchar *step = strstr(html, "<p>Step 1: identify formula\nStep 2: substitute coefficients</p>");

		g_assert_nonnull(content);
		g_assert_nonnull(step);
		g_assert_true(step > content);
		g_assert_nonnull(strstr(step, "</div></details>") ? strstr(step, "</div></details>") :
			strstr(step, "</div>\n</details>"));
	}
	/* Test single message with think block and boxed equation (user's exact case) */
	const gchar *msg_case =
		"<think>We need answer math: minimum of q</think>\n"
		"The answer is:\n\n"
		"$$\\boxed{-\\frac{5}{4}}$$\n";
	gchar *html2 = fn_render_html_doc(msg_case, "Message Preview");
	g_assert_nonnull(html2);
	/* Must NOT have stray $$ before <details> or duplicate $$ delimiter */
	g_assert_null(strstr(html2, "$$<details"));
	g_assert_null(strstr(html2, "<p>$$<details"));
	g_assert_null(strstr(html2, "$$\n$$"));
	g_free(html2);

	g_free(html);
}

static void test_html_conversation_render(void)
{
	AIMessageInfo m1 = {0};
	m1.id = 1;
	m1.role = AI_ROLE_USER;
	m1.content = "What is the quadratic formula?";
	m1.first_timestamp = 1775000000000LL;
	m1.status = AI_MESSAGE_STATUS_COMPLETED;

	AIMessageInfo m2 = {0};
	m2.id = 2;
	m2.role = AI_ROLE_ASSISTANT;
	m2.content = "<think>Recalling algebra</think>The quadratic formula is $$x = \\frac{-b \\pm \\sqrt{b^2-4ac}}{2a}$$.";
	m2.first_timestamp = 1775000001000LL;
	m2.second_timestamp = 1775000016000LL;
	m2.status = AI_MESSAGE_STATUS_COMPLETED;

	AIMessageInfo m3 = {0};
	m3.id = 3;
	m3.role = 4; /* AI_ROLE_ERROR */
	m3.content = "API connection error.";
	m3.first_timestamp = 1775000020000LL;
	m3.second_timestamp = 1775000021000LL;
	m3.status = AI_MESSAGE_STATUS_COMPLETED;
	m3.ai_model_id = 1;

	AIMessageInfo m4 = {0};
	m4.id = 4;
	m4.role = 3; /* AI_ROLE_TOOL / System */
	m4.content = "Tool executed successfully.";
	m4.first_timestamp = 1775000022000LL;
	m4.second_timestamp = 1775000023000LL;
	m4.status = AI_MESSAGE_STATUS_COMPLETED;
	m4.ai_model_id = 1;

	GList *list = NULL;
	list = g_list_append(list, &m1);
	list = g_list_append(list, &m2);
	list = g_list_append(list, &m3);
	list = g_list_append(list, &m4);

	gchar *html = fn_render_html_conv(list, "Algebra Chat");
	g_list_free(list);

	g_assert_nonnull(html);
	g_assert_nonnull(strstr(html, "<article data-role=\"user\" id=\"msg-1\">"));
	g_assert_nonnull(strstr(html, "<article data-role=\"ai\" id=\"msg-2\">"));
	g_assert_nonnull(strstr(html, "<article data-role=\"error\" id=\"msg-3\">"));
	g_assert_nonnull(strstr(html, "<strong>Error</strong>"));
	g_assert_nonnull(strstr(html, "<article data-role=\"system\" id=\"msg-4\">"));
	g_assert_nonnull(strstr(html, "<strong>System</strong>"));
	g_assert_nonnull(strstr(html, "+15s"));
	g_assert_nonnull(strstr(html, "<details class=\"thinking-block\">"));
	g_assert_nonnull(strstr(html, "MathJax"));
	g_assert_nonnull(strstr(html, "Algebra Chat"));

	g_free(html);
}

static void test_gtk_viewer_lifecycle(void)
{
	AiSidekickViewer *viewer = fn_viewer_gtk_get();
	g_assert_nonnull(viewer);
	g_assert_cmpstr(viewer->name, ==, "gtk-native");

	GtkWidget *widget = viewer->create_widget();
	g_assert_nonnull(widget);
	g_assert_true(GTK_IS_SCROLLED_WINDOW(widget));

	/* Append user message */
	viewer->append_user_message("u_1", "Hello assistant, write a python function and math equation", FALSE, "12:00 PM");

	/* Append AI placeholder */
	viewer->append_ai_placeholder("a_1", "12:01 PM", NULL);

	/* Stream updates */
	viewer->update_ai_stream("a_1", "Sure, here is code:\n", "Sure, here is code:\n");
	viewer->update_ai_stream("a_1", "```python\ndef square(x):\n    return x*x\n```",
	                         "Sure, here is code:\n```python\ndef square(x):\n    return x*x\n```\nAnd math:\n$$f(x) = x^2$$\n");

	/* Finalize message with thinking block and math */
	viewer->finalize_ai_message("a_1", "<think>I need to solve x^2 = 4</think>Sure, here is code:\n```python\ndef square(x):\n    return x*x\n```\nAnd math:\n$$f(x) = x^2$$\n", FALSE);

	/* Test in-place timestamp update */
	if (viewer->update_message_timestamp)
		viewer->update_message_timestamp("a_1", "12:01 PM +15s");

	/* Verify math block frame margins (half-line height = 6px before and after) */
	GtkWidget *vchild = gtk_bin_get_child(GTK_BIN(widget));
	GtkWidget *vlist = GTK_IS_VIEWPORT(vchild) ? gtk_bin_get_child(GTK_BIN(vchild)) : vchild;
	GList *rows = gtk_container_get_children(GTK_CONTAINER(vlist));
	GtkWidget *row_a1 = GTK_WIDGET(g_list_nth_data(rows, 1));
	g_assert_nonnull(row_a1);
	GtkWidget *content_box = (GtkWidget *)g_object_get_data(G_OBJECT(row_a1), "content-box");
	g_assert_nonnull(content_box);
	GList *c_children = gtk_container_get_children(GTK_CONTAINER(content_box));
	gboolean found_math_frame = FALSE;
	for (GList *iter = c_children; iter != NULL; iter = iter->next)
	{
		GtkWidget *cw = GTK_WIDGET(iter->data);
		if (GTK_IS_FRAME(cw) && gtk_style_context_has_class(gtk_widget_get_style_context(cw), "ai-sidekick-math-block"))
		{
			g_assert_cmpint(gtk_widget_get_margin_top(cw), ==, 6);
			g_assert_cmpint(gtk_widget_get_margin_bottom(cw), ==, 6);
			found_math_frame = TRUE;
		}
	}
	g_list_free(c_children);
	g_list_free(rows);
	g_assert_true(found_math_frame);

	/* Clean up */
	viewer->clear();
	viewer->destroy();
}

static void test_gtk_viewer_queued_response_placement(void)
{
	AiSidekickViewer *viewer = fn_viewer_gtk_get();
	g_assert_nonnull(viewer);

	GtkWidget *widget = viewer->create_widget();
	g_assert_nonnull(widget);

	/* 1. First request u_1 and response a_1 */
	viewer->append_user_message("u_1", "First request", FALSE, "10:20pm");
	viewer->append_ai_placeholder("a_1", "10:20pm", NULL);
	viewer->finalize_ai_message("a_1", "First response", FALSE);

	/* 2. User queues second request u_2 and third request u_3 */
	viewer->append_user_message("u_2", "Second request (queued)", TRUE, "10:21pm");
	viewer->append_user_message("u_3", "Third request (queued)", TRUE, "10:22pm");

	/* 3. Dispatch second request: append AI placeholder a_2 */
	viewer->append_ai_placeholder("a_2", "10:23pm", NULL);

	/* Get the list box child rows */
	GtkWidget *child = gtk_bin_get_child(GTK_BIN(widget));
	GtkWidget *list_box = GTK_IS_VIEWPORT(child) ? gtk_bin_get_child(GTK_BIN(child)) : child;
	GList *children = gtk_container_get_children(GTK_CONTAINER(list_box));
	g_assert_cmpint(g_list_length(children), ==, 5);

	/*
	 * Verify row ordering:
	 * Index 0: u_1
	 * Index 1: a_1
	 * Index 2: u_2
	 * Index 3: a_2 (AI response MUST appear right after u_2, BEFORE u_3!)
	 * Index 4: u_3
	 */
	GtkListBoxRow *row0 = GTK_LIST_BOX_ROW(g_list_nth_data(children, 0));
	GtkListBoxRow *row1 = GTK_LIST_BOX_ROW(g_list_nth_data(children, 1));
	GtkListBoxRow *row2 = GTK_LIST_BOX_ROW(g_list_nth_data(children, 2));
	GtkListBoxRow *row3 = GTK_LIST_BOX_ROW(g_list_nth_data(children, 3));
	GtkListBoxRow *row4 = GTK_LIST_BOX_ROW(g_list_nth_data(children, 4));

	g_assert_cmpint(gtk_list_box_row_get_index(row0), ==, 0);
	g_assert_cmpint(gtk_list_box_row_get_index(row1), ==, 1);
	g_assert_cmpint(gtk_list_box_row_get_index(row2), ==, 2);
	g_assert_cmpint(gtk_list_box_row_get_index(row3), ==, 3);
	g_assert_cmpint(gtk_list_box_row_get_index(row4), ==, 4);

	/* Now dispatch u_3: a_3 must be placed at index 5 (after u_3) */
	viewer->append_ai_placeholder("a_3", "10:24pm", NULL);
	g_list_free(children);

	children = gtk_container_get_children(GTK_CONTAINER(list_box));
	g_assert_cmpint(g_list_length(children), ==, 6);
	GtkListBoxRow *row5 = GTK_LIST_BOX_ROW(g_list_nth_data(children, 5));
	g_assert_cmpint(gtk_list_box_row_get_index(row5), ==, 5);
	g_list_free(children);

	viewer->clear();
	viewer->destroy();
}

static void test_thought_math_normalization(void)
{
	/* Plain thought text without math */
	gchar *res = fn_normalize_thought_math("Let's analyze the problem step by step.");
	g_assert_cmpstr(res, ==, "Let's analyze the problem step by step.");
	g_free(res);

	/* Thought process with LaTeX command */
	res = fn_normalize_thought_math("We calculate \\frac{1}{2} + \\frac{1}{4}");
	g_assert_nonnull(strstr(res, "$\\frac{1}{2} + \\frac{1}{4}$"));
	g_free(res);

	/* Thought process with \\boxed{...} */
	res = fn_normalize_thought_math("Final check: \\boxed{-\\frac{5}{4}}.");
	g_assert_nonnull(strstr(res, "$$\\boxed{-\\frac{5}{4}}$$"));
	g_free(res);

	/* \( ... \) stays math, its commands are not wrapped again */
	res = fn_normalize_thought_math("The shirt costs $20, so \\( \\frac{d}{2} \\) is it");
	g_assert_cmpstr(res, ==, "The shirt costs $20, so \\( \\frac{d}{2} \\) is it");
	g_free(res);

	/* A bare command before \( ... \) ends there */
	res = fn_normalize_thought_math("So \\sum_{i=1}^n i = \\(\\frac{n(n+1)}{2}\\) holds.");
	g_assert_cmpstr(res, ==, "So $\\sum_{i=1}^n i =$ \\(\\frac{n(n+1)}{2}\\) holds.");
	g_free(res);

	/* ... not before an escaped \$ */
	res = fn_normalize_thought_math("Total cost: 3 \\times \\$5 = \\$15.");
	g_assert_cmpstr(res, ==, "Total cost: 3 $\\times \\$5 = \\$15$.");
	g_free(res);
	/* Normalized again (as the views do), it stays */
	{
		gchar *again = fn_normalize_thought_math("The revenue is \\text{price} = \\$5 \\times 3 per unit.");
		gchar *twice = fn_normalize_thought_math(again);

		g_assert_cmpstr(twice, ==, again);
		g_free(twice);
		g_free(again);
	}

	/* Full think block normalization in normalize_math_delimiters */
	gchar *full = fn_normalize_math("<think>Let's find \\sqrt{x} and \\boxed{42}</think>The answer is 42.");
	g_assert_nonnull(strstr(full, "$\\sqrt{x}$"));
	g_assert_nonnull(strstr(full, "$$\\boxed{42}$$"));
	g_assert_nonnull(strstr(full, "The answer is 42."));
	g_free(full);
}

static void test_markdown_conversation_render(void)
{
	GList *messages = NULL;
	AIMessageInfo m1 = {
		.id = 1,
		.role = AI_ROLE_USER,
		.content = "What is 2+2?",
		.first_timestamp = 1770000000,
		.second_timestamp = 0,
		.status = AI_MESSAGE_STATUS_SENT
	};
	AIMessageInfo m2 = {
		.id = 2,
		.role = AI_ROLE_ASSISTANT,
		.content = "<think>2+2=4</think>It is 4.",
		.first_timestamp = 1770000001,
		.second_timestamp = 1770000003,
		.status = AI_MESSAGE_STATUS_SENT
	};
	AIMessageInfo m3 = {
		.id = 3,
		.role = 4, /* AI_ROLE_ERROR */
		.content = "API timeout reached.",
		.first_timestamp = 1770000004,
		.second_timestamp = 1770000005,
		.status = AI_MESSAGE_STATUS_COMPLETED,
		.ai_model_id = 1
	};
	AIMessageInfo m4 = {
		.id = 4,
		.role = 3, /* AI_ROLE_TOOL / System */
		.content = "Environment variable initialized.",
		.first_timestamp = 1770000006,
		.second_timestamp = 1770000007,
		.status = AI_MESSAGE_STATUS_COMPLETED,
		.ai_model_id = 1
	};
	messages = g_list_append(messages, &m1);
	messages = g_list_append(messages, &m2);
	messages = g_list_append(messages, &m3);
	messages = g_list_append(messages, &m4);

	gchar *md = fn_render_markdown_conv(messages, "Test Session");
	g_assert_nonnull(md);
	g_assert_nonnull(strstr(md, "# Test Session"));
	g_assert_nonnull(strstr(md, "## You"));
	g_assert_nonnull(strstr(md, "What is 2+2?"));
	g_assert_nonnull(strstr(md, "## AI Assistant"));
	g_assert_nonnull(strstr(md, "It is 4."));
	g_assert_nonnull(strstr(md, "## Error"));
	g_assert_nonnull(strstr(md, "API timeout reached."));
	g_assert_nonnull(strstr(md, "## System"));
	g_assert_nonnull(strstr(md, "Environment variable initialized."));
	g_free(md);
	g_list_free(messages);
}

static void test_gtk_viewer_copy_buttons_and_hide_thoughts(void)
{
	AiSidekickViewer *viewer = fn_viewer_gtk_get();
	g_assert_nonnull(viewer);
	g_assert_nonnull(viewer->create_widget);
	g_assert_nonnull(viewer->set_hide_thoughts);

	GtkWidget *widget = viewer->create_widget();
	g_assert_nonnull(widget);

	/* Append user message */
	viewer->append_user_message("u_1", "Hello AI!", FALSE, "10:00:00pm");

	/* Append AI message with thoughts */
	viewer->append_ai_placeholder("a_1", "10:00:02pm", NULL);
	viewer->finalize_ai_message("a_1", "<think>Evaluating greeting...</think>Hello there!", FALSE);

	/* Get list box */
	GtkWidget *child = gtk_bin_get_child(GTK_BIN(widget));
	GtkWidget *list_box = GTK_IS_VIEWPORT(child) ? gtk_bin_get_child(GTK_BIN(child)) : child;
	GList *rows = gtk_container_get_children(GTK_CONTAINER(list_box));
	g_assert_cmpint(g_list_length(rows), ==, 2);

	/* Inspect user row header */
	GtkWidget *user_row = GTK_WIDGET(rows->data);
	GtkWidget *u_hdr = (GtkWidget *)g_object_get_data(G_OBJECT(user_row), "header-box");
	g_assert_nonnull(u_hdr);
	GList *u_hdr_children = gtk_container_get_children(GTK_CONTAINER(u_hdr));
	gboolean found_u_copy = FALSE;
	for (GList *l = u_hdr_children; l != NULL; l = l->next)
	{
		if (GTK_IS_BUTTON(l->data))
		{
			const gchar *lbl = gtk_button_get_label(GTK_BUTTON(l->data));
			if (lbl && strcmp(lbl, "Copy") == 0)
				found_u_copy = TRUE;
		}
	}
	g_list_free(u_hdr_children);
	g_assert_true(found_u_copy);

	/* Inspect AI row header */
	GtkWidget *ai_row = GTK_WIDGET(rows->next->data);
	GtkWidget *a_hdr = (GtkWidget *)g_object_get_data(G_OBJECT(ai_row), "header-box");
	g_assert_nonnull(a_hdr);
	GList *a_hdr_children = gtk_container_get_children(GTK_CONTAINER(a_hdr));
	gboolean found_a_copy = FALSE;
	gboolean found_a_copy_thoughts = FALSE;
	for (GList *l = a_hdr_children; l != NULL; l = l->next)
	{
		if (GTK_IS_BUTTON(l->data))
		{
			const gchar *lbl = gtk_button_get_label(GTK_BUTTON(l->data));
			if (lbl && strcmp(lbl, "Copy") == 0)
				found_a_copy = TRUE;
			if (lbl && strcmp(lbl, "Copy Thoughts") == 0)
				found_a_copy_thoughts = TRUE;
		}
	}
	g_list_free(a_hdr_children);
	g_assert_true(found_a_copy);
	g_assert_true(found_a_copy_thoughts);

	/* Test hide thoughts toggling */
	viewer->set_hide_thoughts(TRUE);
	viewer->set_hide_thoughts(FALSE);

	g_list_free(rows);
	viewer->clear();
	viewer->destroy();
}

static void test_gtk_viewer_focus_and_uncollapse_thoughts(void)
{
	AiSidekickViewer *viewer = fn_viewer_gtk_get();
	g_assert_nonnull(viewer);
	g_assert_nonnull(viewer->focus_message);

	GtkWidget *widget = viewer->create_widget();
	g_assert_nonnull(widget);

	/* Append AI message with thoughts */
	viewer->append_ai_placeholder("msg_1", "10:00:00pm", NULL);
	viewer->finalize_ai_message("msg_1", "<think>Detailed logical reasoning steps...</think>Answer here.", FALSE);

	/* Get list box and row */
	GtkWidget *child = gtk_bin_get_child(GTK_BIN(widget));
	GtkWidget *list_box = GTK_IS_VIEWPORT(child) ? gtk_bin_get_child(GTK_BIN(child)) : child;
	GList *rows = gtk_container_get_children(GTK_CONTAINER(list_box));
	g_assert_cmpint(g_list_length(rows), ==, 1);
	GtkWidget *ai_row = GTK_WIDGET(rows->data);

	/* Find thought expander */
	GtkWidget *content_box = (GtkWidget *)g_object_get_data(G_OBJECT(ai_row), "content-box");
	g_assert_nonnull(content_box);
	GList *cb_children = gtk_container_get_children(GTK_CONTAINER(content_box));
	GtkWidget *expander = NULL;
	for (GList *l = cb_children; l != NULL; l = l->next)
	{
		if (GTK_IS_EXPANDER(l->data))
		{
			expander = GTK_WIDGET(l->data);
			break;
		}
	}
	g_list_free(cb_children);
	g_assert_nonnull(expander);

	/* Initially thoughts must be collapsed */
	g_assert_false(gtk_expander_get_expanded(GTK_EXPANDER(expander)));

	/* Focus with uncollapse_thoughts = TRUE */
	viewer->focus_message("msg_1", TRUE);
	g_assert_true(gtk_expander_get_expanded(GTK_EXPANDER(expander)));
	g_assert_true(gtk_widget_get_visible(expander));

	g_list_free(rows);
	viewer->clear();
	viewer->destroy();
}

static void test_gtk_viewer_message_collapse_expand(void)
{
	AiSidekickViewer *viewer = fn_viewer_gtk_get();
	g_assert_nonnull(viewer);

	GtkWidget *widget = viewer->create_widget();
	g_assert_nonnull(widget);

	/* 1. Append multi-line User message */
	viewer->append_user_message("u_1", "First line of user message\nSecond line of user message\nThird line", FALSE, "10:00:00pm");

	/* 2. Append AI message with thoughts and multiple lines */
	viewer->append_ai_placeholder("a_1", "10:00:01pm", NULL);
	viewer->finalize_ai_message("a_1", "<think>Some inner thoughts\nline 2 of thoughts</think>First line of AI response\nSecond line of AI response\nThird line", FALSE);

	/* Get list box and rows */
	GtkWidget *child = gtk_bin_get_child(GTK_BIN(widget));
	GtkWidget *list_box = GTK_IS_VIEWPORT(child) ? gtk_bin_get_child(GTK_BIN(child)) : child;
	GList *rows = gtk_container_get_children(GTK_CONTAINER(list_box));
	g_assert_cmpint(g_list_length(rows), ==, 2);

	GtkWidget *u_row = GTK_WIDGET(rows->data);
	GtkWidget *a_row = GTK_WIDGET(rows->next->data);

	/* Check User message initial expanded state */
	GtkWidget *u_collapse_btn = (GtkWidget *)g_object_get_data(G_OBJECT(u_row), "collapse-btn");
	GtkWidget *u_body = (GtkWidget *)g_object_get_data(G_OBJECT(u_row), "body-widget");
	GtkWidget *u_collapsed_lbl = (GtkWidget *)g_object_get_data(G_OBJECT(u_row), "collapsed-label");
	g_assert_nonnull(u_collapse_btn);
	g_assert_nonnull(u_body);
	g_assert_nonnull(u_collapsed_lbl);

	g_assert_cmpstr(gtk_button_get_label(GTK_BUTTON(u_collapse_btn)), ==, "Collapse");
	g_assert_true(gtk_widget_get_visible(u_body));
	g_assert_false(gtk_widget_get_visible(u_collapsed_lbl));
	g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(u_collapsed_lbl)), ==, "First line of user message");

	/* Click Collapse on User message */
	gtk_button_clicked(GTK_BUTTON(u_collapse_btn));
	g_assert_cmpstr(gtk_button_get_label(GTK_BUTTON(u_collapse_btn)), ==, "Expand");
	g_assert_false(gtk_widget_get_visible(u_body));
	g_assert_true(gtk_widget_get_visible(u_collapsed_lbl));

	/* Click Expand on User message */
	gtk_button_clicked(GTK_BUTTON(u_collapse_btn));
	g_assert_cmpstr(gtk_button_get_label(GTK_BUTTON(u_collapse_btn)), ==, "Collapse");
	g_assert_true(gtk_widget_get_visible(u_body));
	g_assert_false(gtk_widget_get_visible(u_collapsed_lbl));

	/* Check AI message initial expanded state */
	GtkWidget *a_collapse_btn = (GtkWidget *)g_object_get_data(G_OBJECT(a_row), "collapse-btn");
	GtkWidget *a_content_box = (GtkWidget *)g_object_get_data(G_OBJECT(a_row), "body-widget");
	GtkWidget *a_collapsed_lbl = (GtkWidget *)g_object_get_data(G_OBJECT(a_row), "collapsed-label");
	g_assert_nonnull(a_collapse_btn);
	g_assert_nonnull(a_content_box);
	g_assert_nonnull(a_collapsed_lbl);

	g_assert_cmpstr(gtk_button_get_label(GTK_BUTTON(a_collapse_btn)), ==, "Collapse");
	g_assert_true(gtk_widget_get_visible(a_content_box));
	g_assert_false(gtk_widget_get_visible(a_collapsed_lbl));
	g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a_collapsed_lbl)), ==, "First line of AI response");

	/* Click Collapse on AI message */
	gtk_button_clicked(GTK_BUTTON(a_collapse_btn));
	g_assert_cmpstr(gtk_button_get_label(GTK_BUTTON(a_collapse_btn)), ==, "Expand");
	g_assert_false(gtk_widget_get_visible(a_content_box));
	g_assert_true(gtk_widget_get_visible(a_collapsed_lbl));

	/* Click Expand on AI message */
	gtk_button_clicked(GTK_BUTTON(a_collapse_btn));
	g_assert_cmpstr(gtk_button_get_label(GTK_BUTTON(a_collapse_btn)), ==, "Collapse");
	g_assert_true(gtk_widget_get_visible(a_content_box));
	g_assert_false(gtk_widget_get_visible(a_collapsed_lbl));

	g_list_free(rows);
	viewer->clear();
	viewer->destroy();
}

static void test_gtk_viewer_bulk_collapse_expand(void)
{
	AiSidekickViewer *viewer = fn_viewer_gtk_get();
	g_assert_nonnull(viewer);
	g_assert_nonnull(viewer->collapse_all_user);
	g_assert_nonnull(viewer->collapse_all_ai);
	g_assert_nonnull(viewer->collapse_all_thoughts);

	GtkWidget *widget = viewer->create_widget();
	g_assert_nonnull(widget);

	/* Append 2 User messages and 2 AI messages */
	viewer->append_user_message("u_1", "User 1 line 1\nline 2", FALSE, "10:00:00pm");
	viewer->append_ai_placeholder("a_1", "10:00:01pm", NULL);
	viewer->finalize_ai_message("a_1", "<think>Thought 1</think>AI 1 line 1\nline 2", FALSE);

	viewer->append_user_message("u_2", "User 2 line 1\nline 2", FALSE, "10:00:02pm");
	viewer->append_ai_placeholder("a_2", "10:00:03pm", NULL);
	viewer->finalize_ai_message("a_2", "<think>Thought 2</think>AI 2 line 1\nline 2", FALSE);

	GtkWidget *child = gtk_bin_get_child(GTK_BIN(widget));
	GtkWidget *list_box = GTK_IS_VIEWPORT(child) ? gtk_bin_get_child(GTK_BIN(child)) : child;
	GList *rows = gtk_container_get_children(GTK_CONTAINER(list_box));
	g_assert_cmpint(g_list_length(rows), ==, 4);

	GtkWidget *u1 = GTK_WIDGET(g_list_nth_data(rows, 0));
	GtkWidget *a1 = GTK_WIDGET(g_list_nth_data(rows, 1));
	GtkWidget *u2 = GTK_WIDGET(g_list_nth_data(rows, 2));
	GtkWidget *a2 = GTK_WIDGET(g_list_nth_data(rows, 3));

	/* Bulk collapse all User messages */
	viewer->collapse_all_user(TRUE);
	g_assert_cmpint(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(u1), "is-collapsed")), ==, 1);
	g_assert_cmpint(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(u2), "is-collapsed")), ==, 1);
	g_assert_cmpint(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(a1), "is-collapsed")), ==, 0);
	g_assert_cmpint(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(a2), "is-collapsed")), ==, 0);

	/* Bulk expand all User messages */
	viewer->collapse_all_user(FALSE);
	g_assert_cmpint(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(u1), "is-collapsed")), ==, 0);
	g_assert_cmpint(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(u2), "is-collapsed")), ==, 0);

	/* Bulk collapse all AI messages */
	viewer->collapse_all_ai(TRUE);
	g_assert_cmpint(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(a1), "is-collapsed")), ==, 1);
	g_assert_cmpint(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(a2), "is-collapsed")), ==, 1);
	g_assert_cmpint(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(u1), "is-collapsed")), ==, 0);
	g_assert_cmpint(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(u2), "is-collapsed")), ==, 0);

	/* Bulk expand all AI messages */
	viewer->collapse_all_ai(FALSE);
	g_assert_cmpint(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(a1), "is-collapsed")), ==, 0);
	g_assert_cmpint(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(a2), "is-collapsed")), ==, 0);

	/* Bulk collapse & expand thought blocks */
	viewer->collapse_all_thoughts(FALSE); /* Expand thoughts */
	GtkWidget *c1 = (GtkWidget *)g_object_get_data(G_OBJECT(a1), "content-box");
	GList *c1_children = gtk_container_get_children(GTK_CONTAINER(c1));
	GtkWidget *exp1 = NULL;
	for (GList *l = c1_children; l != NULL; l = l->next)
	{
		if (GTK_IS_EXPANDER(l->data))
		{
			exp1 = GTK_WIDGET(l->data);
			break;
		}
	}
	g_list_free(c1_children);
	g_assert_nonnull(exp1);
	g_assert_true(gtk_expander_get_expanded(GTK_EXPANDER(exp1)));

	viewer->collapse_all_thoughts(TRUE); /* Collapse thoughts */
	g_assert_false(gtk_expander_get_expanded(GTK_EXPANDER(exp1)));

	g_list_free(rows);
	viewer->clear();
	viewer->destroy();
}

static void test_gtk_viewer_get_user_messages_and_jump(void)
{
	AiSidekickViewer *viewer = fn_viewer_gtk_get();
	g_assert_nonnull(viewer);
	g_assert_nonnull(viewer->get_user_messages);

	GtkWidget *widget = viewer->create_widget();
	g_assert_nonnull(widget);

	/* Empty initially */
	GList *msgs0 = viewer->get_user_messages();
	g_assert_null(msgs0);

	/* Append 2 User messages and 1 AI message */
	viewer->append_user_message("u_1", "Short message", FALSE, "10:00:00pm");
	viewer->append_ai_placeholder("a_1", "10:00:01pm", NULL);
	viewer->finalize_ai_message("a_1", "AI response", FALSE);
	viewer->append_user_message("u_2", "This is a longer user message that exceeds thirty-six characters in total length", FALSE, "10:00:02pm");

	GList *msgs = viewer->get_user_messages();
	g_assert_cmpint(g_list_length(msgs), ==, 2);

	AiViewerUserMessage *m1 = (AiViewerUserMessage *)g_list_nth_data(msgs, 0);
	g_assert_cmpstr(m1->id_str, ==, "u_1");
	g_assert_cmpstr(m1->text, ==, "Short message");

	AiViewerUserMessage *m2 = (AiViewerUserMessage *)g_list_nth_data(msgs, 1);
	g_assert_cmpstr(m2->id_str, ==, "u_2");
	g_assert_cmpstr(m2->text, ==, "This is a longer user message that exceeds thirty-six characters in total length");

	if (fn_free_user_messages)
		fn_free_user_messages(msgs);

	/* Test jumping to message u_2 uncollapses if collapsed and adds ai-match-highlight */
	viewer->collapse_all_user(TRUE);

	GtkWidget *child = gtk_bin_get_child(GTK_BIN(widget));
	GtkWidget *list_box = GTK_IS_VIEWPORT(child) ? gtk_bin_get_child(GTK_BIN(child)) : child;
	GList *rows = gtk_container_get_children(GTK_CONTAINER(list_box));
	GtkWidget *u2_row = GTK_WIDGET(g_list_nth_data(rows, 2)); /* u1, a1, u2 */
	g_assert_cmpint(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(u2_row), "is-collapsed")), ==, 1);

	viewer->focus_message("u_2", FALSE);
	g_assert_cmpint(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(u2_row), "is-collapsed")), ==, 0);
	g_assert_true(gtk_style_context_has_class(gtk_widget_get_style_context(u2_row), "ai-match-highlight"));

	g_list_free(rows);
	viewer->clear();
	viewer->destroy();
}

static void test_gtk_viewer_role_sender_names(void)
{
	AiSidekickViewer *viewer = fn_viewer_gtk_get();
	g_assert_nonnull(viewer);
	g_assert_nonnull(viewer->update_message_sender_name);

	GtkWidget *widget = viewer->create_widget();
	g_assert_nonnull(widget);

	/* 1. Append message with explicit sender_name = "Error" */
	viewer->append_ai_placeholder("a_err_1", "10:00:00pm", "Error");
	viewer->finalize_ai_message("a_err_1", "Error message body", FALSE);

	/* 2. Append message with explicit sender_name = "System" */
	viewer->append_ai_placeholder("a_sys_1", "10:00:01pm", "System");
	viewer->finalize_ai_message("a_sys_1", "System message body", FALSE);

	/* 3. Append normal AI message, then dynamically update to "Error" */
	viewer->append_ai_placeholder("a_dyn_1", "10:00:02pm", "gpt-4o");
	viewer->update_message_sender_name("a_dyn_1", "Error");
	viewer->finalize_ai_message("a_dyn_1", "Dynamic error occurred", FALSE);

	/* 4. Append normal AI message, then dynamically update to "System" */
	viewer->append_ai_placeholder("a_dyn_2", "10:00:03pm", "gpt-4o");
	viewer->update_message_sender_name("a_dyn_2", "System");
	viewer->finalize_ai_message("a_dyn_2", "Dynamic system message", FALSE);

	GtkWidget *child = gtk_bin_get_child(GTK_BIN(widget));
	GtkWidget *list_box = GTK_IS_VIEWPORT(child) ? gtk_bin_get_child(GTK_BIN(child)) : child;
	GList *rows = gtk_container_get_children(GTK_CONTAINER(list_box));
	g_assert_cmpint(g_list_length(rows), ==, 4);

	GtkWidget *r_err = GTK_WIDGET(g_list_nth_data(rows, 0));
	GtkWidget *r_sys = GTK_WIDGET(g_list_nth_data(rows, 1));
	GtkWidget *r_dyn1 = GTK_WIDGET(g_list_nth_data(rows, 2));
	GtkWidget *r_dyn2 = GTK_WIDGET(g_list_nth_data(rows, 3));

	GtkWidget *lbl_err = (GtkWidget *)g_object_get_data(G_OBJECT(r_err), "role-label");
	GtkWidget *lbl_sys = (GtkWidget *)g_object_get_data(G_OBJECT(r_sys), "role-label");
	GtkWidget *lbl_dyn1 = (GtkWidget *)g_object_get_data(G_OBJECT(r_dyn1), "role-label");
	GtkWidget *lbl_dyn2 = (GtkWidget *)g_object_get_data(G_OBJECT(r_dyn2), "role-label");

	g_assert_nonnull(lbl_err);
	g_assert_nonnull(lbl_sys);
	g_assert_nonnull(lbl_dyn1);
	g_assert_nonnull(lbl_dyn2);

	g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(lbl_err)), ==, "Error");
	g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(lbl_sys)), ==, "System");
	g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(lbl_dyn1)), ==, "Error");
	g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(lbl_dyn2)), ==, "System");

	g_list_free(rows);
	viewer->clear();
	viewer->destroy();
}

int main(int argc, char *argv[])
{
	gtk_init(&argc, &argv);
	init_symbols();
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/gtk_viewer/math_detection", test_math_detection);
	g_test_add_func("/gtk_viewer/math_normalization", test_math_normalization);
	g_test_add_func("/gtk_viewer/thought_math_normalization", test_thought_math_normalization);
	g_test_add_func("/gtk_viewer/pango_markdown", test_pango_markdown_conversion);
	g_test_add_func("/gtk_viewer/html_document_render", test_html_document_render);
	g_test_add_func("/gtk_viewer/html_conversation_render", test_html_conversation_render);
	g_test_add_func("/gtk_viewer/markdown_conversation_render", test_markdown_conversation_render);
	g_test_add_func("/gtk_viewer/lifecycle", test_gtk_viewer_lifecycle);
	g_test_add_func("/gtk_viewer/queued_response_placement", test_gtk_viewer_queued_response_placement);
	g_test_add_func("/gtk_viewer/copy_buttons_and_hide_thoughts", test_gtk_viewer_copy_buttons_and_hide_thoughts);
	g_test_add_func("/gtk_viewer/focus_and_uncollapse_thoughts", test_gtk_viewer_focus_and_uncollapse_thoughts);
	g_test_add_func("/gtk_viewer/message_collapse_expand", test_gtk_viewer_message_collapse_expand);
	g_test_add_func("/gtk_viewer/bulk_collapse_expand", test_gtk_viewer_bulk_collapse_expand);
	g_test_add_func("/gtk_viewer/get_user_messages_and_jump", test_gtk_viewer_get_user_messages_and_jump);
	g_test_add_func("/gtk_viewer/role_sender_names", test_gtk_viewer_role_sender_names);

	return g_test_run();
}
