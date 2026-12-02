# Makefile for the Markdown plugin tests
#
#   make check     build and run all tests
#   make           build the tests
#   make clean     remove the test executables
#
# The Markdown tests link the Markdown parser library of a plugin build:
# cmark-gfm (the default parser) and peg-markdown (--enable-peg-markdown),
# each if it was built.  They are looked up in the source tree and in
# ../../../bld-geany-plugins (out-of-tree build); set CMARK_LIB and PEG_LIB
# to use others.  The peg-markdown tests are of the fallback parser.

CC     = gcc
SRC    = ../src
PEG    = ../peg-markdown
CMARK  = ../cmark-gfm

CFLAGS = -Wall -Wextra -g $(shell pkg-config --cflags glib-2.0)
LIBS   = $(shell pkg-config --libs glib-2.0)
INC    = -I$(SRC) -I$(PEG)

PEG_LIB ?= $(firstword $(wildcard \
	$(PEG)/.libs/libpegmarkdown.a \
	../../../bld-geany-plugins/markdown/peg-markdown/.libs/libpegmarkdown.a))
CMARK_LIB ?= $(firstword $(wildcard \
	$(CMARK)/.libs/libcmarkgfm.a \
	../../../bld-geany-plugins/markdown/cmark-gfm/.libs/libcmarkgfm.a))
CMARK_INC = -I$(CMARK)/config -I$(CMARK)/src -I$(CMARK)/extensions

SRC_RENDER = $(SRC)/md_render.c $(SRC)/math_protect.c $(SRC)/html_post_processor.c \
	$(SRC)/table_processor.c $(SRC)/footnote_processor.c
HDR_RENDER = $(SRC)/md_render.h $(SRC)/math_protect.h
SRC_HTML = $(SRC)/html_post_processor.c
SRC_PRE  = $(SRC)/table_processor.c $(SRC)/footnote_processor.c
HDR_HTML = $(SRC)/html_post_processor.h
HDR_PRE  = $(SRC)/table_processor.h $(SRC)/footnote_processor.h

# html_post_processor only
HTML_TESTS = test_anchor_ids test_heading_anchor_ids
# peg-markdown only
PEG_TESTS  = test_markdown_fixes test_index_feature
# peg-markdown + table/footnote pre-processing
PRE_TESTS  = test_source_lines test_preprocess
# md_render_html() with cmark-gfm, and with peg-markdown

TESTS = $(HTML_TESTS)
ifneq ($(CMARK_LIB),)
TESTS += test_md_render
endif
ifneq ($(PEG_LIB),)
TESTS += $(PEG_TESTS) $(PRE_TESTS) test_md_render_peg
endif
# The web view layer of the preview with WebKitGTK (needs a display)
WEBKIT_PKG = $(firstword $(shell pkg-config --exists webkit2gtk-4.1 && echo webkit2gtk-4.1) \
	$(shell pkg-config --exists webkit2gtk-4.0 && echo webkit2gtk-4.0))
DISPLAY_TESTS = test_md_webview
ifneq ($(WEBKIT_PKG),)
TESTS += $(DISPLAY_TESTS)
endif

.PHONY: all check clean peg-lib

all: $(TESTS)

check: all
	@status=0; \
	for t in $(TESTS); do \
		case " $(DISPLAY_TESTS) " in *" $$t "*) \
			if [ -z "$$DISPLAY" ] && [ -z "$$WAYLAND_DISPLAY" ]; then \
				echo "SKIP: $$t (no display)"; continue; \
			fi;; \
		esac; \
		if ./$$t > $$t.log 2>&1; then \
			echo "PASS: $$t"; \
		else \
			echo "FAIL: $$t (see $$t.log)"; status=1; \
		fi; \
	done; \
	exit $$status

peg-lib:
	@test -n "$(PEG_LIB)" || { echo "peg-markdown library not found: build the plugin or set PEG_LIB" >&2; exit 1; }

$(HTML_TESTS): %: %.c $(SRC_HTML) $(HDR_HTML)
	$(CC) $(CFLAGS) $(INC) -o $@ $< $(SRC_HTML) $(LIBS)

# The tests are relinked when the library is rebuilt
$(PEG_TESTS): %: %.c $(PEG_LIB) | peg-lib
	$(CC) $(CFLAGS) $(INC) -DFULL_PRICE -o $@ $< $(PEG_LIB) $(LIBS)

$(PRE_TESTS): %: %.c $(SRC_PRE) $(HDR_PRE) $(PEG_LIB) | peg-lib
	$(CC) $(CFLAGS) $(INC) -DFULL_PRICE -o $@ $< $(SRC_PRE) $(PEG_LIB) $(LIBS)

test_md_render: test_md_render.c $(SRC_RENDER) $(HDR_RENDER) $(CMARK_LIB)
	$(CC) $(CFLAGS) $(INC) $(CMARK_INC) -DMD_PARSER_CMARK_GFM -o $@ $< $(SRC_RENDER) $(CMARK_LIB) $(LIBS)

test_md_render_peg: test_md_render.c $(SRC_RENDER) $(HDR_RENDER) $(PEG_LIB) | peg-lib
	$(CC) $(CFLAGS) $(INC) -DMD_PARSER_PEG -o $@ $< $(SRC_RENDER) $(PEG_LIB) $(LIBS)

test_md_webview: test_md_webview.c $(SRC)/md_webview_webkit.c $(SRC)/md_webview_common.c $(SRC)/md_webview.h
	$(CC) $(CFLAGS) -Wno-unused-parameter $(INC) $(shell pkg-config --cflags gtk+-3.0 $(WEBKIT_PKG)) -o $@ $< \
		$(SRC)/md_webview_webkit.c $(SRC)/md_webview_common.c \
		$(shell pkg-config --libs gtk+-3.0 $(WEBKIT_PKG))

ALL_TESTS = $(HTML_TESTS) $(PEG_TESTS) $(PRE_TESTS) test_md_render test_md_render_peg $(DISPLAY_TESTS)

clean:
	rm -f $(ALL_TESTS) $(addsuffix .log,$(ALL_TESTS))
