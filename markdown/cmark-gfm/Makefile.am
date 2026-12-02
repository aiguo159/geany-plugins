# cmark-gfm (see README): a convenience library linked into the plugins

# Its own config.h (config/), not the one of geany-plugins
AUTOMAKE_OPTIONS = nostdinc

noinst_LTLIBRARIES = libcmarkgfm.la

libcmarkgfm_la_CPPFLAGS = \
	-I$(srcdir)/config \
	-I$(srcdir)/src \
	-I$(srcdir)/extensions
# Third-party code: built without the warnings of the plugins, and hidden
# in the plugin modules
libcmarkgfm_la_CFLAGS = -std=gnu99 -fvisibility=hidden

libcmarkgfm_la_SOURCES = \
	extensions/autolink.c \
	extensions/core-extensions.c \
	extensions/ext_scanners.c \
	extensions/strikethrough.c \
	extensions/table.c \
	extensions/tagfilter.c \
	extensions/tasklist.c \
	src/arena.c \
	src/blocks.c \
	src/buffer.c \
	src/cmark.c \
	src/cmark_ctype.c \
	src/commonmark.c \
	src/footnotes.c \
	src/houdini_href_e.c \
	src/houdini_html_e.c \
	src/houdini_html_u.c \
	src/html.c \
	src/inlines.c \
	src/iterator.c \
	src/latex.c \
	src/linked_list.c \
	src/man.c \
	src/map.c \
	src/node.c \
	src/plaintext.c \
	src/plugin.c \
	src/references.c \
	src/registry.c \
	src/render.c \
	src/scanners.c \
	src/syntax_extension.c \
	src/utf8.c \
	src/xml.c \
	config/cmark-gfm_export.h \
	config/cmark-gfm_version.h \
	config/config.h \
	extensions/autolink.h \
	extensions/cmark-gfm-core-extensions.h \
	extensions/ext_scanners.h \
	extensions/strikethrough.h \
	extensions/table.h \
	extensions/tagfilter.h \
	extensions/tasklist.h \
	src/buffer.h \
	src/case_fold_switch.inc \
	src/chunk.h \
	src/cmark-gfm-extension_api.h \
	src/cmark-gfm.h \
	src/cmark_ctype.h \
	src/entities.inc \
	src/footnotes.h \
	src/houdini.h \
	src/html.h \
	src/inlines.h \
	src/iterator.h \
	src/map.h \
	src/node.h \
	src/parser.h \
	src/plugin.h \
	src/references.h \
	src/registry.h \
	src/render.h \
	src/scanners.h \
	src/syntax_extension.h \
	src/utf8.h

EXTRA_DIST = COPYING README
