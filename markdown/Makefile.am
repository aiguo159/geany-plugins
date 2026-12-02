include $(top_srcdir)/build/vars.auxfiles.mk

SUBDIRS =

if MARKDOWN_PEG_MARKDOWN
SUBDIRS += peg-markdown
else
SUBDIRS += cmark-gfm
endif

SUBDIRS += src docs

plugin = markdown
