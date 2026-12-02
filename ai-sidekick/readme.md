# AI-Sidekick Plugin for Geany

**AI-Sidekick** is an AI coding assistant plugin built natively for the [Geany IDE](https://www.geany.org/). It embeds multi-provider conversational AI capabilities directly into Geany's sidebar or message window, helping you write, explain, refactor, and debug code without context-switching away from your editor.

---

## Key Features

- **Lightweight Native GTK3 Interface**:
  - Built with pure GTK3 widgets (`GtkListBox`, `GtkTextView`, Pango markup).
  - Eliminates heavy browser web-process overhead (uses <5MB RAM instead of 150MB+), preventing memory bloat and browser engine crashes.
- **Real-Time Streaming & Interactive Queue**:
  - Live Server-Sent Events (SSE) streaming shows responses as they are generated.
  - Interactive **Stop** button cancels generation mid-stream.
  - Request queueing allows you to submit follow-up prompts while an AI response is being generated.
- **Multi-Provider AI Architecture**:
  - Built-in presets for **Google Gemini**, **OpenAI**, **Anthropic Claude**, **Moonshot Kimi**, and **OpenAI-compatible endpoints**.
  - Full support for local models via **Ollama**, **LM Studio**, **LocalAI**, **vLLM**, or third-party routers like **OpenRouter** and **DeepSeek**.
- **Live Endpoint Verification & Model Whitelisting**:
  - Click **Check** in the provider manager to test your API key and connection asynchronously.
  - Discover available models and filter visible models per provider.
- **Rich Markdown, Code & Reasoning Display**:
  - Formatted text with headers, lists, bold, italics, and blockquotes.
  - Syntax-highlighted code blocks with dedicated one-click **Copy** buttons.
  - Collapsible `<think>` blocks for reasoning models (DeepSeek-R1, OpenAI o-series) with a global **Hide Thoughts** toggle.
  - Formatted LaTeX math blocks with monospace font and on-demand browser rendering via MathJax 3.x.
- **Persistent Chat History & 5-Way Docking**:
  - SQLite3-backed conversation storage (`chat_history.db`) with automatic session naming based on prompt content.
  - Flexible History view: use it as a floating modal window or dock it alongside chat (**Dock Left**, **Dock Right**, **Dock Top**, or **Dock Bottom**).
  - Search filter across historical conversation titles and timestamps.
- **Fast Navigation & Export**:
  - **"Jump to ▾"** toolbar menu to instantly jump between user questions in long sessions.
  - Export conversations to clean Markdown (`.md`) or standalone styled HTML (`.html`).
  - Optional standalone WebKit preview module (`ai_sidekick_webkit.so`) or seamless fallback to your system web browser.
- **Typography & Theme Customization**:
  - Customize separate font families and point sizes for chat messages, thought blocks, and math expressions.
  - CSS themes (Default/Pico.css auto, Light, Dark, and Custom CSS) for HTML exports and rich previews.

---

## Configuring AI Providers

To set up an AI provider:

1. Open Plugin Preferences in Geany:
   > **Tools** → **Plugin Manager** → select **AI-Sidekick** → click **Preferences**
   > *(or through Geany's main Preferences under the AI-Sidekick section)*

2. In the **AI Model Provider** section:
   - Click **Add** to configure a new provider.
   - Choose the provider type from the dropdown:
     - **Google Gemini**: Enter your Gemini API key.
     - **OpenAI**: Enter your OpenAI API key.
     - **Claude**: Enter your Anthropic API key.
     - **Kimi**: Enter your Moonshot AI API key.
     - **OpenAI-compatible**: For local servers (Ollama, LM Studio) or proxy services (OpenRouter, DeepSeek). Enter the API key (or `ollama` if none is required) and the API base URL (e.g. `http://localhost:11434/v1` or `https://openrouter.ai/api/v1`).
3. Click **Check**:
   - The plugin verifies the endpoint and API key.
   - Upon success, it fetches all available models and displays the model count.
4. Click **OK** to save the provider.
5. In the **Model** dropdown, select your active model. Use the **Manage** button if you want to whitelist specific models or edit provider details.

---

## Usage Guide & Helpful Tips

### Keyboard Shortcuts
- **Send Message**: Press <kbd>Enter</kbd> in the message input area.
- **Insert Newline**: Press <kbd>Shift</kbd> + <kbd>Enter</kbd> (or <kbd>Ctrl</kbd> + <kbd>Enter</kbd>) to insert a newline without sending.

### Interactive Generation Controls
- **Stop Generation**: While the AI is generating a response, click the red **Stop** button next to the spinner to cancel immediately.
- **Queueing Prompts**: You don't have to wait for the model to finish speaking before entering another question. Type and send your next prompt; it will be queued and sent automatically once the current response completes.

### Fast Navigation & Organization
- **Jump to Prompt**: In long chats, click **Jump to ▾** on the top toolbar to open a dropdown of all your prompts and scroll straight to any of them.
- **Toggle Reasoning**: Toggle the **Hide Thoughts** checkbox on the toolbar to show or hide `<think>` reasoning traces from reasoning models.
- **History Panel Docking**: Click **History** on the toolbar to open past conversations. Click the pin icon in the History header to dock it to the left, right, top, or bottom of the chat panel.

### Math Equations & Rich Previews
- **LaTeX Math Equations**: If a response contains LaTeX formulas, click the browser button next to the message to open and render the formulas in your default web browser using MathJax.
- **Rich HTML Preview**: Click the menu button (**☰**) and select **Rich Preview** to view the rendered HTML via the optional WebKit preview module or your default browser.
- **Reposition Panel**: Click the menu button (**☰**) and select **Reposition** to move the AI-Sidekick panel between Geany's Sidebar and bottom Message Window.

### Custom Fonts & Themes
- **Custom Fonts**: In Preferences under **Fonts & Sizes**, customize font family and size for:
  - **Messages**: General text font for conversation items.
  - **Thought process**: Monospace or italicized font for reasoning blocks.
  - **Math equations**: Font used inside LaTeX equation boxes.
- **Themes**: Switch between Default, Light, Dark, or Custom CSS themes via **Tools** → **AI-Sidekick** → **Chat Themes**. See [docs/themes.md](docs/themes.md) for details on creating custom themes.

---

## Installation & Build

AI-Sidekick is built as part of the `geany-plugins` suite:

```bash
cd geany-plugins.git
make -j16
```

To quickly install the compiled plugin during development (then restart Geany; use `install`, not `cp`, see the [Developer Guide](docs/dev_guide.md)):
```bash
install -m 755 geany-plugins.git/ai-sidekick/src/.libs/ai_sidekick.so /opt/lib/geany/
install -m 644 geany-plugins.git/ai-sidekick/src/ai_sidekick.la /opt/lib/geany/
```

For full build requirements, dependencies, and architecture documentation, see the [Developer Guide](docs/dev_guide.md).

---

## Documentation

- [Developer Guide](docs/dev_guide.md): Build details, architecture, module breakdown, and technical decisions.
- [Changelog](docs/changelog.md): Chronological history of releases, features, and fixes.
- [CSS Themes Guide](docs/themes.md): Theme architecture and custom CSS authoring.
- [AI Agent Guide](AGENTS.md): Coding guidelines and instructions for AI developer agents.
