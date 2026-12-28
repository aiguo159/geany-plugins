#!/bin/bash
# ==============================================================================
# AI-Sidekick Plugin - Unified Test Suite Runner (Out-of-Tree Aware)
# ==============================================================================

set -u

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/../../.." 2>/dev/null && pwd)"

# Resolve out-of-tree build directory following project convention
if [ -z "${BUILD_DIR:-}" ]; then
	if [ -d "$PROJECT_ROOT/bld-geany-plugins" ]; then
		BUILD_DIR="$PROJECT_ROOT/bld-geany-plugins/ai-sidekick/test-build"
	else
		BUILD_DIR="$SCRIPT_DIR/../test-build"
	fi
fi

mkdir -p "$BUILD_DIR/unit" "$BUILD_DIR/integration"

# Resolve built ai_sidekick.so path (prefer out-of-tree build, then installed, then in-tree)
if [ -z "${AI_SIDEKICK_SO:-}" ]; then
	if [ -f "$PROJECT_ROOT/bld-geany-plugins/ai-sidekick/src/.libs/ai_sidekick.so" ]; then
		export AI_SIDEKICK_SO="$PROJECT_ROOT/bld-geany-plugins/ai-sidekick/src/.libs/ai_sidekick.so"
	elif [ -f "/opt/lib/geany/ai_sidekick.so" ]; then
		export AI_SIDEKICK_SO="/opt/lib/geany/ai_sidekick.so"
	elif [ -f "$SCRIPT_DIR/../src/.libs/ai_sidekick.so" ]; then
		export AI_SIDEKICK_SO="$SCRIPT_DIR/../src/.libs/ai_sidekick.so"
	fi
fi

if [ -z "${AI_SIDEKICK_WEBKIT_SO:-}" ]; then
	if [ -f "$PROJECT_ROOT/bld-geany-plugins/ai-sidekick/src/.libs/ai_sidekick_webkit.so" ]; then
		export AI_SIDEKICK_WEBKIT_SO="$PROJECT_ROOT/bld-geany-plugins/ai-sidekick/src/.libs/ai_sidekick_webkit.so"
	elif [ -f "/opt/lib/geany-plugins/ai_sidekick_webkit.so" ]; then
		export AI_SIDEKICK_WEBKIT_SO="/opt/lib/geany-plugins/ai_sidekick_webkit.so"
	elif [ -f "$SCRIPT_DIR/../src/.libs/ai_sidekick_webkit.so" ]; then
		export AI_SIDEKICK_WEBKIT_SO="$SCRIPT_DIR/../src/.libs/ai_sidekick_webkit.so"
	fi
fi

# Let the plugin find libgeany of the installed Geany: Geany has it loaded, the
# tests don't
GEANY_PC_PATH="${PKG_CONFIG_PATH:-/opt/lib/pkgconfig}"
if [ -n "${MSYSTEM:-}" ]; then
	GEANY_PREFIX=$(PKG_CONFIG_PATH="$GEANY_PC_PATH" pkg-config --variable=exec_prefix geany) &&
		export PATH="$(cygpath -u "$GEANY_PREFIX")/bin:$PATH"
elif [ "$(uname -s)" != Darwin ]; then	# (on macOS, the plugin has its path)
	GEANY_LIBDIR=$(PKG_CONFIG_PATH="$GEANY_PC_PATH" pkg-config --variable=libdir geany) &&
		export LD_LIBRARY_PATH="$GEANY_LIBDIR${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
	# Else the tests would fall back to an installed plugin, and test that one
	if [ -n "${AI_SIDEKICK_SO:-}" ] && ldd "$AI_SIDEKICK_SO" 2>&1 | grep "not found"; then
		echo "Cannot load $AI_SIDEKICK_SO: libraries are missing" >&2
		exit 1
	fi
fi

GREEN='\033[0;32m'
RED='\033[0;31m'
BLUE='\033[0;34m'
NC='\033[0m' # No Color

PASSED=0
FAILED=0
SKIPPED=0
TOTAL=0

# Tests marked "gtk" need a display (X11 or Wayland; on Windows (MSYS2) and
# macOS the desktop, which SSH sessions don't have); the Linux CI builds have
# none
has_display() {
	if [ -n "${MSYSTEM:-}" ] || [ "$(uname -s)" = Darwin ]; then
		[ -z "${SSH_CONNECTION:-}" ]
		return
	fi
	[ -n "${DISPLAY:-}" ] || [ -n "${WAYLAND_DISPLAY:-}" ] ||
		[ -S "${XDG_RUNTIME_DIR:-/nonexistent}/wayland-0" ]
}

run_test() {
	local rel_path="$1"
	local test_name="$2"
	local needs="${3:-}"
	local test_bin="$BUILD_DIR/$rel_path"
	TOTAL=$((TOTAL + 1))

	if [ "$needs" = "gtk" ] && ! has_display; then
		printf "${BLUE}[SKIP]${NC}    %s (no display)\n\n" "$test_name"
		SKIPPED=$((SKIPPED + 1))
		return
	fi

	printf "${BLUE}[RUNNING]${NC} %s...\n" "$test_name"
	if [ ! -x "$test_bin" ]; then
		make -C "$SCRIPT_DIR" BUILD_DIR="$BUILD_DIR" -s "$test_bin"
	fi

	local output
	if output=$("$test_bin" 2>&1); then
		printf "${GREEN}[PASS]${NC}    %s\n\n" "$test_name"
		PASSED=$((PASSED + 1))
	else
		printf "${RED}[FAIL]${NC}    %s\n" "$test_name"
		echo "--- Output ---"
		echo "$output"
		echo "--------------"
		FAILED=$((FAILED + 1))
	fi
}

echo "======================================================================"
echo "          AI-Sidekick Plugin Test Suite Execution"
echo "======================================================================"
echo "Build Directory: $BUILD_DIR"
if [ -n "${AI_SIDEKICK_SO:-}" ]; then
	echo "Plugin Module:   $AI_SIDEKICK_SO"
fi
echo ""

# Unit tests
echo "--- 1. Unit Tests ---"
run_test "unit/test_markdown_features" "Markdown & Table Processing (unit)"
run_test "unit/test_mathjax" "MathJax HTML Structure (unit)"
run_test "unit/test_db_sessions" "SQLite DB, Model Mapping & Sessions (unit)"
run_test "unit/test_branching" "Chat Branching & Ancestry Inheritance (unit)"
run_test "unit/test_gtk_viewer_and_export" "GTK Viewer, Pango Markdown & Math Export (unit)" gtk
run_test "unit/test_attachments" "File Attachments & Deduplication (unit)"

echo ""
echo "--- 2. Integration Tests ---"
run_test "integration/test_modular_split" "Modular Dynamic Symbol Exports (integration)" gtk
run_test "integration/test_improvements" "ModelSelector Popup & Close Button (integration)" gtk
run_test "integration/test_provider_switch" "Provider Switching & Model Isolation (integration)" gtk
run_test "integration/test_cancel" "Preferences Dialog Cancel Safety (integration)" gtk
run_test "integration/test_theme_switching" "Theme Switching & Dynamic Display Reload (integration)" gtk
run_test "integration/test_streaming_queue" "Streaming Response, Queue & Interactive Controls (integration)" gtk
run_test "integration/test_rich_viewer_fallback" "On-Demand Rich WebKit Viewer & Fallback (integration)" gtk
run_test "integration/test_multi_provider_management" "Multi-Provider Management & Filtering (integration)" gtk
run_test "integration/test_chat_history" "Chat History, Docking & Auto-Titling (integration)" gtk

echo "======================================================================"
echo "                         Test Results Summary"
echo "======================================================================"
printf "Total Tests Run:  %d\n" "$TOTAL"
printf "${GREEN}Passed:           %d${NC}\n" "$PASSED"
if [ "$SKIPPED" -gt 0 ]; then
	printf "Skipped:          %d (no display: run them under X11/Wayland or xvfb-run)\n" "$SKIPPED"
fi
if [ "$FAILED" -gt 0 ]; then
	printf "${RED}Failed:           %d${NC}\n" "$FAILED"
	echo "======================================================================"
	exit 1
else
	printf "Failed:           0\n"
	printf "${GREEN}Status:           ALL TESTS PASSED!${NC}\n"
	echo "======================================================================"
	exit 0
fi
