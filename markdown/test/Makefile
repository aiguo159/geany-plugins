# Makefile for the Markdown plugin tests
#
#   make check     build and run all tests
#   make           build the tests
#   make clean     remove the test executables
#
# Most tests link the peg-markdown library of a plugin build.  It is looked
# up in the source tree and in ../../../bld-geany-plugins (out-of-tree
# build); set PEG_LIB to use another one.

CC     = gcc
SRC    = ../src
PEG    = ../peg-markdown

CFLAGS = -Wall -Wextra -g $(shell pkg-config --cflags glib-2.0)
LIBS   = $(shell pkg-config --libs glib-2.0)
INC    = -I$(SRC) -I$(PEG)

PEG_LIB ?= $(firstword $(wildcard \
	$(PEG)/.libs/libpegmarkdown.a \
	../../../bld-geany-plugins/markdown/peg-markdown/.libs/libpegmarkdown.a))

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
# md_render_html() with the Markdown parser
RENDER_TESTS = test_md_render

TESTS = $(HTML_TESTS) $(PEG_TESTS) $(PRE_TESTS) $(RENDER_TESTS)

.PHONY: all check clean peg-lib

all: $(TESTS)

check: all
	@status=0; \
	for t in $(TESTS); do \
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

$(RENDER_TESTS): %: %.c $(SRC_RENDER) $(HDR_RENDER) $(PEG_LIB) | peg-lib
	$(CC) $(CFLAGS) $(INC) -DMD_PARSER_PEG -o $@ $< $(SRC_RENDER) $(PEG_LIB) $(LIBS)

clean:
	rm -f $(TESTS) $(addsuffix .log,$(TESTS))
