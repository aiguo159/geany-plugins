/*
 *      ai_sidekick.h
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

#ifndef AI_SIDEKICK_H
#define AI_SIDEKICK_H

#ifdef HAVE_CONFIG_H
	#include "config.h"
#endif

#include <geanyplugin.h>
#include <libsoup/soup.h>
#include <json-glib/json-glib.h>

#include "ai_sidekick_pref.h"
#include "ai_sidekick_render.h"
#include "ai_sidekick_ai.h"
#include "ai_sidekick_chat.h"
#include "ai_sidekick_db.h"

#define EN_DEBUG_LOG

#ifdef EN_DEBUG_LOG
#define DBG_FMT_LOG(fmt, args...) do {  \
	fprintf(stderr, fmt "\n", args); fflush(stderr); } while(0)
#define DBG_STR_LOG(str) do {  \
	fprintf(stderr, "%s\n", str); fflush(stderr); } while(0)
#else
#define DBG_FMT_LOG(fmt, args...)
#define DBG_STR_LOG(str)
#endif

/* Shared plugin global variables */
extern GeanyPlugin *geany_plugin;
extern GeanyData *geany_data;
extern SoupSession *soup_session;
extern gboolean plugin_is_cleaning_up;

/* Shared UI / Panel functions */
void reparent_chat_panel(void);
void update_theme_menu_state(void);

#endif /* AI_SIDEKICK_H */
