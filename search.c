#include <string.h>

#include <curl/curl.h>
#include <json-c/json.h>

#include "webnav.h"

/* Only Search creates this object. All work and callbacks run on the main
 * context; the timeout exists only while a debounced request is pending. */
struct Search {
	char *query;
	GPtrArray *rows;
	CURLM *multi;
	CURL *easy;
	char *body;
	size_t length;
	guint source;
	gboolean initialized;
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
search_new(const char *(*input)(gpointer), void (*reload)(gpointer), gpointer data)
{
	Search *s = g_new0(Search, 1);

	s->query = g_strdup("");
	s->rows = g_ptr_array_new_with_free_func(g_free);
	s->input = input;
	s->reload = reload;
	s->data = data;
	return s;
}

void
search_free(Search *s)
{
	if (!s)
		return;
	cancel(s);
	if (s->multi)
		curl_multi_cleanup(s->multi);
	if (s->initialized)
		curl_global_cleanup();
	g_ptr_array_unref(s->rows);
	g_free(s->query);
	g_free(s);
}

static size_t
receive(char *ptr, size_t size, size_t nmemb, void *data)
{
	Search *s = data;
	size_t n;

	/* Bound both the response and the allocation, even for chunked replies. */
	if (size && nmemb > (65536 - s->length) / size)
		return 0;
	n = size * nmemb;
	s->body = g_renew(char, s->body, s->length + n + 1);
	memcpy(s->body + s->length, ptr, n);
	s->length += n;
	s->body[s->length] = '\0';
	return n;
}

/* Keep Google's ordering; reject malformed entries, duplicates and the
 * original query (already present as row zero). */
static void
parse(Search *s, const char *body)
{
	struct json_object *root, *items, *item;
	const char *text;
	size_t i;
	unsigned int j;

	if (!body || !(root = json_tokener_parse(body)))
		return;
	if (!json_object_is_type(root, json_type_array) ||
	    !(items = json_object_array_get_idx(root, 1)) ||
	    !json_object_is_type(items, json_type_array))
		goto done;
	for (i = 0; i < json_object_array_length(items) && s->rows->len < 10; i++) {
		item = json_object_array_get_idx(items, i);
		if (!json_object_is_type(item, json_type_string))
			continue;
		text = json_object_get_string(item);
		if (!*text || !text[strspn(text, " ")] || strlen(text) != (size_t)json_object_get_string_len(item) ||
		    !g_utf8_validate(text, -1, NULL) || strpbrk(text, "\r\n\t") ||
		    !strcmp(s->query, text))
			continue;
		for (j = 0; j < s->rows->len; j++)
			if (!strcmp(g_ptr_array_index(s->rows, j), text))
				break;
		if (j == s->rows->len)
			g_ptr_array_add(s->rows, g_strdup(text));
	}
done:
	json_object_put(root);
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

	if (current(s) && curl_multi_perform(s->multi, &running) == CURLM_OK) {
		while ((msg = curl_multi_info_read(s->multi, &left))) {
			if (msg->msg != CURLMSG_DONE)
				continue;
			if (msg->data.result == CURLE_OK &&
			    curl_easy_getinfo(s->easy, CURLINFO_RESPONSE_CODE, &code) == CURLE_OK && code == 200)
				parse(s, s->body);
			break;
		}
		if (running)
			return G_SOURCE_CONTINUE;
	}
	s->source = 0;
	transfer_clear(s);
	if (current(s))
		s->reload(s->data);
	else
		search_update(s, "");
	return G_SOURCE_REMOVE;
}

static gboolean
request(gpointer data)
{
	Search *s = data;
	char *query, *url;

	s->source = 0;
	if (!current(s)) {
		search_update(s, "");
		return G_SOURCE_REMOVE;
	}
	if (!s->initialized) {
		if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK)
			return G_SOURCE_REMOVE;
		s->initialized = TRUE;
	}
	/* Do not fall back to a synchronous DNS resolver on the UI thread. */
	if (!(curl_version_info(CURLVERSION_NOW)->features & CURL_VERSION_ASYNCHDNS))
		return G_SOURCE_REMOVE;
	if (!s->multi)
		s->multi = curl_multi_init();
	if (!s->multi || !(s->easy = curl_easy_init()))
		return G_SOURCE_REMOVE;
	query = g_uri_escape_string(s->query, NULL, FALSE);
	url = g_strconcat("https://suggestqueries.google.com/complete/search?client=firefox&ie=UTF-8&oe=UTF-8&q=", query, NULL);
	g_free(query);
	curl_easy_setopt(s->easy, CURLOPT_URL, url);
	g_free(url);
	curl_easy_setopt(s->easy, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(s->easy, CURLOPT_CONNECTTIMEOUT_MS, 2000L);
	curl_easy_setopt(s->easy, CURLOPT_TIMEOUT_MS, 4000L);
	curl_easy_setopt(s->easy, CURLOPT_WRITEFUNCTION, receive);
	curl_easy_setopt(s->easy, CURLOPT_WRITEDATA, s);
	curl_easy_setopt(s->easy, CURLOPT_USERAGENT, "rofi-webnav/1.0");
	if (curl_multi_add_handle(s->multi, s->easy) != CURLM_OK) {
		transfer_clear(s);
		return G_SOURCE_REMOVE;
	}
	s->source = g_timeout_add(25, perform, s);
	return G_SOURCE_REMOVE;
}

void
search_update(Search *s, const char *input)
{
	if (!input || !input[strspn(input, " \t\r\n")])
		input = "";
	if (!g_strcmp0(s->query, input))
		return;
	cancel(s);
	g_free(s->query);
	s->query = g_strdup(input);
	g_ptr_array_set_size(s->rows, 0);
	if (*input && strlen(input) <= 2048)
		s->source = g_timeout_add(180, request, s);
	s->reload(s->data);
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

	if (!query || !query[strspn(query, " \t\r\n")])
		return NULL;
	encoded = g_uri_escape_string(query, NULL, FALSE);
	url = g_strconcat("https://www.google.com/search?q=", encoded, NULL);
	g_free(encoded);
	return url;
}
