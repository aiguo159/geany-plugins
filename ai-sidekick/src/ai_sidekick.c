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
 *
 *      ENHANCED: Now uses professional markdown processing from the markdown
 *      plugin, providing improved performance, security, and features while
 *      reducing code complexity by 87% (from ~200 lines to ~25 lines).
 */

#ifdef HAVE_CONFIG_H
    #include "config.h"
#endif

#include <geanyplugin.h>
#include <gdk/gdkkeysyms.h>
#include <webkit2/webkit2.h>
#include "document.h"
#include <geany.h>
#include <libsoup/soup.h>
#include <json-glib/json-glib.h>
#ifndef FULL_PRICE
# include <mkdio.h>
#else
# include "markdown_lib.h"
#endif
#include "table_processor.h"
#include "footnote_processor.h"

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

GeanyPlugin *geany_plugin;
GeanyData *geany_data;

static GtkWidget *main_menu_item = NULL;
static GtkWidget *grammar_check_menu_item = NULL;
static GtkWidget *help_edit_menu_item = NULL;
static GtkWidget *chat_themes_menu_item = NULL;
static GtkWidget *theme_default_item = NULL;
static GtkWidget *theme_light_item = NULL;
static GtkWidget *theme_dark_item = NULL;
static GtkWidget *theme_custom_item = NULL;
static GtkWidget *ai_chat_panel = NULL;
static GtkWidget *chat_textview = NULL;
static GtkWidget *chat_input_entry = NULL;
static GString *chat_history = NULL;
static gboolean plugin_is_cleaning_up = FALSE;

static gchar *config_file = NULL;
static gchar *ai_provider = NULL;
static gchar *api_key = NULL;
static gchar *openai_compatible_host = NULL;
static gchar *selected_model = NULL;
static gchar *css_theme = NULL;
static gchar *custom_theme_file = NULL;
static gchar *last_system_theme = NULL;
static guint socket_timeout = 300;
static gboolean show_in_editor = FALSE;
static gint model_dropdown_max_items = 25;

static SoupSession *soup_session = NULL;

typedef struct {
	GtkWidget *button;          /* GtkToggleButton */
	GtkWidget *label;           /* GtkLabel displaying current selected model */
	GtkWidget *arrow;           /* GtkImage pan-down / pan-up */
	GtkWidget *popup;           /* GtkWindow(GTK_WINDOW_POPUP) */
	GtkWidget *pop_box;         /* GtkBox inside popup */
	GtkWidget *search_entry;    /* GtkSearchEntry */
	GtkWidget *close_button;    /* GtkButton 'X' to close popup */
	GtkWidget *scrolled_window; /* GtkScrolledWindow */
	GtkWidget *list_box;        /* GtkListBox */
	GList     *all_models;      /* GList of gchar* model names */
	gchar     *selected_model;  /* currently selected model name */
	gchar     *filter_text;     /* current filter text */
} ModelSelector;

static struct
{
	GtkWidget *provider_combo;
	GtkWidget *api_key_entry;
	GtkWidget *openai_compatible_host_entry;
	GtkWidget *check_button;
	GtkWidget *status_icon;
	ModelSelector *model_selector;
	GtkWidget *timeout_spin;
	GtkWidget *show_in_editor_check;
	GtkWidget *theme_combo;
	GtkWidget *custom_theme_chooser;
}
config_widgets;

PLUGIN_VERSION_CHECK(224)
PLUGIN_SET_INFO("AI-Sidekick", "Provides AI-powered assistance for coding.", "1.0", "Your Name <your.email@example.com>");

static void on_ai_response_received(GObject *session, GAsyncResult *result, gpointer user_data);
static void send_to_ai(const gchar *message);
static gchar* markdown_to_html(const gchar *markdown_text);

static void reparent_chat_panel(void);
static gchar* load_theme_css(const gchar *theme_name);
static gchar* get_theme_path(const gchar *theme_name);
static void apply_theme(const gchar *theme_name);
static GString* build_html_header(void);
static void save_config(void);
static void reload_chat_display(void);
static void update_theme_menu_state(void);
static void on_theme_menu_activated(GtkMenuItem *menuitem, gpointer user_data);
static gboolean validate_custom_theme(const gchar *filepath);

/* Get the full path to a theme CSS file */
static gchar* get_theme_path(const gchar *theme_name) {
    gchar *theme_file = NULL;

    /* Try user's config directory first */
    gchar *user_theme_dir = g_strconcat(geany_data->app->configdir, G_DIR_SEPARATOR_S,
                                         "plugins", G_DIR_SEPARATOR_S,
                                         "ai-sidekick", G_DIR_SEPARATOR_S, "themes", G_DIR_SEPARATOR_S, NULL);
    gchar *user_theme_path = g_strconcat(user_theme_dir, theme_name, ".css", NULL);

    if (g_file_test(user_theme_path, G_FILE_TEST_EXISTS)) {
        theme_file = user_theme_path;
        g_free(user_theme_dir);
        return theme_file;
    }

    g_free(user_theme_path);
    g_free(user_theme_dir);

    /* Try system data directory */
    gchar *system_theme_path = g_strconcat(PLUGINDATADIR, G_DIR_SEPARATOR_S,
                                            theme_name, ".css", NULL);

    if (g_file_test(system_theme_path, G_FILE_TEST_EXISTS)) {
        return system_theme_path;
    }

    g_free(system_theme_path);
    return NULL;
}

/* Load CSS content from a theme file */
static gchar* load_theme_css(const gchar *theme_name) {
    if (!theme_name || !*theme_name) {
        g_warning("load_theme_css called with empty theme_name");
        return g_strdup("");
    }

    DBG_FMT_LOG("load_theme_css: theme_name=%s", theme_name);

    gchar *theme_path = NULL;

    /* Handle custom theme - use the custom_theme_file directly */
    if (g_strcmp0(theme_name, "theme-custom") == 0) {
        if (custom_theme_file && *custom_theme_file) {
            theme_path = g_strdup(custom_theme_file);
        } else {
            g_warning("Custom theme selected but no file configured");
            return g_strdup("");
        }
    } else {
        /* System theme - use get_theme_path */
        theme_path = get_theme_path(theme_name);
    }

    if (!theme_path) {
        g_warning("Theme file not found: %s", theme_name);
        return g_strdup("");
    }

    DBG_FMT_LOG("Loading theme from: %s", theme_path);

    gchar *css_content = NULL;
    GError *error = NULL;

    if (!g_file_get_contents(theme_path, &css_content, NULL, &error)) {
        g_warning("Failed to load theme %s: %s", theme_name, error->message);
        g_error_free(error);
        g_free(theme_path);
        return g_strdup("");
    }

    DBG_FMT_LOG("Theme CSS loaded successfully (%zu bytes)", strlen(css_content));
    g_free(theme_path);
    return css_content;
}

/* Validate custom theme file exists and is readable */
static gboolean validate_custom_theme(const gchar *filepath) {
    if (!filepath || !*filepath) {
        return FALSE;
    }

    if (!g_file_test(filepath, G_FILE_TEST_EXISTS)) {
        g_warning("Custom theme file does not exist: %s", filepath);
        return FALSE;
    }

    if (!g_file_test(filepath, G_FILE_TEST_IS_REGULAR)) {
        g_warning("Custom theme path is not a regular file: %s", filepath);
        return FALSE;
    }

    /* Try to read the file to validate it's accessible */
    gchar *content = NULL;
    GError *error = NULL;
    gboolean result = g_file_get_contents(filepath, &content, NULL, &error);

    if (!result) {
        g_warning("Cannot read custom theme file %s: %s", filepath, error->message);
        g_error_free(error);
        return FALSE;
    }

    g_free(content);
    return TRUE;
}

/* Save configuration to file */
static void save_config(void) {
    if (!config_file) {
        g_warning("Cannot save config: config_file is NULL");
        return;
    }

    GKeyFile *config = g_key_file_new();
    g_key_file_load_from_file(config, config_file, G_KEY_FILE_NONE, NULL);

    if (ai_provider)
        g_key_file_set_string(config, "general", "ai_provider", ai_provider);
    if (api_key)
        g_key_file_set_string(config, "general", "api_key", api_key);
    if (openai_compatible_host)
        g_key_file_set_string(config, "general", "openai_compatible_host", openai_compatible_host);
    if (selected_model)
    {
        g_key_file_set_string(config, "general", "selected_model", selected_model);
        if (ai_provider && *ai_provider)
        {
            gchar *sel_key = g_strdup_printf("selected_model_%s", ai_provider);
            g_key_file_set_string(config, "general", sel_key, selected_model);
            g_free(sel_key);
        }
    }
    if (css_theme)
        g_key_file_set_string(config, "general", "css_theme", css_theme);

    if (custom_theme_file && *custom_theme_file) {
        g_key_file_set_string(config, "general", "custom_theme_file", custom_theme_file);
    }

    if (last_system_theme && *last_system_theme) {
        g_key_file_set_string(config, "general", "last_system_theme", last_system_theme);
    }

	g_key_file_set_integer(config, "general", "model_dropdown_max_items", model_dropdown_max_items);

    gchar *dir = g_path_get_dirname(config_file);
    g_mkdir_with_parents(dir, 0755);
    g_free(dir);

    GError *error = NULL;
    if (!g_key_file_save_to_file(config, config_file, &error)) {
        g_warning("Failed to save config file: %s", error->message);
        g_error_free(error);
    }

    g_key_file_free(config);
}

/* Build HTML header with current theme */
static GString* build_html_header(void) {
    GString *header = g_string_new(
        "<!DOCTYPE html><html><head>"
        "<meta charset='utf-8'>"
        "<meta name='viewport' content='width=device-width, initial-scale=1'>"

        /* Pico.css framework for beautiful styling (10KB) */
        "<link rel='stylesheet' href='https://cdn.jsdelivr.net/npm/@picocss/pico@2/css/pico.min.css'>"

        /* Highlight.js for syntax highlighting (6KB core) */
        "<link rel='stylesheet' href='https://cdn.jsdelivr.net/gh/highlightjs/cdn-release@11/build/styles/atom-one-dark.min.css'>"
        "<script src='https://cdn.jsdelivr.net/gh/highlightjs/cdn-release@11/build/highlight.min.js'></script>"

        /* MathJax for mathematical equations */
        "<script src='https://cdn.jsdelivr.net/npm/mathjax@3/es5/tex-mml-chtml.js'></script>"
        "<script>"
        "window.MathJax = {"
        "  tex: {"
        "    inlineMath: [['$', '$'], ['\\\\(', '\\\\)']],"
        "    displayMath: [['$$', '$$'], ['\\\\[', '\\\\]']]"
        "  },"
        "  options: {"
        "    renderActions: {"
        "      addMenu: [0, '', '']"
        "    }"
        "  }"
        "};"
        "</script>"

        /* Custom styles for AI-Sidekick - Base styles */
        "<style>"
        "  body { padding: 1rem; }"
        "  article { margin-bottom: 1rem; max-width: 90%; }"
        "  article[data-role='user'] { "
        "    margin-left: auto;"
        "    border-left: 4px solid var(--primary);"
        "    background: var(--card-background-color);"
        "    padding: 1rem;"
        "    border-radius: var(--border-radius);"
        "  }"
        "  article[data-role='ai'] { "
        "    border-left: 4px solid var(--secondary);"
        "    background: var(--card-background-color);"
        "    padding: 1rem;"
        "    border-radius: var(--border-radius);"
        "  }"
        "  article[data-role='error'] { "
        "    border-left: 4px solid #e53935;"
        "    background: var(--card-background-color);"
        "    padding: 1rem;"
        "    border-radius: var(--border-radius);"
        "  }"
        "  article header { "
        "    margin-bottom: 0.5rem;"
        "    display: flex;"
        "    justify-content: space-between;"
        "    align-items: center;"
        "  }"
        "  article header small { "
        "    color: var(--muted-color);"
        "    font-size: 0.8rem;"
        "  }"
        "  pre { position: relative; margin: 1rem 0; }"
        "  .copy-btn { "
        "    position: absolute;"
        "    top: 0.5rem;"
        "    right: 0.5rem;"
        "    padding: 0.25rem 0.5rem;"
        "    font-size: 0.75rem;"
        "    opacity: 0.7;"
        "    transition: opacity 0.2s;"
        "  }"
        "  .copy-btn:hover { opacity: 1; }"
        "  .message-content { word-wrap: break-word; text-align: left; }"
        "</style>");

    /* Load and inject custom theme CSS */
    gchar *theme_css = load_theme_css(css_theme);
    DBG_FMT_LOG("Loading theme: %s (CSS length: %zu)", css_theme ? css_theme : "NULL",
                theme_css ? strlen(theme_css) : 0);
    if (theme_css && *theme_css) {
        g_string_append(header, "<style>");
        g_string_append(header, theme_css);
        g_string_append(header, "</style>");
        g_free(theme_css);
    } else {
        g_warning("No theme CSS loaded for: %s", css_theme ? css_theme : "NULL");
    }

    g_string_append(header,
        /* JavaScript enhancements */
        "<script>"
        "  document.addEventListener('DOMContentLoaded', () => {"
        "    // Apply syntax highlighting to all code blocks"
        "    hljs.highlightAll();"
        "    "
        "    // Add copy buttons to code blocks"
        "    document.querySelectorAll('pre code').forEach(block => {"
        "      const btn = document.createElement('button');"
        "      btn.className = 'outline secondary copy-btn';"
        "      btn.textContent = 'Copy';"
        "      btn.onclick = (e) => {"
        "        e.preventDefault();"
        "        navigator.clipboard.writeText(block.textContent).then(() => {"
        "          btn.textContent = 'Copied!';"
        "          setTimeout(() => btn.textContent = 'Copy', 2000);"
        "        });"
        "      };"
        "      block.parentElement.appendChild(btn);"
        "    });"
        "    "
        "    // Auto-scroll to bottom"
        "    window.scrollTo(0, document.body.scrollHeight);"
        "  });"
        "</script>"
        "</head><body>"
    );

    return header;
}

/* Apply a theme and reload the chat display */
static void apply_theme(const gchar *theme_name) {
    if (!theme_name || !*theme_name) {
        return;
    }

    /* Handle custom theme */
    if (g_strcmp0(theme_name, "theme-custom") == 0) {
        if (!custom_theme_file || !validate_custom_theme(custom_theme_file)) {
            g_warning("Custom theme not configured or invalid, reverting to %s",
                      last_system_theme ? last_system_theme : "theme-default");

            /* Revert to last system theme */
            const gchar *fallback = last_system_theme ? last_system_theme : "theme-default";
            g_free(css_theme);
            css_theme = g_strdup(fallback);

            update_theme_menu_state();
            return;
        }
        /* Custom theme is valid, save current system theme as fallback */
        if (g_strcmp0(last_system_theme, "theme-custom") == 0 || !last_system_theme) {
            g_free(last_system_theme);
            last_system_theme = g_strdup("theme-default");
        }
    } else {
        /* System theme - update last_system_theme */
        g_free(last_system_theme);
        last_system_theme = g_strdup(theme_name);
    }

    /* Update current theme */
    g_free(css_theme);
    css_theme = g_strdup(theme_name);

    /* Save configuration to persist theme selection */
    save_config();

    /* Update menu checkmarks */
    update_theme_menu_state();

    /* Reload chat display with new theme */
    reload_chat_display();
}

/* Reload the chat display with current theme */
static void reload_chat_display(void) {
    if (!chat_history || !chat_textview) {
        DBG_STR_LOG("reload_chat_display: chat_history or chat_textview is NULL");
        return;
    }

    /*
     * The chat_history GString contains:
     * - HTML header (up to </head><body>)
     * - Article elements (chat messages)
     * - NO closing tags (they're added temporarily in append_text_with_tag then removed)
     *
     * To reload with new theme:
     * 1. Find where body starts
     * 2. Extract all article content
     * 3. Rebuild header with new theme
     * 4. Append articles back
     * 5. Reload WebView with complete HTML
     */

    const gchar *body_start = strstr(chat_history->str, "</head><body>");
    if (!body_start) {
        DBG_STR_LOG("reload_chat_display: no body found, rebuilding header only");
        /* No body yet, just rebuild header */
        g_string_free(chat_history, TRUE);
        chat_history = build_html_header();
        return;
    }

    body_start += strlen("</head><body>");

    /* Check if there's any article content */
    if (!*body_start || strstr(body_start, "<article") == NULL) {
        DBG_STR_LOG("reload_chat_display: no articles yet, rebuilding header only");
        /* No messages yet, just rebuild header */
        g_string_free(chat_history, TRUE);
        chat_history = build_html_header();
        return;
    }

    /* Save all article content (everything after <body>) */
    gchar *articles = g_strdup(body_start);
    DBG_FMT_LOG("reload_chat_display: extracted %zu bytes of article content", strlen(articles));

    /* Rebuild chat_history with new theme header */
    g_string_free(chat_history, TRUE);
    chat_history = build_html_header();

    /* Append saved articles */
    g_string_append(chat_history, articles);
    g_free(articles);

    /* Create complete HTML for display (add closing tags temporarily) */
    GString *complete_html = g_string_new(chat_history->str);
    g_string_append(complete_html,
        "<script>"
        "  // Apply syntax highlighting"
        "  if (window.hljs) {"
        "    document.querySelectorAll('pre code:not(.hljs)').forEach(block => {"
        "      hljs.highlightElement(block);"
        "    });"
        "  }"
        "  // Typeset math"
        "  if (window.MathJax && MathJax.typesetPromise) {"
        "    MathJax.typesetPromise().catch(err => console.log('MathJax error:', err));"
        "  }"
        "  // Auto-scroll to bottom"
        "  window.scrollTo(0, document.body.scrollHeight);"
        "</script>"
        "</body></html>"
    );

    /* Load the updated HTML with new theme */
    webkit_web_view_load_html(WEBKIT_WEB_VIEW(chat_textview), complete_html->str, NULL);

    g_string_free(complete_html, TRUE);

    /* chat_history remains without closing tags, ready for next append */
}

/* Update theme menu item check states */
static void update_theme_menu_state(void) {
    if (!theme_default_item || !theme_light_item || !theme_dark_item || !theme_custom_item) {
        return;
    }

    /* Block signals to avoid recursion */
    g_signal_handlers_block_by_func(theme_default_item, on_theme_menu_activated, (gpointer)"theme-default");
    g_signal_handlers_block_by_func(theme_light_item, on_theme_menu_activated, (gpointer)"theme-light");
    g_signal_handlers_block_by_func(theme_dark_item, on_theme_menu_activated, (gpointer)"theme-dark");
    g_signal_handlers_block_by_func(theme_custom_item, on_theme_menu_activated, (gpointer)"theme-custom");

    /* Update check marks */
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(theme_default_item),
                                     g_strcmp0(css_theme, "theme-default") == 0);
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(theme_light_item),
                                     g_strcmp0(css_theme, "theme-light") == 0);
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(theme_dark_item),
                                     g_strcmp0(css_theme, "theme-dark") == 0);
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(theme_custom_item),
                                     g_strcmp0(css_theme, "theme-custom") == 0);

    /* Enable/disable custom theme menu item based on whether file is set */
    gtk_widget_set_sensitive(theme_custom_item,
                              custom_theme_file && validate_custom_theme(custom_theme_file));

    /* Unblock signals */
    g_signal_handlers_unblock_by_func(theme_default_item, on_theme_menu_activated, (gpointer)"theme-default");
    g_signal_handlers_unblock_by_func(theme_light_item, on_theme_menu_activated, (gpointer)"theme-light");
    g_signal_handlers_unblock_by_func(theme_dark_item, on_theme_menu_activated, (gpointer)"theme-dark");
    g_signal_handlers_unblock_by_func(theme_custom_item, on_theme_menu_activated, (gpointer)"theme-custom");
}

/* Handler for theme menu item activation */
static void on_theme_menu_activated(GtkMenuItem *menuitem, gpointer user_data) {
    const gchar *theme_name = (const gchar *)user_data;

    if (!theme_name) {
        return;
    }

    /* Only process if this item was activated (not deactivated) */
    if (!gtk_check_menu_item_get_active(GTK_CHECK_MENU_ITEM(menuitem))) {
        return;
    }

    apply_theme(theme_name);
}

/* Professional markdown-to-HTML converter with table and footnote support using the same libraries as markdown plugin */
static gchar* markdown_to_html(const gchar *markdown_text) {
    if (!markdown_text || !*markdown_text) {
        return g_strdup("");
    }

    gchar *html_output = NULL;
    gchar *enhanced_markdown = NULL;

    /* Step 1: Pre-process tables and footnotes if needed */
    if (footnote_processor_contains_footnotes(markdown_text) || markdown_contains_tables(markdown_text)) {
        enhanced_markdown = markdown_to_html_with_tables(markdown_text, 0);
    } else {
        enhanced_markdown = g_strdup(markdown_text);
    }

#ifndef FULL_PRICE
    /* Use Discount library (same as markdown plugin in fast mode) */
    MMIOT *doc;
    char *mkd_html;

    doc = mkd_string(enhanced_markdown, strlen(enhanced_markdown), 0);
    if (doc) {
        mkd_compile(doc, 0);
        if (mkd_document(doc, &mkd_html) != EOF) {
            html_output = g_strdup(mkd_html);
        }
        mkd_cleanup(doc);
    }
#else
    /* Use PEG-markdown library (same as markdown plugin in GPL mode) */
    html_output = markdown_to_string((char*)enhanced_markdown,
                                     EXT_SMART | EXT_FILTER_HTML,  /* Extensions */
                                     HTML_FORMAT);                 /* Output format */
#endif

    g_free(enhanced_markdown);

    /* Fallback to empty string if processing failed */
    return html_output ? html_output : g_strdup("");
}

static void append_text_with_tag(const gchar *text, const gchar *tag_name)
{
    if (!chat_history) {
        DBG_STR_LOG("chat_history is NULL, cannot append text");
        return;
    }

    /* Convert markdown to HTML */
    gchar *markdown_html = markdown_to_html(text);

    /* Determine role and name based on tag_name */
    const gchar *role = "user";
    const gchar *name = "You";
    if (g_strcmp0(tag_name, "ai-message") == 0) {
        role = "ai";
        name = "AI Assistant";
    } else if (g_strcmp0(tag_name, "error-message") == 0) {
        role = "error";
        name = "Error";
    }

    /* Get current timestamp */
    GDateTime *now = g_date_time_new_now_local();
    gchar *timestamp = g_date_time_format(now, "%I:%M %p");
    g_date_time_unref(now);

    /* Create semantic HTML using Pico.css article element */
    gchar *html_chunk = g_strdup_printf(
        "<article data-role='%s'>"
        "  <header>"
        "    <strong>%s</strong>"
        "    <small>%s</small>"
        "  </header>"
        "  <div class='message-content'>%s</div>"
        "</article>",
        role,
        name,
        timestamp,
        markdown_html
    );

    g_string_append(chat_history, html_chunk);
    g_string_append(chat_history,
        "<script>"
        "  // Re-highlight any new code blocks"
        "  document.querySelectorAll('pre code:not(.hljs)').forEach(block => {"
        "    hljs.highlightElement(block);"
        "    // Add copy button if not already present"
        "    if (!block.parentElement.querySelector('.copy-btn')) {"
        "      const btn = document.createElement('button');"
        "      btn.className = 'outline secondary copy-btn';"
        "      btn.textContent = 'Copy';"
        "      btn.onclick = (e) => {"
        "        e.preventDefault();"
        "        navigator.clipboard.writeText(block.textContent).then(() => {"
        "          btn.textContent = 'Copied!';"
        "          setTimeout(() => btn.textContent = 'Copy', 2000);"
        "        });"
        "      };"
        "      block.parentElement.appendChild(btn);"
        "    }"
        "  });"
        "  // Typeset any new math"
        "  if (window.MathJax && MathJax.typesetPromise) {"
        "    MathJax.typesetPromise().then(() => {"
        "      // Scroll after MathJax rendering completes"
        "      window.scrollTo(0, document.body.scrollHeight);"
        "    }).catch(err => {"
        "      console.log('MathJax error:', err);"
        "      // Still scroll even if MathJax fails"
        "      window.scrollTo(0, document.body.scrollHeight);"
        "    });"
        "  } else {"
        "    // No MathJax, scroll immediately"
        "    window.scrollTo(0, document.body.scrollHeight);"
        "  }"
        "  // Backup scroll with a small delay to ensure everything is rendered"
        "  setTimeout(() => window.scrollTo(0, document.body.scrollHeight), 100);"
        "</script>"
        "</body></html>"
    );

    DBG_FMT_LOG("Updating WebView with HTML content (length: %zu)", chat_history->len);
    webkit_web_view_load_html(WEBKIT_WEB_VIEW(chat_textview), chat_history->str, NULL);

    // Remove the closing tags so we can append more content
    gsize len = chat_history->len;
    const char* closing_tags =
        "<script>"
        "  // Re-highlight any new code blocks"
        "  document.querySelectorAll('pre code:not(.hljs)').forEach(block => {"
        "    hljs.highlightElement(block);"
        "    // Add copy button if not already present"
        "    if (!block.parentElement.querySelector('.copy-btn')) {"
        "      const btn = document.createElement('button');"
        "      btn.className = 'outline secondary copy-btn';"
        "      btn.textContent = 'Copy';"
        "      btn.onclick = (e) => {"
        "        e.preventDefault();"
        "        navigator.clipboard.writeText(block.textContent).then(() => {"
        "          btn.textContent = 'Copied!';"
        "          setTimeout(() => btn.textContent = 'Copy', 2000);"
        "        });"
        "      };"
        "      block.parentElement.appendChild(btn);"
        "    }"
        "  });"
        "  // Typeset any new math"
        "  if (window.MathJax && MathJax.typesetPromise) {"
        "    MathJax.typesetPromise().then(() => {"
        "      // Scroll after MathJax rendering completes"
        "      window.scrollTo(0, document.body.scrollHeight);"
        "    }).catch(err => {"
        "      console.log('MathJax error:', err);"
        "      // Still scroll even if MathJax fails"
        "      window.scrollTo(0, document.body.scrollHeight);"
        "    });"
        "  } else {"
        "    // No MathJax, scroll immediately"
        "    window.scrollTo(0, document.body.scrollHeight);"
        "  }"
        "  // Backup scroll with a small delay to ensure everything is rendered"
        "  setTimeout(() => window.scrollTo(0, document.body.scrollHeight), 100);"
        "</script>"
        "</body></html>";
    g_string_truncate(chat_history, len - strlen(closing_tags));

    g_free(markdown_html);
    g_free(html_chunk);
    g_free(timestamp);
}

static void on_send_button_clicked(GtkButton *button, gpointer user_data)
{
    const gchar *message = gtk_entry_get_text(GTK_ENTRY(chat_input_entry));
    if (message && *message)
    {
        append_text_with_tag(message, "user-message");
        send_to_ai(message);
        gtk_entry_set_text(GTK_ENTRY(chat_input_entry), "");
    }
}

static void send_to_ai(const gchar *message)
{
	SoupMessage *msg = NULL;
	gchar *url = NULL;
	const gchar *host = openai_compatible_host;
	const gchar *key = api_key;
	const gchar *model = selected_model;
	const gchar *provider = ai_provider;

	if (!provider || !*provider)
	{
		append_text_with_tag("Please select an AI provider in Preferences first.", "error-message");
		return;
	}

	if (!model || !*model)
	{
		append_text_with_tag("Please select a model in AI-Sidekick Preferences first.", "error-message");
		return;
	}

	if (g_strcmp0(provider, "Google Gemini") == 0)
	{
		url = g_strdup_printf("https://generativelanguage.googleapis.com/v1beta/models/%s:generateContent?key=%s", model, key ? key : "");
		msg = soup_message_new("POST", url);

		JsonBuilder *builder = json_builder_new();
		json_builder_begin_object(builder);
		json_builder_set_member_name(builder, "contents");
		json_builder_begin_array(builder);
		json_builder_begin_object(builder);
		json_builder_set_member_name(builder, "parts");
		json_builder_begin_array(builder);
		json_builder_begin_object(builder);
		json_builder_set_member_name(builder, "text");
		json_builder_add_string_value(builder, message);
		json_builder_end_object(builder);
		json_builder_end_array(builder);
		json_builder_end_object(builder);
		json_builder_end_array(builder);
		json_builder_end_object(builder);

		JsonGenerator *gen = json_generator_new();
		json_generator_set_root(gen, json_builder_get_root(builder));
		gsize len = 0;
		gchar *json_payload = json_generator_to_data(gen, &len);
		soup_message_set_request_body_from_bytes(msg, "application/json", g_bytes_new_take(json_payload, len));
		g_object_unref(gen);
		g_object_unref(builder);
	}
	else if (g_strcmp0(provider, "OpenAI") == 0)
	{
		url = g_strdup("https://api.openai.com/v1/chat/completions");
		msg = soup_message_new("POST", url);
		gchar *auth_header = g_strdup_printf("Bearer %s", key ? key : "");
		soup_message_headers_append(soup_message_get_request_headers(msg), "Authorization", auth_header);
		g_free(auth_header);

		JsonBuilder *builder = json_builder_new();
		json_builder_begin_object(builder);
		json_builder_set_member_name(builder, "model");
		json_builder_add_string_value(builder, model);
		json_builder_set_member_name(builder, "messages");
		json_builder_begin_array(builder);
		json_builder_begin_object(builder);
		json_builder_set_member_name(builder, "role");
		json_builder_add_string_value(builder, "user");
		json_builder_set_member_name(builder, "content");
		json_builder_add_string_value(builder, message);
		json_builder_end_object(builder);
		json_builder_end_array(builder);
		json_builder_end_object(builder);

		JsonGenerator *gen = json_generator_new();
		json_generator_set_root(gen, json_builder_get_root(builder));
		gsize len = 0;
		gchar *json_payload = json_generator_to_data(gen, &len);
		soup_message_set_request_body_from_bytes(msg, "application/json", g_bytes_new_take(json_payload, len));
		g_object_unref(gen);
		g_object_unref(builder);
	}
	else if (g_strcmp0(provider, "Claude") == 0)
	{
		url = g_strdup("https://api.anthropic.com/v1/messages");
		msg = soup_message_new("POST", url);
		soup_message_headers_append(soup_message_get_request_headers(msg), "x-api-key", key ? key : "");
		soup_message_headers_append(soup_message_get_request_headers(msg), "anthropic-version", "2023-06-01");

		JsonBuilder *builder = json_builder_new();
		json_builder_begin_object(builder);
		json_builder_set_member_name(builder, "model");
		json_builder_add_string_value(builder, model);
		json_builder_set_member_name(builder, "max_tokens");
		json_builder_add_int_value(builder, 4096);
		json_builder_set_member_name(builder, "messages");
		json_builder_begin_array(builder);
		json_builder_begin_object(builder);
		json_builder_set_member_name(builder, "role");
		json_builder_add_string_value(builder, "user");
		json_builder_set_member_name(builder, "content");
		json_builder_add_string_value(builder, message);
		json_builder_end_object(builder);
		json_builder_end_array(builder);
		json_builder_end_object(builder);

		JsonGenerator *gen = json_generator_new();
		json_generator_set_root(gen, json_builder_get_root(builder));
		gsize len = 0;
		gchar *json_payload = json_generator_to_data(gen, &len);
		soup_message_set_request_body_from_bytes(msg, "application/json", g_bytes_new_take(json_payload, len));
		g_object_unref(gen);
		g_object_unref(builder);
	}
	else if (g_strcmp0(provider, "Kimi") == 0)
	{
		url = g_strdup("https://api.moonshot.cn/v1/chat/completions");
		msg = soup_message_new("POST", url);
		gchar *auth_header = g_strdup_printf("Bearer %s", key ? key : "");
		soup_message_headers_append(soup_message_get_request_headers(msg), "Authorization", auth_header);
		g_free(auth_header);

		JsonBuilder *builder = json_builder_new();
		json_builder_begin_object(builder);
		json_builder_set_member_name(builder, "model");
		json_builder_add_string_value(builder, model);
		json_builder_set_member_name(builder, "messages");
		json_builder_begin_array(builder);
		json_builder_begin_object(builder);
		json_builder_set_member_name(builder, "role");
		json_builder_add_string_value(builder, "user");
		json_builder_set_member_name(builder, "content");
		json_builder_add_string_value(builder, message);
		json_builder_end_object(builder);
		json_builder_end_array(builder);
		json_builder_end_object(builder);

		JsonGenerator *gen = json_generator_new();
		json_generator_set_root(gen, json_builder_get_root(builder));
		gsize len = 0;
		gchar *json_payload = json_generator_to_data(gen, &len);
		soup_message_set_request_body_from_bytes(msg, "application/json", g_bytes_new_take(json_payload, len));
		g_object_unref(gen);
		g_object_unref(builder);
	}
	else if (g_strcmp0(provider, "OpenAI-compatible") == 0)
	{
		const gchar *h = (host && *host) ? host : "localhost:11434";
		if (g_str_has_prefix(h, "http://") || g_str_has_prefix(h, "https://"))
			url = g_strdup_printf("%s/v1/chat/completions", h);
		else
			url = g_strdup_printf("http://%s/v1/chat/completions", h);

		msg = soup_message_new("POST", url);
		gchar *auth_header = g_strdup_printf("Bearer %s", key ? key : "");
		soup_message_headers_append(soup_message_get_request_headers(msg), "Authorization", auth_header);
		g_free(auth_header);

		JsonBuilder *builder = json_builder_new();
		json_builder_begin_object(builder);
		json_builder_set_member_name(builder, "model");
		json_builder_add_string_value(builder, model);
		json_builder_set_member_name(builder, "messages");
		json_builder_begin_array(builder);
		json_builder_begin_object(builder);
		json_builder_set_member_name(builder, "role");
		json_builder_add_string_value(builder, "user");
		json_builder_set_member_name(builder, "content");
		json_builder_add_string_value(builder, message);
		json_builder_end_object(builder);
		json_builder_end_array(builder);
		json_builder_end_object(builder);

		JsonGenerator *gen = json_generator_new();
		json_generator_set_root(gen, json_builder_get_root(builder));
		gsize len = 0;
		gchar *json_payload = json_generator_to_data(gen, &len);
		soup_message_set_request_body_from_bytes(msg, "application/json", g_bytes_new_take(json_payload, len));
		g_object_unref(gen);
		g_object_unref(builder);
	}
	else
	{
		return;
	}

	if (url && msg)
	{
		DBG_FMT_LOG("sending request to AI server: %s", url);
		soup_session_send_and_read_async(soup_session, msg, G_PRIORITY_DEFAULT, NULL, on_ai_response_received, NULL);
		g_free(url);
	}
}

static void on_ai_response_received(GObject *session, GAsyncResult *result, gpointer user_data)
{
	/* Don't process if plugin is being cleaned up */
	if (plugin_is_cleaning_up) {
		DBG_STR_LOG("on_ai_response_received: skipping (cleanup in progress)");
		return;
	}

	GError *err = NULL;
	GBytes *bytes = soup_session_send_and_read_finish(SOUP_SESSION(session), result, &err);

	DBG_FMT_LOG("got: butes=%p, err=%p", bytes, err);

	if (err)
	{
		/* Check again in case cleanup started during the finish call */
		if (plugin_is_cleaning_up) {
			g_clear_error(&err);
			return;
		}
		append_text_with_tag(err->message, "error-message");
		g_clear_error(&err);
		return;
	}

	if (!bytes)
	{
		append_text_with_tag("No response received from AI server", "error-message");
		return;
	}

	JsonParser *parser = json_parser_new();
	json_parser_load_from_data(parser, g_bytes_get_data(bytes, NULL), g_bytes_get_size(bytes), &err);
	if (err)
	{
		append_text_with_tag("Error parsing JSON response", "error-message");
		g_clear_error(&err);
		g_object_unref(parser);
		g_bytes_unref(bytes);
		return;
	}

	JsonNode *root = json_parser_get_root(parser);
	JsonObject *obj = json_node_get_object(root);
	const gchar *provider = ai_provider;
	gchar *ai_message = NULL;

	/* Check for provider error response */
	if (json_object_has_member(obj, "error"))
	{
		JsonNode *err_node = json_object_get_member(obj, "error");
		if (JSON_NODE_HOLDS_OBJECT(err_node))
		{
			JsonObject *err_obj = json_node_get_object(err_node);
			if (json_object_has_member(err_obj, "message"))
				ai_message = g_strdup(json_object_get_string_member(err_obj, "message"));
		}
		else if (JSON_NODE_HOLDS_VALUE(err_node))
		{
			ai_message = g_strdup(json_node_get_string(err_node));
		}
		if (ai_message)
		{
			append_text_with_tag(ai_message, "error-message");
			g_free(ai_message);
		}
		else
		{
			append_text_with_tag("An error was returned by the AI provider", "error-message");
		}
		g_object_unref(parser);
		g_bytes_unref(bytes);
		return;
	}

	if (g_strcmp0(provider, "Google Gemini") == 0)
	{
		if (json_object_has_member(obj, "candidates"))
		{
			JsonArray *candidates = json_object_get_array_member(obj, "candidates");
			if (json_array_get_length(candidates) > 0)
			{
				JsonObject *candidate = json_array_get_object_element(candidates, 0);
				if (json_object_has_member(candidate, "content"))
				{
					JsonObject *content = json_object_get_object_member(candidate, "content");
					if (json_object_has_member(content, "parts"))
					{
						JsonArray *parts = json_object_get_array_member(content, "parts");
						if (json_array_get_length(parts) > 0)
						{
							JsonObject *part = json_array_get_object_element(parts, 0);
							if (json_object_has_member(part, "text"))
								ai_message = g_strdup(json_object_get_string_member(part, "text"));
						}
					}
				}
			}
		}
	}
	else if (g_strcmp0(provider, "Claude") == 0)
	{
		if (json_object_has_member(obj, "content"))
		{
			JsonArray *contents = json_object_get_array_member(obj, "content");
			for (guint i = 0; i < json_array_get_length(contents); i++)
			{
				JsonObject *item = json_array_get_object_element(contents, i);
				const gchar *type = json_object_has_member(item, "type") ? json_object_get_string_member(item, "type") : "";
				if (g_strcmp0(type, "text") == 0 && json_object_has_member(item, "text"))
				{
					const gchar *text = json_object_get_string_member(item, "text");
					if (ai_message == NULL)
						ai_message = g_strdup(text);
					else
					{
						gchar *tmp = g_strconcat(ai_message, text, NULL);
						g_free(ai_message);
						ai_message = tmp;
					}
				}
			}
		}
	}
	else /* OpenAI, Kimi, OpenAI-compatible */
	{
		if (json_object_has_member(obj, "choices"))
		{
			JsonArray *choices = json_object_get_array_member(obj, "choices");
			if (json_array_get_length(choices) > 0)
			{
				JsonObject *choice = json_array_get_object_element(choices, 0);
				if (json_object_has_member(choice, "message"))
				{
					JsonObject *message = json_object_get_object_member(choice, "message");
					if (json_object_has_member(message, "content"))
						ai_message = g_strdup(json_object_get_string_member(message, "content"));
				}
			}
		}
	}

	if (ai_message)
	{
		DBG_FMT_LOG("ai-response: %s", ai_message);
		append_text_with_tag(ai_message, "ai-message");
		g_free(ai_message);
	}
	else
	{
		append_text_with_tag("Received empty response from AI model", "error-message");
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
	if (!config_file || !provider || !*provider)
		return;

	GKeyFile *config = g_key_file_new();
	g_key_file_load_from_file(config, config_file, G_KEY_FILE_NONE, NULL);

	GString *models_str = g_string_new("");
	for (GList *l = models; l != NULL; l = l->next)
	{
		g_string_append_printf(models_str, "%s,", (gchar*)l->data);
	}

	gchar *key_name = g_strdup_printf("models_%s", provider);
	g_key_file_set_string(config, "general", key_name, models_str->str);
	g_free(key_name);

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

/* Forward declarations for ModelSelector */
static gboolean model_filter_func(GtkListBoxRow *row, gpointer user_data);
static void on_model_search_changed(GtkEditable *editable, gpointer user_data);
static void on_model_search_activated(GtkEntry *entry, gpointer user_data);
static gboolean on_model_search_key_press(GtkWidget *widget, GdkEventKey *event, gpointer user_data);
static gboolean on_model_list_box_key_press(GtkWidget *widget, GdkEventKey *event, gpointer user_data);
static gboolean on_popup_button_press(GtkWidget *widget, GdkEventButton *event, gpointer user_data);
static void on_model_row_activated(GtkListBox *box, GtkListBoxRow *row, gpointer user_data);
static void on_model_button_toggled(GtkToggleButton *button, gpointer user_data);
static void model_selector_update_height(ModelSelector *sel);
static void on_model_selector_destroy(GtkWidget *widget, gpointer user_data);
static void model_selector_add_model(ModelSelector *sel, const gchar *model_id);
static gboolean model_selector_has_model(ModelSelector *sel, const gchar *model_id);
static void on_model_close_button_clicked(GtkButton *btn, gpointer user_data);
static gboolean on_model_button_press(GtkWidget *widget, GdkEventButton *event, gpointer user_data);

static gboolean model_filter_func(GtkListBoxRow *row, gpointer user_data)
{
	ModelSelector *sel = (ModelSelector*)user_data;
	if (!sel || !sel->filter_text || !*sel->filter_text)
		return TRUE;

	const gchar *model_id = g_object_get_data(G_OBJECT(row), "model_id");
	if (!model_id)
		return FALSE;

	gchar *id_lower = g_ascii_strdown(model_id, -1);
	gchar *filter_lower = g_ascii_strdown(sel->filter_text, -1);
	gboolean match = (strstr(id_lower, filter_lower) != NULL);
	g_free(id_lower);
	g_free(filter_lower);
	return match;
}

static void on_model_search_changed(GtkEditable *editable, gpointer user_data)
{
	ModelSelector *sel = (ModelSelector*)user_data;
	if (!sel)
		return;
	g_free(sel->filter_text);
	sel->filter_text = g_strdup(gtk_entry_get_text(GTK_ENTRY(editable)));
	gtk_list_box_invalidate_filter(GTK_LIST_BOX(sel->list_box));
}

static gboolean model_selector_has_model(ModelSelector *sel, const gchar *model_id)
{
	if (!sel || !model_id || !*model_id)
		return FALSE;
	return g_list_find_custom(sel->all_models, model_id, (GCompareFunc)g_strcmp0) != NULL;
}

static void model_selector_set_active_model(ModelSelector *sel, const gchar *model_id)
{
	if (!sel)
		return;

	const gchar *target = model_id;
	if (target && *target && !model_selector_has_model(sel, target))
	{
		target = sel->all_models ? (const gchar*)sel->all_models->data : NULL;
	}

	g_free(sel->selected_model);
	sel->selected_model = (target && *target) ? g_strdup(target) : NULL;
	gtk_label_set_text(GTK_LABEL(sel->label), sel->selected_model ? sel->selected_model : "Select Model...");

	if (sel->list_box)
	{
		GList *children = gtk_container_get_children(GTK_CONTAINER(sel->list_box));
		GtkListBoxRow *matched_row = NULL;
		for (GList *l = children; l != NULL; l = l->next)
		{
			GtkListBoxRow *row = GTK_LIST_BOX_ROW(l->data);
			const gchar *id = g_object_get_data(G_OBJECT(row), "model_id");
			if (g_strcmp0(id, sel->selected_model) == 0)
			{
				matched_row = row;
				break;
			}
		}
		if (matched_row)
			gtk_list_box_select_row(GTK_LIST_BOX(sel->list_box), matched_row);
		else
			gtk_list_box_unselect_all(GTK_LIST_BOX(sel->list_box));
		g_list_free(children);
	}
}

static const gchar *model_selector_get_active_model(ModelSelector *sel)
{
	if (!sel)
		return "";
	return sel->selected_model ? sel->selected_model : "";
}

static GtkWidget *model_selector_get_widget(ModelSelector *sel)
{
	if (!sel)
		return NULL;
	return sel->button;
}

static void on_model_row_activated(GtkListBox *box, GtkListBoxRow *row, gpointer user_data)
{
	(void)box;
	ModelSelector *sel = (ModelSelector*)user_data;
	const gchar *model_id = g_object_get_data(G_OBJECT(row), "model_id");
	if (model_id)
		model_selector_set_active_model(sel, model_id);
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(sel->button), FALSE);
}

static void on_model_search_activated(GtkEntry *entry, gpointer user_data)
{
	(void)entry;
	ModelSelector *sel = (ModelSelector*)user_data;
	GList *children = gtk_container_get_children(GTK_CONTAINER(sel->list_box));
	GtkListBoxRow *first_visible = NULL;
	for (GList *l = children; l != NULL; l = l->next)
	{
		GtkListBoxRow *row = GTK_LIST_BOX_ROW(l->data);
		if (gtk_widget_get_child_visible(GTK_WIDGET(row)))
		{
			first_visible = row;
			break;
		}
	}
	g_list_free(children);

	GtkListBoxRow *target_row = gtk_list_box_get_selected_row(GTK_LIST_BOX(sel->list_box));
	if (!target_row || !gtk_widget_get_child_visible(GTK_WIDGET(target_row)))
		target_row = first_visible;

	if (target_row)
	{
		const gchar *model_id = g_object_get_data(G_OBJECT(target_row), "model_id");
		if (model_id)
			model_selector_set_active_model(sel, model_id);
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(sel->button), FALSE);
	}
	else if (sel->filter_text && *sel->filter_text)
	{
		model_selector_set_active_model(sel, sel->filter_text);
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(sel->button), FALSE);
	}
}

static gboolean on_model_search_key_press(GtkWidget *widget, GdkEventKey *event, gpointer user_data)
{
	(void)widget;
	ModelSelector *sel = (ModelSelector*)user_data;
	if (event->keyval == GDK_KEY_Down || event->keyval == GDK_KEY_KP_Down)
	{
		gtk_widget_grab_focus(sel->list_box);
		GList *selected = gtk_list_box_get_selected_rows(GTK_LIST_BOX(sel->list_box));
		if (!selected)
		{
			GList *children = gtk_container_get_children(GTK_CONTAINER(sel->list_box));
			for (GList *l = children; l != NULL; l = l->next)
			{
				GtkListBoxRow *row = GTK_LIST_BOX_ROW(l->data);
				if (gtk_widget_get_child_visible(GTK_WIDGET(row)))
				{
					gtk_list_box_select_row(GTK_LIST_BOX(sel->list_box), row);
					break;
				}
			}
			g_list_free(children);
		}
		else
		{
			g_list_free(selected);
		}
		return TRUE;
	}
	else if (event->keyval == GDK_KEY_Escape)
	{
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(sel->button), FALSE);
		return TRUE;
	}
	return FALSE;
}

static gboolean on_model_list_box_key_press(GtkWidget *widget, GdkEventKey *event, gpointer user_data)
{
	(void)widget;
	ModelSelector *sel = (ModelSelector*)user_data;
	if (event->keyval == GDK_KEY_Escape)
	{
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(sel->button), FALSE);
		return TRUE;
	}
	else if (event->keyval == GDK_KEY_Up || event->keyval == GDK_KEY_KP_Up)
	{
		GtkListBoxRow *selected = gtk_list_box_get_selected_row(GTK_LIST_BOX(sel->list_box));
		GList *children = gtk_container_get_children(GTK_CONTAINER(sel->list_box));
		GtkListBoxRow *first_visible = NULL;
		for (GList *l = children; l != NULL; l = l->next)
		{
			GtkListBoxRow *row = GTK_LIST_BOX_ROW(l->data);
			if (gtk_widget_get_child_visible(GTK_WIDGET(row)))
			{
				first_visible = row;
				break;
			}
		}
		g_list_free(children);
		if (selected == first_visible)
		{
			gtk_widget_grab_focus(sel->search_entry);
			return TRUE;
		}
	}
	return FALSE;
}

static gboolean on_model_button_press(GtkWidget *widget, GdkEventButton *event, gpointer user_data)
{
	(void)widget;
	(void)event;
	ModelSelector *sel = (ModelSelector*)user_data;
	if (sel && sel->button && GTK_IS_TOGGLE_BUTTON(sel->button) &&
	    gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(sel->button)))
	{
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(sel->button), FALSE);
		return TRUE;
	}
	return FALSE;
}

static void on_model_close_button_clicked(GtkButton *btn, gpointer user_data)
{
	(void)btn;
	ModelSelector *sel = (ModelSelector*)user_data;
	if (sel && sel->button && GTK_IS_TOGGLE_BUTTON(sel->button))
	{
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(sel->button), FALSE);
	}
}

static gboolean on_popup_button_press(GtkWidget *widget, GdkEventButton *event, gpointer user_data)
{
	ModelSelector *sel = (ModelSelector*)user_data;
	GtkWidget *event_widget = gtk_get_event_widget((GdkEvent*)event);

	gboolean inside = FALSE;
	if (event_widget)
	{
		inside = (event_widget == widget || gtk_widget_is_ancestor(event_widget, widget));
	}
	else if (event->window == gtk_widget_get_window(widget))
	{
		GtkAllocation alloc;
		gtk_widget_get_allocation(widget, &alloc);
		inside = (event->x >= 0 && event->x < alloc.width && event->y >= 0 && event->y < alloc.height);
	}

	if (!inside)
	{
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(sel->button), FALSE);
		return TRUE;
	}
	return FALSE;
}

static gboolean on_popup_key_press(GtkWidget *widget, GdkEventKey *event, gpointer user_data)
{
	(void)widget;
	ModelSelector *sel = (ModelSelector*)user_data;
	if (event->keyval == GDK_KEY_Escape)
	{
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(sel->button), FALSE);
		return TRUE;
	}
	return FALSE;
}

static gboolean on_popup_grab_broken(GtkWidget *widget, GdkEventGrabBroken *event, gpointer user_data)
{
	(void)widget;
	(void)event;
	ModelSelector *sel = (ModelSelector*)user_data;
	if (!sel || !sel->button || !GTK_IS_TOGGLE_BUTTON(sel->button))
		return TRUE;
	if (gtk_widget_in_destruction(sel->button))
		return TRUE;
	if (sel->popup && gtk_widget_in_destruction(sel->popup))
		return TRUE;
	if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(sel->button)))
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(sel->button), FALSE);
	return TRUE;
}

static void model_selector_update_height(ModelSelector *sel)
{
	if (!sel || !sel->scrolled_window)
		return;

	gint geany_win_height = 0;
	if (geany_data && geany_data->main_widgets && geany_data->main_widgets->window)
	{
		geany_win_height = gtk_widget_get_allocated_height(geany_data->main_widgets->window);
	}
	if (geany_win_height <= 0 && geany_data && geany_data->main_widgets && geany_data->main_widgets->notebook)
	{
		geany_win_height = gtk_widget_get_allocated_height(geany_data->main_widgets->notebook) + 150;
	}
	if (geany_win_height <= 0)
		geany_win_height = 600;

	gint max_items = (model_dropdown_max_items >= 8) ? model_dropdown_max_items : 25;
	gint items_height = max_items * 26;

	/* Height is the MIN of max_items height or the height of the window of Geany */
	gint max_height = MIN(items_height, geany_win_height);

	GdkDisplay *disp = gdk_display_get_default();
	if (disp)
	{
		GdkMonitor *mon = gdk_display_get_primary_monitor(disp);
		if (!mon && gdk_display_get_n_monitors(disp) > 0)
			mon = gdk_display_get_monitor(disp, 0);
		if (mon)
		{
			GdkRectangle workarea;
			gdk_monitor_get_workarea(mon, &workarea);
			if (workarea.height > 200 && max_height > workarea.height - 200)
				max_height = workarea.height - 200;
		}
	}

	DBG_FMT_LOG("model_selector_update_height: geany_win_height=%d, items_height=%d (items=%d), max_height=%d",
				geany_win_height, items_height, max_items, max_height);

	gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(sel->scrolled_window), max_height);
}

static void on_model_button_toggled(GtkToggleButton *button, gpointer user_data)
{
	ModelSelector *sel = (ModelSelector*)user_data;
	if (!sel || !sel->popup)
		return;

	gboolean active = gtk_toggle_button_get_active(button);
	if (active)
	{
		GtkWidget *toplevel = gtk_widget_get_toplevel(GTK_WIDGET(button));
		if (GTK_IS_WINDOW(toplevel))
		{
			gtk_window_set_transient_for(GTK_WINDOW(sel->popup), GTK_WINDOW(toplevel));
			gtk_window_set_destroy_with_parent(GTK_WINDOW(sel->popup), FALSE);
		}

		GtkAllocation btn_alloc;
		gtk_widget_get_allocation(GTK_WIDGET(button), &btn_alloc);

		gint root_x = 0, root_y = 0;
		GdkWindow *gw = gtk_widget_get_window(GTK_WIDGET(button));
		if (gw)
			gdk_window_get_root_coords(gw, btn_alloc.x, btn_alloc.y, &root_x, &root_y);
		else
		{
			gint origin_x = 0, origin_y = 0;
			if (gw)
				gdk_window_get_origin(gw, &origin_x, &origin_y);
			root_x = origin_x + btn_alloc.x;
			root_y = origin_y + btn_alloc.y;
		}

		/* Calculate available vertical space in Geany main window */
		GtkWidget *geany_win = (geany_data && geany_data->main_widgets) ? geany_data->main_widgets->window : NULL;
		gint space_below = -1;
		gint space_above = -1;

		if (geany_win && GTK_IS_WIDGET(geany_win))
		{
			gint geany_h = gtk_widget_get_allocated_height(geany_win);
			gint dialog_h = gtk_widget_get_allocated_height(toplevel);
			if (geany_h <= 0) geany_h = 600;
			if (dialog_h <= 0) dialog_h = 450;

			GdkWindow *gw_geany = gtk_widget_get_window(geany_win);
			gboolean got_x11 = FALSE;

			if (gw_geany && gw)
			{
				gint gy = 0, by = 0;
				gdk_window_get_root_coords(gw_geany, 0, 0, NULL, &gy);
				gdk_window_get_root_coords(gw, 0, btn_alloc.y + btn_alloc.height, NULL, &by);
				if (by > gy && (gy > 0 || by > btn_alloc.y + btn_alloc.height + 10))
				{
					space_below = (gy + geany_h) - by;
					space_above = (by - btn_alloc.height) - gy;
					got_x11 = TRUE;
				}
			}

			if (!got_x11)
			{
				/* Wayland: dialog is centered on Geany main window */
				gint dialog_y = (geany_h > dialog_h) ? (geany_h - dialog_h) / 2 : 0;
				gint btn_bottom = dialog_y + btn_alloc.y + btn_alloc.height;
				gint btn_top = dialog_y + btn_alloc.y;
				space_below = geany_h - btn_bottom;
				space_above = btn_top;
			}
		}

		/* Determine base max_height: MIN(items_height, geany_win_height) */
		gint geany_win_height = 0;
		if (geany_win && GTK_IS_WIDGET(geany_win))
			geany_win_height = gtk_widget_get_allocated_height(geany_win);
		if (geany_win_height <= 0)
			geany_win_height = 600;

		gint max_items = (model_dropdown_max_items >= 8) ? model_dropdown_max_items : 25;
		gint items_height = max_items * 26;
		gint base_max_height = MIN(items_height, geany_win_height);

		/* Extra chrome: search entry (~34px) + margins (12px) + frame/spacing (8px) = 54px */
		gint extra_chrome = 54;
		gboolean flip_up = FALSE;
		gint allowed_scrolled_height = base_max_height;

		if (space_below > 0)
		{
			gint max_below = space_below - extra_chrome - 8;
			if (max_below < 100 && space_above > space_below)
			{
				/* Not enough room below; flip upwards above the button */
				flip_up = TRUE;
				gint max_above = space_above - extra_chrome - 8;
				allowed_scrolled_height = MIN(base_max_height, max_above);
			}
			else
			{
				/* Ensure the bottom of the dropdown doesn't go below the bottom of Geany window */
				allowed_scrolled_height = MIN(base_max_height, max_below);
			}
		}

		if (allowed_scrolled_height < 80)
			allowed_scrolled_height = 80;

		gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(sel->scrolled_window),
		                                           allowed_scrolled_height);

		gint w = MAX(btn_alloc.width, 360);
		gtk_widget_set_size_request(sel->pop_box, w, -1);

		gtk_image_set_from_icon_name(GTK_IMAGE(sel->arrow),
			"pan-up-symbolic", GTK_ICON_SIZE_BUTTON);

		gtk_entry_set_text(GTK_ENTRY(sel->search_entry), "");

		GtkRequisition req;
		gtk_widget_get_preferred_size(sel->pop_box, NULL, &req);
		gint pop_height = req.height;

		gint x = root_x;
		gint y = flip_up ? (root_y - pop_height) : (root_y + btn_alloc.height);

		GdkDisplay *disp = gtk_widget_get_display(GTK_WIDGET(button));
		GdkMonitor *mon = gw ? gdk_display_get_monitor_at_window(disp, gw) : gdk_display_get_primary_monitor(disp);
		if (!mon && gdk_display_get_n_monitors(disp) > 0)
			mon = gdk_display_get_monitor(disp, 0);

		if (mon)
		{
			GdkRectangle workarea;
			gdk_monitor_get_workarea(mon, &workarea);
			/* Keep within vertical workarea */
			if (!flip_up && y + pop_height > workarea.y + workarea.height &&
			    (root_y - pop_height) >= workarea.y)
			{
				y = root_y - pop_height;
			}
			/* Keep within horizontal bounds */
			if (x + w > workarea.x + workarea.width)
				x = workarea.x + workarea.width - w;
			if (x < workarea.x)
				x = workarea.x;
		}

		gtk_window_move(GTK_WINDOW(sel->popup), x, y);
		gtk_widget_show_all(sel->popup);
		gtk_grab_add(sel->popup);

		if (sel->selected_model && *sel->selected_model && sel->list_box)
		{
			GList *children = gtk_container_get_children(GTK_CONTAINER(sel->list_box));
			for (GList *l = children; l != NULL; l = l->next)
			{
				GtkListBoxRow *row = GTK_LIST_BOX_ROW(l->data);
				const gchar *id = g_object_get_data(G_OBJECT(row), "model_id");
				if (g_strcmp0(id, sel->selected_model) == 0)
				{
					gtk_list_box_select_row(GTK_LIST_BOX(sel->list_box), row);
					GtkAdjustment *vadj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(sel->scrolled_window));
					if (vadj)
					{
						GtkAllocation row_alloc;
						gtk_widget_get_allocation(GTK_WIDGET(row), &row_alloc);
						gtk_adjustment_clamp_page(vadj, row_alloc.y, row_alloc.y + row_alloc.height);
					}
					break;
				}
			}
			g_list_free(children);
		}

		gtk_widget_grab_focus(sel->search_entry);
	}
	else
	{
		gtk_grab_remove(sel->popup);
		gtk_widget_hide(sel->popup);
		gtk_image_set_from_icon_name(GTK_IMAGE(sel->arrow),
			"pan-down-symbolic", GTK_ICON_SIZE_BUTTON);
	}
}

static void on_model_selector_destroy(GtkWidget *widget, gpointer user_data)
{
	(void)widget;
	ModelSelector *sel = (ModelSelector*)user_data;
	if (sel)
	{
		if (config_widgets.model_selector == sel)
			config_widgets.model_selector = NULL;

		if (sel->popup)
		{
			GtkWidget *popup = sel->popup;
			sel->popup = NULL;
			if (GTK_IS_WIDGET(popup))
			{
				if (gtk_widget_has_grab(popup))
					gtk_grab_remove(popup);
				gtk_widget_destroy(popup);
			}
		}
		g_free(sel->filter_text);
		sel->filter_text = NULL;
		g_free(sel->selected_model);
		sel->selected_model = NULL;
		if (sel->all_models)
		{
			g_list_free_full(sel->all_models, g_free);
			sel->all_models = NULL;
		}
		g_free(sel);
	}
}

static void model_selector_clear(ModelSelector *sel)
{
	if (!sel)
		return;

	if (sel->button && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(sel->button)))
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(sel->button), FALSE);

	GList *children = gtk_container_get_children(GTK_CONTAINER(sel->list_box));
	for (GList *l = children; l != NULL; l = l->next)
	{
		gtk_widget_destroy(GTK_WIDGET(l->data));
	}
	g_list_free(children);

	if (sel->all_models)
	{
		g_list_free_full(sel->all_models, g_free);
		sel->all_models = NULL;
	}
	g_free(sel->selected_model);
	sel->selected_model = NULL;
	gtk_label_set_text(GTK_LABEL(sel->label), "Select Model...");
}

static void model_selector_add_model(ModelSelector *sel, const gchar *model_id)
{
	if (!sel || !model_id || !*model_id)
		return;

	if (g_list_find_custom(sel->all_models, model_id, (GCompareFunc)g_strcmp0))
		return;

	sel->all_models = g_list_append(sel->all_models, g_strdup(model_id));

	GtkWidget *row = gtk_list_box_row_new();
	GtkWidget *lbl = gtk_label_new(model_id);
	gtk_label_set_xalign(GTK_LABEL(lbl), 0.0);
	gtk_widget_set_margin_start(lbl, 8);
	gtk_widget_set_margin_end(lbl, 8);
	gtk_widget_set_margin_top(lbl, 4);
	gtk_widget_set_margin_bottom(lbl, 4);
	gtk_container_add(GTK_CONTAINER(row), lbl);

	g_object_set_data_full(G_OBJECT(row), "model_id", g_strdup(model_id), g_free);
	gtk_container_add(GTK_CONTAINER(sel->list_box), row);
	gtk_widget_show_all(row);
}

static ModelSelector *model_selector_new(void)
{
	ModelSelector *sel = g_new0(ModelSelector, 1);

	sel->button = gtk_toggle_button_new();
	gtk_widget_set_size_request(sel->button, 250, 32);
	gtk_widget_set_hexpand(sel->button, TRUE);
	gtk_widget_set_halign(sel->button, GTK_ALIGN_FILL);

	GtkWidget *btn_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	sel->label = gtk_label_new("Select Model...");
	gtk_label_set_xalign(GTK_LABEL(sel->label), 0.0);
	sel->arrow = gtk_image_new_from_icon_name("pan-down-symbolic", GTK_ICON_SIZE_BUTTON);

	gtk_box_pack_start(GTK_BOX(btn_box), sel->label, TRUE, TRUE, 0);
	gtk_box_pack_end(GTK_BOX(btn_box), sel->arrow, FALSE, FALSE, 0);
	gtk_container_add(GTK_CONTAINER(sel->button), btn_box);

	sel->popup = gtk_window_new(GTK_WINDOW_POPUP);
	gtk_window_set_type_hint(GTK_WINDOW(sel->popup), GDK_WINDOW_TYPE_HINT_COMBO);
	gtk_window_set_resizable(GTK_WINDOW(sel->popup), FALSE);
	g_signal_connect(sel->popup, "destroy", G_CALLBACK(gtk_widget_destroyed), &sel->popup);

	GtkWidget *frame = gtk_frame_new(NULL);
	gtk_frame_set_shadow_type(GTK_FRAME(frame), GTK_SHADOW_ETCHED_IN);
	gtk_container_add(GTK_CONTAINER(sel->popup), frame);

	sel->pop_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
	gtk_widget_set_margin_start(sel->pop_box, 6);
	gtk_widget_set_margin_end(sel->pop_box, 6);
	gtk_widget_set_margin_top(sel->pop_box, 6);
	gtk_widget_set_margin_bottom(sel->pop_box, 6);
	gtk_widget_set_size_request(sel->pop_box, 360, -1);
	gtk_container_add(GTK_CONTAINER(frame), sel->pop_box);

	GtkWidget *filter_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
	gtk_widget_set_hexpand(filter_box, TRUE);

	sel->search_entry = gtk_search_entry_new();
	gtk_entry_set_placeholder_text(GTK_ENTRY(sel->search_entry), "Filter models (e.g. 5.6)...");
	gtk_widget_set_hexpand(sel->search_entry, TRUE);
	gtk_box_pack_start(GTK_BOX(filter_box), sel->search_entry, TRUE, TRUE, 0);

	sel->close_button = gtk_button_new_from_icon_name("window-close-symbolic", GTK_ICON_SIZE_BUTTON);
	gtk_button_set_relief(GTK_BUTTON(sel->close_button), GTK_RELIEF_NONE);
	gtk_widget_set_tooltip_text(sel->close_button, "Close dropdown");
	gtk_box_pack_start(GTK_BOX(filter_box), sel->close_button, FALSE, FALSE, 0);

	gtk_box_pack_start(GTK_BOX(sel->pop_box), filter_box, FALSE, FALSE, 0);

	sel->scrolled_window = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sel->scrolled_window),
								   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(sel->scrolled_window), TRUE);
	gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(sel->scrolled_window), 60);

	sel->list_box = gtk_list_box_new();
	gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(sel->list_box), TRUE);
	gtk_list_box_set_selection_mode(GTK_LIST_BOX(sel->list_box), GTK_SELECTION_SINGLE);
	gtk_list_box_set_filter_func(GTK_LIST_BOX(sel->list_box), model_filter_func, sel, NULL);

	gtk_container_add(GTK_CONTAINER(sel->scrolled_window), sel->list_box);
	gtk_box_pack_start(GTK_BOX(sel->pop_box), sel->scrolled_window, TRUE, TRUE, 0);

	/* Prevent header button label from looking grayed out / dimmed when popup has focus */
	GtkCssProvider *css_prov = gtk_css_provider_new();
	gtk_css_provider_load_from_data(css_prov,
		"button.model-selector-btn:backdrop, "
		"button.model-selector-btn:checked:backdrop, "
		"button.model-selector-btn label:backdrop { "
		"  color: inherit; "
		"  opacity: 1.0; "
		"}", -1, NULL);
	gtk_style_context_add_class(gtk_widget_get_style_context(sel->button), "model-selector-btn");
	gtk_style_context_add_provider(gtk_widget_get_style_context(sel->button),
		GTK_STYLE_PROVIDER(css_prov), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
	g_object_unref(css_prov);

	gtk_widget_show_all(sel->button);
	model_selector_update_height(sel);

	gtk_widget_add_events(sel->popup, GDK_BUTTON_PRESS_MASK);
	g_signal_connect(sel->popup, "button-press-event", G_CALLBACK(on_popup_button_press), sel);
	g_signal_connect(sel->popup, "key-press-event", G_CALLBACK(on_popup_key_press), sel);
	g_signal_connect(sel->popup, "grab-broken-event", G_CALLBACK(on_popup_grab_broken), sel);

	g_signal_connect(sel->button, "button-press-event", G_CALLBACK(on_model_button_press), sel);
	g_signal_connect(sel->button, "toggled", G_CALLBACK(on_model_button_toggled), sel);
	g_signal_connect(sel->close_button, "clicked", G_CALLBACK(on_model_close_button_clicked), sel);
	g_signal_connect(sel->search_entry, "changed", G_CALLBACK(on_model_search_changed), sel);
	g_signal_connect(sel->search_entry, "activate", G_CALLBACK(on_model_search_activated), sel);
	g_signal_connect(sel->search_entry, "key-press-event", G_CALLBACK(on_model_search_key_press), sel);
	g_signal_connect(sel->list_box, "row-activated", G_CALLBACK(on_model_row_activated), sel);
	g_signal_connect(sel->list_box, "key-press-event", G_CALLBACK(on_model_list_box_key_press), sel);
	g_signal_connect(sel->button, "destroy", G_CALLBACK(on_model_selector_destroy), sel);

	return sel;
}

static void update_check_result_cb(GObject *session, GAsyncResult *result, gpointer user_data)
{
	/* Don't process if plugin is being cleaned up or config dialog was closed */
	if (plugin_is_cleaning_up || !config_widgets.status_icon || !GTK_IS_WIDGET(config_widgets.status_icon)) {
		DBG_STR_LOG("update_check_result_cb: skipping (cleanup in progress or dialog closed)");
		return;
	}

	GError *err = NULL;
	GBytes *bytes = soup_session_send_and_read_finish(SOUP_SESSION(session), result, &err);
	guint status = soup_message_get_status(SOUP_MESSAGE(user_data));

	DBG_FMT_LOG("update_check_result_cb: status=%u, bytes=%p, err=%p", status, bytes, err);

	if (bytes && status == 200)
	{
		gtk_image_set_from_icon_name(GTK_IMAGE(config_widgets.status_icon), "emblem-ok", GTK_ICON_SIZE_BUTTON);
		gtk_widget_set_tooltip_text(config_widgets.status_icon, "Connection successful");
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
			{
				if (json_object_has_member(obj, "models"))
					models_arr = json_object_get_array_member(obj, "models");
			}
			else
			{
				if (json_object_has_member(obj, "data"))
					models_arr = json_object_get_array_member(obj, "data");
			}

			if (models_arr && config_widgets.model_selector)
			{
				GList *models = NULL;
				const gchar *cur = model_selector_get_active_model(config_widgets.model_selector);
				gchar *saved_target = (cur && *cur) ? g_strdup(cur) : NULL;

				model_selector_clear(config_widgets.model_selector);

				for (guint i = 0; i < json_array_get_length(models_arr); i++)
				{
					JsonNode *model_node = json_array_get_element(models_arr, i);
					JsonObject *model_obj = json_node_get_object(model_node);
					const gchar *model_id = NULL;

					if (g_strcmp0(provider, "Google Gemini") == 0)
					{
						if (json_object_has_member(model_obj, "name"))
						{
							model_id = json_object_get_string_member(model_obj, "name");
							if (g_str_has_prefix(model_id, "models/"))
								model_id += 7;
						}
					}
					else
					{
						if (json_object_has_member(model_obj, "id"))
							model_id = json_object_get_string_member(model_obj, "id");
					}

					if (model_id && *model_id)
					{
						model_selector_add_model(config_widgets.model_selector, model_id);
						models = g_list_append(models, (gpointer)model_id);
					}
				}

				if (provider)
					save_models(provider, models);

				if (saved_target && model_selector_has_model(config_widgets.model_selector, saved_target))
					model_selector_set_active_model(config_widgets.model_selector, saved_target);
				else if (models)
					model_selector_set_active_model(config_widgets.model_selector, (const gchar*)models->data);

				g_free(saved_target);
				model_selector_update_height(config_widgets.model_selector);

				g_list_free(models);
			}
		}
		else
		{
			DBG_FMT_LOG("Failed to parse models JSON: %s", err->message);
			gtk_image_set_from_icon_name(GTK_IMAGE(config_widgets.status_icon), "process-stop", GTK_ICON_SIZE_BUTTON);
			gtk_widget_set_tooltip_text(config_widgets.status_icon, "Failed to parse JSON response");
			gtk_widget_show(config_widgets.status_icon);
		}
		g_object_unref(parser);
	}
	else
	{
		gchar *err_msg = NULL;
		if (err)
			err_msg = g_strdup_printf("Error: %s", err->message);
		else
			err_msg = g_strdup_printf("HTTP error status: %u", status);

		gtk_image_set_from_icon_name(GTK_IMAGE(config_widgets.status_icon), "process-stop", GTK_ICON_SIZE_BUTTON);
		gtk_widget_set_tooltip_text(config_widgets.status_icon, err_msg);
		gtk_widget_show(config_widgets.status_icon);
		g_free(err_msg);
	}

	g_clear_error(&err);
	if (bytes)
		g_bytes_unref(bytes);
	g_object_unref(user_data);
}

static void on_check_button_clicked(GtkButton *button, gpointer user_data)
{
	(void)button;
	(void)user_data;
	const gchar *provider = gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(config_widgets.provider_combo));
	const gchar *key = gtk_entry_get_text(GTK_ENTRY(config_widgets.api_key_entry));
	const gchar *host = gtk_entry_get_text(GTK_ENTRY(config_widgets.openai_compatible_host_entry));
	SoupMessage *msg;
	gchar *url = NULL;

	if (!provider)
		return;

	if (g_strcmp0(provider, "Google Gemini") == 0)
	{
		url = g_strdup_printf("https://generativelanguage.googleapis.com/v1beta/models?key=%s", key ? key : "");
	}
	else if (g_strcmp0(provider, "OpenAI") == 0)
	{
		url = g_strdup("https://api.openai.com/v1/models");
	}
	else if (g_strcmp0(provider, "Claude") == 0)
	{
		url = g_strdup("https://api.anthropic.com/v1/models");
	}
	else if (g_strcmp0(provider, "Kimi") == 0)
	{
		url = g_strdup("https://api.moonshot.cn/v1/models");
	}
	else if (g_strcmp0(provider, "OpenAI-compatible") == 0)
	{
		const gchar *h = (host && *host) ? host : "localhost:11434";
		if (g_str_has_prefix(h, "http://") || g_str_has_prefix(h, "https://"))
			url = g_strdup_printf("%s/v1/models", h);
		else
			url = g_strdup_printf("http://%s/v1/models", h);
	}

	if (url)
	{
		DBG_FMT_LOG("checking models from URL: %s", url);
		msg = soup_message_new("GET", url);
		if (g_strcmp0(provider, "OpenAI") == 0 || g_strcmp0(provider, "OpenAI-compatible") == 0 || g_strcmp0(provider, "Kimi") == 0)
		{
			gchar *auth_header = g_strdup_printf("Bearer %s", key ? key : "");
			soup_message_headers_append(soup_message_get_request_headers(msg), "Authorization", auth_header);
			g_free(auth_header);
		}
		else if (g_strcmp0(provider, "Claude") == 0)
		{
			soup_message_headers_append(soup_message_get_request_headers(msg), "x-api-key", key ? key : "");
			soup_message_headers_append(soup_message_get_request_headers(msg), "anthropic-version", "2023-06-01");
		}

		soup_session_send_and_read_async(soup_session, msg, G_PRIORITY_DEFAULT, NULL, update_check_result_cb, msg);
		g_free(url);
	}
}

static void on_provider_changed(GtkComboBox *widget, gpointer user_data)
{
	(void)user_data;
	const gchar *provider = gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(widget));
	if (!provider)
		return;

	gtk_widget_set_sensitive(config_widgets.openai_compatible_host_entry, g_strcmp0(provider, "OpenAI-compatible") == 0);
	gtk_widget_hide(config_widgets.status_icon);

	GKeyFile *config = g_key_file_new();
	if (config_file)
		g_key_file_load_from_file(config, config_file, G_KEY_FILE_NONE, NULL);
	gchar *key_name = g_strdup_printf("models_%s", provider);
	gchar *models_str = g_key_file_get_string(config, "general", key_name, NULL);
	g_free(key_name);

	/* Check for per-provider saved model */
	gchar *sel_key = g_strdup_printf("selected_model_%s", provider);
	gchar *prov_saved_model = g_key_file_get_string(config, "general", sel_key, NULL);
	g_free(sel_key);

	/* If no per-provider saved model, but provider is the currently active ai_provider, use selected_model */
	if ((!prov_saved_model || !*prov_saved_model) && g_strcmp0(provider, ai_provider) == 0 && selected_model && *selected_model)
	{
		g_free(prov_saved_model);
		prov_saved_model = g_strdup(selected_model);
	}
	DBG_FMT_LOG("on_provider_changed: provider=%s, config_file=%s, models_str=%s, prov_saved_model=%s",
				provider, config_file ? config_file : "(null)",
				models_str ? models_str : "(null)",
				prov_saved_model ? prov_saved_model : "(null)");
	g_key_file_free(config);

	/* Provide default models if none saved yet or empty */
	if (!models_str || !*models_str)
	{
		g_free(models_str);
		models_str = NULL;
		if (g_strcmp0(provider, "Google Gemini") == 0)
			models_str = g_strdup("gemini-2.0-flash,gemini-1.5-pro,gemini-1.5-flash");
		else if (g_strcmp0(provider, "OpenAI") == 0)
			models_str = g_strdup("gpt-4o,gpt-4o-mini,o1,o3-mini,gpt-4-turbo");
		else if (g_strcmp0(provider, "Claude") == 0)
			models_str = g_strdup("claude-3-7-sonnet-20250219,claude-3-5-sonnet-20241022,claude-3-5-haiku-20241022");
		else if (g_strcmp0(provider, "Kimi") == 0)
			models_str = g_strdup("moonshot-v1-8k,moonshot-v1-32k,moonshot-v1-128k,kimi-latest");
		else if (g_strcmp0(provider, "OpenAI-compatible") == 0)
			models_str = g_strdup("llama3.2,mistral,deepseek-r1");
	}

	if (config_widgets.model_selector)
	{
		model_selector_clear(config_widgets.model_selector);
		if (models_str)
		{
			gchar **models = g_strsplit(models_str, ",", -1);
			for (int i = 0; models[i]; i++)
			{
				if (g_strcmp0(models[i], "") != 0)
					model_selector_add_model(config_widgets.model_selector, models[i]);
			}
			g_strfreev(models);
		}

		if (prov_saved_model && *prov_saved_model)
		{
			if (!model_selector_has_model(config_widgets.model_selector, prov_saved_model))
				model_selector_add_model(config_widgets.model_selector, prov_saved_model);
			model_selector_set_active_model(config_widgets.model_selector, prov_saved_model);
		}
		else if (config_widgets.model_selector->all_models)
		{
			model_selector_set_active_model(config_widgets.model_selector, (const gchar*)config_widgets.model_selector->all_models->data);
		}

		model_selector_update_height(config_widgets.model_selector);
	}
	g_free(prov_saved_model);
	g_free(models_str);
	g_free((gpointer)provider);
}

static void on_configure_response(GtkDialog *dialog, gint response_id, gpointer user_data)
{
	(void)dialog;
	(void)user_data;

	/* Always close model dropdown if active before closing or processing dialog */
	if (config_widgets.model_selector &&
	    config_widgets.model_selector->button &&
	    GTK_IS_TOGGLE_BUTTON(config_widgets.model_selector->button) &&
	    gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(config_widgets.model_selector->button)))
	{
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(config_widgets.model_selector->button), FALSE);
	}

	if (response_id != GTK_RESPONSE_APPLY && response_id != GTK_RESPONSE_OK)
		return;

	if (!config_file)
		return;

	GKeyFile *config = g_key_file_new();
	g_key_file_load_from_file(config, config_file, G_KEY_FILE_NONE, NULL);

	const gchar *provider = gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(config_widgets.provider_combo));
	const gchar *key = gtk_entry_get_text(GTK_ENTRY(config_widgets.api_key_entry));
	const gchar *host = gtk_entry_get_text(GTK_ENTRY(config_widgets.openai_compatible_host_entry));
	const gchar *model = config_widgets.model_selector ?
		model_selector_get_active_model(config_widgets.model_selector) : "";
	const gint timeout = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(config_widgets.timeout_spin));
	const gboolean new_show_in_editor = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(config_widgets.show_in_editor_check));

	if (model_dropdown_max_items < 8)
		model_dropdown_max_items = 8;

	/* Get theme selection */
	gint theme_index = gtk_combo_box_get_active(GTK_COMBO_BOX(config_widgets.theme_combo));
	const gchar *new_theme = NULL;
	switch (theme_index) {
		case 1: new_theme = "theme-light"; break;
		case 2: new_theme = "theme-dark"; break;
		case 3: new_theme = "theme-custom"; break;
		default: new_theme = "theme-default"; break;
	}

	g_key_file_set_string(config, "general", "ai_provider", provider ? provider : "");
	g_key_file_set_string(config, "general", "api_key", key ? key : "");
	g_key_file_set_string(config, "general", "openai_compatible_host", host ? host : "");
	g_key_file_set_integer(config, "general", "socket_timeout", timeout);
	g_key_file_set_integer(config, "general", "model_dropdown_max_items", model_dropdown_max_items);
	g_key_file_set_boolean(config, "general", "show_in_editor", new_show_in_editor);
	g_key_file_set_string(config, "general", "css_theme", new_theme);

	/* Save custom theme file path if set */
	const gchar *custom_file = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(config_widgets.custom_theme_chooser));
	if (custom_file && *custom_file) {
		g_key_file_set_string(config, "general", "custom_theme_file", custom_file);
	} else if (custom_theme_file) {
		/* Keep existing custom theme file */
		g_key_file_set_string(config, "general", "custom_theme_file", custom_theme_file);
	}

	/* Save last system theme */
	if (last_system_theme && *last_system_theme) {
		g_key_file_set_string(config, "general", "last_system_theme", last_system_theme);
	}

	if (model && *model)
	{
		g_key_file_set_string(config, "general", "selected_model", model);
		if (provider && *provider)
		{
			gchar *sel_key = g_strdup_printf("selected_model_%s", provider);
			g_key_file_set_string(config, "general", sel_key, model);
			g_free(sel_key);
		}
	}
	else
	{
		g_key_file_remove_key(config, "general", "selected_model", NULL);
		if (provider && *provider)
		{
			gchar *sel_key = g_strdup_printf("selected_model_%s", provider);
			g_key_file_remove_key(config, "general", sel_key, NULL);
			g_free(sel_key);
		}
	}

	if (provider && *provider && config_widgets.model_selector && config_widgets.model_selector->all_models)
	{
		GString *models_str = g_string_new("");
		for (GList *l = config_widgets.model_selector->all_models; l != NULL; l = l->next)
		{
			g_string_append_printf(models_str, "%s,", (gchar*)l->data);
		}
		gchar *models_key = g_strdup_printf("models_%s", provider);
		g_key_file_set_string(config, "general", models_key, models_str->str);
		g_free(models_key);
		g_string_free(models_str, TRUE);
	}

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

	/* Update custom_theme_file if changed */
	if (custom_file && *custom_file) {
		g_free(custom_theme_file);
		custom_theme_file = g_strdup(custom_file);

		/* Update menu state to enable custom theme if valid */
		update_theme_menu_state();
	}

	g_free(ai_provider);
	g_free(api_key);
	g_free(openai_compatible_host);
	g_free(selected_model);
	g_free(css_theme);

	ai_provider = g_strdup(provider ? provider : "");
	api_key = g_strdup(key ? key : "");
	openai_compatible_host = g_strdup(host ? host : "");
	selected_model = (model && *model) ? g_strdup(model) : g_strdup("");
	css_theme = g_strdup(new_theme);
	socket_timeout = timeout;
	if (soup_session)
		soup_session_set_timeout(soup_session, socket_timeout);

	if (show_in_editor != new_show_in_editor)
	{
		show_in_editor = new_show_in_editor;
		reparent_chat_panel();
	}
	g_free((gpointer)provider);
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
	if ((!selected_model || !*selected_model) && ai_provider && *ai_provider)
	{
		g_free(selected_model);
		gchar *sel_key = g_strdup_printf("selected_model_%s", ai_provider);
		selected_model = g_key_file_get_string(config, "general", sel_key, NULL);
		g_free(sel_key);
	}
	if (selected_model == NULL) selected_model = g_strdup("");

	g_free(css_theme);
	css_theme = g_key_file_get_string(config, "general", "css_theme", NULL);
	if (css_theme == NULL) css_theme = g_strdup("theme-default");

	g_free(custom_theme_file);
	custom_theme_file = g_key_file_get_string(config, "general", "custom_theme_file", NULL);

	g_free(last_system_theme);
	last_system_theme = g_key_file_get_string(config, "general", "last_system_theme", NULL);
	if (last_system_theme == NULL) last_system_theme = g_strdup("theme-default");

	GError *error = NULL;
	socket_timeout = g_key_file_get_integer(config, "general", "socket_timeout", &error);
	if (error) {
		socket_timeout = 300;
		g_error_free(error);
		error = NULL;
	}

	model_dropdown_max_items = g_key_file_get_integer(config, "general", "model_dropdown_max_items", &error);
	if (error) {
		model_dropdown_max_items = 25;
		g_error_free(error);
		error = NULL;
	}
	if (model_dropdown_max_items < 8)
		model_dropdown_max_items = 8;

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

static void on_configure_dialog_unmap(GtkWidget *widget, gpointer user_data)
{
	(void)widget;
	(void)user_data;
	if (config_widgets.model_selector &&
	    config_widgets.model_selector->button &&
	    GTK_IS_TOGGLE_BUTTON(config_widgets.model_selector->button) &&
	    gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(config_widgets.model_selector->button)))
	{
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(config_widgets.model_selector->button), FALSE);
	}
}

static void on_configure_vbox_destroy(GtkWidget *widget, gpointer user_data)
{
	(void)widget;
	(void)user_data;
	memset(&config_widgets, 0, sizeof(config_widgets));
}

GtkWidget *plugin_configure(GtkDialog *dialog)
{
	if (config_file == NULL && geany_data && geany_data->app && geany_data->app->configdir)
	{
		init_configuration();
	}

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
	config_widgets.model_selector = model_selector_new();


	GtkWidget *timeout_label = gtk_label_new("Socket Timeout (seconds, 0 for none):");
	config_widgets.timeout_spin = gtk_spin_button_new_with_range(0, 3600, 1);
	config_widgets.show_in_editor_check = gtk_check_button_new_with_label("Show in Editor Panel");

	GtkWidget *theme_label = gtk_label_new("CSS Theme:");
	config_widgets.theme_combo = gtk_combo_box_text_new();

	gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(config_widgets.provider_combo), "Google Gemini");
	gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(config_widgets.provider_combo), "OpenAI");
	gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(config_widgets.provider_combo), "Claude");
	gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(config_widgets.provider_combo), "Kimi");
	gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(config_widgets.provider_combo), "OpenAI-compatible");

	g_signal_connect(config_widgets.provider_combo, "changed", G_CALLBACK(on_provider_changed), NULL);

	if (g_strcmp0(ai_provider, "OpenAI") == 0)
		gtk_combo_box_set_active(GTK_COMBO_BOX(config_widgets.provider_combo), 1);
	else if (g_strcmp0(ai_provider, "Claude") == 0)
		gtk_combo_box_set_active(GTK_COMBO_BOX(config_widgets.provider_combo), 2);
	else if (g_strcmp0(ai_provider, "Kimi") == 0)
		gtk_combo_box_set_active(GTK_COMBO_BOX(config_widgets.provider_combo), 3);
	else if (g_strcmp0(ai_provider, "OpenAI-compatible") == 0)
		gtk_combo_box_set_active(GTK_COMBO_BOX(config_widgets.provider_combo), 4);
	else
		gtk_combo_box_set_active(GTK_COMBO_BOX(config_widgets.provider_combo), 0);

	/* Explicitly populate the models for the active provider */
	on_provider_changed(GTK_COMBO_BOX(config_widgets.provider_combo), NULL);

	gtk_entry_set_text(GTK_ENTRY(config_widgets.api_key_entry), api_key);
	gtk_entry_set_text(GTK_ENTRY(config_widgets.openai_compatible_host_entry), openai_compatible_host);
	gtk_spin_button_set_value(GTK_SPIN_BUTTON(config_widgets.timeout_spin), socket_timeout);
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(config_widgets.show_in_editor_check), show_in_editor);

	/* Populate theme combo */
	gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(config_widgets.theme_combo), "Default (Pico.css auto)");
	gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(config_widgets.theme_combo), "Light");
	gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(config_widgets.theme_combo), "Dark");
	gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(config_widgets.theme_combo), "Custom");

	if (g_strcmp0(css_theme, "theme-light") == 0)
		gtk_combo_box_set_active(GTK_COMBO_BOX(config_widgets.theme_combo), 1);
	else if (g_strcmp0(css_theme, "theme-dark") == 0)
		gtk_combo_box_set_active(GTK_COMBO_BOX(config_widgets.theme_combo), 2);
	else if (g_strcmp0(css_theme, "theme-custom") == 0)
		gtk_combo_box_set_active(GTK_COMBO_BOX(config_widgets.theme_combo), 3);
	else
		gtk_combo_box_set_active(GTK_COMBO_BOX(config_widgets.theme_combo), 0);

	/* Custom theme file chooser */
	GtkWidget *custom_theme_label = gtk_label_new("Custom theme file (CSS):");
	config_widgets.custom_theme_chooser = gtk_file_chooser_button_new(
		"Select Custom Theme CSS File",
		GTK_FILE_CHOOSER_ACTION_OPEN);

	/* Add CSS file filter */
	GtkFileFilter *css_filter = gtk_file_filter_new();
	gtk_file_filter_set_name(css_filter, "CSS Files (*.css)");
	gtk_file_filter_add_pattern(css_filter, "*.css");
	gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(config_widgets.custom_theme_chooser), css_filter);

	GtkFileFilter *all_filter = gtk_file_filter_new();
	gtk_file_filter_set_name(all_filter, "All Files");
	gtk_file_filter_add_pattern(all_filter, "*");
	gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(config_widgets.custom_theme_chooser), all_filter);

	/* Set current custom theme file if exists */
	if (custom_theme_file && *custom_theme_file) {
		gtk_file_chooser_set_filename(GTK_FILE_CHOOSER(config_widgets.custom_theme_chooser),
									   custom_theme_file);
	}

	gtk_box_pack_start(GTK_BOX(vbox), provider_label, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), config_widgets.provider_combo, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), config_widgets.openai_compatible_host_entry, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), api_key_label, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), config_widgets.api_key_entry, FALSE, FALSE, 0);

	gtk_box_pack_start(GTK_BOX(hbox), config_widgets.status_icon, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(hbox), config_widgets.check_button, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), hbox, FALSE, FALSE, 0);

	gtk_box_pack_start(GTK_BOX(vbox), model_label, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), model_selector_get_widget(config_widgets.model_selector), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), timeout_label, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), config_widgets.timeout_spin, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), config_widgets.show_in_editor_check, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), theme_label, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), config_widgets.theme_combo, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), custom_theme_label, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), config_widgets.custom_theme_chooser, FALSE, FALSE, 0);

	g_signal_connect(config_widgets.check_button, "clicked", G_CALLBACK(on_check_button_clicked), NULL);

	g_signal_connect(dialog, "response", G_CALLBACK(on_configure_response), NULL);
	g_signal_connect(dialog, "unmap", G_CALLBACK(on_configure_dialog_unmap), NULL);
	g_signal_connect(vbox, "destroy", G_CALLBACK(on_configure_vbox_destroy), NULL);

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

    /* Create Chat Themes submenu */
    chat_themes_menu_item = gtk_menu_item_new_with_mnemonic("Chat _Themes");
    GtkWidget *themes_submenu = gtk_menu_new();

    /* Create theme menu items as radio buttons */
    GSList *theme_group = NULL;
    theme_default_item = gtk_radio_menu_item_new_with_label(theme_group, "Default (Pico.css auto)");
    theme_group = gtk_radio_menu_item_get_group(GTK_RADIO_MENU_ITEM(theme_default_item));

    theme_light_item = gtk_radio_menu_item_new_with_label(theme_group, "Light");
    theme_group = gtk_radio_menu_item_get_group(GTK_RADIO_MENU_ITEM(theme_light_item));

    theme_dark_item = gtk_radio_menu_item_new_with_label(theme_group, "Dark");
    theme_group = gtk_radio_menu_item_get_group(GTK_RADIO_MENU_ITEM(theme_dark_item));

    theme_custom_item = gtk_radio_menu_item_new_with_label(theme_group, "Custom");

    /* Add theme items to submenu */
    gtk_menu_shell_append(GTK_MENU_SHELL(themes_submenu), theme_default_item);
    gtk_menu_shell_append(GTK_MENU_SHELL(themes_submenu), theme_light_item);
    gtk_menu_shell_append(GTK_MENU_SHELL(themes_submenu), theme_dark_item);
    gtk_menu_shell_append(GTK_MENU_SHELL(themes_submenu), theme_custom_item);

    gtk_menu_item_set_submenu(GTK_MENU_ITEM(chat_themes_menu_item), themes_submenu);

    /* Connect theme signals */
    g_signal_connect(theme_default_item, "activate", G_CALLBACK(on_theme_menu_activated), (gpointer)"theme-default");
    g_signal_connect(theme_light_item, "activate", G_CALLBACK(on_theme_menu_activated), (gpointer)"theme-light");
    g_signal_connect(theme_dark_item, "activate", G_CALLBACK(on_theme_menu_activated), (gpointer)"theme-dark");
    g_signal_connect(theme_custom_item, "activate", G_CALLBACK(on_theme_menu_activated), (gpointer)"theme-custom");

    gtk_menu_shell_append(GTK_MENU_SHELL(ai_sidekick_menu), grammar_check_menu_item);
    gtk_menu_shell_append(GTK_MENU_SHELL(ai_sidekick_menu), help_edit_menu_item);
    gtk_menu_shell_append(GTK_MENU_SHELL(ai_sidekick_menu), gtk_separator_menu_item_new());
    gtk_menu_shell_append(GTK_MENU_SHELL(ai_sidekick_menu), chat_themes_menu_item);

    gtk_menu_item_set_submenu(GTK_MENU_ITEM(main_menu_item), ai_sidekick_menu);

    gtk_container_add(GTK_CONTAINER(geany_data->main_widgets->tools_menu), main_menu_item);

    g_signal_connect(grammar_check_menu_item, "activate", G_CALLBACK(on_grammar_check_activated), NULL);
    g_signal_connect(help_edit_menu_item, "activate", G_CALLBACK(on_help_edit_activated), NULL);

    /* Update theme menu state based on configuration */
    update_theme_menu_state();

    gtk_widget_show_all(main_menu_item);

    // Create the AI Chat panel
    GtkWidget *chat_vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget *chat_scroll = gtk_scrolled_window_new(NULL, NULL);
    chat_textview = webkit_web_view_new();

    // Enable JavaScript for MathJax support
    WebKitSettings *settings = webkit_web_view_get_settings(WEBKIT_WEB_VIEW(chat_textview));
    webkit_settings_set_enable_javascript(settings, TRUE);
    webkit_settings_set_enable_javascript_markup(settings, TRUE);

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

    g_signal_connect(send_button, "clicked", G_CALLBACK(on_send_button_clicked), NULL);
    g_signal_connect(chat_input_entry, "activate", G_CALLBACK(on_send_button_clicked), NULL);

    /* Initialize chat history with HTML header */
    chat_history = build_html_header();

    reparent_chat_panel();
}

void plugin_cleanup(void)
{
    DBG_STR_LOG("AI-Sidekick: plugin_cleanup START");

    /* Set flag to prevent callbacks from accessing freed resources */
    plugin_is_cleaning_up = TRUE;

    DBG_STR_LOG("AI-Sidekick: cleaning up soup_session");
    if (soup_session)
    {
        soup_session_abort(soup_session);
        g_object_unref(soup_session);
        soup_session = NULL;
    }

    DBG_STR_LOG("AI-Sidekick: destroying widgets");
    if (main_menu_item) {
        gtk_widget_destroy(main_menu_item);
        main_menu_item = NULL;
    }

    if (ai_chat_panel) {
        gtk_widget_destroy(ai_chat_panel);
        ai_chat_panel = NULL;
    }

    DBG_STR_LOG("AI-Sidekick: freeing chat_history");
    if (chat_history) {
        g_string_free(chat_history, TRUE);
        chat_history = NULL;
    }

    DBG_STR_LOG("AI-Sidekick: freeing config strings");
    g_free(config_file);
    g_free(ai_provider);
    g_free(api_key);
    g_free(openai_compatible_host);
    g_free(selected_model);
    g_free(css_theme);
    g_free(custom_theme_file);
    g_free(last_system_theme);

    config_file = NULL;
    ai_provider = NULL;
    api_key = NULL;
    openai_compatible_host = NULL;
    selected_model = NULL;
    css_theme = NULL;
    custom_theme_file = NULL;
    last_system_theme = NULL;

    /* Clear global plugin reference */
    geany_plugin = NULL;
    geany_data = NULL;

    DBG_STR_LOG("AI-Sidekick: plugin_cleanup COMPLETE");
}
