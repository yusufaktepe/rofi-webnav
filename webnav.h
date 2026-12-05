#ifndef WEBNAV_H
#define WEBNAV_H

#include <glib.h>
#include <sqlite3.h>

typedef enum { BOOKMARKS, HISTORY, NLISTS, FOLDERS = NLISTS, NICKNAMES, SEARCH, NVIEWS } View;
typedef enum { VIVALDI, CHROMIUM, FIREFOX } BrowserKind;

#define ROOT G_MAXUINT

typedef struct {
	const char *name, *dir, *exec, *alternate;
	BrowserKind kind;
} Browser;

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

typedef struct Search Search;

typedef struct {
	View id, toggle;
	const char *name, *option;
	unsigned int key; /* Zero-based Rofi custom command. */
	gboolean nicknames;
} ViewInfo;

extern const ViewInfo views[NVIEWS];

typedef struct {
	List lists[NLISTS];
	Search *search;
	GPtrArray *visible; /* Borrows entries from the bookmark array. */
	GPtrArray *nicknamed; /* Only nicknamed entries in the current view. */
	Entry **ranked;
	unsigned int priority, ranked_cap, folder;
	View current;
	sqlite3_int64 history_limit;
	guint restore_source;
	gboolean remember_row, folder_restored;
	const Browser *browser;
	char *profile, *exec, *statefile, *profile_error, *error, *state_error;
} Data;

/* browser.c */
void config_init(Data *d);
gboolean has_nicknames(const Data *d);
gboolean view_supported(const Data *d, const ViewInfo *v);
gboolean open_url(Data *d, const char *url);

/* bookmarks.c */
void entry_free(gpointer ptr);
const char *folder_path(GArray *entries, unsigned int parent);
Entry *entry_add(GArray *entries, const char *title, const char *url,
    const char *nickname, unsigned int parent);
char *bookmarks_load(Data *d, GArray *entries);

/* database.c */
typedef int (*DbReader)(GArray *, sqlite3 *, sqlite3_int64);
char *database_load(GArray *entries, const char *path, DbReader reader,
    sqlite3_int64 limit);
char *history_load(Data *d, GArray *entries);

/* state.c */
void folder_restore(Data *d);
const char *selection_key(Data *d);
void state_update(Data *d, const char *key, const char *id, gboolean folder);
void selection_save(Data *d, const Entry *e);
unsigned int selection_restore(Data *d);

/* search.c */
Search *search_new(const char *(*input)(gpointer), void (*reload)(gpointer), gpointer data, gboolean live);
void search_free(Search *s);
gboolean search_update(Search *s, const char *input);
const char *search_error(const Search *s);
unsigned int search_count(const Search *s);
const char *search_row(const Search *s, unsigned int index);
const char *search_choice(const Search *s, const char *input, unsigned int index);
char *search_url(const char *query);

#endif
