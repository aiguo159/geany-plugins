# Makefile for AI-Sidekick test suites
# Supports out-of-tree builds following the project's build directory layout

CC ?= gcc
CFLAGS ?= -Wall -Wextra -O2
PKG_CONFIG_PATH ?= /opt/lib/pkgconfig

# Source directory containing this Makefile and plugin source
SRCDIR := $(patsubst %/,%,$(dir $(abspath $(lastword $(MAKEFILE_LIST)))))
SRC_PLUGIN_DIR := $(abspath $(SRCDIR)/..)
PROJECT_ROOT := $(abspath $(SRCDIR)/../../..)
GP_BLD ?= $(PROJECT_ROOT)/bld-geany-plugins

# Default out-of-tree build directory follows project convention (bld-geany-plugins)
ifeq ($(wildcard $(GP_BLD)),)
BUILD_DIR ?= $(SRC_PLUGIN_DIR)/test-build
else
BUILD_DIR ?= $(GP_BLD)/ai-sidekick/test-build
endif

GLIB_FLAGS := $(shell PKG_CONFIG_PATH=$(PKG_CONFIG_PATH) pkg-config --cflags --libs glib-2.0 gmodule-2.0 sqlite3)
GEANY_FLAGS := $(shell PKG_CONFIG_PATH=$(PKG_CONFIG_PATH) pkg-config --cflags --libs gtk+-3.0 geany gmodule-2.0 sqlite3 libsoup-3.0 json-glib-1.0)

UNIT_TESTS := \
	unit/test_markdown_features \
	unit/test_mathjax \
	unit/test_db_sessions \
	unit/test_branching \
	unit/test_gtk_viewer_and_export \
	unit/test_attachments

INTEGRATION_TESTS := \
	integration/test_modular_split \
	integration/test_improvements \
	integration/test_provider_switch \
	integration/test_cancel \
	integration/test_theme_switching \
	integration/test_streaming_queue \
	integration/test_rich_viewer_fallback \
	integration/test_multi_provider_management \
	integration/test_chat_history

ALL_TESTS := $(UNIT_TESTS) $(INTEGRATION_TESTS)
ALL_TEST_BINS := $(addprefix $(BUILD_DIR)/,$(ALL_TESTS))

.PHONY: all check test clean $(ALL_TESTS)

all: $(ALL_TEST_BINS)

# Ensure output directories exist
$(BUILD_DIR)/unit $(BUILD_DIR)/integration:
	@mkdir -p $@

# Unit test rules
$(BUILD_DIR)/unit/test_markdown_features: $(SRCDIR)/unit/test_markdown_features.c | $(BUILD_DIR)/unit
	$(CC) $(CFLAGS) $< -o $@ $(GLIB_FLAGS)

$(BUILD_DIR)/unit/test_mathjax: $(SRCDIR)/unit/test_mathjax.c | $(BUILD_DIR)/unit
	$(CC) $(CFLAGS) $< -o $@ $(GLIB_FLAGS)

$(BUILD_DIR)/unit/test_db_sessions: $(SRCDIR)/unit/test_db_sessions.c $(SRC_PLUGIN_DIR)/src/ai_sidekick_db.c | $(BUILD_DIR)/unit
	$(CC) $(CFLAGS) -I$(SRC_PLUGIN_DIR)/src $^ -o $@ $(GLIB_FLAGS)

$(BUILD_DIR)/unit/test_branching: $(SRCDIR)/unit/test_branching.c $(SRC_PLUGIN_DIR)/src/ai_sidekick_db.c | $(BUILD_DIR)/unit
	$(CC) $(CFLAGS) -I$(SRC_PLUGIN_DIR)/src $^ -o $@ $(GLIB_FLAGS)

$(BUILD_DIR)/unit/test_gtk_viewer_and_export: $(SRCDIR)/unit/test_gtk_viewer_and_export.c | $(BUILD_DIR)/unit
	$(CC) $(CFLAGS) $< -o $@ $(GEANY_FLAGS)

$(BUILD_DIR)/unit/test_attachments: $(SRCDIR)/unit/test_attachments.c $(SRC_PLUGIN_DIR)/src/ai_sidekick_db.c $(SRC_PLUGIN_DIR)/src/ai_sidekick_attachment.c | $(BUILD_DIR)/unit
	$(CC) $(CFLAGS) -I$(SRC_PLUGIN_DIR)/src $^ -o $@ $(GEANY_FLAGS)

# Integration test rules
$(BUILD_DIR)/integration/%: $(SRCDIR)/integration/%.c | $(BUILD_DIR)/integration
	$(CC) $(CFLAGS) $< -o $@ $(GEANY_FLAGS)

# Convenience aliases (e.g. make unit/test_mathjax or make integration/test_streaming_queue)
$(ALL_TESTS): %: $(BUILD_DIR)/%

check test: all
	@chmod +x $(SRCDIR)/run_all_tests.sh
	@BUILD_DIR="$(BUILD_DIR)" AI_SIDEKICK_SO="$(AI_SIDEKICK_SO)" \
		AI_SIDEKICK_WEBKIT_SO="$(AI_SIDEKICK_WEBKIT_SO)" $(SRCDIR)/run_all_tests.sh

clean:
	rm -rf $(BUILD_DIR)
	@# Clean any historical in-tree test binaries if present (only those:
	@# the source tree can be read-only, e.g. in "make distcheck")
	@for f in $(addprefix $(SRCDIR)/,$(ALL_TESTS)); do \
		if [ -e "$$f" ]; then rm -f "$$f"; fi; \
	done
