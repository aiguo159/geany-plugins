# AI-Sidekick CSS Themes Guide

This document describes the CSS theme architecture used by AI-Sidekick for rich previews, HTML exports, and custom styling.

---

## Overview

AI-Sidekick uses a modern, flexible styling architecture:
- **Native GTK Viewer**: Directly integrates with your active GTK theme and user-selected custom fonts for messages, reasoning (`<think>`) blocks, and math equations.
- **Export & Rich Preview Engine**: Uses [Pico.css](https://picocss.com/) along with curated CSS theme stylesheets for clean typography, responsive layout, code highlighting, and MathJax equation formatting when exporting conversations or viewing them in an external browser / WebKit window.

---

## Built-in Themes

AI-Sidekick provides three built-in CSS themes:

1. **Default (`theme-default.css`)**:
   - Leverages Pico.css semantic styling with automatic dark/light mode detection matching your browser or system preferences.
2. **Light (`theme-light.css`)**:
   - Clean, high-contrast light theme with soft blue borders for user prompts and green accents for AI responses.
3. **Dark (`theme-dark.css`)**:
   - Sleek dark theme optimized for low-light coding sessions with cool dark slate backgrounds and subdued borders.

---

## Selecting a Theme

### Quick Selection via Menu
Navigate to:
> **Tools** → **AI-Sidekick** → **Chat Themes** → Select **Default**, **Light**, **Dark**, or **Custom**

The selection takes effect immediately for exported views and rich previews.

### Selection via Preferences Dialog
1. Open Geany preferences:
   > **Tools** → **Plugin Manager** → Select **AI-Sidekick** → Click **Preferences**
2. Locate the **CSS Theme** dropdown.
3. Choose your desired theme.
4. If choosing **Custom**, select your CSS file in the **Custom theme file (CSS)** file chooser.
5. Click **OK** to save.

---

## Creating a Custom Theme

You can write your own CSS theme to match your favorite editor color scheme (e.g., Solarized, Gruvbox, Catppuccin, Nord).

### 1. File Location
You can store your custom CSS file anywhere and select it via the Preferences file chooser, or place it in the default user directory:
```bash
mkdir -p ~/.config/geany/plugins/ai-sidekick/themes/
cp theme-custom.css ~/.config/geany/plugins/ai-sidekick/themes/
```

### 2. Available CSS Selectors

When exporting conversations or rendering HTML previews, AI-Sidekick generates semantic HTML using the following structure:

| Selector | Description |
|---|---|
| `body` | Main container and viewport |
| `article[data-role='user']` | Container for user prompts |
| `article[data-role='ai']` | Container for AI responses |
| `article[data-role='error']` | Error notifications or timeout warnings |
| `article header` | Message header container (author and timestamp) |
| `article header strong` | Author label (`You`, `AI Assistant`, etc.) |
| `article header small` | Message timestamp string |
| `.message-content` | Formatted Markdown body |
| `pre` | Syntax-highlighted code block container |
| `code` | Inline code elements and code block text |
| `.copy-btn` | Interactive "Copy" button rendered on code blocks |
| `details.think-block` | Collapsible reasoning/thinking container (`<think>`) |
| `summary` | Header toggle for collapsible reasoning blocks |
| `div.math-block` | Container for centered MathJax LaTeX equations |

### 3. Pico.css CSS Variables

Themes can override Pico.css CSS variables for rapid consistency:
```css
:root {
    --primary: #3584e4;
    --card-background-color: #242424;
    --muted-color: #9a9996;
    --border-radius: 6px;
    --font-family: monospace;
}
```

### 4. Complete Custom Theme Example (Solarized Dark)

```css
/* Custom Solarized Dark Theme for AI-Sidekick */
body {
    background-color: #002b36;
    color: #839496;
    font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, sans-serif;
    padding: 1rem;
}

article[data-role='user'] {
    background-color: #073642;
    border-left: 4px solid #268bd2;
    border-radius: 6px;
    margin-bottom: 1rem;
    padding: 1rem;
}

article[data-role='ai'] {
    background-color: #073642;
    border-left: 4px solid #859900;
    border-radius: 6px;
    margin-bottom: 1rem;
    padding: 1rem;
}

article header strong {
    color: #b58900;
    font-size: 0.95rem;
}

article header small {
    color: #586e75;
    margin-left: 0.5rem;
}

.message-content {
    line-height: 1.5;
}

pre {
    background-color: #00212b !important;
    border: 1px solid #586e75;
    border-radius: 4px;
    padding: 0.8rem;
    position: relative;
}

code {
    color: #2aa198;
    background-color: rgba(0, 0, 0, 0.2);
}

details.think-block {
    background: #00212b;
    border: 1px dashed #586e75;
    border-radius: 4px;
    padding: 0.5rem;
    margin: 0.5rem 0;
    font-style: italic;
    color: #93a1a1;
}

.copy-btn {
    position: absolute;
    top: 6px;
    right: 6px;
    background: #073642;
    color: #93a1a1;
    border: 1px solid #586e75;
    border-radius: 4px;
    font-size: 0.75rem;
    cursor: pointer;
}
```
