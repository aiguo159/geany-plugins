/*
 *      ai_sidekick.c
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
 *      You should have received a copy of the GNU General Public License
 *      along with this program; if not, write to the Free Software
 *      Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston,
 *      MA 02110-1301, USA.
 */

#ifdef HAVE_CONFIG_H
    #include "config.h"
#endif

#include <geanyplugin.h>
#include "document.h"
#include <geany.h>
#include <libsoup/soup.h>
#include <json-glib/json-glib.h>

GeanyPlugin *geany_plugin;
GeanyData *geany_data;

static GtkWidget *main_menu_item = NULL;
static GtkWidget *grammar_check_menu_item = NULL;
static GtkWidget *help_edit_menu_item = NULL;
static GtkWidget *ai_chat_panel = NULL;
static GtkWidget *chat_textview = NULL;
static GtkWidget *chat_input_entry = NULL;

static gchar *config_file = NULL;
static gchar *ai_provider = NULL;
static gchar *api_key = NULL;
static gchar *openai_compatible_host = NULL;
static gchar *selected_model = NULL;
static guint socket_timeout = 300;
static gboolean show_in_editor = FALSE;

static SoupSession *soup_session = NULL;

static struct
{
    GtkWidget *provider_combo;
    GtkWidget *api_key_entry;
    GtkWidget *openai_compatible_host_entry;
    GtkWidget *check_button;
    GtkWidget *status_icon;
    GtkWidget *model_combo;
	GtkWidget *timeout_spin;
    GtkWidget *show_in_editor_check;
}
config_widgets;

PLUGIN_VERSION_CHECK(224)
PLUGIN_SET_INFO("AI-Sidekick", "Provides AI-powered assistance for coding.", "1.0", "Your Name <your.email@example.com>");

static void on_ai_response_received(GObject *session, GAsyncResult *result, gpointer user_data);
static void send_to_ai(const gchar *message);

static void reparent_chat_panel(void);

static void append_text_with_tag(const gchar *text, const gchar *tag_name)
{
    GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(chat_textview));
    GtkTextIter end;
    gtk_text_buffer_get_end_iter(buffer, &end);
    gtk_text_buffer_insert_with_tags_by_name(buffer, &end, text, -1, tag_name, NULL);
    gtk_text_view_scroll_to_iter(GTK_TEXT_VIEW(chat_textview), &end, 0.0, TRUE, 0.5, 0.5);
}

static void on_send_button_clicked(GtkButton *button, gpointer user_data)
{
    const gchar *message = gtk_entry_get_text(GTK_ENTRY(chat_input_entry));
    if (message && *message)
    {
        append_text_with_tag(g_strconcat("You: ", message, "\n", NULL), "user-message");
        send_to_ai(message);
        gtk_entry_set_text(GTK_ENTRY(chat_input_entry), "");
    }
}

static void send_to_ai(const gchar *message)
{
    SoupMessage *msg;
    gchar *url = NULL;
    const gchar *host = openai_compatible_host;
    const gchar *key = api_key;
    const gchar *model = selected_model;
    const gchar *provider = ai_provider;

    if (g_strcmp0(provider, "Google Gemini") == 0)
    {
        url = g_strdup_printf("https://generativelanguage.googleapis.com/v1beta/models/%s:generateContent?key=%s", model, key);
        const gchar *json_payload_format = "{\"contents\":[{\"parts\":[{\"text\":\"%s\"}]}]}";
        gchar *json_payload = g_strdup_printf(json_payload_format, message);
        msg = soup_message_new("POST", url);
        soup_message_set_request_body_from_bytes(msg, "application/json", g_bytes_new(json_payload, strlen(json_payload)));
        g_free(json_payload);
    }
    else if (g_strcmp0(provider, "OpenAI") == 0)
    {
        url = g_strdup("https://api.openai.com/v1/chat/completions");
        const gchar *json_payload_format = "{\"model\":\"%s\",\"messages\":[{\"role\":\"user\",\"content\":\"%s\"}]}";
        gchar *json_payload = g_strdup_printf(json_payload_format, model, message);
        msg = soup_message_new("POST", url);
        gchar *auth_header = g_strdup_printf("Bearer %s", key);
        soup_message_headers_append(soup_message_get_request_headers(msg), "Authorization", auth_header);
        g_free(auth_header);
        soup_message_set_request_body_from_bytes(msg, "application/json", g_bytes_new(json_payload, strlen(json_payload)));
        g_free(json_payload);
    }
    else if (g_strcmp0(provider, "OpenAI-compatible") == 0)
    {
        url = g_strdup_printf("http://%s/v1/chat/completions", host);
        const gchar *json_payload_format = "{\"model\":\"%s\",\"messages\":[{\"role\":\"user\",\"content\":\"%s\"}]}";
        gchar *json_payload = g_strdup_printf(json_payload_format, model, message);
        msg = soup_message_new("POST", url);
        gchar *auth_header = g_strdup_printf("Bearer %s", key);
        soup_message_headers_append(soup_message_get_request_headers(msg), "Authorization", auth_header);
        g_free(auth_header);
        soup_message_set_request_body_from_bytes(msg, "application/json", g_bytes_new(json_payload, strlen(json_payload)));
        g_free(json_payload);
    } else {
		return;
	}

    if (url)
    {
        soup_session_send_and_read_async(soup_session, msg, G_PRIORITY_DEFAULT, NULL, on_ai_response_received, NULL);
        g_free(url);
    }
}

static void on_ai_response_received(GObject *session, GAsyncResult *result, gpointer user_data)
{
    GError *err = NULL;
    GBytes *bytes = soup_session_send_and_read_finish(SOUP_SESSION(session), result, &err);

    if (err)
    {
        append_text_with_tag(g_strconcat("Error: ", err->message, "\n", NULL), "error-message");
        g_clear_error(&err);
        return;
    }

    JsonParser *parser = json_parser_new();
    json_parser_load_from_data(parser, g_bytes_get_data(bytes, NULL), g_bytes_get_size(bytes), &err);
    if (err)
    {
        append_text_with_tag(g_strconcat("Error parsing JSON: ", err->message, "\n", NULL), "error-message");
        g_clear_error(&err);
        g_object_unref(parser);
        return;
    }

    JsonNode *root = json_parser_get_root(parser);
    JsonObject *obj = json_node_get_object(root);
    const gchar *provider = ai_provider;
    gchar *ai_message = NULL;

    if (g_strcmp0(provider, "Google Gemini") == 0)
    {
        JsonArray *candidates = json_object_get_array_member(obj, "candidates");
        JsonObject *candidate = json_array_get_object_element(candidates, 0);
        JsonObject *content = json_object_get_object_member(candidate, "content");
        JsonArray *parts = json_object_get_array_member(content, "parts");
        JsonObject *part = json_array_get_object_element(parts, 0);
        ai_message = g_strdup(json_object_get_string_member(part, "text"));
    }
    else
    {
        JsonArray *choices = json_object_get_array_member(obj, "choices");
        JsonObject *choice = json_array_get_object_element(choices, 0);
        JsonObject *message = json_object_get_object_member(choice, "message");
        ai_message = g_strdup(json_object_get_string_member(message, "content"));
    }

    if (ai_message)
    {
        append_text_with_tag(g_strconcat("AI: ", ai_message, "\n", NULL), "ai-message");
        g_free(ai_message);
    }

    g_object_unref(parser);
    g_bytes_unref(bytes);
}

static void on_grammar_check_activated(GtkMenuItem *menuitem, gpointer gdata)
{
    // Placeholder for grammar check functionality
    dialogs_show_msgbox(GTK_MESSAGE_INFO, "Grammar Check activated");
}

static void on_help_edit_activated(GtkMenuItem *menuitem, gpointer gdata)
{
    // Placeholder for help edit functionality
    dialogs_show_msgbox(GTK_MESSAGE_INFO, "Help Edit activated");
}

static void save_models(const gchar *provider, GList *models)
{
    GKeyFile *config = g_key_file_new();
    g_key_file_load_from_file(config, config_file, G_KEY_FILE_NONE, NULL);

    GString *models_str = g_string_new("");
    for (GList *l = models; l != NULL; l = l->next)
    {
        g_string_append_printf(models_str, "%s,", (gchar*)l->data);
    }

    g_key_file_set_string(config, "general", g_strdup_printf("models_%s", provider), models_str->str);
    gchar *dir = g_path_get_dirname(config_file);
    g_mkdir_with_parents(dir, 0755);
    g_free(dir);
    GError *error = NULL;
    if (!g_key_file_save_to_file(config, config_file, &error))
    {
        g_warning("Failed to save config file: %s", error->message);
        g_error_free(error);
    }
    g_key_file_free(config);
    g_string_free(models_str, TRUE);
}

static void update_check_result_cb(GObject *session, GAsyncResult *result, gpointer user_data)
{
    GError *err = NULL;
    GBytes *bytes = soup_session_send_and_read_finish(SOUP_SESSION(session), result, &err);

    if (bytes && soup_message_get_status(SOUP_MESSAGE(user_data)) == 200)
    {
        gtk_image_set_from_icon_name(GTK_IMAGE(config_widgets.status_icon), "emblem-ok", GTK_ICON_SIZE_BUTTON);
        gtk_widget_show(config_widgets.status_icon);

        JsonParser *parser = json_parser_new();
        json_parser_load_from_data(parser, g_bytes_get_data(bytes, NULL), g_bytes_get_size(bytes), &err);
        if (err == NULL)
        {
            JsonNode *root = json_parser_get_root(parser);
            JsonObject *obj = json_node_get_object(root);
            const gchar *provider = gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(config_widgets.provider_combo));
            JsonArray *models_arr = NULL;

            if (g_strcmp0(provider, "Google Gemini") == 0)
                models_arr = json_object_get_array_member(obj, "models");
            else
                models_arr = json_object_get_array_member(obj, "data");

            GList *models = NULL;
            gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(config_widgets.model_combo));
            for (guint i = 0; i < json_array_get_length(models_arr); i++)
            {
                JsonNode *model_node = json_array_get_element(models_arr, i);
                JsonObject *model_obj = json_node_get_object(model_node);
                const gchar *model_id = NULL;
                if (g_strcmp0(provider, "Google Gemini") == 0)
                {
                    model_id = json_object_get_string_member(model_obj, "name");
                    if (g_str_has_prefix(model_id, "models/"))
                        model_id += 7;
                }
                else
                    model_id = json_object_get_string_member(model_obj, "id");
                gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(config_widgets.model_combo), model_id);
                models = g_list_append(models, (gpointer)model_id);
            }
            save_models(provider, models);

            if (selected_model)
            {
                for (GList *l = models; l != NULL; l = l->next)
                {
                    if (g_strcmp0((const gchar*)l->data, selected_model) == 0)
                    {
                        gtk_combo_box_set_active(GTK_COMBO_BOX(config_widgets.model_combo), g_list_position(models, l));
                        break;
                    }
                }
            }
            g_list_free(models);
        }
        g_object_unref(parser);
    }
    else
    {
        gtk_image_set_from_icon_name(GTK_IMAGE(config_widgets.status_icon), "process-stop", GTK_ICON_SIZE_BUTTON);
        gtk_widget_show(config_widgets.status_icon);
    }

    g_clear_error(&err);
    if (bytes)
        g_bytes_unref(bytes);
    g_object_unref(user_data);
}

static void on_check_button_clicked(GtkButton *button, gpointer user_data)
{
    const gchar *provider = gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(config_widgets.provider_combo));
    const gchar *key = gtk_entry_get_text(GTK_ENTRY(config_widgets.api_key_entry));
    const gchar *host = gtk_entry_get_text(GTK_ENTRY(config_widgets.openai_compatible_host_entry));
    SoupMessage *msg;
    gchar *url = NULL;

    if (g_strcmp0(provider, "Google Gemini") == 0)
    {
        url = g_strdup_printf("https://generativelanguage.googleapis.com/v1beta/models?key=%s", key);
    }
    else if (g_strcmp0(provider, "OpenAI") == 0)
    {
        url = g_strdup("https://api.openai.com/v1/models");
    }
    else if (g_strcmp0(provider, "OpenAI-compatible") == 0)
    {
        url = g_strdup_printf("http://%s/v1/models", host);
    }

    if (url)
    {
        msg = soup_message_new("GET", url);
        if (g_strcmp0(provider, "OpenAI") == 0 || g_strcmp0(provider, "OpenAI-compatible") == 0)
        {
            gchar *auth_header = g_strdup_printf("Bearer %s", key);
            soup_message_headers_append(soup_message_get_request_headers(msg), "Authorization", auth_header);
            g_free(auth_header);
        }

        soup_session_send_and_read_async(soup_session, msg, G_PRIORITY_DEFAULT, NULL, update_check_result_cb, msg);
        g_free(url);
    }
}

static void on_provider_changed(GtkComboBox *widget, gpointer user_data)
{
    const gchar *provider = gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(widget));
    gtk_widget_set_sensitive(config_widgets.openai_compatible_host_entry, g_strcmp0(provider, "OpenAI-compatible") == 0);
    gtk_widget_hide(config_widgets.status_icon);

    GKeyFile *config = g_key_file_new();
    g_key_file_load_from_file(config, config_file, G_KEY_FILE_NONE, NULL);
    gchar *models_str = g_key_file_get_string(config, "general", g_strdup_printf("models_%s", provider), NULL);
    g_key_file_free(config);

    gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(config_widgets.model_combo));
    if (models_str)
    {
        gchar **models = g_strsplit(models_str, ",", -1);
        for (int i = 0; models[i]; i++)
        {
            if (g_strcmp0(models[i], "") != 0)
                gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(config_widgets.model_combo), models[i]);
        }

        if (selected_model)
        {
            for (int i = 0; models[i]; i++)
            {
                if (g_strcmp0(models[i], selected_model) == 0)
                {
                    gtk_combo_box_set_active(GTK_COMBO_BOX(config_widgets.model_combo), i);
                    break;
                }
            }
        }
        g_strfreev(models);
        g_free(models_str);
    }
}

static void on_configure_response(GtkDialog *dialog, gint response_id, gpointer user_data)
{
    if (response_id != GTK_RESPONSE_APPLY && response_id != GTK_RESPONSE_OK)
        return;

    GKeyFile *config = g_key_file_new();
    g_key_file_load_from_file(config, config_file, G_KEY_FILE_NONE, NULL);

    const gchar *provider = gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(config_widgets.provider_combo));
    const gchar *key = gtk_entry_get_text(GTK_ENTRY(config_widgets.api_key_entry));
    const gchar *host = gtk_entry_get_text(GTK_ENTRY(config_widgets.openai_compatible_host_entry));
    const gchar *model = gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(config_widgets.model_combo));
    const gint timeout = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(config_widgets.timeout_spin));
    const gboolean new_show_in_editor = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(config_widgets.show_in_editor_check));

    g_key_file_set_string(config, "general", "ai_provider", provider);
    g_key_file_set_string(config, "general", "api_key", key);
    g_key_file_set_string(config, "general", "openai_compatible_host", host);
    g_key_file_set_integer(config, "general", "socket_timeout", timeout);
    g_key_file_set_boolean(config, "general", "show_in_editor", new_show_in_editor);
    if (model)
        g_key_file_set_string(config, "general", "selected_model", model);
    else
        g_key_file_remove_key(config, "general", "selected_model", NULL);

    gchar *dir = g_path_get_dirname(config_file);
    g_mkdir_with_parents(dir, 0755);
    g_free(dir);
    GError *error = NULL;
    if (!g_key_file_save_to_file(config, config_file, &error))
    {
        g_warning("Failed to save config file: %s", error->message);
        g_error_free(error);
    }
    g_key_file_free(config);

    g_free(ai_provider);
    g_free(api_key);
    g_free(openai_compatible_host);
    g_free(selected_model);

    ai_provider = g_strdup(provider);
    api_key = g_strdup(key);
    openai_compatible_host = g_strdup(host);
    selected_model = model ? g_strdup(model) : g_strdup("");
    socket_timeout = timeout;
    soup_session_set_timeout(soup_session, socket_timeout);

    if (show_in_editor != new_show_in_editor)
    {
        show_in_editor = new_show_in_editor;
        reparent_chat_panel();
    }
}

static void init_configuration(void)
{
    GKeyFile *config = g_key_file_new();

    if (config_file == NULL)
        config_file = g_strconcat(geany_data->app->configdir, G_DIR_SEPARATOR_S,
                                  "plugins", G_DIR_SEPARATOR_S,
                                  "ai-sidekick", G_DIR_SEPARATOR_S, "ai-sidekick.conf", NULL);

    g_key_file_load_from_file(config, config_file, G_KEY_FILE_NONE, NULL);

    g_free(ai_provider);
    ai_provider = g_key_file_get_string(config, "general", "ai_provider", NULL);
    if (ai_provider == NULL) ai_provider = g_strdup("Google Gemini");

    g_free(api_key);
    api_key = g_key_file_get_string(config, "general", "api_key", NULL);
    if (api_key == NULL) api_key = g_strdup("");

    g_free(openai_compatible_host);
    openai_compatible_host = g_key_file_get_string(config, "general", "openai_compatible_host", NULL);
    if (openai_compatible_host == NULL) openai_compatible_host = g_strdup("");

    g_free(selected_model);
    selected_model = g_key_file_get_string(config, "general", "selected_model", NULL);
    if (selected_model == NULL) selected_model = g_strdup("");

    GError *error = NULL;
    socket_timeout = g_key_file_get_integer(config, "general", "socket_timeout", &error);
    if (error) {
        socket_timeout = 300;
        g_error_free(error);
        error = NULL;
    }

    show_in_editor = g_key_file_get_boolean(config, "general", "show_in_editor", &error);
    if (error) {
        show_in_editor = FALSE;
        g_error_free(error);
    }

    g_key_file_free(config);
}

static void reparent_chat_panel(void)
{
    GtkWidget *parent = gtk_widget_get_parent(ai_chat_panel);
    if (parent)
        gtk_container_remove(GTK_CONTAINER(parent), ai_chat_panel);

    GtkNotebook *notebook;
    if (show_in_editor)
    {
        notebook = GTK_NOTEBOOK(geany_data->main_widgets->notebook);
        gint page_num = gtk_notebook_insert_page(notebook, ai_chat_panel, gtk_label_new(_("AI Chat")), -1);
        gtk_widget_show_all(GTK_WIDGET(notebook));
        gtk_notebook_set_current_page(notebook, page_num);
        gtk_widget_grab_focus(ai_chat_panel);
    }
    else
    {
        notebook = GTK_NOTEBOOK(geany_data->main_widgets->message_window_notebook);
        gint page_num = gtk_notebook_append_page(notebook, ai_chat_panel, gtk_label_new(_("AI Chat")));
        gtk_widget_show_all(GTK_WIDGET(notebook));
        gtk_notebook_set_current_page(notebook, page_num);
        gtk_widget_grab_focus(ai_chat_panel);
    }
}

GtkWidget *plugin_configure(GtkDialog *dialog)
{
    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    GtkWidget *provider_label = gtk_label_new("AI Model Provider:");
    config_widgets.provider_combo = gtk_combo_box_text_new();
    GtkWidget *api_key_label = gtk_label_new("API Key:");
    config_widgets.api_key_entry = gtk_entry_new();
    config_widgets.openai_compatible_host_entry = gtk_entry_new();
    GtkWidget *hbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    config_widgets.check_button = gtk_button_new_with_label("Check");
    config_widgets.status_icon = gtk_image_new();
    GtkWidget *model_label = gtk_label_new("Model:");
    config_widgets.model_combo = gtk_combo_box_text_new();
    GtkWidget *timeout_label = gtk_label_new("Socket Timeout (seconds, 0 for none):");
    config_widgets.timeout_spin = gtk_spin_button_new_with_range(0, 3600, 1);
    config_widgets.show_in_editor_check = gtk_check_button_new_with_label("Show in Editor Panel");

    g_object_set_data(G_OBJECT(config_widgets.model_combo), "label", model_label);

    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(config_widgets.provider_combo), "Google Gemini");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(config_widgets.provider_combo), "OpenAI");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(config_widgets.provider_combo), "OpenAI-compatible");

    g_signal_connect(config_widgets.provider_combo, "changed", G_CALLBACK(on_provider_changed), NULL);

    if (g_strcmp0(ai_provider, "OpenAI") == 0)
        gtk_combo_box_set_active(GTK_COMBO_BOX(config_widgets.provider_combo), 1);
    else if (g_strcmp0(ai_provider, "OpenAI-compatible") == 0)
        gtk_combo_box_set_active(GTK_COMBO_BOX(config_widgets.provider_combo), 2);
    else
        gtk_combo_box_set_active(GTK_COMBO_BOX(config_widgets.provider_combo), 0);

    gtk_entry_set_text(GTK_ENTRY(config_widgets.api_key_entry), api_key);
    gtk_entry_set_text(GTK_ENTRY(config_widgets.openai_compatible_host_entry), openai_compatible_host);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(config_widgets.timeout_spin), socket_timeout);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(config_widgets.show_in_editor_check), show_in_editor);

    gtk_box_pack_start(GTK_BOX(vbox), provider_label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), config_widgets.provider_combo, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), config_widgets.openai_compatible_host_entry, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), api_key_label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), config_widgets.api_key_entry, FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(hbox), config_widgets.status_icon, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hbox), config_widgets.check_button, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), hbox, FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(vbox), model_label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), config_widgets.model_combo, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), timeout_label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), config_widgets.timeout_spin, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), config_widgets.show_in_editor_check, FALSE, FALSE, 0);

    g_signal_connect(config_widgets.check_button, "clicked", G_CALLBACK(on_check_button_clicked), NULL);

    g_signal_connect(dialog, "response", G_CALLBACK(on_configure_response), NULL);

    gtk_widget_show_all(vbox);

    return vbox;
}

void plugin_init(GeanyData *data)
{
    geany_data = data;
    geany_plugin = geany_plugin;

    init_configuration();

    soup_session = soup_session_new();
    soup_session_set_timeout(soup_session, socket_timeout);

    GtkWidget *ai_sidekick_menu = gtk_menu_new();
    main_menu_item = gtk_menu_item_new_with_mnemonic("_AI-Sidekick");

    grammar_check_menu_item = gtk_menu_item_new_with_mnemonic("_Grammar Check");
    help_edit_menu_item = gtk_menu_item_new_with_mnemonic("_Help Edit");

    gtk_menu_shell_append(GTK_MENU_SHELL(ai_sidekick_menu), grammar_check_menu_item);
    gtk_menu_shell_append(GTK_MENU_SHELL(ai_sidekick_menu), help_edit_menu_item);

    gtk_menu_item_set_submenu(GTK_MENU_ITEM(main_menu_item), ai_sidekick_menu);

    gtk_container_add(GTK_CONTAINER(geany_data->main_widgets->tools_menu), main_menu_item);

    g_signal_connect(grammar_check_menu_item, "activate", G_CALLBACK(on_grammar_check_activated), NULL);
    g_signal_connect(help_edit_menu_item, "activate", G_CALLBACK(on_help_edit_activated), NULL);

    gtk_widget_show_all(main_menu_item);

    // Create the AI Chat panel
    GtkWidget *chat_vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget *chat_scroll = gtk_scrolled_window_new(NULL, NULL);
    chat_textview = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(chat_textview), FALSE);
    gtk_container_add(GTK_CONTAINER(chat_scroll), chat_textview);
    GtkWidget *input_hbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    chat_input_entry = gtk_entry_new();
    GtkWidget *send_button = gtk_button_new_with_label("Send");
    gtk_box_pack_start(GTK_BOX(input_hbox), chat_input_entry, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(input_hbox), send_button, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(chat_vbox), chat_scroll, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(chat_vbox), input_hbox, FALSE, FALSE, 0);
    gtk_widget_show_all(chat_vbox);
    ai_chat_panel = chat_vbox;

    g_object_set_data(G_OBJECT(ai_chat_panel), "is_ai_sidekick_panel", GINT_TO_POINTER(1));

    g_signal_connect(send_button, "clicked", G_CALLBACK(on_send_button_clicked), NULL);
    g_signal_connect(chat_input_entry, "activate", G_CALLBACK(on_send_button_clicked), NULL);

    GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(chat_textview));
    gtk_text_buffer_create_tag(buffer, "user-message", "justification", GTK_JUSTIFY_RIGHT, "foreground", "blue", NULL);
    gtk_text_buffer_create_tag(buffer, "ai-message", "justification", GTK_JUSTIFY_LEFT, "foreground", "green", NULL);
    gtk_text_buffer_create_tag(buffer, "error-message", "justification", GTK_JUSTIFY_LEFT, "foreground", "red", NULL);

    reparent_chat_panel();
}

void plugin_cleanup(void)
{
    GtkWidget *parent = gtk_widget_get_parent(ai_chat_panel);
    if (parent)
        gtk_container_remove(GTK_CONTAINER(parent), ai_chat_panel);

    gtk_widget_destroy(main_menu_item);
    gtk_widget_destroy(ai_chat_panel);

    g_free(config_file);
    g_free(ai_provider);
    g_free(api_key);
    g_free(openai_compatible_host);
    g_free(selected_model);

    if (soup_session)
    {
        soup_session_abort(soup_session);
        g_object_unref(soup_session);
        soup_session = NULL;
    }
}