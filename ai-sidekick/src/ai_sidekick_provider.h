/*
 *      ai_sidekick_provider.h
 *
 *      Copyright 2025-2026 AI-Sidekick Authors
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

#ifndef AI_SIDEKICK_PROVIDER_H
#define AI_SIDEKICK_PROVIDER_H

#include <gtk/gtk.h>
#include <glib.h>
#include <libsoup/soup.h>

typedef enum {
	AI_AUTH_UNKNOWN = 0,
	AI_AUTH_NONE    = 1 << 0,
	AI_AUTH_API_KEY = 1 << 1,
	AI_AUTH_OAUTH   = 1 << 2   /* Reserved for future OAuth login */
} AIAuthType;

typedef struct _AIProviderConfig {
	gchar *name;             /* User-specified unique display name */
	gchar *type;             /* Protocol: "Google Gemini", "OpenAI", "Claude", "Kimi", "OpenAI-compatible" */
	gchar *api_key;          /* API key */
	gchar *host;             /* Server URL/host (for OpenAI-compatible) */
	gboolean check_passed;   /* TRUE if check succeeded, FALSE if failed/untested */
	GList *models;           /* GList of gchar* model names */
	GList *allowed_models;   /* GList of gchar* allowed model names; if NULL, all models are allowed */
	gchar *selected_model;   /* Currently selected model */
	AIAuthType auth_type;    /* Configured auth type: AI_AUTH_NONE, AI_AUTH_API_KEY, etc. */
	GHashTable *model_aliases; /* GHashTable mapping model_name (gchar*) -> custom_name (gchar*) */
} AIProviderConfig;

extern GList *provider_configs;

/* Authentication types */
const gchar *ai_auth_type_to_string(AIAuthType auth_type);
AIAuthType   ai_auth_type_from_string(const gchar *str);
const gchar *ai_auth_type_get_display_name(AIAuthType auth_type);
guint        ai_provider_get_supported_auth_types(const gchar *type);
AIAuthType   ai_provider_get_default_auth_type(const gchar *type);
gboolean     ai_provider_requires_api_key(const AIProviderConfig *prov);
AIAuthType   ai_sidekick_get_provider_auth_type(const gchar *name);

/* Lifecycle and accessors */
AIProviderConfig *ai_provider_config_new(const gchar *name, const gchar *type, const gchar *api_key, const gchar *host);
AIProviderConfig *ai_provider_config_new_with_auth(const gchar *name, const gchar *type, AIAuthType auth_type, const gchar *api_key, const gchar *host);
void ai_provider_config_free(AIProviderConfig *prov);
void ai_providers_clear(void);
void ai_provider_add(AIProviderConfig *prov);
gboolean ai_provider_remove_by_name(const gchar *name);
AIProviderConfig *ai_provider_find_by_name(const gchar *name);
/* Make 'prov' the provider of requests: ai_provider, api_key and
 * openai_compatible_host are set together from it (cleared for NULL), so
 * that the key of one provider is never sent to another one's host.  The
 * model (selected_model) is left to the caller. */
void ai_provider_activate(const AIProviderConfig *prov);
gboolean ai_provider_name_exists(const gchar *name);
gboolean ai_provider_key_pair_exists(const gchar *type, const gchar *api_key, const gchar *exclude_name, gchar **out_existing_name);

const gchar *ai_sidekick_get_provider_type(const gchar *name_or_type);
const gchar *ai_sidekick_get_provider_host(const gchar *name);
GList *ai_provider_get_default_models(const gchar *type);
GList *copy_string_list(GList *src);
const gchar *ai_provider_get_model_alias(const AIProviderConfig *prov, const gchar *model_name);
void         ai_provider_set_model_alias(AIProviderConfig *prov, const gchar *model_name, const gchar *alias);
gchar       *ai_sidekick_get_model_combo_name(const gchar *provider, const gchar *model_name);

/* Persistence */
void ai_providers_load(GKeyFile *kf);
void ai_providers_save(GKeyFile *kf);

/* Connection checking */
typedef void (*AICheckCallback)(gboolean success, const gchar *err_msg, GList *models, gpointer user_data);

void ai_sidekick_check_connection_async(SoupSession *session,
                                        const gchar *type,
                                        const gchar *api_key,
                                        const gchar *host,
                                        GCancellable *cancellable,
                                        AICheckCallback callback,
                                        gpointer user_data);

/* Dialogs */
typedef void (*AIProviderUpdatedCallback)(gpointer user_data);

gboolean show_add_provider_dialog(GtkWindow *parent,
                                  SoupSession *session,
                                  AIProviderUpdatedCallback on_updated,
                                  gpointer user_data);

void show_manage_providers_dialog(GtkWindow *parent,
                                  SoupSession *session,
                                  AIProviderUpdatedCallback on_updated,
                                  gpointer user_data);

#endif /* AI_SIDEKICK_PROVIDER_H */
