# rofi-webnav

Rofi 2.x plugin for browser bookmarks, history and Google search on Linux.
Written in C; no browser extension or helper script is needed.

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

`$XDG_CONFIG_HOME` defaults to `~/.config`. Select one browser and profile per
invocation. Nicknames (Firefox keywords) are supported by Vivaldi and Firefox.

## Installation

On Arch Linux:

```sh
sudo pacman -S --needed base-devel rofi glib2 cairo json-c sqlite curl
make
sudo make install
```

Requires Rofi 2.x headers and GLib >= 2.72. The installation directory is
obtained from `pkg-config --variable=pluginsdir rofi`. To run without installing,
add `-plugin-path "$PWD"`. Rebuild after a Rofi ABI change.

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

`-no-sort` preserves the plugin's ordering; `-eh 2` leaves room for titles and URLs.
Use `-no-auto-select` for Search if automatic acceptance is enabled in your theme.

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

Views cycle in the order shown in the header: Bookmarks, Folders, Nicknames,
History, Search. Nicknames is skipped on unsupported browsers. Underlined
initials indicate Alt shortcuts; the active view is bold. Only switching directly
between Bookmarks and History retains the filter.

The custom bindings replace Rofi's default mode, word-motion and screenshot
bindings. The Escape remapping saves the highlighted row before closing.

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

For example (with the bindings above):

```sh
ROFI_WEBNAV_MODE=history rofi -modes webnav -show webnav
ROFI_WEBNAV_BROWSER=firefox ROFI_WEBNAV_MODE=nicknames rofi -modes webnav -show webnav
ROFI_WEBNAV_BROWSER=chrome ROFI_WEBNAV_PROFILE="$HOME/.config/google-chrome/Profile 1" \
    rofi -modes webnav -show webnav
```

For Chromium forks or nonstandard installations, set `ROFI_WEBNAV_PROFILE`
to the absolute profile path and `ROFI_WEBNAV_EXEC` to the executable. Use a
wrapper for additional browser arguments. Automatic discovery assumes native
Linux installations. The active browser profile is not inferred.

Firefox checks `$XDG_CONFIG_HOME/mozilla/firefox/profiles.ini`, then
`~/.mozilla/firefox/profiles.ini`. It prefers a unique usable installation
default, then a unique legacy default, then a sole profile with `places.sqlite`.
If ambiguous, use the Root Directory from `about:profiles`.

## Views

- **Bookmarks:** Flat list, including nested bookmarks.
- **Folders:** Folders first; `..` returns to the parent and selects the folder
  just left. The last folder is remembered across sessions.
- **Nicknames:** Bookmarks with nicknames or ordinary Firefox URL keywords.
  Exact case-insensitive matches rank first and are selected automatically in
  bookmark views. POST and `%s` template keywords are excluded; if several
  ordinary keywords share a URL, the alphabetically first is used.
- **History:** Visited URLs, newest first; hidden and unvisited entries are
  excluded. The SQL limit applies before URL validation. Selection is not saved.
- **Search:** The typed query followed by Google's suggestions. Enter searches
  the selected row; Ctrl+Enter searches the typed query. Ctrl+Space completes
  a suggestion. Selection is not saved.

Chromium bookmarks are read from the bookmarks bar in `Bookmarks` and
`AccountBookmarks` (if present). Firefox uses the toolbar and menu roots in
`places.sqlite`. Other/Mobile bookmarks, trash, Firefox tags, separators and
smart queries are excluded. If one Chromium bookmark file cannot be read,
entries from the other remain available with a warning.

Browser data is loaded on demand and cached for the session. SQLite databases
are opened read-only. If locking or read-only/WAL errors prevent access, the
plugin attempts to read a private copy of the database and its journal/WAL.
Only transient errors trigger retries (up to three attempts). This is a
best-effort snapshot, not a transactional backup. Restart Rofi to reload data.

URLs are passed directly to the configured browser, without a shell. Only
HTTP, HTTPS, FTP and file URLs without raw control characters can be opened.
Other schemes can still be viewed or copied. This does not guarantee that
an allowed URL is safe.

## Google Search

```sh
ROFI_WEBNAV_MODE=search ROFI_WEBNAV_SUGGESTION_LIMIT=5 \
    ROFI_WEBNAV_SUGGESTION_LANGUAGE=en \
    rofi -modes webnav -show webnav -no-sort -no-auto-select
```

The suggestion limit excludes the typed query; invalid values use the default
of 10. Set it to 0 to disable autocomplete. The language is a preference
(Google's `hl` parameter), not a filter, and does not change the search URL.

Autocomplete sends partial queries to Google's unofficial HTTPS suggestion
endpoint (`suggestqueries.google.com/complete/search`) only in Search view.
No API key or browser cookies are used. Requests are asynchronous, debounced
by 180 ms, and cancelled when the query changes, is cleared or Search is left.
Successful responses are cached in memory (16 queries); failures are not cached.
No suggestions are stored on disk. If autocomplete fails or is unavailable,
the typed query can still be submitted to Google in the configured browser.

## State

State is stored under `${XDG_STATE_HOME:-$HOME/.local/state}/rofi-webnav/`,
in one INI file per browser/profile, named by a SHA-256 hash of the browser
name and absolute profile path. Bookmarks, Nicknames and each folder have
independent selected rows. The last folder is saved separately.

Writes are atomic and serialized by a directory lock. Unreadable or malformed
files are left untouched. Missing bookmarks fall back to the first row.
`ROFI_WEBNAV_REMEMBER_ROW=0` disables saving/restoring rows without deleting
old selections or forgetting the last folder. Delete the relevant file to
reset state. State from the old `rofi-vivaldi` plugin is not migrated. Use `webnav.so`,
mode `webnav` and the `ROFI_WEBNAV_*` variables in place of the old names.

## Rofi compatibility

Live suggestions and selection restoration use internal Rofi 2.1.x view
functions resolved at runtime. Without the relevant functions, the plugin
still loads but autocomplete, row restoration and automatic nickname selection
or ranking reset may be unavailable. Live autocomplete also requires libcurl
with asynchronous DNS support.

Normal Rofi cancellation does not reliably report the highlighted row. Use the
custom Escape binding above to save it. Right-click cancellation, focus loss
and forced termination do not save the latest selection. The remapping is
optional when row persistence is disabled.

To add space below the header, use
`-theme-str 'message { margin: 0px 0px 4px 0px; }'`.

## Testing

```sh
make test
make test-asan
make test-native
```

The standalone tests require Python 3 and use UBSan by default (`TEST_CFLAGS`
can override the flags). `test-asan` rebuilds the tests with ASan and UBSan.
The native suite requires Xvfb, xauth, xdotool and a font (`xorg-server-xvfb`,
`xorg-xauth`, `xdotool`, `ttf-dejavu` on Arch). Both suites use temporary browser
profiles and local HTTP fixtures; no live Google requests are required.
GitHub Actions runs the suites on Arch Linux. Native tests cover X11, not
Wayland.
