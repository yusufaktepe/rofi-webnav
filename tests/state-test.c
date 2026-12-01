#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdio.h>
#include <sys/wait.h>
#include <string.h>
#include <unistd.h>
#include "state-read.h"

int main(int argc, char **argv)
{
	Data d = { 0 };
	unsigned int i, j;
	pid_t children[4];
	char key[32], *value, *path;
	const char *broken = "[selection\nbookmarks=guid:preserve\n";
	int status;

	assert(argc == 2);
	d.statefile = argv[1];
	for (i = 0; i < G_N_ELEMENTS(children); i++) {
		children[i] = fork();
		assert(children[i] >= 0);
		if (!children[i]) {
			for (j = 0; j < 30; j++) {
				snprintf(key, sizeof(key), "%u-%u", i, j);
				state_update(&d, key, "guid:test", FALSE);
				assert(!d.error);
			}
			_exit(0);
		}
	}
	for (i = 0; i < G_N_ELEMENTS(children); i++) {
		assert(waitpid(children[i], &status, 0) == children[i]);
		assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);
		for (j = 0; j < 30; j++) {
			snprintf(key, sizeof(key), "%u-%u", i, j);
			value = state_get(&d, "selection", key);
			assert(value && !strcmp(value, "guid:test"));
			g_free(value);
		}
	}
	puts("Concurrent state updates: PASS");
	/* A malformed file must survive a failed read-modify-write byte for byte. */
	path = g_strdup_printf("%s.broken", argv[1]);
	d.statefile = path;
	assert(g_file_set_contents_full(path, broken, -1, G_FILE_SET_CONTENTS_CONSISTENT, 0600, NULL));
	state_update(&d, "bookmarks", "guid:new", FALSE);
	assert(d.state_error && strstr(d.state_error, "leaving it unchanged"));
	assert(g_file_get_contents(path, &value, NULL, NULL) && !strcmp(value, broken));
	g_free(value);
	/* A directory at the state path is another read error, even as root. */
	assert(!unlink(path) && !g_mkdir_with_parents(path, 0700));
	state_update(&d, "bookmarks", "guid:new", FALSE);
	assert(d.state_error && !rmdir(path));
	/* A genuinely missing file remains writable, including after an error. */
	state_update(&d, "bookmarks", "guid:new", FALSE);
	assert(!d.state_error);
	value = state_get(&d, "selection", "bookmarks");
	assert(value && !strcmp(value, "guid:new"));
	g_free(value);
	assert(!unlink(path));
	g_free(path);
	puts("State read-error protection: PASS");
	return 0;
}
