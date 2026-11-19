CC ?= cc
PKG_CONFIG ?= pkg-config
PLUGIN_DIR ?= $(shell $(PKG_CONFIG) --variable=pluginsdir rofi)
PACKAGES = rofi glib-2.0 gio-2.0 gmodule-2.0 cairo json-c sqlite3
CFLAGS ?= -O2

all: vivaldi.so

vivaldi.so: vivaldi.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -fPIC -shared \
		$$($(PKG_CONFIG) --cflags $(PACKAGES)) -o $@ $< \
		$(LDFLAGS) $$($(PKG_CONFIG) --libs $(PACKAGES))

install: vivaldi.so
	test -n "$(PLUGIN_DIR)"
	install -Dm755 vivaldi.so "$(DESTDIR)$(PLUGIN_DIR)/vivaldi.so"

uninstall:
	test -n "$(PLUGIN_DIR)"
	rm -f "$(DESTDIR)$(PLUGIN_DIR)/vivaldi.so"

clean:
	rm -f vivaldi.so

.PHONY: all install uninstall clean
