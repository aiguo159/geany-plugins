# AI-Sidekick Changelog

All notable changes, feature additions, and key bug fixes for the AI-Sidekick Geany plugin are documented in this file.

---

## [0.1.3] - 2026-10-06

### Added
- **'Jump to' Message Navigation**:
  - Added a "Jump to ▾" toolbar menu to instantly scroll and focus on any user prompt in long conversations.
- **Advanced AI Provider Management**:
  - Provider management dialog supporting multiple concurrent providers (Google Gemini, OpenAI, Anthropic Claude, Moonshot Kimi, and OpenAI-compatible endpoints).
  - Live connectivity test ("Check" button) via asynchronous LibSoup ping.
  - Automatic model discovery and per-provider model visibility whitelist/filtering.
  - Duplicate API key detection and validation warnings.
- **Conversation History Panel & 5-Way Docking**:
  - History viewer supporting floating modal window or docked alongside chat (docked left, right, top, or bottom).
  - Persistent layout pin mode saved across sessions.
  - Search filter across historical conversation titles and timestamps.
  - Automatic session titling derived from the initial user prompt.
- **Customizable Typography**:
  - Added font selector buttons in Preferences for chat messages, reasoning (`<think>`) blocks, and LaTeX math equations.
- **Enhanced Math Display**:
  - Notable math formula frame with monospace styling and customizable background highlighting toggle.
- **Automated Test Suite**:
  - Complete test harness supporting in-tree and out-of-tree builds with 13 unit and integration tests (`make check` / `test/run_all_tests.sh`).

### Fixed
- Fixed Preferences dialog cancellation behavior to cleanly rollback unsaved provider and model changes without state corruption.
- Fixed panel repositioning logic between Geany's sidebar and message window.
- Ensured thread safety and main-loop execution for all asynchronous network callbacks.

---

## [0.1.2] - 2026-10-02

### Added
- **Lightweight Native GTK3 Viewer**:
  - Replaced embedded WebKit in the primary chat panel with a native GTK3 `GtkListBox` viewer.
  - Eliminates WebKit web-process memory overhead (reducing RAM usage from ~150MB+ to <5MB) and prevents browser engine crashes from affecting Geany.
  - Built-in Markdown-to-Pango converter supporting headers, bold, italics, bullet lists, blockquotes, and code blocks.
  - Native code blocks equipped with interactive copy-to-clipboard buttons.
- **Collapsible Reasoning (`<think>`) Blocks**:
  - Foldable visual frames for AI reasoning traces (DeepSeek-R1, o-series, etc.).
  - Added a "Hide Thoughts" toolbar checkbox to collapse or suppress reasoning blocks globally.
- **On-Demand LaTeX Math Rendering**:
  - LaTeX equation detection (`$`, `$$`, `\(`, `\[`).
  - Added an external browser view button in message headers to render formulas via MathJax 3.x.
- **Dual-Viewer Architecture & Dynamic WebKit Module**:
  - Decoupled `ai_sidekick_webkit.so` as an optional standalone module loaded on-demand via `g_module_open()`.
  - Added seamless fallback to the system default browser if the WebKit module is not installed.
- **Conversation Export**:
  - Export chat sessions directly to Markdown (`.md`) or standalone styled HTML (`.html`).

### Fixed
- Fixed tab creation and auto-focusing on first message sent.
- Fixed WebKit process leaks by isolating preview lifecycles.

---

## [0.1.1] - 2026-09-25

### Added
- **Codebase Modularization**:
  - Split monolithic implementation into dedicated modules (`ai_sidekick_ai`, `ai_sidekick_chat`, `ai_sidekick_db`, `ai_sidekick_pref`, `ai_sidekick_provider`, `ai_sidekick_render`, `ai_sidekick_export`, `ai_sidekick_history`).
- **SQLite3 Database Persistence**:
  - Introduced SQLite backend (`chat_history.db`) for persisting chat sessions, messages, and timestamps.
  - Added preference option to reload the most recent conversation at launch.
- **Real-Time Streaming & Interactive Queue**:
  - Server-Sent Events (SSE) streaming reader over `libsoup-3.0`.
  - Added an interactive "Stop" button to abort in-flight generations.
  - Request queueing allowing users to submit subsequent prompts while an AI response is being generated.
- **Markdown Extension Reuse**:
  - Reused Markdown plugin's C table processor and footnote processor for enhanced HTML generation.
- **CSS Themes**:
  - Added Default (Pico.css auto), Light, Dark, and Custom CSS theme options under `Tools` → `AI-Sidekick` → `Chat Themes`.

---

## [0.1.0] - 2026-09-10

### Added
- Initial release of the AI-Sidekick plugin for Geany IDE.
- Basic chat interface integrated into Geany's sidebar and message window.
- Asynchronous HTTP communication with LLM endpoints via LibSoup and JSON-GLib.
- Preferences configuration for API keys, model names, and network timeouts.
