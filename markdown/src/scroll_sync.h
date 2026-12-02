/*
 * scroll_sync.h - Scroll synchronization for Geany Markdown plugin
 *
 * Copyright 2024 The Geany contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef MARKDOWN_SCROLL_SYNC_H
#define MARKDOWN_SCROLL_SYNC_H

#include <stdio.h>
#include <glib.h>
#include <geanyplugin.h>

G_BEGIN_DECLS

/* Debug logging macros - uncomment to enable debug output */
/* #define EN_DEBUG_LOG */

#ifdef EN_DEBUG_LOG
#define DBG_FMT_LOG(fmt, args...) do {  \
	fprintf(stderr, fmt "\n", ##args); fflush(stderr); } while(0)
#define DBG_STR_LOG(str) do {  \
	fprintf(stderr, "%s\n", str); fflush(stderr); } while(0)
#else
#define DBG_FMT_LOG(fmt, args...)
#define DBG_STR_LOG(str)
#endif

/*
 * How scroll sync works
 *
 * The Markdown parser tags every block element of the preview with the
 * source lines it was generated from (data-line="first" and, for blocks
 * spanning several lines, data-line-end="last").  The script returned by
 * scroll_sync_get_script() runs in the preview page and turns these into a
 * monotonic table mapping source lines to page offsets, interpolating in
 * between.
 *
 * A view position is described by a fractional source line and the fraction
 * of the view height where that line is shown.  The fraction follows the
 * scroll progress of the driving view (0 at the top, 1 at the bottom), so
 * that both views reach their top and bottom together while their middles
 * stay aligned.
 */

/* Position of the editor view, in source lines */
typedef struct
{
	gdouble line;	/* fractional 1-based source line shown at 'frac' of the view */
	gdouble frac;	/* 0 (top of the view) .. 1 (bottom of the view) */
	gdouble caret;	/* fractional source line of the caret, 0 if hidden or not wanted */
} ScrollSyncPos;

/* Editor state used to recognize notifications caused by our own changes */
typedef struct
{
	gint first_visible;
	gint caret_pos;
} ScrollSyncEditorState;

/* Get the position to show in the preview for the editor's current view.
 * With with_caret, also report the caret line if the caret is visible, so
 * that the preview can make sure it is visible too. */
void scroll_sync_get_editor_pos(ScintillaObject *sci, gboolean with_caret, ScrollSyncPos *pos);

/* Scroll the editor so that source line 'line' is at 'frac' of its height */
void scroll_sync_scroll_editor(ScintillaObject *sci, gdouble line, gdouble frac);

/* Move the caret to the start of 'line' (1-based) and show that line at
 * 'frac' of the editor height */
void scroll_sync_goto_line(ScintillaObject *sci, gint line, gdouble frac);

void scroll_sync_get_editor_state(ScintillaObject *sci, ScrollSyncEditorState *state);
gboolean scroll_sync_editor_state_equal(const ScrollSyncEditorState *a, const ScrollSyncEditorState *b);

/* JavaScript to run in the preview page.  It exposes window.geanyMarkdown
 * (update(), sync(), scrollTo()) and posts messages to the "geanyMarkdown"
 * script message handler: {type: 'ready', serial} (the data-serial of the
 * content element), {type: 'scroll', line, frac, y} and
 * {type: 'click', line, frac}.  Links other than #anchors navigate, see
 * viewer.c. */
const gchar *scroll_sync_get_script(void);

G_END_DECLS

#endif /* MARKDOWN_SCROLL_SYNC_H */
