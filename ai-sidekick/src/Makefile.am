include $(top_srcdir)/build/vars.build.mk
plugin = ai_sidekick

geanyplugins_LTLIBRARIES = ai_sidekick.la ai_sidekick_webkit.la

ai_sidekick_webkit_la_SOURCES = ai_sidekick_webkit.c
ai_sidekick_webkit_la_CFLAGS = $(AM_CFLAGS) $(WEBHELPER_CFLAGS)
ai_sidekick_webkit_la_LIBADD = $(COMMONLIBS) $(WEBHELPER_LIBS)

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
	$(AI_SIDEKICK_CFLAGS) \
	$(MARKDOWN_CFLAGS)
ai_sidekick_la_LIBADD = \
	$(COMMONLIBS) \
	$(AI_SIDEKICK_LIBS) \
	$(MARKDOWN_LIBS) \
	-lsqlite3

# AI-Sidekick always renders with the bundled peg-markdown library, for which
# the shared Markdown pre-processing is written: libmarkdown (Discount), which
# the Markdown plugin may use instead, renders e.g. no fenced code blocks.
# The Markdown plugin then does not build peg-markdown, so build it here.
PEG_MARKDOWN_LA = $(top_builddir)/markdown/peg-markdown/libpegmarkdown.la
ai_sidekick_la_CFLAGS += -DMD_PARSER_PEG -I$(top_srcdir)/markdown/peg-markdown
ai_sidekick_la_LIBADD += $(PEG_MARKDOWN_LA)

$(PEG_MARKDOWN_LA):
	cd $(top_builddir)/markdown/peg-markdown && $(MAKE) $(AM_MAKEFLAGS) libpegmarkdown.la

include $(top_srcdir)/build/cppcheck.mk


