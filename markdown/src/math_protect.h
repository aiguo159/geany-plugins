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
 * a $ must be followed by a non-space, the closing $ preceded by one and not
 * followed by a digit, so that "$5 and $10" is no math).  Math does not span
 * a blank line and is not looked for in code.
 *
 * The placeholders keep the line breaks of the math, so that the source
 * lines of the following blocks stay the same.
 *
 * @param text Markdown text
 * @param maths Array of strings with g_free() as free function, receives the
 *        math (with its delimiters)
 * @return The text with placeholders, must be freed with g_free()
 */
gchar *markdown_protect_math(const gchar *text, GPtrArray *maths);

/**
 * Put the math back into the HTML made from a text with placeholders,
 * escaped for HTML.
 * @param html HTML with placeholders, freed by this function
 * @param maths The math of the placeholders
 * @return The HTML with the math, must be freed with g_free()
 */
gchar *markdown_restore_math(gchar *html, GPtrArray *maths);

G_END_DECLS

#endif /* MARKDOWN_MATH_PROTECT_H */
