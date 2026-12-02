/*
 *	ai_sidekick_attachment.h
 *
 *	Local storage, duplicate detection, and file attachment handling
 *	for AI-Sidekick. Aligned with chatty-AL & aichat_svc architectures.
 *
 *	Copyright 2025 Your Name <your.email@example.com>
 *
 *	This program is free software; you can redistribute it and/or modify
 *	it under the terms of the GNU General Public License as published by
 *	the Free Software Foundation; either version 2 of the License, or
 *	(at your option) any later version.
 */

#ifndef AI_SIDEKICK_ATTACHMENT_H
#define AI_SIDEKICK_ATTACHMENT_H

#include <glib.h>
#include <gio/gio.h>
#include <libsoup/soup.h>
#include "ai_sidekick_db.h"

G_BEGIN_DECLS

#define AI_ATTACHMENT_ERROR (ai_attachment_error_quark())
GQuark ai_attachment_error_quark(void);

typedef enum {
	AI_ATTACHMENT_ERROR_IO,
	AI_ATTACHMENT_ERROR_DOWNLOAD,
	AI_ATTACHMENT_ERROR_USED_CANNOT_DELETE,
	AI_ATTACHMENT_ERROR_NOT_FOUND,
	AI_ATTACHMENT_ERROR_INVALID_URL,
	AI_ATTACHMENT_ERROR_TOO_LARGE
} AIAttachmentError;

/* Largest file that can be attached (the whole file is sent with every
 * message while it is selected) */
#define AI_ATTACHMENT_MAX_SIZE (10 * 1024 * 1024)

/* Storage directory management */
const gchar *ai_sidekick_attachment_get_dir(void);
void ai_sidekick_attachment_set_custom_dir(const gchar *dir);

/* Hashing and deduplication comparison */
gchar *ai_sidekick_attachment_compute_file_md5(const gchar *path, GError **error);
gchar *ai_sidekick_attachment_compute_data_md5(const guchar *data, gsize len);
gboolean ai_sidekick_attachment_files_identical(const gchar *path1, const gchar *path2);

/* Ingestion methods */
AIAttachmentInfo *ai_sidekick_attachment_store_local_file(gint64 conversation_id,
	const gchar *source_path,
	GError **error);
AIAttachmentInfo *ai_sidekick_attachment_store_data(gint64 conversation_id,
	const gchar *original_filename,
	const guchar *data,
	gsize len,
	const gchar *source_type,
	GError **error);
AIAttachmentInfo *ai_sidekick_attachment_store_url_sync(gint64 conversation_id,
	const gchar *url,
	SoupSession *session,
	GError **error);

/* File opening (read-only copy protection) */
gchar *ai_sidekick_attachment_create_readonly_temp_copy(const AIAttachmentInfo *att, GError **error);
gboolean ai_sidekick_attachment_open_file(const AIAttachmentInfo *att, GError **error);

/* Deletion constraint enforcement */
gboolean ai_sidekick_attachment_delete(gint64 attachment_id, GError **error);

/* Formatting for stateless AI prompt injection */
/* attachment_ids: attachment IDs as GINT_TO_POINTER() values */
gchar *ai_sidekick_attachment_format_for_prompt(GList *attachment_ids);

/* The attachment IDs of an attach_list ("[1,2]") as GINT_TO_POINTER()
 * values */
GList *ai_sidekick_attachment_parse_ids(const gchar *attach_list);

/* The attachments of an attach_list, formatted as by
 * ai_sidekick_attachment_format_for_prompt(); NULL if it has none */
gchar *ai_sidekick_attachment_format_for_attach_list(const gchar *attach_list);

/* The same for the attach_list of a stored message */
gchar *ai_sidekick_attachment_format_for_message(gint64 message_id);

G_END_DECLS

#endif /* AI_SIDEKICK_ATTACHMENT_H */
