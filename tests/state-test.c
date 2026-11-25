#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdio.h>
#include <sys/wait.h>
#include "../webnav.c"

int helper_token_match(rofi_int_matcher **tokens, const char *text)
{
	(void)tokens;
	(void)text;
	return 0;
}

int main(int argc, char **argv)
{
	Data d = { 0 };
	unsigned int i, j;
	pid_t children[4];
	char key[32], *value;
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
	return 0;
}
