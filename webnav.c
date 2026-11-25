#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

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
enum { VIVALDI, CHROMIUM, FIREFOX };

typedef struct {
	const char *name, *dir, *exec, *alternate;
	int kind;
} Browser;

static const Browser browsers[] = {
	{ "vivaldi", "vivaldi/Default", "vivaldi", "vivaldi-stable", VIVALDI },
	{ "chromium", "chromium/Default", "chromium", "chromium-browser", CHROMIUM },
	{ "chrome", "google-chrome/Default", "google-chrome-stable", "google-chrome", CHROMIUM },
	{ "brave", "BraveSoftware/Brave-Browser/Default", "brave-browser", "brave", CHROMIUM },
	{ "edge", "microsoft-edge/Default", "microsoft-edge-stable", "microsoft-edge", CHROMIUM },
	{ "opera", "opera", "opera", "opera-stable", CHROMIUM },
	{ "firefox", NULL, "firefox", NULL, FIREFOX },
};
#define ROOT G_MAXUINT

/* Rofi 2.x textbox MARKUP flag; its header is not installed for plugins. */
enum { ROW_MARKUP = 1 << 3 };

typedef struct {
	char *url;
	char *text;
	char *nickname, *id;
	unsigned int parent, end; /* Exclusive end of a folder subtree. */
	size_t displaylen; /* Length of title and URL, before nickname. */
} Entry;

typedef struct {
	GArray *entries;
	char *error;
} List;

typedef struct {
	List lists[NLISTS];
	GPtrArray *visible; /* Borrows entries from the bookmark array. */
	GPtrArray *nicknamed; /* Only nicknamed entries in the current view. */
	Entry **ranked;
	unsigned int priority, ranked_cap, current, folder;
	sqlite3_int64 history_limit;
	guint restore_source;
	gboolean remember_row, folder_restored;
	const Browser *browser;
	char *profile, *exec, *statefile, *profile_error, *error;
} Data;

static Entry up = { .text = "..", .displaylen = 2, .parent = ROOT };

static gboolean
has_nicknames(const Data *d)
{
	return d->browser->kind != CHROMIUM;
}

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
	char *name, *link, *nick;
	gboolean titled;

	if (!url || !g_uri_peek_scheme(url))
		return NULL;
	name = title && *title ? clean_text(title) : NULL;
	link = clean_text(url);
	nick = nickname && *nickname ? clean_text(nickname) : NULL;
	titled = name && *name && strcmp(name, link);
	e.parent = parent;
	e.url = g_strdup(url);
	e.displaylen = strlen(link) + (titled ? strlen(name) + 1 : 0);
	if (nick && *nick) {
		e.text = g_strdup_printf("%s%s%s\n%s", titled ? name : "",
		    titled ? "\n" : "", link, nick);
		e.nickname = g_utf8_casefold(nick, -1);
	} else if (titled) {
		e.text = g_strdup_printf("%s\n%s", name, link);
	} else {
		e.text = link;
		link = NULL;
	}
	g_free(nick);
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

static unsigned int
folder_add(GArray *entries, const char *title, const char *path,
    unsigned int parent, char *id)
{
	Entry e = { 0 };
	char *name = clean_text(title);
	unsigned int index = entries->len;

	if (!*name) {
		g_free(name);
		name = g_strdup("Untitled folder");
	}
	e.parent = parent;
	e.text = g_strdup_printf("%s\n%s / %s", name, path, name);
	e.id = id;
	e.end = index + 1;
	e.displaylen = strlen(e.text);
	g_array_append_val(entries, e);
	g_free(name);
	return index;
}

static const char *
folder_path(GArray *entries, unsigned int parent)
{
	return parent == ROOT ? "Bookmarks" :
	    strchr(g_array_index(entries, Entry, parent).text, '\n') + 1;
}

static char *
chromium_id(struct json_object *obj, gboolean account)
{
	char *id = bookmark_id(obj), *prefixed;

	if (!id || !account)
		return id;
	prefixed = g_strconcat("account:", id, NULL);
	g_free(id);
	return prefixed;
}

static void
bookmark_walk(GArray *entries, struct json_object *obj,
    unsigned int parent, gboolean nicknames, gboolean account)
{
	struct json_object *children, *meta;
	const char *type, *nickname = NULL;
	Entry *entry;
	unsigned int index;
	size_t i;

	if (!json_object_is_type(obj, json_type_object))
		return;
	type = json_string(obj, "type");
	if (g_strcmp0(type, "url") == 0) {
		if (nicknames && json_object_object_get_ex(obj, "meta_info", &meta) &&
		    json_object_is_type(meta, json_type_object))
			nickname = json_string(meta, "Nickname");
		entry = entry_add(entries, json_string(obj, "name"),
		    json_string(obj, "url"), nickname, parent);
		if (entry)
			entry->id = chromium_id(obj, account);
		return;
	}
	if (g_strcmp0(type, "folder") != 0)
		return;
	index = folder_add(entries, json_string(obj, "name"),
	    folder_path(entries, parent), parent, chromium_id(obj, account));
	if (json_object_object_get_ex(obj, "children", &children) &&
	    json_object_is_type(children, json_type_array))
		for (i = 0; i < json_object_array_length(children); i++)
			bookmark_walk(entries, json_object_array_get_idx(children, i),
			    index, nicknames, account);
	g_array_index(entries, Entry, index).end = entries->len;
}

static char *
bookmarks_json(GArray *entries, const char *path, gboolean nicknames,
    gboolean account)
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
			    ROOT, nicknames, account);
	}
	json_object_put(doc);
	return error;
}

static char *
chromium_bookmarks(Data *d, GArray *entries)
{
	char *local = g_build_filename(d->profile, "Bookmarks", NULL);
	char *account = g_build_filename(d->profile, "AccountBookmarks", NULL);
	char *error = NULL;
	gboolean have_local = g_file_test(local, G_FILE_TEST_EXISTS);
	gboolean have_account = g_file_test(account, G_FILE_TEST_EXISTS);

	if (have_local || !have_account)
		error = bookmarks_json(entries, local, has_nicknames(d), FALSE);
	if (!error && have_account)
		error = bookmarks_json(entries, account, has_nicknames(d), TRUE);
	g_free(local);
	g_free(account);
	return error;
}

static const char *
column(sqlite3_stmt *stmt, int i)
{
	return (const char *)sqlite3_column_text(stmt, i);
}

static int
read_history(GArray *entries, sqlite3 *db, const char *sql, sqlite3_int64 limit)
{
	sqlite3_stmt *stmt = NULL;
	int rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);

	if (rc == SQLITE_OK)
		rc = sqlite3_bind_int64(stmt, 1, limit);
	if (rc == SQLITE_OK)
		while ((rc = sqlite3_step(stmt)) == SQLITE_ROW)
			entry_add(entries, column(stmt, 0), column(stmt, 1), NULL, ROOT);
	sqlite3_finalize(stmt);
	return rc == SQLITE_DONE ? SQLITE_OK : rc;
}

static int
chromium_history(GArray *entries, sqlite3 *db, sqlite3_int64 limit)
{
	return read_history(entries, db,
	    "SELECT title, url FROM urls WHERE hidden = 0 AND last_visit_time > 0 "
	    "ORDER BY last_visit_time DESC, id DESC LIMIT ?1", limit);
}

static int
firefox_history(GArray *entries, sqlite3 *db, sqlite3_int64 limit)
{
	return read_history(entries, db,
	    "SELECT title, url FROM moz_places WHERE hidden = 0 "
	    "AND last_visit_date > 0 ORDER BY last_visit_date DESC, id DESC LIMIT ?1", limit);
}

/* Traverse only menu and toolbar roots, in bookmark position order.
 * The depth-first sort lets a small stack resolve parents without extra queries. */
static int
firefox_bookmarks(GArray *entries, sqlite3 *db, sqlite3_int64 limit)
{
	static const char sql[] =
	    "WITH RECURSIVE tree(id, type, fk, title, guid, depth, path) AS ("
	    " SELECT id, type, fk, title, guid, 0, CASE guid WHEN 'toolbar_____' THEN '0' ELSE '1' END"
	    " FROM moz_bookmarks WHERE guid IN ('toolbar_____', 'menu________') AND type=2"
	    " UNION ALL SELECT b.id, b.type, b.fk, b.title, b.guid, t.depth+1,"
	    " t.path || '/' || printf('%020lld:%020lld', b.position, b.id)"
	    " FROM moz_bookmarks b JOIN tree t ON b.parent=t.id"
	    " WHERE t.type=2 AND b.type IN (1,2) AND t.depth<127)"
	    " SELECT t.type, COALESCE(NULLIF(t.title,''), p.title), p.url, t.guid, t.depth,"
	    " (SELECT min(k.keyword) FROM moz_keywords k WHERE k.place_id=p.id"
	    " AND (k.post_data IS NULL OR k.post_data='') AND k.keyword<>''"
	    " AND instr(lower(p.url),'%s')=0)"
	    " FROM tree t LEFT JOIN moz_places p ON t.fk=p.id ORDER BY t.path";
	sqlite3_stmt *stmt = NULL;
	unsigned int stack[128], parent;
	const char *guid, *title, *url;
	Entry *e;
	int depth, rc, open = 0;

	(void)limit;
	rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
	if (rc != SQLITE_OK)
		goto done;
	while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
		depth = sqlite3_column_int(stmt, 4);
		while (open > depth)
			g_array_index(entries, Entry, stack[--open]).end = entries->len;
		parent = depth ? stack[depth - 1] : ROOT;
		guid = column(stmt, 3);
		title = column(stmt, 1);
		if (sqlite3_column_int(stmt, 0) == 2) {
			if (!depth && (!title || !*title))
				title = g_strcmp0(guid, "toolbar_____") == 0 ?
				    "Bookmarks Toolbar" : "Bookmarks Menu";
			stack[depth] = folder_add(entries, title,
			    folder_path(entries, parent), parent,
			    guid ? g_strconcat("guid:", guid, NULL) : NULL);
			open = depth + 1;
		} else {
			url = column(stmt, 2);
			if (!url || g_str_has_prefix(url, "place:"))
				continue;
			e = entry_add(entries, title, url, column(stmt, 5), parent);
			if (e && guid)
				e->id = g_strconcat("guid:", guid, NULL);
		}
	}
done:
	while (open > 0)
		g_array_index(entries, Entry, stack[--open]).end = entries->len;
	sqlite3_finalize(stmt);
	return rc == SQLITE_DONE ? SQLITE_OK : rc;
}

typedef int (*DbReader)(GArray *, sqlite3 *, sqlite3_int64);

static char *
database_read(GArray *entries, const char *path, int flags, int *status,
    DbReader reader, sqlite3_int64 limit)
{
	sqlite3 *db = NULL;
	char *error = NULL;
	int rc;

	rc = sqlite3_open_v2(path, &db, flags, NULL);
	if (rc == SQLITE_OK) {
		sqlite3_busy_timeout(db, 75);
		sqlite3_extended_result_codes(db, 1);
		rc = reader(entries, db, limit);
	}
	if (rc != SQLITE_OK) {
		if (db && sqlite3_errcode(db) != SQLITE_OK)
			rc = sqlite3_extended_errcode(db);
		error = g_strdup_printf("Cannot read browser database: %s",
		    db && sqlite3_errcode(db) != SQLITE_OK ? sqlite3_errmsg(db) : sqlite3_errstr(rc));
	}
	if (status)
		*status = rc;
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
database_snapshot(GArray *entries, const char *path, DbReader reader, sqlite3_int64 limit)
{
	Snapshot files[G_N_ELEMENTS(suffixes)] = { 0 };
	struct stat st;
	GError *err = NULL;
	char *dir, *base, *shm, *error = NULL;
	unsigned int i;
	int exists;

	dir = g_dir_make_tmp("rofi-webnav-XXXXXX", &err);
	if (!dir) {
		error = g_strdup(err->message);
		g_error_free(err);
		return error;
	}
	base = g_build_filename(dir, "Database", NULL);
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
			error = g_strdup("Browser database changed while copying");
			goto done;
		}
	}
	/* Recovery may write to the private copy, never to the browser's DB. */
	error = database_read(entries, base, SQLITE_OPEN_READWRITE, NULL, reader, limit);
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
database_load(GArray *entries, const char *path, DbReader reader, sqlite3_int64 limit)
{
	char *error;
	int rc, i;

	error = database_read(entries, path, SQLITE_OPEN_READONLY, &rc, reader, limit);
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
		error = database_snapshot(entries, path, reader, limit);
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

	if (!d->statefile || !g_key_file_load_from_file(file, d->statefile, G_KEY_FILE_NONE, NULL)) {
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

/* Lock the stable directory inode, not the atomically replaced state file.
 * All profiles share this short-lived lock; no extra lock file is needed. */
static int
state_lock(Data *d)
{
	char *dir = g_path_get_dirname(d->statefile);
	int fd = -1, rc;

	if (g_mkdir_with_parents(dir, 0700) == 0) {
		fd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
		if (fd >= 0) {
			do {
				rc = flock(fd, LOCK_EX);
			} while (rc < 0 && errno == EINTR);
			if (rc < 0) {
				int saved = errno;

				close(fd);
				fd = -1;
				errno = saved;
			}
		}
	}
	if (fd < 0) {
		g_clear_pointer(&d->error, g_free);
		d->error = g_strdup_printf("Cannot lock state: %s", g_strerror(errno));
	}
	g_free(dir);
	return fd;
}

static void
state_write(Data *d, const char *text)
{
	GError *err = NULL;

	if (!g_file_set_contents_full(d->statefile, text, -1,
	    G_FILE_SET_CONTENTS_CONSISTENT, 0600, &err)) {
		g_clear_pointer(&d->error, g_free);
		d->error = g_strdup_printf("Cannot save state: %s", err->message);
		g_error_free(err);
	}
}

/* Update a key only if its value changed. */
static gboolean
state_set(GKeyFile *file, const char *group, const char *key, const char *id)
{
	char *old;
	gboolean changed;

	if (!key || !id)
		return FALSE;
	old = g_key_file_get_string(file, group, key, NULL);
	changed = g_strcmp0(old, id) != 0;
	if (changed)
		g_key_file_set_string(file, group, key, id);
	g_free(old);
	return changed;
}

/* Save the selected row and folder location together when navigating. */
static void
state_update(Data *d, const char *key, const char *id, gboolean folder)
{
	GKeyFile *file;
	const char *current = folder ? folder_id(d) : NULL;
	char *text;
	gboolean changed;
	int fd;

	if (folder && !current) {
		g_clear_pointer(&d->error, g_free);
		d->error = g_strdup("Folder has no persistent identifier");
	}
	if (!d->statefile || (!current && (!key || !id)))
		return;
	if ((fd = state_lock(d)) < 0)
		return;
	file = state_load(d);
	changed = state_set(file, "selection", key, id);
	if (current && state_set(file, "folder", "current", current))
		changed = TRUE;
	if (changed) {
		text = g_key_file_to_data(file, NULL, NULL);
		state_write(d, text);
		g_free(text);
	}
	g_key_file_unref(file);
	close(fd);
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
		state_update(d, key, id, FALSE);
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
		g_warning("rofi-webnav: selection restoration unavailable in this Rofi build");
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

static gboolean
profile_has(const char *profile, const char *name)
{
	char *path = g_build_filename(profile, name, NULL);
	gboolean exists = g_file_test(path, G_FILE_TEST_IS_REGULAR);

	g_free(path);
	return exists;
}

static char *
firefox_profile_at(const char *dir)
{
	GKeyFile *file = g_key_file_new();
	char *ini = g_build_filename(dir, "profiles.ini", NULL);
	char **groups;
	char *choice = NULL, *value, *path;
	int pass;
	unsigned int i;
	gboolean ambiguous;

	if (!g_key_file_load_from_file(file, ini, G_KEY_FILE_NONE, NULL))
		goto done;
	groups = g_key_file_get_groups(file, NULL);
	/* Install defaults first, then legacy default, then a sole usable profile. */
	for (pass = 0; pass < 3; pass++) {
		ambiguous = FALSE;
		for (i = 0; groups[i]; i++) {
			if (!pass && g_str_has_prefix(groups[i], "Install")) {
				value = g_key_file_get_string(file, groups[i], "Default", NULL);
			} else if (pass && g_str_has_prefix(groups[i], "Profile") &&
			    (pass == 2 || g_key_file_get_integer(file, groups[i], "Default", NULL) == 1)) {
				value = g_key_file_get_string(file, groups[i], "Path", NULL);
			} else {
				continue;
			}
			if (!value || !*value) {
				g_free(value);
				continue;
			}
			path = g_canonicalize_filename(value, dir);
			g_free(value);
			if (!profile_has(path, "places.sqlite")) {
				g_free(path);
				continue;
			}
			if (!choice)
				choice = path;
			else {
				if (strcmp(choice, path))
					ambiguous = TRUE;
				g_free(path);
			}
		}
		if (choice && !ambiguous)
			break;
		g_clear_pointer(&choice, g_free);
	}
	g_strfreev(groups);
done:
	g_free(ini);
	g_key_file_unref(file);
	return choice;
}

static char *
firefox_profile(void)
{
	char *dir, *profile;

	dir = g_build_filename(g_get_user_config_dir(), "mozilla", "firefox", NULL);
	profile = firefox_profile_at(dir);
	g_free(dir);
	if (!profile) {
		dir = g_build_filename(g_get_home_dir(), ".mozilla", "firefox", NULL);
		profile = firefox_profile_at(dir);
		g_free(dir);
	}
	return profile;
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
	if (d->profile_error) {
		list->error = g_strdup(d->profile_error);
	} else if (d->browser->kind == FIREFOX) {
		path = g_build_filename(d->profile, "places.sqlite", NULL);
		list->error = database_load(list->entries, path,
		    source == BOOKMARKS ? firefox_bookmarks : firefox_history, d->history_limit);
		g_free(path);
	} else if (source == BOOKMARKS) {
		list->error = chromium_bookmarks(d, list->entries);
	} else {
		path = g_build_filename(d->profile, "History", NULL);
		list->error = database_load(list->entries, path, chromium_history, d->history_limit);
		g_free(path);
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

static int
webnav_init(Mode *sw)
{
	Data *d;
	const char *profile, *browser, *mode, *remember, *limit;
	char *hash, *key, *alt;
	long long count;
	unsigned int i;

	if (sw->private_data)
		return TRUE;
	d = g_new0(Data, 1);
	d->folder = ROOT;
	d->history_limit = -1;
	limit = g_getenv("ROFI_WEBNAV_HISTORY_LIMIT");
	if (limit && *limit && !limit[strspn(limit, "0123456789")]) {
		errno = 0;
		count = strtoll(limit, NULL, 10);
		if (!errno && count > 0)
			d->history_limit = count;
	}
	remember = g_getenv("ROFI_WEBNAV_REMEMBER_ROW");
	d->remember_row = g_strcmp0(remember, "0") && g_strcmp0(remember, "false");
	browser = g_getenv("ROFI_WEBNAV_BROWSER");
	if (!browser || !*browser)
		browser = "vivaldi";
	if (!strcmp(browser, "google-chrome"))
		browser = "chrome";
	else if (!strcmp(browser, "brave-browser"))
		browser = "brave";
	else if (!strcmp(browser, "microsoft-edge"))
		browser = "edge";
	for (i = 0; i < G_N_ELEMENTS(browsers); i++)
		if (!strcmp(browser, browsers[i].name)) {
			d->browser = &browsers[i];
			break;
		}
	if (!d->browser) {
		d->browser = &browsers[0];
		d->profile_error = g_strdup_printf("Unsupported browser: %s", browser);
	}
	profile = g_getenv("ROFI_WEBNAV_PROFILE");
	if (profile && *profile) {
		d->profile = g_canonicalize_filename(profile, NULL);
	} else if (d->browser->kind == FIREFOX) {
		d->profile = firefox_profile();
	} else {
		d->profile = g_build_filename(g_get_user_config_dir(), d->browser->dir, NULL);
		if (!strcmp(d->browser->name, "opera") &&
		    !profile_has(d->profile, "Bookmarks") && !profile_has(d->profile, "History")) {
			alt = g_build_filename(d->profile, "Default", NULL);
			if (profile_has(alt, "Bookmarks") || profile_has(alt, "History")) {
				g_free(d->profile);
				d->profile = alt;
			} else {
				g_free(alt);
			}
		}
	}
	if (!d->profile && !d->profile_error)
		d->profile_error = g_strdup("Cannot determine Firefox profile; set ROFI_WEBNAV_PROFILE");
	if (d->profile) {
		key = g_strdup_printf("%s\n%s", d->browser->name, d->profile);
		hash = g_compute_checksum_for_string(G_CHECKSUM_SHA256, key, -1);
		d->statefile = g_build_filename(g_get_user_state_dir(), "rofi-webnav", hash, NULL);
		g_free(hash);
		g_free(key);
	}
	mode = g_getenv("ROFI_WEBNAV_MODE");
	if (g_strcmp0(mode, "history") == 0)
		d->current = HISTORY;
	else if (has_nicknames(d) && g_strcmp0(mode, "nicknames") == 0)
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
webnav_destroy(Mode *sw)
{
	Data *d = sw->private_data;
	unsigned int i;

	if (!d)
		return;
	restore_cancel(d);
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

	return d->current != HISTORY ? d->visible->len
	    : d->lists[HISTORY].entries->len;
}

static int
webnav_match(const Mode *sw, rofi_int_matcher **tokens, unsigned int index)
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
	Entry *e;
	const char *sep;
	char *title, *url, *nick, *head, *out;

	(void)attrs;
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
	Entry *e;

	ranking_sync(sw);
	e = get_entry(sw, index);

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
	const char *hint;
	const char *path = d->current == HISTORY ? "History" : "Bookmarks";

	if (d->current == NICKNAMES)
		path = "Nicknames";
	else if (d->current == FOLDERS)
		path = d->folder == ROOT ? "Bookmarks"
		    : strchr(g_array_index(list->entries, Entry, d->folder).text, '\n') + 1;
	escaped = g_markup_escape_text(path, -1);
	hint = !has_nicknames(d) ? "" : d->current == NICKNAMES
	    ? "  |  Alt+n: Bookmarks" : "  |  Alt+n: Nicknames";
	head = g_strdup_printf("<b>%s</b> (%u)  |  Alt+f: %s  |  Alt+t: %s%s",
	    escaped, webnav_count(sw) -
	    (d->current == FOLDERS && d->folder != ROOT),
	    d->current == FOLDERS ? "Bookmarks" : "Folders",
	    d->current == HISTORY ? "Bookmarks" : "History", hint);
	g_free(escaped);
	if (!error)
		return head;
	escaped = g_markup_escape_text(error, -1);
	out = g_strdup_printf("%s\n%s", head, escaped);
	g_free(head);
	g_free(escaped);
	return out;
}

static void
browser_exec(Data *d)
{
	const char *exec;

	if (d->exec)
		return;
	exec = g_getenv("ROFI_WEBNAV_EXEC");
	d->exec = exec && *exec ? g_strdup(exec) : g_find_program_in_path(d->browser->exec);
	if (!d->exec && d->browser->alternate)
		d->exec = g_find_program_in_path(d->browser->alternate);
	if (!d->exec)
		d->exec = g_strdup(d->browser->exec);
}

static gboolean
safe_url(const char *url)
{
	const char *scheme = url ? g_uri_peek_scheme(url) : NULL;
	const unsigned char *p;

	if (!scheme || (strcasecmp(scheme, "http") && strcasecmp(scheme, "https") &&
	    strcasecmp(scheme, "ftp") && strcasecmp(scheme, "file")))
		return FALSE;
	for (p = (const unsigned char *)url; *p; p++)
		if (*p < 32 || *p == 127)
			return FALSE;
	return TRUE;
}

static gboolean
open_url(Data *d, const char *url)
{
	GError *error = NULL;
	char *parent = NULL, *name = NULL, *userdir = NULL, *profile = NULL;
	char *argv[6] = { NULL };
	gboolean ok;

	if (!safe_url(url)) {
		g_clear_pointer(&d->error, g_free);
		d->error = g_strdup("Unsupported or unsafe URL scheme (use HTTP, HTTPS, FTP or file)");
		return FALSE;
	}
	browser_exec(d);
	argv[0] = d->exec;
	if (d->browser->kind == FIREFOX) {
		argv[1] = "--profile";
		argv[2] = d->profile;
		argv[3] = "--new-tab";
		argv[4] = (char *)url;
	} else {
		name = g_path_get_basename(d->profile);
		if (!strcmp(d->browser->name, "opera") && strcmp(name, "Default") &&
		    !g_str_has_prefix(name, "Profile ")) {
			userdir = g_strdup_printf("--user-data-dir=%s", d->profile);
			argv[1] = userdir;
			argv[2] = (char *)url;
		} else {
			parent = g_path_get_dirname(d->profile);
			userdir = g_strdup_printf("--user-data-dir=%s", parent);
			profile = g_strdup_printf("--profile-directory=%s", name);
			argv[1] = userdir;
			argv[2] = profile;
			argv[3] = (char *)url;
		}
	}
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
webnav_result(Mode *sw, int retv, char **input, unsigned int index)
{
	Data *d = sw->private_data;
	Entry *e;

	if (input && *input && !**input)
		d->priority = 0;
	else
		ranking_sync(sw);
	if ((retv & MENU_CUSTOM_COMMAND) && (retv & MENU_LOWER_MASK) == 2 &&
	    !has_nicknames(d))
		return RELOAD_DIALOG;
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
		if (!e->url) {
			GArray *entries = d->lists[BOOKMARKS].entries;
			const char *key = selection_key(d), *id;

			if (e == &up) {
				Entry *child = &g_array_index(entries, Entry, d->folder);

				d->folder = child->parent;
				key = selection_key(d);
				id = row_id(child);
			} else {
				d->folder = (unsigned int)(e - (Entry *)entries->data);
				id = row_id(e);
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
