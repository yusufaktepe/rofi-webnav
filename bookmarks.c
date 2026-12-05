#include <string.h>

#include <json-c/json.h>

#include "webnav.h"

void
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

Entry *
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

const char *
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
	char *error = NULL, *account_error = NULL, *combined;
	gboolean have_local = g_file_test(local, G_FILE_TEST_EXISTS);
	gboolean have_account = g_file_test(account, G_FILE_TEST_EXISTS);

	if (have_local || !have_account)
		error = bookmarks_json(entries, local, has_nicknames(d), FALSE);
	if (have_account)
		account_error = bookmarks_json(entries, account, has_nicknames(d), TRUE);
	if (account_error) {
		combined = error ? g_strdup_printf("Local: %s; Account: %s", error, account_error)
		    : g_strdup_printf("Account: %s", account_error);
		g_free(error);
		g_free(account_error);
		error = combined;
	} else if (error) {
		combined = g_strdup_printf("Local: %s", error);
		g_free(error);
		error = combined;
	}
	g_free(local);
	g_free(account);
	return error;
}

static const char *
column(sqlite3_stmt *stmt, int i)
{
	return (const char *)sqlite3_column_text(stmt, i);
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

char *
bookmarks_load(Data *d, GArray *entries)
{
	char *path, *error;

	if (d->browser->kind != FIREFOX)
		return chromium_bookmarks(d, entries);
	path = g_build_filename(d->profile, "places.sqlite", NULL);
	error = database_load(entries, path, firefox_bookmarks, d->history_limit);
	g_free(path);
	return error;
}
