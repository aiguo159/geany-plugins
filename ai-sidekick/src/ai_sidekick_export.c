/*
 *      ai_sidekick_export.c
 *
 *      Copyright 2026 Your Name <your.email@example.com>
 *
 *      This program is free software; you can redistribute it and/or modify
 *      it under the terms of the GNU General Public License as published by
 *      the Free Software Foundation; either version 2 of the License, or
 *      (at your option) any later version.
 *
 *      This program is distributed in the hope that it will be useful,
 *      but WITHOUT ANY WARRANTY; without even the implied warranty of
 *      MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *      GNU General Public License for more details.
 *
 *      You should have received a copy of the GNU General Public License
 *      along with this program; if not, write to the Free Software
 *      Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston,
 *      MA 02110-1301, USA.
 */

#ifdef HAVE_CONFIG_H
	#include "config.h"
#endif

#include "ai_sidekick_export.h"
#include "ai_sidekick_render.h"
#include "ai_sidekick_db.h"
#include <gio/gio.h>
#include <string.h>
#include <unistd.h>

gboolean ai_sidekick_has_math(const gchar *text)
{
	if (!text || !*text)
		return FALSE;

	/* 1. Fast check for display math: $$...$$ */
	const gchar *d1 = strstr(text, "$$");
	if (d1)
	{
		const gchar *d2 = strstr(d1 + 2, "$$");
		if (d2 && d2 > d1 + 2)
			return TRUE;
	}

	/* 2. Check for LaTeX math delimiters \( ... \) or \[ ... \] */
	if (strstr(text, "\\[") && strstr(text, "\\]"))
		return TRUE;
	if (strstr(text, "\\(") && strstr(text, "\\)"))
		return TRUE;

	/* 3. Check for inline math $...$ (avoiding currency like $100 or $5.50) */
	const gchar *p = text;
	while ((p = strchr(p, '$')) != NULL)
	{
		/* Skip escaped dollar \$ */
		if (p > text && *(p - 1) == '\\')
		{
			p++;
			continue;
		}

		/* Must not be followed by space or digit (currency check) */
		gchar next = *(p + 1);
		if (next == '\0' || g_ascii_isspace(next) || g_ascii_isdigit(next) || next == '$')
		{
			p++;
			continue;
		}

		/* Find closing $ */
		const gchar *close_p = strchr(p + 1, '$');
		if (close_p && close_p > p + 1 && !g_ascii_isspace(*(close_p - 1)))
		{
			/* Ensure not currency range like $10 to $20 */
			if (!g_ascii_isdigit(*(close_p + 1)))
				return TRUE;
		}

		p++;
	}

	return FALSE;
}

static gboolean is_latex_cmd_name(const gchar *s, size_t *cmd_len)
{
	static const char *cmds[] = {
		"frac", "sqrt", "sum", "int", "prod", "lim", "boxed", "alpha", "beta",
		"gamma", "delta", "epsilon", "theta", "lambda", "mu", "pi", "sigma",
		"tau", "phi", "omega", "Delta", "Sigma", "Omega", "pm", "times",
		"div", "cdot", "le", "ge", "neq", "approx", "equiv", "forall",
		"exists", "in", "notin", "subset", "cup", "cap", "vec", "bar",
		"hat", "mathbf", "mathcal", "text", "left", "right", "partial",
		"infty", "begin", "end", "sin", "cos", "tan", "log", "ln",
		"quad", "qquad", "over", "choose", "binom", "to", "sim", NULL
	};
	for (int i = 0; cmds[i]; i++)
	{
		size_t len = strlen(cmds[i]);
		if (strncmp(s, cmds[i], len) == 0 && !g_ascii_isalpha(s[len]))
		{
			if (cmd_len)
				*cmd_len = len;
			return TRUE;
		}
	}
	return FALSE;
}

gchar *ai_sidekick_normalize_thought_math(const gchar *text)
{
	if (!text || !*text)
		return g_strdup("");

	/* 1. Normalize \[ ... \] -> $$ ... $$ (\( ... \) stays: as $ ... $, it
	 * could pair with the $ of a price) */
	GString *step1 = g_string_sized_new(strlen(text) + 64);
	const gchar *p = text;
	while (*p)
	{
		if (*p == '\\' && *(p + 1) == '[')
		{
			const gchar *end = strstr(p + 2, "\\]");
			if (end)
			{
				g_string_append(step1, "$$");
				p += 2;
				while (p < end)
					g_string_append_c(step1, *p++);
				g_string_append(step1, "$$");
				p = end + 2;
				continue;
			}
		}
		g_string_append_c(step1, *p++);
	}

	/* 2. Process line by line: enclose math in $ or $$ */
	gchar **lines = g_strsplit(step1->str, "\n", -1);
	g_string_free(step1, TRUE);

	GString *out = g_string_new(NULL);
	for (int l = 0; lines[l] != NULL; l++)
	{
		const gchar *line = lines[l];
		gchar *trimmed = g_strstrip(g_strdup(line));

		gboolean has_display_math = (strstr(line, "$$") != NULL);
		gboolean has_inline_math = (strchr(line, '$') != NULL || strstr(line, "\\(") != NULL);

		/* Standalone LaTeX formula line */
		if (!has_display_math && !has_inline_math && *trimmed)
		{
			gboolean has_latex = FALSE;
			const gchar *cp = trimmed;
			while ((cp = strchr(cp, '\\')) != NULL)
			{
				if (is_latex_cmd_name(cp + 1, NULL))
				{
					has_latex = TRUE;
					break;
				}
				cp++;
			}

			if (has_latex)
			{
				gchar **words = g_strsplit_set(trimmed, " \t", -1);
				int english_word_count = 0;
				for (int w = 0; words[w] != NULL; w++)
				{
					gchar *word = words[w];
					if (strlen(word) >= 2 && g_ascii_isalpha(word[0]) && strchr(word, '\\') == NULL && strchr(word, '=') == NULL)
					{
						english_word_count++;
					}
				}
				g_strfreev(words);

				if (english_word_count == 0)
				{
					if (l > 0)
						g_string_append_c(out, '\n');
					g_string_append(out, "$$");
					g_string_append(out, trimmed);
					g_string_append(out, "$$");
					g_free(trimmed);
					continue;
				}
			}
		}
		g_free(trimmed);

		/* Process inline LaTeX commands within the line */
		if (l > 0)
			g_string_append_c(out, '\n');

		const gchar *cur = line;
		gboolean in_dollar = FALSE, in_paren = FALSE;
		while (*cur)
		{
			/* \( ... \): math already */
			if (*cur == '\\' && (*(cur + 1) == '(' || *(cur + 1) == ')'))
			{
				in_paren = *(cur + 1) == '(';
				g_string_append_len(out, cur, 2);
				cur += 2;
				continue;
			}
			/* An escaped \$ is no delimiter (also in a text normalized
			 * before, which the views normalize again) */
			if (*cur == '\\' && *(cur + 1) == '$')
			{
				g_string_append_len(out, cur, 2);
				cur += 2;
				continue;
			}
			if (*cur == '$')
			{
				if (*(cur + 1) == '$')
				{
					g_string_append(out, "$$");
					cur += 2;
				}
				else
				{
					in_dollar = !in_dollar;
					g_string_append_c(out, *cur++);
				}
				continue;
			}

			if (!in_dollar && !in_paren && *cur == '\\')
			{
				size_t cmd_len = 0;
				if (is_latex_cmd_name(cur + 1, &cmd_len))
				{
					gboolean is_display_cmd = (strncmp(cur + 1, "boxed", 5) == 0);
					const gchar *delim = is_display_cmd ? "$$" : "$";
					g_string_append(out, delim);
					const gchar *m_start = cur;
					int brace_depth = 0;
					while (*cur)
					{
						/* Not into math there is ($, \( ... \)) */
						if (brace_depth == 0 && cur > m_start &&
							((*cur == '$' && cur[-1] != '\\') || (*cur == '\\' && *(cur + 1) == '(')))
							break;
						if (*cur == '{')
							brace_depth++;
						else if (*cur == '}')
						{
							if (brace_depth > 0)
								brace_depth--;
						}
						else if (brace_depth == 0)
						{
							if (*cur == ',' || *cur == '.' || *cur == ';' || *cur == '!' || *cur == '?')
							{
								if (*(cur + 1) == '\0' || g_ascii_isspace(*(cur + 1)))
									break;
							}
							if (g_ascii_isspace(*cur))
							{
								const gchar *next_non_sp = cur;
								while (*next_non_sp && g_ascii_isspace(*next_non_sp))
									next_non_sp++;
								if (*next_non_sp == '+' || *next_non_sp == '-' || *next_non_sp == '=' ||
								    *next_non_sp == '*' || *next_non_sp == '/' || *next_non_sp == '<' ||
								    *next_non_sp == '>' || *next_non_sp == '\\' || *next_non_sp == '^' ||
								    *next_non_sp == '_')
								{
									/* Continue math */
								}
								else if (g_ascii_isalnum(*next_non_sp) && (*(next_non_sp + 1) == '\0' || !g_ascii_isalpha(*(next_non_sp + 1))))
								{
									/* Single variable */
								}
								else
								{
									break;
								}
							}
						}
						cur++;
					}
					{
						/* Without the blanks before where it ended (a $
						 * after a blank does not close math) */
						const gchar *m_end = cur;

						while (m_end > m_start && g_ascii_isspace(m_end[-1]))
							m_end--;
						g_string_append_len(out, m_start, m_end - m_start);
						g_string_append(out, delim);
						g_string_append_len(out, m_end, cur - m_end);
					}
					continue;
				}
			}

			g_string_append_c(out, *cur++);
		}
	}
	g_strfreev(lines);
	return g_string_free(out, FALSE);
}

/* Append the inline math [start, end) as \(...\) (as $...$, it could pair
 * with a $ of a price in the text); FALSE (nothing appended) if it is
 * empty */
static gboolean append_inline_math(GString *out, const gchar *start, const gchar *end)
{
	const gchar *p;

	for (p = start; p < end && g_ascii_isspace(*p); p++)
		;
	if (p == end)
		return FALSE;
	g_string_append(out, "\\(");
	g_string_append_len(out, start, end - start);
	g_string_append(out, "\\)");
	return TRUE;
}

gchar *ai_sidekick_normalize_math_delimiters(const gchar *text)
{
	if (!text || !*text)
		return g_strdup("");

	GString *out = g_string_sized_new(strlen(text) + 64);
	const gchar *p = text;
	gboolean in_code_block = FALSE;
	/* Where the search for the end of a code span of 1 or 2 backticks
	 * failed: one starting before there fails too */
	const gchar *span_fail[3] = { NULL, NULL, NULL };

	while (*p)
	{
		/* Check for fenced code block ``` */
		if (*p == '`' && *(p + 1) == '`' && *(p + 2) == '`')
		{
			in_code_block = !in_code_block;
			g_string_append_len(out, p, 3);
			p += 3;
			continue;
		}

		/* If inside code block, pass through unchanged */
		if (in_code_block)
		{
			g_string_append_c(out, *p++);
			continue;
		}

		/* An inline code span (up to as many backticks in its paragraph):
		 * unchanged too */
		if (*p == '`')
		{
			gsize n = *(p + 1) == '`' ? 2 : 1;
			const gchar *q, *close = NULL;

			if (!span_fail[n] || p >= span_fail[n])
			{
				for (q = p + n; *q; q++)
				{
					gsize m = 0;

					/* Not over a blank line or a code fence */
					if (*q == '\n' && (*(q + 1 + strspn(q + 1, " \t")) == '\n' ||
						strncmp(q + 1 + strspn(q + 1, " \t"), "```", 3) == 0 ||
						strncmp(q + 1 + strspn(q + 1, " \t"), "~~~", 3) == 0))
						break;
					if (*q != '`')
						continue;
					while (q[m] == '`')
						m++;
					if (m == n)
					{
						close = q + m;
						break;
					}
					q += m - 1;
				}
				if (!close)
					span_fail[n] = q;
			}
			if (!close)
				close = p + n;
			g_string_append_len(out, p, close - p);
			p = close;
			continue;
		}

		/* Thinking block: normalize math inside <think>...</think> and enclose in $ or $$ */
		if (strncmp(p, "<think>", 7) == 0)
		{
			const gchar *think_end = strstr(p + 7, "</think>");
			if (think_end)
			{
				gchar *raw_think = g_strndup(p + 7, think_end - (p + 7));
				gchar *norm_think = ai_sidekick_normalize_thought_math(raw_think);
				g_string_append(out, "<think>");
				g_string_append(out, norm_think);
				g_string_append(out, "</think>");
				g_free(raw_think);
				g_free(norm_think);
				p = think_end + 8;
				continue;
			}
			else
			{
				/* Unclosed <think> */
				gchar *norm_think = ai_sidekick_normalize_thought_math(p + 7);
				g_string_append(out, "<think>");
				g_string_append(out, norm_think);
				g_free(norm_think);
				break;
			}
		}

		/* Display math: \[ ... \] -> $$ ... $$ */
		if (*p == '\\' && *(p + 1) == '[')
		{
			const gchar *end = strstr(p + 2, "\\]");
			if (end)
			{
				g_string_append(out, "$$");
				p += 2;
				while (p < end)
				{
					g_string_append_c(out, *p++);
				}
				g_string_append(out, "$$");
				p = end + 2;
				continue;
			}
		}

		/* Inline math: \' ... \' -> \( ... \) (which stays), in a line */
		if (*p == '\\' && *(p + 1) == '\'')
		{
			const gchar *end = g_strstr_len(p + 2, strcspn(p + 2, "\n"), "\\'");

			if (end && append_inline_math(out, p + 2, end))
			{
				p = end + 2;
				continue;
			}
		}

		g_string_append_c(out, *p++);
	}

	return g_string_free(out, FALSE);
}

gchar *ai_sidekick_render_html_document(const gchar *markdown_body, const gchar *title)
{
	/* markdown_to_html() also puts the thinking into collapsible blocks */
	gchar *norm_math = ai_sidekick_normalize_math_delimiters(markdown_body ? markdown_body : "");
	gchar *body_html = markdown_to_html(norm_math);
	g_free(norm_math);

	gchar *doc_title = g_markup_escape_text(title ? title : "AI-Sidekick Message Preview", -1);

	/* Self-contained styling with MathJax & responsive clean typography */
	const gchar *tmpl =
		"<!DOCTYPE html>\n"
		"<html lang=\"en\">\n"
		"<head>\n"
		"  <meta charset=\"UTF-8\">\n"
		"  <meta name=\"viewport\" content=\"width=device-width, initial-scale=1.0\">\n"
		"  <title>%s</title>\n"
		"  <style>\n"
		"    :root {\n"
		"      --bg-color: #1e1e2e;\n"
		"      --card-bg: #28283d;\n"
		"      --text-color: #cdd6f4;\n"
		"      --heading-color: #89b4fa;\n"
		"      --border-color: #45475a;\n"
		"      --code-bg: #181825;\n"
		"      --accent-color: #a6e3a1;\n"
		"    }\n"
		"    @media (prefers-color-scheme: light) {\n"
		"      :root {\n"
		"        --bg-color: #eff1f5;\n"
		"        --card-bg: #ffffff;\n"
		"        --text-color: #4c4f69;\n"
		"        --heading-color: #1e66f5;\n"
		"        --border-color: #ccd0da;\n"
		"        --code-bg: #e6e9ef;\n"
		"        --accent-color: #40a02b;\n"
		"      }\n"
		"    }\n"
		"    body {\n"
		"      font-family: -apple-system, BlinkMacSystemFont, 'Segoe UI', Roboto, Helvetica, Arial, sans-serif;\n"
		"      line-height: 1.6;\n"
		"      background-color: var(--bg-color);\n"
		"      color: var(--text-color);\n"
		"      margin: 0;\n"
		"      padding: 2rem;\n"
		"      display: flex;\n"
		"      justify-content: center;\n"
		"    }\n"
		"    .container {\n"
		"      max-width: 860px;\n"
		"      width: 100%%;\n"
		"      background-color: var(--card-bg);\n"
		"      padding: 2.5rem;\n"
		"      border-radius: 12px;\n"
		"      box-shadow: 0 4px 20px rgba(0,0,0,0.15);\n"
		"      border: 1px solid var(--border-color);\n"
		"    }\n"
		"    h1, h2, h3, h4 {\n"
		"      color: var(--heading-color);\n"
		"      margin-top: 1.5rem;\n"
		"      margin-bottom: 0.75rem;\n"
		"    }\n"
		"    pre {\n"
		"      background-color: var(--code-bg);\n"
		"      padding: 1rem;\n"
		"      border-radius: 8px;\n"
		"      overflow-x: auto;\n"
		"      border: 1px solid var(--border-color);\n"
		"    }\n"
		"    code {\n"
		"      font-family: 'Fira Code', 'Cascadia Code', Consolas, monospace;\n"
		"      font-size: 0.9em;\n"
		"    }\n"
		"    table {\n"
		"      border-collapse: collapse;\n"
		"      width: 100%%;\n"
		"      margin: 1.5rem 0;\n"
		"    }\n"
		"    th, td {\n"
		"      border: 1px solid var(--border-color);\n"
		"      padding: 0.6rem 1rem;\n"
		"      text-align: left;\n"
		"    }\n"
		"    th {\n"
		"      background-color: var(--code-bg);\n"
		"    }\n"
		"    blockquote {\n"
		"      border-left: 4px solid var(--heading-color);\n"
		"      margin-left: 0;\n"
		"      padding-left: 1rem;\n"
		"      color: var(--text-color);\n"
		"      opacity: 0.85;\n"
		"    }\n"
		"    .header-bar {\n"
		"      display: flex;\n"
		"      justify-content: space-between;\n"
		"      align-items: center;\n"
		"      border-bottom: 1px solid var(--border-color);\n"
		"      padding-bottom: 1rem;\n"
		"      margin-bottom: 2rem;\n"
		"    }\n"
		"    .header-bar h2 {\n"
		"      margin: 0;\n"
		"      font-size: 1.3rem;\n"
		"    }\n"
		"    .badge {\n"
		"      font-size: 0.8rem;\n"
		"      background: var(--code-bg);\n"
		"      padding: 4px 10px;\n"
		"      border-radius: 20px;\n"
		"      border: 1px solid var(--border-color);\n"
		"    }\n"
		"    .thinking-block {\n"
		"      margin: 1rem 0;\n"
		"      padding: 0.6rem 1rem;\n"
		"      background: var(--code-bg);\n"
		"      border-left: 3px solid var(--heading-color);\n"
		"      border-radius: 6px;\n"
		"      font-size: 0.9em;\n"
		"    }\n"
		"    .thinking-block summary {\n"
		"      cursor: pointer;\n"
		"      font-weight: 600;\n"
		"      color: var(--heading-color);\n"
		"      user-select: none;\n"
		"      margin-bottom: 0.4rem;\n"
		"    }\n"
		"    .thinking-content {\n"
		"      font-style: italic;\n"
		"      opacity: 0.85;\n"
		"    }\n"
		"  </style>\n"
		"  <!-- MathJax for rendering TeX / LaTeX equations -->\n"
		"  <script>\n"
		"    window.MathJax = {\n"
		"      tex: {\n"
		"        inlineMath: [['$', '$'], ['\\\\(', '\\\\)']],\n"
		"        displayMath: [['$$', '$$'], ['\\\\[', '\\\\]']]\n"
		"      },\n"
		"      svg: { fontCache: 'global' }\n"
		"    };\n"
		"  </script>\n"
		"  <script src=\"https://cdn.jsdelivr.net/npm/mathjax@3/es5/tex-mml-chtml.js\" id=\"MathJax-script\" async></script>\n"
		"</head>\n"
		"<body>\n"
		"  <div class=\"container\">\n"
		"    <div class=\"header-bar\">\n"
		"      <h2>%s</h2>\n"
		"      <span class=\"badge\">AI-Sidekick View</span>\n"
		"    </div>\n"
		"    <div class=\"content\">\n"
		"      %s\n"
		"    </div>\n"
		"  </div>\n"
		"</body>\n"
		"</html>\n";

	/* The scripts of the template may run, not those in the messages */
	gchar *restricted_tmpl = ai_sidekick_html_restrict_scripts(tmpl);
	gchar *full_html = g_strdup_printf(restricted_tmpl, doc_title, doc_title, body_html);
	g_free(restricted_tmpl);
	g_free(body_html);
	g_free(doc_title);
	return full_html;
}

gchar *ai_sidekick_render_html_conversation(GList *messages, const gchar *title)
{
	GString *doc = build_html_header();
	gchar *doc_title = g_markup_escape_text((title && *title) ? title : "AI-Sidekick Chat Session", -1);

	g_string_append_printf(doc,
		"<div class=\"header-bar\" style=\"display:flex; justify-content:space-between; align-items:center; border-bottom:1px solid var(--muted-border-color, rgba(128,128,128,0.2)); padding-bottom:0.75rem; margin-bottom:1.5rem;\">\n"
		"  <h2 style=\"margin:0; font-size:1.4rem;\">%s</h2>\n"
		"  <span style=\"font-size:0.8rem; opacity:0.8; padding:3px 10px; border-radius:12px; border:1px solid var(--muted-border-color, rgba(128,128,128,0.3));\">AI-Sidekick View</span>\n"
		"</div>\n", doc_title);
	g_free(doc_title);

	for (GList *iter = messages; iter != NULL; iter = iter->next)
	{
		AIMessageInfo *msg = (AIMessageInfo *)iter->data;
		if (!msg)
			continue;

		const gchar *role_attr = "user";
		gchar *model_name = NULL;
		const gchar *role_title = "You";
		if (msg->role == AI_ROLE_ASSISTANT)
		{
			role_attr = "ai";
			gchar *display_name = db_get_model_display_name(msg->ai_model_id);
			model_name = g_markup_escape_text((display_name && *display_name) ? display_name : "AI Assistant", -1);
			g_free(display_name);
			role_title = model_name;
		}
		else if (msg->role == AI_ROLE_ERROR || msg->role == 4)
		{
			role_attr = "error";
			role_title = "Error";
		}
		else if (msg->role == AI_ROLE_TOOL || msg->role == 3 || msg->role == AI_ROLE_SYSTEM)
		{
			role_attr = "system";
			role_title = "System";
		}

		gchar *ts_str = ai_sidekick_format_message_timestamp(msg->role, msg->first_timestamp, msg->second_timestamp);

		gchar *status_badge = NULL;
		if (msg->status == AI_MESSAGE_STATUS_QUEUED)
			status_badge = g_strdup(" <span class=\"queue-badge\">[Queued]</span>");
		else if (msg->status == AI_MESSAGE_STATUS_CANCELLED)
			status_badge = g_strdup(" <span class=\"aborted-badge\">[Cancelled]</span>");
		else
			status_badge = g_strdup("");

		gchar *norm_math = ai_sidekick_normalize_math_delimiters(msg->content ? msg->content : "");
		gchar *body_html = markdown_to_html(norm_math);
		g_free(norm_math);

		g_string_append_printf(doc,
			"<article data-role=\"%s\" id=\"msg-%lld\">\n"
			"  <header>\n"
			"    <div><strong>%s</strong>%s</div>\n"
			"    <small>%s</small>\n"
			"  </header>\n"
			"  <div class=\"message-content\">%s</div>\n"
			"</article>\n",
			role_attr, (long long)msg->id, role_title, status_badge,
			ts_str ? ts_str : "", body_html ? body_html : "");

		g_free(model_name);
		g_free(status_badge);
		g_free(ts_str);
		g_free(body_html);
	}

	g_string_append(doc, "</body></html>");
	return g_string_free(doc, FALSE);
}

static gboolean open_html_in_browser(GtkWindow *parent, const gchar *html_content, const gchar *tmpl_name)
{
	if (!html_content)
		return FALSE;

	GError *error = NULL;
	gint fd = -1;
	gchar *filename = NULL;
	fd = g_file_open_tmp(tmpl_name ? tmpl_name : "ai_sidekick_XXXXXX.html", &filename, &error);
	if (fd < 0 || error != NULL)
	{
		g_warning("Failed to create temporary HTML file: %s", error ? error->message : "unknown");
		if (error)
			g_error_free(error);
		return FALSE;
	}

	gssize bytes_written = write(fd, html_content, strlen(html_content));
	close(fd);

	if (bytes_written < 0)
	{
		g_warning("Failed to write HTML content to temporary file: %s", filename);
		g_free(filename);
		return FALSE;
	}

	gchar *uri = g_filename_to_uri(filename, NULL, &error);
	g_free(filename);
	if (!uri || error != NULL)
	{
		g_warning("Failed to convert filename to URI: %s", error ? error->message : "unknown");
		if (error)
			g_error_free(error);
		return FALSE;
	}

	gboolean success = gtk_show_uri_on_window(parent, uri, GDK_CURRENT_TIME, &error);
	if (!success)
	{
		g_warning("Failed to launch default browser for URI '%s': %s", uri, error ? error->message : "unknown");
		if (error)
			g_error_free(error);
	}

	g_free(uri);
	return success;
}

gboolean ai_sidekick_export_and_open_browser(GtkWindow *parent, const gchar *markdown_body, const gchar *title)
{
	gchar *html_content = ai_sidekick_render_html_document(markdown_body, title);
	gboolean ok = open_html_in_browser(parent, html_content, "ai_sidekick_preview_XXXXXX.html");
	g_free(html_content);
	return ok;
}

gboolean ai_sidekick_export_conversation_and_open_browser(GtkWindow *parent, GList *messages, const gchar *title)
{
	gchar *html_content = ai_sidekick_render_html_conversation(messages, title);
	gboolean ok = open_html_in_browser(parent, html_content, "ai_sidekick_session_XXXXXX.html");
	g_free(html_content);
	return ok;
}

gchar *ai_sidekick_render_markdown_conversation(GList *messages, const gchar *title)
{
	GString *md = g_string_sized_new(4096);
	if (title && *title)
		g_string_append_printf(md, "# %s\n\n", title);
	else
		g_string_append(md, "# AI Chat Conversation\n\n");

	for (GList *iter = messages; iter != NULL; iter = iter->next)
	{
		AIMessageInfo *m = (AIMessageInfo *)iter->data;
		if (!m || !m->content)
			continue;

		gchar *ts = ai_sidekick_format_message_timestamp(m->role, m->first_timestamp, m->second_timestamp);

		if (m->role == AI_ROLE_USER)
		{
			g_string_append_printf(md, "## You%s%s%s\n\n",
			                       (ts && *ts) ? " (" : "",
			                       (ts && *ts) ? ts : "",
			                       (ts && *ts) ? ")" : "");
			g_string_append(md, m->content);
			g_string_append(md, "\n\n");
		}
		else if (m->role == AI_ROLE_ASSISTANT)
		{
			gchar *model_name = db_get_model_display_name(m->ai_model_id);
			const gchar *role_heading = (model_name && *model_name) ? model_name : "AI Assistant";
			g_string_append_printf(md, "## %s%s%s%s\n\n",
			                       role_heading,
			                       (ts && *ts) ? " (" : "",
			                       (ts && *ts) ? ts : "",
			                       (ts && *ts) ? ")" : "");
			g_free(model_name);
			g_string_append(md, m->content);
			g_string_append(md, "\n\n");
		}
		else if (m->role == AI_ROLE_ERROR || m->role == 4)
		{
			g_string_append_printf(md, "## Error%s%s%s\n\n",
			                       (ts && *ts) ? " (" : "",
			                       (ts && *ts) ? ts : "",
			                       (ts && *ts) ? ")" : "");
			g_string_append(md, m->content);
			g_string_append(md, "\n\n");
		}
		else if (m->role == AI_ROLE_TOOL || m->role == 3 || m->role == AI_ROLE_SYSTEM)
		{
			g_string_append_printf(md, "## System%s%s%s\n\n",
			                       (ts && *ts) ? " (" : "",
			                       (ts && *ts) ? ts : "",
			                       (ts && *ts) ? ")" : "");
			g_string_append(md, m->content);
			g_string_append(md, "\n\n");
		}
		g_free(ts);
	}

	return g_string_free(md, FALSE);
}

gboolean ai_sidekick_export_conversation_to_file(GtkWindow *parent, gint64 conversation_id, const gchar *format)
{
	if (conversation_id <= 0)
		return FALSE;

	GList *messages = db_message_list_by_conversation(conversation_id);
	if (!messages)
		return FALSE;

	AISessionInfo *sess = db_conversation_get(conversation_id);
	const gchar *title = sess ? sess->title : "AI Chat Conversation";

	gboolean is_md = (g_strcmp0(format, "md") == 0 || g_strcmp0(format, "markdown") == 0);
	gchar *content = NULL;
	const gchar *dialog_title = is_md ? "Export Conversation as Markdown" : "Export Conversation as HTML";
	const gchar *filter_name = is_md ? "Markdown Files (*.md)" : "HTML Files (*.html)";
	const gchar *filter_pattern = is_md ? "*.md" : "*.html";
	const gchar *default_ext = is_md ? ".md" : ".html";

	if (is_md)
		content = ai_sidekick_render_markdown_conversation(messages, title);
	else
		content = ai_sidekick_render_html_conversation(messages, title);

	db_free_message_list(messages);
	if (sess)
		db_free_session_info(sess);

	if (!content)
		return FALSE;

	GtkWidget *dialog = gtk_file_chooser_dialog_new(dialog_title,
	                                                parent,
	                                                GTK_FILE_CHOOSER_ACTION_SAVE,
	                                                "_Cancel", GTK_RESPONSE_CANCEL,
	                                                "_Save", GTK_RESPONSE_ACCEPT,
	                                                NULL);

	gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(dialog), TRUE);

	GtkFileFilter *filter = gtk_file_filter_new();
	gtk_file_filter_set_name(filter, filter_name);
	gtk_file_filter_add_pattern(filter, filter_pattern);
	gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dialog), filter);

	GtkFileFilter *all_filter = gtk_file_filter_new();
	gtk_file_filter_set_name(all_filter, "All Files");
	gtk_file_filter_add_pattern(all_filter, "*");
	gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dialog), all_filter);

	gchar *suggested_name = g_strdup_printf("ai_chat_%lld%s", (long long)conversation_id, default_ext);
	gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(dialog), suggested_name);
	g_free(suggested_name);

	gboolean saved = FALSE;
	if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT)
	{
		gchar *filename = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dialog));
		if (filename)
		{
			GError *err = NULL;
			saved = g_file_set_contents(filename, content, -1, &err);
			if (!saved)
			{
				g_warning("Failed to save export to %s: %s", filename, err ? err->message : "unknown");
				if (err)
					g_error_free(err);
			}
			g_free(filename);
		}
	}

	gtk_widget_destroy(dialog);
	g_free(content);
	return saved;
}
