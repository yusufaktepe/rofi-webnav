# rofi-webnav

A native Rofi 2.x plugin for browsing and searching browser bookmarks, history,
folders, nicknames and live Google search suggestions on Linux. No browser extension or runtime script required.

## Supported browsers

| `ROFI_WEBNAV_BROWSER` | Default profile (relative to `$XDG_CONFIG_HOME`) | Nicknames |
| --- | --- | --- |
| `vivaldi` (default) | `vivaldi/Default` | Yes |
| `chromium` | `chromium/Default` | No |
| `chrome` | `google-chrome/Default` | No |
| `brave` | `BraveSoftware/Brave-Browser/Default` | No |
| `edge` | `microsoft-edge/Default` | No |
| `opera` | `opera` or `opera/Default` | No |
| `firefox` | Detected using `profiles.ini` | Yes (keywords) |

`$XDG_CONFIG_HOME` defaults to `~/.config`. All browsers support Bookmarks,
History, Folders and Google Search. Nicknames is available for Vivaldi and Firefox; other
browsers skip Nicknames when cycling views. The plugin reads one browser/profile per
launch, not an aggregate of multiple browsers. Use `ROFI_WEBNAV_PROFILE` for
non-default profiles or nonstandard installations.

## Installation (Arch Linux)

```sh
sudo pacman -S --needed base-devel rofi glib2 cairo json-c sqlite curl
make
sudo make install
```

GLib 2.72 or newer and Rofi 2.x development headers are required. The Makefile
uses the installed Rofi `pkg-config` metadata to locate its plugin directory.
Rebuild after a Rofi plugin ABI change (`make clean && make`). To test without
installing, pass `-plugin-path "$PWD"` from the source directory.

## Usage

```sh
ROFI_WEBNAV_BROWSER=firefox rofi -modes webnav -show webnav -no-sort -eh 2 \
    -kb-mode-previous Control+ISO_Left_Tab \
    -kb-mode-next Control+Tab \
    -kb-custom-1 Alt+h \
    -kb-custom-2 Alt+f \
    -kb-custom-3 Alt+n \
    -kb-custom-5 Alt+s \
    -kb-custom-6 Shift+Left \
    -kb-custom-7 Shift+Right \
    -kb-custom-8 Alt+b \
    -kb-move-word-back Control+Left \
    -kb-move-word-forward Control+Right \
    -kb-screenshot Alt+Shift+s \
    -kb-cancel MouseSecondary \
    -kb-custom-4 Escape,Control+g,Control+bracketleft
```

Replace `firefox` with a supported browser. If unset, Vivaldi is selected.
`-no-sort` keeps exact nickname matches first and preserves browser ordering.
`-eh 2` reserves space for the title and URL. For more padding, append
`-theme-str 'element { padding: 6px 10px; } listview { spacing: 3px; }'`.

| Key | Action |
| --- | --- |
| `Shift+Left` | Previous Webnav view (wraps around). |
| `Shift+Right` | Next Webnav view (wraps around). |
| `Alt+b` | Toggle Bookmarks / Folders; open Bookmarks from other views. |
| `Alt+h` | Toggle History / Bookmarks. |
| `Alt+f` | Toggle Folders / Bookmarks; open Folders from other views. |
| `Alt+n` | Toggle Nicknames / Bookmarks (Vivaldi and Firefox only). |
| `Alt+s` | Toggle Google Search / Bookmarks. |
| `Enter` | Open the selected URL, enter a folder, or search the selected Google suggestion. |
| `Control+Enter` | In Search, search the typed query directly (Rofi's custom-input action). |
| `Escape` | Save the selected row when enabled and close Rofi. |

View order: Bookmarks → Folders → Nicknames → History → Search → Bookmarks.
Nicknames is skipped on unsupported browsers. The current filter is retained
when switching directly between Bookmarks and History; other transitions clear
it. Selected rows are saved and restored as before. The two-line header shows
the current view (or current bookmark folder path in Folders) and count on
the first line, and a compact tab-style
navigation strip on the second line.
Underlined initial letters indicate Alt shortcuts. The active view is
bold, inactive views are dimmed, and the arrows indicate Shift+Left/Right
navigation. Pressing the active view's shortcut uses the toggle behavior in
the table above. Hints inherit the theme colors. The header uses normal line
height to avoid clipping. To add space below the header, optionally append
`-theme-str 'message { margin: 0px 0px 4px 0px; }'`.

Rofi normally uses Shift+Left/Right to switch its own modes. The launch command
removes these keys from the mode bindings, retaining Control+Tab and
Control+Shift+Tab for Rofi mode switching. Alt+b, Alt+f and Alt+s also require moving the default word-back, word-forward and screenshot bindings as shown above. The custom Escape binding captures
the actual highlighted row when closing (see compatibility below).

Alternatively, add these to an existing Rofi `configuration` block:

```rasi
configuration {
    sort: false;
    element-height: 2;
    kb-mode-previous: "Control+ISO_Left_Tab";
    kb-mode-next: "Control+Tab";
    kb-custom-1: "Alt+h";
    kb-custom-2: "Alt+f";
    kb-custom-3: "Alt+n";
    kb-custom-5: "Alt+s";
    kb-custom-6: "Shift+Left";
    kb-custom-7: "Shift+Right";
    kb-custom-8: "Alt+b";
    kb-move-word-back: "Control+Left";
    kb-move-word-forward: "Control+Right";
    kb-screenshot: "Alt+Shift+s";
    kb-cancel: "MouseSecondary";
    kb-custom-4: "Escape,Control+g,Control+bracketleft";
}
```

These are global Rofi settings; prefer command-line options if other modes
use these keys. With the configuration above, the launch command is simply:

```sh
ROFI_WEBNAV_BROWSER=brave rofi -modes webnav -show webnav
```

Example i3 binding with an explicit browser and all options:

```i3
bindsym $mod+b exec --no-startup-id env ROFI_WEBNAV_BROWSER=firefox rofi -modes webnav -show webnav -no-sort -eh 2 -kb-mode-previous Control+ISO_Left_Tab -kb-mode-next Control+Tab -kb-custom-1 Alt+h -kb-custom-2 Alt+f -kb-custom-3 Alt+n -kb-custom-5 Alt+s -kb-custom-6 Shift+Left -kb-custom-7 Shift+Right -kb-custom-8 Alt+b -kb-move-word-back Control+Left -kb-move-word-forward Control+Right -kb-screenshot Alt+Shift+s -kb-cancel MouseSecondary -kb-custom-4 Escape,Control+g,Control+bracketleft
```

## Configuration

| Environment variable | Default / supported values |
| --- | --- |
| `ROFI_WEBNAV_BROWSER` | `vivaldi`, `chromium`, `chrome`, `brave`, `edge`, `opera`, `firefox` |
| `ROFI_WEBNAV_PROFILE` | Automatically chosen profile directory; override with its full path |
| `ROFI_WEBNAV_EXEC` | Browser executable selected from known names in `PATH`; override with a single executable name or absolute path |
| `ROFI_WEBNAV_MODE` | `bookmarks` (default), `history`, `folders`, `nicknames`, `search` |
| `ROFI_WEBNAV_REMEMBER_ROW` | Enabled by default; `0` or `false` disables selection persistence |
| `ROFI_WEBNAV_HISTORY_LIMIT` | `0` (unlimited); positive integer limits the newest history rows |
| `ROFI_WEBNAV_SUGGESTION_LIMIT` | `10` (default); `0` disables autocomplete, `1`–`100` caps displayed suggestions |
| `ROFI_WEBNAV_SUGGESTION_LANGUAGE` | Unset (Google's default); language preference, e.g. `en`, `tr`, `en-US` |

Browser aliases `google-chrome`, `brave-browser` and `microsoft-edge` are also
accepted. Unknown browsers display an error rather than silently opening a
different browser. `nicknames` startup mode falls back to Bookmarks on browsers
without native nicknames. Other invalid/unset mode values select Bookmarks.

Examples below assume the Rofi configuration above is in place:

```sh
ROFI_WEBNAV_BROWSER=chromium ROFI_WEBNAV_MODE=history rofi -modes webnav -show webnav
ROFI_WEBNAV_BROWSER=firefox ROFI_WEBNAV_MODE=nicknames rofi -modes webnav -show webnav
ROFI_WEBNAV_MODE=search rofi -modes webnav -show webnav -no-sort -no-auto-select
ROFI_WEBNAV_BROWSER=chrome ROFI_WEBNAV_PROFILE="$HOME/.config/google-chrome/Profile 1" \
    rofi -modes webnav -show webnav
ROFI_WEBNAV_REMEMBER_ROW=0 ROFI_WEBNAV_MODE=folders rofi -modes webnav -show webnav
ROFI_WEBNAV_HISTORY_LIMIT=10000 ROFI_WEBNAV_MODE=history rofi -modes webnav -show webnav
```

For other Chromium-compatible browsers or forks, use `chromium` with both an
explicit profile path and executable (provided they use the standard Chromium
profile structure). Browser executable arguments are not accepted in the
`ROFI_WEBNAV_EXEC` string; use a wrapper executable if custom arguments are needed.
For nonstandard Chromium installations, including Flatpak/Snap and custom
`--user-data-dir` locations, use the full profile path and the appropriate
executable/wrapper. Automatic discovery is designed for native Linux installs.

Firefox profile discovery checks `$XDG_CONFIG_HOME/mozilla/firefox/profiles.ini`
(first) and `~/.mozilla/firefox/profiles.ini` (fallback). It prefers a unique
usable installation default, then a unique legacy default, then a sole usable
profile containing `places.sqlite`. If discovery fails or multiple profiles
remain ambiguous, set `ROFI_WEBNAV_PROFILE` to the Root Directory shown on
`about:profiles`. When a browser has multiple installations or profiles, an
explicit path is recommended to ensure the intended profile is selected.
Chromium profiles default to `Default` (except Opera); the plugin does not try
to infer the currently active browser profile.

## Views

- **Bookmarks:** Flat searchable list, with nested bookmark contents included.
- **History:** One entry per visited URL, newest first. Hidden/unvisited entries
  are excluded. The selected row is never persisted.
- **Folders:** Separate browser with folders first and `..` for parent navigation.
  The last visited folder is restored across sessions.
- **Nicknames:** Only bookmarks with native nicknames/keywords. Exact matches
  (Unicode case-insensitive) rank first in all bookmark-based views, with other
  matches remaining visible. An exact nickname also selects its first ranked
  entry after filtering, overriding the saved row. Manual navigation remains
  available afterward. Original nickname capitalization appears beside
  the title. Firefox's ordinary URL keywords are supported; POST-data and `%s`
  template keywords are not treated as navigable nicknames. If several ordinary
  keywords point to the same Firefox URL, the alphabetically first is shown.
- **Search:** Google autocomplete suggestions for any supported browser. The first
  row is the typed query, followed by up to ten unique suggestions by default, in Google's
  order. Use Up/Down or Tab to navigate, Control+Space to complete a suggestion
  into the input, Enter to search the selected row, or Control+Enter to search
  the exact typed text. Search selections are not persisted.

Titles are bold, with smaller dimmed URLs below. The plugin uses escaped Pango
markup and Rofi's built-in matching. Browsers without native nicknames skip
nickname ranking entirely and do not allocate a ranking array. Vivaldi and
Firefox keep a small index of nicknamed entries in the active view, and
allocate ranking storage only upon an exact nickname match, reusing it thereafter. Flat bookmark views scan the bookmark array once; folder views
visit only direct children using subtree boundaries. All data is loaded on
first use and cached until Rofi exits. The saved folder location is restored
only when Folders is first opened. Rofi 2.1.x skips preprocessing for an empty
query; display, completion and result callbacks check the live input to restore
original ordering after clearing a nickname query, without polling. This reset
requires the runtime view helpers described below.

Chromium-family bookmarks come from `roots.bookmark_bar.children` in `Bookmarks`
and, where present, `AccountBookmarks`. The main Bookmarks folder is the root;
Other bookmarks, Mobile bookmarks and Trash are excluded. If one bookmark file
cannot be read, the readable file remains available with a warning; nonempty
partial results are cached for the session. Restart Rofi after repairing the file.
Account entries use separate stable identifiers to avoid collisions with local entries. Firefox
bookmarks come from `moz_bookmarks` and `moz_places` in `places.sqlite`;
`moz_keywords` provides URL keywords. The folder view starts at a virtual
Bookmarks root containing the Bookmarks Toolbar and Bookmarks Menu. Firefox's
Other/Mobile bookmarks, tags, separators and `place:` smart queries are excluded.

SQLite history uses the Chromium `urls` table or Firefox's `moz_places` table.
`ROFI_WEBNAV_HISTORY_LIMIT` limits the number of newest eligible database rows
returned (before URL validation) in both backends. The limit is applied in SQL,
including snapshot reads; it does not restrict bookmarks or modify browser data.
Unset, empty, zero or invalid values leave history unlimited.
Databases are opened read-only with a short busy timeout. If a lock or certain
read-only/shared-memory errors prevent reading, the plugin copies the database
and any rollback journal/WAL into a private temporary directory, checks that the
source file metadata did not change during copying, and reads/recovers only the
copy. Only transient lock errors or changes to source files trigger another
snapshot attempt (at most three); permanent errors stop immediately.
Temporary files are removed afterwards. This is a best-effort snapshot,
not a transactional backup; concurrent writes or unflushed visits may still
prevent obtaining current data. Restart Rofi to reload.

Browser executable discovery is deferred until a URL is opened. URLs are
launched directly using an argument vector, not through a shell. Only HTTP,
HTTPS, FTP and file URLs are launched. Other schemes (including `javascript:`,
`data:` and custom protocol handlers) and URLs containing raw control characters
are rejected at launch, with an error shown in Rofi. Other scheme entries can
still be viewed and completed/copied. This is a launch policy, not a guarantee
that the content of an allowed URL is safe.
Firefox receives `--profile <path> --new-tab <url>`; standard Chromium profiles
receive `--user-data-dir=<parent>` and `--profile-directory=<name>`. Opera's
legacy direct-profile layout uses `--user-data-dir=<profile>`.

## Google Search

Open directly with `ROFI_WEBNAV_MODE=search`, or cycle to Search using
Shift+Left/Right or Alt+s as above. The recommended Rofi options are `-no-sort -no-auto-select`,
which preserve Google's ordering and avoid accepting a row automatically.

For example, to prefer English suggestions and display at most five:

```sh
ROFI_WEBNAV_SUGGESTION_LIMIT=5 ROFI_WEBNAV_SUGGESTION_LANGUAGE=en \
    ROFI_WEBNAV_MODE=search rofi -modes webnav -show webnav -no-sort -no-auto-select
```

The limit excludes the typed query row. Google may return fewer suggestions
than requested; the limit is applied locally. Unset, empty or invalid limits
fall back to 10 (valid range: 0–100). A limit of `0` disables autocomplete
requests entirely without disabling Search. The optional language is passed
as Google's `hl` parameter, not a strict language filter; unset or empty
leaves Google's default behavior unchanged. It affects suggestions only, not
the final search URL. Both settings are fixed for the session.

The `search.c` module uses libcurl's multi interface and GLib's main loop,
with a 180 ms debounce, a 25 ms transfer tick only while a request is active,
a 2-second connection timeout and a 4-second total timeout. A new query,
clearing input or leaving Search cancels pending requests. A session-only FIFO
cache retains up to 16 successful queries, including empty suggestion lists,
across view switches. Failed requests are not cached. Nothing is written to
disk, and no external command is used. Nonblocking DNS support and
Rofi's runtime view-reload/input helpers are required for live suggestions;
without them, no autocomplete requests are scheduled and the typed query
can still be submitted. Returning to a cached query refreshes the suggestions
even when the row count is unchanged.

Only Search sends partial typed queries over HTTPS to Google's unofficial
`https://suggestqueries.google.com/complete/search` endpoint (no API key
or browser cookies). It may rate-limit, change, or become unavailable.
Network, timeout and invalid-response errors are shown in the message. An
empty successful result is not an error; the typed query remains usable in
either case.
Selecting a row opens `https://www.google.com/search?q=...` in the configured
browser/profile. Search does not load bookmark/history databases or write
selection state. Normal browser profile detection still applies.

## State

One INI-style file per browser/profile is stored in
`${XDG_STATE_HOME:-$HOME/.local/state}/rofi-webnav/`, named by a SHA-256 hash of
the browser name and absolute profile path. The file contains the last visited
folder and independent selected rows for Bookmarks, Nicknames and each folder:

```ini
[folder]
current=guid:folder-guid

[selection]
bookmarks=guid:bookmark-guid
nicknames=guid:another-guid
root=guid:folder-guid
guid:folder-guid=guid:child-guid
```

Stable bookmark GUIDs are used when available (Chromium IDs are a fallback).
Missing/deleted entries fall back to the first row. Returning via `..` selects
the folder just left. State writes are atomic, use mode 0600 for new files, and
are skipped if the value is unchanged. Folder navigation saves the current
folder and associated selection in one atomic write. Unreadable or malformed
state files are left untouched and a warning is reported; only a missing file
is treated as new state. A short advisory exclusive
lock on the state directory serializes read-modify-write transactions across
plugin instances on Linux, without additional lock files. History never reads
or writes selection state. Disabling row persistence resets views to their first visible result and
leaves previous row keys intact; folder location is still remembered. Re-enable
the option to restore the previously stored rows. A nonempty search takes
precedence over a saved row. Delete the relevant state file to reset it.

## Upgrading from rofi-vivaldi

The plugin is now `webnav.so` and its mode is `webnav`. Use the new
`ROFI_WEBNAV_*` variables; `ROFI_WEBNAV_BROWSER` selects the browser type and
`ROFI_WEBNAV_EXEC` replaces the old executable override. The old plugin can be
uninstalled separately if desired. The new state namespace is intentionally
separate: existing `rofi-vivaldi` state is not migrated or deleted automatically.

## Source layout

The plugin is built from six C modules and a small shared header:

| File | Responsibility |
| --- | --- |
| `webnav.c` | Rofi mode callbacks, views, nickname ranking and navigation |
| `webnav.h` | Shared types and internal module interfaces |
| `browser.c` | Configuration, browser/profile detection and URL launching |
| `bookmarks.c` | Entry creation and Chromium/Firefox bookmark parsing |
| `database.c` | History queries and locked SQLite database snapshots |
| `state.c` | Atomic, locked updates and restoration of persistent selections |
| `search.c` | Debounced HTTPS autocomplete, suggestion parsing and search URL encoding |

Each module compiles into an object file and all objects link into one
`webnav.so`. Incremental builds recompile changed modules; changes to
`webnav.h` rebuild all modules. View order, startup names, shortcut IDs and toggle targets share one table.

## Rofi compatibility and testing

Row restoration resolves Rofi 2.1.x internal view helpers at runtime and uses
a main-loop idle callback after a reload. This avoids reliance on the private
view structure. When the helpers are not exported, the plugin logs a warning
and normal navigation works, but restoring/resetting rows and automatically
resetting nickname order on empty input and automatically selecting exact
nickname matches are unavailable. Accepting an exact nickname with Enter
also checks the typed query, so rapid acceptance before a selection callback
does not launch the previously highlighted bookmark.

Normal Rofi cancellation does not reliably return the highlighted row. The
custom Escape mapping shown above captures it before exiting. Without it,
Escape still exits but the latest highlighted row is not saved. Native
right-click cancel, focus-loss cancellation and forced termination do not capture
it either. If row persistence is disabled, the Escape remapping is optional.

## Testing

```sh
make test         # Python 3; standalone regression suite, no display or browser
make test-asan    # AddressSanitizer + UBSan; rebuild test objects
make test-native  # Real Rofi on a fresh Xvfb display
```

The standalone tests compile with warnings as errors and UBSan by default
(override `TEST_CFLAGS`). They cover browser parsing, SQLite lock fallback,
view switching, selection persistence, malformed-state protection, nickname
ranking, URL launching, and Search caching, cancellation and HTTP failures
using a loopback fixture. No live Google requests are needed. `make test-asan`
rebuilds only the standalone test binaries with AddressSanitizer and UBSan,
then removes them on success. The production plugin exports only its Rofi mode
symbol; sanitizer flags are not applied to the production build.

The native test requires `xorg-server-xvfb`, `xorg-xauth`, `xdotool`, and a font
(e.g. `ttf-dejavu` on Arch). It uses the compiled plugin without installing it,
synthetic browser profiles and a mock launcher. It checks real keyboard
navigation, saved rows, exact nickname selection, folder and history views,
unsupported Nicknames skipping, offline typed Google searches and stale Search
selection after a cached query change. A temporary test plugin uses a local
HTTP fixture for deterministic suggestions; the normal plugin is not changed.
All test suites run in the Arch Linux GitHub Actions workflow. Native tests use X11;
they do not validate Wayland rendering or live Google autocomplete.
