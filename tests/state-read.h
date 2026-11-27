#ifndef TEST_STATE_READ_H
#define TEST_STATE_READ_H

#include "../webnav.h"

static inline char *
state_get(Data *d, const char *group, const char *key)
{
	GKeyFile *file = g_key_file_new();
	char *value = NULL;

	if (g_key_file_load_from_file(file, d->statefile, G_KEY_FILE_NONE, NULL))
		value = g_key_file_get_string(file, group, key, NULL);
	g_key_file_unref(file);
	return value;
}

#endif
