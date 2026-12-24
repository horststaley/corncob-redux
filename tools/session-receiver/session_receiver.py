#!/usr/bin/env python3
"""Keeps the play sessions the iPhone app sends, behind `tailscale serve`: see README.md beside this file.

    session_receiver.py CONFIG.toml

It listens on 127.0.0.1 alone, and takes a session only when the Tailscale-User-Login header, which `tailscale serve`
sets itself and removes from what a client sends, names the configured login. Python 3.11 or later, with nothing to
install.
"""

import datetime
import hashlib
import http.server
import os
import re
import sys
import tempfile
import threading
import time

PATH = "/session"
LOGIN_HEADER = "Tailscale-User-Login"
NAME_HEADER = "X-Corncob-Session"
NAME = re.compile(r"session-([0-9]{8}-[0-9]{6})(?:-([1-9][0-9]{0,2}))?")
# A session's first line, as ports/ios/src/telemetry.cpp writes it.
FIRST_LINE = re.compile(rb"[0-9]+\.[0-9]{3} session format=[0-9]+ began=[0-9TZ:-]+\n")
PARTIAL = ".incoming-"
# The app stops a session at 10 MiB, its session_bytes, and adds a few lines more: a line saying so, or a crash's.
SESSION_BYTES = 11 * 1024 * 1024
FOLDER_BYTES = 1024 * 1024 * 1024


class Refused(Exception):
    def __init__(self, status, why):
        super().__init__(why)
        self.status = status


class Store:
    """The folder the sessions are kept in."""

    def __init__(self, folder, folder_bytes):
        self.folder = folder
        self.folder_bytes = folder_bytes
        self.lock = threading.Lock()
        os.makedirs(folder, mode=0o700, exist_ok=True)
        # What a receiver killed as it wrote left behind.
        for entry in os.scandir(folder):
            if entry.name.startswith(PARTIAL):
                os.unlink(entry.path)

    def keep(self, began, attempt, body):
        """Keeps a session safely on the disk, once: whether it was new. Its file's name is made here, from when it
        began and a hash of what it holds."""
        digest = hashlib.sha256(body).hexdigest()[:16]
        name = f"session-{began:%Y%m%d-%H%M%S}{f'-{attempt}' if attempt else ''}-{digest}.log"
        kept = os.path.join(self.folder, name)
        with self.lock:
            if os.path.lexists(kept):
                self.again(kept, body)
                return False
            used = sum(entry.stat(follow_symlinks=False).st_size for entry in os.scandir(self.folder))
            if used + len(body) > self.folder_bytes:
                raise Refused(507, "the folder is full")
            descriptor, partial = tempfile.mkstemp(prefix=PARTIAL, dir=self.folder)
            try:
                with os.fdopen(descriptor, "wb") as file:
                    file.write(body)
                    file.flush()
                    os.fsync(file.fileno())
                # A link, unlike a rename, never takes the place of a file already there.
                os.link(partial, kept)
            finally:
                os.unlink(partial)
            self.sync()
        return True

    def again(self, kept, body):
        """Holds a file already there to the session sent, and to the disk: it may be there from a try whose last step
        failed."""
        with open(kept, "rb") as file:
            if file.read(len(body) + 1) != body:
                raise Refused(409, "another file has its name")
            os.fsync(file.fileno())
        self.sync()

    def sync(self):
        folder = os.open(self.folder, os.O_RDONLY)
        try:
            os.fsync(folder)
        finally:
            os.close(folder)


class Handler(http.server.BaseHTTPRequestHandler):
    timeout = 30
    # Set by receiver().
    login = None
    session_bytes = None
    store = None
    # Whether the request is the configured login's.
    known = False

    def do_POST(self):
        try:
            new = self.take()
        except Refused as refusal:
            self.log_message("refused, %d: %s", refusal.status, refusal)
            self.answer(refusal.status)
        except TimeoutError:
            self.log_message("the session stopped coming")
            self.close_connection = True
        except OSError as error:
            # Its number alone: its text can hold a path.
            self.log_message("could not keep a session: error %s", error.errno)
            self.answer(500)
        else:
            self.log_message("kept a session" if new else "already had a session")
            self.answer(200)

    def take(self):
        # The login before all else, so that no one else learns anything from the answers.
        if self.headers.get_all(LOGIN_HEADER) != [self.login]:
            raise Refused(403, "not from the configured login")
        self.known = True
        if self.path != PATH:
            raise Refused(404, "not where sessions go")
        lengths = self.headers.get_all("Content-Length", [])
        if "Transfer-Encoding" in self.headers or len(lengths) != 1 or not re.fullmatch(r"[0-9]{1,18}", lengths[0]):
            raise Refused(411, "no one length")
        length = int(lengths[0])
        if length > self.session_bytes:
            raise Refused(413, "too large")
        began, attempt = self.session_name()
        body = self.rfile.read(length)
        if len(body) != length:
            raise Refused(408, "cut short")
        if not FIRST_LINE.match(body) or b"\0" in body:
            raise Refused(400, "not a session")
        return self.store.keep(began, attempt, body)

    def session_name(self):
        """When the session named began, and its number among those begun in that second."""
        found = NAME.fullmatch(self.headers.get(NAME_HEADER, ""))
        if not found:
            raise Refused(400, "not a session's name")
        try:
            return datetime.datetime.strptime(found[1], "%Y%m%d-%H%M%S"), int(found[2] or 0)
        except ValueError:
            raise Refused(400, "not a session's time") from None

    def answer(self, status):
        self.close_connection = True
        try:
            self.send_response(status)
            self.send_header("Content-Length", "0")
            self.end_headers()
        except OSError:
            # The app has gone, as when it stops sending: it sends the session again.
            pass

    def finish(self):
        """Closing on what wasn't read resets the connection, which can lose the answer: a little is read and let go. Not
        for other logins, whom nothing waits for, so that they can't keep the receiver busy."""
        super().finish()
        if not self.known:
            return
        try:
            self.connection.shutdown(1)
            self.connection.settimeout(1)
            until = time.monotonic() + 2
            while time.monotonic() < until and self.connection.recv(65536):
                pass
        except OSError:
            pass

    def log_request(self, code="-", size="-"):
        pass

    def log_message(self, message, *values):
        sys.stderr.write(message % values + "\n")


def receiver(login, folder, port, session_bytes=SESSION_BYTES, folder_bytes=FOLDER_BYTES, handler=Handler):
    """The server, listening: serve_forever() runs it."""
    kind = type("Configured", (handler,), {"login": login, "session_bytes": session_bytes, "store": Store(folder, folder_bytes)})
    server = http.server.ThreadingHTTPServer(("127.0.0.1", port), kind)
    server.daemon_threads = True
    return server


def configured(path):
    """The configuration file's settings, as receiver() takes them; SystemExit says what is wrong with it."""
    # Here alone, as the simulator's stand-in, which has no configuration, may run on a Python without it.
    import tomllib

    with open(path, "rb") as file:
        try:
            settings = tomllib.load(file)
        except tomllib.TOMLDecodeError as error:
            raise SystemExit(f"the configuration isn't TOML: {error}") from None
    kinds = {"login": str, "folder": str, "port": int, "session_bytes": int, "folder_bytes": int}
    for name, value in settings.items():
        if name not in kinds:
            raise SystemExit(f"the configuration has no setting {name}")
        if type(value) is not kinds[name] or not value or (kinds[name] is int and value < 0) or (name == "port" and value > 65535):
            raise SystemExit(f"the configuration's {name} is not one")
    for name in ("login", "folder", "port"):
        if name not in settings:
            raise SystemExit(f"the configuration has no {name}")
    if not os.path.isabs(settings["folder"]):
        raise SystemExit("the configuration's folder is not a whole path")
    return settings


def main():
    if len(sys.argv) != 2:
        raise SystemExit("usage: session_receiver.py CONFIG.toml")
    server = receiver(**configured(sys.argv[1]))
    print("ready", file=sys.stderr)
    server.serve_forever()


if __name__ == "__main__":
    main()
