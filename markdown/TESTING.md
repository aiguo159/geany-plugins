# Testing the Markdown Plugin

## Unit tests (`test/`)

```bash
cd geany-plugins.git/markdown/test
make check     # build and run all tests
make clean
```

The tests link the sources of `src/` and the peg-markdown library of a
plugin build, found in the source tree or in
`../../../bld-geany-plugins/markdown/peg-markdown/.libs/` (set `PEG_LIB` to
use another one).  Build the plugin first.

| Test | Covers |
|------|--------|
| `test_source_lines` | scroll sync: `data-line` / `data-line-end` of every block type (headings, setext headings, paragraphs, tight/loose/nested lists, block quotes, indented and fenced code, rules, HTML blocks), CRLF and tabs; tables and footnotes keep the line numbers, footnote syntax in code is left alone |
| `test_preprocess` | tables (detection, alignment, cell formatting, math kept for MathJax, missing cells) and footnotes (numbering by first reference also with definitions first, in tables, formatting and reference-style links in footnotes, multi-line footnotes, end of a definition at a blank line or another block, CRLF); labels without blanks; footnote syntax in indented code, also in list items; code spans escaped and not formatted, URLs not formatted, images and autolinks in table cells and footnotes |
| `test_markdown_fixes` | fenced code blocks without a blank line before, `***bold italic***`, paragraphs ended by a fence (but tight list items stay plain) |
| `test_index_feature` | `\index{term}` |
| `test_anchor_ids` | `{#id}` heading anchors |
| `test_heading_anchor_ids` | automatic heading anchors |

## Checking source lines on real documents

Render a document the way the preview does (`markdown_preprocess()`, then
`markdown_to_string(text, EXT_SOURCE_LINES, HTML_FORMAT)`) and compare each
element's `data-line` with the source: the first words of the element must
be on that line, and neither the start nor the end line may be blank.

## Manual test in Geany

1. Open a long Markdown document with headings, lists, tables and code,
   with the preview visible (sidebar or message window).
2. Scroll the editor with the mouse wheel: the preview shows the same part,
   the top/end of both views are reached together.
3. Scroll the preview: the editor follows, without jitter.
4. Type at the bottom of the editor: the preview updates in place (no
   flicker, no jump to the top) and shows the edited line.
5. Click a paragraph or heading in the preview: the caret moves there.
6. Click a link: `#anchors` scroll the preview, other links open outside.
7. Switch between Markdown documents, also in other panels: the preview
   follows the active one and its position.

To log the positions exchanged between the editor and the preview, build
the plugin with `-DEN_DEBUG_LOG` (or uncomment that define in
`src/scroll_sync.h`); the messages go to stderr.
