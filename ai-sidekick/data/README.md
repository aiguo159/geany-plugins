# AI-Sidekick CSS Themes

This directory contains CSS theme files for customizing the AI-Sidekick chat display.

## Built-in Themes

### theme-default.css
Minimal theme that relies on Pico.css framework defaults with automatic dark mode support.

### theme-light.css
Light color scheme optimized for daytime use with:
- Blue borders for user messages
- Green borders for AI responses
- Light backgrounds and dark text
- Warm accent colors

### theme-dark.css
Dark color scheme optimized for nighttime coding with:
- Light blue borders for user messages
- Green borders for AI responses
- Dark backgrounds and light text
- Cool accent colors

## Custom Themes

You can create your own custom theme file:

1. Copy one of the existing themes as a template
2. Save it as `theme-custom.css` in one of these locations:
   - User directory: `~/.config/geany/plugins/ai-sidekick/themes/theme-custom.css`
   - System directory: `/usr/share/geany-plugins/ai-sidekick/theme-custom.css`

3. Select "Custom" in the plugin configuration dialog

## CSS Selectors

### Message Containers
```css
article[data-role='user']   /* User messages */
article[data-role='ai']     /* AI responses */
article[data-role='error']  /* Error messages */
```

### Message Elements
```css
article header              /* Message header (name + timestamp) */
article header strong       /* User/AI name */
article header small        /* Timestamp */
.message-content            /* Message body */
```

### Code Blocks
```css
pre                         /* Code block container */
code                        /* Inline code or code block content */
.copy-btn                   /* Copy button on code blocks */
```

### Body
```css
body                        /* Main container */
```

## Pico.css Variables

You can use Pico.css CSS variables for consistency:

```css
var(--primary)              /* Primary color */
var(--secondary)            /* Secondary color */
var(--card-background-color)/* Card backgrounds */
var(--muted-color)          /* Muted text */
var(--border-radius)        /* Border radius */
```

## Example Custom Theme

```css
/* Custom Solarized Theme */
body {
    background-color: #002b36;
    color: #839496;
}

article[data-role='user'] {
    background-color: #073642;
    border-left: 4px solid #268bd2;
}

article[data-role='ai'] {
    background-color: #073642;
    border-left: 4px solid #859900;
}

article header strong {
    color: #b58900;
}

pre {
    background-color: #073642 !important;
    border: 1px solid #586e75;
}
```

## Installation Locations

### System-wide (requires root)
```bash
sudo cp theme-*.css /usr/share/geany-plugins/ai-sidekick/
```

### User-specific
```bash
mkdir -p ~/.config/geany/plugins/ai-sidekick/themes
cp theme-custom.css ~/.config/geany/plugins/ai-sidekick/themes/
```

The plugin checks the user directory first, then falls back to the system directory.
