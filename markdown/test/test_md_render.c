/*
 * test_md_render.c - Tests of md_render_html() and the math protection,
 * with cmark-gfm.  The #ifndef MD_PARSER_PEG parts are left from when the
 * tests also ran with peg-markdown (make check-peg, no longer maintained):
 * new tests need none.
 */

#include <stdlib.h>
#include <string.h>
#include <glib.h>

#include "math_protect.h"
#include "md_render.h"

/* The HTML of 'md', with a plain $ for the dollars that are no math (see
 * test_dollars()) */
static gchar *render(const gchar *md, MdRenderFlags flags)
{
	gchar *html = md_render_html(md, flags);
	gchar **parts;

	g_assert_nonnull(html);
	parts = g_strsplit(html, "<span>$</span>", -1);
	g_free(html);
	html = g_strjoinv("$", parts);
	g_strfreev(parts);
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

/* Findings of the review: math must not run over blocks, HTML or URLs */
static void test_math_boundaries(void)
{
	gchar *html, *md;
	GString *big;
	gint64 t;
	gint n;

	/* Not from one list item into the next */
	html = render("- Price: $5\n- Formula: $p = 5$\n", 0);
	assert_has(html, "Price: $5</li>");
	assert_has(html, "$p = 5$");
	g_free(html);

	/* Not from one table row into the next, nor over a cell */
	html = render("| A | B |\n|---|---|\n| a | $5 |\n| b | $x$ |\n", 0);
	assert_has(html, "$5</td>");
	assert_has(html, "$x$</td>");
	g_free(html);

	/* Not from a heading into the next line */
	html = render("# Costs $5\nSome text $x$ here\n", 0);
	assert_has(html, "Costs $5</h1>");
	assert_has(html, "Some text $x$ here");
	g_free(html);

	/* Not in raw HTML */
	html = render("<script>\n$(\".a\").click(function () { $(\".b\").hide(); });\n</script>\n\n"
		"<!-- $a$ -->\n", 0);
	assert_has(html, "$(\".a\").click(function () { $(\".b\").hide(); });");
	assert_has(html, "<!-- $a$ -->");
	g_free(html);

	/* Not in URLs */
	html = render("[q](https://g.example/m?$select=s&$top=5) and https://g.example/n?$a=1&$b=2\n", 0);
	assert_not_has(html, "%EE%80");
	assert_has(html, "$select=s&amp;$top=5");
	assert_has(html, "$a=1&amp;$b=2");
	g_free(html);

	/* But next to HTML-like text */
	html = render("$x<y$ and $a>b$\n", 0);
	assert_has(html, "$x&lt;y$");
	assert_has(html, "$a&gt;b$");
	g_free(html);

	/* Escaped brackets are no math, TeX in brackets is; \( \) is math */
	html = render("See \\[1\\] and \\[a_1\\], \\(n\\) and \\(O(n)\\).\n", 0);
	assert_has(html, "See [1] and \\[a_1\\], \\(n\\) and \\(O(n)\\).");
	g_free(html);

	/* In a block quote, the math leaves the markers out */
	html = render("> $$\n> f(x) = 1\n> $$\n", 0);
	assert_has(html, "<blockquote");
	assert_has(html, "$$\nf(x) = 1\n$$");
	assert_not_has(html, "&gt; f(x)");
	g_free(html);

	/* "<" and ">" in math are no HTML tags (CommonMark's syntax, HTML
	 * element names), nor is an apostrophe after one a quoted value */
	html = render("$$\nf(x) = \\begin{cases} 1 & x<a \\\\ 0 & x>b \\end{cases}\n$$\n", 0);
	assert_has(html, "x&lt;a \\\\ 0 &amp; x&gt;b");
	g_free(html);
	html = render("$<x>$ and $<E>$, $S = \\{ x : a<x \\le b, x>c \\}$\n", 0);
	assert_has(html, "$&lt;x&gt;$ and $&lt;E&gt;$, $S = \\{ x : a&lt;x \\le b, x&gt;c \\}$");
	g_free(html);
	html = render("For n <k it's simple: $a*b*c$ holds.\n\nHere's why: x > 0.\n", 0);
	assert_has(html, "$a*b*c$");
	g_free(html);
	/* But a $ in a tag is no math */
	html = render("<a href=\"?$x=1\">a</a> and <img alt='$5' src=x.png> $y*z*w$\n", 0);
	assert_has(html, "<a href=\"?$x=1\">");
	assert_has(html, "<img alt='$5' src=x.png>");
	assert_has(html, "$y*z*w$");
	g_free(html);

	/* Raw HTML blocks start a line, an inline comment ends in its paragraph */
	html = render("Use the <pre> tag, or <div>.\n\nThen $a*b*c$ math.\n", 0);
	assert_has(html, "$a*b*c$");
	g_free(html);
	/* Inline elements of raw text are no Markdown (nor math) */
	html = md_render_html("<div id=\"p\"></div><script>$(\"#p\").text(\"$5\");</script> and "
		"<textarea>Price: $5</textarea>\n", 0);
	assert_has(html, "<script>$(\"#p\").text(\"$5\");</script>");
	assert_has(html, "<textarea>Price: $5</textarea>");
	g_free(html);
	html = render("Text <!-- no end\n\nThen $a*b*c$ math.\n", 0);
	assert_has(html, "$a*b*c$");
	g_free(html);

	/* Lines starting with | are no table rows without a delimiter row */
	html = render("$$\n|a+b| \\le |a| + |b| \\\\\n|a*b| = |a|*|b|\n$$\n", 0);
	assert_has(html, "$$\n|a+b| \\le |a| + |b| \\\\\n|a*b| = |a|*|b|\n$$");
	g_free(html);
	html = render("\\[\n|x| \\le \\{1\\}\n\\]\n", 0);
	assert_has(html, "\\[\n|x| \\le \\{1\\}\n\\]");
	g_free(html);
	/* Tables without leading pipes, after a paragraph */
	html = render("Tea | Price\n---|---\nTea | $5\nMath | $x^2 \\{1\\}$\n", 0);
	assert_has(html, "<td>$5</td>");
	assert_has(html, "<td>$x^2 \\{1\\}$</td>");
	assert_not_has(html, "\xee\x80");
	g_free(html);
	html = render("Some text $x\n| a | b |\n|---|---|\n| $y | z$ |\n", 0);
	assert_has(html, "<p>Some text $x</p>");
	assert_has(html, "<td>$y</td>");
	g_free(html);

	/* Inline math goes on in its block quote, not over a blank line in it */
	html = render("> The energy is $E = \\{m\\}\n> c^2$ here.\n", 0);
	assert_has(html, "$E = \\{m\\}\nc^2$");
	g_free(html);
	html = render("> a $x*y\n>\n> z*w$\n", 0);
	assert_not_has(html, "$x*y\n");
	g_free(html);
	/* Quotes in list items */
	html = render("1.  item\n\n    > $$\n    > x \\{y\\}\n    > $$\n", 0);
	assert_has(html, "$$\nx \\{y\\}\n$$");
	g_free(html);

	/* Not into a setext heading underline */
	html = render("Prices in $US\n---\nThe total is 5$.\n", 0);
	assert_has(html, "<h2>Prices in $US</h2>");
	g_free(html);

	/* A footnote definition is no link reference definition */
	html = render("Text[^1].\n\n[^1]: $a*b*c$ is the product.\n", 0);
	assert_has(html, "$a*b*c$ is the product.");
	g_free(html);

	/* Bare URLs after punctuation (as cmark-gfm links them) */
	html = render("Call \"https://g.example/u?$select=a&$top=5\", URL:https://g.example/v?$b=1\n", 0);
	assert_not_has(html, "%EE%80");
	assert_has(html, "https://g.example/u?$select=a&amp;$top=5");
#ifndef MD_PARSER_PEG
	assert_has(html, "href=\"https://g.example/u?$select=a&amp;$top=5\"");
	assert_has(html, "href=\"https://g.example/v?$b=1\"");
#endif
	g_free(html);

	/* "](" in math is no link */
	html = render("Transform $\\mathcal{F}[f](\\xi) = a_1 * b_2$, $E[X](t)$.\n", 0);
	assert_has(html, "$\\mathcal{F}[f](\\xi) = a_1 * b_2$, $E[X](t)$");
	g_free(html);

	/* In a table, \| is | in math too (GFM unescapes it in cells) */
	html = render("| A | B |\n|---|---|\n| $\\|x\\| = 1$ | \\|y\\| |\n", 0);
	assert_has(html, "<td>$|x| = 1$</td>");
	g_free(html);

	/* No reference definition with text after it */
	html = render("[Definition]: $a*b*c$ is the product.\n", 0);
	assert_has(html, "$a*b*c$ is the product.");
	g_free(html);

	/* A heading in a list item ends the math; a footnote definition
	 * interrupts it */
	html = render("1. ### Cost: $5 per unit\n   The total is $x$.\n", 0);
	assert_has(html, "Cost: $5 per unit</h3>");
	assert_not_has(html, "\xee\x80");
	g_free(html);
	html = render("The fee is $5 per month.\n[^1]: See the $x$ formula.\n\nText[^1].\n", 0);
	assert_has(html, "See the $x$ formula.");
	g_free(html);

	/* Quote markers the parser takes for text (lazy lines) */
	html = render("> Some $a_1\n    > b_2$ here\n\npara\n    > a $x\n\t> y$ b\n", 0);
	assert_not_has(html, "\xee\x80");
	assert_has(html, "$a_1\nb_2$");
	assert_has(html, "$x\ny$");
	g_free(html);

	/* Math in "[label]: ..." does not make a reference definition */
	html = render("[1]: $E = mc^2$\n[2]: $F = m a$\n\n- [Answer]: $x = 5$\n", 0);
	assert_has(html, "[1]: $E = mc^2$");
	assert_has(html, "[2]: $F = m a$");
	assert_has(html, "[Answer]: $x = 5$");
	assert_not_has(html, "\xee\x80");
	assert_not_has(html, "%EE%80");
	g_free(html);

	/* ... also after a task list check box, or as the destination on the
	 * next line */
	html = render("- [x] [Step 1]: $a + b = 3$\n- [ ] [Step 2]: $c = 4$\n\n"
		"[Solution]:\n$x = 5$\n\n[Result]:\n$$\nx = \\frac{1}{2}\n$$\n", 0);
	assert_has(html, "[Step 1]: $a + b = 3$");
	assert_has(html, "[Step 2]: $c = 4$");
	assert_has(html, "$x = 5$");
	assert_has(html, "$$\nx = \\frac{1}{2}\n$$");
	assert_not_has(html, "\xee\x80");
	g_free(html);

	/* A code fence on a list item line is code (peg-markdown does not
	 * know it) */
	html = render("- ```bash\n  x=$a\n  y=$b\n  ```\n- Next\n\nEnd.\n", 0);
#ifndef MD_PARSER_PEG
	assert_has(html, "x=$a\ny=$b");
	assert_has(html, "<li>Next</li>");
	assert_has(html, "<p>End.</p>");
#endif
	assert_not_has(html, "\xee\x80");
	g_free(html);

	/* A table in a quote ends with the quote */
	html = render("> | a | b |\n> |---|---|\n> | 1 | 2 |\n\nThe norm $\\|v\\|$ here.\n"
		"\n> | a | b |\n> |---|---|\n> | 1 | 2 |\nThe norm $\\|w\\|$ here.\n", 0);
	assert_has(html, "$\\|v\\|$");
	assert_has(html, "$\\|w\\|$");
	g_free(html);

	/* A quote that starts on a list item line */
	html = render("- > $$\n  > x_1 *a* b_2\n  > $$\n", 0);
	assert_has(html, "$$\nx_1 *a* b_2\n$$");
	g_free(html);

	/* A | in the math of a header row; a URL in a cell */
	html = render("| Outcome | Payoff | $P(W|S)$ |\n|---|---|---|\n| Win | $100 | 0.6 |\n"
		"| Lose | $0 | $1 - p$ |\n", 0);
	assert_not_has(html, "\xee\x80");
	assert_not_has(html, "$100 | 0.6");
#ifndef MD_PARSER_PEG
	assert_has(html, "<td>$100</td>");
	assert_has(html, "<td>$1 - p$</td>");
#endif
	g_free(html);
	html = render("|Site|Cost|Formula|\n|---|---|---|\n|https://example.com|5|$a_1*b_2*c_3$|\n", 0);
	assert_has(html, "$a_1*b_2*c_3$");
	g_free(html);

	/* Line ends of old Mac files */
	html = render("Para $a_1 *b*\r\rc_2$ end\n", 0);
	assert_has(html, "<em>b</em>");
	g_free(html);

	/* Emphasis next to math, as next to its delimiters, or as next to a
	 * letter where there is one beyond the emphasis */
	html = render("解得**$x=3$**。其中**$\\alpha$**为学习率\n\n价格为**$99**/月\n\n删除~~$x$~~了\n", 0);
	assert_has(html, "解得<strong>$x=3$</strong>。");
	assert_has(html, "其中<strong>$\\alpha$</strong>为学习率");
	assert_has(html, "价格为<strong>$99</strong>/月");
#ifndef MD_PARSER_PEG
	assert_has(html, "删除<del>$x$</del>了");
#endif
	g_free(html);
#ifndef MD_PARSER_PEG
	html = render("Since $A$'s determinant is nonzero, it's invertible.\n", MD_RENDER_SMART);
	assert_has(html, "$A$\xe2\x80\x99s determinant");
	g_free(html);
#endif

	/* A single ~ or * next to math or a price is an operator, _ emphasis
	 * works next to math */
	html = render("其中 i 取 1~$n$，j 取 1~$m$。\n\n价格区间：$5~$10，促销价 $3~$4。\n\n"
		"Compute 2*$x$ + 3*$y$, $x$*2 + $y$*3.\n\n_Note_$x$ holds, $y$__唯一__。\n", 0);
	assert_not_has(html, "<del>");
	assert_has(html, "1~$n$，j 取 1~$m$。");
#ifndef MD_PARSER_PEG
	/* (peg-markdown has rules of its own for emphasis) */
	assert_not_has(html, "<em>$");
	assert_has(html, "Compute 2*$x$ + 3*$y$, $x$*2 + $y$*3.");
	assert_has(html, "<em>Note</em>$x$ holds, $y$<strong>唯一</strong>。");
#endif
	g_free(html);

	/* Smart quotes next to math: open before it, " after it before text
	 * opens, ' after it is an apostrophe */
#ifndef MD_PARSER_PEG
	html = render("The loss (called \"$L$\") is set, as $x$ is \"large\" when $x$\"足够大\"时。\n", MD_RENDER_SMART);
	assert_has(html, "(called \xe2\x80\x9c$L$\xe2\x80\x9d)");
	assert_has(html, "$x$\xe2\x80\x9c足够大\xe2\x80\x9d时");
	g_free(html);
	/* ... a " after math closes a quote open before */
	html = render("称为\"$\\sigma$\"代数，设\"$x$\"足够大，所谓\"正交矩阵$Q$\"是指\n", MD_RENDER_SMART);
	/* (After a letter, a " cannot open: as without the math) */
	assert_has(html, "$\\sigma$\xe2\x80\x9d代数");
	assert_has(html, "$x$\xe2\x80\x9d足够大");
	assert_has(html, "正交矩阵$Q$\xe2\x80\x9d是指");
	g_free(html);
#endif

	/* Math right after a link */
	html = render("参见[文档](https://example.com)$x$是变量，[维基百科](https://zh.wikipedia.org/wiki/数列)"
		"数列$\\{a_n\\}$满足。See [the docs](https://example.com/docs)$\\{x\\}$ here.\n", 0);
	assert_has(html, "</a>$x$是变量");
	assert_has(html, "数列$\\{a_n\\}$满足");
	assert_has(html, "</a>$\\{x\\}$ here.");
	g_free(html);

	/* Math does not go over a link */
	html = render("* http \\[[RFC 2616](http://www.ietf.org/rfc/rfc2616.txt)\\] and \\[[1](#ref-1)\\]\n\n"
		"月费$9.99，参见[说明](https://example.com/plan)。设$n$为月数，总价为$9.99n$。\n", 0);
	assert_has(html, "http [<a href=\"http://www.ietf.org/rfc/rfc2616.txt\">RFC 2616</a>] and [<a href=\"#ref-1\">1</a>]");
	assert_has(html, "<a href=\"https://example.com/plan\">说明</a>。设$n$为月数，总价为$9.99n$。");
	g_free(html);

	/* ... nor over a local link; links only in escaped brackets are no
	 * math, TeX like a link is */
	html = render("月费$9.99，参见[说明](#plan)。设$n$为月数，总价为$9.99n$。\n\n"
		"\\[Deprecated: use [the new API](#new-api) instead\\]\n\n"
		"\\[ [X, Y](f) = X(Y(f)) - Y(X(f)) \\] and \\[ [T_a f](x) = f(x - a) \\], $[0,1](x)$\n", 0);
	assert_has(html, "<a href=\"#plan\">说明</a>。设$n$为月数");
	assert_has(html, "[Deprecated: use <a href=\"#new-api\">the new API</a> instead]");
	assert_has(html, "\\[ [X, Y](f) = X(Y(f)) - Y(X(f)) \\] and \\[ [T_a f](x) = f(x - a) \\], $[0,1](x)$");
	g_free(html);

	/* A $ starting emphasis or a link's text opens math */
	html = render("If each item costs $3, then for **$n$ items** the total is **$3n$**.\n\n"
		"A plan costs $20 and covers [$k$ users](#plans).\n\n每件$3，**$n$件**共**$3n$**元。\n\n"
		"French $]0,1[$ intervals.\n", 0);
	assert_has(html, "for <strong>$n$ items</strong> the total is <strong>$3n$</strong>.");
	assert_has(html, "covers <a href=\"#plans\">$k$ users</a>.");
	assert_has(html, "<strong>$n$件</strong>共<strong>$3n$</strong>元");
	assert_has(html, "French $]0,1[$ intervals.");
	g_free(html);

	/* Escaped brackets in escaped brackets, links only, local links; TeX
	 * in parentheses after brackets */
	html = render("An internal \\[\\[Prototype\\]\\] slot.\n\n\\[[Prev](/docs/a) - [Next](next)\\]\n\n"
		"月费$9.99，参见[说明](/docs/plan)。设$n$为月数。\n\n\\[ F[f](\\omega) \\] and $[g](h.x)$\n", 0);
	assert_has(html, "An internal [[Prototype]] slot.");
	assert_has(html, "[<a href=\"/docs/a\">Prev</a> - <a href=\"next\">Next</a>]");
	assert_has(html, "<a href=\"/docs/plan\">说明</a>。设$n$为月数");
	assert_has(html, "\\[ F[f](\\omega) \\] and $[g](h.x)$");
	g_free(html);

	/* ... not a * in TeX */
	html = render("The optimal policy $\\pi^*$ is greedy with respect to $Q^*$.\n\n"
		"其中$x^*$为最优解，$\\lambda$为对应的拉格朗日乘子，$f(x)$为目标函数。\n\n"
		"Let $*$ be an operation, $\\|X\\|_*$ a norm, $\\mathcal{F}_*$, $(ab)*$, 0.91$^*$.\n", 0);
	assert_has(html, "The optimal policy $\\pi^*$ is greedy with respect to $Q^*$.");
	assert_has(html, "其中$x^*$为最优解，$\\lambda$为对应的拉格朗日乘子，$f(x)$为目标函数。");
	assert_has(html, "Let $*$ be an operation, $\\|X\\|_*$ a norm, $\\mathcal{F}_*$, $(ab)*$, 0.91$^*$.");
	g_free(html);

	/* ... nor a * after a space in TeX; prices in emphasis end with it */
	html = render("A space $X$ is contractible if $X \\simeq *$; the map $X \\to *$ is one.\n\n"
		"若$X \\simeq *$（可缩），则$\\pi_n(X)=0$成立。\n\n"
		"Revenue: $1.2M → **$1.5M**（增长$25\\%$），利润率$m=\\frac{P}{R}$。\n\n"
		"成本从 $2 降到 *$1.5*，降幅为$25\\%$。股价：**$180**，市盈率$P/E=25$。\n\n"
		"每件$3(含税)**$n$件**共**$3n$**元。\n", 0);
	assert_has(html, "contractible if $X \\simeq *$; the map $X \\to *$ is one.");
	assert_has(html, "若$X \\simeq *$（可缩），则$\\pi_n(X)=0$成立。");
	assert_has(html, "<strong>$1.5M</strong>（增长$25\\%$），利润率$m=\\frac{P}{R}$。");
	assert_has(html, "<em>$1.5</em>，降幅为$25\\%$。股价：<strong>$180</strong>，市盈率$P/E=25$。");
	assert_has(html, "<strong>$n$件</strong>共<strong>$3n$</strong>元");
	g_free(html);
	/* ... but TeX-like text after a price does not make bold math close it */
	html = render("If you invest $1,000 at r = 5% for **$n$ years**, the value is $1000(1.05)^n$.\n\n"
		"初始资金 $1000，年利率 r = 5%，**$n$ 年**后本息为 $1000(1+r)^n$。\n\n"
		"Budget $500/month, x = seats, so *$x$* seats; price $5 (x = 5), see [$x$](#eq).\n\n"
		"Then $V^**$ and $\\Omega X \\to *$.\n", 0);
	assert_has(html, "for <strong>$n$ years</strong>, the value is $1000(1.05)^n$.");
	assert_has(html, "<strong>$n$ 年</strong>后本息为 $1000(1+r)^n$。");
	assert_has(html, "so <em>$x$</em> seats");
	assert_has(html, "see <a href=\"#eq\">$x$</a>.");
	assert_has(html, "Then $V^**$ and $\\Omega X \\to *$.");
	g_free(html);
	/* ... nor italic math starting with a sign; a tilde range ends emphasis */
	html = render("A share costs $20 and the return is r = 5%; the loss is *$-20$* at worst.\n\n"
		"每月费用约 ~$5~10，共$n$个月，总计约$5n$到$10n$美元。\n", 0);
	assert_has(html, "the loss is <em>$-20$</em> at worst.");
	assert_has(html, "共$n$个月，总计约$5n$到$10n$美元。");
	g_free(html);
	/* ... nor a later $*$ make TeX ending in a star no math */
	html = render("Let $X \\to *$ be the unique map; it satisfies ($*$).\n\n"
		"设$c: X \\to *$为常值映射，$*$为单点空间。\n\nLet $X \\to *$\\\nnext line.\n", 0);
	assert_has(html, "Let $X \\to *$ be the unique map; it satisfies ($*$).");
	assert_has(html, "设$c: X \\to *$为常值映射，$*$为单点空间。");
#ifndef MD_PARSER_PEG
	assert_has(html, "Let $X \\to *$<br />");
#endif
	g_free(html);
	html = render("设$c: X \\to *$为常值映射，$* \\to X$为基点的包含，$*^n$为其幂。\n\n"
		"A share costs $20 and the return is r = 5%; the loss is *$-20$*(at worst).\n\n"
		"Invest $1,000 at r = 5% for a year; the loss is *$-20$*\\\nat worst.\n", 0);
	assert_has(html, "设$c: X \\to *$为常值映射，$* \\to X$为基点的包含，$*^n$为其幂。");
	assert_has(html, "the loss is <em>$-20$</em>(at worst).");
#ifndef MD_PARSER_PEG
	assert_has(html, "the loss is <em>$-20$</em><br />");
#endif
	g_free(html);
	html = render("A share costs $20 and the return is r = 5%; the loss is *$-20$* per share ($n$ shares).\n\n"
		"股价为$20，收益率r = 5%，最坏情况：*$-20$*，即每股亏损$20$元。\n\n"
		"The loss is r = 5% of $20, *$-20$* (about US$15 after tax).\n", 0);
	assert_has(html, "the loss is <em>$-20$</em> per share ($n$ shares).");
	assert_has(html, "最坏情况：<em>$-20$</em>，即每股亏损$20$元。");
	assert_has(html, "<em>$-20$</em> (about US");
	g_free(html);
	html = render("A share costs $20 and the return is r = 5%; the loss is *$-20$* per share, about R$ 100.\n\n"
		"It costs 20$, the return is r = 5%, the loss is *$-20$* per share (15$ after tax).\n\n"
		"A share costs $20 and the return is r = 5%; the loss is __*$-20$*__ per share.\n", 0);
	assert_has(html, "the loss is <em>$-20$</em> per share, about R");
	assert_has(html, "the loss is <em>$-20$</em> per share (15");
	assert_has(html, "the loss is <strong><em>$-20$</em></strong> per share.");
	g_free(html);
	html = render("A share costs $20 and r = 5%; the loss is __*$-20$*__ per share, about R$ 100.\n\n"
		"A share costs $20 and the return is r = 5%; the loss is *$-20$*[^1] per share, about R$ 100.\n\n"
		"[^1]: Before tax.\n\n**终对象**：**$X \\to *$**；**$* = e$**。\n\n设$X \\to *$，其中$* = p$。\n", 0);
	assert_has(html, "the loss is <strong><em>$-20$</em></strong> per share, about R");
	assert_has(html, "the loss is <em>$-20$</em><sup");
	assert_has(html, "<strong>$X \\to *$</strong>；<strong>$* = e$</strong>。");
	assert_has(html, "设$X \\to *$，其中$* = p$。");
	g_free(html);
	html = render("股价 $20，市盈率 = 15。昨晚气温为 *$-5°$*。\n\n"
		"A share costs $20 and r = 5%; the loss is *$α$* per share, the terms *$-1, -2, ...$* in order.\n\n"
		"A share costs $20 and r = 5%; the loss is *$-20$*[^loss_1] per share, about R$ 100.\n\n"
		"[^loss_1]: Before tax.\n", 0);
	assert_has(html, "昨晚气温为 <em>$-5°$</em>。");
	assert_has(html, "the loss is <em>$α$</em> per share, the terms <em>$-1, -2, ...$</em> in order.");
	assert_has(html, "the loss is <em>$-20$</em><sup");
	g_free(html);
	/* Math starting with a star after an opening quote, a no-break space or
	 * a tie */
	html = render("**$X \\to *$**；记“$* = e$”为单位元。\n\n"
		"Soit $f\\colon X \\to *$, et notons «\xc2\xa0$* = p$\xc2\xa0» le point de base.\n\n"
		"Let $c\\colon X \\to *$, and fix the base point~$* = p$ of $X$.\n", 0);
	assert_has(html, "<strong>$X \\to *$</strong>；记“$* = e$”为单位元。");
	assert_has(html, "Soit $f\\colon X \\to *$, et notons «\xc2\xa0$* = p$\xc2\xa0» le point de base.");
	assert_has(html, "fix the base point~$* = p$ of $X$.");
	assert_not_has(html, "<em>");
	g_free(html);
	/* A tilde range before a hard line break */
#ifndef MD_PARSER_PEG
	html = render("Plans cost ~$5~10\\\nper seat ($n$ seats).\n", 0);
	assert_has(html, "per seat ($n$ seats).");
	g_free(html);
#endif
	/* TeX ties before numbers and escapes in emphasized math */
	html = render("About ~$1~000$ users.\n\nOn it, i.e.~$[0,~1]$, $f$ is smooth.\n\n"
		"Growth ~$5~\\%$ a year, $g$ the rate.\n", 0);
	assert_has(html, "About ~$1~000$ users.");
	assert_has(html, "i.e.~$[0,~1]$, $f$ is smooth.");
	assert_has(html, "Growth ~$5~\\%$ a year, $g$ the rate.");
	g_free(html);
	/* TeX ties, subscripts and operators in emphasized math */
#ifndef MD_PARSER_PEG
	html = render("The mass is ~$10~\\mathrm{kg}$ here, *$f*g$* is smooth, _$x_\\infty$_ is.\n", 0);
	assert_has(html, "~$10~\\mathrm{kg}$ here, <em>$f*g$</em> is smooth, <em>$x_\\infty$</em> is.");
	g_free(html);
#endif
	/* \$ and \# in brackets are Markdown's escapes, \$ before a number TeX's */
	html = render("Revenue \\[\\$M\\] grew; ticket \\[\\#123\\] fixed; \\[ \\$120 \\]\n", 0);
#ifndef MD_PARSER_PEG
	assert_has(html, "Revenue [$M] grew; ticket [#123] fixed; \\[ \\$120 \\]");
#endif
	g_free(html);

	/* TeX in brackets: escapes of TeX; link destinations of words are no
	 * TeX, of math are */
	html = render("\\[ 12.5\\% \\] and \\[ \\$120 \\]\n\nNote \\[see [the setup guide](getting-started) first\\] here, "
		"\\[ y[n](k-1) \\]\n", 0);
	assert_has(html, "\\[ 12.5\\% \\] and \\[ \\$120 \\]");
	assert_has(html, "Note [see <a href=\"getting-started\">the setup guide</a> first] here, \\[ y[n](k-1) \\]");
	g_free(html);

	/* A single * on both sides of math is emphasis */
#ifndef MD_PARSER_PEG
	html = render("the *$n$*th term\n", 0);
	assert_has(html, "the <em>$n$</em>th term");
	g_free(html);
#endif

	/* Math in CJK text the parser links after a URL stays for MathJax */
	html = md_render_html("参考https://zh.wikipedia.org/wiki/勾股定理，其中$a^2+b^2=c^2$成立。\n", 0);
	assert_has(html, "其中$a^2+b^2=c^2$成立");
	g_free(html);

	/* Escaped brackets around a letter are brackets */
	html = render("Back below the threshold\\[s\\] exceeded; Press \\[Q\\] to quit.\n", 0);
	assert_has(html, "threshold[s] exceeded; Press [Q] to quit.");
	g_free(html);

	/* A table in a list item ends with it */
	html = render("1. Probabilities:\n   | Event | P |\n   |-------|---|\n   | A     | 0.3 |\n"
		"Hence $P(A|B) = 0.5$ and $\\|x\\| < 1$.\n", 0);
	assert_has(html, "$P(A|B) = 0.5$ and $\\|x\\| &lt; 1$.");
	g_free(html);

	/* An inline <svg> ends with its paragraph (in the page) */
	html = render("Draw it with an inline <svg> element.\n\nThe matrix $\\begin{pmatrix} a & b \\\\ c & d \\end{pmatrix}$.\n", 0);
	assert_has(html, "$\\begin{pmatrix} a &amp; b \\\\ c &amp; d \\end{pmatrix}$");
	g_free(html);

	/* Emphasis next to math, as next to its delimiters */
	html = render("**（1）**$f(x)=x^2$ 的导数，**解：**$x = 2$，**Step 1.**\\(x = 2\\)，$a$**(b)**，**Total:**$5\n", 0);
	assert_has(html, "<strong>（1）</strong>$f(x)=x^2$");
	assert_has(html, "<strong>解：</strong>$x = 2$");
	assert_has(html, "<strong>Step 1.</strong>\\(x = 2\\)");
	assert_has(html, "$a$<strong>(b)</strong>");
	assert_has(html, "<strong>Total:</strong>$5");
	g_free(html);

	/* A table indented more than its rows */
	html = render("  | a | b |\n  |---|---|\n| $\\|x\\|$ | 2 |\n", 0);
#ifndef MD_PARSER_PEG
	assert_has(html, "<td>$|x|$</td>");
#endif
	g_free(html);

	/* Linear: many $ that close nothing */
	big = g_string_new(NULL);
	for (n = 0; n < 20000; n++)
		g_string_append_printf(big, "- costs $%d now\n", n);
	md = g_string_free(big, FALSE);
	t = g_get_monotonic_time();
	html = render(md, 0);
	g_assert_cmpint(g_get_monotonic_time() - t, <, 3 * G_USEC_PER_SEC);
	assert_has(html, "costs $19999 now");
	g_free(html);
	g_free(md);

	/* Linear: unclosed tags, comments and links in a paragraph, escaped
	 * "](", lines starting with [, long indentation (the protection only:
	 * peg-markdown is slow there) */
	big = g_string_new(NULL);
	for (n = 0; n < 20000; n++)
		g_string_append(big, "<a title=\"x <!-- [y](z $5 ");
	g_string_append(big, "\n\n$ ](");
	for (n = 0; n < 20000; n++)
		g_string_append(big, "\\](");
	g_string_append(big, "\n\n");
	for (n = 0; n < 20000; n++)
		g_string_append(big, "[a $b\n");
	g_string_append(big, "\n$ a\n");
	for (n = 0; n < 50000; n++)
		g_string_append_c(big, ' ');
	for (n = 0; n < 20000; n++)
		g_string_append(big, "[<$a$");
	md = g_string_free(big, FALSE);
	{
		GPtrArray *maths = g_ptr_array_new_with_free_func(g_free);

		t = g_get_monotonic_time();
		html = markdown_protect_math(md, maths);
		g_assert_cmpint(g_get_monotonic_time() - t, <, G_USEC_PER_SEC);
		g_ptr_array_unref(maths);
	}
	g_free(html);
	g_free(md);
}

/* Dollars that are no math (prices, \$) are not for MathJax either, which
 * pairs any two $: they are in a span of their own */
static void test_dollars(void)
{
	gchar *html;

	html = md_render_html("Lunch costs $5 and dinner $10.\n\nA \\$5 fee applies when $x > 0$.\n", 0);
	assert_has(html, "Lunch costs <span>$</span>5 and dinner <span>$</span>10.");
#ifndef MD_PARSER_PEG
	/* (peg-markdown does not escape $) */
	assert_has(html, "A <span>$</span>5 fee applies when $x &gt; 0$.");
#endif
	g_free(html);

	/* A $ after a space ends inline math (as with Pandoc) */
	html = md_render_html("The shirt costs $20, so $d = 0.2$ is the rate.\n\n"
		"If each item costs $5 and $n$ items are bought, the total is $5n$.\n", 0);
	assert_has(html, "costs <span>$</span>20, so $d = 0.2$ is");
	assert_has(html, "costs <span>$</span>5 and $n$ items are bought, the total is $5n$.");
	g_free(html);

	/* $ ... $ with spaces inside is no math (as with Pandoc, GitHub) */
	html = md_render_html("Here $ s_a $ and $s_b$ are scales; 5 $ and 10 $.\n", 0);
	assert_has(html, "Here <span>$</span> s_a <span>$</span> and $s_b$ are scales; "
		"5 <span>$</span> and 10 <span>$</span>.");
	g_free(html);

	/* A $ in the text of a URL is not for MathJax either */
	html = md_render_html("See https://api.example.com/odata/People?$select=Name&$top=5 for details.\n", 0);
	assert_has(html, "People?<span>$</span>select=Name&amp;<span>$</span>top=5");
#ifndef MD_PARSER_PEG
	assert_has(html, "href=\"https://api.example.com/odata/People?$select=Name&amp;$top=5\"");
#endif
	g_free(html);

	/* References with a $ in their label */
	html = md_render_html("See the [Pay $5] offer.\n\n[Pay $5]: https://example.com/pay\n", 0);
	assert_has(html, "<a href=\"https://example.com/pay\">Pay <span>$</span>5</a>");
	g_free(html);

	/* A destination on the next line */
	html = md_render_html("[a]:\n /x?$top=5\n\n[a]\n", 0);
	assert_has(html, "href=\"/x?$top=5\"");
	g_free(html);

	/* \$ in code is code, also in a fence in a longer fence */
	html = md_render_html("````markdown\n```bash\necho \"Total: \\$5\"\n```\n````\n\nNow $x_1$.\n", 0);
	assert_has(html, "echo &quot;Total: \\$5&quot;");
	assert_has(html, "Now $x_1$.");
	g_free(html);

	/* Not in attributes, code or URLs */
	html = md_render_html("![costs $5](x.png) `$a` https://g.example/?$top=5\n", 0);
	assert_has(html, "alt=\"costs $5\"");
	assert_has(html, "<code>$a</code>");
#ifndef MD_PARSER_PEG
	assert_has(html, "href=\"https://g.example/?$top=5\"");
#endif
	assert_not_has(html, "\xee\x80");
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

static void test_math_keeps_lines_cr(void)
{
	/* Lone carriage returns are line breaks */
	gchar *html = render("Text $a_1\rb_2$ end\r\rpara\r", MD_RENDER_SOURCE_LINES);

	g_assert_cmpint(line_of(html, "para"), ==, 4);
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
	g_test_add_func("/md_render/math_boundaries", test_math_boundaries);
	g_test_add_func("/md_render/dollars", test_dollars);
	g_test_add_func("/md_render/math_keeps_lines", test_math_keeps_lines);
	g_test_add_func("/md_render/math_keeps_lines_cr", test_math_keeps_lines_cr);
	g_test_add_func("/md_render/features", test_features);
	g_test_add_func("/md_render/protect_restore", test_protect_restore);
	return g_test_run();
}
