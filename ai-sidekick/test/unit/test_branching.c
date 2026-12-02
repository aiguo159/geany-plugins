/*
 *      test_branching.c
 *
 *      Unit test for AI-Sidekick Chat Branching:
 *      - Zero message duplication (O(1) branch creation)
 *      - Auto-naming: "Original (branched)", "Original (branched 2)", etc.
 *      - Recursive CTE message history sharing up to branch cutoff
 *      - Independent message evolution across parent and branches
 *      - Multiple branches from the same turn point
 *      - Multi-level nested branches
 *      - Soft deletion safety: parent deletion preserves branch history
 */

#include <glib.h>
#include <stdio.h>
#include <string.h>
#include <sqlite3.h>
#include <glib/gstdio.h>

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
	g_print("       AI-Sidekick Chat Branching Unit Test\n");
	g_print("======================================================================\n\n");

	/* 1. Initialize DB with in-memory database */
	g_print("1. Initializing in-memory SQLite database...\n");
	gboolean init_ok = db_init_with_path(":memory:");
	g_assert_true(init_ok);
	g_assert_nonnull(db_get_handle());
	g_print("   PASS: Database initialized successfully\n\n");

	/* 2. Create Root Conversation and Initial Turns */
	g_print("2. Setting up root conversation with 3 turns...\n");
	gint model_id = db_get_or_create_model_id("OpenAI", "gpt-4o");
	g_assert_cmpint(model_id, >, 0);

	gint64 conv_root = db_conversation_create("Compiler Refactoring");
	g_assert_cmpint(conv_root, >, 0);

	/* Turn 1: M1 (User) and M2 (AI) */
	gint64 m1 = db_message_add_user_request(conv_root, "How do we structure the AST parser?", model_id, AI_MESSAGE_STATUS_COMPLETED);
	gint64 m2 = db_message_add_response(m1, conv_root, AI_ROLE_ASSISTANT, "Use a recursive descent parser.", model_id, AI_MESSAGE_STATUS_COMPLETED, 1000, 2000);
	g_assert_cmpint(m1, ==, 1);
	g_assert_cmpint(m2, ==, 2);

	/* Turn 2: M3 (User) and M4 (AI) */
	gint64 m3 = db_message_add_user_request(conv_root, "Should we use Pratt parsing for expressions?", model_id, AI_MESSAGE_STATUS_COMPLETED);
	gint64 m4 = db_message_add_response(m3, conv_root, AI_ROLE_ASSISTANT, "Yes, Pratt parsing handles precedence elegantly.", model_id, AI_MESSAGE_STATUS_COMPLETED, 3000, 4000);
	g_assert_cmpint(m3, ==, 3);
	g_assert_cmpint(m4, ==, 4);

	/* Turn 3: M5 (User) and M6 (AI) */
	gint64 m5 = db_message_add_user_request(conv_root, "Let's generate LLVM IR now.", model_id, AI_MESSAGE_STATUS_COMPLETED);
	gint64 m6 = db_message_add_response(m5, conv_root, AI_ROLE_ASSISTANT, "Here is the LLVM IR emitter setup...", model_id, AI_MESSAGE_STATUS_COMPLETED, 5000, 6000);
	g_assert_cmpint(m5, ==, 5);
	g_assert_cmpint(m6, ==, 6);

	GList *root_msgs = db_message_list_by_conversation(conv_root);
	g_assert_cmpuint(g_list_length(root_msgs), ==, 6);
	db_free_message_list(root_msgs);
	g_print("   PASS: Root conversation has 6 messages across 3 turns\n\n");

	/* Count total rows in messages table before branching */
	sqlite3_stmt *stmt = NULL;
	sqlite3_prepare_v2(db_get_handle(), "SELECT COUNT(*) FROM messages;", -1, &stmt, NULL);
	sqlite3_step(stmt);
	gint64 total_msgs_before = sqlite3_column_int64(stmt, 0);
	sqlite3_finalize(stmt);
	g_assert_cmpint(total_msgs_before, ==, 6);

	/* 3. Branching at Turn 2 (Cutoff = M4) */
	g_print("3. Testing Branching at Turn 2 (Cutoff = M4)...\n");
	/* User passes either user message (m3) or response (m4) - turn-end resolves to m4 */
	gint64 branch1 = db_conversation_branch(conv_root, m3, NULL);
	g_assert_cmpint(branch1, >, 0);
	g_assert_cmpint(branch1, !=, conv_root);

	/* Verify zero rows were copied into messages table */
	sqlite3_prepare_v2(db_get_handle(), "SELECT COUNT(*) FROM messages;", -1, &stmt, NULL);
	sqlite3_step(stmt);
	gint64 total_msgs_after = sqlite3_column_int64(stmt, 0);
	sqlite3_finalize(stmt);
	g_assert_cmpint(total_msgs_after, ==, 6);
	g_print("   PASS: Zero messages were copied into the database (O(1) creation)\n");

	/* Verify Title auto-naming */
	AIConversationInfo *b1_info = db_conversation_get(branch1);
	g_assert_nonnull(b1_info);
	g_print("   Branch 1 title: '%s'\n", b1_info->title);
	g_assert_cmpstr(b1_info->title, ==, "Compiler Refactoring (branched)");
	g_assert_cmpint(b1_info->parent_conversation_id, ==, conv_root);
	g_assert_cmpint(b1_info->branch_message_id, ==, m4);
	db_free_conversation_info(b1_info);

	/* Verify Branch 1 message list: should contain M1..M4 (4 messages), but NOT M5 or M6 */
	GList *b1_msgs = db_message_list_by_conversation(branch1);
	g_assert_cmpuint(g_list_length(b1_msgs), ==, 4);
	gint expected_ids[] = {1, 2, 3, 4};
	int idx = 0;
	for (GList *l = b1_msgs; l != NULL; l = l->next, idx++)
	{
		AIMessageInfo *m = (AIMessageInfo *)l->data;
		g_assert_cmpint(m->id, ==, expected_ids[idx]);
	}
	db_free_message_list(b1_msgs);
	g_print("   PASS: Branch 1 retrieves shared ancestor messages M1..M4 up to branch cutoff\n\n");

	/* 4. Second Branch from Same Parent (Auto-naming: (branched 2)) */
	g_print("4. Testing Second Branch from Same Parent (Branch 2)...\n");
	gint64 branch2 = db_conversation_branch(conv_root, m4, NULL);
	g_assert_cmpint(branch2, >, 0);

	AIConversationInfo *b2_info = db_conversation_get(branch2);
	g_assert_nonnull(b2_info);
	g_print("   Branch 2 title: '%s'\n", b2_info->title);
	g_assert_cmpstr(b2_info->title, ==, "Compiler Refactoring (branched 2)");
	g_assert_cmpint(b2_info->parent_conversation_id, ==, conv_root);
	g_assert_cmpint(b2_info->branch_message_id, ==, m4);
	db_free_conversation_info(b2_info);
	g_print("   PASS: Auto-naming correctly assigned '(branched 2)'\n\n");

	/* 5. Independent Message Evolution */
	g_print("5. Testing Independent Message Growth...\n");
	/* Add Turn 4 to Root */
	gint64 m7 = db_message_add_user_request(conv_root, "Let's optimize the LLVM pipeline.", model_id, AI_MESSAGE_STATUS_COMPLETED);
	gint64 m8 = db_message_add_response(m7, conv_root, AI_ROLE_ASSISTANT, "Run mem2reg and sccp passes.", model_id, AI_MESSAGE_STATUS_COMPLETED, 7000, 8000);
	g_assert_cmpint(m8, >, 0);

	/* Add alternative Turn 3 to Branch 1 */
	gint64 m9 = db_message_add_user_request(branch1, "Instead of LLVM, let's output WebAssembly bytecode.", model_id, AI_MESSAGE_STATUS_COMPLETED);
	gint64 m10 = db_message_add_response(m9, branch1, AI_ROLE_ASSISTANT, "Here is the binary Wasm encoder...", model_id, AI_MESSAGE_STATUS_COMPLETED, 9000, 10000);

	/* Add alternative Turn 3 to Branch 2 */
	gint64 m11 = db_message_add_user_request(branch2, "Instead of LLVM, let's emit C source code.", model_id, AI_MESSAGE_STATUS_COMPLETED);
	gint64 m12 = db_message_add_response(m11, branch2, AI_ROLE_ASSISTANT, "Here is the C transpiler backend...", model_id, AI_MESSAGE_STATUS_COMPLETED, 11000, 12000);

	/* Verify Root has 8 messages (M1..M8), does not have M9..M12 */
	root_msgs = db_message_list_by_conversation(conv_root);
	g_assert_cmpuint(g_list_length(root_msgs), ==, 8);
	db_free_message_list(root_msgs);

	/* Verify Branch 1 has 6 messages: M1..M4 + M9, M10 */
	b1_msgs = db_message_list_by_conversation(branch1);
	g_assert_cmpuint(g_list_length(b1_msgs), ==, 6);
	gint b1_expected[] = {1, 2, 3, 4, (int)m9, (int)m10};
	idx = 0;
	for (GList *l = b1_msgs; l != NULL; l = l->next, idx++)
	{
		AIMessageInfo *m = (AIMessageInfo *)l->data;
		g_assert_cmpint(m->id, ==, b1_expected[idx]);
	}
	db_free_message_list(b1_msgs);

	/* Verify Branch 2 has 6 messages: M1..M4 + M11, M12 */
	GList *b2_msgs = db_message_list_by_conversation(branch2);
	g_assert_cmpuint(g_list_length(b2_msgs), ==, 6);
	gint b2_expected[] = {1, 2, 3, 4, (int)m11, (int)m12};
	idx = 0;
	for (GList *l = b2_msgs; l != NULL; l = l->next, idx++)
	{
		AIMessageInfo *m = (AIMessageInfo *)l->data;
		g_assert_cmpint(m->id, ==, b2_expected[idx]);
	}
	db_free_message_list(b2_msgs);
	g_print("   PASS: All branches evolved independently with zero message cross-contamination\n\n");

	/* 6. Multi-Level Nested Branching */
	g_print("6. Testing Multi-Level Nested Branching (Branch of Branch 1)...\n");
	/* Branch 3 from Branch 1 after M10 */
	gint64 branch3 = db_conversation_branch(branch1, m10, NULL);
	g_assert_cmpint(branch3, >, 0);

	AIConversationInfo *b3_info = db_conversation_get(branch3);
	g_assert_nonnull(b3_info);
	g_print("   Branch 3 title: '%s'\n", b3_info->title);
	g_assert_cmpstr(b3_info->title, ==, "Compiler Refactoring (branched 3)");
	g_assert_cmpint(b3_info->parent_conversation_id, ==, branch1);
	g_assert_cmpint(b3_info->branch_message_id, ==, m10);
	db_free_conversation_info(b3_info);

	/* Add message to Branch 3 */
	gint64 m13 = db_message_add_user_request(branch3, "Can we add SIMD Wasm opcodes?", model_id, AI_MESSAGE_STATUS_COMPLETED);
	gint64 m14 = db_message_add_response(m13, branch3, AI_ROLE_ASSISTANT, "Yes, v128 opcodes are supported.", model_id, AI_MESSAGE_STATUS_COMPLETED, 13000, 14000);

	/* Verify Branch 3 inherits M1..M4 (from Root), M9, M10 (from Branch 1), plus M13, M14 */
	GList *b3_msgs = db_message_list_by_conversation(branch3);
	g_assert_cmpuint(g_list_length(b3_msgs), ==, 8);
	gint b3_expected[] = {1, 2, 3, 4, (int)m9, (int)m10, (int)m13, (int)m14};
	idx = 0;
	for (GList *l = b3_msgs; l != NULL; l = l->next, idx++)
	{
		AIMessageInfo *m = (AIMessageInfo *)l->data;
		g_assert_cmpint(m->id, ==, b3_expected[idx]);
	}
	db_free_message_list(b3_msgs);
	g_print("   PASS: Multi-level ancestor chain traversal successfully loaded all 8 messages\n\n");

	/* 7. Phase 2: In-Message Branch Targets & Dynamic Badge Counts */
	g_print("7. Testing Phase 2 Branch Targets & Dynamic Badge Counts...\n");

	/* Turn 1 in Root: No branches ever diverged from Turn 1 -> count = 0 */
	gint count_t1_root = db_message_get_branch_count(m1, conv_root);
	g_assert_cmpint(count_t1_root, ==, 0);
	GList *targets_t1 = db_conversation_get_branch_targets(m1, conv_root);
	g_assert_null(targets_t1);

	/* Turn 2 in Root: Branch 1 and Branch 2 diverged from Turn 2 -> count = 2 */
	gint count_t2_root = db_message_get_branch_count(m3, conv_root);
	g_assert_cmpint(count_t2_root, ==, 2);
	/* Verify Turn-pair symmetry: m3 (user) and m4 (assistant) give identical counts and targets */
	gint count_t2_root_resp = db_message_get_branch_count(m4, conv_root);
	g_assert_cmpint(count_t2_root_resp, ==, 2);

	GList *targets_t2_root = db_conversation_get_branch_targets(m4, conv_root);
	g_assert_cmpuint(g_list_length(targets_t2_root), ==, 2);
	AIConversationBranchTarget *t0 = (AIConversationBranchTarget *)targets_t2_root->data;
	AIConversationBranchTarget *t1 = (AIConversationBranchTarget *)targets_t2_root->next->data;
	g_assert_cmpint(t0->id, ==, branch1);
	g_assert_false(t0->is_parent);
	g_assert_cmpint(t1->id, ==, branch2);
	g_assert_false(t1->is_parent);
	db_free_branch_targets(targets_t2_root);
	g_print("   PASS: Root conversation sees both child branches from Turn 2\n");

	/* Turn 2 in Branch 1: Sees Parent (conv_root) and Sibling (Branch 2) -> count = 2 */
	gint count_t2_b1 = db_message_get_branch_count(m3, branch1);
	g_assert_cmpint(count_t2_b1, ==, 2);
	GList *targets_t2_b1 = db_conversation_get_branch_targets(m3, branch1);
	g_assert_cmpuint(g_list_length(targets_t2_b1), ==, 2);
	AIConversationBranchTarget *b1_p = (AIConversationBranchTarget *)targets_t2_b1->data;
	AIConversationBranchTarget *b1_s = (AIConversationBranchTarget *)targets_t2_b1->next->data;
	g_assert_cmpint(b1_p->id, ==, conv_root);
	g_assert_true(b1_p->is_parent);
	g_assert_cmpint(b1_s->id, ==, branch2);
	g_assert_false(b1_s->is_parent);
	db_free_branch_targets(targets_t2_b1);
	g_print("   PASS: Branch 1 sees Parent and Sibling branch from Turn 2\n");

	/* Turn 3 in Branch 1: Branch 3 diverged here -> count = 1 (Branch 3) */
	gint count_t3_b1 = db_message_get_branch_count(m9, branch1);
	g_assert_cmpint(count_t3_b1, ==, 1);
	GList *targets_t3_b1 = db_conversation_get_branch_targets(m9, branch1);
	g_assert_cmpuint(g_list_length(targets_t3_b1), ==, 1);
	AIConversationBranchTarget *b3_tgt = (AIConversationBranchTarget *)targets_t3_b1->data;
	g_assert_cmpint(b3_tgt->id, ==, branch3);
	g_assert_false(b3_tgt->is_parent);
	db_free_branch_targets(targets_t3_b1);
	g_print("   PASS: Branch 1 sees child Branch 3 from its own Turn 3\n");

	/* In Branch 3: Turn 3 sees parent Branch 1 -> count = 1 */
	gint count_t3_b3 = db_message_get_branch_count(m9, branch3);
	g_assert_cmpint(count_t3_b3, ==, 1);
	GList *targets_t3_b3 = db_conversation_get_branch_targets(m9, branch3);
	g_assert_cmpuint(g_list_length(targets_t3_b3), ==, 1);
	AIConversationBranchTarget *b3_parent = (AIConversationBranchTarget *)targets_t3_b3->data;
	g_assert_cmpint(b3_parent->id, ==, branch1);
	g_assert_true(b3_parent->is_parent);
	db_free_branch_targets(targets_t3_b3);
	g_print("   PASS: Nested Branch 3 correctly identifies Branch 1 as parent of Turn 3\n\n");

	/* 8. Soft Deletion Safety */
	g_print("8. Testing Soft Deletion Safety...\n");
	/* Deleting Root conversation should NOT hard delete it because Branch 1 & Branch 2 depend on it */
	gboolean del_root_ok = db_conversation_delete(conv_root);
	g_assert_true(del_root_ok);

	/* Verify Root is marked is_deleted = 1 and hidden from conversation list */
	AIConversationInfo *root_check = db_conversation_get(conv_root);
	g_assert_nonnull(root_check);
	g_assert_true(root_check->is_deleted);
	db_free_conversation_info(root_check);

	GList *active_convs = db_conversation_list();
	for (GList *l = active_convs; l != NULL; l = l->next)
	{
		AIConversationInfo *ci = (AIConversationInfo *)l->data;
		g_assert_cmpint(ci->id, !=, conv_root);
	}
	db_free_conversation_list(active_convs);
	g_print("   PASS: Root conversation is hidden from active conversation list\n");

	/* Verify Branch targets after soft deletion: soft-deleted Root is excluded from targets! */
	gint count_t2_after_del = db_message_get_branch_count(m3, branch1);
	g_assert_cmpint(count_t2_after_del, ==, 1);
	GList *targets_after_del = db_conversation_get_branch_targets(m3, branch1);
	g_assert_cmpuint(g_list_length(targets_after_del), ==, 1);
	AIConversationBranchTarget *surviving = (AIConversationBranchTarget *)targets_after_del->data;
	g_assert_cmpint(surviving->id, ==, branch2);
	g_assert_false(surviving->is_parent);
	db_free_branch_targets(targets_after_del);
	g_print("   PASS: Soft-deleted parent conversation is excluded from branch targets\n");

	/* Verify Child branches still retrieve their ancestor messages perfectly! */
	b1_msgs = db_message_list_by_conversation(branch1);
	g_assert_cmpuint(g_list_length(b1_msgs), ==, 6);
	db_free_message_list(b1_msgs);

	b2_msgs = db_message_list_by_conversation(branch2);
	g_assert_cmpuint(g_list_length(b2_msgs), ==, 6);
	db_free_message_list(b2_msgs);

	b3_msgs = db_message_list_by_conversation(branch3);
	g_assert_cmpuint(g_list_length(b3_msgs), ==, 8);
	db_free_message_list(b3_msgs);
	g_print("   PASS: Child branches retain 100%% of shared history even after parent deletion\n\n");

	/* A branch made from a message inherited from an ancestor: the history
	 * ends at that message in all ancestors */
	g_print("Branching from an inherited message...\n");
	gint64 ip = db_conversation_create("Inherited branch point");
	gint64 ipu1 = db_message_add_user_request(ip, "P turn 1", model_id, AI_MESSAGE_STATUS_COMPLETED);
	gint64 ipa1 = db_message_add_response(ipu1, ip, AI_ROLE_ASSISTANT, "P answer 1", model_id, AI_MESSAGE_STATUS_COMPLETED, 1, 2);
	gint64 ipu2 = db_message_add_user_request(ip, "P turn 2", model_id, AI_MESSAGE_STATUS_COMPLETED);
	gint64 ipa2 = db_message_add_response(ipu2, ip, AI_ROLE_ASSISTANT, "P answer 2", model_id, AI_MESSAGE_STATUS_COMPLETED, 3, 4);
	gint64 ib = db_conversation_branch(ip, ipa2, "B");
	gint64 ibu = db_message_add_user_request(ib, "B turn", model_id, AI_MESSAGE_STATUS_COMPLETED);
	db_message_add_response(ibu, ib, AI_ROLE_ASSISTANT, "B answer", model_id, AI_MESSAGE_STATUS_COMPLETED, 5, 6);
	gint64 ic = db_conversation_branch(ib, ipa1, "C");
	GList *ic_msgs = db_message_list_by_conversation(ic);
	g_assert_cmpuint(g_list_length(ic_msgs), ==, 2);
	g_assert_cmpint(((AIMessageInfo *)g_list_last(ic_msgs)->data)->id, ==, ipa1);
	db_free_message_list(ic_msgs);
	g_assert_cmpint(db_conversation_get_latest_message_id(ic), ==, ipa1);
	g_print("   PASS: Branch from an inherited message excludes later ancestor messages\n\n");

	/* Deleting along a branch chain: deleted conversations stay as long as
	 * a descendant needs their messages, then go */
	g_print("Deleting along a branch chain...\n");
	gint64 da = db_conversation_create("Chain A");
	gint64 dau = db_message_add_user_request(da, "A turn", model_id, AI_MESSAGE_STATUS_COMPLETED);
	gint64 daa = db_message_add_response(dau, da, AI_ROLE_ASSISTANT, "A answer", model_id, AI_MESSAGE_STATUS_COMPLETED, 1, 2);
	gint64 db_ = db_conversation_branch(da, daa, "Chain B");
	gint64 dbu = db_message_add_user_request(db_, "B turn", model_id, AI_MESSAGE_STATUS_COMPLETED);
	gint64 dba = db_message_add_response(dbu, db_, AI_ROLE_ASSISTANT, "B answer", model_id, AI_MESSAGE_STATUS_COMPLETED, 3, 4);
	gint64 dd = db_conversation_branch(db_, dba, "Chain D");
	g_assert_true(db_conversation_delete(db_));
	g_assert_true(db_conversation_delete(da));
	GList *dd_msgs = db_message_list_by_conversation(dd);
	g_assert_cmpuint(g_list_length(dd_msgs), ==, 4);
	db_free_message_list(dd_msgs);
	g_assert_true(db_conversation_delete(dd));
	AIConversationInfo *gone = db_conversation_get(da);
	g_assert_null(gone);
	gone = db_conversation_get(db_);
	g_assert_null(gone);
	g_print("   PASS: Deleting in a chain succeeds and prunes deleted ancestors\n\n");

	/* Clean up DB */
	db_cleanup();

	/* Stored messages are not rewritten when the database is opened again
	 * (math delimiter "migration" that also changed code) */
	g_print("Reopening a database keeps message content...\n");
	gchar *tmp_dir = g_dir_make_tmp("ai_sidekick_reopen_XXXXXX", NULL);
	gchar *db_path = g_build_filename(tmp_dir, "test.db", NULL);
	const gchar *code = "grep '\\(foo\\|bar\\)' and s/\\[0-9\\]//";
	g_assert_true(db_init_with_path(db_path));
	gint64 rc = db_conversation_create("Reopen");
	gint64 rm = db_message_add_user_request(rc, code, 0, AI_MESSAGE_STATUS_COMPLETED);
	db_cleanup();
	g_assert_true(db_init_with_path(db_path));
	AIMessageInfo *rinfo = db_message_get(rm);
	g_assert_nonnull(rinfo);
	g_assert_cmpstr(rinfo->content, ==, code);
	db_free_message_info(rinfo);
	db_cleanup();
	g_unlink(db_path);
	g_rmdir(tmp_dir);
	g_free(db_path);
	g_free(tmp_dir);
	g_print("   PASS: Message content is unchanged after reopening\n\n");

	g_print("======================================================================\n");
	g_print("       ALL BRANCHING UNIT TESTS PASSED SUCCESSFULLY!\n");
	g_print("======================================================================\n");
	return 0;
}
