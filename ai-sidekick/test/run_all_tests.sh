#!/bin/bash
# ==============================================================================
# AI-Sidekick Plugin - Unified Test Suite Runner
# ==============================================================================

set -u

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

GREEN='\033[0;32m'
RED='\033[0;31m'
BLUE='\033[0;34m'
NC='\033[0m' # No Color

PASSED=0
FAILED=0
TOTAL=0

run_test() {
	local test_bin="$1"
	local test_name="$2"
	TOTAL=$((TOTAL + 1))

	printf "${BLUE}[RUNNING]${NC} %s...\n" "$test_name"
	if [ ! -x "$test_bin" ]; then
		make -s "$test_bin"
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
echo ""

# Unit tests
echo "--- 1. Unit Tests ---"
run_test "unit/test_markdown_features" "Markdown & Table Processing (unit)"
run_test "unit/test_mathjax" "MathJax HTML Structure (unit)"
run_test "unit/test_db_sessions" "SQLite DB, Model Mapping & Sessions (unit)"

echo ""
echo "--- 2. Integration Tests ---"
run_test "integration/test_modular_split" "Modular Dynamic Symbol Exports (integration)"
run_test "integration/test_improvements" "ModelSelector Popup & Close Button (integration)"
run_test "integration/test_provider_switch" "Provider Switching & Model Isolation (integration)"
run_test "integration/test_cancel" "Preferences Dialog Cancel Safety (integration)"
run_test "integration/test_theme_switching" "Theme Switching & Dynamic Display Reload (integration)"
run_test "integration/test_streaming_queue" "Streaming Response, Queue & Interactive Controls (integration)"

echo "======================================================================"
echo "                         Test Results Summary"
echo "======================================================================"
printf "Total Tests Run:  %d\n" "$TOTAL"
printf "${GREEN}Passed:           %d${NC}\n" "$PASSED"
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
