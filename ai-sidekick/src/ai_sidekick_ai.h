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

/* Streaming chunk callback:
 * chunk: new token or chunk (or error text if is_error is TRUE)
 * is_done: TRUE when stream completed normally
 * is_error: TRUE if an error occurred or request was aborted
 * is_aborted: TRUE if aborted by user (GCancellable)
 */
typedef void (*AiStreamCallback)(const gchar *chunk, gboolean is_done, gboolean is_error, gboolean is_aborted, gpointer user_data);

/* Asynchronous prompt dispatcher with callback (legacy non-streaming interface) */
void ai_send_prompt(const gchar *message, AiResponseCallback callback, gpointer user_data);
void ai_send_prompt_with_model(const gchar *model_name, const gchar *message, AiResponseCallback callback, gpointer user_data);

/* Streaming prompt dispatcher with GCancellable */
void ai_send_prompt_stream(const gchar *message, GCancellable *cancellable, AiStreamCallback callback, gpointer user_data);

/* Streaming prompt dispatcher with GCancellable and conversation history */
void ai_send_prompt_stream_with_history(const gchar *message, GList *history, GCancellable *cancellable, AiStreamCallback callback, gpointer user_data);
void ai_send_prompt_stream_with_model(const gchar *model_name, const gchar *message, GList *history, GCancellable *cancellable, AiStreamCallback callback, gpointer user_data);
/* As ai_send_prompt_stream_with_model(), to 'provider_name' (NULL: the
 * current provider) with that provider's key and host */
void ai_send_prompt_stream_for_provider(const gchar *provider_name, const gchar *model_name, const gchar *message,
                                        GList *history, GCancellable *cancellable, AiStreamCallback callback, gpointer user_data);

/* Direct convenience function that forwards response to chat panel */
void send_to_ai(const gchar *message);

/* Helper to select token parameter for OpenAI models (max_completion_tokens vs max_tokens) */
const gchar *openai_token_param_name(const gchar *model_name);

#endif /* AI_SIDEKICK_AI_H */
