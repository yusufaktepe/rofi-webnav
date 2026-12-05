"""Native X11 integration tests. Run on an isolated Xvfb display (make test-native)."""
import configparser
import json
import os
from pathlib import Path
import sqlite3
import subprocess
import tempfile
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from threading import Thread
from urllib.parse import parse_qs, urlsplit

ROOT = Path(__file__).resolve().parent.parent


def wait_for(predicate, label, process=None, timeout=8):
    until = time.monotonic() + timeout
    while time.monotonic() < until:
        if predicate():
            return
        if process is not None and process.poll() is not None:
            raise AssertionError(f"Rofi exited before {label}: {process.returncode}")
        time.sleep(0.05)
    raise AssertionError(f"Timed out waiting for {label}")


def key(*keys):
    subprocess.run(["xdotool", "key", "--clearmodifiers", "--delay", "100", *keys],
                   check=True, timeout=5)
    time.sleep(0.25)


def type_text(text):
    subprocess.run(["xdotool", "type", "--clearmodifiers", "--delay", "30", text],
                   check=True, timeout=5)
    time.sleep(0.4)


def bookmark(guid, name, nickname=None):
    return {"type": "url", "guid": guid, "name": name,
            "url": f"https://{guid}.test/", "meta_info": {"Nickname": nickname} if nickname else {}}


with tempfile.TemporaryDirectory(prefix="webnav-native-") as tmp:
    tmp = Path(tmp)
    profile = tmp / "Default"
    profile.mkdir()
    config = tmp / "config"
    config.mkdir()
    state = tmp / "state"
    args = tmp / "args"
    launcher = tmp / "browser"
    launcher.write_text('#!/bin/sh\nprintf "%s\\n" "$@" > "$TEST_ARGS"\n')
    launcher.chmod(0o700)
    bookmarks = [bookmark("a", "First", "aa"), bookmark("b", "aa docs", "bb"),
                 bookmark("c", "aa tips", "cc"),
                 {"type": "folder", "guid": "f", "name": "Folder",
                  "children": [bookmark("child", "Child")]}]
    (profile / "Bookmarks").write_text(json.dumps({"roots": {"bookmark_bar": {"children": bookmarks}}}))
    with sqlite3.connect(profile / "History") as db:
        db.executescript('''CREATE TABLE urls(id INTEGER PRIMARY KEY,title TEXT,url TEXT,hidden INTEGER,last_visit_time INTEGER);
                         INSERT INTO urls VALUES(1,'History','https://history.test/',0,1);''')
    env = {k: v for k, v in os.environ.items() if not k.startswith("ROFI_WEBNAV_")}
    env.update(ROFI_WEBNAV_BROWSER="vivaldi", ROFI_WEBNAV_PROFILE=str(profile),
               ROFI_WEBNAV_EXEC=str(launcher), XDG_STATE_HOME=str(state),
               XDG_CONFIG_HOME=str(config), XDG_CACHE_HOME=str(tmp / "cache"),
               TEST_ARGS=str(args), https_proxy="http://127.0.0.1:1", HTTPS_PROXY="http://127.0.0.1:1",
               no_proxy="", NO_PROXY="")
    env.pop("WAYLAND_DISPLAY", None)
    cmd = ["rofi", "-x11", "-no-config", "-plugin-path", str(ROOT), "-modes", "webnav",
           "-show", "webnav", "-no-sort", "-no-auto-select", "-eh", "2",
           "-kb-mode-previous", "Control+ISO_Left_Tab", "-kb-mode-next", "Control+Tab",
           "-kb-custom-1", "Alt+h", "-kb-custom-2", "Alt+f", "-kb-custom-3", "Alt+n",
           "-kb-custom-4", "Escape,Control+g,Control+bracketleft", "-kb-custom-5", "Alt+s",
           "-kb-custom-6", "Shift+Left", "-kb-custom-7", "Shift+Right", "-kb-custom-8", "Alt+b",
           "-kb-move-word-back", "Control+Left", "-kb-move-word-forward", "Control+Right",
           "-kb-screenshot", "Alt+Shift+s", "-kb-cancel", "MouseSecondary"]

    def run(label, mode, actions, expected=None, browser="vivaldi", plugin=ROOT):
        print(f"Native: {label}", flush=True)
        args.unlink(missing_ok=True)
        with subprocess.Popen([str(plugin) if arg == str(ROOT) else arg for arg in cmd],
                              env={**env, "ROFI_WEBNAV_MODE": mode,
                                         "ROFI_WEBNAV_BROWSER": browser}) as proc:
            try:
                wait_for(lambda: subprocess.run(["xdotool", "search", "--onlyvisible", "--name", "^rofi"],
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=2).returncode == 0,
                         "Rofi window", proc)
                time.sleep(0.4)  # Allow the initial filter and restore idle to finish.
                actions()
                proc.wait(timeout=8)
                if expected is not None:
                    assert proc.returncode == 0, f"Unexpected Rofi exit: {proc.returncode}"
                    wait_for(lambda: args.exists() and args.read_text().endswith(expected + "\n"),
                             f"launch {expected}")
                    assert args.read_text().splitlines()[-1] == expected
                else:
                    assert not args.exists()
            finally:
                if proc.poll() is None:
                    proc.terminate()
                    try:
                        proc.wait(timeout=2)
                    except subprocess.TimeoutExpired:
                        proc.kill()
                        proc.wait()

    run("save highlighted nickname", "nicknames", lambda: key("Down", "Escape"))
    saved = configparser.ConfigParser()
    saved.read(list((state / "rofi-webnav").iterdir()))
    assert saved["selection"]["nicknames"] == "guid:b"
    run("restore highlighted nickname", "nicknames", lambda: key("Return"), "https://b.test/")

    def exact():
        type_text("aa")  # Other matching titles keep the previously selected row in range.
        key("Return")

    run("exact nickname overrides saved row", "nicknames", exact, "https://a.test/")
    run("save a different nickname again", "nicknames", lambda: key("Down", "Escape"))
    def rapid_exact():
        subprocess.run(["xdotool", "key", "--clearmodifiers", "--delay", "0", "a", "a", "Return"],
                       check=True, timeout=5)
    run("rapid exact nickname and Enter", "nicknames", rapid_exact, "https://a.test/")
    run("cycle to Folders and open child", "bookmarks",
        lambda: (key("Shift+Right"), key("Return"), key("Down", "Return")), "https://child.test/")
    run("cycle through Nicknames to History", "bookmarks",
        lambda: (key("Shift+Right"), key("Shift+Right"), key("Shift+Right"), key("Return")),
        "https://history.test/")
    run("skip unsupported Nicknames", "bookmarks",
        lambda: (key("Shift+Right"), key("Shift+Right"), key("Return")),
        "https://history.test/", browser="chromium")
    run("Alt+h opens History", "bookmarks", lambda: key("alt+h", "Return"), "https://history.test/")

    def search():
        key("Shift+Left")  # Wrap from Bookmarks to Search.
        type_text("arch linux")
        key("ctrl+Return")

    run("wrap to Search and submit typed query offline", "bookmarks", search,
        "https://www.google.com/search?q=arch%20linux")
    def search_edit():
        type_text("arch")
        key("Down", "ctrl+w")
        type_text("linux")
        key("Return")

    run("edit Search query and accept with Enter", "search", search_edit,
        "https://www.google.com/search?q=linux")
    # Exercise genuine Rofi line maps with deterministic, equal-sized result
    # sets. Build a temporary plugin using a loopback-only autocomplete URL.
    received = []

    class Suggestions(BaseHTTPRequestHandler):
        def do_GET(self):
            query = parse_qs(urlsplit(self.path).query).get("q", [""])[0]
            body = json.dumps([query, [query + " first", query + " second"]]).encode()
            self.send_response(200)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            received.append(query)

        def log_message(self, *args):
            pass

    with ThreadingHTTPServer(("127.0.0.1", 0), Suggestions) as server:
        plugin = tmp / "fixture-plugin"
        plugin.mkdir()
        subprocess.run(["make", "native-fixture", f"NATIVE_PLUGIN={plugin / 'webnav.so'}",
                        f"NATIVE_ENDPOINT=http://127.0.0.1:{server.server_port}/?q="],
                       cwd=ROOT, check=True)
        env.update(no_proxy="127.0.0.1", NO_PROXY="127.0.0.1")
        thread = Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            def suggestions(text, expected):
                received.clear()
                type_text(text)
                wait_for(lambda: expected in received, f"suggestions for {expected}")
                time.sleep(0.6)  # Transfer polling and asynchronous Rofi reload.

            run("select a real suggestion", "search",
                lambda: (suggestions("arch", "arch"), key("Down", "Return")),
                "https://www.google.com/search?q=arch%20first", plugin=plugin)

            def cached_edit():
                suggestions("arch", "arch")
                suggestions("x", "archx")
                key("Down", "Down")
                key("BackSpace")  # Cached arch has the same number of rows.
                key("Return")

            run("query edit resets highlighted cached suggestion", "search", cached_edit,
                "https://www.google.com/search?q=arch", plugin=plugin)

            def cached_choice():
                suggestions("arch", "arch")
                suggestions("x", "archx")
                key("BackSpace")
                key("Down", "Return")

            run("equal-sized cached suggestions replace old rows", "search", cached_choice,
                "https://www.google.com/search?q=arch%20first", plugin=plugin)
        finally:
            server.shutdown()
            thread.join()
    print("Native Rofi integration: PASS")
