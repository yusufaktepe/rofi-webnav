#include <stdlib.h>
#include <string.h>

#include <curl/curl.h>
#include <json-c/json.h>

#include "webnav.h"

#ifndef WEBNAV_SUGGEST_ENDPOINT
#define WEBNAV_SUGGEST_ENDPOINT "https://suggestqueries.google.com/complete/search?client=firefox&ie=UTF-8&oe=UTF-8&q="
#endif

enum { CACHE_SIZE = 16, DEFAULT_LIMIT = 10, MAX_LIMIT = 100, MAX_QUERY = 2048,
       MAX_RESPONSE = 65536, DEBOUNCE_MS = 180, TRANSFER_MS = 25,
       CONNECT_MS = 2000, TIMEOUT_MS = 4000 };

typedef struct {
	char *query;
	GPtrArray *rows;
} Cached;

/* Only Search creates this object. All work and callbacks run on the main
 * context; the timeout exists only while a debounced request is pending. */
struct Search {
	char *query, *language;
	GPtrArray *rows;
	Cached cache[CACHE_SIZE];
	unsigned int next, limit;
	const char *error;
	CURLM *multi;
	CURL *easy;
	char *body;
	size_t length;
	guint source;
	gboolean initialized, live;
	const char *(*input)(gpointer);
	void (*reload)(gpointer);
	gpointer data;
};

static void
transfer_clear(Search *s)
{
	if (s->easy) {
		curl_multi_remove_handle(s->multi, s->easy);
		curl_easy_cleanup(s->easy);
		s->easy = NULL;
	}
	g_clear_pointer(&s->body, g_free);
	s->length = 0;
}

static void
cancel(Search *s)
{
	if (s->source) {
		g_source_remove(s->source);
		s->source = 0;
	}
	transfer_clear(s);
}

Search *
search_new(const char *(*input)(gpointer), void (*reload)(gpointer), gpointer data, gboolean live)
{
	Search *s = g_new0(Search, 1);
	const char *limit = g_getenv("ROFI_WEBNAV_SUGGESTION_LIMIT");
	const char *language = g_getenv("ROFI_WEBNAV_SUGGESTION_LANGUAGE");
	unsigned long count;

	s->limit = DEFAULT_LIMIT;
	if (limit && *limit && !limit[strspn(limit, "0123456789")]) {
		count = strtoul(limit, NULL, 10);
		if (count <= MAX_LIMIT)
			s->limit = count;
	}
	if (language && *language)
		s->language = g_uri_escape_string(language, NULL, FALSE);
	s->query = g_strdup("");
	s->rows = g_ptr_array_new_with_free_func(g_free);
	s->input = input;
	s->reload = reload;
	s->data = data;
	s->live = live;
	return s;
}

void
search_free(Search *s)
{
	unsigned int i;

	if (!s)
		return;
	cancel(s);
	if (s->multi)
		curl_multi_cleanup(s->multi);
	if (s->initialized)
		curl_global_cleanup();
	for (i = 0; i < CACHE_SIZE; i++) {
		g_free(s->cache[i].query);
		g_clear_pointer(&s->cache[i].rows, g_ptr_array_unref);
	}
	g_ptr_array_unref(s->rows);
	g_free(s->query);
	g_free(s->language);
	g_free(s);
}

static size_t
receive(char *ptr, size_t size, size_t nmemb, void *data)
{
	Search *s = data;
	size_t n;

	/* Bound both the response and the allocation, even for chunked replies. */
	if (size && nmemb > (MAX_RESPONSE - s->length) / size)
		return 0;
	n = size * nmemb;
	s->body = g_renew(char, s->body, s->length + n + 1);
	memcpy(s->body + s->length, ptr, n);
	s->length += n;
	s->body[s->length] = '\0';
	return n;
}

static gboolean
valid_suggestion(const char *text, size_t length)
{
	const unsigned char *p = (const unsigned char *)text;

	if (!length || strlen(text) != length || !text[strspn(text, " ")] ||
	    !g_utf8_validate(text, -1, NULL))
		return FALSE;
	for (; *p; p++)
		if (*p < 0x20 || *p == 0x7f ||
		    (*p == 0xc2 && p[1] >= 0x80 && p[1] <= 0x9f))
			return FALSE;
	return TRUE;
}

/* Keep Google's ordering; reject malformed responses and skip unusable
 * entries, duplicates and the original query (already row zero). */
static gboolean
parse(Search *s, const char *body, size_t length)
{
	struct json_tokener *tok;
	struct json_object *root, *items, *item;
	const char *text;
	size_t i;
	unsigned int j;
	gboolean ok;

	if (!body || !length || length > MAX_RESPONSE || memchr(body, '\0', length))
		return FALSE;
	if (!(tok = json_tokener_new()))
		return FALSE;
	json_tokener_set_flags(tok, JSON_TOKENER_STRICT | JSON_TOKENER_VALIDATE_UTF8);
	root = json_tokener_parse_ex(tok, body, (int)length);
	ok = json_tokener_get_error(tok) == json_tokener_success &&
	    json_tokener_get_parse_end(tok) == length;
	json_tokener_free(tok);
	if (!ok || !json_object_is_type(root, json_type_array) ||
	    !json_object_is_type(json_object_array_get_idx(root, 0), json_type_string) ||
	    !json_object_is_type(items = json_object_array_get_idx(root, 1), json_type_array)) {
		json_object_put(root);
		return FALSE;
	}
	for (i = 0; i < json_object_array_length(items) && s->rows->len < s->limit; i++) {
		item = json_object_array_get_idx(items, i);
		if (!json_object_is_type(item, json_type_string))
			continue;
		text = json_object_get_string(item);
		if (!valid_suggestion(text, json_object_get_string_len(item)) || !strcmp(s->query, text))
			continue;
		for (j = 0; j < s->rows->len; j++)
			if (!strcmp(g_ptr_array_index(s->rows, j), text))
				break;
		if (j == s->rows->len)
			g_ptr_array_add(s->rows, g_strdup(text));
	}
	json_object_put(root);
	return TRUE;
}

/* Immutable, bounded FIFO cache; successful empty responses are cacheable.
 * Keep the object across view switches, but cancel all network work on exit. */
static void
cache_store(Search *s)
{
	Cached *entry = &s->cache[s->next];

	g_free(entry->query);
	g_clear_pointer(&entry->rows, g_ptr_array_unref);
	entry->query = g_strdup(s->query);
	entry->rows = g_ptr_array_ref(s->rows);
	s->next = (s->next + 1) % CACHE_SIZE;
}

static GPtrArray *
cache_lookup(const Search *s)
{
	unsigned int i;

	for (i = 0; i < CACHE_SIZE; i++)
		if (!g_strcmp0(s->cache[i].query, s->query))
			return s->cache[i].rows;
	return NULL;
}

static gboolean
current(Search *s)
{
	const char *input = s->input(s->data);

	return input && !g_strcmp0(input, s->query);
}

static gboolean
perform(gpointer data)
{
	Search *s = data;
	CURLMsg *msg;
	int running, left;
	long code;
	const char *error = "Google suggestions unavailable";

	if (current(s) && curl_multi_perform(s->multi, &running) == CURLM_OK) {
		while ((msg = curl_multi_info_read(s->multi, &left))) {
			if (msg->msg != CURLMSG_DONE)
				continue;
			if (msg->data.result == CURLE_OPERATION_TIMEDOUT)
				error = "Google suggestions timed out";
			else if (msg->data.result == CURLE_OK &&
			    curl_easy_getinfo(s->easy, CURLINFO_RESPONSE_CODE, &code) == CURLE_OK && code == 200) {
				if (parse(s, s->body, s->length)) {
					cache_store(s);
					error = NULL;
				} else {
					error = "Invalid Google suggestion response";
				}
			}
			break;
		}
		if (running)
			return G_SOURCE_CONTINUE;
	}
	s->source = 0;
	transfer_clear(s);
	if (current(s)) {
		s->error = error;
		s->reload(s->data);
	} else {
		search_update(s, "");
	}
	return G_SOURCE_REMOVE;
}

static char *
suggestion_url(const Search *s)
{
	char *query = g_uri_escape_string(s->query, NULL, FALSE);
	char *url = g_strconcat(WEBNAV_SUGGEST_ENDPOINT,
	    query, s->language ? "&hl=" : "", s->language ? s->language : "", NULL);

	g_free(query);
	return url;
}

static gboolean
request(gpointer data)
{
	Search *s = data;
	char *url;

	s->source = 0;
	if (!current(s)) {
		search_update(s, "");
		return G_SOURCE_REMOVE;
	}
	if (!s->initialized) {
		if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK)
			goto fail;
		s->initialized = TRUE;
	}
	/* Do not fall back to a synchronous DNS resolver on the UI thread. */
	if (!(curl_version_info(CURLVERSION_NOW)->features & CURL_VERSION_ASYNCHDNS))
		goto fail;
	if (!s->multi)
		s->multi = curl_multi_init();
	if (!s->multi || !(s->easy = curl_easy_init()))
		goto fail;
	url = suggestion_url(s);
	curl_easy_setopt(s->easy, CURLOPT_URL, url);
	g_free(url);
	curl_easy_setopt(s->easy, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(s->easy, CURLOPT_CONNECTTIMEOUT_MS, (long)CONNECT_MS);
	curl_easy_setopt(s->easy, CURLOPT_TIMEOUT_MS, (long)TIMEOUT_MS);
	curl_easy_setopt(s->easy, CURLOPT_WRITEFUNCTION, receive);
	curl_easy_setopt(s->easy, CURLOPT_WRITEDATA, s);
	curl_easy_setopt(s->easy, CURLOPT_USERAGENT, "rofi-webnav/1.0");
	if (curl_multi_add_handle(s->multi, s->easy) != CURLM_OK)
		goto fail;
	s->source = g_timeout_add(TRANSFER_MS, perform, s);
	return G_SOURCE_REMOVE;
fail:
	transfer_clear(s);
	s->error = "Cannot initialize live Google suggestions";
	s->reload(s->data);
	return G_SOURCE_REMOVE;
}

static gboolean
blank(const char *input)
{
	return !input || !input[strspn(input, " \t\r\n")];
}

gboolean
search_update(Search *s, const char *input)
{
	GPtrArray *cached = NULL;
	unsigned int count = search_count(s);
	gboolean had_error = s->error != NULL;
	char *query;

	if (blank(input))
		input = "";
	if (!strcmp(s->query, input))
		return FALSE;
	/* Input may point to a previous suggestion. Copy before releasing rows. */
	query = g_strdup(input);
	cancel(s);
	g_free(s->query);
	s->query = query;
	s->error = NULL;
	if (*query && s->live && s->limit)
		cached = cache_lookup(s);
	/* On cache hits, borrow the immutable array without allocating an empty one. */
	if (cached)
		g_ptr_array_ref(cached);
	g_ptr_array_unref(s->rows);
	s->rows = cached ? cached : g_ptr_array_new_with_free_func(g_free);
	if (*query && s->live && s->limit && !cached) {
		if (strlen(query) <= MAX_QUERY)
			s->source = g_timeout_add(DEBOUNCE_MS, request, s);
		else
			s->error = "Query too long for live suggestions";
	}
	/* A cache hit can replace every suggestion without changing the count.
	 * Plain typed-query edits still use Rofi's normal refilter. */
	if (s->live && (count != search_count(s) || (cached && cached->len) || had_error || s->error))
		s->reload(s->data);
	return TRUE;
}

const char *
search_error(const Search *s)
{
	return s ? s->error : NULL;
}

unsigned int
search_count(const Search *s)
{
	return s && s->query && *s->query ? 1 + s->rows->len : 0;
}

const char *
search_row(const Search *s, unsigned int index)
{
	if (index >= search_count(s))
		return NULL;
	return index ? g_ptr_array_index(s->rows, index - 1) : s->query;
}

const char *
search_choice(const Search *s, const char *input, unsigned int index)
{
	const char *row;

	if (s && !g_strcmp0(s->query, input) && (row = search_row(s, index)))
		return row;
	return input;
}

char *
search_url(const char *query)
{
	char *encoded, *url;

	if (blank(query))
		return NULL;
	encoded = g_uri_escape_string(query, NULL, FALSE);
	url = g_strconcat("https://www.google.com/search?q=", encoded, NULL);
	g_free(encoded);
	return url;
}
