/*
 * md_webview_common.c - The parts of the web view layer of the Markdown
 *                       preview that do not depend on the web engine
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include <string.h>
#include <glib.h>

#include "md_webview.h"

gchar *
md_webview_js_string(const gchar *text)
{
	GString *out = g_string_sized_new(strlen(text) + 16);
	const gchar *p;

	g_string_append_c(out, '"');
	for (p = text; *p; p++) {
		guchar c = (guchar) *p;

		if (c == '"' || c == '\\') {
			g_string_append_c(out, '\\');
			g_string_append_c(out, c);
		} else if (c == '\n')
			g_string_append(out, "\\n");
		else if (c == '\r')
			g_string_append(out, "\\r");
		else if (c < 0x20)
			g_string_append_printf(out, "\\u%04x", c);
		else if (c == 0xe2 && (guchar) p[1] == 0x80 &&
			((guchar) p[2] == 0xa8 || (guchar) p[2] == 0xa9)) {
			/* U+2028 and U+2029 end lines in older JavaScript */
			g_string_append_printf(out, "\\u%s", (guchar) p[2] == 0xa8 ? "2028" : "2029");
			p += 2;
		} else
			g_string_append_c(out, c);
	}
	g_string_append_c(out, '"');
	return g_string_free(out, FALSE);
}
