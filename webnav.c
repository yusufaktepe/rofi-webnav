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

/* All optional view operations must target this mode's active view. */
static RofiViewState *
active_view(const Mode *sw)
{
	RofiViewState *state;

	if (!view.available)
		return NULL;
	state = view.active();
	return state && view.mode(state) == sw ? state : NULL;
}

static void
select_row(RofiViewState *state, unsigned int index)
{
	view.select(state, index);
	view.redraw();
}

static const char *
search_input(gpointer ptr)
{
	Mode *sw = ptr;
	Data *d = sw->private_data;
	RofiViewState *state;

	if (!d || d->current != SEARCH || !view.reload)
		return NULL;
	state = active_view(sw);
	return state ? view.input(state) : NULL;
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
	RofiViewState *state = active_view(sw);
	const char *input;

	d->restore_source = 0;
	if (!state)
		return G_SOURCE_REMOVE;
	if (d->current == SEARCH || d->current == HISTORY || !d->remember_row) {
		/* No saved selection: Rofi maps this sentinel to the first visible row. */
		select_row(state, d->current == SEARCH && search_count(d->search) ? 0 : G_MAXUINT);
	} else if (d->visible && d->visible->len) {
		input = view.input(state);
		if (!input || !*input)
			select_row(state, selection_restore(d));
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

static gboolean
exact_ranked(const Data *d, const char *input)
{
	char *query;
	gboolean match;

	if (!d->priority || !input || !*input)
		return FALSE;
	query = g_utf8_casefold(input, -1);
	match = !strcmp(d->ranked[0]->nickname, query);
	g_free(query);
	return match;
}

/* Rofi retains the highlighted row across refiltering. Select the exact
 * nickname after the new line map has been built, not during preprocessing. */
static gboolean
nickname_select_idle(gpointer ptr)
{
	Mode *sw = ptr;
	Data *d = sw->private_data;
	RofiViewState *state = active_view(sw);

	d->restore_source = 0;
	if (state && exact_ranked(d, view.input(state)))
		select_row(state, 0);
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
	if (d->visible)
		g_ptr_array_set_size(d->visible, 0);
	else
		d->visible = g_ptr_array_new();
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
		if (search_update(d->search, input))
			restore_later(sw);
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

/* Cache usable data, including partial Chromium bookmarks. Retry an
 * unsuccessful read on a later visit only if there is nothing to display. */
static void
list_load(Data *d)
{
	View source = d->current == HISTORY ? HISTORY : BOOKMARKS;
	List *list = &d->lists[source];

	if (!list->entries || (list->error && !list->entries->len)) {
		if (!list->entries) {
			list->entries = g_array_new(FALSE, FALSE, sizeof(Entry));
			g_array_set_clear_func(list->entries, entry_free);
		}
		g_clear_pointer(&list->error, g_free);
		if (d->profile_error)
			list->error = g_strdup(d->profile_error);
		else if (source == BOOKMARKS)
			list->error = bookmarks_load(d, list->entries);
		else
			list->error = history_load(d, list->entries);
		if (list->error && (source == HISTORY || d->browser->kind == FIREFOX)) {
			g_array_set_size(list->entries, 0);
			if (source == BOOKMARKS)
				d->folder = ROOT;
		}
	}
	if (source == HISTORY)
		return;
	if (d->current == FOLDERS && !d->folder_restored &&
	    (!list->error || list->entries->len)) {
		folder_restore(d);
		d->folder_restored = TRUE;
	}
	bookmark_view(d);
}

static void
view_load(Mode *sw)
{
	Data *d = sw->private_data;

	if (d->current == SEARCH) {
		d->priority = 0;
		if (!d->search)
			d->search = search_new(search_input, search_reload, sw, view.available && view.reload);
	} else {
		if (d->search)
			search_update(d->search, "");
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
	g_free(d->state_error);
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

	if (!d->priority)
		return;
	state = active_view(sw);
	if (state) {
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
	char *title, *url, *nick, *out;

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
	if (!sep && !e->nickname)
		return title;
	url = sep ? g_markup_escape_text(sep + 1, e->displaylen - (sep + 1 - e->text)) : NULL;
	if (e->nickname) {
		nick = g_markup_escape_text(e->text + e->displaylen + 1, -1);
		out = g_strdup_printf("<b>%s</b>  <span size=\"small\" alpha=\"70%%\">[%s]</span>%s%s%s%s",
		    title, nick, sep ? "\n<span size=\"small\" alpha=\"70%\">" : "",
		    sep && !e->url ? "Folder · " : "", url ? url : "", sep ? "</span>" : "");
		g_free(nick);
	} else {
		out = g_strdup_printf("<b>%s%s</b>\n<span size=\"small\" alpha=\"70%%\">%s%s</span>",
		    e->url ? "" : "▸ ", title, e->url ? "" : "Folder · ", url);
	}
	g_free(title);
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

static View
adjacent_view(const Data *d, int direction)
{
	int i;

	for (i = 0; i < (int)G_N_ELEMENTS(views); i++)
		if (views[i].id == d->current)
			break;
	do {
		i = (i + direction + (int)G_N_ELEMENTS(views)) % (int)G_N_ELEMENTS(views);
	} while (!view_supported(d, &views[i]));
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
	const char *error;
	unsigned int count = webnav_count(sw);
	const char *heading = d->current == SEARCH ? "Google Search" : view_name(d->current);
	GString *out = g_string_new(NULL);
	char *escaped;
	unsigned int i;

	error = d->error;
	if (!error && d->current == SEARCH)
		error = !view.available || !view.reload ?
		    "Live suggestions unavailable in this Rofi build; Enter searches the typed query" :
		    search_error(d->search);
	else if (!error)
		error = list->error ? list->error : d->current == HISTORY ? NULL : d->state_error;
	if (d->current == FOLDERS)
		heading = folder_path(list->entries, d->folder);
	escaped = g_markup_escape_text(heading, -1);
	g_string_append_printf(out, "<b>%s</b>  <span size=\"small\" alpha=\"70%%\">(%u)</span>\n",
	    escaped, count - (d->current == FOLDERS && d->folder != ROOT));
	g_free(escaped);
	g_string_append(out, "<span alpha=\"50%\">‹</span>");
	for (i = 0; i < G_N_ELEMENTS(views); i++) {
		if (!view_supported(d, &views[i]))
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
view_command(Mode *sw, unsigned int key, unsigned int index)
{
	Data *d = sw->private_data;
	View previous = d->current, next;
	unsigned int i;

	switch (key) {
	case 3: /* Escape */
		selection_save(d, get_entry(sw, index));
		return MODE_EXIT;
	case 5: /* Shift+Left */
	case 6: /* Shift+Right */
		next = adjacent_view(d, key == 5 ? -1 : 1);
		break;
	default:
		for (i = 0; i < NVIEWS && views[i].key != key; i++)
			;
		if (i == NVIEWS || !view_supported(d, &views[i]))
			return RELOAD_DIALOG;
		next = previous == views[i].id ? views[i].toggle : views[i].id;
		break;
	}
	selection_save(d, get_entry(sw, index));
	d->priority = 0;
	d->current = next;
	view_load(sw);
	/* Preserve the filter only between the two flat data views. */
	return (previous == BOOKMARKS && next == HISTORY) ||
	    (previous == HISTORY && next == BOOKMARKS) ? RELOAD_DIALOG : RESET_DIALOG;
}

static ModeMode
launch_search(Mode *sw, const char *input, unsigned int index)
{
	Data *d = sw->private_data;
	char *url = search_url(search_choice(d->search, input, index));
	gboolean ok = FALSE;

	if (!url)
		return RELOAD_DIALOG;
	if (d->profile_error)
		d->error = g_strdup(d->profile_error);
	else
		ok = open_url(d, url);
	g_free(url);
	return ok ? MODE_EXIT : RELOAD_DIALOG;
}

static ModeMode
navigate_folder(Mode *sw, const Entry *e)
{
	Data *d = sw->private_data;
	GArray *entries = d->lists[BOOKMARKS].entries;
	const char *key = selection_key(d);
	const char *id = e->id;

	if (e == &up) {
		Entry *child = &g_array_index(entries, Entry, d->folder);

		d->folder = child->parent;
		key = selection_key(d);
		id = child->id;
	} else {
		d->folder = (unsigned int)(e - (Entry *)entries->data);
	}
	state_update(d, key, id, TRUE);
	bookmark_view(d);
	restore_later(sw);
	return RESET_DIALOG;
}

/* Accept an exact nickname even if Enter precedes refiltering or its idle
 * selection. Once selection has completed, respect manual row navigation. */
static Entry *
accept_entry(const Mode *sw, unsigned int index, const char *input, gboolean pending)
{
	Data *d = sw->private_data;
	Entry *e = NULL;
	char *query;
	unsigned int i;

	if (d->current != HISTORY && d->nicknamed && d->nicknamed->len && input && *input) {
		query = g_utf8_casefold(input, -1);
		if (d->priority && !strcmp(d->ranked[0]->nickname, query)) {
			if (pending)
				index = 0;
		} else {
			for (i = 0; i < d->nicknamed->len; i++) {
				e = g_ptr_array_index(d->nicknamed, i);
				if (!strcmp(e->nickname, query)) {
					g_free(query);
					return e;
				}
			}
			/* Never use an old ranked line map for a different query. */
			if (d->priority) {
				g_free(query);
				return NULL;
			}
		}
		g_free(query);
	}
	return get_entry(sw, index);
}

static ModeMode
webnav_result(Mode *sw, int retv, char **input, unsigned int index)
{
	Data *d = sw->private_data;
	Entry *e;
	gboolean search_reset = d->current == SEARCH && d->restore_source;
	gboolean nickname_pending = d->priority && d->restore_source;
	const char *query = input && *input ? *input : NULL;
	RofiViewState *state;

	if (!query && (retv & MENU_OK) && d->current != SEARCH && (state = active_view(sw)))
		query = view.input(state);

	if (input && *input && !**input)
		d->priority = 0;
	else
		ranking_sync(sw);
	restore_cancel(d);
	g_clear_pointer(&d->error, g_free);
	if (retv & MENU_CUSTOM_COMMAND)
		return view_command(sw, retv & MENU_LOWER_MASK, index);
	if (retv & MENU_NEXT)
		return NEXT_DIALOG;
	if (retv & MENU_PREVIOUS)
		return PREVIOUS_DIALOG;
	if (retv & MENU_QUICK_SWITCH)
		return retv & MENU_LOWER_MASK;
	if (d->current == SEARCH && (retv & (MENU_OK | MENU_CUSTOM_INPUT)))
		return launch_search(sw, input && *input ? *input : search_input(sw),
		    (retv & MENU_CUSTOM_INPUT) || search_reset ? G_MAXUINT : index);
	if (retv & MENU_OK) {
		e = accept_entry(sw, index, query, nickname_pending);
		if (!e)
			return RELOAD_DIALOG;
		if (!e->url)
			return navigate_folder(sw, e);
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
