/*
 *      test_db_sessions.c
 *
 *      Unit test for AI-Sidekick SQLite storage backend:
 *      - Model mapping (provider+model -> id)
 *      - Sessions CRUD
 *      - Messages association (with session_id and ai_model_id)
 *      - Foreign key cascade deletion
 */

#include <glib.h>
#include <stdio.h>
#include <string.h>
#include <sqlite3.h>

#include "../../src/ai_sidekick_db.h"

/* Minimal mock configuration variables expected by ai_sidekick_db.c */
gchar *ai_provider = NULL;
gchar *selected_model = NULL;
gchar *config_file = NULL;
gpointer geany_data = NULL;

int main(void)
{
	g_print("======================================================================\n");
	g_print("       AI-Sidekick SQLite DB & Session Unit Test\n");
	g_print("======================================================================\n\n");

	/* 1. Initialize DB with in-memory database for clean test isolation */
	g_print("1. Initializing in-memory SQLite database...\n");
	gboolean init_ok = db_init_with_path(":memory:");
	g_assert_true(init_ok);
	g_assert_nonnull(db_get_handle());
	g_print("   PASS: Database initialized successfully\n\n");

	/* 2. Test Model Mapping Allocation */
	g_print("2. Testing AI-provider + model_name -> AI_model_id mapping...\n");
	
	/* First allocation for OpenAI / gpt-4o */
	gint id1 = db_get_or_create_model_id("OpenAI", "gpt-4o");
	g_print("   Allocated id for OpenAI/gpt-4o: %d\n", id1);
	g_assert_cmpint(id1, >, 0);

	/* Second allocation for Claude / claude-3-7-sonnet */
	gint id2 = db_get_or_create_model_id("Claude", "claude-3-7-sonnet-20250219");
	g_print("   Allocated id for Claude/claude-3-7-sonnet: %d\n", id2);
	g_assert_cmpint(id2, >, 0);
	g_assert_cmpint(id1, !=, id2);

	/* Third allocation for Google Gemini / gemini-2.0-flash */
	gint id3 = db_get_or_create_model_id("Google Gemini", "gemini-2.0-flash");
	g_print("   Allocated id for Google Gemini/gemini-2.0-flash: %d\n", id3);
	g_assert_cmpint(id3, >, 0);
	g_assert_cmpint(id3, !=, id1);
	g_assert_cmpint(id3, !=, id2);

	/* Re-requesting existing combination OpenAI / gpt-4o should return identical id1 */
	gint id1_repeat = db_get_or_create_model_id("OpenAI", "gpt-4o");
	g_print("   Re-queried id for OpenAI/gpt-4o: %d (expected %d)\n", id1_repeat, id1);
	g_assert_cmpint(id1_repeat, ==, id1);

	/* Verify db_get_model_id returns same id */
	gint id1_lookup = db_get_model_id("OpenAI", "gpt-4o");
	g_assert_cmpint(id1_lookup, ==, id1);

	/* Verify db_get_model_by_id */
	AIModelInfo *minfo = db_get_model_by_id(id1);
	g_assert_nonnull(minfo);
	g_assert_cmpstr(minfo->provider, ==, "OpenAI");
	g_assert_cmpstr(minfo->model_name, ==, "gpt-4o");
	db_free_model_info(minfo);

	/* Test update_active_model_id */
	update_active_model_id("Claude", "claude-3-7-sonnet-20250219");
	g_print("   active_model_id after switching to Claude: %d (expected %d)\n", active_model_id, id2);
	g_assert_cmpint(active_model_id, ==, id2);

	update_active_model_id("OpenAI", "gpt-4o");
	g_print("   active_model_id after switching to OpenAI: %d (expected %d)\n", active_model_id, id1);
	g_assert_cmpint(active_model_id, ==, id1);
	g_print("   PASS: Model mapping and active_model_id tracking verified\n\n");

	/* 3. Test Sessions Creation, Listing, and Updates */
	g_print("3. Testing Sessions CRUD...\n");
	gint64 sess1 = db_session_create("Project Refactoring");
	g_print("   Created session 1: id=%" G_GINT64_FORMAT "\n", sess1);
	g_assert_cmpint(sess1, >, 0);

	gint64 sess2 = db_session_create("Bug Triage");
	g_print("   Created session 2: id=%" G_GINT64_FORMAT "\n", sess2);
	g_assert_cmpint(sess2, >, 0);
	g_assert_cmpint(sess1, !=, sess2);

	GList *sess_list = db_session_list();
	g_assert_nonnull(sess_list);
	guint num_sessions = g_list_length(sess_list);
	g_print("   Total sessions found: %u\n", num_sessions);
	g_assert_cmpuint(num_sessions, >=, 2);
	db_free_session_list(sess_list);

	/* Test update title */
	gboolean title_ok = db_session_update_title(sess1, "Project Refactoring (Phase 2)");
	g_assert_true(title_ok);
	AISessionInfo *sinfo = db_session_get(sess1);
	g_assert_nonnull(sinfo);
	g_assert_cmpstr(sinfo->title, ==, "Project Refactoring (Phase 2)");
	db_free_session_info(sinfo);
	g_print("   PASS: Sessions management verified\n\n");

	/* 4. Test Messages and Association with Sessions & Models */
	g_print("4. Testing Messages Storage & Associations...\n");
	db_set_active_session_id(sess1);
	update_active_model_id("OpenAI", "gpt-4o");

	/* Add User Message: associated with active_model_id (id1) since prompt is sent to that model */
	gint64 msg1 = db_message_add(sess1, "user", "How do I optimize this SQLite query?", active_model_id);
	g_assert_cmpint(msg1, >, 0);

	/* Add AI Assistant Message: associated with active_model_id (id1) */
	gint64 msg2 = db_message_add(sess1, "assistant", "You should add an index on the foreign key column.", active_model_id);
	g_assert_cmpint(msg2, >, 0);

	/* Switch model to Claude (id2) */
	update_active_model_id("Claude", "claude-3-7-sonnet-20250219");

	/* Add another User Message: associated with newly active Claude (id2) */
	gint64 msg3 = db_message_add(sess1, "user", "Now switch to Claude for a second opinion.", active_model_id);
	g_assert_cmpint(msg3, >, 0);

	/* Add AI message from Claude (id2) */
	gint64 msg4 = db_message_add(sess1, "assistant", "I agree, and consider using PRAGMA optimize.", active_model_id);
	g_assert_cmpint(msg4, >, 0);

	/* Retrieve messages for session 1 */
	GList *msgs = db_message_list_by_session(sess1);
	g_assert_cmpuint(g_list_length(msgs), ==, 4);

	AIMessageInfo *m1 = (AIMessageInfo *)g_list_nth_data(msgs, 0);
	AIMessageInfo *m2 = (AIMessageInfo *)g_list_nth_data(msgs, 1);
	AIMessageInfo *m3 = (AIMessageInfo *)g_list_nth_data(msgs, 2);
	AIMessageInfo *m4 = (AIMessageInfo *)g_list_nth_data(msgs, 3);

	/* Check user message 1 (associated with OpenAI id1) */
	g_assert_cmpstr(m1->role, ==, "user");
	g_assert_cmpstr(m1->content, ==, "How do I optimize this SQLite query?");
	g_assert_cmpint(m1->ai_model_id, ==, id1);

	/* Check AI message 2 (associated with OpenAI id1) */
	g_assert_cmpstr(m2->role, ==, "assistant");
	g_assert_cmpint(m2->ai_model_id, ==, id1);

	/* Check user message 3 (associated with Claude id2) */
	g_assert_cmpstr(m3->role, ==, "user");
	g_assert_cmpint(m3->ai_model_id, ==, id2);

	/* Check AI message 4 (associated with Claude id2) */
	g_assert_cmpstr(m4->role, ==, "assistant");
	g_assert_cmpint(m4->ai_model_id, ==, id2);

	g_print("   PASS: Messages (user & assistant) correctly associated with session %" G_GINT64_FORMAT " and target model IDs (%d and %d)\n\n",
	        sess1, id1, id2);
	db_free_message_list(msgs);

	/* 5. Test Cascade Deletion */
	g_print("5. Testing Foreign Key Cascade Deletion...\n");
	gboolean del_ok = db_session_delete(sess1);
	g_assert_true(del_ok);

	/* Verify session is gone */
	AISessionInfo *deleted_s = db_session_get(sess1);
	g_assert_null(deleted_s);

	/* Verify child messages were cascade deleted */
	GList *orphans = db_message_list_by_session(sess1);
	g_assert_cmpuint(g_list_length(orphans), ==, 0);
	db_free_message_list(orphans);
	g_print("   PASS: Session and its messages deleted via CASCADE\n\n");

	/* 6. Cleanup */
	db_cleanup();
	g_assert_null(db_get_handle());
	g_assert_cmpint(active_model_id, ==, 0);
	g_assert_cmpint(active_session_id, ==, 0);

	g_print("======================================================================\n");
	g_print("   ALL SQLITE DB & SESSION TESTS PASSED PERFECTLY!\n");
	g_print("======================================================================\n");
	return 0;
}
