include $(top_srcdir)/build/vars.build.mk
plugin = ai_sidekick

geanyplugins_LTLIBRARIES = ai_sidekick.la

# The optional rich preview module (WebKitGTK), loaded on demand: the
# plugin itself uses no WebKit
if AI_SIDEKICK_WEBKIT
geanyplugins_LTLIBRARIES += ai_sidekick_webkit.la
endif
ai_sidekick_webkit_la_SOURCES = ai_sidekick_webkit.c
ai_sidekick_webkit_la_CFLAGS = $(AM_CFLAGS) $(AI_SIDEKICK_WEBKIT_CFLAGS)
ai_sidekick_webkit_la_LIBADD = $(COMMONLIBS) $(AI_SIDEKICK_WEBKIT_LIBS)

ai_sidekick_la_SOURCES = \
	ai_sidekick.c \
	ai_sidekick.h \
	ai_sidekick_pref.c \
	ai_sidekick_pref.h \
	ai_sidekick_provider.c \
	ai_sidekick_provider.h \
	ai_sidekick_render.c \
	ai_sidekick_render.h \
	ai_sidekick_ai.c \
	ai_sidekick_ai.h \
	ai_sidekick_chat.c \
	ai_sidekick_chat.h \
	ai_sidekick_viewer.h \
	ai_sidekick_viewer_gtk.c \
	ai_sidekick_viewer_gtk.h \
	ai_sidekick_export.c \
	ai_sidekick_export.h \
	ai_sidekick_db.c \
	ai_sidekick_db.h \
	ai_sidekick_attachment.c \
	ai_sidekick_attachment.h \
	ai_sidekick_history.c \
	ai_sidekick_history.h \
	../../markdown/src/table_processor.c \
	../../markdown/src/footnote_processor.c \
	../../markdown/src/html_post_processor.c \
	../../markdown/src/math_protect.c \
	../../markdown/src/md_render.c
ai_sidekick_la_CPPFLAGS = \
	$(AM_CPPFLAGS) \
	-DGEANY_VERSION=\"$(GEANY_VERSION)\" \
	-DG_LOG_DOMAIN=\"AI-Sidekick\" \
	-I$(top_srcdir)/markdown/src
ai_sidekick_la_CFLAGS = \
	$(AM_CFLAGS) \
	$(AI_SIDEKICK_CFLAGS)
ai_sidekick_la_LIBADD = \
	$(COMMONLIBS) \
	$(AI_SIDEKICK_LIBS)

# The Markdown parser of the Markdown plugin (see build/markdown.m4), built
# here when that plugin is not (e.g. on Windows without WebKitGTK)
if MARKDOWN_PEG_MARKDOWN
MD_PARSER_DIR = $(top_builddir)/markdown/peg-markdown
MD_PARSER_LIB = libpegmarkdown.la
ai_sidekick_la_CFLAGS += -DMD_PARSER_PEG -I$(top_srcdir)/markdown/peg-markdown
else
MD_PARSER_DIR = $(top_builddir)/markdown/cmark-gfm
MD_PARSER_LIB = libcmarkgfm.la
ai_sidekick_la_CFLAGS += -DMD_PARSER_CMARK_GFM \
	-I$(top_srcdir)/markdown/cmark-gfm/config \
	-I$(top_srcdir)/markdown/cmark-gfm/src \
	-I$(top_srcdir)/markdown/cmark-gfm/extensions
endif
ai_sidekick_la_LIBADD += $(MD_PARSER_DIR)/$(MD_PARSER_LIB)

$(MD_PARSER_DIR)/$(MD_PARSER_LIB):
	cd $(MD_PARSER_DIR) && $(MAKE) $(AM_MAKEFLAGS) $(MD_PARSER_LIB)

include $(top_srcdir)/build/cppcheck.mk


