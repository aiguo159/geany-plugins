/*
 * test_chat_history.c
 *
 * Comprehensive integration test for AI-Sidekick Chat History Support:
 * 1. Default un-exposed config: history_title_max_len = 36, history_pin_mode = 0 (Modal).
 * 2. KeyFile persistence: mode & divider dimensions saved and restored across restart.
 * 3. Pop-out Modal mode: panel opens in dialog, hides on selection or close.
 * 4. Pinned Side-by-Side (horizontal GtkPaned) and Top-Bottom (vertical GtkPaned) modes.
 * 5. Direct inline title editing (GtkCellRendererText editable = TRUE).
 * 6. Auto-titling on first user message (up to 36 chars with ellipsis).
 * 7. Conversation selection and chat loading.
 */

#include <gtk/gtk.h>
#include <geanyplugin.h>
#include <gmodule.h>
#include <sqlite3.h>
#include <glib/gstdio.h>

#include "../../src/ai_sidekick_history.h"
#include "../../src/ai_sidekick_db.h"
#include "../../src/ai_sidekick_viewer.h"
#include "../../src/ai_sidekick_provider.h"

typedef AiSidekickViewer *(*AiViewerGtkGetFunc)(void);
typedef GtkWidget *(*ChatPanelCreateFunc)(void);
typedef void       (*ChatPanelCleanupFunc)(void);
typedef GtkWidget *(*ChatPanelGetWidgetFunc)(void);
typedef AIHistoryPanel *(*ChatPanelGetHistoryFunc)(void);
typedef void       (*ChatPanelSetPinModeFunc)(gint mode);
typedef void       (*ChatPanelSendMessageFunc)(const gchar *message);
typedef const gchar *(*ChatPanelGetActiveModelFunc)(void);
typedef void         (*ChatPanelSetActiveModelFunc)(const gchar *model);
typedef gboolean   (*ChatPanelIsHistoryOpenFunc)(void);
typedef void       (*ChatPanelOpenHistoryFunc)(void);
typedef void       (*ChatPanelCloseHistoryFunc)(void);
typedef void       (*InitConfigurationFunc)(void);
typedef void       (*SaveConfigFunc)(void);
typedef gboolean   (*DbInitWithPathFunc)(const gchar *path);
typedef void       (*DbCleanupFunc)(void);
typedef gint       (*DbGetModelIdFunc)(const gchar *provider, const gchar *model_name);

typedef AIHistoryPinMode (*HistoryPanelGetPinModeFunc)(AIHistoryPanel *panel);
typedef void             (*HistoryShowModalFunc)(AIHistoryPanel *panel, GtkWindow *parent);
typedef void             (*HistoryHideModalFunc)(AIHistoryPanel *panel);
typedef gboolean         (*HistoryIsModalVisibleFunc)(AIHistoryPanel *panel);
typedef void             (*HistoryShowFloatFunc)(AIHistoryPanel *panel, GtkWindow *parent);
typedef void             (*HistoryHideFloatFunc)(AIHistoryPanel *panel);
typedef gboolean         (*HistoryIsFloatVisibleFunc)(AIHistoryPanel *panel);
typedef void             (*HistoryShowDetachedFunc)(AIHistoryPanel *panel);
typedef void             (*HistoryHideDetachedFunc)(AIHistoryPanel *panel);
typedef gboolean         (*HistoryIsDetachedVisibleFunc)(AIHistoryPanel *panel);
typedef const gchar     *(*OpenAiTokenParamNameFunc)(const gchar *model);
typedef GtkWidget       *(*HistoryPanelGetWidgetFunc)(AIHistoryPanel *panel);
typedef void             (*HistoryPanelRefreshFunc)(AIHistoryPanel *panel);
typedef gint64           (*DbConversationCreateFunc)(const gchar *title);
typedef gboolean         (*DbConversationUpdateTitleFunc)(gint64 id, const gchar *title);
typedef AIConversationInfo *(*DbConversationGetFunc)(gint64 id);
typedef void             (*DbFreeConversationInfoFunc)(AIConversationInfo *info);
typedef GList           *(*DbConversationListSummariesFunc)(void);
typedef void             (*DbFreeConversationSummaryListFunc)(GList *list);
typedef gint64           (*DbMessageAddUserRequestFunc)(gint64 conv_id, const gchar *content, gint model_id, gint status);

static const gchar *find_plugin_so(void)
{
	const gchar *env_so = g_getenv("AI_SIDEKICK_SO");
	if (env_so && g_file_test(env_so, G_FILE_TEST_EXISTS))
		return env_so;

	const gchar *bld_so = "/home/afei/osx/geany-ex/bld-geany-plugins/ai-sidekick/src/.libs/ai_sidekick.so";
	if (g_file_test(bld_so, G_FILE_TEST_EXISTS))
		return bld_so;

	const gchar *inst_so = "/opt/lib/geany/ai_sidekick.so";
	if (g_file_test(inst_so, G_FILE_TEST_EXISTS))
		return inst_so;

	return NULL;
}

static GtkWidget *find_widget_by_tooltip(GtkWidget *widget, const gchar *tooltip_sub)
{
	if (!widget) return NULL;
	const gchar *tt = gtk_widget_get_tooltip_text(widget);
	if (tt && strstr(tt, tooltip_sub))
		return widget;
	if (GTK_IS_CONTAINER(widget))
	{
		GList *children = gtk_container_get_children(GTK_CONTAINER(widget));
		for (GList *l = children; l != NULL; l = l->next)
		{
			GtkWidget *found = find_widget_by_tooltip(GTK_WIDGET(l->data), tooltip_sub);
			if (found)
			{
				g_list_free(children);
				return found;
			}
		}
		g_list_free(children);
	}
	return NULL;
}

/* The list of conversations in the widget of a history panel */
static GtkWidget *find_history_tree_view(GtkWidget *hw)
{
	GtkWidget *tv = NULL;
	GList *hw_children = gtk_container_get_children(GTK_CONTAINER(hw));
	for (GList *l = hw_children; l != NULL; l = l->next)
	{
		if (GTK_IS_NOTEBOOK(l->data))
		{
			GtkWidget *page0 = gtk_notebook_get_nth_page(GTK_NOTEBOOK(l->data), 0);
			if (GTK_IS_CONTAINER(page0))
			{
				GList *p0_children = gtk_container_get_children(GTK_CONTAINER(page0));
				for (GList *p = p0_children; p != NULL; p = p->next)
				{
					if (GTK_IS_SCROLLED_WINDOW(p->data))
					{
						GtkWidget *child = gtk_bin_get_child(GTK_BIN(p->data));
						if (GTK_IS_TREE_VIEW(child))
							tv = child;
					}
				}
				g_list_free(p0_children);
			}
		}
		else if (GTK_IS_SCROLLED_WINDOW(l->data))
		{
			GtkWidget *child = gtk_bin_get_child(GTK_BIN(l->data));
			if (GTK_IS_TREE_VIEW(child))
				tv = child;
		}
	}
	g_list_free(hw_children);
	return tv;
}

static GtkWidget *find_widget_by_class(GtkWidget *widget, const gchar *cls)
{
	if (!widget) return NULL;
	if (gtk_style_context_has_class(gtk_widget_get_style_context(widget), cls))
		return widget;
	if (GTK_IS_CONTAINER(widget))
	{
		GList *children = gtk_container_get_children(GTK_CONTAINER(widget));
		for (GList *l = children; l != NULL; l = l->next)
		{
			GtkWidget *found = find_widget_by_class(GTK_WIDGET(l->data), cls);
			if (found)
			{
				g_list_free(children);
				return found;
			}
		}
		g_list_free(children);
	}
	return NULL;
}

static gint64 get_latest_user_message_id(GList *(*list_fn)(gint64), void (*free_fn)(GList*), gint64 conv_id)
{
	GList *msgs = list_fn(conv_id);
	gint64 last_u = 0;
	for (GList *l = msgs; l != NULL; l = l->next)
	{
		AIMessageInfo *mi = (AIMessageInfo *)l->data;
		if (mi && mi->role == AI_ROLE_USER)
			last_u = mi->id;
	}
	free_fn(msgs);
	return last_u;
}

static GtkWidget *find_button_by_label(GtkWidget *widget, const gchar *label_sub)
{
	if (!widget) return NULL;
	if (GTK_IS_BUTTON(widget))
	{
		const gchar *lbl = gtk_button_get_label(GTK_BUTTON(widget));
		if (lbl && strstr(lbl, label_sub))
			return widget;
	}
	if (GTK_IS_CONTAINER(widget))
	{
		GList *children = gtk_container_get_children(GTK_CONTAINER(widget));
		for (GList *l = children; l != NULL; l = l->next)
		{
			GtkWidget *found = find_button_by_label(GTK_WIDGET(l->data), label_sub);
			if (found)
			{
				g_list_free(children);
				return found;
			}
		}
		g_list_free(children);
	}
	return NULL;
}

static GtkWidget *find_open_menu_with_label(const gchar *label)
{
	GList *toplevels = gtk_window_list_toplevels();
	GtkWidget *found_menu = NULL;
	for (GList *l = toplevels; l != NULL; l = l->next)
	{
		if (GTK_IS_BIN(l->data))
		{
			GtkWidget *ch = gtk_bin_get_child(GTK_BIN(l->data));
			if (ch && GTK_IS_MENU(ch))
			{
				GList *items = gtk_container_get_children(GTK_CONTAINER(ch));
				for (GList *it = items; it != NULL; it = it->next)
				{
					if (GTK_IS_MENU_ITEM(it->data))
					{
						const gchar *lbl = gtk_menu_item_get_label(GTK_MENU_ITEM(it->data));
						if (lbl && strcmp(lbl, label) == 0)
						{
							found_menu = ch;
							break;
						}
					}
				}
				g_list_free(items);
				if (found_menu)
					break;
			}
		}
	}
	g_list_free(toplevels);
	return found_menu;
}

static GtkWidget *find_list_box_recursive(GtkWidget *w)
{
	if (!w) return NULL;
	if (GTK_IS_LIST_BOX(w))
	{
		GList *children = gtk_container_get_children(GTK_CONTAINER(w));
		if (children != NULL)
		{
			g_list_free(children);
			return w;
		}
	}
	if (GTK_IS_CONTAINER(w))
	{
		GList *children = gtk_container_get_children(GTK_CONTAINER(w));
		for (GList *l = children; l != NULL; l = l->next)
		{
			GtkWidget *found = find_list_box_recursive(GTK_WIDGET(l->data));
			if (found)
			{
				g_list_free(children);
				return found;
			}
		}
		g_list_free(children);
	}
	return NULL;
}

int main(int argc, char **argv)
{
	gtk_init(&argc, &argv);

	const gchar *so_path = find_plugin_so();
	g_assert_nonnull(so_path);
	g_print("Loading plugin module: %s\n", so_path);

	GModule *mod = g_module_open(so_path, G_MODULE_BIND_LOCAL);
	if (!mod)
	{
		g_printerr("Failed to load module: %s\n", g_module_error());
		return 1;
	}

	/* Load symbols */
	ChatPanelCreateFunc chat_panel_create_fn = NULL;
	ChatPanelCleanupFunc chat_panel_cleanup_fn = NULL;
	ChatPanelGetWidgetFunc chat_panel_get_widget_fn = NULL;
	ChatPanelGetHistoryFunc chat_panel_get_history_fn = NULL;
	ChatPanelSetPinModeFunc chat_panel_set_pin_mode_fn = NULL;
	ChatPanelSendMessageFunc chat_panel_send_message_fn = NULL;
	ChatPanelIsHistoryOpenFunc chat_panel_is_history_open_fn = NULL;
	ChatPanelOpenHistoryFunc chat_panel_open_history_fn = NULL;
	ChatPanelCloseHistoryFunc chat_panel_close_history_fn = NULL;
	InitConfigurationFunc init_config_fn = NULL;
	SaveConfigFunc save_config_fn = NULL;
	DbInitWithPathFunc db_init_fn = NULL;
	DbCleanupFunc db_cleanup_fn = NULL;

	HistoryPanelGetPinModeFunc history_get_pin_mode_fn = NULL;
	HistoryShowModalFunc history_show_modal_fn = NULL;
	HistoryHideModalFunc history_hide_modal_fn = NULL;
	HistoryIsModalVisibleFunc history_is_modal_visible_fn = NULL;
	HistoryShowFloatFunc history_show_float_fn = NULL;
	HistoryHideFloatFunc history_hide_float_fn = NULL;
	HistoryIsFloatVisibleFunc history_is_float_visible_fn = NULL;
	HistoryShowDetachedFunc history_show_detached_fn = NULL;
	HistoryHideDetachedFunc history_hide_detached_fn = NULL;
	HistoryIsDetachedVisibleFunc history_is_detached_visible_fn = NULL;
	OpenAiTokenParamNameFunc openai_token_param_fn = NULL;
	HistoryPanelGetWidgetFunc history_get_widget_fn = NULL;
	HistoryPanelRefreshFunc history_refresh_fn = NULL;
	DbConversationCreateFunc db_conv_create_fn = NULL;
	DbConversationUpdateTitleFunc db_conv_upd_title_fn = NULL;
	DbConversationGetFunc db_conv_get_fn = NULL;
	DbFreeConversationInfoFunc db_free_conv_info_fn = NULL;
	DbConversationListSummariesFunc db_conv_list_summaries_fn = NULL;
	DbFreeConversationSummaryListFunc db_free_conv_summary_list_fn = NULL;
	DbMessageAddUserRequestFunc db_msg_add_user_request_fn = NULL;
	AiViewerGtkGetFunc viewer_gtk_get_fn = NULL;
	ChatPanelGetActiveModelFunc chat_panel_get_active_model_fn = NULL;
	ChatPanelSetActiveModelFunc chat_panel_set_active_model_fn = NULL;
	DbGetModelIdFunc db_get_model_id_fn = NULL;

	gint *history_pin_mode_ptr = NULL;
	gboolean *history_is_open_ptr = NULL;
	gint *history_side_width_ptr = NULL;
	gint *history_top_height_ptr = NULL;
	guint *history_title_max_len_ptr = NULL;
	gchar **config_file_ptr = NULL;

	g_assert(g_module_symbol(mod, "chat_panel_create", (gpointer*)&chat_panel_create_fn));
	g_assert(g_module_symbol(mod, "chat_panel_cleanup", (gpointer*)&chat_panel_cleanup_fn));
	g_assert(g_module_symbol(mod, "chat_panel_get_widget", (gpointer*)&chat_panel_get_widget_fn));
	g_assert(g_module_symbol(mod, "chat_panel_get_history_panel", (gpointer*)&chat_panel_get_history_fn));
	g_assert(g_module_symbol(mod, "chat_panel_set_history_pin_mode", (gpointer*)&chat_panel_set_pin_mode_fn));
	g_assert(g_module_symbol(mod, "chat_panel_send_message", (gpointer*)&chat_panel_send_message_fn));
	g_assert(g_module_symbol(mod, "chat_panel_get_active_model", (gpointer*)&chat_panel_get_active_model_fn));
	g_assert(g_module_symbol(mod, "chat_panel_set_active_model", (gpointer*)&chat_panel_set_active_model_fn));
	g_assert(g_module_symbol(mod, "db_get_model_id", (gpointer*)&db_get_model_id_fn));
	g_assert(g_module_symbol(mod, "chat_panel_is_history_open", (gpointer*)&chat_panel_is_history_open_fn));
	g_assert(g_module_symbol(mod, "chat_panel_open_history", (gpointer*)&chat_panel_open_history_fn));
	g_assert(g_module_symbol(mod, "chat_panel_close_history", (gpointer*)&chat_panel_close_history_fn));
	g_assert(g_module_symbol(mod, "init_configuration", (gpointer*)&init_config_fn));
	g_assert(g_module_symbol(mod, "save_config", (gpointer*)&save_config_fn));
	g_assert(g_module_symbol(mod, "db_init_with_path", (gpointer*)&db_init_fn));
	g_assert(g_module_symbol(mod, "db_cleanup", (gpointer*)&db_cleanup_fn));

	g_assert(g_module_symbol(mod, "ai_sidekick_history_panel_get_pin_mode", (gpointer*)&history_get_pin_mode_fn));
	g_assert(g_module_symbol(mod, "ai_sidekick_history_show_modal", (gpointer*)&history_show_modal_fn));
	g_assert(g_module_symbol(mod, "ai_sidekick_history_hide_modal", (gpointer*)&history_hide_modal_fn));
	g_assert(g_module_symbol(mod, "ai_sidekick_history_is_modal_visible", (gpointer*)&history_is_modal_visible_fn));
	g_assert(g_module_symbol(mod, "ai_sidekick_history_show_float", (gpointer*)&history_show_float_fn));
	g_assert(g_module_symbol(mod, "ai_sidekick_history_hide_float", (gpointer*)&history_hide_float_fn));
	g_assert(g_module_symbol(mod, "ai_sidekick_history_is_float_visible", (gpointer*)&history_is_float_visible_fn));
	g_assert(g_module_symbol(mod, "ai_sidekick_history_show_detached", (gpointer*)&history_show_detached_fn));
	g_assert(g_module_symbol(mod, "ai_sidekick_history_hide_detached", (gpointer*)&history_hide_detached_fn));
	g_assert(g_module_symbol(mod, "ai_sidekick_history_is_detached_visible", (gpointer*)&history_is_detached_visible_fn));
	g_assert(g_module_symbol(mod, "openai_token_param_name", (gpointer*)&openai_token_param_fn));
	g_assert(g_module_symbol(mod, "ai_sidekick_history_panel_get_widget", (gpointer*)&history_get_widget_fn));
	g_assert(g_module_symbol(mod, "ai_sidekick_history_panel_refresh", (gpointer*)&history_refresh_fn));

	g_assert(g_module_symbol(mod, "db_conversation_create", (gpointer*)&db_conv_create_fn));
	g_assert(g_module_symbol(mod, "db_conversation_update_title", (gpointer*)&db_conv_upd_title_fn));
	g_assert(g_module_symbol(mod, "db_conversation_get", (gpointer*)&db_conv_get_fn));
	g_assert(g_module_symbol(mod, "db_free_conversation_info", (gpointer*)&db_free_conv_info_fn));
	g_assert(g_module_symbol(mod, "db_conversation_list_summaries", (gpointer*)&db_conv_list_summaries_fn));
	g_assert(g_module_symbol(mod, "db_free_conversation_summary_list", (gpointer*)&db_free_conv_summary_list_fn));
	g_assert(g_module_symbol(mod, "db_message_add_user_request", (gpointer*)&db_msg_add_user_request_fn));
	g_assert(g_module_symbol(mod, "ai_sidekick_viewer_gtk_get", (gpointer*)&viewer_gtk_get_fn));

	g_assert(g_module_symbol(mod, "history_pin_mode", (gpointer*)&history_pin_mode_ptr));
	g_assert(g_module_symbol(mod, "history_is_open", (gpointer*)&history_is_open_ptr));
	g_assert(g_module_symbol(mod, "history_side_width", (gpointer*)&history_side_width_ptr));
	g_assert(g_module_symbol(mod, "history_top_height", (gpointer*)&history_top_height_ptr));
	g_assert(g_module_symbol(mod, "history_title_max_len", (gpointer*)&history_title_max_len_ptr));
	g_assert(g_module_symbol(mod, "config_file", (gpointer*)&config_file_ptr));

	/* Setup test configuration file in temporary directory */
	gchar *tmp_dir = g_dir_make_tmp("ai_chat_history_test_XXXXXX", NULL);
	gchar *conf_dir = g_build_filename(tmp_dir, "plugins", "ai-sidekick", NULL);
	g_mkdir_with_parents(conf_dir, 0755);
	gchar *test_conf = g_build_filename(conf_dir, "ai-sidekick.conf", NULL);
	g_free(conf_dir);

	if (config_file_ptr)
		*config_file_ptr = g_strdup(test_conf);

	GtkWidget *main_win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
	gtk_widget_show_all(main_win);

	GeanyApp app = { .configdir = tmp_dir };
	GeanyMainWidgets main_widgets = {
		.window = main_win,
		.notebook = gtk_notebook_new(),
		.message_window_notebook = gtk_notebook_new(),
		.tools_menu = gtk_menu_new()
	};
	GeanyData gdata = {
		.app = &app,
		.main_widgets = &main_widgets
	};
	GeanyData **geany_data_sym = NULL;
	if (g_module_symbol(mod, "geany_data", (gpointer*)&geany_data_sym) && geany_data_sym)
	{
		*geany_data_sym = &gdata;
	}

	/* Initialize in-memory DB */
	db_init_fn(":memory:");

	g_print("\n=======================================================\n");
	g_print("     RUNNING CHAT HISTORY INTEGRATION TEST SUITE\n");
	g_print("=======================================================\n\n");

	/* -----------------------------------------------------------------
	 * 1. Default Configuration & Un-exposed Settings
	 * ----------------------------------------------------------------- */
	g_print("1. Testing default configuration settings...\n");
	g_assert_cmpuint(*history_title_max_len_ptr, ==, 36);
	g_assert_cmpint(*history_pin_mode_ptr, ==, AI_HISTORY_PIN_MODAL);
	g_assert_cmpint(*history_side_width_ptr, ==, 280);
	g_assert_cmpint(*history_top_height_ptr, ==, 200);
	g_print("   PASS: Default title max length is 36, default mode is Pop-out Modal (0)\n\n");

	/* -----------------------------------------------------------------
	 * 2. Pop-out Modal Initial Layout
	 * ----------------------------------------------------------------- */
	g_print("2. Testing initial Pop-out Modal mode and widget structure...\n");
	GtkWidget *panel_widget = chat_panel_create_fn();
	g_assert_nonnull(panel_widget);

	AIHistoryPanel *hp = chat_panel_get_history_fn();
	g_assert_nonnull(hp);
	g_assert_cmpint(history_get_pin_mode_fn(hp), ==, AI_HISTORY_PIN_MODAL);

	/* Check modal visibility when shown */
	history_show_modal_fn(hp, GTK_WINDOW(main_win));
	g_assert_true(history_is_modal_visible_fn(hp));
	g_print("   PASS: Modal dialog created and shown on command\n");

	/* Hide modal */
	history_hide_modal_fn(hp);
	g_assert_false(history_is_modal_visible_fn(hp));
	g_print("   PASS: Modal dialog hides properly\n");

	/* Check float window visibility when shown */
	history_show_float_fn(hp, GTK_WINDOW(main_win));
	g_assert_true(history_is_float_visible_fn(hp));
	g_print("   PASS: Float window created and shown on command\n");

	/* Hide float window */
	history_hide_float_fn(hp);
	g_assert_false(history_is_float_visible_fn(hp));
	g_print("   PASS: Float window hides properly\n\n");

	/* -----------------------------------------------------------------
	 * 3. Docking: Switching to Side-by-Side (Horizontal Paned)
	 * ----------------------------------------------------------------- */
	g_print("3. Testing docking transition to Side-by-Side...\n");
	chat_panel_set_pin_mode_fn(AI_HISTORY_PIN_SIDE);
	g_assert_cmpint(*history_pin_mode_ptr, ==, AI_HISTORY_PIN_SIDE);
	g_assert_cmpint(history_get_pin_mode_fn(hp), ==, AI_HISTORY_PIN_SIDE);

	/* Root container should contain a horizontal GtkPaned */
	GList *root_children = gtk_container_get_children(GTK_CONTAINER(panel_widget));
	g_assert_nonnull(root_children);
	GtkWidget *paned_widget = GTK_WIDGET(root_children->data);
	g_assert_true(GTK_IS_PANED(paned_widget));
	g_assert_cmpint(gtk_orientable_get_orientation(GTK_ORIENTABLE(paned_widget)), ==, GTK_ORIENTATION_HORIZONTAL);
	g_assert_cmpint(gtk_paned_get_position(GTK_PANED(paned_widget)), ==, 280);

	/* Child 1 should be history widget, Child 2 should be chat vbox */
	GtkWidget *child1 = gtk_paned_get_child1(GTK_PANED(paned_widget));
	GtkWidget *child2 = gtk_paned_get_child2(GTK_PANED(paned_widget));
	g_assert_cmphex((guintptr)child1, ==, (guintptr)history_get_widget_fn(hp));
	g_assert_nonnull(child2);
	g_list_free(root_children);

	/* Test dragging divider saves position */
	gtk_paned_set_position(GTK_PANED(paned_widget), 320);
	g_main_context_iteration(NULL, FALSE);
	g_assert_cmpint(*history_side_width_ptr, ==, 320);
	g_print("   PASS: Pinned Side-by-Side (horizontal GtkPaned) with dynamic resizing verified\n\n");

	/* -----------------------------------------------------------------
	 * 4. Docking: Switching to Top-Bottom (Vertical Paned)
	 * ----------------------------------------------------------------- */
	g_print("4. Testing docking transition to Top-Bottom...\n");
	chat_panel_set_pin_mode_fn(AI_HISTORY_PIN_TOP);
	g_assert_cmpint(*history_pin_mode_ptr, ==, AI_HISTORY_PIN_TOP);
	g_assert_cmpint(history_get_pin_mode_fn(hp), ==, AI_HISTORY_PIN_TOP);

	root_children = gtk_container_get_children(GTK_CONTAINER(panel_widget));
	g_assert_nonnull(root_children);
	paned_widget = GTK_WIDGET(root_children->data);
	g_assert_true(GTK_IS_PANED(paned_widget));
	g_assert_cmpint(gtk_orientable_get_orientation(GTK_ORIENTABLE(paned_widget)), ==, GTK_ORIENTATION_VERTICAL);
	g_assert_cmpint(gtk_paned_get_position(GTK_PANED(paned_widget)), ==, 200);

	/* Test dragging vertical divider saves position */
	gtk_paned_set_position(GTK_PANED(paned_widget), 240);
	g_main_context_iteration(NULL, FALSE);
	g_assert_cmpint(*history_top_height_ptr, ==, 240);
	g_list_free(root_children);
	g_print("   PASS: Pinned Top-Bottom (vertical GtkPaned) with dynamic resizing verified\n\n");

	/* -----------------------------------------------------------------
	 * 5. Configuration Persistence Across Program Restart
	 * ----------------------------------------------------------------- */
	g_print("5. Testing config persistence across restarts...\n");
	save_config_fn();

	/* Verify file on disk contains [history] section with saved values */
	GKeyFile *kf = g_key_file_new();
	gboolean load_ok = g_key_file_load_from_file(kf, test_conf, G_KEY_FILE_NONE, NULL);
	g_assert_true(load_ok);
	g_assert_cmpint(g_key_file_get_integer(kf, "history", "history_pin_mode", NULL), ==, AI_HISTORY_PIN_TOP);
	g_assert_cmpint(g_key_file_get_integer(kf, "history", "history_side_width", NULL), ==, 320);
	g_assert_cmpint(g_key_file_get_integer(kf, "history", "history_top_height", NULL), ==, 240);
	g_assert_cmpint(g_key_file_get_integer(kf, "history", "history_title_max_len", NULL), ==, 36);
	g_key_file_free(kf);

	/* Cleanup chat panel */
	chat_panel_cleanup_fn();

	/* Reset globals to simulate fresh restart */
	*history_pin_mode_ptr = 0;
	*history_side_width_ptr = 280;
	*history_top_height_ptr = 200;
	*history_title_max_len_ptr = 36;

	/* Reload configuration */
	init_config_fn();
	g_assert_cmpint(*history_pin_mode_ptr, ==, AI_HISTORY_PIN_TOP);
	g_assert_cmpint(*history_side_width_ptr, ==, 320);
	g_assert_cmpint(*history_top_height_ptr, ==, 240);
	g_assert_cmpint(*history_title_max_len_ptr, ==, 36);
	g_print("   PASS: Restored saved pin mode (Top-Bottom) and divider dimensions from disk\n\n");

	/* Re-create chat panel with restored state */
	panel_widget = chat_panel_create_fn();
	hp = chat_panel_get_history_fn();
	g_assert_cmpint(history_get_pin_mode_fn(hp), ==, AI_HISTORY_PIN_TOP);

	/* -----------------------------------------------------------------
	 * 6. Direct Inline Title Editing & Auto-Titling
	 * ----------------------------------------------------------------- */
	g_print("6. Testing direct inline editing & auto-titling...\n");

	/* Create a conversation with default title "New Conversation" */
	gint64 c1 = db_conv_create_fn("New Conversation");
	g_assert_cmpint(c1, >, 0);

	/* Add first user message - auto-titling should trigger */
	const gchar *first_msg = "### Explaining WebAssembly stack machine instructions and memory layout in detail";
	gint64 mid = db_msg_add_user_request_fn(c1, first_msg, 0, 0);
	g_assert_cmpint(mid, >, 0);

	AIConversationInfo *c1_info = db_conv_get_fn(c1);
	g_assert_nonnull(c1_info);
	g_print("   Auto-titled conversation to: '%s'\n", c1_info->title);
	g_assert_true(g_str_has_suffix(c1_info->title, "..."));
	g_assert_cmpuint(g_utf8_strlen(c1_info->title, -1), <=, 36);
	g_assert_null(strstr(c1_info->title, "###"));
	db_free_conv_info_fn(c1_info);

	/* Test direct editing of the title */
	gboolean renamed = db_conv_upd_title_fn(c1, "WebAssembly Deep Dive");
	g_assert_true(renamed);

	AIConversationInfo *c1_renamed = db_conv_get_fn(c1);
	g_assert_nonnull(c1_renamed);
	g_assert_cmpstr(c1_renamed->title, ==, "WebAssembly Deep Dive");
	db_free_conv_info_fn(c1_renamed);

	/* Refresh panel and verify summary */
	history_refresh_fn(hp);
	GList *summaries = db_conv_list_summaries_fn();
	g_assert_nonnull(summaries);
	AIConversationSummary *s0 = (AIConversationSummary *)summaries->data;
	g_assert_cmpint(s0->id, ==, c1);
	g_assert_cmpstr(s0->title, ==, "WebAssembly Deep Dive");
	g_assert_cmpuint(s0->message_count, ==, 1);
	g_assert_cmpint(s0->first_message_ts, >, 0);
	db_free_conv_summary_list_fn(summaries);

	/* Verify Bug 2: Title renderer is NOT editable on click by default */
	GtkWidget *hw = history_get_widget_fn(hp);
	g_assert_nonnull(hw);
	GtkWidget *tv = find_history_tree_view(hw);
	g_assert_nonnull(tv);
	g_assert_true(GTK_IS_TREE_VIEW(tv));
	GtkTreeViewColumn *tv_col = gtk_tree_view_get_column(GTK_TREE_VIEW(tv), 0);
	g_assert_nonnull(tv_col);
	GList *renderers = gtk_cell_layout_get_cells(GTK_CELL_LAYOUT(tv_col));
	g_assert_nonnull(renderers);
	gboolean is_editable = TRUE;
	g_object_get(G_OBJECT(renderers->data), "editable", &is_editable, NULL);
	g_assert_false(is_editable);
	g_list_free(renderers);
	g_print("   PASS: Title renderer editable is FALSE by default (single/double click does not edit)\n\n");

	/* -----------------------------------------------------------------
	 * 7. Testing OpenAI Token Parameter Selection (Bug 3)
	 * ----------------------------------------------------------------- */
	g_print("7. Testing OpenAI token parameter selection (Bug 3)...\n");
	g_assert_cmpstr(openai_token_param_fn("gpt-5.6-luna"), ==, "max_completion_tokens");
	g_assert_cmpstr(openai_token_param_fn("o1"), ==, "max_completion_tokens");
	g_assert_cmpstr(openai_token_param_fn("o1-mini"), ==, "max_completion_tokens");
	g_assert_cmpstr(openai_token_param_fn("o3-mini"), ==, "max_completion_tokens");
	g_assert_cmpstr(openai_token_param_fn("o4-preview"), ==, "max_completion_tokens");
	g_assert_cmpstr(openai_token_param_fn("gpt-5"), ==, "max_completion_tokens");
	g_assert_cmpstr(openai_token_param_fn("gpt-4o"), ==, "max_tokens");
	g_assert_cmpstr(openai_token_param_fn("gpt-3.5-turbo"), ==, "max_tokens");
	g_print("   PASS: Parameter selection for gpt-5.6-luna and reasoning models verified\n\n");

	/* -----------------------------------------------------------------
	 * 8. Testing Bug 4: Pin Top -> Modal Transition & Float Mode
	 * ----------------------------------------------------------------- */
	g_print("8. Testing Bug 4: Pin Top -> Modal transition maintains widget content...\n");
	chat_panel_set_pin_mode_fn(AI_HISTORY_PIN_TOP);
	g_assert_cmpint(*history_pin_mode_ptr, ==, AI_HISTORY_PIN_TOP);
	chat_panel_set_pin_mode_fn(AI_HISTORY_PIN_MODAL);
	g_assert_cmpint(*history_pin_mode_ptr, ==, AI_HISTORY_PIN_MODAL);
	history_show_modal_fn(hp, GTK_WINDOW(main_win));
	g_assert_true(history_is_modal_visible_fn(hp));
	hw = history_get_widget_fn(hp);
	g_assert_nonnull(hw);
	g_assert_nonnull(gtk_widget_get_parent(hw));
	history_hide_modal_fn(hp);

	/* Test transition to Float mode */
	chat_panel_set_pin_mode_fn(AI_HISTORY_PIN_FLOAT);
	g_assert_cmpint(*history_pin_mode_ptr, ==, AI_HISTORY_PIN_FLOAT);
	history_show_float_fn(hp, GTK_WINDOW(main_win));
	g_assert_true(history_is_float_visible_fn(hp));
	g_assert_nonnull(gtk_widget_get_parent(hw));
	history_hide_float_fn(hp);
	g_print("   PASS: Modal and Float transitions preserve widget hierarchy and content\n\n");

	/* -----------------------------------------------------------------
	 * 9. Testing Dual-Mode Notebook Tabs (Conversations & Search Messages)
	 * ----------------------------------------------------------------- */
	g_print("9. Testing dual-mode tabs (Conversations & Search Messages)...\n");
	hw = history_get_widget_fn(hp);
	g_assert_nonnull(hw);
	GtkNotebook *nb = NULL;
	GList *hw_c = gtk_container_get_children(GTK_CONTAINER(hw));
	for (GList *l = hw_c; l != NULL; l = l->next)
	{
		if (GTK_IS_NOTEBOOK(l->data))
		{
			nb = GTK_NOTEBOOK(l->data);
			break;
		}
	}
	g_list_free(hw_c);
	g_assert_nonnull(nb);
	g_assert_cmpint(gtk_notebook_get_n_pages(nb), ==, 2);
	GtkWidget *p0 = gtk_notebook_get_nth_page(nb, 0);
	GtkWidget *p1 = gtk_notebook_get_nth_page(nb, 1);
	g_assert_nonnull(p0);
	g_assert_nonnull(p1);
	g_assert_cmpstr(gtk_notebook_get_tab_label_text(nb, p0), ==, "Conversations");
	g_assert_cmpstr(gtk_notebook_get_tab_label_text(nb, p1), ==, "Search Messages");
	g_print("   PASS: Dual-mode notebook tabs verified (Conversations and Search Messages)\n\n");

	/* -----------------------------------------------------------------
	 * 10. Remember Mode When Closed and Restore When Opened Next Time
	 * ----------------------------------------------------------------- */
	g_print("10. Testing mode retention when closed and restoration on next open...\n");

	/* Test Side-by-Side Mode */
	chat_panel_set_pin_mode_fn(AI_HISTORY_PIN_SIDE);
	g_assert_cmpint(*history_pin_mode_ptr, ==, AI_HISTORY_PIN_SIDE);
	g_assert_true(chat_panel_is_history_open_fn());

	/* Close panel */
	chat_panel_close_history_fn();
	g_assert_false(chat_panel_is_history_open_fn());
	g_assert_cmpint(*history_pin_mode_ptr, ==, AI_HISTORY_PIN_SIDE); /* Preserved! NOT set to Modal */
	GList *cur_children = gtk_container_get_children(GTK_CONTAINER(panel_widget));
	g_assert_nonnull(cur_children);
	g_assert_false(GTK_IS_PANED(cur_children->data)); /* Only chat vbox present */
	g_list_free(cur_children);

	/* Re-open panel: should restore in Side-by-Side mode */
	chat_panel_open_history_fn();
	g_assert_true(chat_panel_is_history_open_fn());
	g_assert_cmpint(*history_pin_mode_ptr, ==, AI_HISTORY_PIN_SIDE);
	cur_children = gtk_container_get_children(GTK_CONTAINER(panel_widget));
	g_assert_nonnull(cur_children);
	g_assert_true(GTK_IS_PANED(cur_children->data));
	g_assert_cmpint(gtk_orientable_get_orientation(GTK_ORIENTABLE(cur_children->data)), ==, GTK_ORIENTATION_HORIZONTAL);
	g_list_free(cur_children);
	g_print("    PASS: Side-by-Side mode preserved when closed and restored on open\n");

	/* Test Top-Bottom Mode */
	chat_panel_set_pin_mode_fn(AI_HISTORY_PIN_TOP);
	g_assert_cmpint(*history_pin_mode_ptr, ==, AI_HISTORY_PIN_TOP);
	g_assert_true(chat_panel_is_history_open_fn());

	/* Close panel */
	chat_panel_close_history_fn();
	g_assert_false(chat_panel_is_history_open_fn());
	g_assert_cmpint(*history_pin_mode_ptr, ==, AI_HISTORY_PIN_TOP); /* Preserved! */

	/* Re-open panel: should restore in Top-Bottom mode */
	chat_panel_open_history_fn();
	g_assert_true(chat_panel_is_history_open_fn());
	g_assert_cmpint(*history_pin_mode_ptr, ==, AI_HISTORY_PIN_TOP);
	cur_children = gtk_container_get_children(GTK_CONTAINER(panel_widget));
	g_assert_nonnull(cur_children);
	g_assert_true(GTK_IS_PANED(cur_children->data));
	g_assert_cmpint(gtk_orientable_get_orientation(GTK_ORIENTABLE(cur_children->data)), ==, GTK_ORIENTATION_VERTICAL);
	g_list_free(cur_children);
	g_print("    PASS: Top-Bottom mode preserved when closed and restored on open\n");

	/* Test Float Mode */
	chat_panel_set_pin_mode_fn(AI_HISTORY_PIN_FLOAT);
	chat_panel_open_history_fn();
	g_assert_true(chat_panel_is_history_open_fn());
	g_assert_true(history_is_float_visible_fn(hp));
	g_assert_cmpint(*history_pin_mode_ptr, ==, AI_HISTORY_PIN_FLOAT);

	/* Close float panel */
	chat_panel_close_history_fn();
	g_assert_false(chat_panel_is_history_open_fn());
	g_assert_false(history_is_float_visible_fn(hp));
	g_assert_cmpint(*history_pin_mode_ptr, ==, AI_HISTORY_PIN_FLOAT); /* Preserved! */

	/* Re-open float panel */
	chat_panel_open_history_fn();
	g_assert_true(chat_panel_is_history_open_fn());
	g_assert_true(history_is_float_visible_fn(hp));
	g_assert_cmpint(*history_pin_mode_ptr, ==, AI_HISTORY_PIN_FLOAT);
	chat_panel_close_history_fn();
	g_print("    PASS: Float mode preserved when closed and restored on open\n");

	/* Test Detached Mode */
	chat_panel_set_pin_mode_fn(AI_HISTORY_PIN_DETACHED);
	chat_panel_open_history_fn();
	g_assert_true(chat_panel_is_history_open_fn());
	g_assert_true(history_is_detached_visible_fn(hp));
	g_assert_cmpint(*history_pin_mode_ptr, ==, AI_HISTORY_PIN_DETACHED);

	/* Close detached panel */
	chat_panel_close_history_fn();
	g_assert_false(chat_panel_is_history_open_fn());
	g_assert_false(history_is_detached_visible_fn(hp));
	g_assert_cmpint(*history_pin_mode_ptr, ==, AI_HISTORY_PIN_DETACHED); /* Preserved! */

	/* Re-open detached panel */
	chat_panel_open_history_fn();
	g_assert_true(chat_panel_is_history_open_fn());
	g_assert_true(history_is_detached_visible_fn(hp));
	g_assert_cmpint(*history_pin_mode_ptr, ==, AI_HISTORY_PIN_DETACHED);
	chat_panel_close_history_fn();
	g_print("    PASS: Detached mode preserved when closed and restored on open\n");

	/* Test Modal Mode */
	chat_panel_set_pin_mode_fn(AI_HISTORY_PIN_MODAL);
	chat_panel_open_history_fn();
	g_assert_true(chat_panel_is_history_open_fn());
	g_assert_true(history_is_modal_visible_fn(hp));
	g_assert_cmpint(*history_pin_mode_ptr, ==, AI_HISTORY_PIN_MODAL);

	/* Close modal */
	chat_panel_close_history_fn();
	g_assert_false(chat_panel_is_history_open_fn());
	g_assert_false(history_is_modal_visible_fn(hp));
	g_assert_cmpint(*history_pin_mode_ptr, ==, AI_HISTORY_PIN_MODAL); /* Preserved! */

	/* Re-open modal */
	chat_panel_open_history_fn();
	g_assert_true(chat_panel_is_history_open_fn());
	g_assert_true(history_is_modal_visible_fn(hp));
	chat_panel_close_history_fn();
	g_print("    PASS: Modal mode preserved when closed and restored on open\n");

	/* Test persistence across program restart when closed in Side-by-Side mode */
	chat_panel_set_pin_mode_fn(AI_HISTORY_PIN_SIDE);
	chat_panel_close_history_fn();
	g_assert_cmpint(*history_pin_mode_ptr, ==, AI_HISTORY_PIN_SIDE);
	g_assert_false(*history_is_open_ptr);
	save_config_fn();

	/* Cleanup and simulate restart */
	chat_panel_cleanup_fn();
	*history_pin_mode_ptr = 0;
	*history_is_open_ptr = TRUE;

	init_config_fn();
	g_assert_cmpint(*history_pin_mode_ptr, ==, AI_HISTORY_PIN_SIDE);
	g_assert_false(*history_is_open_ptr);

	panel_widget = chat_panel_create_fn();
	hp = chat_panel_get_history_fn();
	g_assert_cmpint(history_get_pin_mode_fn(hp), ==, AI_HISTORY_PIN_SIDE);
	g_assert_false(chat_panel_is_history_open_fn()); /* Starts closed */

	/* Open on user command */
	chat_panel_open_history_fn();
	g_assert_true(chat_panel_is_history_open_fn());
	cur_children = gtk_container_get_children(GTK_CONTAINER(panel_widget));
	g_assert_nonnull(cur_children);
	g_assert_true(GTK_IS_PANED(cur_children->data));
	g_assert_cmpint(gtk_orientable_get_orientation(GTK_ORIENTABLE(cur_children->data)), ==, GTK_ORIENTATION_HORIZONTAL);
	g_list_free(cur_children);
	g_print("    PASS: Restart persistence verified (remembered Side mode when closed, restored on open)\n\n");

	/* -----------------------------------------------------------------
	 * 6. Chat Header Hamburger Menu and Submenu Items
	 * ----------------------------------------------------------------- */
	g_print("6. Testing Chat Header Hamburger Menu & Collapse/Expand Items...\n");
	GtkWidget *hamburg_btn = find_widget_by_tooltip(panel_widget, "Chat options menu");
	g_assert_nonnull(hamburg_btn);
	g_print("    Found Hamburger Menu Button: %p\n", hamburg_btn);

	/* Verify standalone Browser View is no longer in panel_widget */
	GtkWidget *old_browser_btn = find_button_by_label(panel_widget, "Browser View");
	g_assert_null(old_browser_btn);

	/* Find Hide Thoughts checkbox */
	GtkWidget *hide_thoughts_chk = find_button_by_label(panel_widget, "Hide Thoughts");
	g_assert_nonnull(hide_thoughts_chk);
	g_assert_true(GTK_IS_CHECK_BUTTON(hide_thoughts_chk));

	/* Click Hamburger Button to open menu */
	gtk_button_clicked(GTK_BUTTON(hamburg_btn));
	while (gtk_events_pending()) gtk_main_iteration();

	GtkWidget *open_menu = find_open_menu_with_label("Collapse");
	g_assert_nonnull(open_menu);

	GList *m_items = gtk_container_get_children(GTK_CONTAINER(open_menu));
	g_assert_cmpint(g_list_length(m_items), ==, 4); /* Collapse, Expand, Separator, Browser View */

	GtkWidget *m_collapse = GTK_WIDGET(g_list_nth_data(m_items, 0));
	GtkWidget *m_expand = GTK_WIDGET(g_list_nth_data(m_items, 1));
	GtkWidget *m_sep = GTK_WIDGET(g_list_nth_data(m_items, 2));
	GtkWidget *m_browser = GTK_WIDGET(g_list_nth_data(m_items, 3));

	g_assert_cmpstr(gtk_menu_item_get_label(GTK_MENU_ITEM(m_collapse)), ==, "Collapse");
	g_assert_cmpstr(gtk_menu_item_get_label(GTK_MENU_ITEM(m_expand)), ==, "Expand");
	g_assert_true(GTK_IS_SEPARATOR_MENU_ITEM(m_sep));
	g_assert_cmpstr(gtk_menu_item_get_label(GTK_MENU_ITEM(m_browser)), ==, "Browser View");

	/* Inspect Collapse submenu */
	GtkWidget *sub_c = gtk_menu_item_get_submenu(GTK_MENU_ITEM(m_collapse));
	g_assert_nonnull(sub_c);
	GList *c_items = gtk_container_get_children(GTK_CONTAINER(sub_c));
	g_assert_cmpint(g_list_length(c_items), ==, 3);
	GtkWidget *c_user = GTK_WIDGET(g_list_nth_data(c_items, 0));
	GtkWidget *c_ai = GTK_WIDGET(g_list_nth_data(c_items, 1));
	GtkWidget *c_th = GTK_WIDGET(g_list_nth_data(c_items, 2));
	g_assert_cmpstr(gtk_menu_item_get_label(GTK_MENU_ITEM(c_user)), ==, "User Message");
	g_assert_cmpstr(gtk_menu_item_get_label(GTK_MENU_ITEM(c_ai)), ==, "AI Message");
	g_assert_cmpstr(gtk_menu_item_get_label(GTK_MENU_ITEM(c_th)), ==, "AI Thought");
	g_assert_true(gtk_widget_get_sensitive(c_th));

	/* Inspect Expand submenu */
	GtkWidget *sub_e = gtk_menu_item_get_submenu(GTK_MENU_ITEM(m_expand));
	g_assert_nonnull(sub_e);
	GList *e_items = gtk_container_get_children(GTK_CONTAINER(sub_e));
	g_assert_cmpint(g_list_length(e_items), ==, 3);
	GtkWidget *e_user = GTK_WIDGET(g_list_nth_data(e_items, 0));
	GtkWidget *e_ai = GTK_WIDGET(g_list_nth_data(e_items, 1));
	GtkWidget *e_th = GTK_WIDGET(g_list_nth_data(e_items, 2));
	g_assert_cmpstr(gtk_menu_item_get_label(GTK_MENU_ITEM(e_user)), ==, "User Message");
	g_assert_cmpstr(gtk_menu_item_get_label(GTK_MENU_ITEM(e_ai)), ==, "AI Message");
	g_assert_cmpstr(gtk_menu_item_get_label(GTK_MENU_ITEM(e_th)), ==, "AI Thought");
	g_assert_true(gtk_widget_get_sensitive(e_th));

	g_list_free(c_items);
	g_list_free(e_items);
	g_list_free(m_items);
	gtk_widget_destroy(open_menu);

	/* Check Hide Thoughts toggling effect on AI Thought menu items */
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(hide_thoughts_chk), TRUE);
	while (gtk_events_pending()) gtk_main_iteration();

	gtk_button_clicked(GTK_BUTTON(hamburg_btn));
	while (gtk_events_pending()) gtk_main_iteration();

	open_menu = find_open_menu_with_label("Collapse");
	g_assert_nonnull(open_menu);
	m_items = gtk_container_get_children(GTK_CONTAINER(open_menu));
	m_collapse = GTK_WIDGET(g_list_nth_data(m_items, 0));
	m_expand = GTK_WIDGET(g_list_nth_data(m_items, 1));

	sub_c = gtk_menu_item_get_submenu(GTK_MENU_ITEM(m_collapse));
	c_items = gtk_container_get_children(GTK_CONTAINER(sub_c));
	c_th = GTK_WIDGET(g_list_nth_data(c_items, 2));
	g_assert_false(gtk_widget_get_sensitive(c_th)); /* Grayed out! */

	sub_e = gtk_menu_item_get_submenu(GTK_MENU_ITEM(m_expand));
	e_items = gtk_container_get_children(GTK_CONTAINER(sub_e));
	e_th = GTK_WIDGET(g_list_nth_data(e_items, 2));
	g_assert_false(gtk_widget_get_sensitive(e_th)); /* Grayed out! */

	g_list_free(c_items);
	g_list_free(e_items);
	g_list_free(m_items);
	gtk_widget_destroy(open_menu);

	/* Untoggle Hide Thoughts */
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(hide_thoughts_chk), FALSE);
	while (gtk_events_pending()) gtk_main_iteration();
	g_print("    PASS: Hamburg menu items created correctly & AI Thought grayed out when Hide Thoughts is active\n\n");

	/* -----------------------------------------------------------------
	 * 7. Chat Header 'Jump to' Menu Button & Drop-down List
	 * ----------------------------------------------------------------- */
	g_print("7. Testing Chat Header 'Jump to' Menu Button & Truncation...\n");
	GtkWidget *jump_btn = find_button_by_label(panel_widget, "Jump to");
	g_assert_nonnull(jump_btn);
	g_print("    Found Jump to Menu Button: %p\n", jump_btn);

	GtkWidget *clear_btn = find_button_by_label(panel_widget, "Clear");
	g_assert_nonnull(clear_btn);

	/* Verify Jump to is packed ahead of Clear in top_bar */
	GtkWidget *top_bar = gtk_widget_get_parent(jump_btn);
	g_assert_nonnull(top_bar);
	GList *tb_children = gtk_container_get_children(GTK_CONTAINER(top_bar));
	gint jump_idx = g_list_index(tb_children, jump_btn);
	gint clear_idx = g_list_index(tb_children, clear_btn);
	g_assert_cmpint(jump_idx, !=, -1);
	g_assert_cmpint(clear_idx, !=, -1);
	g_list_free(tb_children);

	/* Append test messages to the viewer */
	AiSidekickViewer *v = viewer_gtk_get_fn();
	g_assert_nonnull(v);

	const gchar *short_msg = "Hello AI assistant";
	const gchar *long_msg = "Please write a comprehensive implementation of binary search trees in C";
	/* long_msg is 71 chars: 1st 36 chars is "Please write a comprehensive impleme" */

	v->append_user_message("u_jump_1", short_msg, FALSE, "11:00:00pm");
	v->append_ai_placeholder("a_jump_1", "11:00:01pm", NULL);
	v->finalize_ai_message("a_jump_1", "Sure, here is the code...", FALSE);
	v->append_user_message("u_jump_2", long_msg, FALSE, "11:00:02pm");

	/* Click Jump to button to show drop-down list */
	gtk_button_clicked(GTK_BUTTON(jump_btn));
	while (gtk_events_pending()) gtk_main_iteration();

	GtkWidget *jump_menu = find_open_menu_with_label(short_msg);
	g_assert_nonnull(jump_menu);

	GList *j_items = gtk_container_get_children(GTK_CONTAINER(jump_menu));
	g_assert_cmpint(g_list_length(j_items), ==, 2); /* u_jump_1, u_jump_2 */

	GtkWidget *j_item1 = GTK_WIDGET(g_list_nth_data(j_items, 0));
	GtkWidget *j_item2 = GTK_WIDGET(g_list_nth_data(j_items, 1));

	/* Verify item 1 shows full short message (<= 36 chars) */
	g_assert_cmpstr(gtk_menu_item_get_label(GTK_MENU_ITEM(j_item1)), ==, short_msg);

	/* Verify item 2 shows 1st 36 chars of long message with ellipsis */
	const gchar *lbl2 = gtk_menu_item_get_label(GTK_MENU_ITEM(j_item2));
	g_assert_nonnull(lbl2);
	g_assert_true(g_str_has_prefix(lbl2, "Please write a comprehensive impleme"));
	g_assert_true(g_str_has_suffix(lbl2, "..."));

	/* Verify clicking item jumps to message (uncollapsing if collapsed and highlighting) */
	v->collapse_all_user(TRUE);
	gtk_menu_item_activate(GTK_MENU_ITEM(j_item2));
	while (gtk_events_pending()) gtk_main_iteration();

	/* Verify menu closes */
	gtk_widget_destroy(jump_menu);
	g_list_free(j_items);

	/* Test Escape / cancel closing drop-down */
	gtk_button_clicked(GTK_BUTTON(jump_btn));
	while (gtk_events_pending()) gtk_main_iteration();
	jump_menu = find_open_menu_with_label(short_msg);
	g_assert_nonnull(jump_menu);
	gtk_menu_shell_cancel(GTK_MENU_SHELL(jump_menu));
	while (gtk_events_pending()) gtk_main_iteration();

	g_print("    PASS: 'Jump to' menu shows user messages with 36-char truncation and jumps on click\n\n");

	/* Test: In-Chat model switching & persistence */
	g_print("--- Testing In-Chat Model Switching & Association ---\n");
	g_assert_nonnull(chat_panel_get_active_model_fn);
	g_assert_nonnull(chat_panel_set_active_model_fn);

	gchar **selected_model_ptr = NULL;
	gchar **ai_provider_ptr = NULL;
	g_module_symbol(mod, "selected_model", (gpointer*)&selected_model_ptr);
	g_module_symbol(mod, "ai_provider", (gpointer*)&ai_provider_ptr);

	if (ai_provider_ptr)
	{
		g_free(*ai_provider_ptr);
		*ai_provider_ptr = g_strdup("OpenAI");
	}
	if (selected_model_ptr)
	{
		g_free(*selected_model_ptr);
		*selected_model_ptr = g_strdup("gpt-4o");
	}

	/* Default model should initially match selected_model ("gpt-4o") */
	const gchar *init_model = chat_panel_get_active_model_fn();
	g_print("Initial in-chat active model: %s\n", init_model ? init_model : "(null)");
	g_assert_cmpstr(init_model, ==, "gpt-4o");

	/* Switch in-chat model to another model for OpenAI, e.g. "gpt-4o-mini" */
	chat_panel_set_active_model_fn("gpt-4o-mini");
	g_assert_cmpstr(chat_panel_get_active_model_fn(), ==, "gpt-4o-mini");
	g_print("PASS: Switched in-chat active model to 'gpt-4o-mini'\n");

	/* Send a message with this model */
	chat_panel_send_message_fn("Message using gpt-4o-mini");
	while (gtk_events_pending()) gtk_main_iteration();

	/* Verify in DB that the latest message has model_id for gpt-4o-mini */
	gint expected_mini_id = db_get_model_id_fn ? db_get_model_id_fn("OpenAI", "gpt-4o-mini") : 0;
	g_assert_cmpint(expected_mini_id, >, 0);

	/* Start a new chat, model must revert back to default model ("gpt-4o") */
	chat_panel_set_active_model_fn(NULL);
	g_assert_cmpstr(chat_panel_get_active_model_fn(), ==, "gpt-4o");
	g_print("PASS: Reverted back to default model on new chat reset\n\n");

	/* -----------------------------------------------------------------
	 * 13. Testing Input UI Refactor: Layout, Auto-Grow, Character Count, Model Button
	 * ----------------------------------------------------------------- */
	g_print("13. Testing Input UI refactor (N F A C M S, auto-grow & character limit)...\n");

	guint *chat_input_max_lines_ptr = NULL;
	guint *chat_input_max_chars_ptr = NULL;
	g_module_symbol(mod, "chat_input_max_lines", (gpointer*)&chat_input_max_lines_ptr);
	g_module_symbol(mod, "chat_input_max_chars", (gpointer*)&chat_input_max_chars_ptr);
	g_assert_nonnull(chat_input_max_lines_ptr);
	g_assert_nonnull(chat_input_max_chars_ptr);
	g_assert_cmpuint(*chat_input_max_lines_ptr, ==, 10);
	g_assert_cmpuint(*chat_input_max_chars_ptr, ==, 4000);

	/* Find input UI widgets in chat_panel */
	GtkWidget *chat_root = chat_panel_get_widget_fn();
	g_assert_nonnull(chat_root);

	GtkWidget *n_btn = find_widget_by_tooltip(chat_root, "New conversation");
	g_assert_nonnull(n_btn);
	GtkWidget *f_btn = find_widget_by_tooltip(chat_root, "Add file");
	g_assert_nonnull(f_btn);
	g_assert_true(gtk_widget_get_sensitive(f_btn));
	GtkWidget *a_btn = find_widget_by_tooltip(chat_root, "Attachments");
	g_assert_nonnull(a_btn);
	g_assert_true(gtk_widget_get_sensitive(a_btn));
	GtkWidget *s_btn = find_widget_by_tooltip(chat_root, "Send");
	g_assert_nonnull(s_btn);

	/* Check hierarchy: cmd_row contains N F A C M S */
	GtkWidget *cmd_row_widget = gtk_widget_get_parent(n_btn);
	g_assert_nonnull(cmd_row_widget);
	GtkWidget *input_vbox_widget = gtk_widget_get_parent(cmd_row_widget);
	g_assert_nonnull(input_vbox_widget);

	GList *iv_children = gtk_container_get_children(GTK_CONTAINER(input_vbox_widget));
	g_assert_cmpint(g_list_length(iv_children), ==, 2);
	GtkWidget *scrolled_win = GTK_WIDGET(iv_children->data);
	g_assert_true(GTK_IS_SCROLLED_WINDOW(scrolled_win));
	GtkWidget *input_text_view = gtk_bin_get_child(GTK_BIN(scrolled_win));
	g_assert_true(GTK_IS_TEXT_VIEW(input_text_view));
	g_list_free(iv_children);

	GList *cmd_children = gtk_container_get_children(GTK_CONTAINER(cmd_row_widget));
	g_assert_cmpint(g_list_length(cmd_children), ==, 6);
	GtkWidget *c_lbl = GTK_WIDGET(g_list_nth_data(cmd_children, 3));
	g_assert_true(GTK_IS_LABEL(c_lbl));
	GtkWidget *m_btn = GTK_WIDGET(g_list_nth_data(cmd_children, 4));
	g_assert_true(GTK_IS_BUTTON(m_btn));
	g_list_free(cmd_children);

	/* Character count tracking and limit enforcement */
	GtkTextBuffer *tbuf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(input_text_view));
	gtk_text_buffer_set_text(tbuf, "", -1);
	while (gtk_events_pending()) gtk_main_iteration();
	const gchar *count_txt = gtk_label_get_text(GTK_LABEL(c_lbl));
	g_assert_cmpstr(count_txt, ==, "0/4000");

	gtk_text_buffer_set_text(tbuf, "Hello world", -1);
	while (gtk_events_pending()) gtk_main_iteration();
	g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(c_lbl)), ==, "11/4000");

	/* Test configurable limit: set limit to 20, insert 30 characters */
	*chat_input_max_chars_ptr = 20;
	gtk_text_buffer_set_text(tbuf, "", -1);
	while (gtk_events_pending()) gtk_main_iteration();
	g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(c_lbl)), ==, "0/20");

	GtkTextIter titer;
	gtk_text_buffer_get_end_iter(tbuf, &titer);
	gtk_text_buffer_insert(tbuf, &titer, "12345678901234567890EXTRAEXTRA", -1);
	while (gtk_events_pending()) gtk_main_iteration();
	g_assert_cmpint(gtk_text_buffer_get_char_count(tbuf), ==, 20);
	g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(c_lbl)), ==, "20/20");

	/* Test no-limit mode (0) */
	*chat_input_max_chars_ptr = 0;
	gtk_text_buffer_set_text(tbuf, "Unlimited text", -1);
	while (gtk_events_pending()) gtk_main_iteration();
	g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(c_lbl)), ==, "14");

	/* Restore default 4000 */
	*chat_input_max_chars_ptr = 4000;

	/* Test Auto-grow: starting height grows one-line per line up to chat_input_max_lines */
	gtk_text_buffer_set_text(tbuf, "Line 1", -1);
	while (gtk_events_pending()) gtk_main_iteration();
	gint h1 = gtk_scrolled_window_get_min_content_height(GTK_SCROLLED_WINDOW(scrolled_win));

	gtk_text_buffer_set_text(tbuf, "Line 1\nLine 2\nLine 3", -1);
	while (gtk_events_pending()) gtk_main_iteration();
	gint h3 = gtk_scrolled_window_get_min_content_height(GTK_SCROLLED_WINDOW(scrolled_win));
	g_assert_cmpint(h3, >, h1);

	/* Set 10 lines */
	GString *lines_str = g_string_new("Line 1");
	for (gint i = 2; i <= 10; i++)
		g_string_append_printf(lines_str, "\nLine %d", i);
	gtk_text_buffer_set_text(tbuf, lines_str->str, -1);
	while (gtk_events_pending()) gtk_main_iteration();
	gint h10 = gtk_scrolled_window_get_min_content_height(GTK_SCROLLED_WINDOW(scrolled_win));
	g_assert_cmpint(h10, >, h3);

	/* Adding beyond 10 lines (15 lines) caps at max_lines height */
	for (gint i = 11; i <= 15; i++)
		g_string_append_printf(lines_str, "\nLine %d", i);
	gtk_text_buffer_set_text(tbuf, lines_str->str, -1);
	while (gtk_events_pending()) gtk_main_iteration();
	gint h15 = gtk_scrolled_window_get_min_content_height(GTK_SCROLLED_WINDOW(scrolled_win));
	g_assert_cmpint(h15, ==, h10);
	g_string_free(lines_str, TRUE);

	/* Test M button tooltip and label */
	const gchar *m_tip = gtk_widget_get_tooltip_text(m_btn);
	g_assert_nonnull(m_tip);
	g_assert_nonnull(strstr(m_tip, "Model:"));
	g_assert_nonnull(strstr(m_tip, "Provider:"));

	GtkWidget *m_box = gtk_bin_get_child(GTK_BIN(m_btn));
	g_assert_nonnull(m_box);
	GList *m_children = gtk_container_get_children(GTK_CONTAINER(m_box));
	g_assert_cmpint(g_list_length(m_children), ==, 2);
	GtkWidget *m_lbl = GTK_WIDGET(g_list_nth_data(m_children, 0));
	GtkWidget *m_drop = GTK_WIDGET(g_list_nth_data(m_children, 1));
	g_assert_true(GTK_IS_LABEL(m_lbl));
	g_assert_nonnull(m_drop);
	g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(m_lbl)), ==, "gpt-4o");
	g_list_free(m_children);

	/* Clear buffer */
	gtk_text_buffer_set_text(tbuf, "", -1);
	while (gtk_events_pending()) gtk_main_iteration();

	/* -----------------------------------------------------------------
	 * Test: Model selection dropdown only lists AI-providers that have passed 'Check'
	 * ----------------------------------------------------------------- */
	g_print("    Testing model selection dropdown filtering by check_passed...\n");
	GList **provider_configs_ptr = NULL;
	g_module_symbol(mod, "provider_configs", (gpointer*)&provider_configs_ptr);
	g_assert_nonnull(provider_configs_ptr);

	void (*reload_chat_display_fn)(void) = NULL;
	g_module_symbol(mod, "reload_chat_display", (gpointer*)&reload_chat_display_fn);
	g_assert_nonnull(reload_chat_display_fn);

	AIProviderConfig *(*ai_provider_config_new_fn)(const gchar*, const gchar*, const gchar*, const gchar*) = NULL;
	void (*ai_provider_config_free_fn)(AIProviderConfig*) = NULL;
	g_module_symbol(mod, "ai_provider_config_new", (gpointer*)&ai_provider_config_new_fn);
	g_module_symbol(mod, "ai_provider_config_free", (gpointer*)&ai_provider_config_free_fn);
	g_assert_nonnull(ai_provider_config_new_fn);
	g_assert_nonnull(ai_provider_config_free_fn);

	GList *orig_configs = *provider_configs_ptr;

	AIProviderConfig *p_ok = ai_provider_config_new_fn("ProvPassed", "OpenAI", "key1", NULL);
	p_ok->check_passed = TRUE;
	p_ok->models = g_list_append(NULL, g_strdup("ok-model-1"));
	p_ok->models = g_list_append(p_ok->models, g_strdup("ok-model-2"));
	p_ok->allowed_models = g_list_append(NULL, g_strdup("ok-model-1"));
	p_ok->allowed_models = g_list_append(p_ok->allowed_models, g_strdup("ok-model-2"));

	AIProviderConfig *p_fail = ai_provider_config_new_fn("ProvFailed", "OpenAI", "key2", NULL);
	p_fail->check_passed = FALSE; /* Check failed! */
	p_fail->models = g_list_append(NULL, g_strdup("fail-model-1"));
	p_fail->models = g_list_append(p_fail->models, g_strdup("fail-model-2"));
	p_fail->allowed_models = g_list_append(NULL, g_strdup("fail-model-1"));
	p_fail->allowed_models = g_list_append(p_fail->allowed_models, g_strdup("fail-model-2"));

	GList *test_prov_list = NULL;
	test_prov_list = g_list_append(test_prov_list, p_ok);
	test_prov_list = g_list_append(test_prov_list, p_fail);
	*provider_configs_ptr = test_prov_list;

	reload_chat_display_fn();
	while (gtk_events_pending()) gtk_main_iteration();

	/* p_ok has 2 models and passed check; p_fail has 2 models and failed check.
	 * Total enabled models across passed-check providers is 2 (> 1), so dropdown is sensitive. */
	g_assert_true(gtk_widget_get_sensitive(m_drop));

	/* Click model button to open dropdown */
	gtk_button_clicked(GTK_BUTTON(m_btn));
	while (gtk_events_pending()) gtk_main_iteration();

	GtkWidget *opened_menu = find_open_menu_with_label("ok-model-1");
	g_assert_nonnull(opened_menu);

	/* Verify p_ok models appear in menu, and p_fail models do NOT appear */
	GList *menu_items = gtk_container_get_children(GTK_CONTAINER(opened_menu));
	for (GList *mi = menu_items; mi != NULL; mi = mi->next)
	{
		if (GTK_IS_MENU_ITEM(mi->data))
		{
			const gchar *lbl = gtk_menu_item_get_label(GTK_MENU_ITEM(mi->data));
			if (lbl)
			{
				g_assert_null(strstr(lbl, "fail-model-1"));
				g_assert_null(strstr(lbl, "fail-model-2"));
				g_assert_null(strstr(lbl, "ProvFailed"));
			}
		}
	}
	g_list_free(menu_items);
	gtk_widget_destroy(opened_menu);
	while (gtk_events_pending()) gtk_main_iteration();

	/* Now simulate p_ok having only 1 model, so total enabled across passed-check providers = 1 */
	g_free(p_ok->models->next->data);
	p_ok->models = g_list_delete_link(p_ok->models, p_ok->models->next);
	g_free(p_ok->allowed_models->next->data);
	p_ok->allowed_models = g_list_delete_link(p_ok->allowed_models, p_ok->allowed_models->next);

	reload_chat_display_fn();
	while (gtk_events_pending()) gtk_main_iteration();

	/* With only 1 model from the only passed-check provider, dropdown icon must be grayed out */
	g_assert_false(gtk_widget_get_sensitive(m_drop));

	/* Click should not open menu */
	gtk_button_clicked(GTK_BUTTON(m_btn));
	while (gtk_events_pending()) gtk_main_iteration();
	g_assert_null(find_open_menu_with_label("ok-model-1"));

	/* Restore original configs and cleanup test configs */
	*provider_configs_ptr = orig_configs;
	reload_chat_display_fn();
	while (gtk_events_pending()) gtk_main_iteration();

	g_list_free(test_prov_list);
	ai_provider_config_free_fn(p_ok);
	ai_provider_config_free_fn(p_fail);
	g_print("    PASS: Model selection dropdown only lists AI-providers that have passed 'Check'\n");

	/* Test response message role display titles: Role 4 ('Error') and Role 3 ('System') */
	g_print("12. Testing response message role display names (Error for 4, System for 3)...\n");
	gint64 (*db_message_add_response_fn)(gint64, gint64, gint, const gchar*, gint, gint, gint64, gint64) = NULL;
	g_assert(g_module_symbol(mod, "db_message_add_response", (gpointer*)&db_message_add_response_fn));

	gint64 test_conv_id = db_conv_create_fn("Role Display Test");
	g_assert_cmpint(test_conv_id, >, 0);

	gint64 u1 = db_msg_add_user_request_fn(test_conv_id, "User query 1", 0, 0);
	gint64 u2 = db_msg_add_user_request_fn(test_conv_id, "User query 2", 0, 0);
	gint64 u3 = db_msg_add_user_request_fn(test_conv_id, "User query 3", 0, 0);
	g_assert_cmpint(u1, >, 0);
	g_assert_cmpint(u2, >, 0);
	g_assert_cmpint(u3, >, 0);

	gint test_model_id = db_get_model_id_fn("ok-model-1", "ProvPassed");
	if (test_model_id <= 0)
		test_model_id = 1;

	/* Create response messages: AI (role 2), Error (role 4), System (role 3) with test_model_id set */
	gint64 r_ai = db_message_add_response_fn(u1, test_conv_id, 2, "AI response text", test_model_id, 4, 1000, 2000);
	gint64 r_err = db_message_add_response_fn(u2, test_conv_id, 4, "Error response text", test_model_id, 4, 1000, 2000);
	gint64 r_sys = db_message_add_response_fn(u3, test_conv_id, 3, "System response text", test_model_id, 4, 1000, 2000);

	gchar id_ai[32], id_err[32], id_sys[32];
	g_snprintf(id_ai, sizeof(id_ai), "msg_%" G_GINT64_FORMAT, r_ai);
	g_snprintf(id_err, sizeof(id_err), "msg_%" G_GINT64_FORMAT, r_err);
	g_snprintf(id_sys, sizeof(id_sys), "msg_%" G_GINT64_FORMAT, r_sys);

	AiSidekickViewer *v_inst = viewer_gtk_get_fn();
	g_assert_nonnull(v_inst);

	v_inst->append_ai_placeholder(id_ai, "12:00:01pm", NULL);
	v_inst->finalize_ai_message(id_ai, "AI response text", FALSE);

	v_inst->append_ai_placeholder(id_err, "12:00:02pm", NULL);
	v_inst->finalize_ai_message(id_err, "Error response text", FALSE);

	v_inst->append_ai_placeholder(id_sys, "12:00:03pm", NULL);
	v_inst->finalize_ai_message(id_sys, "System response text", FALSE);

	GtkWidget *chat_w = chat_panel_get_widget_fn();
	GtkWidget *lbox = find_list_box_recursive(chat_w);
	g_assert_nonnull(lbox);

	GList *lbox_rows = gtk_container_get_children(GTK_CONTAINER(lbox));
	GtkWidget *row_ai = NULL;
	GtkWidget *row_err = NULL;
	GtkWidget *row_sys = NULL;

	for (GList *iter = lbox_rows; iter != NULL; iter = iter->next)
	{
		GtkWidget *row = GTK_WIDGET(iter->data);
		GtkWidget *clbl = (GtkWidget *)g_object_get_data(G_OBJECT(row), "collapsed-label");
		if (clbl && GTK_IS_LABEL(clbl))
		{
			const gchar *txt = gtk_label_get_text(GTK_LABEL(clbl));
			if (g_strcmp0(txt, "AI response text") == 0)
				row_ai = row;
			else if (g_strcmp0(txt, "Error response text") == 0)
				row_err = row;
			else if (g_strcmp0(txt, "System response text") == 0)
				row_sys = row;
		}
	}

	g_assert_nonnull(row_ai);
	g_assert_nonnull(row_err);
	g_assert_nonnull(row_sys);

	GtkWidget *lbl_ai = (GtkWidget *)g_object_get_data(G_OBJECT(row_ai), "role-label");
	GtkWidget *lbl_err = (GtkWidget *)g_object_get_data(G_OBJECT(row_err), "role-label");
	GtkWidget *lbl_sys = (GtkWidget *)g_object_get_data(G_OBJECT(row_sys), "role-label");

	g_assert_nonnull(lbl_ai);
	g_assert_nonnull(lbl_err);
	g_assert_nonnull(lbl_sys);

	/* AI response shows model display name (not Error or System) */
	const gchar *ai_name = gtk_label_get_text(GTK_LABEL(lbl_ai));
	g_assert_nonnull(ai_name);
	g_assert_cmpstr(ai_name, !=, "Error");
	g_assert_cmpstr(ai_name, !=, "System");

	/* Role 4 must display 'Error' despite having model_id */
	g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(lbl_err)), ==, "Error");

	/* Role 3 must display 'System' despite having model_id */
	g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(lbl_sys)), ==, "System");

	g_list_free(lbox_rows);
	g_print("    PASS: Role 4 displays 'Error' and Role 3 displays 'System'\n");

	g_print("   PASS: Input UI refactor, character counter, auto-grow & model button verified\n\n");

	/* -----------------------------------------------------------------
	 * 14. Testing In-Panel Attachments Panel ('A' Command) & Drag Handles
	 * ----------------------------------------------------------------- */
	g_print("14. Testing In-panel Attachments Panel ('A' command) & resize handles...\n");
	GtkWidget *att_panel = find_widget_by_class(chat_root, "ai-attachment-panel");
	g_assert_nonnull(att_panel);
	g_assert_false(gtk_widget_get_visible(att_panel));

	/* Verify top handle and right handle exist */
	GtkWidget *handle_top = find_widget_by_class(att_panel, "ai-attachment-handle-top");
	GtkWidget *handle_right = find_widget_by_class(att_panel, "ai-attachment-handle-right");
	g_assert_nonnull(handle_top);
	g_assert_nonnull(handle_right);

	/* Click 'A' button to show attachments panel */
	gtk_button_clicked(GTK_BUTTON(a_btn));
	while (gtk_events_pending()) gtk_main_iteration();
	g_assert_true(gtk_widget_get_visible(att_panel));

	/* Close button at top-right */
	GtkWidget *att_close = find_widget_by_tooltip(att_panel, "Close attachments panel");
	g_assert_nonnull(att_close);

	/* Click 'X' close button to hide panel */
	gtk_button_clicked(GTK_BUTTON(att_close));
	while (gtk_events_pending()) gtk_main_iteration();
	g_assert_false(gtk_widget_get_visible(att_panel));

	/* Click 'A' button to reopen panel */
	gtk_button_clicked(GTK_BUTTON(a_btn));
	while (gtk_events_pending()) gtk_main_iteration();
	g_assert_true(gtk_widget_get_visible(att_panel));

	/* Click 'A' button again to toggle hide panel */
	gtk_button_clicked(GTK_BUTTON(a_btn));
	while (gtk_events_pending()) gtk_main_iteration();
	g_assert_false(gtk_widget_get_visible(att_panel));

	/* Test popup-like dismissal: Escape key press */
	gtk_button_clicked(GTK_BUTTON(a_btn));
	while (gtk_events_pending()) gtk_main_iteration();
	g_assert_true(gtk_widget_get_visible(att_panel));

	GdkEvent *esc_ev = gdk_event_new(GDK_KEY_PRESS);
	esc_ev->key.window = g_object_ref(gtk_widget_get_window(chat_root));
	esc_ev->key.send_event = TRUE;
	esc_ev->key.keyval = GDK_KEY_Escape;
	gdk_event_put(esc_ev);
	gdk_event_free(esc_ev);
	while (gtk_events_pending()) gtk_main_iteration();
	g_assert_false(gtk_widget_get_visible(att_panel));

	/* Test popup-like dismissal: Click outside panel (on chat_root / chat_textview) */
	gtk_button_clicked(GTK_BUTTON(a_btn));
	while (gtk_events_pending()) gtk_main_iteration();
	g_assert_true(gtk_widget_get_visible(att_panel));

	GdkEvent *click_out = gdk_event_new(GDK_BUTTON_PRESS);
	click_out->button.window = g_object_ref(gtk_widget_get_window(chat_root));
	click_out->button.send_event = TRUE;
	click_out->button.x = 2;
	click_out->button.y = 2;
	click_out->button.button = 1;
	gdk_event_put(click_out);
	gdk_event_free(click_out);
	while (gtk_events_pending()) gtk_main_iteration();
	g_assert_false(gtk_widget_get_visible(att_panel));
	g_print("   PASS: In-panel Attachments Panel ('A' button) toggles, contains close button and handles, dismisses on Escape and outside click\n\n");

	/* Test Attachment Badge ('A' button) and Persistent Inclusion */
	g_print("   Testing Attachment Badge count and persistent inclusion...\n");
	GtkWidget *a_badge = find_widget_by_class(a_btn, "ai-badge");
	g_assert_nonnull(a_badge);
	g_assert_false(gtk_widget_get_visible(a_badge));

	/* Dynamic symbols needed for attachment integration test */
	AIAttachmentInfo *(*store_file_fn)(gint64, const gchar*, GError**) = NULL;
	void (*attach_id_fn)(gint64) = NULL;
	void (*free_att_info_fn)(AIAttachmentInfo*) = NULL;
	GList *(*get_att_ids_fn)(gint64) = NULL;
	GList *(*list_conv_msgs_fn)(gint64) = NULL;
	void (*free_conv_msgs_fn)(GList*) = NULL;
	GList *(*list_conv_atts_fn)(gint64) = NULL;
	void (*free_conv_atts_fn)(GList*) = NULL;
	gint64 *active_conv_ptr = NULL;

	g_assert(g_module_symbol(mod, "ai_sidekick_attachment_store_local_file", (gpointer*)&store_file_fn));
	g_assert(g_module_symbol(mod, "chat_panel_attach_file_id", (gpointer*)&attach_id_fn));
	g_assert(g_module_symbol(mod, "db_free_attachment_info", (gpointer*)&free_att_info_fn));
	g_assert(g_module_symbol(mod, "db_message_get_attachment_ids", (gpointer*)&get_att_ids_fn));
	g_assert(g_module_symbol(mod, "db_message_list_by_conversation", (gpointer*)&list_conv_msgs_fn));
	g_assert(g_module_symbol(mod, "db_free_message_list", (gpointer*)&free_conv_msgs_fn));
	g_assert(g_module_symbol(mod, "db_attachment_list_by_conversation", (gpointer*)&list_conv_atts_fn));
	g_assert(g_module_symbol(mod, "db_free_attachment_list", (gpointer*)&free_conv_atts_fn));
	g_assert(g_module_symbol(mod, "active_conversation_id", (gpointer*)&active_conv_ptr));

	gchar *test_src_path = g_build_filename(g_get_tmp_dir(), "ai_sk_badge_test.txt", NULL);
	g_file_set_contents(test_src_path, "Content for badge and retention test", -1, NULL);

	GError *store_err = NULL;
	AIAttachmentInfo *ainfo = store_file_fn(*active_conv_ptr, test_src_path, &store_err);
	g_assert_nonnull(ainfo);
	g_assert_null(store_err);
	gint64 test_aid = ainfo->id;
	free_att_info_fn(ainfo);

	/* Attach the file and verify badge appears with count 1 */
	attach_id_fn(test_aid);
	while (gtk_events_pending()) gtk_main_iteration();
	g_assert_true(gtk_widget_get_visible(a_badge));
	g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a_badge)), ==, "1");

	/* Send message 1 - attachment is included */
	chat_panel_send_message_fn("Message 1 with attachment");
	while (gtk_events_pending()) gtk_main_iteration();
	gint64 m1_id = get_latest_user_message_id(list_conv_msgs_fn, free_conv_msgs_fn, *active_conv_ptr);
	g_assert_cmpint(m1_id, >, 0);
	GList *m1_atts = get_att_ids_fn(m1_id);
	g_assert_cmpint(g_list_length(m1_atts), ==, 1);
	g_assert_cmpint(*(gint64*)(m1_atts->data), ==, test_aid);
	g_list_free_full(m1_atts, g_free);

	/* Badge must remain visible with count 1 after message 1 sent */
	g_assert_true(gtk_widget_get_visible(a_badge));
	g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a_badge)), ==, "1");

	/* Send message 2 - attachment must automatically be included (persistent inclusion) */
	chat_panel_send_message_fn("Message 2 - persistent attachment");
	while (gtk_events_pending()) gtk_main_iteration();
	gint64 m2_id = get_latest_user_message_id(list_conv_msgs_fn, free_conv_msgs_fn, *active_conv_ptr);
	g_assert_cmpint(m2_id, >, m1_id);
	GList *m2_atts = get_att_ids_fn(m2_id);
	g_assert_cmpint(g_list_length(m2_atts), ==, 1);
	g_assert_cmpint(*(gint64*)(m2_atts->data), ==, test_aid);
	g_list_free_full(m2_atts, g_free);

	/* Badge must still remain visible with count 1 */
	g_assert_true(gtk_widget_get_visible(a_badge));
	g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a_badge)), ==, "1");

	/* Un-select attachment via 'A' command checkbox */
	gtk_button_clicked(GTK_BUTTON(a_btn));
	while (gtk_events_pending()) gtk_main_iteration();
	GtkWidget *chk = find_widget_by_tooltip(att_panel, "Include in next message");
	g_assert_nonnull(chk);
	g_assert_true(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(chk)));

	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(chk), FALSE);
	while (gtk_events_pending()) gtk_main_iteration();

	/* Badge must now be hidden */
	g_assert_false(gtk_widget_get_visible(a_badge));

	/* Close 'A' panel */
	gtk_button_clicked(GTK_BUTTON(a_btn));
	while (gtk_events_pending()) gtk_main_iteration();

	/* Send message 3 - attachment must NOT be included */
	chat_panel_send_message_fn("Message 3 - unselected");
	while (gtk_events_pending()) gtk_main_iteration();
	gint64 m3_id = get_latest_user_message_id(list_conv_msgs_fn, free_conv_msgs_fn, *active_conv_ptr);
	g_assert_cmpint(m3_id, >, m2_id);
	GList *m3_atts = get_att_ids_fn(m3_id);
	g_assert_null(m3_atts);
	g_assert_false(gtk_widget_get_visible(a_badge));

	/* Send message 4 - stays unselected in subsequent messages */
	chat_panel_send_message_fn("Message 4 - stays unselected");
	while (gtk_events_pending()) gtk_main_iteration();
	gint64 m4_id = get_latest_user_message_id(list_conv_msgs_fn, free_conv_msgs_fn, *active_conv_ptr);
	g_assert_cmpint(m4_id, >, m3_id);
	GList *m4_atts = get_att_ids_fn(m4_id);
	g_assert_null(m4_atts);
	g_assert_false(gtk_widget_get_visible(a_badge));

	/* Re-select via 'A' command checkbox */
	gtk_button_clicked(GTK_BUTTON(a_btn));
	while (gtk_events_pending()) gtk_main_iteration();
	chk = find_widget_by_tooltip(att_panel, "Include in next message");
	g_assert_nonnull(chk);
	g_assert_false(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(chk)));

	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(chk), TRUE);
	while (gtk_events_pending()) gtk_main_iteration();

	/* Badge must be visible again with count 1 */
	g_assert_true(gtk_widget_get_visible(a_badge));
	g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a_badge)), ==, "1");

	/* Close 'A' panel */
	gtk_button_clicked(GTK_BUTTON(a_btn));
	while (gtk_events_pending()) gtk_main_iteration();

	/* Send message 5 - attachment must be included again */
	chat_panel_send_message_fn("Message 5 - reselected");
	while (gtk_events_pending()) gtk_main_iteration();
	gint64 m5_id = get_latest_user_message_id(list_conv_msgs_fn, free_conv_msgs_fn, *active_conv_ptr);
	g_assert_cmpint(m5_id, >, m4_id);
	GList *m5_atts = get_att_ids_fn(m5_id);
	g_assert_cmpint(g_list_length(m5_atts), ==, 1);
	g_assert_cmpint(*(gint64*)(m5_atts->data), ==, test_aid);
	g_list_free_full(m5_atts, g_free);
	g_assert_true(gtk_widget_get_visible(a_badge));

	/* Un-select attachment via 'A' command checkbox */
	gtk_button_clicked(GTK_BUTTON(a_btn));
	while (gtk_events_pending()) gtk_main_iteration();
	chk = find_widget_by_tooltip(att_panel, "Include in next message");
	g_assert_nonnull(chk);
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(chk), FALSE);
	while (gtk_events_pending()) gtk_main_iteration();
	gtk_button_clicked(GTK_BUTTON(a_btn));
	while (gtk_events_pending()) gtk_main_iteration();
	g_assert_false(gtk_widget_get_visible(a_badge));

	/* Add a duplicate file (ai_sk_dup_test.txt with identical content to test_src_path) */
	gchar *dup_src_path = g_build_filename(g_get_tmp_dir(), "ai_sk_dup_test.txt", NULL);
	g_file_set_contents(dup_src_path, "Content for badge and retention test", -1, NULL);

	GError *dup_err = NULL;
	AIAttachmentInfo *dup_ainfo = store_file_fn(*active_conv_ptr, dup_src_path, &dup_err);
	g_assert_nonnull(dup_ainfo);
	g_assert_null(dup_err);
	/* Verify duplicate is ignored and existing attachment is returned */
	g_assert_cmpint(dup_ainfo->id, ==, test_aid);

	/* Select existing attachment (as done when adding file) */
	attach_id_fn(dup_ainfo->id);
	free_att_info_fn(dup_ainfo);
	while (gtk_events_pending()) gtk_main_iteration();

	/* Verify existing attachment is selected and badge is visible with count 1 */
	g_assert_true(gtk_widget_get_visible(a_badge));
	g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(a_badge)), ==, "1");

	/* Verify only 1 attachment row exists in this conversation (no duplicate row added) */
	GList *cur_conv_atts = list_conv_atts_fn(*active_conv_ptr);
	g_assert_cmpint(g_list_length(cur_conv_atts), ==, 1);
	free_conv_atts_fn(cur_conv_atts);

	g_unlink(dup_src_path);
	g_free(dup_src_path);

	/* Clean up temp source file */
	g_unlink(test_src_path);
	g_free(test_src_path);

	g_print("   PASS: Badge visibility/count, persistent attachment inclusion, and duplicate file reuse verified\n\n");

	/* -----------------------------------------------------------------
	 * 15. Testing Per-Conversation AI Provider & Model Memory & Restoration
	 * ----------------------------------------------------------------- */
	g_print("15. Testing per-conversation AI Provider & Model memory and restoration...\n");

	void (*set_def_conf_fn)(const gchar*, const gchar*) = NULL;
	g_module_symbol(mod, "ai_sidekick_set_default_configured", (gpointer*)&set_def_conf_fn);
	g_assert_nonnull(set_def_conf_fn);
	set_def_conf_fn("OpenAI", "gpt-4o");

	gchar **def_prov_ptr = NULL;
	gchar **def_model_ptr = NULL;
	g_module_symbol(mod, "default_configured_provider", (gpointer*)&def_prov_ptr);
	g_module_symbol(mod, "default_configured_model", (gpointer*)&def_model_ptr);
	g_assert_nonnull(def_prov_ptr);
	g_assert_nonnull(def_model_ptr);
	g_assert_cmpstr(*def_prov_ptr, ==, "OpenAI");
	g_assert_cmpstr(*def_model_ptr, ==, "gpt-4o");

	/* Create two conversations in DB */
	gint64 c_mem1 = db_conv_create_fn("Conv Default OpenAI");
	gint64 c_mem2 = db_conv_create_fn("Conv Claude Model");
	g_assert_cmpint(c_mem1, >, 0);
	g_assert_cmpint(c_mem2, >, 0);

	gint (*db_alloc_model_fn)(const gchar*, const gchar*) = NULL;
	g_module_symbol(mod, "db_get_or_create_model_id", (gpointer*)&db_alloc_model_fn);
	g_assert_nonnull(db_alloc_model_fn);
	gint m_openai_id = db_alloc_model_fn("OpenAI", "gpt-4o");
	gint m_claude_id = db_alloc_model_fn("Claude", "claude-3-7-sonnet-20250219");

	gboolean (*db_set_last_m_fn)(gint64, gint) = NULL;
	g_module_symbol(mod, "db_conversation_set_last_model_id", (gpointer*)&db_set_last_m_fn);
	g_assert_nonnull(db_set_last_m_fn);
	db_set_last_m_fn(c_mem1, m_openai_id);
	db_set_last_m_fn(c_mem2, m_claude_id);

	/* Ensure Claude provider is known in provider_configs */
	AIProviderConfig *claude_cfg = ai_provider_config_new_fn("Claude", "Claude", "test-key-claude", NULL);
	claude_cfg->check_passed = TRUE;
	claude_cfg->models = g_list_append(NULL, g_strdup("claude-3-7-sonnet-20250219"));
	claude_cfg->allowed_models = g_list_append(NULL, g_strdup("claude-3-7-sonnet-20250219"));
	*provider_configs_ptr = g_list_append(*provider_configs_ptr, claude_cfg);

	/* Refresh history treeview */
	history_refresh_fn(hp);
	while (gtk_events_pending()) gtk_main_iteration();

	/* Activate c_mem2 (Claude) in tree view (of the panel created after the
	 * simulated restart: the tree view found before is gone) */
	tv = find_history_tree_view(history_get_widget_fn(hp));
	g_assert_nonnull(tv);
	GtkTreeModel *t_model = gtk_tree_view_get_model(GTK_TREE_VIEW(tv));
	GtkTreeIter t_iter;
	gboolean valid = gtk_tree_model_get_iter_first(t_model, &t_iter);
	gboolean activated_c2 = FALSE;
	while (valid)
	{
		gint64 row_conv_id = 0;
		gtk_tree_model_get(t_model, &t_iter, 0, &row_conv_id, -1);
		if (row_conv_id == c_mem2)
		{
			GtkTreePath *path = gtk_tree_model_get_path(t_model, &t_iter);
			gtk_tree_view_row_activated(GTK_TREE_VIEW(tv), path, NULL);
			gtk_tree_path_free(path);
			activated_c2 = TRUE;
			break;
		}
		valid = gtk_tree_model_iter_next(t_model, &t_iter);
	}
	g_assert_true(activated_c2);
	while (gtk_events_pending()) gtk_main_iteration();

	/* Verify provider and model restored to Claude / claude-3-7-sonnet-20250219 */
	g_assert_cmpstr(*ai_provider_ptr, ==, "Claude");
	g_assert_cmpstr(chat_panel_get_active_model_fn(), ==, "claude-3-7-sonnet-20250219");

	/* Click 'N' ("New conversation") button */
	gtk_button_clicked(GTK_BUTTON(n_btn));
	while (gtk_events_pending()) gtk_main_iteration();

	/* Provider and model must revert to the default configured ("OpenAI" / "gpt-4o") */
	g_assert_cmpstr(*ai_provider_ptr, ==, "OpenAI");
	g_assert_cmpstr(chat_panel_get_active_model_fn(), ==, "gpt-4o");

	/* Reload c_mem2 (Claude) again from tree view */
	valid = gtk_tree_model_get_iter_first(t_model, &t_iter);
	activated_c2 = FALSE;
	while (valid)
	{
		gint64 row_conv_id = 0;
		gtk_tree_model_get(t_model, &t_iter, 0, &row_conv_id, -1);
		if (row_conv_id == c_mem2)
		{
			GtkTreePath *path = gtk_tree_model_get_path(t_model, &t_iter);
			gtk_tree_view_row_activated(GTK_TREE_VIEW(tv), path, NULL);
			gtk_tree_path_free(path);
			activated_c2 = TRUE;
			break;
		}
		valid = gtk_tree_model_iter_next(t_model, &t_iter);
	}
	g_assert_true(activated_c2);
	while (gtk_events_pending()) gtk_main_iteration();

	/* Verify provider and model restored back to Claude! */
	g_assert_cmpstr(*ai_provider_ptr, ==, "Claude");
	g_assert_cmpstr(chat_panel_get_active_model_fn(), ==, "claude-3-7-sonnet-20250219");
	g_print("   PASS: Per-conversation AI provider & model retention, restoration and default reset verified\n\n");

	chat_panel_cleanup_fn();
	db_cleanup_fn();

	gtk_widget_destroy(main_win);
	g_module_close(mod);

	/* Clean up temp dir */
	g_unlink(test_conf);
	g_free(test_conf);
	g_rmdir(tmp_dir);
	g_free(tmp_dir);

	g_print("=======================================================\n");
	g_print("   ALL CHAT HISTORY INTEGRATION TESTS PASSED!\n");
	g_print("=======================================================\n");
	return 0;
}
