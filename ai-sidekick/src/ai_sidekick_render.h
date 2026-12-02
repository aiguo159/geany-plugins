/*
 *      ai_sidekick_render.h
 *
 *      Copyright 2025 Your Name <your.email@example.com>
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

#ifndef AI_SIDEKICK_RENDER_H
#define AI_SIDEKICK_RENDER_H

#include <glib.h>

/* Markdown to HTML conversion */
gchar *markdown_to_html(const gchar *markdown_text);

/* Theme CSS file resolution and validation */
gchar *get_theme_path(const gchar *theme_name);
gchar *load_theme_css(const gchar *theme_name);
gboolean validate_custom_theme(const gchar *filepath);

/* HTML header and template construction */
GString *build_html_header(void);

/* Restrict the scripts of an HTML page (template) to its own: adds a
 * Content-Security-Policy after <head> and a random nonce to the <script>
 * elements of 'html'; the scripts they load are trusted ('strict-dynamic').
 * Scripts and event handlers in content inserted later do not run.  Apply
 * it before inserting the content. */
gchar *ai_sidekick_html_restrict_scripts(const gchar *html);

#endif /* AI_SIDEKICK_RENDER_H */
