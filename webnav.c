#include <string.h>

#include <gmodule.h>
#include <rofi/mode.h>
#include <rofi/mode-private.h>
#include <rofi/helper.h>

#include "webnav.h"

/* Rofi 2.x textbox MARKUP flag; its header is not installed for plugins. */
enum { ROW_MARKUP = 1 << 3 };

static Entry up = { .text = "..", .id = "up", .displaylen = 2, .parent = ROOT };

/* These Rofi 2.1.x view helpers are not part of the installed mode API.
 * Resolve them at runtime: an incompatible build must not prevent loading. */
typedef struct RofiViewState RofiViewState;
static struct {
	RofiViewState *(*active)(void);
	Mode *(*mode)(RofiViewState *);
	const char *(*input)(const RofiViewState *);
	void (*select)(RofiViewState *, unsigned int);
	void (*redraw)(void);
	void (*reload)(void);
	gboolean available;
} view;

static void
view_helpers_init(void)
{
	GModule *module = g_module_open(NULL, G_MODULE_BIND_LAZY);

	view.available = FALSE;
	view.reload = NULL;
	if (module) {
		view.available =
		    g_module_symbol(module, "rofi_view_get_active", (gpointer *)&view.active) &&
		    g_module_symbol(module, "rofi_view_get_mode", (gpointer *)&view.mode) &&
		    g_module_symbol(module, "rofi_view_get_user_input", (gpointer *)&view.input) &&
		    g_module_symbol(module, "rofi_view_set_selected_line", (gpointer *)&view.select) &&
		    g_module_symbol(module, "rofi_view_queue_redraw", (gpointer *)&view.redraw);
		g_module_symbol(module, "rofi_view_reload", (gpointer *)&view.reload);
		g_module_close(module);
	}
	if (!view.available)
		g_warning("rofi-webnav: selection restoration unavailable in this Rofi build");
}

static const char *
search_input(gpointer ptr)
{
	Mode *sw = ptr;
	Data *d = sw->private_data;
	RofiViewState *state;

	if (!d || d->current != SEARCH || !view.available || !view.reload)
		return NULL;
	state = view.active();
	return state && view.mode(state) == sw ? view.input(state) : NULL;
}

static void
search_reload(gpointer ptr)
{
	if (view.reload && search_input(ptr))
		view.reload();
}

static void
search_sync(const Mode *sw)
{
	Data *d = sw->private_data;
	const char *input;

	/* Rofi does not call preprocessing when input becomes empty. */
	if (d->current == SEARCH && d->search &&
	    (input = search_input((gpointer)sw)) && !*input)
		search_update(d->search, "");
}

static gboolean
restore_idle(gpointer ptr)
{
	Mode *sw = ptr;
	Data *d = sw->private_data;
	RofiViewState *state = view.active();
	const char *input;

	d->restore_source = 0;
	if (!state || view.mode(state) != sw)
		return G_SOURCE_REMOVE;
	if (d->current == SEARCH || d->current == HISTORY || !d->remember_row) {
		/* No saved selection: Rofi maps this sentinel to the first visible row. */
		view.select(state, G_MAXUINT);
		view.redraw();
	} else if (d->visible && d->visible->len) {
		input = view.input(state);
		if (!input || !*input) {
			view.select(state, selection_restore(d));
			view.redraw();
		}
	}
	return G_SOURCE_REMOVE;
}

static void
restore_cancel(Data *d)
{
	if (d->restore_source) {
		g_source_remove(d->restore_source);
		d->restore_source = 0;
	}
}

static void
restore_later(Mode *sw)
{
	Data *d = sw->private_data;

	restore_cancel(d);
	if (view.available)
		d->restore_source = g_idle_add_full(G_PRIORITY_HIGH_IDLE, restore_idle, sw, NULL);
}

/* Rofi retains the highlighted row across refiltering. Select the exact
 * nickname after the new line map has been built, not during preprocessing. */
static gboolean
nickname_select_idle(gpointer ptr)
{
	Mode *sw = ptr;
	Data *d = sw->private_data;
	RofiViewState *state = view.active();
	const char *input;
	char *query;

	d->restore_source = 0;
	if (!d->priority || !state || view.mode(state) != sw)
		return G_SOURCE_REMOVE;
	input = view.input(state);
	if (!input || !*input)
		return G_SOURCE_REMOVE;
	query = g_utf8_casefold(input, -1);
	if (!strcmp(d->ranked[0]->nickname, query)) {
		view.select(state, 0);
		view.redraw();
	}
	g_free(query);
	return G_SOURCE_REMOVE;
}

static void
visible_add(Data *d, Entry *e)
{
	g_ptr_array_add(d->visible, e);
	if (e->nickname) {
		if (!d->nicknamed)
			d->nicknamed = g_ptr_array_new();
		g_ptr_array_add(d->nicknamed, e);
	}
}

/* Build the view before Rofi reloads its rows. Folder subtrees are contiguous. */
static void
bookmark_view(Data *d)
{
	GArray *entries = d->lists[BOOKMARKS].entries;
	Entry *e;
	unsigned int i, pass, start = 0, end = entries->len;

	d->priority = 0;
	if (!d->visible)
		d->visible = g_ptr_array_new();
	g_ptr_array_set_size(d->visible, 0);
	if (d->nicknamed)
		g_ptr_array_set_size(d->nicknamed, 0);
	if (d->current != FOLDERS) {
		for (i = 0; i < entries->len; i++) {
			e = &g_array_index(entries, Entry, i);
			if (e->url && (d->current != NICKNAMES || e->nickname))
				visible_add(d, e);
		}
		return;
	}
	if (d->folder != ROOT) {
		g_ptr_array_add(d->visible, &up);
		start = d->folder + 1;
		end = g_array_index(entries, Entry, d->folder).end;
	}
	/* Visit only direct children, skipping each nested subtree. */
	for (pass = 0; pass < 2; pass++)
		for (i = start; i < end; i = e->url ? i + 1 : e->end) {
			e = &g_array_index(entries, Entry, i);
			if ((e->url != NULL) == (pass != 0))
				visible_add(d, e);
		}
}

/* Rofi preprocesses on the main thread before running its match workers. */
static char *
preprocess_input(Mode *sw, const char *input)
{
	Data *d = sw->private_data;
	Entry *e;
	char *query;
	unsigned int i, n;

	d->priority = 0;
	if (d->current == SEARCH) {
		search_update(d->search, input);
		return g_strdup(input);
	}
	if (d->current == HISTORY || !d->nicknamed || !d->nicknamed->len || !input || !*input)
		return g_strdup(input);
	query = g_utf8_casefold(input, -1);
	for (i = 0; i < d->nicknamed->len; i++) {
		e = g_ptr_array_index(d->nicknamed, i);
		if (!strcmp(e->nickname, query)) {
			if (d->ranked_cap < d->visible->len) {
				d->ranked = g_renew(Entry *, d->ranked, d->visible->len);
				d->ranked_cap = d->visible->len;
			}
			d->ranked[d->priority++] = e;
		}
	}
	if (d->priority) {
		n = d->priority;
		for (i = 0; i < d->visible->len; i++) {
			e = g_ptr_array_index(d->visible, i);
			if (!e->nickname || strcmp(e->nickname, query))
				d->ranked[n++] = e;
		}
		if (view.available) {
			restore_cancel(d);
			d->restore_source = g_idle_add_full(G_PRIORITY_HIGH_IDLE,
			    nickname_select_idle, sw, NULL);
		}
	}
	g_free(query);
	return g_strdup(input);
}

static void
list_load(Data *d)
{
	unsigned int source = d->current == HISTORY ? HISTORY : BOOKMARKS;
	List *list = &d->lists[source];

	if (list->entries && !list->error)
		goto done;
	if (!list->entries) {
		list->entries = g_array_new(FALSE, FALSE, sizeof(Entry));
		g_array_set_clear_func(list->entries, entry_free);
	}
	g_clear_pointer(&list->error, g_free);
	if (d->profile_error) {
		list->error = g_strdup(d->profile_error);
	} else if (source == BOOKMARKS) {
		list->error = bookmarks_load(d, list->entries);
	} else {
		list->error = history_load(d, list->entries);
	}
	if (list->error) {
		g_array_set_size(list->entries, 0);
		if (source == BOOKMARKS)
			d->folder = ROOT;
	}
done:
	if (source == BOOKMARKS) {
		if (d->current == FOLDERS && !d->folder_restored && !list->error) {
			folder_restore(d);
			d->folder_restored = TRUE;
		}
		bookmark_view(d);
	}
}

static void
view_load(Mode *sw)
{
	Data *d = sw->private_data;

	if (d->current == SEARCH) {
		d->priority = 0;
		if (!d->search)
			d->search = search_new(search_input, search_reload, sw);
	} else {
		g_clear_pointer(&d->search, search_free);
		list_load(d);
	}
	restore_later(sw);
}

static int
webnav_init(Mode *sw)
{
	Data *d;

	if (sw->private_data)
		return TRUE;
	d = g_new0(Data, 1);
	config_init(d);
	sw->private_data = d;
	view_helpers_init();
	view_load(sw);
	return TRUE;
}

static void
webnav_destroy(Mode *sw)
{
	Data *d = sw->private_data;
	unsigned int i;

	if (!d)
		return;
	restore_cancel(d);
	g_clear_pointer(&d->search, search_free);
	g_free(d->ranked);
	g_clear_pointer(&d->visible, g_ptr_array_unref);
	g_clear_pointer(&d->nicknamed, g_ptr_array_unref);
	for (i = 0; i < NLISTS; i++) {
		g_clear_pointer(&d->lists[i].entries, g_array_unref);
		g_free(d->lists[i].error);
	}
	g_free(d->profile);
	g_free(d->statefile);
	g_free(d->exec);
	g_free(d->profile_error);
	g_free(d->error);
	g_free(d);
	sw->private_data = NULL;
}

static Entry *
get_entry(const Mode *sw, unsigned int index)
{
	Data *d = sw->private_data;
	GArray *entries;

	if (d->current == SEARCH)
		return NULL;
	if (d->current != HISTORY) {
		if (!d->visible || index >= d->visible->len)
			return NULL;
		return d->priority ? d->ranked[index]
		    : g_ptr_array_index(d->visible, index);
	}
	entries = d->lists[HISTORY].entries;
	if (index >= entries->len)
		return NULL;
	return &g_array_index(entries, Entry, index);
}

/* Rofi bypasses preprocessing for an empty query. Its unfiltered line map
 * is the identity, so restore the original ordering at UI callback time. */
static void
ranking_sync(const Mode *sw)
{
	Data *d = sw->private_data;
	RofiViewState *state;
	const char *input;

	if (!d->priority || !view.available)
		return;
	state = view.active();
	if (state && view.mode(state) == sw) {
		input = view.input(state);
		if (!input || !*input)
			d->priority = 0;
	}
}

static unsigned int
webnav_count(const Mode *sw)
{
	Data *d = sw->private_data;

	if (d->current == SEARCH) {
		search_sync(sw);
		return search_count(d->search);
	}
	return d->current != HISTORY ? d->visible->len
	    : d->lists[HISTORY].entries->len;
}

static int
webnav_match(const Mode *sw, rofi_int_matcher **tokens, unsigned int index)
{
	Data *d = sw->private_data;
	Entry *e;

	if (d->current == SEARCH)
		return search_row(d->search, index) != NULL;
	e = get_entry(sw, index);
	return e && (e == &up || (d->current != HISTORY && index < d->priority) ||
	    helper_token_match(tokens, e->text));
}

static char *
print_entry(const Mode *sw, unsigned int index, int *state,
    GList **attrs, int get_value)
{
	Data *d = sw->private_data;
	Entry *e;
	const char *sep;
	char *title, *url, *nick, *head, *out;

	(void)attrs;
	if (d->current == SEARCH) {
		const char *row;

		*state |= ROW_MARKUP;
		if (!get_value)
			return NULL;
		search_sync(sw);
		row = search_row(d->search, index);
		if (!row)
			return g_strdup("");
		title = g_markup_escape_text(row, -1);
		if (index)
			return title;
		out = g_strdup_printf("<b>%s</b>\n<span size=\"small\" alpha=\"70%%\">Search Google</span>", title);
		g_free(title);
		return out;
	}
	if (get_value)
		ranking_sync(sw);
	e = get_entry(sw, index);
	*state |= ROW_MARKUP;
	if (!get_value || !e)
		return NULL;
	if (e == &up)
		return g_strdup("<b>↰ ..</b>\n<span size=\"small\" alpha=\"70%\">Parent folder</span>");
	sep = memchr(e->text, '\n', e->displaylen);
	title = g_markup_escape_text(e->text, sep ? (size_t)(sep - e->text) : e->displaylen);
	if (e->nickname) {
		nick = g_markup_escape_text(e->text + e->displaylen + 1, -1);
		head = g_strdup_printf("<b>%s</b>  <span size=\"small\" alpha=\"70%%\">[%s]</span>",
		    title, nick);
		g_free(nick);
	} else if (sep) {
		head = g_strdup_printf("<b>%s%s</b>", e->url ? "" : "▸ ", title);
	} else {
		return title;
	}
	g_free(title);
	if (!sep)
		return head;
	url = g_markup_escape_text(sep + 1, e->displaylen - (sep + 1 - e->text));
	out = g_strdup_printf("%s\n<span size=\"small\" alpha=\"70%%\">%s%s</span>",
	    head, e->url ? "" : "Folder · ", url);
	g_free(head);
	g_free(url);
	return out;
}

static char *
completion(const Mode *sw, unsigned int index)
{
	Data *d = sw->private_data;
	Entry *e;

	if (d->current == SEARCH) {
		search_sync(sw);
		return g_strdup(search_row(d->search, index));
	}

	ranking_sync(sw);
	e = get_entry(sw, index);

	if (!e)
		return NULL;
	if (e->url || e == &up)
		return g_strdup(e->url ? e->url : e->text);
	return g_strndup(e->text, strchr(e->text, '\n') - e->text);
}

/* View order is independent of the enum's bookmark/history source indices. */
static const struct {
	View id;
	const char *name;
} views[] = {
	{ BOOKMARKS, "Bookmarks" },
	{ FOLDERS,   "Folders" },
	{ NICKNAMES, "Nicknames" },
	{ HISTORY,   "History" },
	{ SEARCH,    "Search" },
};

static View
adjacent_view(const Data *d, int direction)
{
	int i;

	for (i = 0; i < (int)G_N_ELEMENTS(views); i++)
		if (views[i].id == d->current)
			break;
	do {
		i = (i + direction + (int)G_N_ELEMENTS(views)) % (int)G_N_ELEMENTS(views);
	} while (views[i].id == NICKNAMES && !has_nicknames(d));
	return views[i].id;
}

static const char *
view_name(View v)
{
	unsigned int i;

	for (i = 0; i < G_N_ELEMENTS(views); i++)
		if (views[i].id == v)
			return views[i].name;
	return "";
}

static char *
message(const Mode *sw)
{
	Data *d = sw->private_data;
	List *list = &d->lists[d->current == HISTORY ? HISTORY : BOOKMARKS];
	const char *error = d->error ? d->error : d->current == SEARCH ? NULL : list->error;
	const char *heading = d->current == SEARCH ? "Google Search" : view_name(d->current);
	GString *out = g_string_new(NULL);
	char *escaped;
	unsigned int i;

	if (d->current == SEARCH && !error && (!view.available || !view.reload))
		error = "Live suggestions unavailable in this Rofi build; Enter searches the typed query";
	if (d->current == FOLDERS)
		heading = d->folder == ROOT ? "Bookmarks" :
		    strchr(g_array_index(list->entries, Entry, d->folder).text, '\n') + 1;
	escaped = g_markup_escape_text(heading, -1);
	g_string_append_printf(out, "<span line_height=\"1.3\"><b>%s</b>  <span size=\"small\" alpha=\"70%%\">(%u)</span></span>\n",
	    escaped, webnav_count(sw) - (d->current == FOLDERS && d->folder != ROOT));
	g_free(escaped);
	g_string_append(out, "<span alpha=\"50%\">‹</span>");
	for (i = 0; i < G_N_ELEMENTS(views); i++) {
		if (views[i].id == NICKNAMES && !has_nicknames(d))
			continue;
		g_string_append_printf(out, views[i].id == d->current ?
		    "   <b><u>%c</u>%s</b>" : "   <span alpha=\"70%%\"><u>%c</u>%s</span>",
		    views[i].name[0], views[i].name + 1);
	}
	g_string_append(out, "   <span alpha=\"50%\">›</span>");
	if (error) {
		escaped = g_markup_escape_text(error, -1);
		g_string_append_printf(out, "\n%s", escaped);
		g_free(escaped);
	}
	return g_string_free(out, FALSE);
}

static ModeMode
webnav_result(Mode *sw, int retv, char **input, unsigned int index)
{
	Data *d = sw->private_data;
	Entry *e;

	if (input && *input && !**input)
		d->priority = 0;
	else
		ranking_sync(sw);
	restore_cancel(d);
	g_clear_pointer(&d->error, g_free);
	if (retv & MENU_CUSTOM_COMMAND) {
		View previous = d->current, next;

		switch (retv & MENU_LOWER_MASK) {
		case 0: /* Alt+h */
			next = previous == HISTORY ? BOOKMARKS : HISTORY;
			break;
		case 1: /* Alt+f */
			next = previous == FOLDERS ? BOOKMARKS : FOLDERS;
			break;
		case 2: /* Alt+n */
			if (!has_nicknames(d))
				return RELOAD_DIALOG;
			next = previous == NICKNAMES ? BOOKMARKS : NICKNAMES;
			break;
		case 3: /* Escape, with the actual highlighted row. */
			selection_save(d, get_entry(sw, index));
			return MODE_EXIT;
		case 4: /* Alt+s */
			next = previous == SEARCH ? BOOKMARKS : SEARCH;
			break;
		case 5: /* Shift+Left */
			next = adjacent_view(d, -1);
			break;
		case 6: /* Shift+Right */
			next = adjacent_view(d, 1);
			break;
		case 7: /* Alt+b */
			next = previous == BOOKMARKS ? FOLDERS : BOOKMARKS;
			break;
		default:
			return RELOAD_DIALOG;
		}
		selection_save(d, get_entry(sw, index));
		d->priority = 0;
		d->current = next;
		view_load(sw);
		/* Preserve the filter only between the two flat data views. */
		return (previous == BOOKMARKS && next == HISTORY) ||
		    (previous == HISTORY && next == BOOKMARKS) ? RELOAD_DIALOG : RESET_DIALOG;
	}
	if (retv & MENU_NEXT)
		return NEXT_DIALOG;
	if (retv & MENU_PREVIOUS)
		return PREVIOUS_DIALOG;
	if (retv & MENU_QUICK_SWITCH)
		return retv & MENU_LOWER_MASK;
	if (d->current == SEARCH && (retv & (MENU_OK | MENU_CUSTOM_INPUT))) {
		const char *text = input && *input ? *input : search_input(sw);
		char *url = search_url(search_choice(d->search, text,
		    retv & MENU_CUSTOM_INPUT ? G_MAXUINT : index));
		gboolean ok;

		if (!url)
			return RELOAD_DIALOG;
		if (d->profile_error) {
			d->error = g_strdup(d->profile_error);
			g_free(url);
			return RELOAD_DIALOG;
		}
		ok = open_url(d, url);
		g_free(url);
		return ok ? MODE_EXIT : RELOAD_DIALOG;
	}
	if (retv & MENU_OK) {
		e = get_entry(sw, index);
		if (!e)
			return RELOAD_DIALOG;
		if (!e->url) {
			GArray *entries = d->lists[BOOKMARKS].entries;
			const char *key = selection_key(d), *id;

			if (e == &up) {
				Entry *child = &g_array_index(entries, Entry, d->folder);

				d->folder = child->parent;
				key = selection_key(d);
				id = child->id;
			} else {
				d->folder = (unsigned int)(e - (Entry *)entries->data);
				id = e->id;
			}
			state_update(d, key, id, TRUE);
			bookmark_view(d);
			restore_later(sw);
			return RESET_DIALOG;
		}
		selection_save(d, e);
		return open_url(d, e->url) ? MODE_EXIT : RELOAD_DIALOG;
	}
	return retv & MENU_CANCEL ? MODE_EXIT : RELOAD_DIALOG;
}

G_MODULE_EXPORT Mode mode = {
	.abi_version = ABI_VERSION,
	.name = "webnav",
	.type = MODE_TYPE_SWITCHER,
	._init = webnav_init,
	._destroy = webnav_destroy,
	._get_num_entries = webnav_count,
	._token_match = webnav_match,
	._preprocess_input = preprocess_input,
	._get_display_value = print_entry,
	._get_completion = completion,
	._get_message = message,
	._result = webnav_result,
};
