include $(top_srcdir)/build/vars.build.mk

plugin = markdown

geanyplugins_LTLIBRARIES = markdown.la

markdown_la_SOURCES = \
	conf.c \
	plugin.c \
	viewer.c \
	markdown-gtk-compat.c \
	table_processor.c \
	footnote_processor.c \
	scroll_sync.c \
	html_post_processor.c \
	math_protect.c \
	md_render.c \
	md_webview_common.c

noinst_HEADERS = \
	conf.h \
	viewer.h \
	markdown-gtk-compat.h \
	table_processor.h \
	footnote_processor.h \
	scroll_sync.h \
	html_post_processor.h \
	math_protect.h \
	md_render.h \
	md_webview.h \
	mingw/EventToken.h


markdown_la_CFLAGS = \
	$(AM_CFLAGS) \
	$(MARKDOWN_CFLAGS) \
	-DMARKDOWN_DOC_DIR=PLUGINDOCDIR \
	-DMARKDOWN_HELP_FILE=\"$(GP_DOCDIR)/$(plugin)/html/help.html\"

markdown_la_CPPFLAGS = $(AM_CPPFLAGS) -DG_LOG_DOMAIN=\"Markdown\"
markdown_la_LIBADD = \
	$(COMMONLIBS) \
	$(MARKDOWN_LIBS)

# The web engine of the preview (see md_webview.h)
if MARKDOWN_WEBVIEW2
markdown_la_SOURCES += md_webview_webview2.c
# mingw/EventToken.h: see there
markdown_la_CFLAGS += -I$(srcdir)/mingw
markdown_la_LIBADD += -lole32
else
markdown_la_SOURCES += md_webview_webkit.c
endif

# The Markdown parser (see build/markdown.m4)
if MARKDOWN_PEG_MARKDOWN
markdown_la_CFLAGS += -DMD_PARSER_PEG -I$(top_srcdir)/markdown/peg-markdown
markdown_la_LIBADD += $(top_builddir)/markdown/peg-markdown/libpegmarkdown.la
else
markdown_la_CFLAGS += -DMD_PARSER_CMARK_GFM \
	-I$(top_srcdir)/markdown/cmark-gfm/config \
	-I$(top_srcdir)/markdown/cmark-gfm/src \
	-I$(top_srcdir)/markdown/cmark-gfm/extensions
markdown_la_LIBADD += $(top_builddir)/markdown/cmark-gfm/libcmarkgfm.la
endif

include $(top_srcdir)/build/cppcheck.mk
