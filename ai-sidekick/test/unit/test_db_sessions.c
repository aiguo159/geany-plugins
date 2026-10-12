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
gboolean reload_last_conversation = TRUE;
gpointer geany_data = NULL;
guint history_title_max_len = 36;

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

	/* Test provider-model combination custom names (aliases) */
	g_print("   Testing provider-model combination custom names (aliases)...\n");
	/* Initially no combo name is set, so display name should be model_name */
	gchar *disp_default = db_get_model_display_name(id1);
	g_assert_cmpstr(disp_default, ==, "gpt-4o");
	g_free(disp_default);

	/* Set custom combo name */
	gboolean set_ok = db_set_model_combo_name("OpenAI", "gpt-4o", "My Coding Bot");
	g_assert_true(set_ok);

	gchar *cname = db_get_model_combo_name("OpenAI", "gpt-4o");
	g_assert_cmpstr(cname, ==, "My Coding Bot");
	g_free(cname);

	/* Now display name should return combo_name */
	gchar *disp_custom = db_get_model_display_name(id1);
	g_assert_cmpstr(disp_custom, ==, "My Coding Bot");
	g_free(disp_custom);

	/* Provider and model helper */
	gchar *disp_by_pm = db_get_model_display_name_by_provider_and_model("OpenAI", "gpt-4o");
	g_assert_cmpstr(disp_by_pm, ==, "My Coding Bot");
	g_free(disp_by_pm);

	/* Verify db_get_model_by_id populates combo_name */
	AIModelInfo *minfo_custom = db_get_model_by_id(id1);
	g_assert_nonnull(minfo_custom);
	g_assert_cmpstr(minfo_custom->combo_name, ==, "My Coding Bot");
	db_free_model_info(minfo_custom);

	/* Other model without combo name should return its model_name */
	gchar *disp_id2 = db_get_model_display_name(id2);
	g_assert_cmpstr(disp_id2, ==, "claude-3-7-sonnet-20250219");
	g_free(disp_id2);

	/* Provider rename: rename "OpenAI" to "OpenAI-Renamed" */
	gboolean ren_ok = db_model_rename_provider("OpenAI", "OpenAI-Renamed");
	g_assert_true(ren_ok);
	gchar *cname_renamed = db_get_model_combo_name("OpenAI-Renamed", "gpt-4o");
	g_assert_cmpstr(cname_renamed, ==, "My Coding Bot");
	g_free(cname_renamed);
	/* Revert rename for remaining tests */
	db_model_rename_provider("OpenAI-Renamed", "OpenAI");

	/* Clearing combo name reverts display name back to model_name */
	db_set_model_combo_name("OpenAI", "gpt-4o", NULL);
	gchar *disp_reverted = db_get_model_display_name(id1);
	g_assert_cmpstr(disp_reverted, ==, "gpt-4o");
	g_free(disp_reverted);

	g_print("   PASS: Model mapping, combo names, and active_model_id tracking verified\n\n");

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
	g_assert_cmpint(m1->role, ==, AI_ROLE_USER);
	g_assert_cmpstr(ai_role_to_string(m1->role), ==, "user");
	g_assert_cmpstr(m1->content, ==, "How do I optimize this SQLite query?");
	g_assert_cmpint(m1->ai_model_id, ==, id1);

	/* Check AI message 2 (associated with OpenAI id1) */
	g_assert_cmpint(m2->role, ==, AI_ROLE_ASSISTANT);
	g_assert_cmpstr(ai_role_to_string(m2->role), ==, "assistant");
	g_assert_cmpint(m2->ai_model_id, ==, id1);

	/* Check user message 3 (associated with Claude id2) */
	g_assert_cmpint(m3->role, ==, AI_ROLE_USER);
	g_assert_cmpint(m3->ai_model_id, ==, id2);

	/* Check AI message 4 (associated with Claude id2) */
	g_assert_cmpint(m4->role, ==, AI_ROLE_ASSISTANT);
	g_assert_cmpint(m4->ai_model_id, ==, id2);

	g_print("   PASS: Messages (user & assistant) correctly associated with session %" G_GINT64_FORMAT " and target model IDs (%d and %d)\n\n",
	        sess1, id1, id2);
	db_free_message_list(msgs);

	/* 5. Test Approach A: Odd/Even Message IDs, Statuses, and Cancellation with Holes */
	g_print("5. Testing Approach A: Odd/Even Message IDs & Status Lifecycle...\n");
	gint64 conv_a = db_conversation_create("Approach A Test Conversation");
	g_assert_cmpint(conv_a, >, 0);

	/* Turn 1: User Request 1 (odd id = 1) */
	gint64 req1_id = db_message_add_user_request(conv_a, "Request 1 (Dispatched immediately)", id1, AI_MESSAGE_STATUS_SENT);
	g_assert_cmpint(req1_id % 2, ==, 1); /* must be odd */
	g_print("   Turn 1 User Request ID: %" G_GINT64_FORMAT " (Status: SENT)\n", req1_id);

	/* Turn 2 (Queued while Turn 1 is active): User Request 2 (odd id = req1_id + 2) */
	gint64 req2_id = db_message_add_user_request(conv_a, "Request 2 (Queued)", id1, AI_MESSAGE_STATUS_QUEUED);
	g_assert_cmpint(req2_id % 2, ==, 1); /* must be odd */
	g_assert_cmpint(req2_id, ==, req1_id + 2);
	g_print("   Turn 2 User Request ID: %" G_GINT64_FORMAT " (Status: QUEUED)\n", req2_id);

	/* Turn 3 (Queued while Turn 1 is active): User Request 3 (odd id = req2_id + 2) */
	gint64 req3_id = db_message_add_user_request(conv_a, "Request 3 (Queued)", id1, AI_MESSAGE_STATUS_QUEUED);
	g_assert_cmpint(req3_id % 2, ==, 1); /* must be odd */
	g_assert_cmpint(req3_id, ==, req2_id + 2);
	g_print("   Turn 3 User Request ID: %" G_GINT64_FORMAT " (Status: QUEUED)\n", req3_id);

	/* Turn 1 receives first token (status -> RECEIVING), then completes (status -> COMPLETED) */
	gboolean st_rec = db_message_update_status(req1_id, AI_MESSAGE_STATUS_RECEIVING);
	g_assert_true(st_rec);
	gboolean st_comp = db_message_update_status(req1_id, AI_MESSAGE_STATUS_COMPLETED);
	g_assert_true(st_comp);

	/* Turn 1 Response arrives (even id = req1_id + 1) */
	gint64 resp1_id = db_message_add_response(req1_id, conv_a, AI_ROLE_ASSISTANT, "Response 1", id1,
	                                          AI_MESSAGE_STATUS_COMPLETED, 1000, 2000);
	g_assert_cmpint(resp1_id, ==, req1_id + 1);
	g_assert_cmpint(resp1_id % 2, ==, 0); /* must be even */
	g_print("   Turn 1 Response ID: %" G_GINT64_FORMAT " (even, paired to %" G_GINT64_FORMAT ")\n", resp1_id, req1_id);

	/* Turn 2 is CANCELLED while in queue: original message stays in DB with status = CANCELLED (5) */
	gboolean st_canc = db_message_update_status(req2_id, AI_MESSAGE_STATUS_CANCELLED);
	g_assert_true(st_canc);
	g_print("   Turn 2 Cancelled: Message ID %" G_GINT64_FORMAT " updated to status CANCELLED (5)\n", req2_id);
	/* Note: no response for req2_id is created; leaves a hole at req2_id + 1 */

	/* Turn 3 is dispatched (status -> SENT), receives tokens (status -> RECEIVING), completes */
	db_message_update_status(req3_id, AI_MESSAGE_STATUS_SENT);
	db_message_update_status(req3_id, AI_MESSAGE_STATUS_RECEIVING);
	db_message_update_status(req3_id, AI_MESSAGE_STATUS_COMPLETED);
	gint64 resp3_id = db_message_add_response(req3_id, conv_a, AI_ROLE_ASSISTANT, "Response 3", id1,
	                                          AI_MESSAGE_STATUS_COMPLETED, 3000, 4000);
	g_assert_cmpint(resp3_id, ==, req3_id + 1);
	g_assert_cmpint(resp3_id % 2, ==, 0); /* must be even */
	g_print("   Turn 3 Response ID: %" G_GINT64_FORMAT " (even, paired to %" G_GINT64_FORMAT ")\n", resp3_id, req3_id);

	/* Query messages for conv_a in ORDER BY id ASC:
	   Sequence must be:
	   - [0]: req1_id (odd)
	   - [1]: resp1_id (even, req1_id + 1)
	   - [2]: req2_id (odd, CANCELLED, with hole at req2_id + 1)
	   - [3]: req3_id (odd)
	   - [4]: resp3_id (even, req3_id + 1)
	*/
	GList *conv_a_msgs = db_message_list_by_conversation(conv_a);
	g_assert_cmpuint(g_list_length(conv_a_msgs), ==, 5);

	AIMessageInfo *ca_0 = (AIMessageInfo *)g_list_nth_data(conv_a_msgs, 0);
	AIMessageInfo *ca_1 = (AIMessageInfo *)g_list_nth_data(conv_a_msgs, 1);
	AIMessageInfo *ca_2 = (AIMessageInfo *)g_list_nth_data(conv_a_msgs, 2);
	AIMessageInfo *ca_3 = (AIMessageInfo *)g_list_nth_data(conv_a_msgs, 3);
	AIMessageInfo *ca_4 = (AIMessageInfo *)g_list_nth_data(conv_a_msgs, 4);

	g_assert_cmpint(ca_0->id, ==, req1_id);
	g_assert_cmpint(ca_0->status, ==, AI_MESSAGE_STATUS_COMPLETED);
	g_assert_cmpint(ca_0->role, ==, AI_ROLE_USER);

	g_assert_cmpint(ca_1->id, ==, resp1_id);
	g_assert_cmpint(ca_1->role, ==, AI_ROLE_ASSISTANT);

	g_assert_cmpint(ca_2->id, ==, req2_id);
	g_assert_cmpint(ca_2->status, ==, AI_MESSAGE_STATUS_CANCELLED);
	g_assert_cmpint(ca_2->role, ==, AI_ROLE_USER);

	g_assert_cmpint(ca_3->id, ==, req3_id);
	g_assert_cmpint(ca_3->status, ==, AI_MESSAGE_STATUS_COMPLETED);
	g_assert_cmpint(ca_3->role, ==, AI_ROLE_USER);

	g_assert_cmpint(ca_4->id, ==, resp3_id);
	g_assert_cmpint(ca_4->role, ==, AI_ROLE_ASSISTANT);

	/* Verify 1st_timestamp and 2nd_timestamp in ca_4 */
	g_assert_cmpint(ca_4->first_timestamp, ==, 3000);
	g_assert_cmpint(ca_4->second_timestamp, ==, 4000);

	/* Test db_message_mark_sent */
	gboolean mark_ok = db_message_mark_sent(req2_id, 99999);
	g_assert_true(mark_ok);

	g_print("   PASS: Approach A odd/even IDs, status lifecycle, and hole-tolerant conversation sequence verified!\n\n");
	db_free_message_list(conv_a_msgs);
	db_conversation_delete(conv_a);

	/* 6. Test Timestamp Formatting (First/Second timestamp, duration, and locale date) */
	g_print("6. Testing Timestamp Formatting Helper...\n");
	GDateTime *now_dt = g_date_time_new_now_local();
	gint64 now_sec = g_date_time_to_unix(now_dt);
	g_date_time_unref(now_dt);

	gint64 t_today_ms = now_sec * 1000;
	/* AI response with +15s duration */
	gchar *ts_ai_15s = ai_sidekick_format_message_timestamp(AI_ROLE_ASSISTANT, t_today_ms, t_today_ms + 15000);
	g_assert_nonnull(ts_ai_15s);
	g_assert_nonnull(strstr(ts_ai_15s, "+15s"));
	g_print("   AI +15s formatted: '%s'\n", ts_ai_15s);
	g_free(ts_ai_15s);

	/* AI response with +3m10s duration */
	gchar *ts_ai_3m = ai_sidekick_format_message_timestamp(AI_ROLE_ASSISTANT, t_today_ms, t_today_ms + (3 * 60 + 10) * 1000);
	g_assert_nonnull(ts_ai_3m);
	g_assert_nonnull(strstr(ts_ai_3m, "+3m10s"));
	g_print("   AI +3m10s formatted: '%s'\n", ts_ai_3m);
	g_free(ts_ai_3m);

	/* AI response with +1h2m3s duration */
	gchar *ts_ai_1h = ai_sidekick_format_message_timestamp(AI_ROLE_ASSISTANT, t_today_ms, t_today_ms + (3600 + 2 * 60 + 3) * 1000);
	g_assert_nonnull(ts_ai_1h);
	g_assert_nonnull(strstr(ts_ai_1h, "+1h2m3s"));
	g_print("   AI +1h2m3s formatted: '%s'\n", ts_ai_1h);
	g_free(ts_ai_1h);

	/* AI response with 0 duration (same HTTP response) - should have no duration suffix */
	gchar *ts_ai_0s = ai_sidekick_format_message_timestamp(AI_ROLE_ASSISTANT, t_today_ms, t_today_ms);
	g_assert_nonnull(ts_ai_0s);
	g_assert_null(strstr(ts_ai_0s, "+"));
	g_print("   AI 0s formatted (no suffix): '%s'\n", ts_ai_0s);
	g_free(ts_ai_0s);

	/* Queued user message with > 1 minute delay (e.g. 120s) */
	gchar *ts_user_queued = ai_sidekick_format_message_timestamp(AI_ROLE_USER, t_today_ms, t_today_ms + 120000);
	g_assert_nonnull(ts_user_queued);
	g_assert_nonnull(strstr(ts_user_queued, " / "));
	g_print("   Queued user message formatted: '%s'\n", ts_user_queued);
	g_free(ts_user_queued);

	/* Queued user message with 44s delay: always shows sent timestamp */
	GDateTime *dt_tmp = g_date_time_new_now_local();
	GDateTime *dt_cross1 = g_date_time_new_local(g_date_time_get_year(dt_tmp),
	                                             g_date_time_get_month(dt_tmp),
	                                             g_date_time_get_day_of_month(dt_tmp),
	                                             10, 26, 23.0);
	g_date_time_unref(dt_tmp);
	gint64 t_cross1 = g_date_time_to_unix(dt_cross1) * 1000LL;
	g_date_time_unref(dt_cross1);
	gchar *ts_user_44s = ai_sidekick_format_message_timestamp(AI_ROLE_USER, t_cross1, t_cross1 + 44000);
	g_assert_nonnull(ts_user_44s);
	g_assert_nonnull(strstr(ts_user_44s, " / "));
	g_assert_nonnull(strstr(ts_user_44s, ":26:23"));
	g_assert_nonnull(strstr(ts_user_44s, ":27:07"));
	g_print("   Queued user message 44s formatted (dual ts with seconds): '%s'\n", ts_user_44s);
	g_free(ts_user_44s);

	/* Non-queued user message (second_ts == 0: should only show single created timestamp) */
	gchar *ts_user_single = ai_sidekick_format_message_timestamp(AI_ROLE_USER, t_today_ms, 0);
	g_assert_nonnull(ts_user_single);
	g_assert_null(strstr(ts_user_single, " / "));
	g_print("   Non-queued user message formatted (single ts): '%s'\n", ts_user_single);
	g_free(ts_user_single);

	/* Older message from past year/day (e.g. timestamp from 2024-01-01) - should include date */
	gint64 old_ts_ms = 1704067200LL * 1000LL; /* 2024-01-01 00:00:00 UTC */
	gchar *ts_older = ai_sidekick_format_message_timestamp(AI_ROLE_USER, old_ts_ms, 0);
	g_assert_nonnull(ts_older);
	g_print("   Older message formatted (with date): '%s'\n", ts_older);
	g_free(ts_older);
	g_print("   PASS: Timestamp formatting (duration & older dates) verified\n\n");

	/* 7. Test Title Generation & Conversation Summaries */
	g_print("7. Testing Auto-Titling and Conversation Summaries...\n");
	gchar *gen1 = ai_sidekick_generate_title_from_text("### How to implement quicksort in C\nHere is an explanation...", 36);
	g_assert_cmpstr(gen1, ==, "How to implement quicksort in C");
	g_free(gen1);

	gchar *long_prompt = "What is the best way to optimize SQLite transactions with WAL mode in high concurrency environments?";
	gchar *gen2 = ai_sidekick_generate_title_from_text(long_prompt, 36);
	g_print("   Auto-generated truncated title: '%s'\n", gen2);
	g_assert_true(g_str_has_suffix(gen2, "..."));
	g_assert_cmpuint(g_utf8_strlen(gen2, -1), <=, 36);
	g_free(gen2);

	/* Create a new conversation and verify auto-titling on first user message */
	gint64 conv_auto = db_conversation_create("New Conversation");
	g_assert_cmpint(conv_auto, >, 0);
	gint64 msg_u = db_message_add_user_request(conv_auto, "How to build GTK3 apps with Glade?", id1, 0);
	g_assert_cmpint(msg_u, >, 0);

	AIConversationInfo *info_auto = db_conversation_get(conv_auto);
	g_assert_nonnull(info_auto);
	g_print("   Conversation auto-titled to: '%s'\n", info_auto->title);
	g_assert_cmpstr(info_auto->title, ==, "How to build GTK3 apps with Glade?");
	db_free_conversation_info(info_auto);

	/* Check summaries list */
	GList *summaries = db_conversation_list_summaries();
	g_assert_nonnull(summaries);
	g_assert_cmpuint(g_list_length(summaries), >=, 1);
	AIConversationSummary *s_top = (AIConversationSummary *)summaries->data;
	g_assert_cmpint(s_top->id, ==, conv_auto);
	g_assert_cmpstr(s_top->title, ==, "How to build GTK3 apps with Glade?");
	g_assert_cmpuint(s_top->message_count, >=, 1);
	g_assert_nonnull(s_top->first_user_message);
	g_assert_true(g_str_has_prefix(s_top->first_user_message, "How to build"));
	db_free_conversation_summary_list(summaries);
	g_print("   PASS: Auto-titling & db_conversation_list_summaries verified\n\n");

	/* 7b. Test Conversation Last-Used Model Persistence & Fallback */
	g_print("7b. Testing conversation last-used model ID persistence & fallback...\n");
	gint64 conv_model_test = db_conversation_create("Model Memory Test");
	g_assert_cmpint(conv_model_test, >, 0);

	/* Set last model ID explicitly to id2 (Claude) */
	gboolean set_m_ok = db_conversation_set_last_model_id(conv_model_test, id2);
	g_assert_true(set_m_ok);
	gint got_m_id = db_conversation_get_last_model_id(conv_model_test);
	g_assert_cmpint(got_m_id, ==, id2);

	/* Check via db_conversation_get() */
	AIConversationInfo *info_m = db_conversation_get(conv_model_test);
	g_assert_nonnull(info_m);
	g_assert_cmpint(info_m->last_model_id, ==, id2);
	db_free_conversation_info(info_m);

	/* Test branching inherits last_model_id */
	gint64 conv_branched = db_conversation_branch(conv_model_test, 0, "Branched Memory Test");
	g_assert_cmpint(conv_branched, >, 0);
	gint got_branch_m_id = db_conversation_get_last_model_id(conv_branched);
	g_assert_cmpint(got_branch_m_id, ==, id2);

	/* Test fallback: create conversation without last_model_id (e.g. set to 0) */
	db_conversation_set_last_model_id(conv_model_test, 0);
	g_assert_cmpint(db_conversation_get_last_model_id(conv_model_test), ==, 0);

	/* Add a user message with id3 (Gemini) */
	gint64 msg_fb = db_message_add_user_request(conv_model_test, "Fallback model check", id3, AI_MESSAGE_STATUS_COMPLETED);
	g_assert_cmpint(msg_fb, >, 0);

	/* db_conversation_get_last_model_id should now fall back to id3 and backfill */
	gint fb_m_id = db_conversation_get_last_model_id(conv_model_test);
	g_assert_cmpint(fb_m_id, ==, id3);

	/* Subsequent direct query to conversation info confirms backfill was written to conversations table */
	AIConversationInfo *info_fb = db_conversation_get(conv_model_test);
	g_assert_nonnull(info_fb);
	g_assert_cmpint(info_fb->last_model_id, ==, id3);
	db_free_conversation_info(info_fb);
	g_print("   PASS: Last model persistence, branching inheritance & message fallback verified\n\n");

	/* 8. Test FTS5 Full-Text Search and Target Filtering */
	g_print("8. Testing SQLite FTS5 Full-Text Search with Target Flags...\n");
	GList *search_hits = ai_sidekick_db_search_messages("Glade", AI_SEARCH_TARGET_DEFAULT, 10);
	g_assert_nonnull(search_hits);
	g_assert_cmpuint(g_list_length(search_hits), >=, 1);
	AISidekickSearchResult *hit1 = (AISidekickSearchResult *)search_hits->data;
	g_assert_cmpint(hit1->conversation_id, ==, conv_auto);
	g_assert_cmpstr(hit1->conversation_title, ==, "How to build GTK3 apps with Glade?");
	g_assert_nonnull(hit1->snippet);
	g_assert_true(strstr(hit1->snippet, "Glade") != NULL);
	g_print("   FTS5 match snippet: %s\n", hit1->snippet);
	ai_sidekick_search_results_free(search_hits);

	/* Target flags: User only vs AI only for user message */
	GList *hits_user_only = ai_sidekick_db_search_messages("Glade", AI_SEARCH_TARGET_USER, 10);
	g_assert_nonnull(hits_user_only);
	ai_sidekick_search_results_free(hits_user_only);

	GList *hits_ai_only = ai_sidekick_db_search_messages("Glade", AI_SEARCH_TARGET_AI, 10);
	g_assert_null(hits_ai_only);

	/* Zero flags (all unselected) returns NULL */
	GList *hits_zero = ai_sidekick_db_search_messages("Glade", 0, 10);
	g_assert_null(hits_zero);

	/* Non-matching query */
	GList *no_hits = ai_sidekick_db_search_messages("nonexistentxyzterm123", AI_SEARCH_TARGET_ALL, 10);
	g_assert_null(no_hits);

	/* Match in thoughts vs outside thoughts */
	gint64 msg_think = db_message_add_response(0, conv_auto, AI_ROLE_ASSISTANT,
	                                           "<think>\nLet us consider quantum computing\n</think>\nResulting calculation.",
	                                           1, AI_MESSAGE_STATUS_COMPLETED, 100, 200);
	g_assert_cmpint(msg_think, >, 0);

	/* Default search has AI thoughts UNCHECKED: 'quantum' should NOT match */
	GList *hits_think_def = ai_sidekick_db_search_messages("quantum", AI_SEARCH_TARGET_DEFAULT, 10);
	g_assert_null(hits_think_def);

	/* Checking AI thoughts: 'quantum' matches */
	GList *hits_think = ai_sidekick_db_search_messages("quantum", AI_SEARCH_TARGET_THOUGHTS, 10);
	g_assert_nonnull(hits_think);
	AISidekickSearchResult *hit_th = (AISidekickSearchResult *)hits_think->data;
	g_assert_true(hit_th->match_in_thoughts);
	ai_sidekick_search_results_free(hits_think);

	/* Checking AI thoughts via ALL flags */
	GList *hits_think_all = ai_sidekick_db_search_messages("quantum", AI_SEARCH_TARGET_ALL, 10);
	g_assert_nonnull(hits_think_all);
	ai_sidekick_search_results_free(hits_think_all);

	/* AI message body match: 'Resulting' matches in DEFAULT and AI, but not in THOUGHTS or USER */
	GList *hits_out = ai_sidekick_db_search_messages("Resulting", AI_SEARCH_TARGET_DEFAULT, 10);
	g_assert_nonnull(hits_out);
	AISidekickSearchResult *hit_out = (AISidekickSearchResult *)hits_out->data;
	g_assert_false(hit_out->match_in_thoughts);
	ai_sidekick_search_results_free(hits_out);

	GList *hits_out_th = ai_sidekick_db_search_messages("Resulting", AI_SEARCH_TARGET_THOUGHTS, 10);
	g_assert_null(hits_out_th);

	GList *hits_out_user = ai_sidekick_db_search_messages("Resulting", AI_SEARCH_TARGET_USER, 10);
	g_assert_null(hits_out_user);

	g_print("   PASS: FTS5 Target Flags (User, AI, AI Thoughts) verified\n\n");

	/* 9. Test Cascade Deletion */
	g_print("9. Testing Foreign Key Cascade Deletion...\n");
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

	/* 8. Cleanup */
	db_cleanup();
	g_assert_null(db_get_handle());
	g_assert_cmpint(active_model_id, ==, 0);
	g_assert_cmpint(active_session_id, ==, 0);

	g_print("======================================================================\n");
	g_print("   ALL SQLITE DB & SESSION TESTS PASSED PERFECTLY!\n");
	g_print("======================================================================\n");
	return 0;
}
