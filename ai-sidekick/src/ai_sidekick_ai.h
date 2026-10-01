/*
 *      ai_sidekick_ai.h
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

#ifndef AI_SIDEKICK_AI_H
#define AI_SIDEKICK_AI_H

#include <glib.h>

typedef void (*AiResponseCallback)(const gchar *response_text, gboolean is_error, gpointer user_data);

/* Asynchronous prompt dispatcher with callback */
void ai_send_prompt(const gchar *message, AiResponseCallback callback, gpointer user_data);

/* Direct convenience function that forwards response to chat panel */
void send_to_ai(const gchar *message);

#endif /* AI_SIDEKICK_AI_H */
