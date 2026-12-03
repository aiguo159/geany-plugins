/*
 * math_protect.h - Keep TeX math away from the Markdown parser
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef MARKDOWN_MATH_PROTECT_H
#define MARKDOWN_MATH_PROTECT_H

#include <glib.h>

G_BEGIN_DECLS

/**
 * Replace the TeX math of a Markdown text by placeholders, so that the
 * Markdown parser does not take its backslashes, underscores and asterisks
 * for Markdown (MathJax renders it in the page).  Math is what MathJax is
 * configured for: $$...$$ and \[...\] (display), \(...\) and $...$ (inline;
 * as with Pandoc, a $ must be followed by a non-space, the closing $
 * preceded by one and not followed by a digit, and a $ after a space ends
 * the search, so that "$5 and $10" and "$5 and $n$" are no math, but $n$
 * is; "$ x $" with spaces inside is no math either).  \[...\] needs
 * TeX-like content (escaped brackets as in "see \[1\]" are no math).  Math
 * does not span a blank line (also in a block quote), does not go on after
 * a heading or GFM table row (a header row with a delimiter row, and the
 * rows after it), nor into one or a nested quote, nor over a | of a table
 * row; inline math not into a line that starts another block (a list item,
 * quote, code fence, setext heading underline, footnote definition...).
 * Math is not looked for in code, raw HTML (HTML blocks of script, style,
 * pre and textarea elements and comments, inline comments, tags of HTML
 * elements in CommonMark's syntax, inline script, style, textarea, title,
 * svg and math elements), autolinks, link destinations with a math
 * delimiter and bare URLs.  In a table row, \| in math is | (as GFM
 * unescapes it in cells).
 *
 * A $ that is no math (a price, an escaped \$) gets a mark after it, and
 * is restored as <span>$</span> (a plain $ in attributes): MathJax pairs
 * any two $ of a text, but not over an element.
 *
 * The placeholders keep the line breaks of the math, so that the source
 * lines of the following blocks stay the same (and block quote markers and
 * indentation, which the math leaves out).
 *
 * @param text Markdown text
 * @param maths Array of strings with g_free() as free function, receives the
 *        math (with its delimiters)
 * @return The text with placeholders, must be freed with g_free()
 */
gchar *markdown_protect_math(const gchar *text, GPtrArray *maths);

/**
 * Put the math back into the HTML made from a text with placeholders,
 * escaped for HTML.  A placeholder that the parser split (at odd Markdown)
 * gets its math where it starts, its other parts are dropped.
 * @param html HTML with placeholders, freed by this function
 * @param maths The math of the placeholders
 * @return The HTML with the math, must be freed with g_free()
 */
gchar *markdown_restore_math(gchar *html, GPtrArray *maths);

G_END_DECLS

#endif /* MARKDOWN_MATH_PROTECT_H */
