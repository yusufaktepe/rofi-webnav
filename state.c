#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/file.h>
#include <unistd.h>

#include "webnav.h"

/* Treat only a missing file as new state. Never replace unreadable or
 * malformed state with an empty key file. */
static GKeyFile *
state_load(Data *d)
{
	GKeyFile *file = g_key_file_new();
	GError *err = NULL;
	char *message;

	if (!d->statefile)
		return file;
	if (g_key_file_load_from_file(file, d->statefile, G_KEY_FILE_NONE, &err)) {
		g_clear_pointer(&d->state_error, g_free);
		return file;
	}
	g_key_file_unref(file);
	if (g_error_matches(err, G_FILE_ERROR, G_FILE_ERROR_NOENT)) {
		g_error_free(err);
		g_clear_pointer(&d->state_error, g_free);
		return g_key_file_new();
	}
	message = g_strdup_printf("Cannot read state; leaving it unchanged: %s", err->message);
	if (g_strcmp0(message, d->state_error))
		g_warning("rofi-webnav: %s", message);
	g_free(d->state_error);
	d->state_error = message;
	g_error_free(err);
	return NULL;
}

static char *
state_get(Data *d, const char *group, const char *key)
{
	GKeyFile *file = state_load(d);
	char *id = NULL;

	if (file) {
		id = g_key_file_get_string(file, group, key, NULL);
		g_key_file_unref(file);
	}
	return id;
}

void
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
void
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
	if (!file) {
		close(fd);
		return;
	}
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

const char *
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

void
selection_save(Data *d, const Entry *e)
{
	const char *key;

	if (e && e->id && (key = selection_key(d)))
		state_update(d, key, e->id, FALSE);
}

unsigned int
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

			if (!g_strcmp0(id, e->id)) {
				row = i;
				break;
			}
		}
	g_free(id);
	return row;
}
