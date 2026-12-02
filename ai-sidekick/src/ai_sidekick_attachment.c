/*
 *	ai_sidekick_attachment.c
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

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "ai_sidekick_attachment.h"
#include <glib/gstdio.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>

#if defined(GEANY_VERSION)
#include <geanyplugin.h>
#include <document.h>
#endif

G_DEFINE_QUARK(ai-attachment-error-quark, ai_attachment_error)

static gchar *custom_attachments_dir = NULL;

const gchar *ai_sidekick_attachment_get_dir(void)
{
	if (custom_attachments_dir)
	{
		g_mkdir_with_parents(custom_attachments_dir, 0755);
		return custom_attachments_dir;
	}

	static gchar *default_dir = NULL;
	if (!default_dir)
	{
		const gchar *db_path = db_get_path();
		if (db_path && g_strcmp0(db_path, ":memory:") != 0)
		{
			gchar *parent = g_path_get_dirname(db_path);
			default_dir = g_build_filename(parent, "attachments", NULL);
			g_free(parent);
		}
		else
		{
			const gchar *user_config = g_get_user_config_dir();
			default_dir = g_build_filename(user_config, "geany", "plugins", "ai-sidekick", "attachments", NULL);
		}
	}
	g_mkdir_with_parents(default_dir, 0755);
	return default_dir;
}

void ai_sidekick_attachment_set_custom_dir(const gchar *dir)
{
	g_free(custom_attachments_dir);
	custom_attachments_dir = dir ? g_strdup(dir) : NULL;
	if (custom_attachments_dir)
		g_mkdir_with_parents(custom_attachments_dir, 0755);
}

gchar *ai_sidekick_attachment_compute_data_md5(const guchar *data, gsize len)
{
	if (!data)
		return NULL;
	return g_compute_checksum_for_data(G_CHECKSUM_MD5, data, len);
}

gchar *ai_sidekick_attachment_compute_file_md5(const gchar *path, GError **error)
{
	if (!path)
	{
		g_set_error(error, AI_ATTACHMENT_ERROR, AI_ATTACHMENT_ERROR_IO, "No file path provided");
		return NULL;
	}

	GMappedFile *mf = g_mapped_file_new(path, FALSE, error);
	if (!mf)
		return NULL;

	const guchar *contents = (const guchar *)g_mapped_file_get_contents(mf);
	gsize len = g_mapped_file_get_length(mf);
	gchar *hash = g_compute_checksum_for_data(G_CHECKSUM_MD5, contents, len);
	g_mapped_file_unref(mf);
	return hash;
}

gboolean ai_sidekick_attachment_files_identical(const gchar *path1, const gchar *path2)
{
	if (!path1 || !path2)
		return FALSE;
	if (g_strcmp0(path1, path2) == 0)
		return TRUE;

	GStatBuf st1, st2;
	if (g_stat(path1, &st1) != 0 || g_stat(path2, &st2) != 0)
		return FALSE;
	if (st1.st_size != st2.st_size)
		return FALSE;
	if (st1.st_size == 0)
		return TRUE;

	GMappedFile *mf1 = g_mapped_file_new(path1, FALSE, NULL);
	if (!mf1)
		return FALSE;

	GMappedFile *mf2 = g_mapped_file_new(path2, FALSE, NULL);
	if (!mf2)
	{
		g_mapped_file_unref(mf1);
		return FALSE;
	}

	const gchar *c1 = g_mapped_file_get_contents(mf1);
	const gchar *c2 = g_mapped_file_get_contents(mf2);
	gboolean same = (memcmp(c1, c2, st1.st_size) == 0);

	g_mapped_file_unref(mf1);
	g_mapped_file_unref(mf2);
	return same;
}

static gchar *sanitize_filename(const gchar *name)
{
	if (!name || !*name)
		return g_strdup("attachment.bin");

	gchar *base = g_path_get_basename(name);
	gchar *p = base;
	while (*p)
	{
		if (*p == '/' || *p == '\\' || *p == ':' || *p == '*' ||
		    *p == '?' || *p == '"' || *p == '<' || *p == '>' || *p == '|')
		{
			*p = '_';
		}
		p++;
	}
	return base;
}

static gchar *detect_mime_type(const gchar *filename, const guchar *data, gsize len)
{
	gboolean uncertain = FALSE;
	gchar *content_type = g_content_type_guess(filename, data, len, &uncertain);
	gchar *mime = NULL;
	if (content_type)
	{
		mime = g_content_type_get_mime_type(content_type);
		g_free(content_type);
	}
	if (!mime)
		mime = g_strdup("application/octet-stream");
	return mime;
}

AIAttachmentInfo *ai_sidekick_attachment_store_data(gint64 conversation_id,
	const gchar *original_filename,
	const guchar *data,
	gsize len,
	const gchar *source_type,
	GError **error)
{
	if (!original_filename || !data)
	{
		g_set_error(error, AI_ATTACHMENT_ERROR, AI_ATTACHMENT_ERROR_IO, "Invalid data or filename");
		return NULL;
	}

	gchar *hash = ai_sidekick_attachment_compute_data_md5(data, len);
	if (!hash)
	{
		g_set_error(error, AI_ATTACHMENT_ERROR, AI_ATTACHMENT_ERROR_IO, "Failed to compute MD5 hash");
		return NULL;
	}

	/* 1. Duplicate check in active conversation: ignore new file and reuse existing */
	GList *conv_matches = db_attachment_find_all_by_hash_and_conversation(hash, conversation_id);
	for (GList *iter = conv_matches; iter != NULL; iter = iter->next)
	{
		AIAttachmentInfo *cand = (AIAttachmentInfo *)iter->data;
		if (g_file_test(cand->stored_path, G_FILE_TEST_EXISTS))
		{
			GStatBuf st;
			if (g_stat(cand->stored_path, &st) == 0 && (gsize)st.st_size == len)
			{
				GMappedFile *mf = g_mapped_file_new(cand->stored_path, FALSE, NULL);
				if (mf)
				{
					const char *c = g_mapped_file_get_contents(mf);
					if (memcmp(c, data, len) == 0)
					{
						g_mapped_file_unref(mf);
						conv_matches = g_list_remove(conv_matches, cand);
						db_free_attachment_list(conv_matches);
						g_free(hash);
						return cand;
					}
					g_mapped_file_unref(mf);
				}
			}
		}
	}
	db_free_attachment_list(conv_matches);

	/* 2. Cross-conversation storage deduplication */
	AIAttachmentInfo *existing = db_attachment_find_by_hash(hash);
	if (existing)
	{
		/* 2. Content comparison */
		if (g_file_test(existing->stored_path, G_FILE_TEST_EXISTS))
		{
			GStatBuf st;
			if (g_stat(existing->stored_path, &st) == 0 && (gsize)st.st_size == len)
			{
				GMappedFile *mf = g_mapped_file_new(existing->stored_path, FALSE, NULL);
				if (mf)
				{
					const gchar *c = g_mapped_file_get_contents(mf);
					if (memcmp(c, data, len) == 0)
					{
						/* 3. Identical content match: reuse existing stored_path (alias/reference) */
						g_mapped_file_unref(mf);
						gchar *mime = detect_mime_type(original_filename, data, len);
						gint64 new_id = db_attachment_add(conversation_id, original_filename,
						                                  existing->stored_path, (gint64)len,
						                                  mime, hash, source_type ? source_type : "local");
						g_free(mime);
						g_free(hash);
						db_free_attachment_info(existing);
						if (new_id > 0)
							return db_attachment_get(new_id);
						g_set_error(error, AI_ATTACHMENT_ERROR, AI_ATTACHMENT_ERROR_IO, "Failed to register attachment record");
						return NULL;
					}
					g_mapped_file_unref(mf);
				}
			}
		}
		db_free_attachment_info(existing);
	}

	/* 4. Not a duplicate: store copy in attachments directory */
	const gchar *storage_dir = ai_sidekick_attachment_get_dir();
	gchar *safe_name = sanitize_filename(original_filename);
	gint64 now_ms = g_get_real_time() / 1000;
	gchar hash_prefix[9];
	g_strlcpy(hash_prefix, hash, sizeof(hash_prefix));

	gchar *stored_name = g_strdup_printf("%lld_%s_%s", (long long)now_ms, hash_prefix, safe_name);
	gchar *stored_path = g_build_filename(storage_dir, stored_name, NULL);
	g_free(safe_name);
	g_free(stored_name);

	GError *io_err = NULL;
	if (!g_file_set_contents(stored_path, (const gchar *)data, (gssize)len, &io_err))
	{
		g_propagate_error(error, io_err);
		g_free(stored_path);
		g_free(hash);
		return NULL;
	}

	gchar *mime = detect_mime_type(original_filename, data, len);
	gint64 new_id = db_attachment_add(conversation_id, original_filename,
	                                  stored_path, (gint64)len, mime, hash,
	                                  source_type ? source_type : "local");
	g_free(mime);
	g_free(stored_path);
	g_free(hash);

	if (new_id <= 0)
	{
		g_set_error(error, AI_ATTACHMENT_ERROR, AI_ATTACHMENT_ERROR_IO, "Failed to insert attachment record into database");
		return NULL;
	}
	return db_attachment_get(new_id);
}

AIAttachmentInfo *ai_sidekick_attachment_store_local_file(gint64 conversation_id,
	const gchar *source_path,
	GError **error)
{
	if (!source_path || !*source_path)
	{
		g_set_error(error, AI_ATTACHMENT_ERROR, AI_ATTACHMENT_ERROR_IO, "No source file path specified");
		return NULL;
	}

	GStatBuf st;
	if (g_stat(source_path, &st) != 0)
	{
		g_set_error(error, AI_ATTACHMENT_ERROR, AI_ATTACHMENT_ERROR_NOT_FOUND,
		            "Source file does not exist: %s", source_path);
		return NULL;
	}
	if (st.st_size > AI_ATTACHMENT_MAX_SIZE)
	{
		g_set_error(error, AI_ATTACHMENT_ERROR, AI_ATTACHMENT_ERROR_TOO_LARGE,
		            "File is too large to attach (%.1f MB, the limit is %d MB): %s",
		            st.st_size / (1024.0 * 1024.0), AI_ATTACHMENT_MAX_SIZE / (1024 * 1024), source_path);
		return NULL;
	}

	gchar *hash = ai_sidekick_attachment_compute_file_md5(source_path, error);
	if (!hash)
		return NULL;

	gchar *original_filename = g_path_get_basename(source_path);

	/* 1. Duplicate check in active conversation: ignore new file and reuse existing */
	GList *conv_matches = db_attachment_find_all_by_hash_and_conversation(hash, conversation_id);
	for (GList *iter = conv_matches; iter != NULL; iter = iter->next)
	{
		AIAttachmentInfo *cand = (AIAttachmentInfo *)iter->data;
		if (g_file_test(cand->stored_path, G_FILE_TEST_EXISTS) &&
		    ai_sidekick_attachment_files_identical(source_path, cand->stored_path))
		{
			conv_matches = g_list_remove(conv_matches, cand);
			db_free_attachment_list(conv_matches);
			g_free(original_filename);
			g_free(hash);
			return cand;
		}
	}
	db_free_attachment_list(conv_matches);

	/* 2. Cross-conversation storage deduplication */
	AIAttachmentInfo *existing = db_attachment_find_by_hash(hash);
	if (existing)
	{
		if (g_file_test(existing->stored_path, G_FILE_TEST_EXISTS) &&
		    ai_sidekick_attachment_files_identical(source_path, existing->stored_path))
		{
			/* Content matches byte-by-byte: reuse existing stored_path */
			gchar *mime = detect_mime_type(original_filename, NULL, 0);
			gint64 new_id = db_attachment_add(conversation_id, original_filename,
			                                  existing->stored_path, (gint64)st.st_size,
			                                  mime, hash, "local");
			g_free(mime);
			g_free(original_filename);
			g_free(hash);
			db_free_attachment_info(existing);
			if (new_id > 0)
				return db_attachment_get(new_id);
			g_set_error(error, AI_ATTACHMENT_ERROR, AI_ATTACHMENT_ERROR_IO, "Failed to save attachment reference");
			return NULL;
		}
		db_free_attachment_info(existing);
	}

	/* Copy to storage directory */
	const gchar *storage_dir = ai_sidekick_attachment_get_dir();
	gchar *safe_name = sanitize_filename(original_filename);
	gint64 now_ms = g_get_real_time() / 1000;
	gchar hash_prefix[9];
	g_strlcpy(hash_prefix, hash, sizeof(hash_prefix));

	gchar *dest_name = g_strdup_printf("%lld_%s_%s", (long long)now_ms, hash_prefix, safe_name);
	gchar *dest_path = g_build_filename(storage_dir, dest_name, NULL);
	g_free(safe_name);
	g_free(dest_name);

	GFile *src_gf = g_file_new_for_path(source_path);
	GFile *dst_gf = g_file_new_for_path(dest_path);
	GError *copy_err = NULL;
	gboolean copied = g_file_copy(src_gf, dst_gf, G_FILE_COPY_OVERWRITE, NULL, NULL, NULL, &copy_err);
	g_object_unref(src_gf);
	g_object_unref(dst_gf);

	if (!copied)
	{
		g_propagate_error(error, copy_err);
		g_free(dest_path);
		g_free(original_filename);
		g_free(hash);
		return NULL;
	}

	gchar *mime = detect_mime_type(original_filename, NULL, 0);
	gint64 new_id = db_attachment_add(conversation_id, original_filename,
	                                  dest_path, (gint64)st.st_size,
	                                  mime, hash, "local");
	g_free(mime);
	g_free(original_filename);
	g_free(dest_path);
	g_free(hash);

	if (new_id <= 0)
	{
		g_set_error(error, AI_ATTACHMENT_ERROR, AI_ATTACHMENT_ERROR_IO, "Failed to insert attachment record into database");
		return NULL;
	}
	return db_attachment_get(new_id);
}

AIAttachmentInfo *ai_sidekick_attachment_store_url_sync(gint64 conversation_id,
	const gchar *url,
	SoupSession *session,
	GError **error)
{
	if (!url || !*url)
	{
		g_set_error(error, AI_ATTACHMENT_ERROR, AI_ATTACHMENT_ERROR_INVALID_URL, "No URL specified");
		return NULL;
	}

	if (!g_str_has_prefix(url, "http://") && !g_str_has_prefix(url, "https://"))
	{
		g_set_error(error, AI_ATTACHMENT_ERROR, AI_ATTACHMENT_ERROR_INVALID_URL, "URL must begin with http:// or https://");
		return NULL;
	}

	SoupSession *eff_session = session;
	gboolean own_session = FALSE;
	if (!eff_session)
	{
		eff_session = soup_session_new();
		own_session = TRUE;
	}

	SoupMessage *msg = soup_message_new("GET", url);
	if (!msg)
	{
		if (own_session)
			g_object_unref(eff_session);
		g_set_error(error, AI_ATTACHMENT_ERROR, AI_ATTACHMENT_ERROR_INVALID_URL, "Failed to create request for URL: %s", url);
		return NULL;
	}

	/* Read the body as a stream, up to the size limit */
	GError *net_err = NULL;
	GInputStream *stream = soup_session_send(eff_session, msg, NULL, &net_err);
	guint status_code = soup_message_get_status(msg);
	GBytes *bytes = NULL;
	gboolean too_large = FALSE;

	if (stream && !net_err && status_code >= 200 && status_code < 300)
	{
		GByteArray *buf = g_byte_array_new();
		guint8 chunk[16384];
		gssize n;

		while ((n = g_input_stream_read(stream, chunk, sizeof chunk, NULL, &net_err)) > 0)
		{
			if (buf->len + (gsize)n > AI_ATTACHMENT_MAX_SIZE)
			{
				too_large = TRUE;
				break;
			}
			g_byte_array_append(buf, chunk, (guint)n);
		}
		bytes = g_byte_array_free_to_bytes(buf);
	}
	if (stream)
	{
		g_input_stream_close(stream, NULL, NULL);
		g_object_unref(stream);
	}

	if (own_session)
		g_object_unref(eff_session);
	g_object_unref(msg);

	if (net_err)
	{
		g_propagate_error(error, net_err);
		if (bytes)
			g_bytes_unref(bytes);
		return NULL;
	}

	if (too_large)
	{
		g_set_error(error, AI_ATTACHMENT_ERROR, AI_ATTACHMENT_ERROR_TOO_LARGE,
		            "The file at %s is larger than the limit of %d MB", url, AI_ATTACHMENT_MAX_SIZE / (1024 * 1024));
		g_bytes_unref(bytes);
		return NULL;
	}

	if (status_code < 200 || status_code >= 300)
	{
		g_set_error(error, AI_ATTACHMENT_ERROR, AI_ATTACHMENT_ERROR_DOWNLOAD,
		            "Server returned HTTP status code %u while downloading %s", status_code, url);
		if (bytes)
			g_bytes_unref(bytes);
		return NULL;
	}

	if (!bytes)
	{
		g_set_error(error, AI_ATTACHMENT_ERROR, AI_ATTACHMENT_ERROR_DOWNLOAD, "Empty response received from URL");
		return NULL;
	}

	/* Derive filename from URL path */
	gchar *filename = NULL;
	GUri *guri = g_uri_parse(url, G_URI_FLAGS_NONE, NULL);
	if (guri)
	{
		const gchar *path = g_uri_get_path(guri);
		if (path && *path)
		{
			gchar *base = g_path_get_basename(path);
			if (base && strcmp(base, "/") != 0 && *base)
				filename = base;
			else
				g_free(base);
		}
		g_uri_unref(guri);
	}
	if (!filename)
		filename = g_strdup("downloaded_file.txt");

	gsize data_len = 0;
	const guchar *data = g_bytes_get_data(bytes, &data_len);
	AIAttachmentInfo *att = ai_sidekick_attachment_store_data(conversation_id, filename, data, data_len, "url", error);

	g_free(filename);
	g_bytes_unref(bytes);
	return att;
}

gchar *ai_sidekick_attachment_create_readonly_temp_copy(const AIAttachmentInfo *att, GError **error)
{
	if (!att || !att->stored_path)
	{
		g_set_error(error, AI_ATTACHMENT_ERROR, AI_ATTACHMENT_ERROR_NOT_FOUND, "Attachment information is missing");
		return NULL;
	}

	if (!g_file_test(att->stored_path, G_FILE_TEST_EXISTS))
	{
		g_set_error(error, AI_ATTACHMENT_ERROR, AI_ATTACHMENT_ERROR_NOT_FOUND,
		            "Stored file not found on disk: %s", att->stored_path);
		return NULL;
	}

	/* In the user's own runtime directory: a fixed directory in /tmp may
	 * belong to another user of the machine */
	gchar *tmp_base = g_build_filename(g_get_user_runtime_dir(), "ai_sidekick_preview", NULL);
	g_mkdir_with_parents(tmp_base, 0700);

	/* The name must not lead out of the directory */
	gchar *base_name = g_path_get_basename(att->original_filename ? att->original_filename : "");
	if (!*base_name || strcmp(base_name, ".") == 0 || strcmp(base_name, "..") == 0 ||
	    strcmp(base_name, G_DIR_SEPARATOR_S) == 0)
	{
		g_free(base_name);
		base_name = g_strdup("preview.txt");
	}
	gchar *sub = g_strdup_printf("%u_%s", (guint)g_random_int(), base_name);
	gchar *temp_path = g_build_filename(tmp_base, sub, NULL);
	g_free(base_name);
	g_free(tmp_base);
	g_free(sub);

	/* Copy stored file to temp path */
	GFile *src = g_file_new_for_path(att->stored_path);
	GFile *dst = g_file_new_for_path(temp_path);
	GError *copy_err = NULL;
	gboolean ok = g_file_copy(src, dst, G_FILE_COPY_OVERWRITE, NULL, NULL, NULL, &copy_err);
	g_object_unref(src);
	g_object_unref(dst);

	if (!ok)
	{
		g_propagate_error(error, copy_err);
		g_free(temp_path);
		return NULL;
	}

	/* Read-only for the user only (0400), to protect file integrity */
	g_chmod(temp_path, S_IRUSR);

	return temp_path;
}

gboolean ai_sidekick_attachment_open_file(const AIAttachmentInfo *att, GError **error)
{
	gchar *readonly_temp = ai_sidekick_attachment_create_readonly_temp_copy(att, error);
	if (!readonly_temp)
		return FALSE;

	gboolean opened = FALSE;

#if defined(GEANY_VERSION)
	/* Check if file is text/code so Geany can open it in a read-only tab */
	gchar *content = NULL;
	gsize len = 0;
	if (g_file_get_contents(readonly_temp, &content, &len, NULL))
	{
		if (g_utf8_validate(content, (len > 4096 ? 4096 : len), NULL))
		{
			GeanyDocument *doc = document_open_file(readonly_temp, TRUE, NULL, NULL);
			if (doc)
				opened = TRUE;
		}
		g_free(content);
	}
#endif

	if (!opened)
	{
		/* Open with system default viewer via URI */
		gchar *uri = g_filename_to_uri(readonly_temp, NULL, NULL);
		if (uri)
		{
			opened = g_app_info_launch_default_for_uri(uri, NULL, error);
			g_free(uri);
		}
	}

	g_free(readonly_temp);
	return opened;
}

gboolean ai_sidekick_attachment_delete(gint64 attachment_id, GError **error)
{
	if (attachment_id <= 0)
	{
		g_set_error(error, AI_ATTACHMENT_ERROR, AI_ATTACHMENT_ERROR_NOT_FOUND, "Invalid attachment ID");
		return FALSE;
	}

	AIAttachmentInfo *att = db_attachment_get(attachment_id);
	if (!att)
	{
		g_set_error(error, AI_ATTACHMENT_ERROR, AI_ATTACHMENT_ERROR_NOT_FOUND, "Attachment record not found");
		return FALSE;
	}

	/* Constraint: already-used files cannot be removed */
	if (att->message_id > 0)
	{
		g_set_error(error, AI_ATTACHMENT_ERROR, AI_ATTACHMENT_ERROR_USED_CANNOT_DELETE,
		            "Cannot remove attachment '%s': already used in conversation history",
		            att->original_filename ? att->original_filename : "");
		db_free_attachment_info(att);
		return FALSE;
	}

	/* Check if other attachments share the same physical file */
	gboolean is_shared = db_attachment_is_path_shared(att->stored_path, att->id);

	if (!is_shared && att->stored_path && g_file_test(att->stored_path, G_FILE_TEST_EXISTS))
	{
		/* Not referenced by any other attachment: remove physical file */
		g_unlink(att->stored_path);
	}

	gchar *path = g_strdup(att->stored_path);
	db_free_attachment_info(att);

	gboolean deleted = db_attachment_delete(attachment_id);
	g_free(path);
	return deleted;
}

GList *ai_sidekick_attachment_parse_ids(const gchar *attach_list)
{
	GList *ids = NULL;
	const gchar *p = attach_list;

	while (p && *p)
	{
		if (g_ascii_isdigit(*p))
		{
			gchar *end;
			gint64 val = g_ascii_strtoll(p, &end, 10);
			if (val > 0)
				ids = g_list_prepend(ids, GINT_TO_POINTER((gint)val));
			p = end;
		}
		else
			p++;
	}
	return g_list_reverse(ids);
}

gchar *ai_sidekick_attachment_format_for_attach_list(const gchar *attach_list)
{
	GList *ids = ai_sidekick_attachment_parse_ids(attach_list);
	gchar *formatted = ai_sidekick_attachment_format_for_prompt(ids);

	g_list_free(ids);
	return formatted;
}

gchar *ai_sidekick_attachment_format_for_message(gint64 message_id)
{
	AIMessageInfo *msg = db_message_get(message_id);
	gchar *formatted = msg ? ai_sidekick_attachment_format_for_attach_list(msg->attach_list) : NULL;

	db_free_message_info(msg);
	return formatted;
}

gchar *ai_sidekick_attachment_format_for_prompt(GList *attachment_ids)
{
	if (!attachment_ids)
		return NULL;

	GString *sb = g_string_new("");
	guint count = 0;

	for (GList *iter = attachment_ids; iter != NULL; iter = iter->next)
	{
		gint64 att_id = GPOINTER_TO_INT(iter->data);

		AIAttachmentInfo *att = db_attachment_get(att_id);
		if (!att)
			continue;

		count++;
		gchar *content = NULL;
		gsize len = 0;
		gboolean is_text = FALSE;

		if (att->stored_path && g_file_get_contents(att->stored_path, &content, &len, NULL))
		{
			if (g_utf8_validate(content, len, NULL))
				is_text = TRUE;
		}

		g_string_append_printf(sb, "📄 **%s** (%s, %lld %s)\n",
		                       att->original_filename ? att->original_filename : "attachment",
		                       att->mime_type ? att->mime_type : "application/octet-stream",
		                       (long long)(is_text ? len : (gsize)att->file_size),
		                       is_text ? "chars" : "bytes");

		if (is_text && content)
		{
			g_string_append(sb, "```\n");
			g_string_append(sb, content);
			if (len > 0 && content[len - 1] != '\n')
				g_string_append_c(sb, '\n');
			g_string_append(sb, "```\n\n");
		}
		else
		{
			g_string_append(sb, "[Binary file attached: non-text content not directly printable in prompt]\n\n");
		}

		g_free(content);
		db_free_attachment_info(att);
	}

	if (count == 0)
	{
		g_string_free(sb, TRUE);
		return NULL;
	}

	GString *header = g_string_new("\n\n--- ATTACHED FILES ---\n");
	g_string_append_printf(header, "The user has attached %u file(s) to this message:\n\n", count);
	g_string_append(header, sb->str);
	g_string_append(header, "--- END ATTACHED FILES ---\n");
	g_string_append(header, "Please consider the content of these files when responding to the user's message.\n\n");

	g_string_free(sb, TRUE);
	return g_string_free(header, FALSE);
}
