#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "webnav.h"

static const Browser browsers[] = {
	{ "vivaldi", "vivaldi/Default", "vivaldi", "vivaldi-stable", VIVALDI },
	{ "chromium", "chromium/Default", "chromium", "chromium-browser", CHROMIUM },
	{ "chrome", "google-chrome/Default", "google-chrome-stable", "google-chrome", CHROMIUM },
	{ "brave", "BraveSoftware/Brave-Browser/Default", "brave-browser", "brave", CHROMIUM },
	{ "edge", "microsoft-edge/Default", "microsoft-edge-stable", "microsoft-edge", CHROMIUM },
	{ "opera", "opera", "opera", "opera-stable", CHROMIUM },
	{ "firefox", NULL, "firefox", NULL, FIREFOX },
};

/* Display order, startup option, shortcut and toggle destination. */
const ViewInfo views[NVIEWS] = {
	{ BOOKMARKS, FOLDERS,   "Bookmarks", "bookmarks", 7, FALSE },
	{ FOLDERS,   BOOKMARKS, "Folders",   "folders",   1, FALSE },
	{ NICKNAMES, BOOKMARKS, "Nicknames", "nicknames", 2, TRUE },
	{ HISTORY,   BOOKMARKS, "History",   "history",   0, FALSE },
	{ SEARCH,    BOOKMARKS, "Search",    "search",    4, FALSE },
};

gboolean
has_nicknames(const Data *d)
{
	return d->browser->kind != CHROMIUM;
}

gboolean
view_supported(const Data *d, const ViewInfo *v)
{
	return !v->nicknames || has_nicknames(d);
}

static gboolean
profile_has(const char *profile, const char *name)
{
	char *path = g_build_filename(profile, name, NULL);
	gboolean exists = g_file_test(path, G_FILE_TEST_IS_REGULAR);

	g_free(path);
	return exists;
}

static char *
firefox_profile_at(const char *dir)
{
	GKeyFile *file = g_key_file_new();
	char *ini = g_build_filename(dir, "profiles.ini", NULL);
	char **groups;
	char *choice = NULL, *value, *path;
	int pass;
	unsigned int i;
	gboolean ambiguous;

	if (!g_key_file_load_from_file(file, ini, G_KEY_FILE_NONE, NULL))
		goto done;
	groups = g_key_file_get_groups(file, NULL);
	/* Install defaults first, then legacy default, then a sole usable profile. */
	for (pass = 0; pass < 3; pass++) {
		ambiguous = FALSE;
		for (i = 0; groups[i]; i++) {
			if (!pass && g_str_has_prefix(groups[i], "Install")) {
				value = g_key_file_get_string(file, groups[i], "Default", NULL);
			} else if (pass && g_str_has_prefix(groups[i], "Profile") &&
			    (pass == 2 || g_key_file_get_integer(file, groups[i], "Default", NULL) == 1)) {
				value = g_key_file_get_string(file, groups[i], "Path", NULL);
			} else {
				continue;
			}
			if (!value || !*value) {
				g_free(value);
				continue;
			}
			path = g_canonicalize_filename(value, dir);
			g_free(value);
			if (!profile_has(path, "places.sqlite")) {
				g_free(path);
				continue;
			}
			if (!choice)
				choice = path;
			else {
				if (strcmp(choice, path))
					ambiguous = TRUE;
				g_free(path);
			}
		}
		if (choice && !ambiguous)
			break;
		g_clear_pointer(&choice, g_free);
	}
	g_strfreev(groups);
done:
	g_free(ini);
	g_key_file_unref(file);
	return choice;
}

static char *
firefox_profile(void)
{
	char *dir, *profile;

	dir = g_build_filename(g_get_user_config_dir(), "mozilla", "firefox", NULL);
	profile = firefox_profile_at(dir);
	g_free(dir);
	if (!profile) {
		dir = g_build_filename(g_get_home_dir(), ".mozilla", "firefox", NULL);
		profile = firefox_profile_at(dir);
		g_free(dir);
	}
	return profile;
}

void
config_init(Data *d)
{
	const char *profile, *browser, *mode, *remember, *limit;
	char *hash, *key, *alt;
	long long count;
	unsigned int i;

	d->folder = ROOT;
	d->history_limit = -1;
	limit = g_getenv("ROFI_WEBNAV_HISTORY_LIMIT");
	if (limit && *limit && !limit[strspn(limit, "0123456789")]) {
		errno = 0;
		count = strtoll(limit, NULL, 10);
		if (!errno && count > 0)
			d->history_limit = count;
	}
	remember = g_getenv("ROFI_WEBNAV_REMEMBER_ROW");
	d->remember_row = g_strcmp0(remember, "0") && g_strcmp0(remember, "false");
	browser = g_getenv("ROFI_WEBNAV_BROWSER");
	if (!browser || !*browser)
		browser = "vivaldi";
	if (!strcmp(browser, "google-chrome"))
		browser = "chrome";
	else if (!strcmp(browser, "brave-browser"))
		browser = "brave";
	else if (!strcmp(browser, "microsoft-edge"))
		browser = "edge";
	for (i = 0; i < G_N_ELEMENTS(browsers); i++)
		if (!strcmp(browser, browsers[i].name)) {
			d->browser = &browsers[i];
			break;
		}
	if (!d->browser) {
		d->browser = &browsers[0];
		d->profile_error = g_strdup_printf("Unsupported browser: %s", browser);
	}
	profile = g_getenv("ROFI_WEBNAV_PROFILE");
	if (profile && *profile) {
		d->profile = g_canonicalize_filename(profile, NULL);
	} else if (d->browser->kind == FIREFOX) {
		d->profile = firefox_profile();
	} else {
		d->profile = g_build_filename(g_get_user_config_dir(), d->browser->dir, NULL);
		if (!strcmp(d->browser->name, "opera") &&
		    !profile_has(d->profile, "Bookmarks") && !profile_has(d->profile, "History")) {
			alt = g_build_filename(d->profile, "Default", NULL);
			if (profile_has(alt, "Bookmarks") || profile_has(alt, "History")) {
				g_free(d->profile);
				d->profile = alt;
			} else {
				g_free(alt);
			}
		}
	}
	if (!d->profile && !d->profile_error)
		d->profile_error = g_strdup("Cannot determine Firefox profile; set ROFI_WEBNAV_PROFILE");
	if (d->profile) {
		key = g_strdup_printf("%s\n%s", d->browser->name, d->profile);
		hash = g_compute_checksum_for_string(G_CHECKSUM_SHA256, key, -1);
		d->statefile = g_build_filename(g_get_user_state_dir(), "rofi-webnav", hash, NULL);
		g_free(hash);
		g_free(key);
	}
	mode = g_getenv("ROFI_WEBNAV_MODE");
	d->current = BOOKMARKS;
	for (i = 0; i < NVIEWS; i++)
		if (view_supported(d, &views[i]) && !g_strcmp0(mode, views[i].option)) {
			d->current = views[i].id;
			break;
		}
}

static void
browser_exec(Data *d)
{
	const char *exec;

	if (d->exec)
		return;
	exec = g_getenv("ROFI_WEBNAV_EXEC");
	d->exec = exec && *exec ? g_strdup(exec) : g_find_program_in_path(d->browser->exec);
	if (!d->exec && d->browser->alternate)
		d->exec = g_find_program_in_path(d->browser->alternate);
	if (!d->exec)
		d->exec = g_strdup(d->browser->exec);
}

static gboolean
safe_url(const char *url)
{
	const char *scheme = url ? g_uri_peek_scheme(url) : NULL;
	const unsigned char *p;

	if (!scheme || (strcasecmp(scheme, "http") && strcasecmp(scheme, "https") &&
	    strcasecmp(scheme, "ftp") && strcasecmp(scheme, "file")))
		return FALSE;
	for (p = (const unsigned char *)url; *p; p++)
		if (*p < 32 || *p == 127)
			return FALSE;
	return TRUE;
}

gboolean
open_url(Data *d, const char *url)
{
	GError *error = NULL;
	char *parent = NULL, *name = NULL, *userdir = NULL, *profile = NULL;
	char *argv[6] = { NULL };
	gboolean ok;

	if (!safe_url(url)) {
		g_clear_pointer(&d->error, g_free);
		d->error = g_strdup("Unsupported or unsafe URL scheme (use HTTP, HTTPS, FTP or file)");
		return FALSE;
	}
	browser_exec(d);
	argv[0] = d->exec;
	if (d->browser->kind == FIREFOX) {
		argv[1] = "--profile";
		argv[2] = d->profile;
		argv[3] = "--new-tab";
		argv[4] = (char *)url;
	} else {
		name = g_path_get_basename(d->profile);
		if (!strcmp(d->browser->name, "opera") && strcmp(name, "Default") &&
		    !g_str_has_prefix(name, "Profile ")) {
			userdir = g_strdup_printf("--user-data-dir=%s", d->profile);
			argv[1] = userdir;
			argv[2] = (char *)url;
		} else {
			parent = g_path_get_dirname(d->profile);
			userdir = g_strdup_printf("--user-data-dir=%s", parent);
			profile = g_strdup_printf("--profile-directory=%s", name);
			argv[1] = userdir;
			argv[2] = profile;
			argv[3] = (char *)url;
		}
	}
	ok = g_spawn_async(NULL, argv, NULL, G_SPAWN_SEARCH_PATH,
	    NULL, NULL, NULL, &error);
	if (!ok) {
		d->error = g_strdup(error->message);
		g_error_free(error);
	}
	g_free(profile);
	g_free(userdir);
	g_free(name);
	g_free(parent);
	return ok;
}

