# AI-Sidekick Test Suite

This directory contains the automated test suites, fixtures, and historical test scripts for the AI-Sidekick Geany plugin.

## Directory Structure

- **`unit/`**: Headless unit tests that do not require an active GTK window or display server.
  - `test_markdown_features.c`: Validates Markdown header, bold, italic, code, list, blockquote, and table parsing via `markdown_to_html()`.
  - `test_mathjax.c`: Validates MathJax 3.x CDN script inclusion, delimiters, and render hooks.
- **`integration/`**: Integration tests testing the built shared library (`ai_sidekick.so`) via `GModule` and GTK.
  - `test_modular_split.c`: Validates all modular exported symbols and basic rendering from the compiled `.so`.
  - `test_improvements.c`: Validates the `ModelSelector` pop-up window, close `'X'` button, search entry, header toggle, and hidden config persistence.
  - `test_provider_switch.c`: Validates model isolation across OpenAI, OpenAI-compatible, Claude, Gemini, and Kimi.
  - `test_cancel.c`: Validates dialog cancellation and dropdown lifecycle safety.
- **`fixtures/`**: Browser test/demo HTML files for visual verification of Pico.css themes, MathJax equations, and code block styling.
- **`historical/`**: Archived benchmark and prototype scripts used during earlier migrations.

## Running Tests

To build and execute all tests:
```bash
make check
# or
./run_all_tests.sh
```

To clean compiled test binaries:
```bash
make clean
```
