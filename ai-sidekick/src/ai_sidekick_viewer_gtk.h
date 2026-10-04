/*
 *      ai_sidekick_viewer_gtk.h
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

#ifndef AI_SIDEKICK_VIEWER_GTK_H
#define AI_SIDEKICK_VIEWER_GTK_H

#include "ai_sidekick_viewer.h"

G_BEGIN_DECLS

/* Singleton getter for pure GTK viewer implementation */
AiSidekickViewer *ai_sidekick_viewer_gtk_get(void);

/* Helper to convert Markdown inline text to Pango Markup */
gchar *ai_sidekick_markdown_to_pango(const gchar *markdown_text);

G_END_DECLS

#endif /* AI_SIDEKICK_VIEWER_GTK_H */
