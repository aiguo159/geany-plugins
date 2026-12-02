/* utility_functions.c - List manipulation functions, element
 * constructors, and macro definitions for leg markdown parser. */

#include "utility_functions.h"
#include "markdown_peg.h"

#include <string.h>
#include <assert.h>


/**********************************************************************

  List manipulation functions

 ***********************************************************************/

/* cons - cons an element onto a list, returning pointer to new head */
element * cons(element *new, element *list) {
    assert(new != NULL);
    new->next = list;
    return new;
}

/* reverse - reverse a list, returning pointer to new list */
element *reverse(element *list) {
    element *new = NULL;
    element *next = NULL;
    while (list != NULL) {
        next = list->next;
        new = cons(list, new);
        list = next;
    }
    return new;
}

/* concat_string_list - concatenates string contents of list of STR elements.
 * Frees STR elements as they are added to the concatenation. */
GString *concat_string_list(element *list) {
    GString *result;
    element *next;
    result = g_string_new("");
    while (list != NULL) {
        assert(list->key == STR);
        assert(list->contents.str != NULL);
        g_string_append(result, list->contents.str);
        next = list->next;
        free_element(list);
        list = next;
    }
    return result;
}

/**********************************************************************

  Global variables used in parsing

 ***********************************************************************/

char *charbuf = "";     /* Buffer of characters to be parsed. */
element *references = NULL;    /* List of link references found. */
element *notes = NULL;         /* List of footnotes found. */
element *parse_result;  /* Results of parse. */
int syntax_extensions;  /* Syntax extensions selected. */
int in_list_item;       /* Parsing the content of a tight list item. */

/**********************************************************************

  Auxiliary functions for parsing actions.
  These make it easier to build up data structures (including lists)
  in the parsing actions.

 ***********************************************************************/

/* mk_element - generic constructor for element */
element * mk_element(int key) {
    element *result = malloc(sizeof(element));
    result->key = key;
    result->children = NULL;
    result->next = NULL;
    result->contents.str = NULL;
	result->line = 0;
	result->line_end = 0;
    return result;
}

/* mk_str - constructor for STR element */
element * mk_str(char *string) {
    element *result;
    assert(string != NULL);
    result = mk_element(STR);
    result->contents.str = strdup(string);
    return result;
}

/* mk_str_from_list - makes STR element by concatenating a
 * reversed list of strings, adding optional extra newline */
element * mk_str_from_list(element *list, bool extra_newline) {
    element *result;
    GString *c = concat_string_list(reverse(list));
    if (extra_newline)
        g_string_append(c, "\n");
    result = mk_element(STR);
    result->contents.str = c->str;
    g_string_free(c, false);
    return result;
}

/* mk_list - makes new list with key 'key' and children the reverse of 'lst'.
 * This is designed to be used with cons to build lists in a parser action.
 * The reversing is necessary because cons adds to the head of a list. */
element * mk_list(int key, element *lst) {
    element *result;
    result = mk_element(key);
    result->children = reverse(lst);
    return result;
}

/* mk_link - constructor for LINK element */
element * mk_link(element *label, char *url, char *title) {
    element *result;
    result = mk_element(LINK);
    result->contents.link = malloc(sizeof(link));
    result->contents.link->label = label;
    result->contents.link->url = strdup(url);
    result->contents.link->title = strdup(title);
    return result;
}

/**********************************************************************

  Source line tracking

 ***********************************************************************/

typedef struct {
	element *elt;
	int offset;       /* where the block starts */
	int end_offset;   /* where the block ends (including trailing blank lines) */
} pos_record;

static GArray *pos_marks = NULL;     /* stack of int offsets */
static GArray *pos_records = NULL;   /* pos_record, filled by md_assign_pos() */

void md_pos_marks_begin(void) {
	if (pos_marks == NULL) {
		pos_marks = g_array_new(FALSE, FALSE, sizeof(int));
		pos_records = g_array_new(FALSE, FALSE, sizeof(pos_record));
	}
	g_array_set_size(pos_marks, 0);
	g_array_set_size(pos_records, 0);
}

void md_push_pos_mark(int offset) {
	if (pos_marks != NULL)
		g_array_append_val(pos_marks, offset);
}

static int pop_pos_mark(void) {
	int offset;
	if (pos_marks == NULL || pos_marks->len == 0)
		return -1;
	offset = g_array_index(pos_marks, int, pos_marks->len - 1);
	g_array_set_size(pos_marks, pos_marks->len - 1);
	return offset;
}

void md_assign_pos(element *elt) {
	pos_record rec;
	rec.end_offset = pop_pos_mark();
	rec.offset = pop_pos_mark();
	rec.elt = elt;
	if (elt != NULL && rec.offset >= 0 && rec.end_offset >= rec.offset)
		g_array_append_val(pos_records, rec);
}

/* line_of - line number of text[offset], given that text[pos] (pos <= offset)
 * is on line 'line'. */
static int line_of(const char *text, int pos, int line, int offset) {
	for (; pos < offset && text[pos] != '\0'; pos++) {
		if (text[pos] == '\n' || (text[pos] == '\r' && text[pos + 1] != '\n'))
			line++;
	}
	return line;
}

static gint compare_pos_records(gconstpointer a, gconstpointer b) {
	return ((const pos_record *) a)->offset - ((const pos_record *) b)->offset;
}

void md_pos_marks_end(const char *text, int first_line) {
	guint i;
	int line, offset;

	if (pos_records == NULL)
		return;
	if (first_line > 0 && text != NULL) {
		int len = strlen(text);
		/* Walk the text once, in offset order */
		g_array_sort(pos_records, compare_pos_records);
		line = first_line;
		offset = 0;
		for (i = 0; i < pos_records->len; i++) {
			pos_record *rec = &g_array_index(pos_records, pos_record, i);
			int end = MIN(rec->end_offset, len);
			line = line_of(text, offset, line, rec->offset);
			offset = MIN(rec->offset, len);
			rec->elt->line = line;
			/* The block ends on its last non-blank character */
			while (end > offset && g_ascii_isspace(text[end - 1]))
				end--;
			rec->elt->line_end = (end > offset) ? line_of(text, offset, line, end - 1) : line;
			/* Nested content (list items, block quotes) is kept as RAW text
			 * that is parsed later, starting at the line of its parent. */
			if (rec->elt->children != NULL && rec->elt->children->key == RAW)
				rec->elt->children->line = line;
		}
	}
	g_array_set_size(pos_marks, 0);
	g_array_set_size(pos_records, 0);
}

/* extension = returns true if extension is selected */
bool extension(int ext) {
    return (syntax_extensions & ext);
}

/* match_inlines - returns true if inline lists match (case-insensitive...) */
bool match_inlines(element *l1, element *l2) {
    while (l1 != NULL && l2 != NULL) {
        if (l1->key != l2->key)
            return false;
        switch (l1->key) {
        case SPACE:
        case LINEBREAK:
        case ELLIPSIS:
        case EMDASH:
        case ENDASH:
        case APOSTROPHE:
            break;
        case CODE:
        case STR:
        case HTML:
            if (strcasecmp(l1->contents.str, l2->contents.str) == 0)
                break;
            else
                return false;
        case EMPH:
        case STRONG:
        case LIST:
        case SINGLEQUOTED:
        case DOUBLEQUOTED:
            if (match_inlines(l1->children, l2->children))
                break;
            else
                return false;
        case LINK:
        case IMAGE:
            return false;  /* No links or images within links */
        default:
            fprintf(stderr, "match_inlines encountered unknown key = %d\n", l1->key);
            exit(EXIT_FAILURE);
            break;
        }
        l1 = l1->next;
        l2 = l2->next;
    }
    return (l1 == NULL && l2 == NULL);  /* return true if both lists exhausted */
}

/* find_reference - return true if link found in references matching label.
 * 'link' is modified with the matching url and title. */
bool find_reference(link *result, element *label) {
    element *cur = references;  /* pointer to walk up list of references */
    link *curitem;
    while (cur != NULL) {
        curitem = cur->contents.link;
        if (match_inlines(label, curitem->label)) {
            *result = *curitem;
            return true;
        }
        else
            cur = cur->next;
    }
    return false;
}

/* find_note - return true if note found in notes matching label.
if found, 'result' is set to point to matched note. */

bool find_note(element **result, char *label) {
   element *cur = notes;  /* pointer to walk up list of notes */
   while (cur != NULL) {
       if (strcmp(label, cur->contents.str) == 0) {
           *result = cur;
           return true;
       }
       else
           cur = cur->next;
   }
   return false;
}

