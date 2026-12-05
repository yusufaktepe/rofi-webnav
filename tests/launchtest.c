#include "common.h"
#include <unistd.h>

static void
check_launch(Data *d, const char *url, Mode *m, unsigned int index)
{
	const char *path = g_getenv("TEST_ARGS");
	char *args = NULL;
	char *suffix = g_strdup_printf("%s\n", url);
	unsigned int i;
	size_t n, len = strlen(suffix);

	unlink(path);
	if (m) {
		char *input = g_strdup(active.input);

		assert(webnav_result(m, MENU_OK, &input, index) == MODE_EXIT);
		g_free(input);
	} else {
		assert(open_url(d, url));
	}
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
	if (has_nicknames(d)) {
		/* Enter arrives even before preprocessing builds a new line map. */
		active.input = "AA";
		assert(!d->priority);
		check_launch(d, "https://a.test", &m, 1);
		/* Enter arrives before the nickname-selection idle callback. */
		active.input = "AA";
		g_free(preprocess_input(&m, active.input));
		assert(d->priority && d->restore_source);
		check_launch(d, "https://a.test", &m, 1);
		/* A superseded rank must not launch any stale result. */
		active.input = "AA";
		g_free(preprocess_input(&m, active.input));
		active.input = "different";
		unlink(g_getenv("TEST_ARGS"));
		assert(webnav_result(&m, MENU_OK, NULL, 1) == RELOAD_DIALOG);
		assert(!g_file_test(g_getenv("TEST_ARGS"), G_FILE_TEST_EXISTS));
		/* A manually chosen row after idle must still be honored. */
		active.input = "AA";
		g_free(preprocess_input(&m, active.input));
		idle();
		check_launch(d, "https://b.test", &m, 1);
	}
	check_launch(d, "HTTPS://example.test/", NULL, 0);
	check_launch(d, "file:///tmp/test.html", NULL, 0);
	check_launch(d, "https://example.test/", NULL, 0);
	assert(g_file_get_contents(g_getenv("TEST_ARGS"), &args, NULL, NULL));
	puts(args);
	g_free(args);
	webnav_destroy(&m);
	return 0;
}
