# SPDX-License-Identifier: GPL-3.0-or-later
"""Runs vtoken-sign with the real PKCS#11 module, in a throwaway home, and talks
to it the way the page does. The app is tests/module/fake_app.py, the browser a
script that writes down the address it is given.

The build directory is expected in the environment variable VTOKEN_BUILD.
"""

import functools
import http.client
import json
import os
import pathlib
import subprocess
import sys
import tempfile
import time
import typing
import unittest
import urllib.parse

BUILD = pathlib.Path(os.environ["VTOKEN_BUILD"])
PROGRAM = BUILD / "src/sign/vtoken-sign"
MODULE = BUILD / "src/module/libvtoken-pkcs11.so"
TESTS = pathlib.Path(__file__).resolve().parents[1]
PAGE = TESTS.parent / "src/sign/web"

_scratch = tempfile.TemporaryDirectory(prefix="sign-")


@functools.cache
def pki():
    """A directory with the certificates that tests/mock/pki.py describes."""
    directory = pathlib.Path(_scratch.name) / "pki"
    subprocess.run([sys.executable, TESTS / "mock/pki.py", directory], check=True, stdout=subprocess.DEVNULL)
    return directory


def wait_for(condition, what, timeout=20):
    """Returns the first true value of condition()."""
    deadline = time.monotonic() + timeout
    while not (value := condition()):
        if time.monotonic() > deadline:
            raise TimeoutError(f"{what}: nothing after {timeout} seconds")
        time.sleep(0.005)
    return value


class Answer(typing.NamedTuple):
    status: int
    headers: http.client.HTTPMessage
    body: bytes

    @property
    def json(self):
        return json.loads(self.body)

    @property
    def error(self):
        """Status and code of a refusal."""
        return self.status, self.json["error"]


class App:
    """The fake app. It has one certificate, unless told otherwise."""

    def __init__(self):
        # Not in the test's home, because the path of a socket has to be short.
        self._process = subprocess.Popen([sys.executable, TESTS / "module/fake_app.py", pki()], text=True,
                                         env=os.environ | {"TMPDIR": _scratch.name},
                                         stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.socket = self._process.stdout.readline().strip()
        self("certificates", "user", "ca")

    def __call__(self, *command):
        """Gives it a command that fake_app.py understands, and returns the answer."""
        self._process.stdin.write(" ".join(command) + "\n")
        self._process.stdin.flush()
        return self._process.stdout.readline().strip()

    def kill(self):
        with self._process:
            self._process.kill()


class Home:
    """Everything vtoken-sign finds around it."""

    def __init__(self, directory):
        self.path = pathlib.Path(directory)
        self.runtime = self.path / "run"
        self.documents = self.path / "Acte și facturi"
        self.settings = self.path / ".config/vtokenrc"
        self.started = self.path / "vtoken-was-started-with"
        self.opened = self.path / "opened-in-browser"
        self._programs = self.path / "bin"
        self.env = {
            "PATH": f"{self._programs}:{os.environ['PATH']}", "LANG": "C.UTF-8", "HOME": str(self.path),
            "XDG_CONFIG_HOME": str(self.path / ".config"), "XDG_DATA_HOME": str(self.path / ".local/share"),
            "XDG_STATE_HOME": str(self.path / ".local/state"), "XDG_CACHE_HOME": str(self.path / ".cache"),
            "XDG_RUNTIME_DIR": str(self.runtime), "TMPDIR": str(self.runtime),
            "VTOKEN_PREFIX": str(self.path), "QT_FORCE_STDERR_LOGGING": "1",
            **{name: value for name, value in os.environ.items() if name.endswith("SAN_OPTIONS")},
        }
        for directory in (self._programs, self.documents, self.settings.parent, self.path / "lib/vtoken"):
            directory.mkdir(parents=True)
        self.runtime.mkdir(mode=0o700)
        (self.path / "lib/vtoken" / MODULE.name).symlink_to(MODULE)
        self.replace_program("vtoken", f'echo "$@" >> "{self.started}"')
        # Renamed, so that nobody reads half an address.
        self.replace_program("xdg-open", f'echo "$1" > "{self.opened}.new" && mv "{self.opened}.new" "{self.opened}"')

    def replace_program(self, name, command):
        path = self._programs / name
        path.write_text(f"#!/bin/sh\n{command}\n")
        path.chmod(0o755)

    def document(self, data, name="contract.pdf"):
        """Puts a file where a user would have it."""
        path = self.documents / name
        path.write_bytes(data)
        return path


class Server:
    """A running vtoken-sign, and the one page that belongs to it."""

    def __init__(self, home, *arguments, **options):
        home.opened.unlink(missing_ok=True)
        self.process = subprocess.Popen([PROGRAM, *arguments], env=home.env, stdin=subprocess.DEVNULL, **options)
        self.address = wait_for(lambda: self._opened(home), "the page")
        self.port = urllib.parse.urlsplit(self.address).port
        self.code = urllib.parse.urlsplit(self.address).fragment
        self.key = None

    def _opened(self, home):
        if home.opened.exists():
            return home.opened.read_text().strip()
        if self.process.poll() is not None:
            raise RuntimeError(f"vtoken-sign ended with status {self.process.returncode}")
        return None

    def open_session(self):
        self.key = self.request("POST", "/api/session", {"code": self.code}).json["key"]
        return self

    def request(self, method, path, body=None, headers=None):
        """Sends JSON, or bytes as they are, or several pieces of bytes without
        saying in advance how many there will be. `headers` replaces those that
        are always sent, or leaves them out if the value is None."""
        if isinstance(body, dict):
            body = json.dumps(body).encode()
        in_pieces = body is not None and not isinstance(body, bytes)
        headers = {"Host": f"127.0.0.1:{self.port}", "X-VToken-Key": self.key,
                   "Content-Length": str(len(body)) if isinstance(body, bytes) else None,
                   "Transfer-Encoding": "chunked" if in_pieces else None, **(headers or {})}
        connection = http.client.HTTPConnection("127.0.0.1", self.port, timeout=60)
        try:
            connection.putrequest(method, path, skip_host=True, skip_accept_encoding=True)
            for name, value in headers.items():
                if value is not None:
                    connection.putheader(name, value)
            connection.endheaders(body, encode_chunked=in_pieces)
            response = connection.getresponse()
            return Answer(response.status, response.headers, response.read())
        finally:
            connection.close()

    def get(self, path):
        """The JSON of a call that has to succeed."""
        answer = self.request("GET", path)
        if answer.status != 200:
            raise AssertionError(f"GET {path}: {answer.error}")
        return answer.json

    @property
    def state(self):
        return self.get("/api/state")

    def put_document(self, pdf, name="contract.pdf"):
        return self.request("PUT", f"/api/document?name={urllib.parse.quote(name)}", pdf)

    def page(self, index, width=600):
        """Asks for a page of the document that is open."""
        document = (self.state["document"] or {"id": 0})["id"]
        return self.request("GET", f"/api/pages/{index}?document={document}&width={width}")

    def sign(self, **changes):
        """Asks for a signature with the first certificate, invisible unless
        told otherwise."""
        state = self.state
        certificates = state["certificates"]
        return self.request("POST", "/api/sign", {
            "document": state["document"]["id"] if state["document"] else 0,
            "certificate": certificates[0]["id"] if certificates else "", "format": "pkcs7", "reason": "",
            "location": "", "field": None, "appearance": None, **changes})

    def outcome(self):
        """How the signature under way ends."""
        return wait_for(lambda: (status := self.get("/api/sign"))["state"] != "working" and status, "the signature")

    def result(self):
        return self.request("GET", "/api/result").body


class SignTest(unittest.TestCase):
    """Has a home and an app that is signed in."""

    def setUp(self):
        directory = tempfile.TemporaryDirectory(dir=_scratch.name)
        self.addCleanup(directory.cleanup)
        self.home = Home(directory.name)
        self.app = App()
        self.addCleanup(self.app.kill)
        self.home.env["VTOKEN_SOCKET"] = self.app.socket

    def start(self, *arguments, **options):
        """vtoken-sign as the desktop starts it, without a session yet. When the
        test is over it is told to end, and has to do that properly."""
        server = Server(self.home, *arguments, **options)
        self.addCleanup(self._end, server.process)
        return server

    def open(self, *arguments, **options):
        """The same, once the page has loaded."""
        return self.start(*arguments, **options).open_session()

    def _end(self, process):
        process.terminate()
        self.assertEqual(process.wait(30), 0)
