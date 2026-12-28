# AI-Sidekick Changelog

All notable changes, feature additions, and key bug fixes for the AI-Sidekick Geany plugin are documented in this file.

---

## [Unreleased] - 2026-11-24

### Fixed
- **Shared Markdown pre-processing** (`markdown/src/table_processor.c`, `footnote_processor.c`, compiled into AI-Sidekick): changed as part of the Markdown preview scroll-sync rewrite.
  - Footnote syntax inside inline code and fenced code blocks is left alone; a `[^id]:` line in a code block used to be removed as a definition, swallowing the closing fence.
  - `[^id]:` is only a footnote definition at the start of a line.
  - Text directly above a table is no longer dropped, and blank lines around tables are no longer collapsed.
  - Tables: optional leading/trailing pipes, `\|` escapes, column alignment (`:---`, `:---:`, `---:`), rows padded/truncated to the header's column count.
- **peg-markdown** (shared library): a paragraph directly followed by a list, code fence, quote, heading or table (no blank line in between) is now rendered as `<p>` instead of bare text.
- **Crash on disabling the plugin during a reply**: the module is made resident (`plugin_module_make_resident()`), so callbacks of cancelled requests no longer run in unloaded code; `plugin_is_cleaning_up` and the viewer state are reset on re-enable. A new build now needs a Geany restart, and must be installed with `install`, not `cp` (`inst-ai_sk.sh` and the docs are updated).
- **Use-after-free on every disable/exit**: the attachments panel was destroyed after the chat panel containing it.
- **GTK viewer use-after-free**: the search highlight and the "Copied!" button restore timer hold their widgets by weak pointers (crash after New Chat/switching conversation).
- **History corruption on every start**: the migration that rewrote `\[ \]`/`\( \)` to `$$`/`$` in all stored messages (also in code) is removed; display and export normalize delimiters anyway.
- **Provider state**:
  - Switching the active provider (Preferences, adding/deleting/editing providers, in-chat switching, loading a conversation) sets its name, key and host together (`ai_provider_activate()`); the key of one provider is no longer sent to another one.
  - The Preferences dialog no longer changes the chat's provider, key, model or `active_model_id` while it is open, so Cancel changes nothing. It shows the saved default provider and model (not the provider the chat switched to); OK/Apply saves them as the defaults, and the chat follows them only if it has no usable provider, or the defaults changed for a chat without a model of its own (a new conversation). A provider whose check failed keeps its default model.
  - `save_config()` (run on pane moves, history, theme changes) saves the Preferences defaults, no longer the provider/model the chat switched to, and no longer overwrites provider keys and hosts.
  - Queued requests are sent to the provider they were made with (also after it is renamed); a configured provider never gets the current provider's host.
  - New Chat creates its conversation without a model of its own (it used to record the previous chat's model), so it follows the defaults until a message is sent or a model chosen.
  - A provider added in Preferences becomes the chat's provider only if the chat had none it could use; otherwise the dialog shows it, and OK makes it the default.
  - Restoring the default provider (New Chat) also restores the default model; deleting the active provider resets the chat's model.
  - A streaming reply keeps being parsed for its provider's type when the provider is renamed or deleted meanwhile.
  - Use-after-free when applying Preferences without a configured provider, or when OK kept the provider's own model.
  - Crash (use-after-free) on deleting a provider in the Manage dialog: the selection handler, which reads the provider of the selected row, is blocked while the rows are rebuilt. A re-check updates the provider it was started for, not the one selected meanwhile.
  - Deleting the default provider makes the first provider that passed its check the default; deleting the chat's provider moves the chat to the default. Added and deleted providers are saved at once, and the configuration file no longer keeps the groups and API keys of deleted or renamed providers.
  - Preferences: a default provider whose check failed stays the dialog's provider (OK keeps its model); refreshing the model list updates the provider it was started for, also when the dialog was closed or another provider chosen meanwhile; a model chosen but not applied yet is kept when providers are added or managed.
- **Attachments**:
  - Attachments of earlier messages are sent with the history again (wrong ID list type on 64-bit), each attachment once per request: with the current message if selected there, else with the latest message that is actually sent (Claude/Gemini drop unanswered user turns).
  - A branch only restores attachments of its own conversation (no invisible inherited selection).
  - Files are limited to 10 MB (`AI_ATTACHMENT_MAX_SIZE`); URL downloads are read up to the limit.
  - Preview copies go to the user's runtime directory, read-only for the user only.
  - Deleting a conversation removes its stored files that nothing else refers to.
- **Branching**: a branch made from a message inherited from an ancestor no longer includes later ancestor messages; deleting conversations in a branch chain no longer fails (foreign key), and deleted ancestors are pruned.
- **Requests**:
  - The Gemini API key is sent in the `x-goog-api-key` header instead of the URL, which was written to the debug log.
  - One `SoupMessage` (with the request body) leaked per request.
  - Consecutive user turns (after a failed request) keep the latest one for Claude/Gemini, so answers are not attributed to the wrong question.
  - String-valued `"error"` members of provider responses are reported; Claude thinking deltas are recognized.
- **HTML exports and previews**: titles and model names are escaped, and a Content-Security-Policy (nonce on the page's own scripts, `'strict-dynamic'`) lets only them and the scripts they load run, not scripts, CDN scripts or event handlers in messages. The MathJax configuration of conversation exports is set before MathJax loads.
- **Pango markup**: attachment filenames, provider names and code-block languages are escaped.
- **Tests**: `test_cancel` uses a temporary configuration directory instead of `~/.config`; `test_attachments` removes its storage directory; new tests for Preferences (Cancel and OK without changes change nothing, a chat without its own model follows changed defaults), inherited branch points, deleting branch chains, unchanged content after reopening the database, attachments of earlier messages, and deleting the chat's and default provider in the Manage dialog.
- **Tests on Windows**: the test suite also runs natively on Windows (MSYS2), where it loads `ai_sidekick.dll`; the tests that need a display are skipped in SSH sessions there. `test_chat_history` used the conversation list of a history panel that was destroyed before (use-after-free: it crashed or failed on Windows, and passed on Linux by luck).
- **Windows**: AI-Sidekick no longer needs the Markdown plugin (and so WebKitGTK), only its Markdown parser, which it builds itself when that plugin is disabled. The chat view is native GTK; the optional WebKit rich preview module is only built where WebKitGTK is available (without it, the preview opens in the web browser), and the plugin module itself links no WebKit. json-glib and sqlite3 (now a pkg-config dependency) are in the Windows build dependencies and bundle, and the uninstaller removes `ai_sidekick.dll`.
- **View in Browser** on every AI message of the GTK viewer (it was only shown for messages with equations).
- **Markdown parser: cmark-gfm** (bundled in `markdown/cmark-gfm`, shared with the Markdown plugin through `markdown/src/md_render.c`): CommonMark with GitHub's tables, strikethrough, autolinks, task lists and footnotes, and the language of fenced code blocks (`class="language-x"`, for highlight.js). `--enable-peg-markdown` builds with peg-markdown instead (Linux only); it is kept for reference only: not built by default, not maintained nor tested (its tests are no longer part of `make check`, see `markdown/TESTING.md`). libmarkdown (Discount) is no longer supported.
- **Math**: TeX math (`$...$`, `$$...$$`, `\(...\)`, `\[...\]`) is kept away from the Markdown parser, which turned `\\` into `\` and `_x_` into emphasis before MathJax saw it. It does not run over list items, GFM table rows (also without leading pipes) or cells, headings (also setext, and in list items), footnote definitions, blank lines in block quotes, raw HTML (HTML blocks of scripts, styles, `pre`, `textarea` and comments, inline comments, tags of HTML elements in CommonMark's syntax, so that `$<x>$` and `x<a \\ b>c` stay math), or URLs (link destinations and bare URLs as cmark-gfm links them, e.g. OData `?$select=…&$top=…`; `$F[f](x)$` stays math); lines starting with `|` (absolute values) are table rows only with a delimiter row, and `\|` in table math is `|` as in the cells; `\[1\]`-style escaped brackets stay brackets (`\(...\)` is always math); math in block quotes (also in list items) leaves the `>` markers out; the scan is linear. Math in a `[label]: …` line (also after a task list check box, or at the start of the next line) does not turn it into a link reference definition (the line vanished), a `|` in the math of a table header no longer hides the table, a table in a quote or list item ends with it, a code fence on a list item line (`- ```sh`) is code (shell `$` turned the rest of the document into code), and lone carriage returns (old Mac line ends) are line breaks. If the parser still splits a placeholder, its text is kept (no stray characters). Math right after a link (`[文档](https://…)$x$`) is math. Emphasis and smart quotes next to math work as the author meant (`**（1）**$f(x)$`, `解得**$x=3$**。`, `"$L$"`, `$A$'s`), and `~`, `*` between numbers and math stay operators (`1~$n$`, `2*$x$`, `$5~$8`). As with Pandoc and GitHub, a `$` after a space ends inline `$` math ("costs $5 and $n$ items": `$n$` is the math), so does one starting emphasis or a link's text ("costs $3, **$n$ items**"), and `$ x $` with spaces inside is no math. Math does not run over links; escaped brackets around links or brackets (`\[[1](#ref-1)\]`, `\[\[Prototype\]\]`) stay brackets. A `$` that is no math (a price, `\$`, in the text of a URL) is put in a `<span>`, so that MathJax, which pairs any two `$`, does not take "$5 and dinner $10" for math either (not in inline `<script>`, `<textarea>`, `<svg>`… elements, whose content is left alone). Code fences close as in CommonMark (a longer fence, nothing after it; ```` ```x``` ```` in a line is no fence).
- **Math delimiters of AI replies**: `\(...\)` is no longer converted to `$...$`, also in the thinking (it paired with the `$` of a price in the text, as in "costs $5, the quantity is \(q\)"); `\'...\'` becomes `\(...\)`, only within a line. Inline code spans are left alone (`\'` and `\[0-9\]` in code were converted). A LaTeX command the thinking puts in `$` ends before math there is.
- **Thinking blocks in HTML** (View in Browser, rich preview, conversation export): their Markdown is converted (the export used its own wrapper, which left it raw with cmark-gfm), without `white-space: pre-wrap` (blank lines between its paragraphs). The thinking and the answer are rendered as Markdown documents of their own: a code fence the thinking leaves open no longer turns the answer into code; `<think>` in code of the answer (showing a reasoning model's output) stays code.
- **Rendering with Discount**: AI-Sidekick always renders with the bundled peg-markdown library, for which its Markdown pre-processing is written. Where libmarkdown (Discount) was installed, the Markdown plugin used that, and AI-Sidekick did too: fenced code blocks were rendered as inline code (found by the CI tests). The Markdown plugin now uses peg-markdown by default as well (`build/markdown.m4`; `--disable-peg-markdown` selects libmarkdown).
- **Portability / CI**: the history search no longer uses `strcasestr()` (a GNU extension, missing on Windows; the CI builds failed on it), but a UTF-8 case-folded search. AI-Sidekick is only built with the Markdown plugin, whose pre-processing and Markdown library it uses (not on Windows, which has no WebKitGTK; the Windows CI build failed on the missing library). `make check` runs the tests against the plugin modules of the build (not an installed copy) and skips the GTK tests when there is no display (CI). The test binaries are built in `test-build/`, so `make dist` no longer packs them into the tarball, and `make distcheck` passes (cleaning no longer writes to the read-only source tree). A cppcheck false positive (destroying and then unreffing a widget the panel holds a reference to) is suppressed.

### Removed
- The **Grammar Check** and **Help Edit** commands of the Tools → AI-Sidekick menu: placeholders that only showed a message box.

## [0.1.7] - 2026-10-11

### Added
- **Chat Input UI Refactor**:
  - **New Input Layout (`input_vbox`)**: Replaced the horizontal input row with a stacked layout where the multiline text input sits above a command bar formatted as `N F A     C        M S`.
  - **Auto-Growing Input Box**: Input area begins at 1.5 line height and automatically expands dynamically by one line per newly created line up to a hidden configurable limit `chat_input_max_lines` (default: 10, keyfile setting under `[general]`, unexposed in Preferences UI).
  - **Character Counter & Input Limit (C)**: Added a centered character count label (`chat_char_count_label`) displaying current character count and limit (e.g., `'25'` when unlimited, or `'121/4000'` when limited). Enforces a hidden configurable limit `chat_input_max_chars` (default: 4000, 0 = no limit, keyfile setting under `[general]`, unexposed in Preferences UI), truncating/blocking input beyond the limit.
  - **Provider & Model Combo Selector (M)**: Added an in-row combo selector button displaying the active AI provider/model combo name (or alias) alongside a drop-down icon (`pan-down-symbolic`). The model selection drop-down strictly filters and only lists AI-providers that have passed 'Check' (`check_passed == TRUE`). The drop-down icon is automatically grayed out (insensitive) when only one AI provider with a single model is enabled across all providers that have passed Check. Supports selecting enabled models across validated providers with categorized radio items.
  - **Icon-Only Command Buttons**:
    - `N`: 'New conversation' button (`document-new-symbolic`, tooltip: "New conversation").
    - `F`: '+'/'Add file' button (`list-add-symbolic`, tooltip: "Add file", placeholder).
    - `A`: 'Attachments' button (`mail-attachment-symbolic`, tooltip: "Attachments", placeholder).
    - `S`: 'Send' button (`mail-send-symbolic`, tooltip: "Send").
  - Removed model selection from header command row (`top_bar`).
  - Added comprehensive automated integration tests in `test/integration/test_chat_history.c` verifying the widget hierarchy, character counting, limit blocking, auto-grow behavior, and combo button state.
- **Response Message Role Titles (`System` for 3, `Error` for 4)**:
  - Fixed sender name and role title resolution across all viewers (GTK viewer and HTML/Markdown exports): when a response message has role `4` (`AI_ROLE_ERROR`) or role `3` (`AI_ROLE_TOOL` / System), the viewer displays `'Error'` and `'System'` respectively as the header/role title, rather than falling back to or displaying the model name (`ai_model_id`).
  - Added real-time sender name update via `viewer->update_message_sender_name()` to dynamically switch role titles to `'Error'` upon streaming errors.
  - Added unit test cases in `test/unit/test_gtk_viewer_and_export.c` and integration tests in `test/integration/test_chat_history.c` verifying role 3 and role 4 display titles.

---

## [0.1.6] - 2026-10-06

### Added
- **Provider-Model Combination Custom Names (Feature 1)**:
  - **Editable 'Name' Column in Model Selection**:
    - Added an editable "Name" column to the Allowed Models tree view in the "Manage AI Providers" dialog, allowing users to assign optional custom names (aliases) to any provider-model pair (e.g., "Coding Bot", "Fast Assistant").
    - Supports real-time inline editing and filtering by both technical model name and custom combo name.
  - **Dynamic Chat Message Role Headers**:
    - Replaced hardcoded `'AI Assistant'` headers in the Chat viewer with the custom name of the provider-model combo.
    - If no custom combo name is assigned, the viewer gracefully falls back to the technical model name (e.g. `"gpt-5.5"`, `"claude-3-7-sonnet-20250219"`), maintaining `"AI Assistant"` only when no model mapping exists.
  - **Export Integration**:
    - HTML and Markdown conversation exports now format headers with the model combo name (or model name fallback) instead of generic "AI Assistant".
  - **Dual Persistence Architecture**:
    - SQLite Database: Added non-destructive schema migration `combo_name TEXT` in `ai_models` table with CRUD helper functions and provider rename synchronization.
    - Configuration KeyFile: Serializes and loads `model_aliases` under each `[provider_<name>]` group in `ai-sidekick.conf`.
  - **Automated Test Coverage**:
    - Added comprehensive unit tests in `test_db_sessions.c` and integration tests in `test_multi_provider_management.c` verifying combo name assignment, fallback behavior, persistence round-trips, and provider rename consistency.
- **In-Chat Model Switching & Default Model Configuration (Feature 2)**:
  - **Default Model Setting in Preferences**:
    - Renamed the `'Model:'` configuration label in the Preferences dialog to `'Default model:'` to clarify that it sets the baseline model for new conversations.
  - **In-Chat Model Selector Button**:
    - Added a dedicated model selection button stacked vertically on top of the 'Send' button in the chat input area with dynamic tooltip feedback showing the current active model and combo alias.
  - **Interactive Drop-Down Menu with Current Model Highlight**:
    - Clicking the button pops up a menu listing all available models for the current provider (displaying custom aliases when configured).
    - The active model is distinctly highlighted using a checked radio indicator and bold text styling.
  - **Session-Sticky Model Selection**:
    - Selecting a model applies it from then on to all new messages sent in that chat conversation.
    - Switching between conversations restores the last active model used for that conversation.
  - **Automatic Revert on New Chat**:
    - Starting a new conversation automatically reverts the model back to the configured provider default model, while still allowing the user to select any available model at any point.
  - **Model ID Association in Requests and Database**:
    - Dispatches streaming and synchronous AI requests using the explicitly selected model.
    - Accurately associates and records the corresponding `ai_model_id` in SQLite for both user prompts and assistant responses.
  - **Automated Test Coverage**:
    - Added integration tests in `test_chat_history.c` and `test_improvements.c` verifying UI label renaming, in-chat model switching, message dispatch, database recording, and automatic reversion on new chat creation.

---

## [0.1.5] - 2026-10-06

### Added
- **Explicit Provider Authentication Type Architecture (`auth_type`)**:
  - Added explicit `auth_type` attribute to `AIProviderConfig` with extensible bitmask enumeration:
    - `AI_AUTH_NONE` (`1 << 0`): No authentication required (e.g. local Ollama / vLLM deployments).
    - `AI_AUTH_API_KEY` (`1 << 1`): Traditional API key required (Bearer token or provider-specific headers).
    - `AI_AUTH_OAUTH` (`1 << 2`): Reserved for upcoming OAuth login authentication without architectural re-work.
  - **Provider-Specific Auth Constraints**:
    - All cloud AI providers (Google Gemini, OpenAI, Anthropic Claude, Moonshot Kimi) strictly enforce `auth_type = AI_AUTH_API_KEY`.
    - Custom OpenAI-compatible endpoints support flexible auth configurations (`AI_AUTH_NONE` or `AI_AUTH_API_KEY`).
  - **Dynamic Auth Selection in Provider Dialogs**:
    - "Add AI Provider" dialog features an "Auth Type" selector dynamically populating available schemes according to provider protocol. Selecting "None" disables and clears the API Key field.
    - "Edit Key" dialog in Manage Providers supports switching authentication modes for supported providers (e.g., toggling an OpenAI-compatible endpoint between None and API Key).
  - **Intuitive Status Reporting ("Missing API key")**:
    - In "Manage AI Providers" dialog, if a provider's `auth_type` is `API_KEY` but no key is configured, the Status column displays `"Missing API key"` in amber/orange warning text (`#d97706`) rather than misleading `"Check Failed"`.
    - Clicking "Recheck" on a provider with a missing API key presents an informative dialog explaining the missing key rather than issuing an invalid network request.
    - In Preferences provider drop-down combo box, unpassed providers missing an API key display `[Missing API key]` while remaining protected from accidental selection.
  - **Smart Request Header Construction**:
    - OpenAI-compatible chat requests omit the `Authorization: Bearer` header when no key is configured (`auth_type = AI_AUTH_NONE`), ensuring compatibility with strict local servers.
  - **Full KeyFile Persistence & Backward Compatibility**:
    - Serializes `auth_type = none | api_key | oauth` in plugin configuration files.
    - Seamlessly migrates existing legacy configurations without data loss.
  - **Integration Test Suite Extension**:
    - Added comprehensive integration tests in `test_multi_provider_management.c` validating enum conversions, provider requirements, "Missing API key" UI status indicators in tree view and dropdowns, and KeyFile persistence round-trips.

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
