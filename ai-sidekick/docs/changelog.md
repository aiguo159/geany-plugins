# AI-Sidekick Changelog

All notable changes, feature additions, and key bug fixes for the AI-Sidekick Geany plugin are documented in this file.

---

## [0.1.4] - 2026-10-06

### Added
- **Chat Branching (Stage 1: Core Tree Architecture & Top Toolbar Branching)**:
  - **Zero-Copy Shared History ($O(1)$ Branching)**:
    - New conversation branches share prior turns with their ancestor conversation without duplicating messages in SQLite.
    - Ancestry schema tracking with `parent_conversation_id`, `branch_message_id`, and `is_deleted`.
    - Recursive Common Table Expression (CTE) query traversing ancestor chains to load message history up to the designated branch cutoff.
  - **Collision-Free Auto-Titling**:
    - Intelligent title derivation naming branches: `"Original (branched)"`, `"Original (branched 2)"`, `"Original (branched 3)"`, etc.
  - **Soft-Deletion Safety**:
    - Deleting a parent conversation whose history is referenced by active child branches marks the record soft-deleted (`is_deleted = 1`), hiding it from history listings while preserving shared messages for all child branches.
  - **Turn-Pair Integrity**:
    - Branching from either a user prompt or its corresponding AI response preserves conversation context by resolving to the turn-end boundary.
  - **Top Toolbar "Branch ▾" Button**:
    - Placed directly next to the "Jump to ▾" button on the chat header toolbar.
    - Displays a menu with "Latest (full conversation)" and a numbered list of earlier turns with prompt text snippets.
    - Instantly switches to the newly branched conversation and refreshes the message viewer.
  - **Branching Unit Test Suite**:
    - Added `test_branching.c` verifying $O(1)$ zero message copying, title formatting, divergence, multi-level nested branching, and soft-delete safety.
- **Chat Branching (Stage 2: In-Message Branch Marker, Hub & History Tree Display)**:
  - **In-Message Branch Action Button & Dynamic Badge**:
    - Each message header row (both user messages and assistant responses) includes a `⑂ Branch` button.
    - If branch(es) exist from that turn, the button displays a dynamic count badge (e.g. `⑂ Branch (1)`, `⑂ Branch (2)`).
    - Maintains strict turn-pair symmetry: branching from either a user prompt or its associated AI response targets the same turn and shows identical branch counts.
  - **Bidirectional Branch Switching Hub**:
    - Clicking the in-message branch button displays a pop-out menu with:
      - `🌿 Branch from this turn`: forks the conversation directly from this turn.
      - Dynamic list of alternative branch targets available at this turn point:
        - `↰ Parent: <Parent Title>` (when active conversation is a branch and parent is not deleted).
        - `↳ Branch: <Child/Sibling Title>` (for all active sibling and child branches at this turn).
      - Clicking any target instantly switches the active conversation to that branch and refreshes the message viewer.
  - **History Panel Tree Indentation & Branch Tagging**:
    - Branched conversations in the History panel are visually presented with tree hierarchy prefix `  ↳ <Title>`.
    - Subtitle reflects branch status with `↳ branch` indicator alongside message count and relative timestamp.
    - Inline renaming in the History panel automatically sanitizes and preserves branch prefixes.
  - **Expanded Unit Test Verification**:
    - Augmented `test_branching.c` to test in-message target discovery, badge counts across parent and child branches, turn-pair symmetry, and parent exclusion upon soft deletion.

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
