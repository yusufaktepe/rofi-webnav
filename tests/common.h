#ifndef TEST_COMMON_H
#define TEST_COMMON_H

#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "state-read.h"
/* Exercise private UI callbacks without exporting them from the plugin.
 * All backend modules are compiled and linked separately. */
#include "../webnav.c"

struct RofiViewState {
	Mode *sw;
	unsigned int selected;
	const char *input;
};

static RofiViewState active;
static unsigned int reloads;

RofiViewState *
rofi_view_get_active(void)
{
	return &active;
}

Mode *
rofi_view_get_mode(RofiViewState *s)
{
	return s->sw;
}

const char *
rofi_view_get_user_input(const RofiViewState *s)
{
	return s->input;
}

void
rofi_view_set_selected_line(RofiViewState *s, unsigned int i)
{
	s->selected = i;
}

void
rofi_view_queue_redraw(void)
{
}

void
rofi_view_reload(void)
{
	reloads++;
}

int
helper_token_match(rofi_int_matcher **tokens, const char *text)
{
	(void)tokens;
	(void)text;
	return 0;
}

static inline void
idle(void)
{
	while (g_main_context_iteration(NULL, FALSE))
		;
}

static inline ModeMode
action(Mode *m, int key, unsigned int row)
{
	ModeMode result = webnav_result(m, key, NULL, row);

	active.selected = 42;
	active.input = "";
	idle();
	return result;
}

static inline void
expect(Mode *m, View viewnum, unsigned int count)
{
	Data *d = m->private_data;
	List *list = &d->lists[d->current == HISTORY ? HISTORY : BOOKMARKS];
	Entry *first;
	char *query;

	assert(d->current == viewnum);
	if (list->error)
		fprintf(stderr, "%s\n", list->error);
	assert(!list->error);
	assert(webnav_count(m) == count);
	if (!has_nicknames(d)) {
		assert(!d->ranked && !d->priority);
		first = count ? get_entry(m, 0) : NULL;
		query = preprocess_input(m, "AA");
		assert(!strcmp(query, "AA") && !d->ranked && !d->priority);
		g_free(query);
		if (count)
			assert(get_entry(m, 0) == first);
	} else if (viewnum != HISTORY && count) {
		assert(!d->priority);
	}
}

static inline void
start(Mode *m, const char *v)
{
	assert(!setenv("ROFI_WEBNAV_MODE", v, 1));
	active.sw = m;
	active.input = "";
	active.selected = 42;
	assert(webnav_init(m));
	assert(view.available);
	idle();
}

static inline const char *
folder_id(Data *d)
{
	return d->folder == ROOT ? "root" :
	    g_array_index(d->lists[BOOKMARKS].entries, Entry, d->folder).id;
}

#endif
