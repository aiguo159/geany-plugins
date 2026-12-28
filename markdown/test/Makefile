# Makefile for the Markdown plugin tests
#
#   make check     build and run all tests
#   make           build the tests
#   make clean     remove the test executables
#
# The Markdown tests link the cmark-gfm library of a plugin build, found in
# the source tree or in ../../../bld-geany-plugins (out-of-tree build); set
# CMARK_LIB to use another one.
#
# peg-markdown (configure --enable-peg-markdown) is kept for reference only:
# it is not maintained nor tested, and its tests are not part of 'all' and
# 'check' (they may fail).  They can still be built by hand:
#   make check-peg PEG_LIB=<build>/markdown/peg-markdown/.libs/libpegmarkdown.a

CC     = gcc
SRC    = ../src
PEG    = ../peg-markdown
CMARK  = ../cmark-gfm

CFLAGS = -Wall -Wextra -g $(shell pkg-config --cflags glib-2.0)
LIBS   = $(shell pkg-config --libs glib-2.0)
INC    = -I$(SRC)

CMARK_LIB ?= $(firstword $(wildcard \
	$(CMARK)/.libs/libcmarkgfm.a \
	../../../bld-geany-plugins/markdown/cmark-gfm/.libs/libcmarkgfm.a))
CMARK_INC = -I$(CMARK)/config -I$(CMARK)/src -I$(CMARK)/extensions
PEG_LIB ?=
PEG_INC = -I$(PEG)

SRC_RENDER = $(SRC)/md_render.c $(SRC)/math_protect.c $(SRC)/html_post_processor.c \
	$(SRC)/table_processor.c $(SRC)/footnote_processor.c
HDR_RENDER = $(SRC)/md_render.h $(SRC)/math_protect.h
SRC_HTML = $(SRC)/html_post_processor.c
SRC_PRE  = $(SRC)/table_processor.c $(SRC)/footnote_processor.c
HDR_HTML = $(SRC)/html_post_processor.h
HDR_PRE  = $(SRC)/table_processor.h $(SRC)/footnote_processor.h

# html_post_processor only
HTML_TESTS = test_anchor_ids test_heading_anchor_ids
# peg-markdown only (not run, see above)
PEG_LIB_TESTS = test_markdown_fixes test_index_feature
# peg-markdown + table/footnote pre-processing (not run)
PEG_PRE_TESTS = test_source_lines test_preprocess
PEG_TESTS = $(PEG_LIB_TESTS) $(PEG_PRE_TESTS) test_md_render_peg

TESTS = $(HTML_TESTS)
# md_render_html() with cmark-gfm
ifneq ($(CMARK_LIB),)
TESTS += test_md_render
endif
# The web view layer of the preview with WebKitGTK, or on Windows (MSYS2) with
# WebView2 (needs a display; on Windows the desktop, which SSH sessions don't
# have)
DISPLAY_TESTS = test_md_webview
ifneq ($(MSYSTEM),)
SRC_WEBVIEW = $(SRC)/md_webview_webview2.c $(SRC)/md_webview_common.c
WEBVIEW_CFLAGS = -I$(SRC)/mingw $(shell pkg-config --cflags gtk+-3.0)
WEBVIEW_LIBS = $(shell pkg-config --libs gtk+-3.0) -lole32
TESTS += $(DISPLAY_TESTS)
HAVE_DISPLAY = [ -z "$$SSH_CONNECTION" ]
else
WEBKIT_PKG = $(firstword $(shell pkg-config --exists webkit2gtk-4.1 && echo webkit2gtk-4.1) \
	$(shell pkg-config --exists webkit2gtk-4.0 && echo webkit2gtk-4.0))
SRC_WEBVIEW = $(SRC)/md_webview_webkit.c $(SRC)/md_webview_common.c
WEBVIEW_CFLAGS = $(shell pkg-config --cflags gtk+-3.0 $(WEBKIT_PKG))
WEBVIEW_LIBS = $(shell pkg-config --libs gtk+-3.0 $(WEBKIT_PKG))
ifneq ($(WEBKIT_PKG),)
TESTS += $(DISPLAY_TESTS)
endif
HAVE_DISPLAY = [ -n "$$DISPLAY$$WAYLAND_DISPLAY" ]
endif

# Run the tests $(1)
define run_tests
	status=0; \
	for t in $(1); do \
		case " $(DISPLAY_TESTS) " in *" $$t "*) \
			if ! $(HAVE_DISPLAY); then \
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
endef

.PHONY: all check check-peg clean peg-lib

all: $(TESTS)

check: all
	@$(call run_tests,$(TESTS))

check-peg: $(PEG_TESTS)
	@$(call run_tests,$(PEG_TESTS))

peg-lib:
	@test -n "$(PEG_LIB)" || { echo "set PEG_LIB to the peg-markdown library of an --enable-peg-markdown build" >&2; exit 1; }

$(HTML_TESTS): %: %.c $(SRC_HTML) $(HDR_HTML)
	$(CC) $(CFLAGS) $(INC) -o $@ $< $(SRC_HTML) $(LIBS)

test_md_render: test_md_render.c $(SRC_RENDER) $(HDR_RENDER) $(CMARK_LIB)
	$(CC) $(CFLAGS) $(INC) $(CMARK_INC) -DMD_PARSER_CMARK_GFM -o $@ $< $(SRC_RENDER) $(CMARK_LIB) $(LIBS)

test_md_webview: test_md_webview.c $(SRC_WEBVIEW) $(SRC)/md_webview.h
	$(CC) $(CFLAGS) -Wno-unused-parameter $(INC) $(WEBVIEW_CFLAGS) -o $@ $< \
		$(SRC_WEBVIEW) $(WEBVIEW_LIBS)

# The peg-markdown tests (not maintained); relinked when the library is rebuilt
$(PEG_LIB_TESTS): %: %.c $(PEG_LIB) | peg-lib
	$(CC) $(CFLAGS) $(INC) $(PEG_INC) -DFULL_PRICE -o $@ $< $(PEG_LIB) $(LIBS)

$(PEG_PRE_TESTS): %: %.c $(SRC_PRE) $(HDR_PRE) $(PEG_LIB) | peg-lib
	$(CC) $(CFLAGS) $(INC) $(PEG_INC) -DFULL_PRICE -o $@ $< $(SRC_PRE) $(PEG_LIB) $(LIBS)

test_md_render_peg: test_md_render.c $(SRC_RENDER) $(HDR_RENDER) $(PEG_LIB) | peg-lib
	$(CC) $(CFLAGS) $(INC) $(PEG_INC) -DMD_PARSER_PEG -o $@ $< $(SRC_RENDER) $(PEG_LIB) $(LIBS)

ALL_TESTS = $(HTML_TESTS) test_md_render $(DISPLAY_TESTS) $(PEG_TESTS)

clean:
	rm -f $(ALL_TESTS) $(addsuffix .log,$(ALL_TESTS))
