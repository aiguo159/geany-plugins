# Testing the Markdown Plugin

## Unit tests (`test/`)

```bash
cd geany-plugins.git/markdown/test
make check     # build and run all tests
make clean
```

The tests link the sources of `src/` and the cmark-gfm library of a
plugin build, found in the source tree or in
`../../../bld-geany-plugins/markdown/cmark-gfm/.libs/` (set `CMARK_LIB` to
use another one).  Build the plugin first.  `test_md_webview` needs a
display (it is skipped without one).

| Test | Covers |
|------|--------|
| `test_md_render` | `md_render_html()` with cmark-gfm: tables, footnotes, fenced code, heading ids, raw HTML, and the TeX math protection (`$`, `$$`, `\(`, `\[`; prices and other dollars that are no math, code, links, tables, emphasis around math; the source lines of the math kept) |
| `test_md_webview` | the web view of the preview (`md_webview.h`), with WebKitGTK or, on Windows (MSYS2), WebView2: loading a page, page script messages, running scripts, a script-made link click blocked |
| `test_anchor_ids` | `{#id}` heading anchors |
| `test_heading_anchor_ids` | automatic heading anchors |

### peg-markdown (not tested)

peg-markdown (`configure --enable-peg-markdown`) is kept for reference
only: it is not built by default, not maintained nor tested.  Its tests
(`test_source_lines`, `test_preprocess`, `test_markdown_fixes`,
`test_index_feature`, and `test_md_render_peg`, which is `test_md_render`
with peg-markdown) are not part of `make check`; they are left as they were
and may fail:

```bash
make check-peg PEG_LIB=<build>/markdown/peg-markdown/.libs/libpegmarkdown.a
```

## Checking source lines on real documents

Render a document the way the preview does
(`md_render_html(text, MD_RENDER_SOURCE_LINES)`) and compare each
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
