/*
 * html_post_processor.h - HTML post-processing (heading anchor IDs)
 *
 * Copyright 2024 The Geany contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HTML_POST_PROCESSOR_H
#define HTML_POST_PROCESSOR_H

#include <glib.h>

G_BEGIN_DECLS

/**
 * Process {#anchor-id} syntax in headings (Pandoc/PHP Markdown Extra style).
 * Converts <hN>text {#id}</hN> to <hN id="id">text</hN>.
 * Call before html_add_heading_anchor_ids() so user-defined IDs are kept.
 * @param html_content The HTML content to process
 * @return Modified HTML, must be freed with g_free()
 */
gchar* html_process_anchor_ids(const gchar *html_content);

/**
 * Auto-generate semantic anchor IDs for headings (h1–h6) that do not already
 * have an id= attribute.  Format: "h-slug", "h-slug_2", …; section numbers
 * are stripped; empty headings become "h-empty".
 * Call after html_process_anchor_ids().
 * @param html_content The HTML content to process
 * @return Modified HTML, must be freed with g_free()
 */
gchar* html_add_heading_anchor_ids(const gchar *html_content);

G_END_DECLS

#endif /* HTML_POST_PROCESSOR_H */