# rofi-vivaldi

A native Rofi 2.x mode for Vivaldi bookmarks and browsing history on Linux.

## Install (Arch Linux)

```sh
sudo pacman -S --needed base-devel rofi glib2 cairo json-c sqlite
make
sudo make install
```

The Makefile uses Rofi's installed headers and `pkg-config --variable=pluginsdir rofi`.
Rebuild after a Rofi plugin ABI change (`make clean && make`).

## Usage

```sh
rofi -modes vivaldi -show vivaldi -no-sort -eh 2 -kb-custom-1 'Alt+t' -kb-custom-2 'Alt+f' -kb-custom-3 'Alt+n' -kb-move-word-forward 'Control+Right'
```

Use `-eh 2` to reserve two text lines per row. For additional spacing without changing your main theme, append `-theme-str 'element { padding: 6px 10px; } listview { spacing: 3px; }'`.

To try without installing, add `-plugin-path "$PWD"` while in the source directory.

- `Alt+t`: switch between flat bookmarks and history, preserving the search. From folders or nicknames, switch to history.
- `Alt+f`: open the folder browser from bookmarks, history or nicknames, or return to flat bookmarks from folders. Clears the search.
- `Alt+n`: open the global nickname-only list from any other view, or return to flat bookmarks. Clears the search.
- `Enter`: open a URL, enter a folder, or select `..` to return to its parent.
- `Esc`: close Rofi.

You can also add these options to your existing `configuration` block in `~/.config/rofi/config.rasi`:

```rasi
configuration {
    sort: false;
    element-height: 2;
    kb-custom-1: "Alt+t";
    kb-custom-2: "Alt+f";
    kb-custom-3: "Alt+n";
    kb-move-word-forward: "Control+Right";
}
```

These settings (including row height) are global to Rofi; use the command-line flags instead if other modes use these shortcuts. Rofi normally uses `Alt+f` to move forward a word; `kb-move-word-forward` is set to `Control+Right` to avoid that conflict. Remove any other conflicting binding if Rofi reports one.

Example i3 binding:

```i3
bindsym $mod+b exec --no-startup-id rofi -modes vivaldi -show vivaldi -no-sort -eh 2 -kb-custom-1 Alt+t -kb-custom-2 Alt+f -kb-custom-3 Alt+n -kb-move-word-forward Control+Right
```

The default bookmark view is a flat list of bookmarks under the main Bookmarks root, including those inside nested folders. No folder rows appear in the flat bookmark view. Press `Alt+f` or start with `ROFI_VIVALDI_MODE=folders` to browse folders. The separate folder browser starts inside the main Bookmarks root (`roots.bookmark_bar`), showing its direct children with folders first; enter a folder to show its direct children. The `..` row returns to its parent and stays visible during searches. Navigation clears the search. The current folder is remembered across Rofi launches. The flat bookmark list remains the default; press `Alt+f` or start directly in folders mode to restore the last visited folder. The folder is saved when entering it or returning to its parent. If it was deleted, moved outside the main Bookmarks root, or saved in an excluded root by an older version, the folder browser opens in Bookmarks. Renaming or moving an existing folder preserves its identity. `Alt+t` from history always returns to the flat bookmark list. Other bookmarks, Mobile bookmarks and Trash are excluded from all bookmark views. The main Bookmarks container is not itself a selectable row.

The Nicknames view includes only bookmarks with nonempty nicknames, including bookmarks in nested folders under the main Bookmarks root. It reuses the existing bookmark cache, preserves bookmark order and exact nickname priority, and does not change the remembered folder. The flat list still includes all bookmarks.

Typing a Vivaldi bookmark nickname (for example, `gh`) matches the corresponding bookmark within the current view. An exact nickname match (Unicode case-insensitive) is promoted to the first row, ahead of title, URL and partial nickname matches. Duplicate exact nicknames retain their bookmark order. Press Enter to open the selected URL. Other matches follow Rofi's normal matching options.

Use `-no-sort` to preserve the plugin's ordering: Rofi's optional built-in sorting otherwise overrides it. Rofi 2.1.x skips the input preprocessing callback when the search is empty, so clearing an exact nickname query leaves the last promoted rows at the top until the next nonempty query, folder navigation or mode switch. The original bookmark order is not changed on disk.

## Configuration

The default profile is `$XDG_CONFIG_HOME/vivaldi/Default` (normally `~/.config/vivaldi/Default`). Set `ROFI_VIVALDI_PROFILE` to the absolute profile directory shown by `vivaldi://about` for another profile.

```sh
ROFI_VIVALDI_PROFILE="$HOME/.config/vivaldi/Profile 1" \
    rofi -modes vivaldi -show vivaldi -no-sort -eh 2 -kb-custom-1 Alt+t -kb-custom-2 Alt+f -kb-custom-3 Alt+n -kb-move-word-forward Control+Right
```

Set `ROFI_VIVALDI_MODE` to `bookmarks`, `history`, `nicknames`, or `folders` to select the initial view. Folders mode restores the last visited folder, falling back to the main Bookmarks root if necessary. If unset, empty or unrecognized, the flat bookmark view is used. All keybindings remain available regardless of the initial view.

```sh
ROFI_VIVALDI_MODE=bookmarks rofi -modes vivaldi -show vivaldi -no-sort -eh 2 -kb-custom-1 Alt+t -kb-custom-2 Alt+f -kb-custom-3 Alt+n -kb-move-word-forward Control+Right
ROFI_VIVALDI_MODE=history rofi -modes vivaldi -show vivaldi -no-sort -eh 2 -kb-custom-1 Alt+t -kb-custom-2 Alt+f -kb-custom-3 Alt+n -kb-move-word-forward Control+Right
ROFI_VIVALDI_MODE=nicknames rofi -modes vivaldi -show vivaldi -no-sort -eh 2 -kb-custom-1 Alt+t -kb-custom-2 Alt+f -kb-custom-3 Alt+n -kb-move-word-forward Control+Right
ROFI_VIVALDI_MODE=folders rofi -modes vivaldi -show vivaldi -no-sort -eh 2 -kb-custom-1 Alt+t -kb-custom-2 Alt+f -kb-custom-3 Alt+n -kb-move-word-forward Control+Right
```

Set `ROFI_VIVALDI_BROWSER` to a single executable name or path if your Vivaldi executable is neither `vivaldi` nor `vivaldi-stable`. The selected profile's parent and basename are passed as `--user-data-dir` and `--profile-directory`.

## Implementation

- Native shared object, no scripts or browser extension needed at runtime.
- Reads `Bookmarks` using json-c, traverses only `roots.bookmark_bar.children` and nested folders, and stores their parent indices. A borrowed pointer array holds the currently visible rows.
- Reads `History` with SQLite in read-only mode; the `urls` table contains one entry per URL, sorted by most recent visit. Hidden URLs are excluded.
- No artificial history size limit. Each list uses a contiguous array, allocated on first use and cached until Rofi exits. If a list fails to load, switching away and back retries it. Restart Rofi to read fresh data.
- Opens the original history database read-only with a short busy timeout. If locked, read-only recovery is required, or a WAL shared-memory operation fails, copies History and any rollback journal or WAL file to a private temporary directory, checks for source changes during copying, and lets SQLite recover the private copy. The temporary files are removed after reading. Up to three snapshot attempts are made; the browser database is never opened for writing. This is a best-effort snapshot, not a transactional backup: uncommitted or not-yet-flushed visits may be absent. Restart Rofi to retry or retrieve newer visits.
- Searches the title, URL and bookmark nickname (`meta_info.Nickname`) using Rofi's built-in matching on plain text. Each entry stores one search string. Exact nicknames are prioritized before filtering using a reusable pointer array; nicknames appear in square brackets next to the title, preserving their original capitalization; history entries have no nickname. Display uses escaped Pango markup: bold title, smaller URL at 70% opacity below it. Entries without a distinct title show the URL and, if present, the nickname on one line.
- Starts in bookmarks unless configured otherwise. The current view and entry count appear in the message bar (your Rofi theme must include the message widget).
- Uses `g_spawn_async` with an argument vector, not a shell command.

The source targets Rofi's 2.1.x native mode API. Before the folder-navigation update, a standalone C harness using the installed GLib/GIO, json-c and SQLite runtime libraries tested bookmark parsing, duplicate exact nickname matches, markup escaping, URL completion, cache switching and history reads with unlocked, exclusively locked rollback-journal and exclusively locked WAL databases. The harness used compatibility declarations and a stub Rofi matcher; a full plugin build and live Rofi/Vivaldi test remain unverified.

Folder navigation uses Rofi’s `RESET_DIALOG` to reload the list and clear the query. The last visited folder is saved by its Vivaldi GUID (or bookmark ID if no GUID is present) in `$XDG_STATE_HOME/rofi-vivaldi/` (normally `~/.local/state/rofi-vivaldi/`). Each profile has a separate state file named after the SHA-256 hash of its absolute profile path. State is written atomically on navigation, with mode 0600 for new files. The state file contains only the folder identifier (empty for the main Bookmarks root). No state is written when simply switching views or exiting. Delete the profile state file to reset the folder browser. GLib 2.72 or newer is required.

The folder update was checked with a standalone C harness (compiler warnings as errors and UBSan) for nested and empty folders, parent navigation, trash exclusion, exact nickname priority and markup escaping. The harness uses compatibility declarations, not installed Rofi headers.

The separate folder-view update was checked with a standalone C harness for flat defaults, shortcut transitions, remembered folders, empty folders and nickname ranking. A full Rofi build and live test remain unverified.

The Nicknames view was checked with a standalone C harness (compiler warnings as errors and UBSan) for nested nicknames, blank nickname exclusion, duplicate exact nickname ranking, display markup, view transitions and folder persistence. Native Rofi compilation and live UI testing remain unverified.
