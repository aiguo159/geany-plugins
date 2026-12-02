/*
 *      ai_sidekick_provider.c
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

#include "ai_sidekick.h"
#include "ai_sidekick_pref.h"
#include "ai_sidekick_provider.h"
#include "ai_sidekick_chat.h"
#include <json-glib/json-glib.h>

GList *provider_configs = NULL;

GList *copy_string_list(GList *src)
{
	GList *res = NULL;
	for (GList *l = src; l != NULL; l = l->next)
	{
		if (l->data)
			res = g_list_append(res, g_strdup((const gchar *)l->data));
	}
	return res;
}

const gchar *ai_auth_type_to_string(AIAuthType auth_type)
{
	switch (auth_type)
	{
		case AI_AUTH_NONE:
			return "none";
		case AI_AUTH_API_KEY:
			return "api_key";
		case AI_AUTH_OAUTH:
			return "oauth";
		default:
			return "none";
	}
}

AIAuthType ai_auth_type_from_string(const gchar *str)
{
	if (!str || !*str)
		return AI_AUTH_NONE;
	if (g_ascii_strcasecmp(str, "none") == 0)
		return AI_AUTH_NONE;
	if (g_ascii_strcasecmp(str, "api_key") == 0 || g_ascii_strcasecmp(str, "apikey") == 0)
		return AI_AUTH_API_KEY;
	if (g_ascii_strcasecmp(str, "oauth") == 0)
		return AI_AUTH_OAUTH;
	return AI_AUTH_NONE;
}

const gchar *ai_auth_type_get_display_name(AIAuthType auth_type)
{
	switch (auth_type)
	{
		case AI_AUTH_NONE:
			return _("None");
		case AI_AUTH_API_KEY:
			return _("API Key");
		case AI_AUTH_OAUTH:
			return _("OAuth");
		default:
			return _("None");
	}
}

guint ai_provider_get_supported_auth_types(const gchar *type)
{
	if (!type)
		return AI_AUTH_API_KEY;

	if (g_strcmp0(type, "OpenAI-compatible") == 0)
	{
		return (AI_AUTH_NONE | AI_AUTH_API_KEY);
	}
	/* All providers except OpenAI-compatible require API_KEY */
	return AI_AUTH_API_KEY;
}

AIAuthType ai_provider_get_default_auth_type(const gchar *type)
{
	if (g_strcmp0(type, "OpenAI-compatible") == 0)
		return AI_AUTH_NONE;
	return AI_AUTH_API_KEY;
}

gboolean ai_provider_requires_api_key(const AIProviderConfig *prov)
{
	if (!prov)
		return FALSE;
	return (prov->auth_type == AI_AUTH_API_KEY);
}

AIAuthType ai_sidekick_get_provider_auth_type(const gchar *name)
{
	AIProviderConfig *p = ai_provider_find_by_name(name);
	if (p)
		return p->auth_type;
	return AI_AUTH_API_KEY;
}

AIProviderConfig *ai_provider_config_new_with_auth(const gchar *name, const gchar *type, AIAuthType auth_type, const gchar *api_key_str, const gchar *host_str)
{
	AIProviderConfig *p = g_new0(AIProviderConfig, 1);
	p->name = g_strdup(name ? name : "");
	p->type = g_strdup(type ? type : "OpenAI-compatible");
	p->auth_type = auth_type;
	p->api_key = g_strdup(api_key_str ? api_key_str : "");
	p->host = g_strdup(host_str ? host_str : "");
	p->check_passed = TRUE;
	p->models = NULL;
	p->allowed_models = NULL;
	p->selected_model = NULL;
	p->model_aliases = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	return p;
}

AIProviderConfig *ai_provider_config_new(const gchar *name, const gchar *type, const gchar *api_key_str, const gchar *host_str)
{
	AIAuthType default_auth;
	if (g_strcmp0(type, "OpenAI-compatible") == 0 && (!api_key_str || !*api_key_str))
		default_auth = AI_AUTH_NONE;
	else
		default_auth = AI_AUTH_API_KEY;

	return ai_provider_config_new_with_auth(name, type, default_auth, api_key_str, host_str);
}

void ai_provider_config_free(AIProviderConfig *prov)
{
	if (!prov)
		return;
	g_free(prov->name);
	g_free(prov->type);
	g_free(prov->api_key);
	g_free(prov->host);
	g_free(prov->selected_model);
	if (prov->models)
		g_list_free_full(prov->models, g_free);
	if (prov->allowed_models)
		g_list_free_full(prov->allowed_models, g_free);
	if (prov->model_aliases)
		g_hash_table_destroy(prov->model_aliases);
	g_free(prov);
}

const gchar *ai_provider_get_model_alias(const AIProviderConfig *prov, const gchar *model_name)
{
	if (!prov || !prov->model_aliases || !model_name)
		return NULL;
	return (const gchar *)g_hash_table_lookup(prov->model_aliases, model_name);
}

void ai_provider_set_model_alias(AIProviderConfig *prov, const gchar *model_name, const gchar *alias)
{
	if (!prov || !model_name || !*model_name)
		return;

	if (!prov->model_aliases)
		prov->model_aliases = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);

	if (alias && *alias)
		g_hash_table_insert(prov->model_aliases, g_strdup(model_name), g_strdup(alias));
	else
		g_hash_table_remove(prov->model_aliases, model_name);
}

gchar *ai_sidekick_get_model_combo_name(const gchar *provider, const gchar *model_name)
{
	if (!provider || !*provider || !model_name || !*model_name)
		return NULL;

	AIProviderConfig *p = ai_provider_find_by_name(provider);
	if (p && p->model_aliases)
	{
		const gchar *alias = g_hash_table_lookup(p->model_aliases, model_name);
		if (alias && *alias)
			return g_strdup(alias);
	}

	return db_get_model_combo_name(provider, model_name);
}

void ai_providers_clear(void)
{
	if (provider_configs)
	{
		for (GList *l = provider_configs; l != NULL; l = l->next)
		{
			ai_provider_config_free((AIProviderConfig *)l->data);
		}
		g_list_free(provider_configs);
		provider_configs = NULL;
	}
}

void ai_provider_add(AIProviderConfig *prov)
{
	if (!prov)
		return;
	if (prov->models && !prov->allowed_models)
		prov->allowed_models = copy_string_list(prov->models);
	provider_configs = g_list_append(provider_configs, prov);
}

gboolean ai_provider_remove_by_name(const gchar *name)
{
	if (!name || !*name)
		return FALSE;
	for (GList *l = provider_configs; l != NULL; l = l->next)
	{
		AIProviderConfig *p = (AIProviderConfig *)l->data;
		if (g_strcmp0(p->name, name) == 0)
		{
			provider_configs = g_list_delete_link(provider_configs, l);
			ai_provider_config_free(p);
			return TRUE;
		}
	}
	return FALSE;
}

/* The first provider that passed its check, else the first one */
static AIProviderConfig *first_usable_provider(void)
{
	for (GList *l = provider_configs; l != NULL; l = l->next)
	{
		AIProviderConfig *p = (AIProviderConfig *)l->data;
		if (p->check_passed)
			return p;
	}
	return provider_configs ? (AIProviderConfig *)provider_configs->data : NULL;
}

void ai_provider_activate(const AIProviderConfig *prov)
{
	gchar *name = prov ? g_strdup(prov->name) : NULL;
	gchar *key = g_strdup(prov && prov->api_key ? prov->api_key : "");
	gchar *host = g_strdup(prov && prov->host ? prov->host : "");

	g_free(ai_provider);
	ai_provider = name;
	g_free(api_key);
	api_key = key;
	g_free(openai_compatible_host);
	openai_compatible_host = host;
}

AIProviderConfig *ai_provider_find_by_name(const gchar *name)
{
	if (!name || !*name)
		return NULL;
	for (GList *l = provider_configs; l != NULL; l = l->next)
	{
		AIProviderConfig *p = (AIProviderConfig *)l->data;
		if (g_strcmp0(p->name, name) == 0)
			return p;
	}
	return NULL;
}

gboolean ai_provider_name_exists(const gchar *name)
{
	if (!name || !*name)
		return FALSE;
	for (GList *l = provider_configs; l != NULL; l = l->next)
	{
		AIProviderConfig *p = (AIProviderConfig *)l->data;
		if (g_ascii_strcasecmp(p->name, name) == 0)
			return TRUE;
	}
	return FALSE;
}

gboolean ai_provider_key_pair_exists(const gchar *type, const gchar *api_key_str, const gchar *exclude_name, gchar **out_existing_name)
{
	if (!type || !api_key_str || !*api_key_str)
		return FALSE;

	for (GList *l = provider_configs; l != NULL; l = l->next)
	{
		AIProviderConfig *p = (AIProviderConfig *)l->data;
		if (exclude_name && g_strcmp0(p->name, exclude_name) == 0)
			continue;
		if (g_strcmp0(p->type, type) == 0 && p->api_key && g_strcmp0(p->api_key, api_key_str) == 0)
		{
			if (out_existing_name)
				*out_existing_name = g_strdup(p->name);
			return TRUE;
		}
	}
	return FALSE;
}

const gchar *ai_sidekick_get_provider_type(const gchar *name_or_type)
{
	if (!name_or_type || !*name_or_type)
		return "OpenAI-compatible";

	AIProviderConfig *p = ai_provider_find_by_name(name_or_type);
	if (p && p->type && *p->type)
		return p->type;

	if (g_strcmp0(name_or_type, "Google Gemini") == 0 ||
	    g_strcmp0(name_or_type, "OpenAI") == 0 ||
	    g_strcmp0(name_or_type, "Claude") == 0 ||
	    g_strcmp0(name_or_type, "Kimi") == 0 ||
	    g_strcmp0(name_or_type, "OpenAI-compatible") == 0)
	{
		return name_or_type;
	}

	return "OpenAI-compatible";
}

const gchar *ai_sidekick_get_provider_host(const gchar *name)
{
	AIProviderConfig *p = ai_provider_find_by_name(name);
	/* A configured provider has its own host (or none), never that of the
	 * current provider */
	if (p)
		return p->host ? p->host : "";
	return openai_compatible_host ? openai_compatible_host : "";
}

GList *ai_provider_get_default_models(const gchar *type)
{
	const gchar *defaults = NULL;
	if (g_strcmp0(type, "Google Gemini") == 0)
		defaults = "gemini-2.0-flash,gemini-1.5-pro,gemini-1.5-flash";
	else if (g_strcmp0(type, "OpenAI") == 0)
		defaults = "gpt-4o,gpt-4o-mini,o1,o3-mini,gpt-4-turbo";
	else if (g_strcmp0(type, "Claude") == 0)
		defaults = "claude-3-7-sonnet-20250219,claude-3-5-sonnet-20241022,claude-3-5-haiku-20241022";
	else if (g_strcmp0(type, "Kimi") == 0)
		defaults = "moonshot-v1-8k,moonshot-v1-32k,moonshot-v1-128k,kimi-latest";
	else
		defaults = "llama3.2,mistral,deepseek-r1";

	gchar **arr = g_strsplit(defaults, ",", -1);
	GList *list = NULL;
	for (int i = 0; arr[i] != NULL; i++)
	{
		if (*arr[i])
			list = g_list_append(list, g_strdup(arr[i]));
	}
	g_strfreev(arr);
	return list;
}

static GList *split_comma_list(const gchar *str)
{
	if (!str || !*str)
		return NULL;
	gchar **arr = g_strsplit(str, ",", -1);
	GList *list = NULL;
	for (int i = 0; arr[i] != NULL; i++)
	{
		gchar *item = g_strstrip(arr[i]);
		if (*item)
			list = g_list_append(list, g_strdup(item));
	}
	g_strfreev(arr);
	return list;
}

static gchar *join_comma_list(GList *list)
{
	if (!list)
		return g_strdup("");
	GString *s = g_string_new("");
	for (GList *l = list; l != NULL; l = l->next)
	{
		if (s->len > 0)
			g_string_append_c(s, ',');
		g_string_append(s, (const gchar *)l->data);
	}
	return g_string_free(s, FALSE);
}

void ai_providers_load(GKeyFile *kf)
{
	ai_providers_clear();
	if (!kf)
		return;

	if (g_key_file_has_group(kf, "providers"))
	{
		gchar *list_str = g_key_file_get_string(kf, "providers", "list", NULL);
		if (list_str && *list_str)
		{
			gchar **names = g_strsplit(list_str, ",", -1);
			for (int i = 0; names[i] != NULL; i++)
			{
				gchar *name = g_strstrip(names[i]);
				if (!*name)
					continue;

				gchar *grp = g_strdup_printf("provider_%s", name);
				if (g_key_file_has_group(kf, grp))
				{
					gchar *type = g_key_file_get_string(kf, grp, "type", NULL);
					gchar *key = g_key_file_get_string(kf, grp, "api_key", NULL);
					gchar *host = g_key_file_get_string(kf, grp, "host", NULL);
					GError *err = NULL;
					gboolean check_passed = g_key_file_get_boolean(kf, grp, "check_passed", &err);
					if (err)
					{
						check_passed = TRUE;
						g_error_free(err);
						err = NULL;
					}
					gboolean has_allowed = g_key_file_has_key(kf, grp, "allowed_models", NULL);
					gchar *models_str = g_key_file_get_string(kf, grp, "models", NULL);
					gchar *allowed_str = g_key_file_get_string(kf, grp, "allowed_models", NULL);
					gchar *sel_model = g_key_file_get_string(kf, grp, "selected_model", NULL);

					AIProviderConfig *p = ai_provider_config_new(name, type, key, host);
					gchar *auth_type_str = g_key_file_get_string(kf, grp, "auth_type", NULL);
					if (auth_type_str && *auth_type_str)
					{
						p->auth_type = ai_auth_type_from_string(auth_type_str);
						g_free(auth_type_str);
					}
					else
					{
						if (g_strcmp0(p->type, "OpenAI-compatible") == 0 && (!p->api_key || !*p->api_key))
							p->auth_type = AI_AUTH_NONE;
						else
							p->auth_type = AI_AUTH_API_KEY;
					}
					p->check_passed = check_passed;
					p->models = split_comma_list(models_str);
					if (!p->models)
						p->models = ai_provider_get_default_models(p->type);
					if (has_allowed)
						p->allowed_models = split_comma_list(allowed_str);
					else
						p->allowed_models = copy_string_list(p->models);
					p->selected_model = (sel_model && *sel_model) ? sel_model :
						(p->models ? g_strdup((const gchar *)p->models->data) : g_strdup(""));

					gchar *aliases_str = g_key_file_get_string(kf, grp, "model_aliases", NULL);
					if (aliases_str && *aliases_str)
					{
						gchar **pairs = g_strsplit(aliases_str, ";", -1);
						for (int j = 0; pairs[j] != NULL; j++)
						{
							gchar *pair = pairs[j];
							gchar *eq = strchr(pair, '=');
							if (eq)
							{
								*eq = '\0';
								gchar *m_key = g_strstrip(g_strdup(pair));
								gchar *m_val = g_strstrip(g_strdup(eq + 1));
								if (*m_key && *m_val)
								{
									ai_provider_set_model_alias(p, m_key, m_val);
									db_set_model_combo_name(p->name, m_key, m_val);
								}
								g_free(m_key);
								g_free(m_val);
							}
						}
						g_strfreev(pairs);
					}
					g_free(aliases_str);

					ai_provider_add(p);

					g_free(type);
					g_free(key);
					g_free(host);
					g_free(models_str);
					g_free(allowed_str);
				}
				g_free(grp);
			}
			g_strfreev(names);
		}
		g_free(list_str);

		gchar *act = g_key_file_get_string(kf, "providers", "active", NULL);
		if (act && *act)
		{
			g_free(ai_provider);
			ai_provider = act;
		}
	}
	else
	{
		/* Legacy configuration migration */
		gchar *gen_prov = g_key_file_get_string(kf, "general", "ai_provider", NULL);
		if (gen_prov && *gen_prov)
		{
			/* Built-in legacy providers */
			const gchar *builtins[] = {
				"Google Gemini", "OpenAI", "Claude", "Kimi", "OpenAI-compatible", NULL
			};
			for (int i = 0; builtins[i] != NULL; i++)
			{
				const gchar *bname = builtins[i];
				gchar *kname = g_strdup_printf("api_key_%s", bname);
				gchar *kval = g_key_file_get_string(kf, "general", kname, NULL);
				g_free(kname);

				gchar *mname = g_strdup_printf("models_%s", bname);
				gchar *mval = g_key_file_get_string(kf, "general", mname, NULL);
				g_free(mname);

				gchar *sname = g_strdup_printf("selected_model_%s", bname);
				gchar *sval = g_key_file_get_string(kf, "general", sname, NULL);
				g_free(sname);

				gchar *hval = (g_strcmp0(bname, "OpenAI-compatible") == 0) ?
					g_key_file_get_string(kf, "general", "openai_compatible_host", NULL) : NULL;

				AIProviderConfig *p = ai_provider_config_new(bname, bname, kval, hval);
				if (g_strcmp0(bname, "OpenAI-compatible") == 0 && (!p->api_key || !*p->api_key))
					p->auth_type = AI_AUTH_NONE;
				else
					p->auth_type = AI_AUTH_API_KEY;
				p->check_passed = TRUE;
				p->models = split_comma_list(mval);
				if (!p->models)
					p->models = ai_provider_get_default_models(bname);
				p->allowed_models = copy_string_list(p->models);
				p->selected_model = (sval && *sval) ? sval :
					(p->models ? g_strdup((const gchar *)p->models->data) : g_strdup(""));

				ai_provider_add(p);

				g_free(kval);
				g_free(mval);
				g_free(hval);
			}

			g_free(ai_provider);
			ai_provider = gen_prov;
		}
		else
		{
			/* Empty initially on fresh install */
			provider_configs = NULL;
		}
	}
}

void ai_providers_save(GKeyFile *kf)
{
	if (!kf)
		return;

	/* No trace of deleted (or renamed) providers: their API keys */
	gchar **groups = g_key_file_get_groups(kf, NULL);
	for (gchar **g = groups; g && *g; g++)
	{
		if (g_str_has_prefix(*g, "provider_") && !ai_provider_find_by_name(*g + strlen("provider_")))
			g_key_file_remove_group(kf, *g, NULL);
	}
	g_strfreev(groups);
	gchar **gen_keys = g_key_file_get_keys(kf, "general", NULL, NULL);
	for (gchar **k = gen_keys; k && *k; k++)
	{
		if (g_str_has_prefix(*k, "api_key_") && !ai_provider_find_by_name(*k + strlen("api_key_")))
			g_key_file_remove_key(kf, "general", *k, NULL);
	}
	g_strfreev(gen_keys);

	GList *names_list = NULL;
	for (GList *l = provider_configs; l != NULL; l = l->next)
	{
		AIProviderConfig *p = (AIProviderConfig *)l->data;
		names_list = g_list_append(names_list, p->name);

		gchar *grp = g_strdup_printf("provider_%s", p->name);
		g_key_file_set_string(kf, grp, "type", p->type ? p->type : "");
		g_key_file_set_string(kf, grp, "auth_type", ai_auth_type_to_string(p->auth_type));
		g_key_file_set_string(kf, grp, "api_key", p->api_key ? p->api_key : "");
		g_key_file_set_string(kf, grp, "host", p->host ? p->host : "");
		g_key_file_set_boolean(kf, grp, "check_passed", p->check_passed);

		gchar *mstr = join_comma_list(p->models);
		g_key_file_set_string(kf, grp, "models", mstr);
		g_free(mstr);

		gchar *astr = join_comma_list(p->allowed_models);
		g_key_file_set_string(kf, grp, "allowed_models", astr);
		g_free(astr);

		g_key_file_set_string(kf, grp, "selected_model", p->selected_model ? p->selected_model : "");
		if (p->model_aliases && g_hash_table_size(p->model_aliases) > 0)
		{
			GString *aliases_str = g_string_new("");
			GHashTableIter hiter;
			gpointer hkey, hval;
			g_hash_table_iter_init(&hiter, p->model_aliases);
			while (g_hash_table_iter_next(&hiter, &hkey, &hval))
			{
				const gchar *k = (const gchar *)hkey;
				const gchar *v = (const gchar *)hval;
				if (k && *k && v && *v)
				{
					if (aliases_str->len > 0)
						g_string_append_c(aliases_str, ';');
					g_string_append_printf(aliases_str, "%s=%s", k, v);
				}
			}
			g_key_file_set_string(kf, grp, "model_aliases", aliases_str->str);
			g_string_free(aliases_str, TRUE);
		}
		else
		{
			g_key_file_remove_key(kf, grp, "model_aliases", NULL);
		}
		g_free(grp);
	}

	gchar *all_names = join_comma_list(names_list);
	g_list_free(names_list);
	g_key_file_set_string(kf, "providers", "list", all_names);
	g_free(all_names);

	/* The default of the preferences, not the provider the chat switched to */
	const gchar *active = ai_provider_find_by_name(default_configured_provider) ?
		default_configured_provider : ai_provider;
	if (active && *active)
		g_key_file_set_string(kf, "providers", "active", active);
	else
		g_key_file_remove_key(kf, "providers", "active", NULL);
}

/* Connection checking implementation */
typedef struct {
	AICheckCallback callback;
	gpointer user_data;
	SoupMessage *msg;
	gchar *type;
	GCancellable *cancellable;
} CheckAsyncContext;

static void on_check_response_ready(GObject *session, GAsyncResult *res, gpointer user_data)
{
	CheckAsyncContext *ctx = (CheckAsyncContext *)user_data;
	if (!ctx)
		return;

	GError *err = NULL;
	GBytes *bytes = soup_session_send_and_read_finish(SOUP_SESSION(session), res, &err);

	if (err)
	{
		gboolean is_cancelled = g_error_matches(err, G_IO_ERROR, G_IO_ERROR_CANCELLED);
		if (!is_cancelled && ctx->callback)
		{
			ctx->callback(FALSE, err->message, NULL, ctx->user_data);
		}
		g_error_free(err);
		if (ctx->msg)
			g_object_unref(ctx->msg);
		if (ctx->cancellable)
			g_object_unref(ctx->cancellable);
		g_free(ctx->type);
		g_free(ctx);
		return;
	}

	guint status = soup_message_get_status(ctx->msg);
	if (status == 200 && bytes)
	{
		gsize data_size = 0;
		const gchar *data = g_bytes_get_data(bytes, &data_size);
		JsonParser *parser = json_parser_new();
		if (json_parser_load_from_data(parser, data, data_size, NULL))
		{
			JsonNode *root = json_parser_get_root(parser);
			JsonObject *obj = (root && JSON_NODE_HOLDS_OBJECT(root)) ? json_node_get_object(root) : NULL;
			JsonArray *models_arr = NULL;

			if (obj)
			{
				if (g_strcmp0(ctx->type, "Google Gemini") == 0)
				{
					if (json_object_has_member(obj, "models"))
						models_arr = json_object_get_array_member(obj, "models");
				}
				else
				{
					if (json_object_has_member(obj, "data"))
						models_arr = json_object_get_array_member(obj, "data");
				}
			}

			GList *models = NULL;
			if (models_arr)
			{
				guint len = json_array_get_length(models_arr);
				for (guint i = 0; i < len; i++)
				{
					JsonObject *item = json_array_get_object_element(models_arr, i);
					const gchar *mid = NULL;
					if (g_strcmp0(ctx->type, "Google Gemini") == 0)
					{
						if (json_object_has_member(item, "name"))
						{
							mid = json_object_get_string_member(item, "name");
							if (g_str_has_prefix(mid, "models/"))
								mid += 7;
						}
					}
					else
					{
						if (json_object_has_member(item, "id"))
							mid = json_object_get_string_member(item, "id");
					}

					if (mid && *mid)
						models = g_list_append(models, g_strdup(mid));
				}
			}

			if (models && ctx->callback)
			{
				ctx->callback(TRUE, NULL, models, ctx->user_data);
				g_list_free_full(models, g_free);
			}
			else if (ctx->callback)
			{
				ctx->callback(FALSE, "No models returned in response", NULL, ctx->user_data);
			}
			g_object_unref(parser);
		}
		else
		{
			g_object_unref(parser);
			if (ctx->callback)
				ctx->callback(FALSE, "Failed to parse JSON response", NULL, ctx->user_data);
		}
	}
	else
	{
		gchar *err_msg = NULL;
		if (bytes)
		{
			gsize data_size = 0;
			const gchar *data = g_bytes_get_data(bytes, &data_size);
			JsonParser *parser = json_parser_new();
			if (json_parser_load_from_data(parser, data, data_size, NULL))
			{
				JsonNode *root = json_parser_get_root(parser);
				JsonObject *obj = (root && JSON_NODE_HOLDS_OBJECT(root)) ? json_node_get_object(root) : NULL;
				if (obj && json_object_has_member(obj, "error"))
				{
					JsonNode *enode = json_object_get_member(obj, "error");
					if (JSON_NODE_HOLDS_OBJECT(enode))
					{
						JsonObject *eobj = json_node_get_object(enode);
						if (json_object_has_member(eobj, "message"))
							err_msg = g_strdup(json_object_get_string_member(eobj, "message"));
					}
					else if (JSON_NODE_HOLDS_VALUE(enode))
					{
						err_msg = g_strdup(json_node_get_string(enode));
					}
				}
				g_object_unref(parser);
			}
		}

		if (!err_msg)
			err_msg = g_strdup_printf("HTTP error status: %u", status);

		if (ctx->callback)
			ctx->callback(FALSE, err_msg, NULL, ctx->user_data);
		g_free(err_msg);
	}

	if (bytes)
		g_bytes_unref(bytes);
	if (ctx->msg)
		g_object_unref(ctx->msg);
	if (ctx->cancellable)
		g_object_unref(ctx->cancellable);
	g_free(ctx->type);
	g_free(ctx);
}

void ai_sidekick_check_connection_async(SoupSession *session,
                                        const gchar *type,
                                        const gchar *api_key_str,
                                        const gchar *host_str,
                                        GCancellable *cancellable,
                                        AICheckCallback callback,
                                        gpointer user_data)
{
	if (!session || !type)
	{
		if (callback)
			callback(FALSE, "Session or provider type is missing", NULL, user_data);
		return;
	}

	gchar *url = NULL;
	if (g_strcmp0(type, "Google Gemini") == 0)
	{
		/* The key is sent in a header (see below), not in the URL */
		url = g_strdup("https://generativelanguage.googleapis.com/v1beta/models");
	}
	else if (g_strcmp0(type, "OpenAI") == 0)
	{
		url = g_strdup("https://api.openai.com/v1/models");
	}
	else if (g_strcmp0(type, "Claude") == 0)
	{
		url = g_strdup("https://api.anthropic.com/v1/models");
	}
	else if (g_strcmp0(type, "Kimi") == 0)
	{
		url = g_strdup("https://api.moonshot.cn/v1/models");
	}
	else
	{
		const gchar *h = (host_str && *host_str) ? host_str : "localhost:11434";
		if (g_str_has_prefix(h, "http://") || g_str_has_prefix(h, "https://"))
			url = g_strdup_printf("%s/v1/models", h);
		else
			url = g_strdup_printf("http://%s/v1/models", h);
	}

	SoupMessage *msg = soup_message_new("GET", url);
	g_free(url);

	if (!msg)
	{
		if (callback)
			callback(FALSE, "Failed to create HTTP request", NULL, user_data);
		return;
	}

	if (g_strcmp0(type, "OpenAI") == 0 || g_strcmp0(type, "OpenAI-compatible") == 0 || g_strcmp0(type, "Kimi") == 0)
	{
		if (api_key_str && *api_key_str)
		{
			gchar *auth = g_strdup_printf("Bearer %s", api_key_str);
			soup_message_headers_append(soup_message_get_request_headers(msg), "Authorization", auth);
			g_free(auth);
		}
	}
	else if (g_strcmp0(type, "Claude") == 0)
	{
		soup_message_headers_append(soup_message_get_request_headers(msg), "x-api-key", api_key_str ? api_key_str : "");
		soup_message_headers_append(soup_message_get_request_headers(msg), "anthropic-version", "2023-06-01");
	}
	else if (g_strcmp0(type, "Google Gemini") == 0)
	{
		soup_message_headers_append(soup_message_get_request_headers(msg), "x-goog-api-key", api_key_str ? api_key_str : "");
	}

	CheckAsyncContext *ctx = g_new0(CheckAsyncContext, 1);
	ctx->callback = callback;
	ctx->user_data = user_data;
	ctx->msg = msg;
	ctx->type = g_strdup(type);
	ctx->cancellable = cancellable ? (GCancellable *)g_object_ref(cancellable) : NULL;

	soup_session_send_and_read_async(session, msg, G_PRIORITY_DEFAULT, cancellable, on_check_response_ready, ctx);
}

/* ========================================================================= */
/* Dialog 1: Add AI Provider Dialog                                          */
/* ========================================================================= */

typedef struct {
	GtkWidget *dialog;
	GtkWidget *type_combo;
	GtkWidget *name_entry;
	GtkWidget *host_label;
	GtkWidget *host_entry;
	GtkWidget *auth_label;
	GtkWidget *auth_combo;
	GtkWidget *key_label;
	GtkWidget *key_entry;
	GtkWidget *check_btn;
	GtkWidget *status_icon;
	GtkWidget *status_label;
	SoupSession *session;
	GCancellable *cancellable;
	gboolean check_passed;
	GList *checked_models;
	gchar *last_default_name;
} AddDialogData;

static gchar *generate_default_name(const gchar *type)
{
	if (!ai_provider_name_exists(type))
		return g_strdup(type);

	for (int i = 2; i < 1000; i++)
	{
		gchar *cand = g_strdup_printf("%s (%d)", type, i);
		if (!ai_provider_name_exists(cand))
			return cand;
		g_free(cand);
	}
	return g_strdup_printf("%s (%u)", type, (guint)time(NULL));
}

static void on_add_check_done(gboolean success, const gchar *err_msg, GList *models, gpointer user_data)
{
	AddDialogData *data = (AddDialogData *)user_data;
	gtk_widget_set_sensitive(data->check_btn, TRUE);

	if (success)
	{
		data->check_passed = TRUE;
		if (data->checked_models)
			g_list_free_full(data->checked_models, g_free);
		data->checked_models = copy_string_list(models);

		gtk_image_set_from_icon_name(GTK_IMAGE(data->status_icon), "emblem-default", GTK_ICON_SIZE_BUTTON);
		gchar *txt = g_strdup_printf("Check passed (%u models)", g_list_length(models));
		gtk_label_set_text(GTK_LABEL(data->status_label), txt);
		g_free(txt);
	}
	else
	{
		data->check_passed = FALSE;
		gtk_image_set_from_icon_name(GTK_IMAGE(data->status_icon), "process-stop", GTK_ICON_SIZE_BUTTON);
		gtk_label_set_text(GTK_LABEL(data->status_label), "Check failed");

		GtkWidget *warn = gtk_message_dialog_new(GTK_WINDOW(data->dialog),
			GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
			GTK_MESSAGE_WARNING,
			GTK_BUTTONS_OK,
			"Model check failed:\n\n%s\n\nYou can still save this provider.",
			err_msg ? err_msg : "Connection error");
		gtk_dialog_run(GTK_DIALOG(warn));
		gtk_widget_destroy(warn);
	}
}

static void on_add_check_clicked(GtkButton *btn, gpointer user_data)
{
	(void)btn;
	AddDialogData *data = (AddDialogData *)user_data;
	const gchar *type = gtk_combo_box_get_active_id(GTK_COMBO_BOX(data->type_combo));
	const gchar *auth_id = gtk_combo_box_get_active_id(GTK_COMBO_BOX(data->auth_combo));
	AIAuthType auth = ai_auth_type_from_string(auth_id);
	const gchar *key = gtk_entry_get_text(GTK_ENTRY(data->key_entry));
	const gchar *host = gtk_entry_get_text(GTK_ENTRY(data->host_entry));

	if (!type)
		return;

	if (auth == AI_AUTH_API_KEY && (!key || !*key))
	{
		gtk_image_set_from_icon_name(GTK_IMAGE(data->status_icon), "dialog-warning", GTK_ICON_SIZE_BUTTON);
		gtk_label_set_text(GTK_LABEL(data->status_label), _("Missing API key"));
		return;
	}

	gtk_widget_set_sensitive(data->check_btn, FALSE);
	gtk_image_set_from_icon_name(GTK_IMAGE(data->status_icon), "view-refresh-symbolic", GTK_ICON_SIZE_BUTTON);
	gtk_label_set_text(GTK_LABEL(data->status_label), _("Checking connection..."));

	if (data->cancellable)
	{
		g_cancellable_cancel(data->cancellable);
		g_object_unref(data->cancellable);
	}
	data->cancellable = g_cancellable_new();

	ai_sidekick_check_connection_async(data->session, type, key, host, data->cancellable,
	                                    on_add_check_done, data);
}

static void on_add_auth_changed(GtkComboBox *combo, gpointer user_data)
{
	AddDialogData *data = (AddDialogData *)user_data;
	const gchar *auth_id = gtk_combo_box_get_active_id(combo);
	AIAuthType auth = ai_auth_type_from_string(auth_id);
	gboolean needs_key = (auth == AI_AUTH_API_KEY);

	gtk_widget_set_sensitive(data->key_entry, needs_key);
	if (!needs_key)
		gtk_entry_set_text(GTK_ENTRY(data->key_entry), "");
}

static void update_add_auth_options(AddDialogData *data, const gchar *type)
{
	g_signal_handlers_block_by_func(data->auth_combo, G_CALLBACK(on_add_auth_changed), data);
	gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(data->auth_combo));

	guint supported = ai_provider_get_supported_auth_types(type);
	guint count = 0;
	if (supported & AI_AUTH_NONE)
	{
		gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(data->auth_combo), "none", _("None"));
		count++;
	}
	if (supported & AI_AUTH_API_KEY)
	{
		gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(data->auth_combo), "api_key", _("API Key"));
		count++;
	}
	if (supported & AI_AUTH_OAUTH)
	{
		gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(data->auth_combo), "oauth", _("OAuth"));
		count++;
	}

	AIAuthType def_auth = ai_provider_get_default_auth_type(type);
	gtk_combo_box_set_active_id(GTK_COMBO_BOX(data->auth_combo), ai_auth_type_to_string(def_auth));
	gtk_widget_set_sensitive(data->auth_combo, (count > 1));

	g_signal_handlers_unblock_by_func(data->auth_combo, G_CALLBACK(on_add_auth_changed), data);
	on_add_auth_changed(GTK_COMBO_BOX(data->auth_combo), data);
}

static void on_add_type_changed(GtkComboBox *combo, gpointer user_data)
{
	AddDialogData *data = (AddDialogData *)user_data;
	const gchar *type = gtk_combo_box_get_active_id(combo);
	if (!type)
		return;

	gboolean is_compat = (g_strcmp0(type, "OpenAI-compatible") == 0);
	gtk_widget_set_visible(data->host_label, is_compat);
	gtk_widget_set_visible(data->host_entry, is_compat);

	update_add_auth_options(data, type);

	const gchar *cur_name = gtk_entry_get_text(GTK_ENTRY(data->name_entry));
	if (!cur_name || !*cur_name || (data->last_default_name && g_strcmp0(cur_name, data->last_default_name) == 0))
	{
		g_free(data->last_default_name);
		data->last_default_name = generate_default_name(type);
		gtk_entry_set_text(GTK_ENTRY(data->name_entry), data->last_default_name);
	}

	data->check_passed = FALSE;
	if (data->checked_models)
	{
		g_list_free_full(data->checked_models, g_free);
		data->checked_models = NULL;
	}
	gtk_image_clear(GTK_IMAGE(data->status_icon));
	gtk_label_set_text(GTK_LABEL(data->status_label), "");
}

gboolean show_add_provider_dialog(GtkWindow *parent,
                                  SoupSession *session,
                                  AIProviderUpdatedCallback on_updated,
                                  gpointer user_data)
{
	AddDialogData data = {0};
	data.session = session;

	data.dialog = gtk_dialog_new_with_buttons(_("Add AI Provider"),
	                                          parent,
	                                          GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
	                                          _("_Cancel"), GTK_RESPONSE_CANCEL,
	                                          _("_Save"), GTK_RESPONSE_OK,
	                                          NULL);
	gtk_window_set_default_size(GTK_WINDOW(data.dialog), 480, 290);

	GtkWidget *content_area = gtk_dialog_get_content_area(GTK_DIALOG(data.dialog));
	GtkWidget *grid = gtk_grid_new();
	gtk_grid_set_row_spacing(GTK_GRID(grid), 8);
	gtk_grid_set_column_spacing(GTK_GRID(grid), 10);
	gtk_container_set_border_width(GTK_CONTAINER(grid), 12);

	/* Provider Type */
	GtkWidget *type_label = gtk_label_new(_("Provider Type:"));
	gtk_widget_set_halign(type_label, GTK_ALIGN_START);
	data.type_combo = gtk_combo_box_text_new();
	gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(data.type_combo), "Google Gemini", "Google Gemini");
	gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(data.type_combo), "OpenAI", "OpenAI");
	gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(data.type_combo), "Claude", "Claude");
	gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(data.type_combo), "Kimi", "Kimi");
	gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(data.type_combo), "OpenAI-compatible", "OpenAI-compatible (Custom Server)");

	/* Name */
	GtkWidget *name_label = gtk_label_new(_("Name:"));
	gtk_widget_set_halign(name_label, GTK_ALIGN_START);
	data.name_entry = gtk_entry_new();
	gtk_widget_set_hexpand(data.name_entry, TRUE);

	/* Server URL */
	data.host_label = gtk_label_new(_("Server URL:"));
	gtk_widget_set_halign(data.host_label, GTK_ALIGN_START);
	data.host_entry = gtk_entry_new();
	gtk_entry_set_text(GTK_ENTRY(data.host_entry), "http://localhost:11434");
	gtk_widget_set_hexpand(data.host_entry, TRUE);

	/* Auth Type */
	data.auth_label = gtk_label_new(_("Auth Type:"));
	gtk_widget_set_halign(data.auth_label, GTK_ALIGN_START);
	data.auth_combo = gtk_combo_box_text_new();

	/* API Key */
	data.key_label = gtk_label_new(_("API Key:"));
	gtk_widget_set_halign(data.key_label, GTK_ALIGN_START);
	data.key_entry = gtk_entry_new();
	gtk_widget_set_hexpand(data.key_entry, TRUE);

	/* Check Button and Status */
	GtkWidget *check_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	data.check_btn = gtk_button_new_with_label(_("Check"));
	data.status_icon = gtk_image_new();
	data.status_label = gtk_label_new("");
	gtk_box_pack_start(GTK_BOX(check_box), data.check_btn, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(check_box), data.status_icon, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(check_box), data.status_label, FALSE, FALSE, 0);

	gtk_grid_attach(GTK_GRID(grid), type_label, 0, 0, 1, 1);
	gtk_grid_attach(GTK_GRID(grid), data.type_combo, 1, 0, 1, 1);
	gtk_grid_attach(GTK_GRID(grid), name_label, 0, 1, 1, 1);
	gtk_grid_attach(GTK_GRID(grid), data.name_entry, 1, 1, 1, 1);
	gtk_grid_attach(GTK_GRID(grid), data.host_label, 0, 2, 1, 1);
	gtk_grid_attach(GTK_GRID(grid), data.host_entry, 1, 2, 1, 1);
	gtk_grid_attach(GTK_GRID(grid), data.auth_label, 0, 3, 1, 1);
	gtk_grid_attach(GTK_GRID(grid), data.auth_combo, 1, 3, 1, 1);
	gtk_grid_attach(GTK_GRID(grid), data.key_label, 0, 4, 1, 1);
	gtk_grid_attach(GTK_GRID(grid), data.key_entry, 1, 4, 1, 1);
	gtk_grid_attach(GTK_GRID(grid), check_box, 1, 5, 1, 1);

	gtk_box_pack_start(GTK_BOX(content_area), grid, TRUE, TRUE, 0);

	g_signal_connect(data.type_combo, "changed", G_CALLBACK(on_add_type_changed), &data);
	g_signal_connect(data.auth_combo, "changed", G_CALLBACK(on_add_auth_changed), &data);
	g_signal_connect(data.check_btn, "clicked", G_CALLBACK(on_add_check_clicked), &data);

	gtk_combo_box_set_active_id(GTK_COMBO_BOX(data.type_combo), "Google Gemini");
	gtk_widget_show_all(content_area);
	on_add_type_changed(GTK_COMBO_BOX(data.type_combo), &data);

	gboolean saved = FALSE;
	while (TRUE)
	{
		gint resp = gtk_dialog_run(GTK_DIALOG(data.dialog));
		if (resp != GTK_RESPONSE_OK)
			break;

		const gchar *type = gtk_combo_box_get_active_id(GTK_COMBO_BOX(data.type_combo));
		const gchar *auth_id = gtk_combo_box_get_active_id(GTK_COMBO_BOX(data.auth_combo));
		AIAuthType auth_type = ai_auth_type_from_string(auth_id);
		const gchar *name_raw = gtk_entry_get_text(GTK_ENTRY(data.name_entry));
		gchar *name = g_strstrip(g_strdup(name_raw));
		const gchar *key = gtk_entry_get_text(GTK_ENTRY(data.key_entry));
		const gchar *host = gtk_entry_get_text(GTK_ENTRY(data.host_entry));

		if (!name || !*name)
		{
			GtkWidget *err_diag = gtk_message_dialog_new(GTK_WINDOW(data.dialog),
				GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
				GTK_MESSAGE_ERROR, GTK_BUTTONS_OK,
				_("Provider name cannot be empty."));
			gtk_dialog_run(GTK_DIALOG(err_diag));
			gtk_widget_destroy(err_diag);
			g_free(name);
			continue;
		}

		if (ai_provider_name_exists(name))
		{
			GtkWidget *err_diag = gtk_message_dialog_new(GTK_WINDOW(data.dialog),
				GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
				GTK_MESSAGE_ERROR, GTK_BUTTONS_OK,
				_("A provider named '%s' already exists. Please choose a different name."), name);
			gtk_dialog_run(GTK_DIALOG(err_diag));
			gtk_widget_destroy(err_diag);
			g_free(name);
			continue;
		}

		gchar *dup_key_provider = NULL;
		if (auth_type == AI_AUTH_API_KEY && key && *key && ai_provider_key_pair_exists(type, key, NULL, &dup_key_provider))
		{
			GtkWidget *warn_diag = gtk_message_dialog_new(GTK_WINDOW(data.dialog),
				GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
				GTK_MESSAGE_WARNING, GTK_BUTTONS_YES_NO,
				_("A provider ('%s') with the same type and API key already exists.\n\nDo you want to save anyway?"),
				dup_key_provider);
			g_free(dup_key_provider);
			gint w_resp = gtk_dialog_run(GTK_DIALOG(warn_diag));
			gtk_widget_destroy(warn_diag);
			if (w_resp != GTK_RESPONSE_YES)
			{
				g_free(name);
				continue;
			}
		}

		AIProviderConfig *prov = ai_provider_config_new_with_auth(name, type, auth_type, key, host);
		g_free(name);
		prov->check_passed = data.check_passed;
		if (data.checked_models)
			prov->models = copy_string_list(data.checked_models);
		else
			prov->models = ai_provider_get_default_models(type);

		prov->allowed_models = copy_string_list(prov->models);
		if (prov->models)
			prov->selected_model = g_strdup((const gchar *)prov->models->data);

		/* A chat without a provider it can use gets the added one (if it
		 * passed the check); otherwise Preferences shows it, and OK makes
		 * it the default */
		gboolean chat_has_provider = ai_provider_find_by_name(ai_provider) != NULL;
		ai_provider_add(prov);

		if (prov->check_passed && !chat_has_provider)
		{
			ai_provider_activate(prov);
			g_free(selected_model);
			selected_model = g_strdup(prov->selected_model ? prov->selected_model : "");
			chat_panel_set_active_model(NULL);
		}
		save_config();

		saved = TRUE;
		break;
	}

	if (data.cancellable)
	{
		g_cancellable_cancel(data.cancellable);
		g_object_unref(data.cancellable);
	}
	if (data.checked_models)
		g_list_free_full(data.checked_models, g_free);
	g_free(data.last_default_name);

	gtk_widget_destroy(data.dialog);

	if (saved && on_updated)
		on_updated(user_data);

	return saved;
}

/* ========================================================================= */
/* Dialog 2: Manage AI Providers Dialog                                      */
/* ========================================================================= */

typedef struct {
	GtkWidget *dialog;
	GtkWidget *prov_tree;
	GtkListStore *prov_store;
	GtkWidget *recheck_btn;
	GtkWidget *edit_key_btn;
	GtkWidget *rename_btn;
	GtkWidget *delete_btn;
	GtkWidget *allowed_label;
	GtkWidget *model_search_entry;
	GtkWidget *model_tree;
	GtkListStore *model_store;
	GtkTreeModel *model_filter;
	gchar *model_filter_text;
	GtkWidget *select_all_btn;
	GtkWidget *clear_all_btn;
	SoupSession *session;
	GCancellable *cancellable;
	gchar *recheck_provider;	/* the provider being checked */
	AIProviderConfig *selected_prov;
	AIProviderUpdatedCallback on_updated;
	gpointer user_data;
} ManageDialogData;

enum {
	PROV_COL_NAME,
	PROV_COL_TYPE,
	PROV_COL_STATUS,
	PROV_COL_COLOR,
	PROV_COL_PTR,
	PROV_NUM_COLS
};

enum {
	MODEL_COL_ACTIVE,
	MODEL_COL_NAME,
	MODEL_COL_COMBO_NAME,
	MODEL_NUM_COLS
};

static gboolean manage_model_filter_func(GtkTreeModel *model, GtkTreeIter *iter, gpointer user_data)
{
	ManageDialogData *data = (ManageDialogData *)user_data;
	if (!data || !data->model_filter_text || !*data->model_filter_text)
		return TRUE;

	gchar *mname = NULL;
	gchar *cname = NULL;
	gtk_tree_model_get(model, iter,
	                   MODEL_COL_NAME, &mname,
	                   MODEL_COL_COMBO_NAME, &cname,
	                   -1);

	gchar *filter_lower = g_ascii_strdown(data->model_filter_text, -1);
	gboolean match = FALSE;
	if (mname)
	{
		gchar *name_lower = g_ascii_strdown(mname, -1);
		if (strstr(name_lower, filter_lower) != NULL)
			match = TRUE;
		g_free(name_lower);
	}
	if (!match && cname && *cname)
	{
		gchar *cname_lower = g_ascii_strdown(cname, -1);
		if (strstr(cname_lower, filter_lower) != NULL)
			match = TRUE;
		g_free(cname_lower);
	}
	g_free(filter_lower);
	g_free(mname);
	g_free(cname);
	return match;
}

static void on_manage_search_changed(GtkSearchEntry *entry, gpointer user_data)
{
	ManageDialogData *data = (ManageDialogData *)user_data;
	if (!data)
		return;
	g_free(data->model_filter_text);
	data->model_filter_text = g_strdup(gtk_entry_get_text(GTK_ENTRY(entry)));
	if (data->model_filter)
		gtk_tree_model_filter_refilter(GTK_TREE_MODEL_FILTER(data->model_filter));
}

static void on_manage_model_name_edited(GtkCellRendererText *cell, gchar *path_str, gchar *new_text, gpointer user_data)
{
	(void)cell;
	ManageDialogData *data = (ManageDialogData *)user_data;
	if (!data || !data->selected_prov)
		return;

	GtkTreePath *path = gtk_tree_path_new_from_string(path_str);
	GtkTreePath *child_path = NULL;
	if (data->model_filter)
		child_path = gtk_tree_model_filter_convert_path_to_child_path(GTK_TREE_MODEL_FILTER(data->model_filter), path);
	else
		child_path = gtk_tree_path_copy(path);
	gtk_tree_path_free(path);

	if (!child_path)
		return;

	GtkTreeIter iter;
	if (gtk_tree_model_get_iter(GTK_TREE_MODEL(data->model_store), &iter, child_path))
	{
		gchar *mname = NULL;
		gtk_tree_model_get(GTK_TREE_MODEL(data->model_store), &iter,
		                   MODEL_COL_NAME, &mname,
		                   -1);

		gchar *trimmed = new_text ? g_strstrip(g_strdup(new_text)) : NULL;
		gtk_list_store_set(data->model_store, &iter,
		                   MODEL_COL_COMBO_NAME, (trimmed && *trimmed) ? trimmed : "",
		                   -1);

		ai_provider_set_model_alias(data->selected_prov, mname, trimmed);
		db_set_model_combo_name(data->selected_prov->name, mname, trimmed);

		g_free(trimmed);
		g_free(mname);

		save_config();
		if (data->on_updated)
			data->on_updated(data->user_data);
	}
	gtk_tree_path_free(child_path);
}

static void populate_allowed_models_list(ManageDialogData *data)
{
	gtk_list_store_clear(data->model_store);
	if (data->model_search_entry)
	{
		g_signal_handlers_block_by_func(data->model_search_entry, G_CALLBACK(on_manage_search_changed), data);
		gtk_entry_set_text(GTK_ENTRY(data->model_search_entry), "");
		g_free(data->model_filter_text);
		data->model_filter_text = NULL;
		g_signal_handlers_unblock_by_func(data->model_search_entry, G_CALLBACK(on_manage_search_changed), data);
	}

	if (!data->selected_prov)
	{
		gtk_label_set_text(GTK_LABEL(data->allowed_label), _("Allowed Models:"));
		gtk_widget_set_sensitive(data->select_all_btn, FALSE);
		gtk_widget_set_sensitive(data->clear_all_btn, FALSE);
		return;
	}

	gchar *title = g_strdup_printf(_("Allowed Models for %s:"), data->selected_prov->name);
	gtk_label_set_text(GTK_LABEL(data->allowed_label), title);
	g_free(title);

	gtk_widget_set_sensitive(data->select_all_btn, TRUE);
	gtk_widget_set_sensitive(data->clear_all_btn, TRUE);

	for (GList *l = data->selected_prov->models; l != NULL; l = l->next)
	{
		const gchar *m = (const gchar *)l->data;
		gboolean active = FALSE;
		if (data->selected_prov->allowed_models)
		{
			active = (g_list_find_custom(data->selected_prov->allowed_models, m, (GCompareFunc)g_strcmp0) != NULL);
		}

		gchar *combo_name = NULL;
		if (data->selected_prov->model_aliases)
		{
			const gchar *alias = g_hash_table_lookup(data->selected_prov->model_aliases, m);
			if (alias)
				combo_name = g_strdup(alias);
		}
		if (!combo_name)
		{
			combo_name = db_get_model_combo_name(data->selected_prov->name, m);
			if (combo_name && *combo_name)
			{
				ai_provider_set_model_alias(data->selected_prov, m, combo_name);
			}
		}

		GtkTreeIter iter;
		gtk_list_store_append(data->model_store, &iter);
		gtk_list_store_set(data->model_store, &iter,
		                   MODEL_COL_ACTIVE, active,
		                   MODEL_COL_NAME, m,
		                   MODEL_COL_COMBO_NAME, combo_name ? combo_name : "",
		                   -1);
		g_free(combo_name);
	}
}

static void on_manage_prov_selection_changed(GtkTreeSelection *selection, gpointer user_data);

static void reload_provider_tree(ManageDialogData *data, const gchar *select_name)
{
	/* The rows point to the providers, some maybe freed by now: selecting
	 * a row reads its provider, so no handler until the rows are new */
	GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(data->prov_tree));
	data->selected_prov = NULL;
	g_signal_handlers_block_by_func(sel, G_CALLBACK(on_manage_prov_selection_changed), data);
	gtk_list_store_clear(data->prov_store);
	GtkTreeIter select_iter;
	gboolean found = FALSE;

	for (GList *l = provider_configs; l != NULL; l = l->next)
	{
		AIProviderConfig *p = (AIProviderConfig *)l->data;
		GtkTreeIter iter;
		gtk_list_store_append(data->prov_store, &iter);

		const gchar *status_txt;
		const gchar *color;

		if (p->auth_type == AI_AUTH_API_KEY && (!p->api_key || !*p->api_key))
		{
			status_txt = _("Missing API key");
			color = "#d97706";
		}
		else if (p->check_passed)
		{
			status_txt = _("Passed");
			color = "#2e7d32";
		}
		else
		{
			status_txt = _("Check Failed");
			color = "#c62828";
		}

		gtk_list_store_set(data->prov_store, &iter,
		                   PROV_COL_NAME, p->name,
		                   PROV_COL_TYPE, p->type,
		                   PROV_COL_STATUS, status_txt,
		                   PROV_COL_COLOR, color,
		                   PROV_COL_PTR, p,
		                   -1);

		if (select_name && g_strcmp0(p->name, select_name) == 0)
		{
			select_iter = iter;
			found = TRUE;
		}
	}

	if (found)
	{
		gtk_tree_selection_select_iter(sel, &select_iter);
	}
	else if (gtk_tree_model_get_iter_first(GTK_TREE_MODEL(data->prov_store), &select_iter))
	{
		gtk_tree_selection_select_iter(sel, &select_iter);
	}
	g_signal_handlers_unblock_by_func(sel, G_CALLBACK(on_manage_prov_selection_changed), data);
	/* Buttons and models of the selected provider (or of none) */
	on_manage_prov_selection_changed(sel, data);
}

static void on_manage_prov_selection_changed(GtkTreeSelection *selection, gpointer user_data)
{
	ManageDialogData *data = (ManageDialogData *)user_data;
	GtkTreeIter iter;
	GtkTreeModel *model;

	if (gtk_tree_selection_get_selected(selection, &model, &iter))
	{
		AIProviderConfig *p = NULL;
		gtk_tree_model_get(model, &iter, PROV_COL_PTR, &p, -1);
		data->selected_prov = p;
		gtk_widget_set_sensitive(data->recheck_btn, TRUE);
		gtk_widget_set_sensitive(data->edit_key_btn, TRUE);
		gtk_widget_set_sensitive(data->rename_btn, TRUE);
		gtk_widget_set_sensitive(data->delete_btn, TRUE);
		populate_allowed_models_list(data);
	}
	else
	{
		data->selected_prov = NULL;
		gtk_widget_set_sensitive(data->recheck_btn, FALSE);
		gtk_widget_set_sensitive(data->edit_key_btn, FALSE);
		gtk_widget_set_sensitive(data->rename_btn, FALSE);
		gtk_widget_set_sensitive(data->delete_btn, FALSE);
		populate_allowed_models_list(data);
	}
}

static void on_manage_model_toggled(GtkCellRendererToggle *cell, gchar *path_str, gpointer user_data)
{
	(void)cell;
	ManageDialogData *data = (ManageDialogData *)user_data;
	if (!data->selected_prov)
		return;

	GtkTreePath *path = gtk_tree_path_new_from_string(path_str);
	GtkTreePath *child_path = NULL;
	if (data->model_filter)
		child_path = gtk_tree_model_filter_convert_path_to_child_path(GTK_TREE_MODEL_FILTER(data->model_filter), path);
	else
		child_path = gtk_tree_path_copy(path);
	gtk_tree_path_free(path);

	if (!child_path)
		return;

	GtkTreeIter iter;
	if (gtk_tree_model_get_iter(GTK_TREE_MODEL(data->model_store), &iter, child_path))
	{
		gboolean active;
		gchar *mname = NULL;
		gtk_tree_model_get(GTK_TREE_MODEL(data->model_store), &iter,
		                   MODEL_COL_ACTIVE, &active,
		                   MODEL_COL_NAME, &mname,
		                   -1);

		active = !active;
		gtk_list_store_set(data->model_store, &iter, MODEL_COL_ACTIVE, active, -1);

		if (active)
		{
			if (!g_list_find_custom(data->selected_prov->allowed_models, mname, (GCompareFunc)g_strcmp0))
			{
				data->selected_prov->allowed_models = g_list_append(data->selected_prov->allowed_models, g_strdup(mname));
			}
		}
		else
		{
			GList *f = g_list_find_custom(data->selected_prov->allowed_models, mname, (GCompareFunc)g_strcmp0);
			if (f)
			{
				g_free(f->data);
				data->selected_prov->allowed_models = g_list_delete_link(data->selected_prov->allowed_models, f);
			}
		}
		g_free(mname);
		save_config();
	}
	gtk_tree_path_free(child_path);
}

static void on_manage_select_all(GtkButton *btn, gpointer user_data)
{
	(void)btn;
	ManageDialogData *data = (ManageDialogData *)user_data;
	if (!data->selected_prov)
		return;

	if (data->selected_prov->allowed_models)
		g_list_free_full(data->selected_prov->allowed_models, g_free);
	data->selected_prov->allowed_models = copy_string_list(data->selected_prov->models);

	GtkTreeIter iter;
	gboolean valid = gtk_tree_model_get_iter_first(GTK_TREE_MODEL(data->model_store), &iter);
	while (valid)
	{
		gtk_list_store_set(data->model_store, &iter, MODEL_COL_ACTIVE, TRUE, -1);
		valid = gtk_tree_model_iter_next(GTK_TREE_MODEL(data->model_store), &iter);
	}
	save_config();
}

static void on_manage_clear_all(GtkButton *btn, gpointer user_data)
{
	(void)btn;
	ManageDialogData *data = (ManageDialogData *)user_data;
	if (!data->selected_prov)
		return;

	if (data->selected_prov->allowed_models)
	{
		g_list_free_full(data->selected_prov->allowed_models, g_free);
		data->selected_prov->allowed_models = NULL;
	}

	GtkTreeIter iter;
	gboolean valid = gtk_tree_model_get_iter_first(GTK_TREE_MODEL(data->model_store), &iter);
	while (valid)
	{
		gtk_list_store_set(data->model_store, &iter, MODEL_COL_ACTIVE, FALSE, -1);
		valid = gtk_tree_model_iter_next(GTK_TREE_MODEL(data->model_store), &iter);
	}
	save_config();
}

static void on_manage_recheck_done(gboolean success, const gchar *err_msg, GList *models, gpointer user_data)
{
	ManageDialogData *data = (ManageDialogData *)user_data;
	gtk_widget_set_sensitive(data->recheck_btn, TRUE);

	/* The provider checked, maybe selected no longer (or deleted) */
	AIProviderConfig *prov = ai_provider_find_by_name(data->recheck_provider);
	if (!prov)
		return;
	AIProviderConfig *shown = data->selected_prov ? data->selected_prov : prov;

	if (success)
	{
		prov->check_passed = TRUE;
		GList *old_models = prov->models;

		/* Automatically allow newly found models */
		for (GList *l = models; l != NULL; l = l->next)
		{
			const gchar *m = (const gchar *)l->data;
			gboolean was_known = (g_list_find_custom(old_models, m, (GCompareFunc)g_strcmp0) != NULL);
			if (!was_known)
			{
				if (!g_list_find_custom(prov->allowed_models, m, (GCompareFunc)g_strcmp0))
				{
					prov->allowed_models = g_list_append(prov->allowed_models, g_strdup(m));
				}
			}
		}

		prov->models = copy_string_list(models);
		if (old_models)
			g_list_free_full(old_models, g_free);

		if (!prov->allowed_models)
			prov->allowed_models = copy_string_list(prov->models);

		reload_provider_tree(data, shown->name);
		save_config();
	}
	else
	{
		prov->check_passed = FALSE;
		reload_provider_tree(data, shown->name);

		GtkWidget *warn = gtk_message_dialog_new(GTK_WINDOW(data->dialog),
			GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
			GTK_MESSAGE_WARNING,
			GTK_BUTTONS_OK,
			"Model check failed:\n\n%s",
			err_msg ? err_msg : "Connection error");
		gtk_dialog_run(GTK_DIALOG(warn));
		gtk_widget_destroy(warn);
	}
}

static void on_manage_recheck_clicked(GtkButton *btn, gpointer user_data)
{
	(void)btn;
	ManageDialogData *data = (ManageDialogData *)user_data;
	if (!data->selected_prov)
		return;

	if (data->selected_prov->auth_type == AI_AUTH_API_KEY &&
	    (!data->selected_prov->api_key || !*data->selected_prov->api_key))
	{
		GtkWidget *warn = gtk_message_dialog_new(GTK_WINDOW(data->dialog),
			GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
			GTK_MESSAGE_WARNING,
			GTK_BUTTONS_OK,
			_("Cannot check provider: API key is missing.\nPlease edit the provider to set an API key."));
		gtk_dialog_run(GTK_DIALOG(warn));
		gtk_widget_destroy(warn);
		return;
	}

	gtk_widget_set_sensitive(data->recheck_btn, FALSE);

	if (data->cancellable)
	{
		g_cancellable_cancel(data->cancellable);
		g_object_unref(data->cancellable);
	}
	data->cancellable = g_cancellable_new();
	g_free(data->recheck_provider);
	data->recheck_provider = g_strdup(data->selected_prov->name);

	ai_sidekick_check_connection_async(data->session,
	                                    data->selected_prov->type,
	                                    data->selected_prov->api_key,
	                                    data->selected_prov->host,
	                                    data->cancellable,
	                                    on_manage_recheck_done,
	                                    data);
}

static void on_manage_rename_clicked(GtkButton *btn, gpointer user_data)
{
	(void)btn;
	ManageDialogData *data = (ManageDialogData *)user_data;
	if (!data->selected_prov)
		return;

	GtkWidget *diag = gtk_dialog_new_with_buttons(_("Rename Provider"),
	                                              GTK_WINDOW(data->dialog),
	                                              GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
	                                              _("_Cancel"), GTK_RESPONSE_CANCEL,
	                                              _("_OK"), GTK_RESPONSE_OK,
	                                              NULL);
	GtkWidget *area = gtk_dialog_get_content_area(GTK_DIALOG(diag));
	GtkWidget *entry = gtk_entry_new();
	gtk_entry_set_text(GTK_ENTRY(entry), data->selected_prov->name);
	gtk_container_set_border_width(GTK_CONTAINER(area), 12);
	gtk_box_pack_start(GTK_BOX(area), entry, TRUE, TRUE, 0);
	gtk_widget_show_all(area);

	while (TRUE)
	{
		gint resp = gtk_dialog_run(GTK_DIALOG(diag));
		if (resp != GTK_RESPONSE_OK)
			break;

		gchar *new_name = g_strstrip(g_strdup(gtk_entry_get_text(GTK_ENTRY(entry))));
		if (!new_name || !*new_name)
		{
			GtkWidget *m = gtk_message_dialog_new(GTK_WINDOW(diag),
				GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR, GTK_BUTTONS_OK,
				_("Provider name cannot be empty."));
			gtk_dialog_run(GTK_DIALOG(m));
			gtk_widget_destroy(m);
			g_free(new_name);
			continue;
		}

		if (g_ascii_strcasecmp(new_name, data->selected_prov->name) != 0 && ai_provider_name_exists(new_name))
		{
			GtkWidget *m = gtk_message_dialog_new(GTK_WINDOW(diag),
				GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR, GTK_BUTTONS_OK,
				_("A provider named '%s' already exists. Please choose a different name."), new_name);
			gtk_dialog_run(GTK_DIALOG(m));
			gtk_widget_destroy(m);
			g_free(new_name);
			continue;
		}

		gchar *old_name = g_strdup(data->selected_prov->name);
		gboolean was_active = (g_strcmp0(ai_provider, old_name) == 0);
		g_free(data->selected_prov->name);
		data->selected_prov->name = new_name;

		if (was_active)
		{
			g_free(ai_provider);
			ai_provider = g_strdup(new_name);
		}
		if (g_strcmp0(default_configured_provider, old_name) == 0)
		{
			g_free(default_configured_provider);
			default_configured_provider = g_strdup(new_name);
		}
		ai_sidekick_pref_provider_renamed(old_name, new_name);
		chat_panel_provider_renamed(old_name, new_name);

		db_model_rename_provider(old_name, new_name);
		g_free(old_name);

		reload_provider_tree(data, new_name);
		save_config();
		if (data->on_updated)
			data->on_updated(data->user_data);
		break;
	}

	gtk_widget_destroy(diag);
}

static void on_edit_key_auth_changed(GtkComboBox *combo, gpointer user_data)
{
	GtkWidget *key_entry = GTK_WIDGET(user_data);
	const gchar *auth_id = gtk_combo_box_get_active_id(combo);
	AIAuthType auth = ai_auth_type_from_string(auth_id);
	gtk_widget_set_sensitive(key_entry, (auth == AI_AUTH_API_KEY));
}

static void on_manage_edit_key_clicked(GtkButton *btn, gpointer user_data)
{
	(void)btn;
	ManageDialogData *data = (ManageDialogData *)user_data;
	if (!data->selected_prov)
		return;

	AIProviderConfig *prov = data->selected_prov;
	gboolean is_compat = (g_strcmp0(prov->type, "OpenAI-compatible") == 0);

	GtkWidget *diag = gtk_dialog_new_with_buttons(_("Edit API Key"),
	                                              GTK_WINDOW(data->dialog),
	                                              GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
	                                              _("_Cancel"), GTK_RESPONSE_CANCEL,
	                                              _("_Save"), GTK_RESPONSE_OK,
	                                              NULL);
	gtk_window_set_default_size(GTK_WINDOW(diag), 450, -1);

	GtkWidget *area = gtk_dialog_get_content_area(GTK_DIALOG(diag));
	GtkWidget *grid = gtk_grid_new();
	gtk_grid_set_row_spacing(GTK_GRID(grid), 8);
	gtk_grid_set_column_spacing(GTK_GRID(grid), 10);
	gtk_container_set_border_width(GTK_CONTAINER(grid), 12);

	/* Provider info */
	GtkWidget *name_label = gtk_label_new(_("Provider:"));
	gtk_widget_set_halign(name_label, GTK_ALIGN_START);
	gchar *info_str = g_markup_printf_escaped("<b>%s</b> (%s)", prov->name, prov->type);
	GtkWidget *name_val = gtk_label_new(NULL);
	gtk_label_set_markup(GTK_LABEL(name_val), info_str);
	gtk_widget_set_halign(name_val, GTK_ALIGN_START);
	g_free(info_str);

	GtkWidget *host_label = NULL;
	GtkWidget *host_entry = NULL;
	int row = 0;

	gtk_grid_attach(GTK_GRID(grid), name_label, 0, row, 1, 1);
	gtk_grid_attach(GTK_GRID(grid), name_val, 1, row, 1, 1);
	row++;

	if (is_compat)
	{
		host_label = gtk_label_new(_("Server URL:"));
		gtk_widget_set_halign(host_label, GTK_ALIGN_START);
		host_entry = gtk_entry_new();
		gtk_entry_set_text(GTK_ENTRY(host_entry), prov->host ? prov->host : "");
		gtk_widget_set_hexpand(host_entry, TRUE);

		gtk_grid_attach(GTK_GRID(grid), host_label, 0, row, 1, 1);
		gtk_grid_attach(GTK_GRID(grid), host_entry, 1, row, 1, 1);
		row++;
	}

	/* Auth Type */
	GtkWidget *auth_label = gtk_label_new(_("Auth Type:"));
	gtk_widget_set_halign(auth_label, GTK_ALIGN_START);
	GtkWidget *auth_combo = gtk_combo_box_text_new();

	guint supported = ai_provider_get_supported_auth_types(prov->type);
	guint count = 0;
	if (supported & AI_AUTH_NONE)
	{
		gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(auth_combo), "none", _("None"));
		count++;
	}
	if (supported & AI_AUTH_API_KEY)
	{
		gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(auth_combo), "api_key", _("API Key"));
		count++;
	}
	if (supported & AI_AUTH_OAUTH)
	{
		gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(auth_combo), "oauth", _("OAuth"));
		count++;
	}

	gtk_combo_box_set_active_id(GTK_COMBO_BOX(auth_combo), ai_auth_type_to_string(prov->auth_type));
	gtk_widget_set_sensitive(auth_combo, (count > 1));

	gtk_grid_attach(GTK_GRID(grid), auth_label, 0, row, 1, 1);
	gtk_grid_attach(GTK_GRID(grid), auth_combo, 1, row, 1, 1);
	row++;

	GtkWidget *key_label = gtk_label_new(_("API Key:"));
	gtk_widget_set_halign(key_label, GTK_ALIGN_START);
	GtkWidget *key_entry = gtk_entry_new();
	gtk_entry_set_text(GTK_ENTRY(key_entry), prov->api_key ? prov->api_key : "");
	gtk_widget_set_hexpand(key_entry, TRUE);

	gtk_grid_attach(GTK_GRID(grid), key_label, 0, row, 1, 1);
	gtk_grid_attach(GTK_GRID(grid), key_entry, 1, row, 1, 1);
	row++;

	g_signal_connect(auth_combo, "changed", G_CALLBACK(on_edit_key_auth_changed), key_entry);
	on_edit_key_auth_changed(GTK_COMBO_BOX(auth_combo), key_entry);

	gtk_box_pack_start(GTK_BOX(area), grid, TRUE, TRUE, 0);
	gtk_widget_show_all(area);

	gint resp = gtk_dialog_run(GTK_DIALOG(diag));
	if (resp == GTK_RESPONSE_OK)
	{
		const gchar *new_auth_id = gtk_combo_box_get_active_id(GTK_COMBO_BOX(auth_combo));
		prov->auth_type = ai_auth_type_from_string(new_auth_id);

		if (prov->auth_type == AI_AUTH_NONE)
		{
			g_free(prov->api_key);
			prov->api_key = g_strdup("");
		}
		else
		{
			const gchar *new_key = gtk_entry_get_text(GTK_ENTRY(key_entry));
			g_free(prov->api_key);
			prov->api_key = g_strdup(new_key ? new_key : "");
		}

		if (is_compat && host_entry)
		{
			const gchar *new_host = gtk_entry_get_text(GTK_ENTRY(host_entry));
			g_free(prov->host);
			prov->host = g_strdup(new_host ? new_host : "");
		}

		if (ai_provider && g_strcmp0(ai_provider, prov->name) == 0)
			ai_provider_activate(prov);

		reload_provider_tree(data, prov->name);
		save_config();
		if (data->on_updated)
			data->on_updated(data->user_data);
	}

	gtk_widget_destroy(diag);
}

static void on_manage_delete_clicked(GtkButton *btn, gpointer user_data)
{
	(void)btn;
	ManageDialogData *data = (ManageDialogData *)user_data;
	if (!data->selected_prov)
		return;

	GtkWidget *confirm = gtk_message_dialog_new(GTK_WINDOW(data->dialog),
		GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
		GTK_MESSAGE_QUESTION,
		GTK_BUTTONS_YES_NO,
		_("Are you sure you want to delete provider '%s'?"),
		data->selected_prov->name);

	gint resp = gtk_dialog_run(GTK_DIALOG(confirm));
	gtk_widget_destroy(confirm);

	if (resp == GTK_RESPONSE_YES)
	{
		gboolean was_active = (g_strcmp0(ai_provider, data->selected_prov->name) == 0);
		gboolean was_default = (g_strcmp0(default_configured_provider, data->selected_prov->name) == 0);
		gchar *del_name = g_strdup(data->selected_prov->name);
		ai_provider_remove_by_name(del_name);
		g_free(del_name);

		if (was_default)
		{
			AIProviderConfig *next = first_usable_provider();
			ai_sidekick_set_default_configured(next ? next->name : NULL,
				next ? next->selected_model : NULL);
		}

		if (was_active)
		{
			/* The default provider, else one that can be used */
			AIProviderConfig *next = ai_provider_find_by_name(default_configured_provider);
			const gchar *next_model = NULL;
			if (next)
				next_model = default_configured_model;
			else
				next = first_usable_provider();
			if (next && (!next_model || !*next_model))
				next_model = next->selected_model;

			gchar *new_model = g_strdup(next_model ? next_model : "");
			ai_provider_activate(next);
			g_free(selected_model);
			selected_model = new_model;
			/* The chat's model was one of the deleted provider */
			chat_panel_set_active_model(NULL);
		}
		save_config();

		reload_provider_tree(data, ai_provider);
	}
}

void show_manage_providers_dialog(GtkWindow *parent,
                                  SoupSession *session,
                                  AIProviderUpdatedCallback on_updated,
                                  gpointer user_data)
{
	if (!provider_configs)
	{
		GtkWidget *info = gtk_message_dialog_new(parent,
			GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
			GTK_MESSAGE_INFO,
			GTK_BUTTONS_OK,
			_("No providers have been added yet.\nClick 'Add' to add an AI provider."));
		gtk_dialog_run(GTK_DIALOG(info));
		gtk_widget_destroy(info);
		return;
	}

	ManageDialogData data = {0};
	data.session = session;
	data.on_updated = on_updated;
	data.user_data = user_data;

	data.dialog = gtk_dialog_new_with_buttons(_("Manage AI Providers"),
	                                          parent,
	                                          GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
	                                          _("_Close"), GTK_RESPONSE_CLOSE,
	                                          NULL);
	gtk_window_set_default_size(GTK_WINDOW(data.dialog), 780, 480);

	GtkWidget *content_area = gtk_dialog_get_content_area(GTK_DIALOG(data.dialog));
	GtkWidget *paned = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
	gtk_container_set_border_width(GTK_CONTAINER(paned), 8);
	gtk_box_pack_start(GTK_BOX(content_area), paned, TRUE, TRUE, 0);

	/* --- Left side: Provider List & Actions --- */
	GtkWidget *left_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
	gtk_container_set_border_width(GTK_CONTAINER(left_box), 4);

	GtkWidget *prov_lbl = gtk_label_new(_("<b>Configured Providers:</b>"));
	gtk_label_set_use_markup(GTK_LABEL(prov_lbl), TRUE);
	gtk_widget_set_halign(prov_lbl, GTK_ALIGN_START);
	gtk_box_pack_start(GTK_BOX(left_box), prov_lbl, FALSE, FALSE, 0);

	data.prov_store = gtk_list_store_new(PROV_NUM_COLS,
	                                      G_TYPE_STRING,   /* Name */
	                                      G_TYPE_STRING,   /* Type */
	                                      G_TYPE_STRING,   /* Status */
	                                      G_TYPE_STRING,   /* Color */
	                                      G_TYPE_POINTER); /* AIProviderConfig* */

	data.prov_tree = gtk_tree_view_new_with_model(GTK_TREE_MODEL(data.prov_store));
	gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(data.prov_tree), TRUE);

	GtkCellRenderer *name_rnd = gtk_cell_renderer_text_new();
	GtkTreeViewColumn *col_name = gtk_tree_view_column_new_with_attributes(_("Name"), name_rnd, "text", PROV_COL_NAME, NULL);
	gtk_tree_view_append_column(GTK_TREE_VIEW(data.prov_tree), col_name);

	GtkCellRenderer *type_rnd = gtk_cell_renderer_text_new();
	GtkTreeViewColumn *col_type = gtk_tree_view_column_new_with_attributes(_("Type"), type_rnd, "text", PROV_COL_TYPE, NULL);
	gtk_tree_view_append_column(GTK_TREE_VIEW(data.prov_tree), col_type);

	GtkCellRenderer *status_rnd = gtk_cell_renderer_text_new();
	GtkTreeViewColumn *col_status = gtk_tree_view_column_new_with_attributes(_("Status"), status_rnd, "text", PROV_COL_STATUS, "foreground", PROV_COL_COLOR, NULL);
	gtk_tree_view_append_column(GTK_TREE_VIEW(data.prov_tree), col_status);

	GtkWidget *prov_scroll = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(prov_scroll), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
	gtk_container_add(GTK_CONTAINER(prov_scroll), data.prov_tree);
	gtk_box_pack_start(GTK_BOX(left_box), prov_scroll, TRUE, TRUE, 0);

	/* Provider action buttons */
	GtkWidget *prov_btns = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	data.recheck_btn = gtk_button_new_with_label(_("Re-check"));
	data.edit_key_btn = gtk_button_new_with_label(_("Edit Key"));
	data.rename_btn = gtk_button_new_with_label(_("Rename"));
	data.delete_btn = gtk_button_new_with_label(_("Delete"));

	gtk_box_pack_start(GTK_BOX(prov_btns), data.recheck_btn, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(prov_btns), data.edit_key_btn, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(prov_btns), data.rename_btn, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(prov_btns), data.delete_btn, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(left_box), prov_btns, FALSE, FALSE, 0);

	gtk_paned_pack1(GTK_PANED(paned), left_box, TRUE, FALSE);

	/* --- Right side: Allowed Models --- */
	GtkWidget *right_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
	gtk_container_set_border_width(GTK_CONTAINER(right_box), 4);

	data.allowed_label = gtk_label_new(_("<b>Allowed Models:</b>"));
	gtk_label_set_use_markup(GTK_LABEL(data.allowed_label), TRUE);
	gtk_widget_set_halign(data.allowed_label, GTK_ALIGN_START);

	data.model_search_entry = gtk_search_entry_new();
	gtk_entry_set_placeholder_text(GTK_ENTRY(data.model_search_entry), _("Filter models..."));
	g_signal_connect(data.model_search_entry, "search-changed", G_CALLBACK(on_manage_search_changed), &data);

	data.model_store = gtk_list_store_new(MODEL_NUM_COLS, G_TYPE_BOOLEAN, G_TYPE_STRING, G_TYPE_STRING);
	data.model_filter = gtk_tree_model_filter_new(GTK_TREE_MODEL(data.model_store), NULL);
	gtk_tree_model_filter_set_visible_func(GTK_TREE_MODEL_FILTER(data.model_filter),
	                                       manage_model_filter_func,
	                                       &data,
	                                       NULL);

	data.model_tree = gtk_tree_view_new_with_model(data.model_filter);
	g_object_unref(data.model_filter);
	gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(data.model_tree), TRUE);

	GtkCellRenderer *toggle_rnd = gtk_cell_renderer_toggle_new();
	g_signal_connect(toggle_rnd, "toggled", G_CALLBACK(on_manage_model_toggled), &data);
	GtkTreeViewColumn *col_allow = gtk_tree_view_column_new_with_attributes(_("Allow"), toggle_rnd, "active", MODEL_COL_ACTIVE, NULL);
	gtk_tree_view_append_column(GTK_TREE_VIEW(data.model_tree), col_allow);

	GtkCellRenderer *model_name_rnd = gtk_cell_renderer_text_new();
	GtkTreeViewColumn *col_mname = gtk_tree_view_column_new_with_attributes(_("Model"), model_name_rnd, "text", MODEL_COL_NAME, NULL);
	gtk_tree_view_column_set_resizable(col_mname, TRUE);
	gtk_tree_view_append_column(GTK_TREE_VIEW(data.model_tree), col_mname);

	GtkCellRenderer *combo_name_rnd = gtk_cell_renderer_text_new();
	g_object_set(combo_name_rnd, "editable", TRUE, NULL);
	g_signal_connect(combo_name_rnd, "edited", G_CALLBACK(on_manage_model_name_edited), &data);
	GtkTreeViewColumn *col_cname = gtk_tree_view_column_new_with_attributes(_("Name"), combo_name_rnd, "text", MODEL_COL_COMBO_NAME, NULL);
	gtk_tree_view_column_set_resizable(col_cname, TRUE);
	gtk_tree_view_column_set_expand(col_cname, TRUE);
	gtk_tree_view_append_column(GTK_TREE_VIEW(data.model_tree), col_cname);

	GtkWidget *model_scroll = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(model_scroll), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
	gtk_container_add(GTK_CONTAINER(model_scroll), data.model_tree);

	GtkWidget *model_btns = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	data.select_all_btn = gtk_button_new_with_label(_("Select All"));
	data.clear_all_btn = gtk_button_new_with_label(_("Clear All"));
	gtk_box_pack_start(GTK_BOX(model_btns), data.select_all_btn, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(model_btns), data.clear_all_btn, TRUE, TRUE, 0);

	gtk_box_pack_start(GTK_BOX(right_box), data.allowed_label, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(right_box), data.model_search_entry, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(right_box), model_scroll, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(right_box), model_btns, FALSE, FALSE, 0);

	gtk_paned_pack2(GTK_PANED(paned), right_box, TRUE, FALSE);

	GtkTreeSelection *prov_sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(data.prov_tree));
	g_signal_connect(prov_sel, "changed", G_CALLBACK(on_manage_prov_selection_changed), &data);
	g_signal_connect(data.recheck_btn, "clicked", G_CALLBACK(on_manage_recheck_clicked), &data);
	g_signal_connect(data.edit_key_btn, "clicked", G_CALLBACK(on_manage_edit_key_clicked), &data);
	g_signal_connect(data.rename_btn, "clicked", G_CALLBACK(on_manage_rename_clicked), &data);
	g_signal_connect(data.delete_btn, "clicked", G_CALLBACK(on_manage_delete_clicked), &data);
	g_signal_connect(data.select_all_btn, "clicked", G_CALLBACK(on_manage_select_all), &data);
	g_signal_connect(data.clear_all_btn, "clicked", G_CALLBACK(on_manage_clear_all), &data);

	gtk_paned_set_position(GTK_PANED(paned), 340);
	reload_provider_tree(&data, ai_provider);

	gtk_widget_show_all(content_area);

	gtk_dialog_run(GTK_DIALOG(data.dialog));

	if (data.cancellable)
	{
		g_cancellable_cancel(data.cancellable);
		g_object_unref(data.cancellable);
	}
	g_free(data.recheck_provider);
	g_free(data.model_filter_text);
	gtk_widget_destroy(data.dialog);

	if (on_updated)
		on_updated(user_data);
}
