# AI-Sidekick Developer Guide

This document covers the architecture, build instructions, external dependencies, key technical decisions, and development workflows for the **AI-Sidekick** plugin for Geany.

---

## 1. System Requirements & External Dependencies

AI-Sidekick integrates directly with Geany's C/GTK3 plugin infrastructure.

### Required Dependencies
- **Geany**: `>= 1.38` (Plugin API `>= 224`)
- **GTK+**: `gtk+-3.0 >= 3.24`
- **GLib / GObject / GModule**: `glib-2.0 >= 2.60`, `gmodule-2.0`
- **LibSoup**: `libsoup-3.0` (asynchronous HTTP networking and SSE streaming)
- **JSON-GLib**: `json-glib-1.0` (JSON parsing and payload serialization)
- **SQLite3**: `sqlite3 >= 3.20` (conversation history and session persistence)

### Optional Dependencies
- **WebKit2GTK**: `webkit2gtk-4.0` or `webkit2gtk-4.1` (optional: the `ai_sidekick_webkit.la` rich preview module is only built where it is available, e.g. not on Windows, where the preview opens in the web browser).

### Reused Internal Modules
- AI-Sidekick converts Markdown to HTML with the shared renderer of Geany's Markdown plugin, `../../markdown/src/md_render.c` (with `math_protect.c`, `html_post_processor.c`, and for peg-markdown `table_processor.c`, `footnote_processor.c`), and its parser library: the bundled cmark-gfm (`markdown/cmark-gfm`), or peg-markdown with `--enable-peg-markdown` (a Linux-only fallback, not maintained for new features). AI-Sidekick builds the library itself when the Markdown plugin is disabled, and does not need that plugin or WebKit.

---

## 2. Build and Installation

### Building via Autotools
From the top-level repository or the plugins root:

```bash
# Full plugins build:
cd geany-plugins.git
make -j16

# Build only AI-Sidekick:
cd geany-plugins.git/ai-sidekick
make -j16
```

### Fast Developer Install Shortcut
During active plugin development, you do not need to reinstall the entire Geany plugin suite. Once `make` finishes in `ai-sidekick/src`, install the shared library directly to Geany's plugin directory:

```bash
install -m 755 geany-plugins.git/ai-sidekick/src/.libs/ai_sidekick.so /opt/lib/geany/
install -m 644 geany-plugins.git/ai-sidekick/src/ai_sidekick.la /opt/lib/geany/
```

Use `install` (which replaces the file), not `cp` (which overwrites it in place): the plugin stays loaded after it is disabled (it is made resident, so that callbacks of cancelled requests cannot run into unloaded code), and overwriting a loaded library crashes Geany. For the same reason, restart Geany to run a new build; toggling the plugin in the Plugin Manager keeps the loaded one.

---

## 3. Architecture & Subsystems

```
┌────────────────────────────────────────────────────────────────────────┐
│                          Geany IDE Host                                │
│               (Sidebar / Message Window / Tools Menu)                  │
└───────────────────────────────────┬────────────────────────────────────┘
                                    │
                    ┌───────────────┴───────────────┐
                    │     ai_sidekick.c / .h        │
                    │   (Plugin Init & Lifecycle)   │
                    └───────────────┬───────────────┘
                                    │
    ┌───────────────────────────────┼───────────────────────────────┐
    ▼                               ▼                               ▼
┌───────────────────────┐ ┌───────────────────┐ ┌───────────────────────────┐
│  ai_sidekick_chat.c   │ │ai_sidekick_pref.c │ │   ai_sidekick_history.c   │
│ (Chat UI Controller,  │ │(Preferences, Key- │ │  (History Panel, 4-Way    │
│  Toolbar, Input, Q)   │ │ File, Font Setup) │ │   Docking, Session List)  │
└───────────┬───────────┘ └─────────┬─────────┘ └─────────────┬─────────────┘
            │                       │                         │
            ▼                       ▼                         ▼
┌───────────────────────┐ ┌───────────────────┐ ┌───────────────────────────┐
│  ai_sidekick_viewer   │ │ai_sidekick_prov...│ │    ai_sidekick_db.c       │
│  (Abstract Interface) │ │(Provider Registry,│ │ (SQLite3: Sessions, Msgs, │
│  ai_sidekick_viewe... │ │ Ping/Check, Model)│ │  Token Counts, Search)    │
└───────────┬───────────┘ └─────────┬─────────┘ └───────────────────────────┘
            │                       │
            │                       ▼
            │             ┌───────────────────┐
            │             │  ai_sidekick_ai.c │
            │             │(LibSoup3 Session, │
            │             │ SSE Stream, Abort)│
            │             └───────────────────┘
            ▼
┌───────────────────────────────────────────────┐
│ Render & Viewer Backends                      │
│ - Native GTK3 (GtkListBox, Pango Markup)      │
│ - On-Demand Math Viewer (External Browser)    │
│ - Rich Preview (g_module ai_sidekick_webkit)  │
│ - Standalone Export (HTML / Markdown / Text)  │
└───────────────────────────────────────────────┘
```

### Module Responsibilities

| File(s) | Primary Responsibility |
|---|---|
| `ai_sidekick.c`, `.h` | Plugin registration, Geany menus (`Tools` → `AI-Sidekick`), lifecycle hooks (`plugin_init`, `plugin_cleanup`), global state. |
| `ai_sidekick_chat.c`, `.h` | Main chat controller: toolbar buttons, user prompt input buffering, request queueing, panel docking repositioning (sidebar vs message window), "Jump to" message navigation. |
| `ai_sidekick_viewer.h` | **Abstract Viewer Interface** (`AiSidekickViewer`): defines virtual methods for message insertion, streaming chunks, theming, collapsing thoughts, and targeting. |
| `ai_sidekick_viewer_gtk.c`, `.h` | **Native GTK3 Viewer**: lightweight implementation using `GtkListBox`, custom markdown-to-Pango converter, copy buttons on code blocks, monospace LaTeX math boxes, and collapsible `<think>` blocks. |
| `ai_sidekick_webkit.c` | **Optional Dynamic WebKit Viewer**: standalone loadable module (`ai_sidekick_webkit.so`) opened on-demand via `g_module_open()` to render rich HTML in a dedicated window without imposing a hard dependency on the main plugin. |
| `ai_sidekick_ai.c`, `.h` | Network and LLM communications: LibSoup 3.0 session management, Server-Sent Events (SSE) streaming reader, timeout handling, and request abortion. |
| `ai_sidekick_provider.c`, `.h` | Multi-provider manager: presets for Gemini, OpenAI, Claude, Kimi, and generic OpenAI-compatible APIs; live endpoint checking ("Check"), and per-provider model lists. |
| `ai_sidekick_pref.c`, `.h` | Preferences dialog (`plugin_configure`), `GKeyFile` persistence (`ai-sidekick.conf`), transactional settings rollback on cancel, custom font configurations. |
| `ai_sidekick_db.c`, `.h` | SQLite3 storage engine: manages `sessions` and `messages` tables, conversation auto-titling, message querying, and session cleanup. |
| `ai_sidekick_history.c`, `.h` | Conversation History UI: supports 5 layout pin modes (floating modal, docked left, docked right, docked top, docked bottom), search bar, and conversation loader. |
| `ai_sidekick_render.c`, `.h` | Markdown to HTML (with `md_render_html()` of the Markdown plugin: cmark-gfm or peg-markdown, TeX math left alone for MathJax), thinking blocks, LaTeX delimiter normalization, MathJax CDN injection, and theme template injection. |
| `ai_sidekick_export.c`, `.h` | Exports chat sessions to Markdown or styled HTML, and launches the default system browser via `gtk_show_uri_on_window` / `xdg-open`. |

---

## 4. Key Technical Decisions & Rationale

### 1. Native GTK3 Viewer as Primary UI (Replacing Embedded WebKit)
- **Problem**: Embedding WebKit2GTK directly into Geany's sidebar tab caused substantial memory overhead (spawning WebKit web processes consuming 150MB+ RAM), occasional rendering synchronization glitches, and the risk that a WebKit engine crash would crash Geany itself.
- **Solution**: The primary chat view was refactored into a native GTK3 widget (`ai_sidekick_viewer_gtk.c`). Messages are rendered using `GtkListBox` rows with Pango markup for styled Markdown, native monospace blocks for code with copy buttons, collapsible GTK frames for reasoning blocks, and notable frames for math expressions.
- **Result**: Near-instant UI launch, negligible memory footprint (<5MB), zero web-process crashes, and pure GTK3 desktop feel.

### 2. Dual-Viewer & On-Demand Fallback Architecture
- When users need rich HTML rendering or complex LaTeX formulas:
  - **Equations**: A browser button rendered alongside math equations opens an ephemeral HTML page rendered with MathJax 3.x in the user's default browser.
  - **Rich Preview**: An optional standalone module (`ai_sidekick_webkit.so`) is compiled separately. The main plugin uses `g_module_open()` to load it dynamically if installed. If not installed or if loading fails, it falls back seamlessly to the system browser.

### 3. LibSoup 3 Asynchronous SSE Streaming
- The plugin uses `libsoup-3.0` asynchronous streams (`soup_session_send_async` / `GInputStream`).
- Incoming chunks from Server-Sent Events (`data: {...}`) are parsed in the GLib main loop. This eliminates manual background POSIX threads for networking and ensures all GTK widget updates occur safely on the main thread without race conditions.
- A global `plugin_is_cleaning_up` boolean flag is checked in all asynchronous callbacks to prevent use-after-free crashes if Geany is closed while a stream is active.

### 4. Abstract Viewer Pattern (`AiSidekickViewer`)
- By decoupling `ai_sidekick_chat.c` (controller) from the display engine via the `AiSidekickViewer` vtable (`append_user_message`, `update_ai_stream`, `finalize_ai_message`, `apply_theme`, etc.), different renderers can be swapped or tested without modifying business or networking logic.

### 5. Transactional Preferences & Model Whitelisting
- In `ai_sidekick_pref.c`, the preferences dialog works on temporary clones of the provider configurations. If the user clicks **Cancel**, modifications are cleanly discarded without corrupting active memory.
- The provider subsystem allows users to query live models from the provider endpoint via the "Check" button and selectively toggle or filter visible models.

---

## 5. Coding Standards & Conventions

1. **Indentation**:
   - **TABS ONLY**. Never use spaces for indentation. Match the surrounding Geany codebase convention (tab width 4 or 8 depending on editor settings).
2. **Debug Logging**:
   - Always preserve the `DBG_FMT_LOG(...)` and `DBG_STR_LOG(...)` logging macros and calls. Do not delete or strip debug logs when editing or refactoring code.
3. **Memory Management**:
   - Always clean up allocated GLib/GTK resources using appropriate functions (`g_free()`, `g_list_free_full(..., g_free)`, `g_object_unref()`, `g_key_file_free()`).
4. **Asynchronous Safety**:
   - Check `plugin_is_cleaning_up` before dereferencing plugin pointers inside asynchronous I/O callbacks.
5. **Changelog Updates**:
   - Whenever adding features, refactoring architecture, or resolving significant bugs, always update `docs/changelog.md`.

---

## 6. Test Suite & Verification

The test suite is located under `test/` and supports both in-tree and out-of-tree builds.

### Running Tests
To run all unit and integration tests:

```bash
cd geany-plugins.git/ai-sidekick/test
make check
# or directly execute the test runner:
./run_all_tests.sh
```

### Test Organization
- **`test/unit/`**:
  - `test_markdown_features.c`: Validates Markdown header, bold, italic, code, list, and table compilation.
  - `test_mathjax.c`: Validates MathJax 3.x CDN script inclusion and equation delimiter normalization.
  - `test_sqlite_db.c`: Validates SQLite table initialization, conversation auto-titling, and message persistence.
  - `test_gtk_viewer.c`: Validates Markdown-to-Pango conversion, code copy callbacks, and HTML export generation.
- **`test/integration/`**:
  - `test_modular_split.c`: Validates exported dynamic symbols from compiled `ai_sidekick.so`.
  - `test_model_selector.c`: Validates popup model selector UI and search filtering.
  - `test_provider_switch.c`: Validates provider switching and model isolation across Gemini, OpenAI, Claude, Kimi, and custom endpoints.
  - `test_cancel_safety.c`: Validates preferences dialog cancellation safety.
  - `test_theme_switching.c`: Validates runtime CSS theme changes.
  - `test_streaming_queue.c`: Validates SSE streaming accumulation, queueing, and stream abortion.
  - `test_rich_viewer_fallback.c`: Validates dynamic `ai_sidekick_webkit.so` loading and browser fallback.
  - `test_provider_filtering.c`: Validates multi-provider configuration serialization and model whitelisting.
  - `test_chat_history_docking.c`: Validates conversation history panel creation and 5-way docking modes.
