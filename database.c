#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <string.h>
#include <sys/stat.h>

#include <gio/gio.h>
#include <glib/gstdio.h>

#include "webnav.h"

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
		const char *message;

		if (db && sqlite3_errcode(db) != SQLITE_OK) {
			rc = sqlite3_extended_errcode(db);
			message = sqlite3_errmsg(db);
		} else {
			message = sqlite3_errstr(rc);
		}
		error = g_strdup_printf("Cannot read browser database: %s", message);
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
database_snapshot(GArray *entries, const char *path, DbReader reader, sqlite3_int64 limit,
    gboolean *retry)
{
	Snapshot files[G_N_ELEMENTS(suffixes)] = { 0 };
	struct stat st;
	GError *err = NULL;
	char *dir, *base, *shm, *error = NULL;
	unsigned int i;
	int exists, rc;

	*retry = FALSE;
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
			/* A disappearing journal/WAL may simply have been checkpointed. */
			*retry = i != 0 && g_error_matches(err, G_IO_ERROR, G_IO_ERROR_NOT_FOUND);
			g_error_free(err);
			goto done;
		}
	}
	for (i = 0; i < G_N_ELEMENTS(files); i++) {
		exists = file_state(files[i].src, &st);
		if (exists < 0) {
			error = g_strdup_printf("Cannot stat %s: %s", files[i].src, g_strerror(errno));
			goto done;
		}
		if (exists != files[i].exists ||
		    (exists && !same_stat(&files[i].st, &st))) {
			*retry = TRUE;
			error = g_strdup("Browser database changed while copying");
			goto done;
		}
	}
	/* Recovery may write to the private copy, never to the browser's DB. */
	error = database_read(entries, base, SQLITE_OPEN_READWRITE, &rc, reader, limit);
	*retry = (rc & 0xff) == SQLITE_BUSY || (rc & 0xff) == SQLITE_LOCKED;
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

char *
database_load(GArray *entries, const char *path, DbReader reader, sqlite3_int64 limit)
{
	char *error;
	int rc, i;
	gboolean retry;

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
		error = database_snapshot(entries, path, reader, limit, &retry);
		if (!error || !retry)
			break;
		if (i < 2)
			g_usleep(50000);
	}
	return error;
}

char *
history_load(Data *d, GArray *entries)
{
	gboolean firefox = d->browser->kind == FIREFOX;
	char *path = g_build_filename(d->profile,
	    firefox ? "places.sqlite" : "History", NULL);
	char *error = database_load(entries, path,
	    firefox ? firefox_history : chromium_history, d->history_limit);

	g_free(path);
	return error;
}
