#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <string.h>
#include <sys/stat.h>

#include <gio/gio.h>
#include <gmodule.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <json-c/json.h>
#include <sqlite3.h>
#include <rofi/mode.h>
#include <rofi/mode-private.h>
#include <rofi/helper.h>

enum { BOOKMARKS, HISTORY, NLISTS, FOLDERS = NLISTS, NICKNAMES };
#define ROOT G_MAXUINT

/* Rofi 2.x textbox MARKUP flag; its header is not installed for plugins. */
enum { ROW_MARKUP = 1 << 3 };

typedef struct {
	char *url;
	char *text;
	char *nickname, *id;
	unsigned int parent;
	size_t displaylen; /* Length of title and URL, before nickname. */
} Entry;

typedef struct {
	GArray *entries;
	char *error;
} List;

typedef struct {
	List lists[NLISTS];
	GPtrArray *visible; /* Borrows entries from the bookmark array. */
	Entry **ranked;
	unsigned int priority, current, folder;
	guint restore_source;
	gboolean remember_row;
	char *profile, *browser, *statefile, *error;
} Data;

static Entry up = { .text = "..", .displaylen = 2, .parent = ROOT };

static const char *const names[NLISTS] = { "Bookmarks", "History" };

static void
entry_free(gpointer ptr)
{
	Entry *e = ptr;

	g_free(e->url);
	g_free(e->text);
	g_free(e->nickname);
	g_free(e->id);
}

static char *
clean_text(const char *text)
{
	char *s = g_utf8_make_valid(text ? text : "", -1);

	return g_strstrip(g_strdelimit(s, "\r\n\t", ' '));
}

static Entry *
entry_add(GArray *entries, const char *title, const char *url,
    const char *nickname, unsigned int parent)
{
	Entry e = { 0 };
	char *name, *link, *nick, *text;

	if (!url || !g_uri_peek_scheme(url))
		return NULL;
	name = clean_text(title);
	link = clean_text(url);
	e.parent = parent;
	e.url = g_strdup(url);
	e.text = *name && strcmp(name, link)
	    ? g_strdup_printf("%s\n%s", name, link) : g_strdup(link);
	e.displaylen = strlen(e.text);
	if (nickname && *nickname) {
		nick = clean_text(nickname);
		if (*nick) {
			text = g_strconcat(e.text, "\n", nick, NULL);
			g_free(e.text);
			e.text = text;
			e.nickname = g_utf8_casefold(nick, -1);
		}
		g_free(nick);
	}
	g_free(name);
	g_free(link);
	g_array_append_val(entries, e);
	return &g_array_index(entries, Entry, entries->len - 1);
}

static const char *
json_string(struct json_object *obj, const char *key)
{
	struct json_object *value;

	if (json_object_object_get_ex(obj, key, &value) &&
	    json_object_is_type(value, json_type_string))
		return json_object_get_string(value);
	return NULL;
}

static char *
bookmark_id(struct json_object *obj)
{
	const char *id = json_string(obj, "guid");

	if (id && *id)
		return g_strconcat("guid:", id, NULL);
	id = json_string(obj, "id");
	return id && *id ? g_strconcat("id:", id, NULL) : NULL;
}

static void
bookmark_walk(GArray *entries, struct json_object *obj,
    unsigned int parent, const char *path)
{
	struct json_object *children, *meta;
	const char *type, *nickname = NULL;
	Entry e = { 0 }, *entry;
	char *name, *folderpath;
	unsigned int index;
	size_t i;

	if (!json_object_is_type(obj, json_type_object))
		return;
	type = json_string(obj, "type");
	if (g_strcmp0(type, "url") == 0) {
		if (json_object_object_get_ex(obj, "meta_info", &meta) &&
		    json_object_is_type(meta, json_type_object))
			nickname = json_string(meta, "Nickname");
		entry = entry_add(entries, json_string(obj, "name"),
		    json_string(obj, "url"), nickname, parent);
		if (entry)
			entry->id = bookmark_id(obj);
		return;
	}
	if (g_strcmp0(type, "folder") != 0)
		return;
	name = clean_text(json_string(obj, "name"));
	if (!*name) {
		g_free(name);
		name = g_strdup("Untitled folder");
	}
	folderpath = *path ? g_strconcat(path, " / ", name, NULL) : g_strdup(name);
	e.parent = parent;
	e.text = g_strdup_printf("%s\n%s", name, folderpath);
	e.id = bookmark_id(obj);
	e.displaylen = strlen(e.text);
	index = entries->len;
	g_array_append_val(entries, e);
	if (json_object_object_get_ex(obj, "children", &children) &&
	    json_object_is_type(children, json_type_array))
		for (i = 0; i < json_object_array_length(children); i++)
			bookmark_walk(entries, json_object_array_get_idx(children, i),
			    index, folderpath);
	g_free(folderpath);
	g_free(name);
}

static char *
bookmarks_load(GArray *entries, const char *path)
{
	struct json_object *doc, *roots, *root, *children;
	char *error = NULL;
	size_t i;

	doc = json_object_from_file(path);
	if (!doc)
		return g_strdup_printf("Cannot read Bookmarks: %s", json_util_get_last_err());
	if (!json_object_object_get_ex(doc, "roots", &roots) ||
	    !json_object_is_type(roots, json_type_object)) {
		error = g_strdup("Invalid Bookmarks file: missing roots object");
	} else if (!json_object_object_get_ex(roots, "bookmark_bar", &root) ||
	    !json_object_is_type(root, json_type_object) ||
	    !json_object_object_get_ex(root, "children", &children) ||
	    !json_object_is_type(children, json_type_array)) {
		error = g_strdup("Invalid Bookmarks file: missing main bookmark folder");
	} else {
		for (i = 0; i < json_object_array_length(children); i++)
			bookmark_walk(entries, json_object_array_get_idx(children, i),
			    ROOT, "Bookmarks");
	}
	json_object_put(doc);
	return error;
}

static char *
history_read(GArray *entries, const char *path, int flags, int *status)
{
	static const char sql[] =
		"SELECT title, url FROM urls "
		"WHERE hidden = 0 AND last_visit_time > 0 "
		"ORDER BY last_visit_time DESC, id DESC";
	sqlite3 *db = NULL;
	sqlite3_stmt *stmt = NULL;
	char *error = NULL;
	int rc;

	rc = sqlite3_open_v2(path, &db, flags, NULL);
	if (rc != SQLITE_OK)
		goto fail;
	sqlite3_busy_timeout(db, 75);
	rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
	if (rc != SQLITE_OK)
		goto fail;
	while ((rc = sqlite3_step(stmt)) == SQLITE_ROW)
		entry_add(entries,
		    (const char *)sqlite3_column_text(stmt, 0),
		    (const char *)sqlite3_column_text(stmt, 1), NULL, ROOT);
	if (rc != SQLITE_DONE)
		goto fail;
	goto done;
fail:
	if (db && sqlite3_errcode(db) != SQLITE_OK)
		rc = sqlite3_extended_errcode(db);
	error = g_strdup_printf("Cannot read History: %s",
	    db ? sqlite3_errmsg(db) : sqlite3_errstr(rc));
done:
	if (status)
		*status = rc;
	sqlite3_finalize(stmt);
	sqlite3_close(db);
	return error;
}

/* A stable-looking copy is best effort, not a transactional backup. */
static const char *const suffixes[] = { "", "-journal", "-wal" };

typedef struct {
	char *src, *dst;
	struct stat st;
	int exists;
} Snapshot;

static int
file_state(const char *path, struct stat *st)
{
	if (g_stat(path, st) == 0)
		return 1;
	return errno == ENOENT ? 0 : -1;
}

static int
same_stat(const struct stat *a, const struct stat *b)
{
	return a->st_dev == b->st_dev && a->st_ino == b->st_ino &&
	    a->st_size == b->st_size &&
	    a->st_mtim.tv_sec == b->st_mtim.tv_sec &&
	    a->st_mtim.tv_nsec == b->st_mtim.tv_nsec &&
	    a->st_ctim.tv_sec == b->st_ctim.tv_sec &&
	    a->st_ctim.tv_nsec == b->st_ctim.tv_nsec;
}

static gboolean
copy_file(const char *src, const char *dst, GError **error)
{
	GFile *from = g_file_new_for_path(src);
	GFile *to = g_file_new_for_path(dst);
	gboolean ok;

	ok = g_file_copy(from, to, G_FILE_COPY_TARGET_DEFAULT_PERMS,
	    NULL, NULL, NULL, error);
	g_object_unref(from);
	g_object_unref(to);
	return ok;
}

static char *
history_snapshot(GArray *entries, const char *path)
{
	Snapshot files[G_N_ELEMENTS(suffixes)] = { 0 };
	struct stat st;
	GError *err = NULL;
	char *dir, *base, *shm, *error = NULL;
	unsigned int i;
	int exists;

	dir = g_dir_make_tmp("rofi-vivaldi-XXXXXX", &err);
	if (!dir) {
		error = g_strdup(err->message);
		g_error_free(err);
		return error;
	}
	base = g_build_filename(dir, "History", NULL);
	for (i = 0; i < G_N_ELEMENTS(files); i++) {
		files[i].src = g_strconcat(path, suffixes[i], NULL);
		files[i].dst = g_strconcat(base, suffixes[i], NULL);
	}
	for (i = 0; i < G_N_ELEMENTS(files); i++) {
		files[i].exists = file_state(files[i].src, &files[i].st);
		if (files[i].exists < 0 || (!i && !files[i].exists)) {
			error = g_strdup_printf("Cannot stat %s: %s",
			    files[i].src, g_strerror(errno));
			goto done;
		}
	}
	for (i = 0; i < G_N_ELEMENTS(files); i++) {
		if (files[i].exists && !copy_file(files[i].src, files[i].dst, &err)) {
			error = g_strdup(err->message);
			g_error_free(err);
			goto done;
		}
	}
	for (i = 0; i < G_N_ELEMENTS(files); i++) {
		exists = file_state(files[i].src, &st);
		if (exists != files[i].exists ||
		    (exists && !same_stat(&files[i].st, &st))) {
			error = g_strdup("History changed while copying");
			goto done;
		}
	}
	/* Recovery may write to the private copy, never to the browser's DB. */
	error = history_read(entries, base, SQLITE_OPEN_READWRITE, NULL);
done:
	shm = g_strconcat(base, "-shm", NULL);
	g_unlink(shm);
	g_free(shm);
	for (i = 0; i < G_N_ELEMENTS(files); i++) {
		g_unlink(files[i].dst);
		g_free(files[i].src);
		g_free(files[i].dst);
	}
	g_rmdir(dir);
	g_free(base);
	g_free(dir);
	return error;
}

static char *
history_load(GArray *entries, const char *path)
{
	char *error;
	int rc, i;

	error = history_read(entries, path, SQLITE_OPEN_READONLY, &rc);
	if (!error)
		return NULL;
	switch (rc & 0xff) {
	case SQLITE_BUSY:
	case SQLITE_LOCKED:
	case SQLITE_READONLY:
		break;
	default:
		if (rc != SQLITE_IOERR_SHMOPEN && rc != SQLITE_IOERR_SHMSIZE &&
		    rc != SQLITE_IOERR_SHMLOCK && rc != SQLITE_IOERR_SHMMAP)
			return error;
	}
	for (i = 0; i < 3; i++) {
		g_free(error);
		g_array_set_size(entries, 0);
		error = history_snapshot(entries, path);
		if (!error)
			break;
		if (i < 2)
			g_usleep(50000);
	}
	return error;
}

static GKeyFile *
state_load(Data *d)
{
	GKeyFile *file = g_key_file_new();

	if (!g_key_file_load_from_file(file, d->statefile, G_KEY_FILE_NONE, NULL)) {
		g_key_file_unref(file);
		file = g_key_file_new();
	}
	return file;
}

static char *
state_get(Data *d, const char *group, const char *key)
{
	GKeyFile *file = state_load(d);
	char *id = g_key_file_get_string(file, group, key, NULL);

	g_key_file_unref(file);
	return id;
}

static void
folder_restore(Data *d)
{
	GArray *entries = d->lists[BOOKMARKS].entries;
	char *id = state_get(d, "folder", "current");
	unsigned int i;

	d->folder = ROOT;
	if (!id)
		return;
	for (i = 0; i < entries->len; i++) {
		Entry *e = &g_array_index(entries, Entry, i);

		if (!e->url && e->id && !strcmp(e->id, id)) {
			d->folder = i;
			break;
		}
	}
	g_free(id);
}

static const char *
folder_id(Data *d)
{
	return d->folder == ROOT ? "root" :
	    g_array_index(d->lists[BOOKMARKS].entries, Entry, d->folder).id;
}

static void
state_write(Data *d, const char *text)
{
	char *dir = g_path_get_dirname(d->statefile);
	GError *err = NULL;

	if (g_mkdir_with_parents(dir, 0700) < 0) {
		g_clear_pointer(&d->error, g_free);
		d->error = g_strdup_printf("Cannot save state: %s", g_strerror(errno));
	} else if (!g_file_set_contents_full(d->statefile, text, -1,
	    G_FILE_SET_CONTENTS_CONSISTENT, 0600, &err)) {
		g_clear_pointer(&d->error, g_free);
		d->error = g_strdup_printf("Cannot save state: %s", err->message);
		g_error_free(err);
	}
	g_free(dir);
}

/* Read/modify/write only on navigation or exit, not on every cursor move. */
static void
state_set(Data *d, const char *group, const char *key, const char *id)
{
	GKeyFile *file = state_load(d);
	char *old, *text;

	old = g_key_file_get_string(file, group, key, NULL);
	if (g_strcmp0(old, id)) {
		g_key_file_set_string(file, group, key, id);
		text = g_key_file_to_data(file, NULL, NULL);
		state_write(d, text);
		g_free(text);
	}
	g_free(old);
	g_key_file_unref(file);
}

static void
folder_save(Data *d)
{
	const char *id = folder_id(d);

	if (id)
		state_set(d, "folder", "current", id);
	else {
		g_clear_pointer(&d->error, g_free);
		d->error = g_strdup("Folder has no persistent identifier");
	}
}

static const char *
row_id(const Entry *e)
{
	return e == &up ? "up" : e->id;
}

static const char *
selection_key(Data *d)
{
	if (!d->remember_row)
		return NULL;
	switch (d->current) {
	case BOOKMARKS:
		return "bookmarks";
	case NICKNAMES:
		return "nicknames";
	case FOLDERS:
		return folder_id(d);
	default:
		return NULL;
	}
}

static void
selection_save(Data *d, const Entry *e)
{
	const char *key, *id;

	if (e && (key = selection_key(d)) && (id = row_id(e)))
		state_set(d, "selection", key, id);
}

static unsigned int
selection_restore(Data *d)
{
	const char *key;
	char *id;
	unsigned int i, row = 0;

	if (!(key = selection_key(d)))
		return 0;
	id = state_get(d, "selection", key);
	if (id)
		for (i = 0; i < d->visible->len; i++) {
			Entry *e = d->priority ? d->ranked[i]
			    : g_ptr_array_index(d->visible, i);

			if (!g_strcmp0(id, row_id(e))) {
				row = i;
				break;
			}
		}
	g_free(id);
	return row;
}

/* These Rofi 2.1.x view helpers are not part of the installed mode API.
 * Resolve them at runtime: an incompatible build must not prevent loading. */
typedef struct RofiViewState RofiViewState;
static struct {
	RofiViewState *(*active)(void);
	Mode *(*mode)(RofiViewState *);
	const char *(*input)(const RofiViewState *);
	void (*select)(RofiViewState *, unsigned int);
	void (*redraw)(void);
	gboolean available;
} view;

static void
view_helpers_init(void)
{
	GModule *module = g_module_open(NULL, G_MODULE_BIND_LAZY);

	view.available = FALSE;
	if (module) {
		view.available =
		    g_module_symbol(module, "rofi_view_get_active", (gpointer *)&view.active) &&
		    g_module_symbol(module, "rofi_view_get_mode", (gpointer *)&view.mode) &&
		    g_module_symbol(module, "rofi_view_get_user_input", (gpointer *)&view.input) &&
		    g_module_symbol(module, "rofi_view_set_selected_line", (gpointer *)&view.select) &&
		    g_module_symbol(module, "rofi_view_queue_redraw", (gpointer *)&view.redraw);
		g_module_close(module);
	}
	if (!view.available)
		g_warning("rofi-vivaldi: selection restoration unavailable in this Rofi build");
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
	if (d->current == HISTORY || !d->remember_row) {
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

/* Build a fixed-size view before Rofi reloads its rows. */
static void
bookmark_view(Data *d)
{
	GArray *entries = d->lists[BOOKMARKS].entries;
	Entry *e;
	unsigned int i, pass;

	d->priority = 0;
	if (!d->visible)
		d->visible = g_ptr_array_new();
	g_ptr_array_set_size(d->visible, 0);
	if (d->current == FOLDERS && d->folder != ROOT)
		g_ptr_array_add(d->visible, &up);
	/* Folders first; other views contain only URLs. */
	for (pass = 0; pass < 2; pass++)
		for (i = 0; i < entries->len; i++) {
			e = &g_array_index(entries, Entry, i);
			if ((e->url != NULL) == (pass != 0) &&
			    (d->current == FOLDERS ? e->parent == d->folder : e->url != NULL) &&
			    (d->current != NICKNAMES || e->nickname))
				g_ptr_array_add(d->visible, e);
		}
	d->ranked = g_renew(Entry *, d->ranked, d->visible->len);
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
	if (d->current == HISTORY || !input || !*input)
		return g_strdup(input);
	query = g_utf8_casefold(input, -1);
	for (i = 0; i < d->visible->len; i++) {
		e = g_ptr_array_index(d->visible, i);
		if (e->nickname && !strcmp(e->nickname, query))
			d->ranked[d->priority++] = e;
	}
	if (d->priority) {
		n = d->priority;
		for (i = 0; i < d->visible->len; i++) {
			e = g_ptr_array_index(d->visible, i);
			if (!e->nickname || strcmp(e->nickname, query))
				d->ranked[n++] = e;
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
	char *path;

	if (list->entries && !list->error)
		goto done;
	if (!list->entries) {
		list->entries = g_array_new(FALSE, FALSE, sizeof(Entry));
		g_array_set_clear_func(list->entries, entry_free);
	}
	g_clear_pointer(&list->error, g_free);
	path = g_build_filename(d->profile, names[source], NULL);
	list->error = source == BOOKMARKS
	    ? bookmarks_load(list->entries, path) : history_load(list->entries, path);
	if (list->error) {
		g_array_set_size(list->entries, 0);
		if (source == BOOKMARKS)
			d->folder = ROOT;
	} else if (source == BOOKMARKS) {
		folder_restore(d);
	}
	g_free(path);
done:
	if (source == BOOKMARKS)
		bookmark_view(d);
}

static int
vivaldi_init(Mode *sw)
{
	Data *d;
	const char *profile, *browser, *mode, *remember;
	char *hash;

	if (sw->private_data)
		return TRUE;
	d = g_new0(Data, 1);
	d->folder = ROOT;
	remember = g_getenv("ROFI_VIVALDI_REMEMBER_ROW");
	d->remember_row = g_strcmp0(remember, "0") &&
	    g_strcmp0(remember, "false");
	profile = g_getenv("ROFI_VIVALDI_PROFILE");
	d->profile = profile && *profile ? g_canonicalize_filename(profile, NULL)
	    : g_build_filename(g_get_user_config_dir(), "vivaldi", "Default", NULL);
	hash = g_compute_checksum_for_string(G_CHECKSUM_SHA256, d->profile, -1);
	d->statefile = g_build_filename(g_get_user_state_dir(), "rofi-vivaldi",
	    hash, NULL);
	g_free(hash);
	browser = g_getenv("ROFI_VIVALDI_BROWSER");
	d->browser = browser && *browser ? g_strdup(browser)
	    : g_find_program_in_path("vivaldi");
	if (!d->browser)
		d->browser = g_find_program_in_path("vivaldi-stable");
	if (!d->browser)
		d->browser = g_strdup("vivaldi");
	mode = g_getenv("ROFI_VIVALDI_MODE");
	if (g_strcmp0(mode, "history") == 0)
		d->current = HISTORY;
	else if (g_strcmp0(mode, "nicknames") == 0)
		d->current = NICKNAMES;
	else if (g_strcmp0(mode, "folders") == 0)
		d->current = FOLDERS;
	else
		d->current = BOOKMARKS;
	sw->private_data = d;
	view_helpers_init();
	list_load(d);
	restore_later(sw);
	return TRUE;
}

static void
vivaldi_destroy(Mode *sw)
{
	Data *d = sw->private_data;
	unsigned int i;

	if (!d)
		return;
	restore_cancel(d);
	g_free(d->ranked);
	g_clear_pointer(&d->visible, g_ptr_array_unref);
	for (i = 0; i < NLISTS; i++) {
		g_clear_pointer(&d->lists[i].entries, g_array_unref);
		g_free(d->lists[i].error);
	}
	g_free(d->profile);
	g_free(d->statefile);
	g_free(d->browser);
	g_free(d->error);
	g_free(d);
	sw->private_data = NULL;
}

static Entry *
get_entry(const Mode *sw, unsigned int index)
{
	Data *d = sw->private_data;
	GArray *entries;

	if (d->current != HISTORY) {
		if (index >= d->visible->len)
			return NULL;
		return d->priority ? d->ranked[index]
		    : g_ptr_array_index(d->visible, index);
	}
	entries = d->lists[HISTORY].entries;
	if (index >= entries->len)
		return NULL;
	return &g_array_index(entries, Entry, index);
}

static unsigned int
vivaldi_count(const Mode *sw)
{
	Data *d = sw->private_data;

	return d->current != HISTORY ? d->visible->len
	    : d->lists[HISTORY].entries->len;
}

static int
vivaldi_match(const Mode *sw, rofi_int_matcher **tokens, unsigned int index)
{
	Data *d = sw->private_data;
	Entry *e = get_entry(sw, index);

	return e && (e == &up || (d->current != HISTORY && index < d->priority) ||
	    helper_token_match(tokens, e->text));
}

static char *
print_entry(const Mode *sw, unsigned int index, int *state,
    GList **attrs, int get_value)
{
	Entry *e = get_entry(sw, index);
	const char *sep;
	char *title, *url, *nick, *head, *out;

	(void)attrs;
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
	Entry *e = get_entry(sw, index);

	if (!e)
		return NULL;
	if (e->url || e == &up)
		return g_strdup(e->url ? e->url : e->text);
	return g_strndup(e->text, strchr(e->text, '\n') - e->text);
}

static char *
message(const Mode *sw)
{
	Data *d = sw->private_data;
	List *list = &d->lists[d->current == HISTORY ? HISTORY : BOOKMARKS];
	const char *error = d->error ? d->error : list->error;
	char *head, *escaped, *out;
	const char *path = d->current == HISTORY ? "History" : "Bookmarks";

	if (d->current == NICKNAMES)
		path = "Nicknames";
	else if (d->current == FOLDERS)
		path = d->folder == ROOT ? "Bookmarks"
		    : strchr(g_array_index(list->entries, Entry, d->folder).text, '\n') + 1;
	escaped = g_markup_escape_text(path, -1);
	head = g_strdup_printf("<b>%s</b> (%u)  |  Alt+f: %s  |  Alt+t: %s  |  Alt+n: %s",
	    escaped, vivaldi_count(sw) -
	    (d->current == FOLDERS && d->folder != ROOT),
	    d->current == FOLDERS ? "Bookmarks" : "Folders",
	    d->current == HISTORY ? "Bookmarks" : "History",
	    d->current == NICKNAMES ? "Bookmarks" : "Nicknames");
	g_free(escaped);
	if (!error)
		return head;
	escaped = g_markup_escape_text(error, -1);
	out = g_strdup_printf("%s\n%s", head, escaped);
	g_free(head);
	g_free(escaped);
	return out;
}

static gboolean
open_url(Data *d, const char *url)
{
	GError *error = NULL;
	char *parent = g_path_get_dirname(d->profile);
	char *name = g_path_get_basename(d->profile);
	char *userdir = g_strdup_printf("--user-data-dir=%s", parent);
	char *profile = g_strdup_printf("--profile-directory=%s", name);
	char *argv[] = { d->browser, userdir, profile, (char *)url, NULL };
	gboolean ok;

	ok = g_spawn_async(NULL, argv, NULL, G_SPAWN_SEARCH_PATH,
	    NULL, NULL, NULL, &error);
	if (!ok) {
		d->error = g_strdup(error->message);
		g_error_free(error);
	}
	g_free(profile);
	g_free(userdir);
	g_free(name);
	g_free(parent);
	return ok;
}

static ModeMode
vivaldi_result(Mode *sw, int retv, char **input, unsigned int index)
{
	Data *d = sw->private_data;
	Entry *e;

	(void)input;
	restore_cancel(d);
	g_clear_pointer(&d->error, g_free);
	if (retv & MENU_CUSTOM_COMMAND) {
		if (d->current != HISTORY && (retv & MENU_LOWER_MASK) <= 3)
			selection_save(d, get_entry(sw, index));
		switch (retv & MENU_LOWER_MASK) {
		case 0:
			d->priority = 0;
			d->current = d->current == HISTORY ? BOOKMARKS : HISTORY;
			list_load(d);
			restore_later(sw);
			return RELOAD_DIALOG;
		case 1:
			d->current = d->current == FOLDERS ? BOOKMARKS : FOLDERS;
			list_load(d);
			restore_later(sw);
			return RESET_DIALOG;
		case 2:
			d->current = d->current == NICKNAMES ? BOOKMARKS : NICKNAMES;
			list_load(d);
			restore_later(sw);
			return RESET_DIALOG;
		case 3: /* Escape, with the actual highlighted row. */
			return MODE_EXIT;
		}
		return RELOAD_DIALOG;
	}
	if (retv & MENU_NEXT)
		return NEXT_DIALOG;
	if (retv & MENU_PREVIOUS)
		return PREVIOUS_DIALOG;
	if (retv & MENU_QUICK_SWITCH)
		return retv & MENU_LOWER_MASK;
	if (retv & MENU_OK) {
		e = get_entry(sw, index);
		if (!e)
			return RELOAD_DIALOG;
		if (d->current != HISTORY && e != &up)
			selection_save(d, e);
		if (!e->url) {
			GArray *entries = d->lists[BOOKMARKS].entries;

			if (e == &up) {
				Entry *child = &g_array_index(entries, Entry, d->folder);

				d->folder = child->parent;
				selection_save(d, child);
			} else {
				d->folder = (unsigned int)(e - (Entry *)entries->data);
			}
			folder_save(d);
			bookmark_view(d);
			restore_later(sw);
			return RESET_DIALOG;
		}
		return open_url(d, e->url) ? MODE_EXIT : RELOAD_DIALOG;
	}
	return retv & MENU_CANCEL ? MODE_EXIT : RELOAD_DIALOG;
}

G_MODULE_EXPORT Mode mode = {
	.abi_version = ABI_VERSION,
	.name = "vivaldi",
	.type = MODE_TYPE_SWITCHER,
	._init = vivaldi_init,
	._destroy = vivaldi_destroy,
	._get_num_entries = vivaldi_count,
	._token_match = vivaldi_match,
	._preprocess_input = preprocess_input,
	._get_display_value = print_entry,
	._get_completion = completion,
	._get_message = message,
	._result = vivaldi_result,
};
