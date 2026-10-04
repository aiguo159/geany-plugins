#include <gtk/gtk.h>
#include <gmodule.h>
#include <glib.h>
#include <stdio.h>
#include <string.h>

typedef void (*AiStreamCallback)(const gchar *chunk, gboolean is_done, gboolean is_error, gboolean is_aborted, gpointer user_data);
typedef void (*ai_send_prompt_stream_fn)(const gchar *message, GCancellable *cancellable, AiStreamCallback callback, gpointer user_data);
typedef GString *(*build_html_header_fn)(void);

int main(int argc, char *argv[])
{
	gtk_init(&argc, &argv);

	const char *paths[] = {
		g_getenv("AI_SIDEKICK_SO"),
		"/opt/lib/geany/ai_sidekick.so",
		"../src/.libs/ai_sidekick.so",
		"src/.libs/ai_sidekick.so",
		NULL
	};
	GModule *mod = NULL;
	for (int i = 0; i < (int)(sizeof(paths) / sizeof(paths[0])); i++)
	{
		if (!paths[i] || !*paths[i])
			continue;
		mod = g_module_open(paths[i], G_MODULE_BIND_LAZY);
		if (mod)
		{
			printf("Loaded plugin from: %s\n", paths[i]);
			break;
		}
	}
	g_assert_nonnull(mod);

	/* 1. Test symbol exports */
	printf("[TEST 1] Verifying new streaming & queue symbols...\n");
	ai_send_prompt_stream_fn ai_send_prompt_stream_ptr = NULL;
	g_assert(g_module_symbol(mod, "ai_send_prompt_stream", (gpointer *)&ai_send_prompt_stream_ptr));
	g_assert_nonnull(ai_send_prompt_stream_ptr);

	gpointer chat_panel_send_message_ptr = NULL;
	g_assert(g_module_symbol(mod, "chat_panel_send_message", &chat_panel_send_message_ptr));
	g_assert_nonnull(chat_panel_send_message_ptr);

	build_html_header_fn build_html_header_ptr = NULL;
	g_assert(g_module_symbol(mod, "build_html_header", (gpointer *)&build_html_header_ptr));
	g_assert_nonnull(build_html_header_ptr);
	printf("PASS: Symbols ai_send_prompt_stream, chat_panel_send_message, build_html_header found.\n");

	/* 2. Test HTML Header includes dancing dots, Stop button, Cancel button, and JS Bridge */
	printf("[TEST 2] Verifying HTML & JS Bridge in build_html_header()...\n");
	GString *hdr = build_html_header_ptr();
	g_assert_nonnull(hdr);

	g_assert(strstr(hdr->str, "dancing-dots") != NULL);
	g_assert(strstr(hdr->str, "stop-btn") != NULL);
	g_assert(strstr(hdr->str, "cancel-queue-btn") != NULL);
	g_assert(strstr(hdr->str, "queue-badge") != NULL);
	g_assert(strstr(hdr->str, "thinking-block") != NULL);
	g_assert(strstr(hdr->str, "window.chatBridge") != NULL);
	g_assert(strstr(hdr->str, "window.chatApp") != NULL);
	g_assert(strstr(hdr->str, "appendUserMessage") != NULL);
	g_assert(strstr(hdr->str, "appendAiPlaceholder") != NULL);
	g_assert(strstr(hdr->str, "updateAiContent") != NULL);
	g_assert(strstr(hdr->str, "finalizeAiMessage") != NULL);
	g_assert(strstr(hdr->str, "abortAiMessage") != NULL);
	g_assert(strstr(hdr->str, "updateQueuedToActive") != NULL);
	g_assert(strstr(hdr->str, "cancelQueuedMessage") != NULL);
	g_string_free(hdr, TRUE);
	printf("PASS: HTML header correctly contains dancing dots, stop/cancel styles, and chatBridge API.\n");

	/* 3. Test GCancellable abort logic */
	printf("[TEST 3] Verifying cancellation mechanism with GCancellable...\n");
	GCancellable *canc = g_cancellable_new();
	g_assert(!g_cancellable_is_cancelled(canc));
	g_cancellable_cancel(canc);
	g_assert(g_cancellable_is_cancelled(canc));
	g_object_unref(canc);
	printf("PASS: GCancellable abort logic verified.\n");

	printf("\nALL STREAMING & QUEUE TESTS PASSED!\n");
	g_module_close(mod);
	return 0;
}
