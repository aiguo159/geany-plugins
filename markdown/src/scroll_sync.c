/*
 * scroll_sync.c - Scroll synchronization for Geany Markdown plugin
 *
 * Copyright 2024 The Geany contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * See scroll_sync.h for an overview.
 */

#include "scroll_sync.h"

#define SSM(sci, msg, w, l) scintilla_send_message((sci), (msg), (uptr_t) (w), (sptr_t) (l))

/* Number of display lines of the document (wrapped lines count several
 * times, folded lines do not count) */
static gint get_display_line_count(ScintillaObject *sci)
{
	gint last = (gint) SSM(sci, SCI_GETLINECOUNT, 0, 0) - 1;

	return (gint) SSM(sci, SCI_VISIBLEFROMDOCLINE, last, 0) +
		MAX(1, (gint) SSM(sci, SCI_WRAPCOUNT, last, 0));
}

/* Convert a fractional display line into a fractional 1-based source line */
static gdouble display_to_source_line(ScintillaObject *sci, gdouble display_line)
{
	gint n_display = get_display_line_count(sci);
	gint display, doc_line, wraps;

	if (display_line >= n_display)
		return SSM(sci, SCI_GETLINECOUNT, 0, 0) + 1.0;
	if (display_line < 0)
		display_line = 0;

	display = (gint) display_line;
	doc_line = (gint) SSM(sci, SCI_DOCLINEFROMVISIBLE, display, 0);
	wraps = MAX(1, (gint) SSM(sci, SCI_WRAPCOUNT, doc_line, 0));
	/* first display line of doc_line */
	display_line -= SSM(sci, SCI_VISIBLEFROMDOCLINE, doc_line, 0);

	return doc_line + 1 + CLAMP(display_line / wraps, 0.0, 1.0);
}

/* Convert a fractional 1-based source line into a fractional display line */
static gdouble source_to_display_line(ScintillaObject *sci, gdouble line)
{
	gint n_lines = (gint) SSM(sci, SCI_GETLINECOUNT, 0, 0);
	gint doc_line, wraps;

	if (line >= n_lines + 1)
		return get_display_line_count(sci);
	if (line < 1)
		line = 1;

	doc_line = (gint) line - 1;
	wraps = MAX(1, (gint) SSM(sci, SCI_WRAPCOUNT, doc_line, 0));
	return SSM(sci, SCI_VISIBLEFROMDOCLINE, doc_line, 0) + (line - 1 - doc_line) * wraps;
}

/* Lines that fit in the view, and the largest possible first visible line */
static void get_view_extent(ScintillaObject *sci, gint *on_screen, gint *max_first)
{
	gint n_display = get_display_line_count(sci);

	*on_screen = MAX(1, (gint) SSM(sci, SCI_LINESONSCREEN, 0, 0));
	if (SSM(sci, SCI_GETENDATLASTLINE, 0, 0))
		*max_first = MAX(0, n_display - *on_screen);
	else
		*max_first = MAX(0, n_display - 1);
}

void scroll_sync_get_editor_pos(ScintillaObject *sci, gboolean with_caret, ScrollSyncPos *pos)
{
	gint first = (gint) SSM(sci, SCI_GETFIRSTVISIBLELINE, 0, 0);
	gint on_screen, max_first;

	get_view_extent(sci, &on_screen, &max_first);
	/* The anchor moves from the top of the view to its bottom while
	 * scrolling from the top of the document to its end */
	if (SSM(sci, SCI_GETENDATLASTLINE, 0, 0))
		pos->frac = max_first > 0 ? CLAMP((gdouble) first / max_first, 0.0, 1.0) : 0.0;
	else
	{
		/* The view can scroll past the end: reach frac = 1 when the end of
		 * the document gets to the bottom of the view */
		gint n_display = get_display_line_count(sci);
		gint full = MAX(0, n_display - on_screen);
		pos->frac = full > 0 ? CLAMP((gdouble) first / full, 0.0, 1.0) : 0.0;
	}
	pos->line = display_to_source_line(sci, first + pos->frac * on_screen);

	pos->caret = 0;
	if (with_caret)
	{
		gint caret = (gint) SSM(sci, SCI_GETCURRENTPOS, 0, 0);
		gint line = (gint) SSM(sci, SCI_LINEFROMPOSITION, caret, 0);
		gint y = (gint) SSM(sci, SCI_POINTYFROMPOSITION, 0, caret);
		gint line_height = MAX(1, (gint) SSM(sci, SCI_TEXTHEIGHT, line, 0));

		if (y >= 0 && y < on_screen * line_height)
		{
			gint start = (gint) SSM(sci, SCI_POSITIONFROMLINE, line, 0);
			gint end = (gint) SSM(sci, SCI_GETLINEENDPOSITION, line, 0);

			pos->caret = line + 1 + (gdouble) (caret - start) / (end - start + 1);
		}
	}
	DBG_FMT_LOG("SCROLL_SYNC: editor first=%d on_screen=%d max_first=%d -> line %.2f at %.2f, caret %.2f",
		first, on_screen, max_first, pos->line, pos->frac, pos->caret);
}

void scroll_sync_scroll_editor(ScintillaObject *sci, gdouble line, gdouble frac)
{
	gint on_screen, max_first, first;

	get_view_extent(sci, &on_screen, &max_first);
	first = (gint) (source_to_display_line(sci, line) - frac * on_screen + 0.5);
	first = CLAMP(first, 0, max_first);
	DBG_FMT_LOG("SCROLL_SYNC: preview line %.2f at %.2f -> editor first=%d", line, frac, first);
	if (first != (gint) SSM(sci, SCI_GETFIRSTVISIBLELINE, 0, 0))
		SSM(sci, SCI_SETFIRSTVISIBLELINE, first, 0);
}

void scroll_sync_goto_line(ScintillaObject *sci, gint line, gdouble frac)
{
	gint n_lines = (gint) SSM(sci, SCI_GETLINECOUNT, 0, 0);
	gint pos;

	line = CLAMP(line, 1, n_lines);
	SSM(sci, SCI_ENSUREVISIBLE, line - 1, 0);
	pos = (gint) SSM(sci, SCI_POSITIONFROMLINE, line - 1, 0);
	SSM(sci, SCI_SETEMPTYSELECTION, pos, 0);
	SSM(sci, SCI_CHOOSECARETX, 0, 0);
	scroll_sync_scroll_editor(sci, line, frac);
}

void scroll_sync_get_editor_state(ScintillaObject *sci, ScrollSyncEditorState *state)
{
	state->first_visible = (gint) SSM(sci, SCI_GETFIRSTVISIBLELINE, 0, 0);
	state->caret_pos = (gint) SSM(sci, SCI_GETCURRENTPOS, 0, 0);
}

gboolean scroll_sync_editor_state_equal(const ScrollSyncEditorState *a, const ScrollSyncEditorState *b)
{
	return a->first_visible == b->first_visible && a->caret_pos == b->caret_pos;
}

/* The preview side of scroll sync, injected into the preview page */
static const gchar preview_script[] =
	"(function () {\n"
	"	'use strict';\n"
	"\n"
	"	if (window.geanyMarkdown)\n"
	"		return;\n"
	"\n"
	"	var CONTENT_ID = 'geany-markdown-content';\n"
	"\n"
	"	var nLines = 0;		/* number of lines of the source */\n"
	"	var points = null;	/* [{line, y}]: source line -> page offset, both increasing */\n"
	"	var pointsKey = '';\n"
	"	var request = null;	/* last position requested by the editor */\n"
	"	var following = false;	/* false once the user scrolled the preview */\n"
	"	var expectedY = -1;	/* scroll offset we set ourselves */\n"
	"	var reportQueued = false;\n"
	"\n"
	"	/* Messages to the plugin: \"key=value&...\" with URI-encoded values,\n"
	"	 * posted with the function of the web engine (md_webview.h) */\n"
	"	function post(msg) {\n"
	"		var fields = [];\n"
	"		for (var key in msg)\n"
	"			fields.push(key + '=' + encodeURIComponent(String(msg[key])));\n"
	"		try {\n"
	"			window.geanyMarkdownPost(fields.join('&'));\n"
	"		} catch (e) {\n"
	"		}\n"
	"	}\n"
	"\n"
	"	function root() {\n"
	"		return document.getElementById(CONTENT_ID) || document.body;\n"
	"	}\n"
	"\n"
	"	function scroller() {\n"
	"		return document.scrollingElement || document.documentElement;\n"
	"	}\n"
	"\n"
	"	function maxScroll() {\n"
	"		return Math.max(0, scroller().scrollHeight - window.innerHeight);\n"
	"	}\n"
	"\n"
	"	/* Build the table of (source line, page offset) points from the\n"
	"	 * data-line / data-line-end attributes of the rendered blocks. */\n"
	"	function getPoints() {\n"
	"		var r = root();\n"
	"		var height = scroller().scrollHeight;\n"
	"		var key = height + ':' + r.offsetWidth + ':' + nLines;\n"
	"		if (points && key === pointsKey)\n"
	"			return points;\n"
	"\n"
	"		var els = r.querySelectorAll('[data-line]');\n"
	"		var sy = window.scrollY;\n"
	"		var blocks = new Map();\n"
	"		var i;\n"
	"\n"
	"		for (i = 0; i < els.length; i++) {\n"
	"			var el = els[i];\n"
	"			var line = parseInt(el.getAttribute('data-line'), 10);\n"
	"			/* Ignore blocks generated after the end of the source (footnotes) */\n"
	"			if (!(line > 0) || (nLines > 0 && line > nLines))\n"
	"				continue;\n"
	"			var rects = el.getClientRects();\n"
	"			if (rects.length === 0)\n"
	"				continue;\n"
	"			var end = parseInt(el.getAttribute('data-line-end'), 10);\n"
	"			var rect = el.getBoundingClientRect();\n"
	"			var b = blocks.get(line);\n"
	"			if (!b) {\n"
	"				blocks.set(line, {\n"
	"					line: line,\n"
	"					end: end >= line ? end : line,\n"
	"					top: rect.top + sy,\n"
	"					bottom: rect.bottom + sy\n"
	"				});\n"
	"			} else {\n"
	"				/* Nested blocks starting on the same line (list > item >\n"
	"				 * paragraph): the outermost gives the top, the innermost\n"
	"				 * (coming last) gives the end. */\n"
	"				b.top = Math.min(b.top, rect.top + sy);\n"
	"				b.end = end >= line ? end : line;\n"
	"				b.bottom = rect.bottom + sy;\n"
	"			}\n"
	"		}\n"
	"\n"
	"		/* kind orders points on the same line: the end of the document\n"
	"		 * first, then block starts, then block ends. */\n"
	"		var cand = [{ line: 0, y: 0, kind: 1 }];\n"
	"		var last = 0;\n"
	"		blocks.forEach(function (b) {\n"
	"			cand.push({ line: b.line, y: b.top, kind: 1 });\n"
	"			if (b.bottom > b.top)\n"
	"				cand.push({ line: b.end + 1, y: b.bottom, kind: 2 });\n"
	"			last = Math.max(last, b.end + 1);\n"
	"		});\n"
	"		cand.push({ line: Math.max(nLines + 1, last), y: height, kind: 0 });\n"
	"		cand.sort(function (a, b) {\n"
	"			return a.line - b.line || a.kind - b.kind || a.y - b.y;\n"
	"		});\n"
	"\n"
	"		points = [];\n"
	"		for (i = 0; i < cand.length; i++) {\n"
	"			var prev = points[points.length - 1];\n"
	"			if (prev && (cand[i].line === prev.line || cand[i].y < prev.y))\n"
	"				continue;\n"
	"			points.push(cand[i]);\n"
	"		}\n"
	"		/* Make sure the end of the document is mapped */\n"
	"		if (points[points.length - 1].y < height)\n"
	"			points.push({ line: points[points.length - 1].line + 1, y: height });\n"
	"		pointsKey = key;\n"
	"		return points;\n"
	"	}\n"
	"\n"
	"	/* Index of the last point whose field 'k' is <= v */\n"
	"	function search(p, k, v) {\n"
	"		var lo = 0, hi = p.length - 1;\n"
	"		if (v < p[0][k])\n"
	"			return -1;\n"
	"		while (lo < hi) {\n"
	"			var mid = (lo + hi + 1) >> 1;\n"
	"			if (p[mid][k] <= v)\n"
	"				lo = mid;\n"
	"			else\n"
	"				hi = mid - 1;\n"
	"		}\n"
	"		return lo;\n"
	"	}\n"
	"\n"
	"	function yForLine(line) {\n"
	"		var p = getPoints();\n"
	"		var i = search(p, 'line', line);\n"
	"		if (i < 0)\n"
	"			return p[0].y;\n"
	"		if (i >= p.length - 1)\n"
	"			return p[p.length - 1].y;\n"
	"		var a = p[i], b = p[i + 1];\n"
	"		return a.y + (b.y - a.y) * (line - a.line) / (b.line - a.line);\n"
	"	}\n"
	"\n"
	"	function lineForY(y) {\n"
	"		var p = getPoints();\n"
	"		var i = search(p, 'y', y);\n"
	"		if (i < 0)\n"
	"			return p[0].line;\n"
	"		if (i >= p.length - 1)\n"
	"			return p[p.length - 1].line;\n"
	"		var a = p[i], b = p[i + 1];\n"
	"		if (b.y <= a.y)\n"
	"			return a.line;\n"
	"		return a.line + (b.line - a.line) * (y - a.y) / (b.y - a.y);\n"
	"	}\n"
	"\n"
	"	function scrollToY(y) {\n"
	"		y = Math.max(0, Math.min(Math.round(y), maxScroll()));\n"
	"		if (Math.abs(window.scrollY - y) >= 1)\n"
	"			window.scrollTo(window.scrollX, y);\n"
	"		expectedY = window.scrollY;\n"
	"	}\n"
	"\n"
	"	function applyRequest() {\n"
	"		var h = window.innerHeight;\n"
	"		var y = yForLine(request.line) - request.frac * h;\n"
	"\n"
	"		if (request.caret > 0) {\n"
	"			/* Keep the caret line visible */\n"
	"			var cy = yForLine(request.caret);\n"
	"			var margin = Math.min(h / 5, 80);\n"
	"			if (cy < y + margin)\n"
	"				y = cy - margin;\n"
	"			else if (cy > y + h - margin)\n"
	"				y = cy - h + margin;\n"
	"		}\n"
	"		scrollToY(y);\n"
	"	}\n"
	"\n"
	"	/* Show source line 'line' at 'frac' of the view height */\n"
	"	function sync(line, frac, caret) {\n"
	"		if (!(line > 0))\n"
	"			return;\n"
	"		request = { line: line, frac: frac, caret: caret };\n"
	"		following = true;\n"
	"		applyRequest();\n"
	"	}\n"
	"\n"
	"	function onLayoutChanged() {\n"
	"		points = null;\n"
	"		if (following && request)\n"
	"			applyRequest();\n"
	"		else\n"
	"			expectedY = window.scrollY;\n"
	"	}\n"
	"\n"
	"	function typeset(el) {\n"
	"		var mj = window.MathJax;\n"
	"		if (mj && mj.Hub && mj.Hub.Queue && /^2\\./.test(mj.version || '')) {\n"
	"			/* MathJax 2 (MathJax 3 can have a Hub stub for v2 code) */\n"
	"			mj.Hub.Queue(['Typeset', mj.Hub, el], onLayoutChanged);\n"
	"			return;\n"
	"		}\n"
	"		if (!mj || !mj.typesetPromise || !mj.startup || !mj.startup.promise)\n"
	"			return;\n"
	"		mj.startup.promise = mj.startup.promise.then(function () {\n"
	"			if (mj.typesetClear)\n"
	"				mj.typesetClear();\n"
	"			return mj.typesetPromise([el]);\n"
	"		}).then(onLayoutChanged).catch(function () {});\n"
	"	}\n"
	"\n"
	"	/* Replace the content, then show the editor position (if line > 0) */\n"
	"	function update(html, lines, line, frac, caret) {\n"
	"		var r = root();\n"
	"		nLines = lines;\n"
	"		r.setAttribute('data-lines', String(lines));\n"
	"		r.innerHTML = html;\n"
	"		points = null;\n"
	"		try {\n"
	"			typeset(r);\n"
	"		} catch (e) {\n"
	"			/* a broken MathJax must not stop the update */\n"
	"		}\n"
	"		/* for templates processing the content (see the README) */\n"
	"		document.dispatchEvent(new CustomEvent('geany-markdown-update', { detail: r }));\n"
	"		if (line > 0)\n"
	"			sync(line, frac, caret);\n"
	"		else {\n"
	"			/* Not following the editor: keep the scroll position */\n"
	"			following = false;\n"
	"			onLayoutChanged();\n"
	"		}\n"
	"	}\n"
	"\n"
	"	function report() {\n"
	"		reportQueued = false;\n"
	"		var h = window.innerHeight;\n"
	"		var max = maxScroll();\n"
	"		var frac = max > 0 ? Math.min(1, Math.max(0, window.scrollY / max)) : 0;\n"
	"		post({\n"
	"			type: 'scroll',\n"
	"			line: lineForY(window.scrollY + frac * h),\n"
	"			frac: frac,\n"
	"			y: window.scrollY\n"
	"		});\n"
	"	}\n"
	"\n"
	"	function onScroll() {\n"
	"		/* Ignore the scroll events caused by ourselves */\n"
	"		if (expectedY >= 0 && Math.abs(window.scrollY - expectedY) < 2)\n"
	"			return;\n"
	"		expectedY = -1;\n"
	"		following = false;\n"
	"		if (!reportQueued) {\n"
	"			reportQueued = true;\n"
	"			window.requestAnimationFrame(report);\n"
	"		}\n"
	"	}\n"
	"\n"
	"	/* Links within the page are scrolled to here; other links navigate,\n"
	"	 * which the plugin turns into opening them outside of the preview. */\n"
	"	function onLinkClicked(ev, a) {\n"
	"		var href = a.getAttribute('href');\n"
	"		if (href.charAt(0) !== '#')\n"
	"			return;\n"
	"		ev.preventDefault();\n"
	"		var id = href.substring(1);\n"
	"		try {\n"
	"			id = decodeURIComponent(id);\n"
	"		} catch (e) {\n"
	"			/* malformed escapes such as '#100%': use the id as it is */\n"
	"		}\n"
	"		var target = document.getElementById(id) || document.getElementsByName(id)[0];\n"
	"		if (target)\n"
	"			target.scrollIntoView({ block: 'start' });\n"
	"	}\n"
	"\n"
	"	function onClick(ev) {\n"
	"		if (ev.button !== 0 || ev.defaultPrevented)\n"
	"			return;\n"
	"		var a = ev.target.closest ? ev.target.closest('a[href]') : null;\n"
	"		if (a) {\n"
	"			onLinkClicked(ev, a);\n"
	"			return;\n"
	"		}\n"
	"		var sel = window.getSelection();\n"
	"		if (sel && !sel.isCollapsed)\n"
	"			return;\n"
	"		following = false;\n"
	"		post({\n"
	"			type: 'click',\n"
	"			line: Math.max(1, Math.floor(lineForY(ev.pageY))),\n"
	"			frac: ev.clientY / window.innerHeight\n"
	"		});\n"
	"	}\n"
	"\n"
	"	window.geanyMarkdown = {\n"
	"		update: update,\n"
	"		sync: sync,\n"
	"		scrollTo: scrollToY,\n"
	"		/* for testing */\n"
	"		yForLine: yForLine,\n"
	"		lineForY: lineForY,\n"
	"		points: getPoints\n"
	"	};\n"
	"\n"
	"	var r = root();\n"
	"	nLines = parseInt(r.getAttribute('data-lines'), 10) || 0;\n"
	"	if (window.ResizeObserver)\n"
	"		new ResizeObserver(onLayoutChanged).observe(r);\n"
	"	window.addEventListener('resize', onLayoutChanged);\n"
	"	window.addEventListener('scroll', onScroll, { passive: true });\n"
	"	document.addEventListener('click', onClick);\n"
	"	/* The serial tells this page from the one it replaces */\n"
	"	post({ type: 'ready', serial: parseInt(r.getAttribute('data-serial'), 10) || 0 });\n"
	"})();\n";

const gchar *scroll_sync_get_script(void)
{
	return preview_script;
}
