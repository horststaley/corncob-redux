#!/usr/bin/env python3
"""Checks tools/session-receiver: what it takes, what it refuses, and that what it keeps is whole, kept once and never
written over. Python 3.11 or later alone, over HTTP on 127.0.0.1.

    tests/session_receiver_checks.py
"""

import contextlib
import errno
import http.client
import io
import os
import pathlib
import socket
import stat
import struct
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from unittest import mock

sys.dont_write_bytecode = True
RECEIVER = pathlib.Path(__file__).resolve().parent.parent / "tools" / "session-receiver"
sys.path.insert(0, str(RECEIVER))
import session_receiver

LOGIN = "pilot@example.com"
NAME = "session-20261223-042640"
SESSION = b"0.000 session format=1 began=2026-12-23T04:26:40Z\n0.001 app version=1.0 build=1 uuid=-\n12.000 end\n"


class ReceiverChecks(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.root = pathlib.Path(scratch.name)
        self.folder = self.root / "sessions"
        self.log = io.StringIO()
        redirected = contextlib.redirect_stderr(self.log)
        redirected.__enter__()
        self.addCleanup(redirected.__exit__, None, None, None)

    def start(self, **settings):
        server = session_receiver.receiver(LOGIN, str(self.folder), 0, **settings)
        thread = threading.Thread(target=server.serve_forever, args=(0.02,))
        thread.start()
        self.addCleanup(thread.join)
        self.addCleanup(server.server_close)
        self.addCleanup(server.shutdown)
        self.port = server.server_address[1]
        self.assertEqual(server.server_address[0], "127.0.0.1")

    def send(self, body=SESSION, name=NAME, login=LOGIN, path="/session", method="POST", headers=()):
        """The status a request gets, with each header left out where it's None."""
        connection = http.client.HTTPConnection("127.0.0.1", self.port, timeout=10)
        try:
            connection.putrequest(method, path)
            for header, value in (("Tailscale-User-Login", login), ("X-Corncob-Session", name), *headers):
                if value is not None:
                    connection.putheader(header, value)
            if not any(header in ("Content-Length", "Transfer-Encoding") for header, _ in headers):
                connection.putheader("Content-Length", str(len(body)))
            connection.endheaders()
            # A refusal can come before the body is all sent.
            with contextlib.suppress(BrokenPipeError, ConnectionResetError):
                connection.send(body)
            return connection.getresponse().status
        finally:
            connection.close()

    def kept(self):
        return sorted(path.name for path in self.folder.iterdir())

    def test_keeps_a_session(self):
        self.start()
        self.assertEqual(self.send(), 200)
        [name] = self.kept()
        self.assertRegex(name, r"\Asession-20261223-042640-[0-9a-f]{16}\.log\Z")
        self.assertEqual((self.folder / name).read_bytes(), SESSION)
        self.assertEqual(stat.S_IMODE((self.folder / name).stat().st_mode), 0o600)

    def test_takes_a_repeat_once(self):
        self.start()
        self.assertEqual(self.send(), 200)
        [name] = self.kept()
        before = (self.folder / name).stat()
        self.assertEqual(self.send(), 200)
        self.assertEqual(self.kept(), [name])
        self.assertEqual((self.folder / name).stat().st_mtime_ns, before.st_mtime_ns)

    def test_takes_a_repeat_in_a_full_folder(self):
        self.start(folder_bytes=len(SESSION))
        self.assertEqual(self.send(), 200)
        self.assertEqual(self.send(), 200)

    def test_takes_one_session_sent_twice_at_once(self):
        self.start()
        statuses = []
        senders = [threading.Thread(target=lambda: statuses.append(self.send())) for _ in range(8)]
        for sender in senders:
            sender.start()
        for sender in senders:
            sender.join()
        self.assertEqual(statuses, [200] * 8)
        self.assertEqual(len(self.kept()), 1)

    def test_keeps_two_sessions_of_one_second_apart(self):
        self.start()
        self.assertEqual(self.send(), 200)
        self.assertEqual(self.send(name=NAME + "-2"), 200)
        # As from another device.
        self.assertEqual(self.send(SESSION + b"13.000 more\n"), 200)
        self.assertEqual(len(self.kept()), 3)

    def test_never_writes_over_a_file(self):
        self.start()
        self.assertEqual(self.send(), 200)
        [name] = self.kept()
        (self.folder / name).write_bytes(b"something else")
        self.assertEqual(self.send(), 409)
        self.assertEqual((self.folder / name).read_bytes(), b"something else")

    def test_refuses_other_logins(self):
        self.start()
        for login in (None, "", "other@example.com", LOGIN + ".example.net", LOGIN + ", other@example.com", LOGIN.upper()):
            self.assertEqual(self.send(login=login), 403, login)
        # The header twice, the right login among them.
        self.assertEqual(self.send(headers=(("Tailscale-User-Login", "other@example.com"),)), 403)
        # The login is asked for before anything else is said.
        self.assertEqual(self.send(login=None, path="/", name="nonsense"), 403)
        self.assertEqual(self.kept(), [])
        self.assertNotIn("example.com", self.log.getvalue())

    def test_waits_for_no_other_login(self):
        self.start()
        with socket.create_connection(("127.0.0.1", self.port), timeout=10) as connection:
            connection.sendall(b"POST /session HTTP/1.1\r\nTailscale-User-Login: other@example.com\r\nContent-Length: 1000\r\n\r\n")
            began = time.monotonic()
            answer = b""
            while more := connection.recv(1000):
                answer += more
            # The body never came, and the connection is closed all the same: for the login it would be a second.
            self.assertLess(time.monotonic() - began, 0.9)
            self.assertIn(b" 403 ", answer)
            time.sleep(0.2)
            with self.assertRaises(OSError):
                for _ in range(2):
                    connection.sendall(b"x")
                    time.sleep(0.1)

    def test_refuses_bad_names(self):
        self.start()
        for name in (None, "", "notes", "../" + NAME, "/tmp/" + NAME, NAME + "/..", NAME + ".log", NAME + "-0", NAME + "-1000", NAME + " ",
                     "session-20261340-042640", "session-20261223-256060", "session-２０２６1223-042640".encode()):
            self.assertEqual(self.send(name=name), 400, name)
        self.assertEqual(self.kept(), [])
        self.assertEqual([path.name for path in self.root.iterdir()], ["sessions"])

    def test_refuses_what_is_no_session(self):
        self.start()
        for body in (b"", b"#!/bin/sh\necho\n", SESSION[:30], b"\n" + SESSION, SESSION + b"\0"):
            self.assertEqual(self.send(body), 400, body)
        self.assertEqual(self.kept(), [])

    def test_refuses_what_is_too_large(self):
        self.start(session_bytes=len(SESSION))
        self.assertEqual(self.send(), 200)
        self.assertEqual(self.send(SESSION + b"\n"), 413)
        # Said to be large, and never sent.
        self.assertEqual(self.send(b"", headers=(("Content-Length", "9" * 18),)), 413)
        self.assertEqual(len(self.kept()), 1)

    def test_takes_the_longest_session_the_app_writes(self):
        self.start()
        filler = b"1.000 filler " + b"y" * 200 + b"\n"
        body = SESSION + filler * (10 * 1024 * 1024 // len(filler) + 100)
        self.assertEqual(self.send(body), 200)

    def test_needs_a_length(self):
        self.start()
        for headers in ((("Transfer-Encoding", "chunked"),), (("Content-Length", "-1"),), (("Content-Length", "ten"),),
                        (("Content-Length", "0"), ("Content-Length", "5")), (("Content-Length", "0"), ("Content-Length", "0"))):
            self.assertEqual(self.send(b"", headers=headers), 411, headers)

    def test_refuses_other_requests(self):
        self.start()
        self.assertEqual(self.send(path="/"), 404)
        self.assertEqual(self.send(path="/session/../../etc"), 404)
        for method in ("GET", "PUT", "DELETE", "OPTIONS"):
            self.assertEqual(self.send(method=method), 501, method)
        self.assertEqual(self.kept(), [])

    def test_stops_at_the_folders_size(self):
        self.start(folder_bytes=len(SESSION) * 2 + 1)
        self.assertEqual(self.send(), 200)
        self.assertEqual(self.send(name=NAME + "-2"), 200)
        self.assertEqual(self.send(name=NAME + "-3"), 507)
        self.assertEqual(len(self.kept()), 2)

    def test_a_write_that_fails_is_no_success(self):
        self.start()
        for step in ("fsync", "link"):
            with mock.patch.object(session_receiver.os, step, side_effect=OSError(errno.ENOSPC, "No space left on device")):
                self.assertEqual(self.send(), 500, step)
            self.assertEqual(self.kept(), [], step)
        self.assertEqual(self.send(), 200)
        self.assertNotIn(str(self.root), self.log.getvalue())

    def test_a_repeat_is_synced_too(self):
        """A session whose folder couldn't be synced is there, but no success, and nor is its repeat until it can be."""
        self.start()
        real = os.fsync

        def fail_for_folders(descriptor):
            if stat.S_ISDIR(os.fstat(descriptor).st_mode):
                raise OSError(errno.EIO, "Input/output error")
            real(descriptor)

        with mock.patch.object(session_receiver.os, "fsync", side_effect=fail_for_folders):
            self.assertEqual(self.send(), 500)
            self.assertEqual(self.send(), 500)
        self.assertEqual(self.send(), 200)
        self.assertEqual(len(self.kept()), 1)

    def test_a_session_cut_short_is_not_kept(self):
        self.start()
        with socket.create_connection(("127.0.0.1", self.port), timeout=10) as connection:
            connection.sendall(f"POST /session HTTP/1.1\r\nTailscale-User-Login: {LOGIN}\r\nX-Corncob-Session: {NAME}\r\n"
                               f"Content-Length: {len(SESSION)}\r\n\r\n".encode() + SESSION[:-5])
            connection.shutdown(socket.SHUT_WR)
            self.assertIn(b" 408 ", connection.recv(1000))
        self.assertEqual(self.kept(), [])

    def test_an_app_gone_while_sending_is_no_error(self):
        self.start()
        with socket.create_connection(("127.0.0.1", self.port), timeout=10) as connection:
            connection.sendall(f"POST /session HTTP/1.1\r\nTailscale-User-Login: {LOGIN}\r\nX-Corncob-Session: {NAME}\r\n"
                               f"Content-Length: {len(SESSION)}\r\n\r\n".encode() + SESSION[:-5])
            # Closed with a reset, as an upload given up is.
            connection.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
        until = time.monotonic() + 10
        while time.monotonic() < until and ("could not keep" not in self.log.getvalue()
                                            or any("process_request" in thread.name for thread in threading.enumerate())):
            time.sleep(0.02)
        self.assertIn("could not keep a session", self.log.getvalue())
        self.assertNotIn("Traceback", self.log.getvalue())
        self.assertEqual(self.kept(), [])

    def test_clears_what_a_killed_receiver_left(self):
        self.folder.mkdir()
        (self.folder / ".incoming-abc").write_bytes(b"half")
        (self.folder / "notes.txt").write_bytes(b"notes")
        self.start()
        self.assertEqual(self.kept(), ["notes.txt"])


class ConfigurationChecks(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.root = pathlib.Path(scratch.name)
        self.file = self.root / "config.toml"

    def test_the_example_is_one(self):
        settings = session_receiver.configured(RECEIVER / "example.toml")
        self.assertEqual(set(settings), {"login", "folder", "port"})

    def test_refuses_what_is_wrong(self):
        good = {"login": '"pilot@example.com"', "folder": '"/srv/sessions"', "port": "47147"}
        for change in ({"login": None}, {"folder": None}, {"port": None}, {"login": '""'}, {"port": '"47147"'}, {"port": "true"}, {"port": "-1"}, {"port": "65536"},
                       {"folder": '"sessions"'}, {"session_bytes": "0"}, {"logins": '"pilot@example.com"'}, {"login": "pilot"}):
            settings = {name: value for name, value in (good | change).items() if value is not None}
            self.file.write_text("".join(f"{name} = {value}\n" for name, value in settings.items()))
            with self.assertRaises(SystemExit, msg=change):
                session_receiver.configured(self.file)

    def test_runs(self):
        """As systemd runs it, but on any free port."""
        with socket.create_server(("127.0.0.1", 0)) as free:
            port = free.getsockname()[1]
        self.file.write_text(f'login = "{LOGIN}"\nfolder = "{self.root / "sessions"}"\nport = {port}\n')
        with subprocess.Popen([sys.executable, "-I", str(RECEIVER / "session_receiver.py"), str(self.file)], stderr=subprocess.PIPE) as running:
            try:
                self.assertEqual(running.stderr.readline(), b"ready\n")
                connection = http.client.HTTPConnection("127.0.0.1", port, timeout=10)
                connection.request("POST", "/session", SESSION, {"Tailscale-User-Login": LOGIN, "X-Corncob-Session": NAME})
                self.assertEqual(connection.getresponse().status, 200)
                connection.close()
            finally:
                running.terminate()
        self.assertEqual(len(list((self.root / "sessions").iterdir())), 1)


if __name__ == "__main__":
    unittest.main()
