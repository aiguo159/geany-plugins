#ifndef UTILITY_FUNCTIONS_H
#define UTILITY_FUNCTIONS_H

#include <stdbool.h>
#include <glib.h>

#include "markdown_peg.h"

/* utility_functions.h - List manipulation functions, element
 * constructors, and macro definitions for leg markdown parser. */


/* cons - cons an element onto a list, returning pointer to new head */
element * cons(element *new, element *list);

/* reverse - reverse a list, returning pointer to new list */
element *reverse(element *list);
/* concat_string_list - concatenates string contents of list of STR elements.
 * Frees STR elements as they are added to the concatenation. */
GString *concat_string_list(element *list);
/**********************************************************************

  Global variables used in parsing

 ***********************************************************************/

extern char *charbuf;          /* Buffer of characters to be parsed. */
extern element *references;    /* List of link references found. */
extern element *notes;         /* List of footnotes found. */
extern element *parse_result;  /* Results of parse. */
extern int syntax_extensions;  /* Syntax extensions selected. */
extern int in_list_item;       /* Parsing the content of a tight list item. */

/**********************************************************************

  Auxiliary functions for parsing actions.
  These make it easier to build up data structures (including lists)
  in the parsing actions.

 ***********************************************************************/

/* mk_element - generic constructor for element */
element * mk_element(int key);

/* mk_str - constructor for STR element */
element * mk_str(char *string);

/* mk_str_from_list - makes STR element by concatenating a
 * reversed list of strings, adding optional extra newline */
element * mk_str_from_list(element *list, bool extra_newline);

/* mk_list - makes new list with key 'key' and children the reverse of 'lst'.
 * This is designed to be used with cons to build lists in a parser action.
 * The reversing is necessary because cons adds to the head of a list. */
element * mk_list(int key, element *lst);

/* mk_link - constructor for LINK element */
element * mk_link(element *label, char *url, char *title);
/* extension = returns true if extension is selected */
bool extension(int ext);

/* match_inlines - returns true if inline lists match (case-insensitive...) */
bool match_inlines(element *l1, element *l2);

/* Source line tracking (see MARK_POS in markdown_parser.leg).
 * md_pos_marks_begin - reset the mark stack before a parse.
 * md_push_pos_mark - push the input offset where a block starts.
 * md_assign_pos - pop the innermost two marks (the block's end, then its
 *   start) and record them for elt.
 * md_pos_marks_end - convert the recorded offsets into line numbers of
 *   'text' (the string that was parsed), counting from 'first_line'.
 *   Nothing is assigned when first_line <= 0. */
void md_pos_marks_begin(void);
void md_push_pos_mark(int offset);
void md_assign_pos(element *elt);
void md_pos_marks_end(const char *text, int first_line);

/* find_reference - return true if link found in references matching label.
 * 'link' is modified with the matching url and title. */
bool find_reference(link *result, element *label);

/* find_note - return true if note found in notes matching label.
if found, 'result' is set to point to matched note. */

bool find_note(element **result, char *label);

#endif

