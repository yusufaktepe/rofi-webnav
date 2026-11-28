#include "common.h"
#include <unistd.h>
/* Inject deterministic Google responses without making a network request. */
#include "../search.c"

static void
type(Mode *m, const char *input)
{
	char *query;

	active.input = input;
	query = preprocess_input(m, input);
	assert(!strcmp(query, input));
	g_free(query);
}

static void
assert_launch(Mode *m, int key, unsigned int index, const char *expected)
{
	char *input = g_strdup(active.input), *args = NULL;
	const char *path = g_getenv("TEST_ARGS");
	char *suffix = g_strdup_printf("%s\n", expected);
	unsigned int i;

	unlink(path);
	assert(webnav_result(m, key, &input, index) == MODE_EXIT);
	for (i = 0; i < 100; i++) {
		if (g_file_get_contents(path, &args, NULL, NULL)) {
			size_t n = strlen(args), len = strlen(suffix);
			if (n >= len && !strcmp(args + n - len, suffix))
				break;
			g_clear_pointer(&args, g_free);
		}
		g_usleep(10000);
	}
	assert(i < 100);
	g_free(args);
	g_free(suffix);
	g_free(input);
}

int
main(void)
{
	Mode m = mode;
	Data *d;
	Search *s;
	char *text;
	int state = 0;
	unsigned int n;

	start(&m, "search");
	d = m.private_data;
	s = d->search;
	assert(d->current == SEARCH && s && !d->lists[BOOKMARKS].entries &&
	    !d->lists[HISTORY].entries && !d->exec && !webnav_count(&m));
	assert(view.reload && !selection_key(d));
	n = reloads;
	type(&m, "arch");
	assert(s->source && webnav_count(&m) == 1 && reloads > n);
	assert(!strcmp(search_row(s, 0), "arch"));
	cancel(s);
	parse(s, "[\"arch\",[\"arch\",\"arch linux\",\"arch wiki\",\"arch wiki\",\"<test>&\",42,\"\",\"bad\\nline\"]]");
	assert(webnav_count(&m) == 4);
	assert(webnav_match(&m, NULL, 3)); /* Not locally filtered. */
	assert(!webnav_match(&m, NULL, 4));
	text = print_entry(&m, 3, &state, NULL, TRUE);
	assert(!strcmp(text, "&lt;test&gt;&amp;") && (state & ROW_MARKUP));
	g_free(text);
	text = completion(&m, 2);
	assert(!strcmp(text, "arch wiki"));
	g_free(text);
	assert_launch(&m, MENU_OK, 1, "https://www.google.com/search?q=arch%20linux");
	assert_launch(&m, MENU_CUSTOM_INPUT, 1, "https://www.google.com/search?q=arch");
	/* Replacing or clearing input must invalidate the old selection. */
	type(&m, "Türkçe & C++");
	assert(s->source && webnav_count(&m) == 1);
	n = s->source;
	type(&m, "Türkçe & C++");
	assert(s->source == n); /* Refilter on reload does not restart requests. */
	cancel(s);
	assert_launch(&m, MENU_OK, 3, "https://www.google.com/search?q=T%C3%BCrk%C3%A7e%20%26%20C%2B%2B");
	assert(!strcmp(search_choice(s, "new", 1), "new"));
	type(&m, "clear me");
	assert(s->source);
	active.input = ""; /* Rofi skips preprocessing for an empty input. */
	assert(!webnav_count(&m) && !s->source);
	assert(!search_url(" \t") && !search_url(NULL));
	type(&m, "cancel this");
	assert(s->source);
	active.input = "";
	/* Simulate the debounce firing after the user has cleared the input. */
	cancel(s);
	request(s);
	assert(!s->source && !search_count(s));
	assert(!s->easy && !s->multi);
	/* Exercise actual nonblocking libcurl I/O against a local fixture only. */
	if (g_getenv("TEST_SUGGEST_URL") &&
	    (curl_version_info(CURLVERSION_NOW)->features & CURL_VERSION_ASYNCHDNS)) {
		unsigned int i;

		type(&m, "loopback");
		cancel(s);
		request(s);
		assert(s->easy && s->source);
		assert(curl_easy_setopt(s->easy, CURLOPT_URL, g_getenv("TEST_SUGGEST_URL")) == CURLE_OK);
		assert(curl_easy_setopt(s->easy, CURLOPT_NOPROXY, "*") == CURLE_OK);
		for (i = 0; i < 600 && s->source; i++) {
			g_usleep(10000);
			idle();
		}
		assert(!s->source && search_count(s) == 2);
		assert(!strcmp(search_row(s, 1), "loopback suggestion"));
		type(&m, "cancel active");
		cancel(s);
		request(s);
		assert(s->easy && s->source);
		assert(curl_easy_setopt(s->easy, CURLOPT_URL, g_getenv("TEST_SUGGEST_URL")) == CURLE_OK);
		type(&m, "replacement");
		assert(!s->easy && search_count(s) == 1 && s->source);
	}
	type(&m, "before switch");
	assert(s->source);
	assert(action(&m, MENU_CUSTOM_COMMAND | 6, 0) == RESET_DIALOG);
	assert(d->current == BOOKMARKS && !d->search && d->lists[BOOKMARKS].entries);
	assert(action(&m, MENU_CUSTOM_COMMAND | 5, 0) == RESET_DIALOG);
	assert(d->current == SEARCH && d->search && !webnav_count(&m));
	assert(action(&m, MENU_CUSTOM_COMMAND | 5, 0) == RESET_DIALOG);
	assert(d->current == HISTORY && !d->search);
	assert(action(&m, MENU_CUSTOM_COMMAND | 5, 0) == RESET_DIALOG);
	assert(d->current == NICKNAMES);
	assert(action(&m, MENU_CUSTOM_COMMAND | 5, 0) == RESET_DIALOG);
	assert(d->current == FOLDERS);
	webnav_destroy(&m);
	puts("Google Search regression: PASS");
	return 0;
}
