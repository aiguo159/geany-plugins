/*
 *	test_attachments.c
 *
 *	Unit tests for AI-Sidekick File Attachment Facility:
 *	- Local file storage & copying
 *	- Duplicate detection (saved MD5 + byte-by-byte comparison)
 *	- Reference/alias reuse on duplicates
 *	- Used vs pending attachment deletion constraints
 *	- Reference-counted storage unlinking
 *	- Read-only temporary preview copies (0444 mode)
 *	- Prompt formatting for stateless AI requests
 *	- URL validation and error reporting
 *
 *	Copyright 2025 Your Name <your.email@example.com>
 *
 *	This program is free software; you can redistribute it and/or modify
 *	it under the terms of the GNU General Public License as published by
 *	the Free Software Foundation; either version 2 of the License, or
 *	(at your option) any later version.
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <sys/stat.h>
#include <string.h>
#include <stdio.h>
#include "ai_sidekick_db.h"
#include "ai_sidekick_attachment.h"

/* External stubs if needed */
gchar *config_file = NULL;
gchar *ai_provider = "OpenAI";
gchar *selected_model = "gpt-4o";
gboolean reload_last_conversation = FALSE;
guint history_title_max_len = 50;
gpointer geany_data = NULL;

/* Remove a directory and its files (the attachment storage is flat) */
static void remove_dir(const gchar *dir)
{
	GDir *d = g_dir_open(dir, 0, NULL);
	const gchar *name;

	if (!d)
		return;
	while ((name = g_dir_read_name(d)) != NULL)
	{
		gchar *path = g_build_filename(dir, name, NULL);
		if (g_file_test(path, G_FILE_TEST_IS_DIR))
			remove_dir(path);
		else
			g_unlink(path);
		g_free(path);
	}
	g_dir_close(d);
	g_rmdir(dir);
}

static void assert_true(gboolean condition, const gchar *msg)
{
	if (!condition)
	{
		g_printerr("FAIL: %s\n", msg);
		g_assert(condition);
	}
	else
	{
		g_print("   PASS: %s\n", msg);
	}
}

int main(void)
{
	g_print("======================================================================\n");
	g_print("       AI-Sidekick File Attachment & Deduplication Unit Test\n");
	g_print("======================================================================\n\n");

	/* 1. Database and Environment Setup */
	g_print("1. Initializing in-memory DB and test attachment storage...\n");
	gboolean ok = db_init_with_path(":memory:");
	assert_true(ok, "Database initialized with in-memory SQLite");

	gchar *test_storage_dir = g_dir_make_tmp("ai_sidekick_test_att_XXXXXX", NULL);
	assert_true(test_storage_dir != NULL, "Created temporary attachment storage directory");
	ai_sidekick_attachment_set_custom_dir(test_storage_dir);

	gint64 conv_id = db_conversation_create("Attachment Test Conversation");
	assert_true(conv_id > 0, "Created test conversation");

	/* 2. Create local test files */
	g_print("\n2. Creating local test source files...\n");
	gchar *src_dir = g_dir_make_tmp("ai_sidekick_src_files_XXXXXX", NULL);
	gchar *file1_path = g_build_filename(src_dir, "algorithm.py", NULL);
	const gchar *file1_content = "def quicksort(arr):\n    if len(arr) <= 1: return arr\n    pivot = arr[len(arr) // 2]\n    return quicksort([x for x in arr if x < pivot]) + [x for x in arr if x == pivot] + quicksort([x for x in arr if x > pivot])\n";
	g_file_set_contents(file1_path, file1_content, -1, NULL);

	gchar *file2_path = g_build_filename(src_dir, "notes.txt", NULL);
	const gchar *file2_content = "Architecture notes:\n- Local storage preserves immutable history\n- Deduplication saves disk space\n";
	g_file_set_contents(file2_path, file2_content, -1, NULL);

	/* Separate file with identical content to file1, but different path/name */
	gchar *file1_dup_path = g_build_filename(src_dir, "algo_copy.py", NULL);
	g_file_set_contents(file1_dup_path, file1_content, -1, NULL);

	assert_true(g_file_test(file1_path, G_FILE_TEST_EXISTS), "Created source algorithm.py");
	assert_true(g_file_test(file2_path, G_FILE_TEST_EXISTS), "Created source notes.txt");
	assert_true(g_file_test(file1_dup_path, G_FILE_TEST_EXISTS), "Created source algo_copy.py");

	/* 3. Ingestion of Local Files */
	g_print("\n3. Testing Local File Ingestion...\n");
	GError *err = NULL;
	AIAttachmentInfo *att1 = ai_sidekick_attachment_store_local_file(conv_id, file1_path, &err);
	assert_true(att1 != NULL && err == NULL, "Ingested algorithm.py");
	assert_true(att1->id > 0, "Attachment 1 received valid ID");
	assert_true(att1->message_id == 0, "Attachment 1 initially pending (message_id = 0)");
	assert_true(g_strcmp0(att1->original_filename, "algorithm.py") == 0, "Original filename preserved");
	assert_true(att1->file_size == (gint64)strlen(file1_content), "File size matches content length");
	assert_true(g_file_test(att1->stored_path, G_FILE_TEST_EXISTS), "File copied to local storage directory");
	assert_true(g_strcmp0(att1->stored_path, file1_path) != 0, "Stored path is inside plugin storage, not original location");

	AIAttachmentInfo *att2 = ai_sidekick_attachment_store_local_file(conv_id, file2_path, &err);
	assert_true(att2 != NULL && err == NULL, "Ingested notes.txt");
	assert_true(att2->id > att1->id, "Attachment 2 received distinct ID");
	assert_true(g_strcmp0(att2->stored_path, att1->stored_path) != 0, "Distinct files stored at distinct paths");

	/* 4. Duplicate Detection (ignoring duplicate in same conversation, reusing existing) */
	g_print("\n4. Testing Duplicate Detection & Reusing Existing Attachment in Conversation...\n");
	/* Ingest file1_dup_path which has identical content to file1 */
	AIAttachmentInfo *att1_dup = ai_sidekick_attachment_store_local_file(conv_id, file1_dup_path, &err);
	assert_true(att1_dup != NULL && err == NULL, "Ingested algo_copy.py with identical content");
	assert_true(att1_dup->id == att1->id, "Duplicate ignored: existing attachment ID returned");
	assert_true(g_strcmp0(att1_dup->file_hash, att1->file_hash) == 0, "MD5 hashes match");
	assert_true(g_strcmp0(att1_dup->stored_path, att1->stored_path) == 0, "Existing stored_path retained");

	/* Ingest file1_path again to verify exact same file is also ignored and reuses existing */
	AIAttachmentInfo *att1_again = ai_sidekick_attachment_store_local_file(conv_id, file1_path, &err);
	assert_true(att1_again != NULL && err == NULL, "Ingested file1_path again");
	assert_true(att1_again->id == att1->id, "Exact same file ignored: existing attachment ID returned");
	db_free_attachment_info(att1_again);

	/* Cross-conversation storage deduplication: add identical file to conversation 2 */
	gint64 conv_id_2 = db_conversation_create("Conversation 2");
	AIAttachmentInfo *att_conv2 = ai_sidekick_attachment_store_local_file(conv_id_2, file1_dup_path, &err);
	assert_true(att_conv2 != NULL && err == NULL, "Ingested file into conversation 2");
	assert_true(att_conv2->id != att1->id, "New attachment ID created for distinct conversation");
	assert_true(g_strcmp0(att_conv2->stored_path, att1->stored_path) == 0, "Existing stored_path reused as alias across conversations");

	/* Verify only 2 physical files exist in test_storage_dir despite attachments across conversations */
	GDir *dir = g_dir_open(test_storage_dir, 0, NULL);
	guint stored_file_count = 0;
	while (g_dir_read_name(dir) != NULL)
		stored_file_count++;
	g_dir_close(dir);
	assert_true(stored_file_count == 2, "Only 2 physical files stored on disk (deduplication verified!)");

	/* 5. Listing Attachments by Conversation & Status */
	g_print("\n5. Testing Conversation Attachment Listing...\n");
	GList *conv_atts = db_attachment_list_by_conversation(conv_id);
	assert_true(g_list_length(conv_atts) == 2, "Found 2 attachments in conversation 1 (duplicate not added)");
	db_free_attachment_list(conv_atts);

	/* 6. Message Commitment & Deletion Constraints (Requirement 5) */
	g_print("\n6. Testing Message Commitment & Deletion Constraints (Requirement 5)...\n");
	/* Commit att1 to user message 1 */
	gint64 msg_id = db_message_add_user_request(conv_id, "Please review this code", 1, AI_MESSAGE_STATUS_COMPLETED);
	assert_true(msg_id > 0, "Created user message");

	/* Set attach_list on message */
	gchar *attach_json = g_strdup_printf("[%lld]", (long long)att1->id);
	db_message_set_attach_list(msg_id, attach_json);
	g_free(attach_json);

	/* Commit attachment */
	gboolean commit_ok = db_attachment_commit_to_message(att1->id, msg_id);
	assert_true(commit_ok, "Committed att1 to message 1");

	/* Refresh att1 */
	AIAttachmentInfo *att1_refreshed = db_attachment_get(att1->id);
	assert_true(att1_refreshed->message_id == msg_id, "att1 now marked as used (message_id > 0)");
	db_free_attachment_info(att1_refreshed);

	/* Verify message attachment retrieval */
	GList *msg_atts = db_attachment_list_by_message(msg_id);
	assert_true(g_list_length(msg_atts) == 1, "Found 1 attachment for message 1");
	AIAttachmentInfo *retrieved_msg_att = (AIAttachmentInfo *)msg_atts->data;
	assert_true(retrieved_msg_att->id == att1->id, "Message attachment matches att1 ID");
	db_free_attachment_list(msg_atts);

	/* Attempt to delete used att1: MUST FAIL! */
	GError *del_err = NULL;
	gboolean del_used_ok = ai_sidekick_attachment_delete(att1->id, &del_err);
	assert_true(!del_used_ok, "Attempt to delete used attachment correctly rejected");
	assert_true(del_err != NULL && del_err->code == AI_ATTACHMENT_ERROR_USED_CANNOT_DELETE,
	            "Error code is AI_ATTACHMENT_ERROR_USED_CANNOT_DELETE");
	g_clear_error(&del_err);

	/* Delete pending att_conv2 (which shares stored_path with att1): */
	/* Since att1 still references stored_path, physical file must NOT be deleted! */
	gchar *shared_path = g_strdup(att1->stored_path);
	gboolean del_pending_ok = ai_sidekick_attachment_delete(att_conv2->id, &del_err);
	assert_true(del_pending_ok && del_err == NULL, "Deleted pending attachment att_conv2");
	assert_true(g_file_test(shared_path, G_FILE_TEST_EXISTS),
	            "Shared physical file preserved because att1 still references it");
	db_free_attachment_info(att_conv2);

	/* Now delete pending att2 (which does not share its path with anything else): */
	/* Its physical file MUST be unlinked from storage! */
	gchar *att2_path = g_strdup(att2->stored_path);
	assert_true(g_file_test(att2_path, G_FILE_TEST_EXISTS), "att2 physical file exists before deletion");
	gboolean del_att2_ok = ai_sidekick_attachment_delete(att2->id, &del_err);
	assert_true(del_att2_ok && del_err == NULL, "Deleted pending attachment att2");
	assert_true(!g_file_test(att2_path, G_FILE_TEST_EXISTS),
	            "att2 physical file unlinked from storage after last reference removed");
	g_free(att2_path);
	g_free(shared_path);

	/* 7. Read-Only Preview Copy (Requirement 6) */
	g_print("\n7. Testing Read-Only Temporary Copy Protection (Requirement 6)...\n");
	GError *ro_err = NULL;
	gchar *ro_path = ai_sidekick_attachment_create_readonly_temp_copy(att1, &ro_err);
	assert_true(ro_path != NULL && ro_err == NULL, "Created temporary read-only copy");
	assert_true(g_file_test(ro_path, G_FILE_TEST_EXISTS), "Temp copy exists on disk");

	/* Check permissions: must be read-only (0444) */
	GStatBuf ro_st;
	g_stat(ro_path, &ro_st);
	mode_t perm = ro_st.st_mode & (S_IRWXU | S_IRWXG | S_IRWXO);
	assert_true((perm & (S_IWUSR | S_IWGRP | S_IWOTH)) == 0,
	            "Write permissions completely disabled on temporary copy (0444 read-only)");

	/* Verify stored file remains unchanged */
	assert_true(g_file_test(att1->stored_path, G_FILE_TEST_EXISTS), "Original stored copy in storage is untouched");
	g_unlink(ro_path);
	g_free(ro_path);

	/* 8. Prompt Formatting for Stateless AI Requests (Requirement 2) */
	g_print("\n8. Testing Prompt Formatting for Stateless AI Requests (Requirement 2)...\n");
	GList *format_ids = g_list_append(NULL, GINT_TO_POINTER((gint)att1->id));
	gchar *formatted_prompt = ai_sidekick_attachment_format_for_prompt(format_ids);
	g_list_free(format_ids);

	assert_true(formatted_prompt != NULL, "Generated formatted prompt string");
	assert_true(strstr(formatted_prompt, "--- ATTACHED FILES ---") != NULL, "Contains '--- ATTACHED FILES ---' header");
	assert_true(strstr(formatted_prompt, "algorithm.py") != NULL, "Contains filename 'algorithm.py'");
	assert_true(strstr(formatted_prompt, "def quicksort(arr):") != NULL, "Contains actual code content of attached file");
	assert_true(strstr(formatted_prompt, "--- END ATTACHED FILES ---") != NULL, "Contains '--- END ATTACHED FILES ---' trailer");
	g_free(formatted_prompt);

	/* The attachments of an earlier message (its stored attach_list), as
	 * resent with the history */
	gint64 hist_msg_id = db_message_add_user_request(conv_id, "What does it do?", 0, 0);
	gchar *hist_attach_json = g_strdup_printf("[%" G_GINT64_FORMAT "]", att1->id);
	db_message_set_attach_list(hist_msg_id, hist_attach_json);
	g_free(hist_attach_json);
	formatted_prompt = ai_sidekick_attachment_format_for_message(hist_msg_id);
	assert_true(formatted_prompt != NULL && strstr(formatted_prompt, "def quicksort(arr):") != NULL,
	            "Attachments of a stored message are formatted for the history");
	g_free(formatted_prompt);

	/* 9. URL Validation and Error Handling (Requirement 3) */
	g_print("\n9. Testing URL Validation and Error Handling (Requirement 3)...\n");
	GError *url_err = NULL;
	AIAttachmentInfo *bad_url_att = ai_sidekick_attachment_store_url_sync(conv_id, "ftp://invalid.scheme/file.txt", NULL, &url_err);
	assert_true(bad_url_att == NULL, "Invalid URL scheme rejected");
	assert_true(url_err != NULL && url_err->code == AI_ATTACHMENT_ERROR_INVALID_URL,
	            "Error code is AI_ATTACHMENT_ERROR_INVALID_URL");
	g_clear_error(&url_err);

	/* Clean up structures */
	db_free_attachment_info(att1);
	db_free_attachment_info(att2);
	db_free_attachment_info(att1_dup);

	/* Clean up temp directories */
	g_unlink(file1_path);
	g_unlink(file2_path);
	g_unlink(file1_dup_path);
	g_rmdir(src_dir);
	g_free(src_dir);
	g_free(file1_path);
	g_free(file2_path);
	g_free(file1_dup_path);

	db_cleanup();
	ai_sidekick_attachment_set_custom_dir(NULL);
	remove_dir(test_storage_dir);
	g_free(test_storage_dir);

	g_print("\n======================================================================\n");
	g_print("   ALL FILE ATTACHMENT & DEDUPLICATION TESTS PASSED PERFECTLY!\n");
	g_print("======================================================================\n");
	return 0;
}
