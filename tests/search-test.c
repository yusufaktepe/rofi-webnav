#include "common.h"
#include <unistd.h>
/* Inject deterministic Google responses without making a network request. */
#include "../search.c"

static gboolean
parse_text(Search *s, const char *body)
{
	return parse(s, body, strlen(body));
}

static void
type(Mode *m, const char *input)
{
	char *query;

	active.input = input;
	query = preprocess_input(m, input);
	assert(!strcmp(query, input));
	g_free(query);
	idle();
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

static void
test_config(unsigned int limit, const char *language)
{
	Mode m = mode;
	Data *d;
	Search *s;
	char *url, *expected;

	start(&m, "search");
	d = m.private_data;
	s = d->search;
	assert(s->limit == limit);
	type(&m, "Türkçe & C++");
	assert(search_count(s) == 1 && !!s->source == !!limit);
	url = suggestion_url(s);
	expected = g_strconcat("https://suggestqueries.google.com/complete/search?client=firefox&ie=UTF-8&oe=UTF-8&q=T%C3%BCrk%C3%A7e%20%26%20C%2B%2B",
	    *language ? "&hl=" : "", language, NULL);
	assert(!strcmp(url, expected));
	g_free(url);
	g_free(expected);
	cancel(s);
	assert(parse_text(s, "[\"q\",[\"one\",\"one\",\"two\",\"three\",\"four\"]]"));
	assert(search_count(s) == 1 + (limit < 4 ? limit : 4));
	assert_launch(&m, MENU_CUSTOM_INPUT, 0, "https://www.google.com/search?q=T%C3%BCrk%C3%A7e%20%26%20C%2B%2B");
	webnav_destroy(&m);
	puts("Search configuration: PASS");
}

int
main(int argc, char **argv)
{
	Mode m = mode;
	Data *d;
	Search *s;
	char *text, query[32];
	int state = 0;
	unsigned int n, i;
	GPtrArray *cached;

	if (argc == 3) {
		test_config((unsigned int)strtoul(argv[1], NULL, 10), argv[2]);
		return 0;
	}
	start(&m, "search");
	d = m.private_data;
	s = d->search;
	assert(d->current == SEARCH && s && !d->lists[BOOKMARKS].entries &&
	    !d->lists[HISTORY].entries && !d->exec && !webnav_count(&m));
	assert(view.reload && !selection_key(d));
	n = reloads;
	type(&m, "arch");
	assert(s->source && webnav_count(&m) == 1 && reloads > n);
	assert(!strcmp(search_row(s, 0), "arch") && active.selected == 0);
	n = reloads;
	active.selected = 42;
	type(&m, "archx");
	assert(reloads == n && active.selected == 0);
	type(&m, "arch");
	assert(reloads == n);
	active.selected = 2;
	type(&m, "arch");
	assert(active.selected == 2); /* Same query preserves manual selection. */
	cancel(s);
	assert(parse_text(s, "[\"arch\",[\"arch\",\"arch linux\",\"arch wiki\",\"arch wiki\",\"<test>&\",42,\"\",\"bad\\nline\"]]"));
	cache_store(s);
	cached = s->rows;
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
	type(&m, "arch");
	assert(!s->source && search_count(s) == 4 && !search_error(s));
	/* A fast Enter before the deferred selection reset searches the typed query. */
	type(&m, "different");
	active.input = "arch";
	text = preprocess_input(&m, active.input);
	g_free(text);
	assert(d->restore_source && s->rows == cached);
	assert_launch(&m, MENU_OK, 2, "https://www.google.com/search?q=arch");
	assert(s->rows == cached); /* Cache hit reuses the immutable array. */
	assert(!strcmp(search_row(s, 1), "arch linux"));
	/* Equal-sized cache hits replace the contents and still request a reload. */
	type(&m, "equal size");
	cancel(s);
	assert(parse_text(s, "[\"q\",[\"different one\",\"different two\",\"different three\"]]"));
	cache_store(s);
	n = reloads;
	type(&m, "arch");
	assert(reloads > n && search_count(s) == 4 && !strcmp(search_row(s, 1), "arch linux"));
	n = reloads;
	type(&m, "equal size");
	assert(reloads > n && search_count(s) == 4 && !strcmp(search_row(s, 1), "different one"));
	/* An input pointer may alias a suggestion owned by the current array. */
	type(&m, "uncached");
	cancel(s);
	assert(parse_text(s, "[\"uncached\",[\"alias query\"]]"));
	search_update(s, search_row(s, 1));
	assert(!strcmp(search_row(s, 0), "alias query") && search_count(s) == 1);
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
		assert(!s->source && search_count(s) == 2 && !search_error(s));
		assert(!strcmp(search_row(s, 1), "loopback suggestion"));
		type(&m, "empty response");
		cancel(s);
		assert(parse_text(s, "[\"empty response\",[]]"));
		cache_store(s);
		type(&m, "loopback");
		assert(!s->source && search_count(s) == 2);
		type(&m, "empty response");
		assert(!s->source && search_count(s) == 1 && !search_error(s));
		/* Real HTTP failure and invalid JSON, not just injected status. */
		for (n = 0; n < 2; n++) {
			const char *query = n ? "invalid json" : "http failure";
			char *url = g_strconcat(g_getenv("TEST_SUGGEST_URL"), n ? "invalid" : "failure", NULL);

			type(&m, query);
			cancel(s);
			request(s);
			assert(s->easy && s->source);
			assert(curl_easy_setopt(s->easy, CURLOPT_URL, url) == CURLE_OK);
			assert(curl_easy_setopt(s->easy, CURLOPT_NOPROXY, "*") == CURLE_OK);
			g_free(url);
			for (i = 0; i < 600 && s->source; i++) {
				g_usleep(10000);
				idle();
			}
			assert(!s->source && search_count(s) == 1 && search_error(s));
			assert(!strcmp(search_error(s), n ? "Invalid Google suggestion response" : "Google suggestions unavailable"));
			type(&m, "loopback");
			assert(!s->source && !search_error(s));
			type(&m, query);
			assert(s->source && !search_error(s)); /* Failed query was not cached. */
		}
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
	assert(d->current == BOOKMARKS && d->search == s && !s->source && !s->easy && !search_count(s) && d->lists[BOOKMARKS].entries);
	assert(action(&m, MENU_CUSTOM_COMMAND | 5, 0) == RESET_DIALOG);
	assert(d->current == SEARCH && d->search == s && !webnav_count(&m));
	type(&m, "arch");
	assert(!s->source && search_count(s) == 4);
	type(&m, "invalid response");
	cancel(s);
	assert(!parse_text(s, "broken") && !parse_text(s, "[\"bad\",{}]"));
	assert(!parse_text(s, "[\"bad\",[\"x\"]]junk"));
	assert(!parse_text(s, "[\"bad\",[\"x\",]]"));
	assert(!parse_text(s, "[42,[]]"));
	assert(!parse_text(s, "[\"bad\",[\"\xff\"]]"));
	assert(!parse(s, "[\"bad\",[]]\0junk", sizeof("[\"bad\",[]]\0junk") - 1));
	assert(search_count(s) == 1);
	assert(parse_text(s, "[\"bad\",[\"bad\\u0000suffix\",\"bad\\u0001\",\"bad\\u007f\",\"bad\\u0085\",\"valid\"]] \n"));
	assert(search_count(s) == 2 && !strcmp(search_row(s, 1), "valid"));
	/* Failure is not cached and does not block launching the original query. */
	s->error = "Google suggestions unavailable";
	text = message(&m);
	assert(strstr(text, s->error));
	g_free(text);
	type(&m, "arch");
	assert(!s->error && !s->source);
	type(&m, "invalid response");
	assert(s->source && !s->error);
	/* FIFO eviction bounds the session cache. */
	for (i = 0; i < CACHE_SIZE; i++) {
		snprintf(query, sizeof(query), "cache %u", i);
		type(&m, query);
		cancel(s);
		assert(parse_text(s, "[\"cache\",[\"cached result\"]]"));
		cache_store(s);
	}
	type(&m, "cache 0");
	assert(!s->source && search_count(s) == 2);
	type(&m, "arch");
	assert(s->source && search_count(s) == 1);
	assert(action(&m, MENU_CUSTOM_COMMAND | 5, 0) == RESET_DIALOG);
	assert(d->current == HISTORY && d->search == s && !s->source && !s->easy && !search_count(s));
	assert(action(&m, MENU_CUSTOM_COMMAND | 5, 0) == RESET_DIALOG);
	assert(d->current == NICKNAMES);
	assert(action(&m, MENU_CUSTOM_COMMAND | 5, 0) == RESET_DIALOG);
	assert(d->current == FOLDERS);
	webnav_destroy(&m);
	/* A build lacking either helper group must not even schedule HTTP work. */
	for (i = 0; i < 2; i++) {
		start(&m, "bookmarks");
		d = m.private_data;
		if (i)
			view.reload = NULL;
		else
			view.available = FALSE;
		action(&m, MENU_CUSTOM_COMMAND | 4, 0);
		s = d->search;
		assert(!s->live);
		n = reloads;
		type(&m, "typed only");
		assert(!s->source && !s->multi && !s->initialized && reloads == n);
		assert_launch(&m, MENU_CUSTOM_INPUT, 0, "https://www.google.com/search?q=typed%20only");
		webnav_destroy(&m);
	}
	puts("Google Search regression: PASS");
	return 0;
}
