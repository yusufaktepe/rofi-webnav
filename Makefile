CC ?= cc
PKG_CONFIG ?= pkg-config
PLUGIN_DIR ?= $(shell $(PKG_CONFIG) --variable=pluginsdir rofi)
PACKAGES = rofi glib-2.0 gio-2.0 gmodule-2.0 cairo json-c sqlite3 libcurl
CFLAGS ?= -O2
SRC = webnav.c browser.c bookmarks.c database.c state.c search.c
OBJ = $(SRC:.c=.o)

all: webnav.so

webnav.so: $(OBJ)
	$(CC) $(CFLAGS) -shared -o $@ $(OBJ) $(LDFLAGS) $$($(PKG_CONFIG) --libs $(PACKAGES))

$(OBJ): %.o: %.c webnav.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -fPIC -fvisibility=hidden \
		$$($(PKG_CONFIG) --cflags $(PACKAGES)) -c -o $@ $<

install: webnav.so
	test -n "$(PLUGIN_DIR)"
	install -Dm755 webnav.so "$(DESTDIR)$(PLUGIN_DIR)/webnav.so"

uninstall:
	test -n "$(PLUGIN_DIR)"
	rm -f "$(DESTDIR)$(PLUGIN_DIR)/webnav.so"

clean:
	rm -f webnav.so $(OBJ) $(TEST_BINS) $(TEST_OBJ)

TEST_PACKAGES = glib-2.0 gio-2.0 gmodule-2.0 json-c sqlite3 libcurl
TEST_BINS = tests/test tests/opt-test tests/launchtest tests/state-test tests/search-test
# Test objects use their own flags, independent of the plugin build.
TEST_OBJ = $(addsuffix .test.o,$(basename $(filter-out webnav.c,$(SRC))))
TEST_CFLAGS ?= -O2 -g -Werror -fsanitize=undefined
TEST_HEADERS = tests/common.h tests/state-read.h webnav.h tests/include/rofi/mode.h tests/include/rofi/mode-private.h tests/include/rofi/helper.h

$(TEST_OBJ): %.test.o: %.c webnav.h
	$(CC) $(CPPFLAGS) $(TEST_CFLAGS) -std=c11 -Wall -Wextra \
		$$($(PKG_CONFIG) --cflags $(TEST_PACKAGES)) -c -o $@ $<

$(filter-out tests/state-test tests/search-test,$(TEST_BINS)): %: %.c webnav.c $(TEST_HEADERS) $(TEST_OBJ)
	$(CC) $(CPPFLAGS) $(TEST_CFLAGS) -std=c11 -Wall -Wextra -rdynamic \
		-Itests/include $$($(PKG_CONFIG) --cflags $(TEST_PACKAGES)) \
		-o $@ $< $(TEST_OBJ) $(LDFLAGS) $(if $(filter tests/opt-test,$@),-Wl$(comma)--wrap=g_file_set_contents_full) \
		$$($(PKG_CONFIG) --libs $(TEST_PACKAGES))

tests/search-test: tests/search-test.c search.c webnav.c $(TEST_HEADERS) $(filter-out search.test.o,$(TEST_OBJ))
	$(CC) $(CPPFLAGS) $(TEST_CFLAGS) -std=c11 -Wall -Wextra -rdynamic \
		-Itests/include $$($(PKG_CONFIG) --cflags $(TEST_PACKAGES)) \
		-o $@ $< $(filter-out search.test.o,$(TEST_OBJ)) $(LDFLAGS) \
		$$($(PKG_CONFIG) --libs $(TEST_PACKAGES))

tests/state-test: tests/state-test.c tests/state-read.h webnav.h state.test.o
	$(CC) $(CPPFLAGS) $(TEST_CFLAGS) -std=c11 -Wall -Wextra \
		$$($(PKG_CONFIG) --cflags $(TEST_PACKAGES)) -o $@ $< state.test.o \
		$(LDFLAGS) $$($(PKG_CONFIG) --libs $(TEST_PACKAGES))

comma := ,

test: $(TEST_BINS)
	python3 tests/run.py

# Rebuild test objects with the alternate instrumentation (not the plugin).
test-asan:
	$(MAKE) clean-tests
	$(MAKE) test TEST_CFLAGS='-O1 -g -Werror -fsanitize=address,undefined -fno-omit-frame-pointer -fno-pie -no-pie'
	$(MAKE) clean-tests

clean-tests:
	rm -f $(TEST_BINS) $(TEST_OBJ)

# A separate plugin for deterministic native suggestion tests. Production
# webnav.so is never modified by this fixture build.
native-fixture: $(filter-out search.o,$(OBJ))
	test -n "$(NATIVE_PLUGIN)" && test -n "$(NATIVE_ENDPOINT)"
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -fPIC -fvisibility=hidden \
		-DWEBNAV_SUGGEST_ENDPOINT='"$(NATIVE_ENDPOINT)"' \
		$$($(PKG_CONFIG) --cflags $(PACKAGES)) -c -o "$(NATIVE_PLUGIN).o" search.c
	$(CC) $(CFLAGS) -shared -o "$(NATIVE_PLUGIN)" $(filter-out search.o,$(OBJ)) "$(NATIVE_PLUGIN).o" \
		$(LDFLAGS) $$($(PKG_CONFIG) --libs $(PACKAGES))

test-native: webnav.so
	xvfb-run -a -s "-screen 0 1280x800x24" python3 tests/native.py

.PHONY: all install uninstall clean clean-tests test test-asan test-native native-fixture
