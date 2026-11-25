CC ?= cc
PKG_CONFIG ?= pkg-config
PLUGIN_DIR ?= $(shell $(PKG_CONFIG) --variable=pluginsdir rofi)
PACKAGES = rofi glib-2.0 gio-2.0 gmodule-2.0 cairo json-c sqlite3
CFLAGS ?= -O2

all: webnav.so

webnav.so: webnav.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -fPIC -shared \
		$$($(PKG_CONFIG) --cflags $(PACKAGES)) -o $@ $< \
		$(LDFLAGS) $$($(PKG_CONFIG) --libs $(PACKAGES))

install: webnav.so
	test -n "$(PLUGIN_DIR)"
	install -Dm755 webnav.so "$(DESTDIR)$(PLUGIN_DIR)/webnav.so"

uninstall:
	test -n "$(PLUGIN_DIR)"
	rm -f "$(DESTDIR)$(PLUGIN_DIR)/webnav.so"

clean:
	rm -f webnav.so $(TEST_BINS)

.PHONY: all install uninstall clean

TEST_PACKAGES = glib-2.0 gio-2.0 gmodule-2.0 json-c sqlite3
TEST_BINS = tests/test tests/opt-test tests/launchtest tests/state-test
TEST_CFLAGS ?= -O2 -g -Werror -fsanitize=undefined

$(TEST_BINS): %: %.c webnav.c tests/include/rofi/mode.h tests/include/rofi/mode-private.h tests/include/rofi/helper.h
	$(CC) $(CPPFLAGS) $(TEST_CFLAGS) -std=c11 -Wall -Wextra -rdynamic \
		-Itests/include $$($(PKG_CONFIG) --cflags $(TEST_PACKAGES)) \
		-o $@ $< $(LDFLAGS) $(if $(filter tests/opt-test,$@),-Wl$(comma)--wrap=g_file_set_contents_full) \
		$$($(PKG_CONFIG) --libs $(TEST_PACKAGES))

comma := ,

test: $(TEST_BINS)
	python3 tests/run.py

.PHONY: test
