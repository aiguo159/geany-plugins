# AI Agent Instructions for AI-Sidekick Plugin

This document is a rapid onboarding guide and behavioral contract for AI developer agents (and human contributors) working on the **AI-Sidekick** codebase in `geany-plugins.git/ai-sidekick/`.

---

## 1. Critical Rules & Coding Standards

1. **Indentation: TABS ONLY**
   - Use tabs for all C source, header, and Makefile files. Never convert tabs to spaces.
2. **Preserve Debug Logging**
   - **Do NOT delete** `DBG_FMT_LOG` or `DBG_STR_LOG` macros or logging invocations. These are essential for debugging and runtime tracing.
3. **Changelog Maintenance: MANDATORY**
   - When adding features, modifying architecture, or fixing significant bugs, **always update [docs/changelog.md](docs/changelog.md)** with concise bullet points under the active version section.
4. **Native GTK vs WebKit Boundary**
   - The primary chat panel **must remain pure native GTK3** (`ai_sidekick_viewer_gtk.c`).
   - Do **NOT** embed WebKit into the main chat window or introduce direct WebKit link dependencies to `ai_sidekick.la`. WebKit is strictly relegated to the optional on-demand dynamic module `ai_sidekick_webkit.c` loaded via `g_module_open()`.
5. **Main Thread & Asynchronous Cleanup Safety**
   - All GTK widget updates must occur on the GTK main loop thread.
   - Every asynchronous callback (LibSoup HTTP, GLib async I/O) must check `if (plugin_is_cleaning_up) return;` before accessing any widget, session, or plugin pointer to prevent segfaults when Geany exits or unloads the plugin.

---

## 2. Common Developer Commands

```bash
# Compile AI-Sidekick plugin:
cd <repo-root>/geany-plugins.git/ai-sidekick && make -j16

# Shortcut: install compiled binary directly to Geany's plugin path:
./inst-ai_sk.sh  # or: install -m 755 src/.libs/ai_sidekick.so /opt/lib/geany/ && install -m 644 src/ai_sidekick.la /opt/lib/geany/
# (never cp over the installed .so: Geany keeps the module loaded; restart Geany for a new build)

# Run the automated test suite (all 15 unit & integration tests):
make -C test check
# or run directly:
./test/run_all_tests.sh
```

---

## 3. Architecture & File Layout

```
geany-plugins.git/ai-sidekick/
├── AGENTS.md               # This agent instruction document
├── readme.md               # User-facing overview, features & configuration guide
├── docs/
│   ├── dev_guide.md        # Detailed developer guide & architecture deep-dive
│   ├── changelog.md        # Active project changelog (keep updated!)
│   └── themes.md           # CSS themes, selectors & custom theme guide
├── src/
│   ├── ai_sidekick.c / .h         # Plugin lifecycle, Geany menus & global state
│   ├── ai_sidekick_chat.c / .h    # Chat panel UI controller, toolbar, queue, Jump To
│   ├── ai_sidekick_viewer.h       # Abstract viewer interface vtable
│   ├── ai_sidekick_viewer_gtk.c   # Native GTK3 viewer, Markdown-to-Pango, code copy, math
│   ├── ai_sidekick_ai.c / .h      # LibSoup 3.0 SSE streaming client & cancellation
│   ├── ai_sidekick_provider.c/.h  # Provider registry, live Check ping, model whitelisting
│   ├── ai_sidekick_pref.c / .h    # Preferences UI, GKeyFile, cancel rollback, font setup
│   ├── ai_sidekick_db.c / .h      # SQLite3 backend, auto-titling, message storage
│   ├── ai_sidekick_history.c/.h   # History panel UI, 5-way docking, session search
│   ├── ai_sidekick_render.c / .h  # Markdown-to-HTML parser, MathJax injection, Pico.css
│   ├── ai_sidekick_export.c / .h  # Conversation export (MD/HTML) & browser launch
│   └── ai_sidekick_webkit.c       # Optional standalone dynamic WebKit preview module
├── data/                          # Bundled CSS themes (default, light, dark)
└── test/                          # Unit and integration test suites
```

---

## 4. Key Workflows & Patterns

- **Adding a new AI Provider Type**:
  - Add identifier and presets in `src/ai_sidekick_provider.c` (`ai_provider_get_default_models()`, `ai_provider_config_new()`).
  - Implement request formatting and streaming response parser in `src/ai_sidekick_ai.c`.
  - Update `test/integration/test_provider_switch.c` to test the new provider.
- **Modifying Chat Display Elements**:
  - Check `ai_sidekick_viewer.h` to see if a new viewer hook is needed.
  - Implement formatting in `src/ai_sidekick_viewer_gtk.c` (`ai_sidekick_markdown_to_pango` or block parsing).
  - Also ensure export formatting is updated in `src/ai_sidekick_render.c`.
- **Modifying Preferences / Settings**:
  - Add the config key to `src/ai_sidekick_pref.c` (`ai-sidekick.conf` parser & saver).
  - Add widgets in `plugin_configure()`.
  - Ensure the cancel handler rolls back changes cleanly if the user dismisses the dialog.
- **Verification**:
  - Always run `make -C test check` before finishing your task.
