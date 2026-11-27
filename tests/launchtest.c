#include "common.h"
#include <unistd.h>

static void
launch(Data *d, const char *url)
{
	const char *path = g_getenv("TEST_ARGS");
	char *args = NULL;
	char *suffix = g_strdup_printf("%s\n", url);
	unsigned int i;
	size_t n, len = strlen(suffix);

	unlink(path);
	assert(open_url(d, url));
	for (i = 0; i < 100; i++) {
		if (g_file_get_contents(path, &args, NULL, NULL)) {
			n = strlen(args);
			if (n >= len && !strcmp(args + n - len, suffix))
				break;
			g_free(args);
			args = NULL;
		}
		g_usleep(10000);
	}
	assert(i < 100);
	g_free(args);
	g_free(suffix);
}

int
main(int argc, char **argv)
{
	Mode m = mode;
	Data *d;
	char *saved, *args;

	assert(argc == 2);
	start(&m, "bookmarks");
	d = m.private_data;
	assert(!d->exec);
	assert(d->remember_row == (strcmp(argv[1], "off") != 0));
	if (d->remember_row) {
		selection_save(d, get_entry(&m, 0));
		assert(g_file_get_contents(d->statefile, &saved, NULL, NULL));
		g_free(saved);
	} else {
		assert(active.selected == G_MAXUINT);
		selection_save(d, get_entry(&m, 0));
	}
	assert(!open_url(d, "javascript:alert(1)"));
	assert(!open_url(d, "data:text/html,test"));
	assert(!open_url(d, "custom:payload"));
	assert(!open_url(d, "https://example.test/\n"));
	assert(!d->exec);
	g_clear_pointer(&d->error, g_free);
	launch(d, "HTTPS://example.test/");
	launch(d, "file:///tmp/test.html");
	launch(d, "https://example.test/");
	assert(g_file_get_contents(g_getenv("TEST_ARGS"), &args, NULL, NULL));
	puts(args);
	g_free(args);
	webnav_destroy(&m);
	return 0;
}
