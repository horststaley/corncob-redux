#!/usr/bin/env python3
"""Stands in for `tailscale serve` and the receiver behind it (tools/session-receiver), for simulator-send.sh: the
receiver itself, on any free port of 127.0.0.1, with the login that serve would add.

    ports/ios/stand-in-receiver.py KEPT_FOLDER REQUESTS_FILE FAILING_FILE PORT_FILE

Writes a line to REQUESTS_FILE for each request, the session's name and the status it was answered. While FAILING_FILE
exists it answers 503 and keeps nothing. PORT_FILE is given the port once it listens.
"""

import os
import pathlib
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2] / "tools" / "session-receiver"))
import session_receiver

# What it keeps need not outlast a power cut. The receiver answers once a session is safely on the disk, which took longer
# on a busy one than the 3 seconds an app that ends gives its last session: that is then sent again at the next start.
os.fsync = lambda descriptor: None

LOGIN = "pilot@example.com"
kept, requests, failing, port = sys.argv[1:]


class StandIn(session_receiver.Handler):
    def take(self):
        self.headers[session_receiver.LOGIN_HEADER] = LOGIN
        # So that the session is read before a 503 too, without which the answer can be lost.
        self.known = True
        if os.path.exists(failing):
            raise session_receiver.Refused(503, "failing, as asked")
        return super().take()

    def answer(self, status):
        with open(requests, "a", encoding="utf-8") as file:
            file.write(f"{self.headers.get(session_receiver.NAME_HEADER)} {status}\n")
        super().answer(status)


server = session_receiver.receiver(LOGIN, kept, 0, handler=StandIn)
pathlib.Path(requests).touch()
# Whole as soon as it is there.
pathlib.Path(port + ".partial").write_text(str(server.server_address[1]))
os.rename(port + ".partial", port)
server.serve_forever()
