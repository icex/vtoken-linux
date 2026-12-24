#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Runs the core as a process of its own, against the webSIGN mock.

    test_headless.py PATH/TO/vtoken-headless PATH/TO/core-fakeprogram

Knows the protocol from src/common/vtoken_ipc.h and nothing of the C++ code, so
it also notices what the other tests of the core would get wrong together with
it. And it looks for secrets in everything that the process leaves behind.
"""

import hashlib
import json
import os
import pathlib
import queue
import re
import shutil
import signal
import socket
import ssl
import struct
import subprocess
import sys
import tempfile
import threading
import time
import unittest
import urllib.request

from cryptography import x509
from cryptography.hazmat.primitives import hashes
from cryptography.hazmat.primitives.asymmetric import padding

MOCK = pathlib.Path(__file__).parent.parent / "mock" / "websign_mock.py"
HEADLESS = None  # from the command line
SIGNING_PAGE = None  # a program that the app takes for vtoken-sign, because of its name

MAGIC, VERSION, RESPONSE = 0x56544B31, 1, 0x8000
STATUS, LIST, SIGN = 1, 2, 3
OK, PROTOCOL, NO_TOKEN, CANCELLED = 0, 1, 2, 5
RSA_PKCS, RSA_PSS = 1, 2
SHA256 = 2
SHA256_PREFIX = bytes.fromhex("3031300d060960864801650304020105000420")
PATIENCE = 20

DOCUMENT = "Contract de închiriere Popescu.pdf"
CODE = "471193"


class Reader:
    def __init__(self, payload):
        self.rest = payload

    def take(self, size):
        assert size <= len(self.rest), "the payload ends too early"
        taken, self.rest = self.rest[:size], self.rest[size:]
        return taken

    def number(self):
        return struct.unpack(">I", self.take(4))[0]

    def blob(self):
        return self.take(self.number())


def frame(kind, payload):
    return struct.pack(">IHHII", MAGIC, VERSION, kind, 0, len(payload)) + payload


class Client:
    """One request to the app."""

    def __init__(self, path, kind, payload=b""):
        self.kind = kind
        self.socket = socket.socket(socket.AF_UNIX)
        self.socket.settimeout(PATIENCE)
        self.socket.connect(str(path))
        self.socket.sendall(frame(kind, payload))

    def receive(self):
        received = b""
        while data := self.socket.recv(65536):
            received += data
        self.socket.close()
        return received

    def answer(self):
        """Status and payload."""
        received = self.receive()
        magic, version, kind, status, length = struct.unpack(">IHHII", received[:16])
        assert (magic, version, kind) == (MAGIC, VERSION, self.kind | RESPONSE)
        assert length == len(received) - 16
        assert status == OK or length == 0
        return status, received[16:]

    def hang_up(self):
        self.socket.close()


class SigningPage(Client):
    """The same from another process, each time a new one."""

    def __init__(self, path, kind, payload=b""):
        self.kind = kind
        self.process = subprocess.Popen([SIGNING_PAGE, path], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        with self.process.stdin as requests:
            requests.write(frame(kind, payload))

    def receive(self):
        return self.process.communicate(timeout=PATIENCE)[0]


def blob(data):
    return struct.pack(">I", len(data)) + data


class Mock:
    def __init__(self, directory):
        self.pki = pathlib.Path(directory)
        self.process = subprocess.Popen([sys.executable, MOCK, "--pki", directory],
                                        stdout=subprocess.PIPE, text=True)
        self.root = json.loads(self.process.stdout.readline())["root"]
        self.tls = ssl.create_default_context(cafile=self.pki / "tls-ca.pem")

    def call(self, name, body=None, method="POST"):
        data = json.dumps(body or {}).encode() if method == "POST" else None
        request = urllib.request.Request(f"{self.root}/_test/{name}", data=data, method=method)
        with urllib.request.urlopen(request, context=self.tls) as reply:
            return json.loads(reply.read())

    def stop(self):
        self.process.terminate()
        self.process.wait()
        self.process.stdout.close()


class Headless:
    """vtoken-headless in a home of its own."""

    def __init__(self, home, *options):
        self.home = pathlib.Path(home)
        directories = {name: self.home / name for name in ("config", "data", "state", "cache", "runtime")}
        for directory in directories.values():
            directory.mkdir(mode=0o700, exist_ok=True)
        environment = {f"XDG_{name.upper()}_{'DIR' if name == 'runtime' else 'HOME'}": str(directory)
                       for name, directory in directories.items()}
        environment |= {name: os.environ[name] for name in ("PATH", "ASAN_OPTIONS", "UBSAN_OPTIONS", "LSAN_OPTIONS")
                        if name in os.environ}
        self.path = self.home / "runtime/vtoken/agent.sock"
        self.errors = open(self.home / "stderr", "ab")
        self.process = subprocess.Popen([HEADLESS, *options], stdout=subprocess.PIPE, stderr=self.errors,
                                        env={"HOME": str(self.home), "LC_ALL": "C.UTF-8", **environment})
        self.events = queue.Queue()
        self.output = b""
        self.reader = threading.Thread(target=self.read)
        self.reader.start()

    def read(self):
        for line in self.process.stdout:
            self.output += line
            self.events.put(json.loads(line))

    def wait(self, event, **fields):
        """Skips events until this one. A dictionary with it."""
        deadline = time.monotonic() + PATIENCE
        while True:
            try:
                found = self.events.get(timeout=max(0, deadline - time.monotonic()))
            except queue.Empty:
                raise AssertionError(f"no {event} {fields} in:\n{self.output.decode()}") from None
            if found["event"] == event and fields.items() <= found.items():
                return found

    def request(self, kind, payload=b""):
        return Client(self.path, kind, payload)

    def certificates(self):
        """The holders' certificates by label, and the generation."""
        status, payload = self.request(LIST).answer()
        assert status == OK, status
        reader = Reader(payload)
        generation = reader.number()
        found = {}
        for _ in range(reader.number()):
            key_id, kind, label, der = reader.blob(), reader.number(), reader.blob().decode(), reader.blob()
            for _ in range(7):
                reader.blob()
            if kind == 1:
                found[label] = (key_id, x509.load_der_x509_certificate(der))
        assert not reader.rest
        return found, generation

    def sign(self, key_id, digest, *, pss=False, client=Client):
        numbers = (RSA_PSS, SHA256, SHA256, 32) if pss else (RSA_PKCS, 0, 0, 0)
        data = digest if pss else SHA256_PREFIX + digest
        payload = blob(key_id) + struct.pack(">4I", *numbers) + blob(data) + blob(DOCUMENT.encode())
        return client(self.path, SIGN, payload)

    def stop(self, how=signal.SIGTERM):
        """Exit status."""
        if self.process.poll() is None:
            self.process.send_signal(how)
        status = self.process.wait(PATIENCE)
        self.reader.join()
        self.process.stdout.close()
        self.errors.close()
        return status


class HeadlessTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.pki = tempfile.TemporaryDirectory(prefix="vt-")
        cls.mock = Mock(cls.pki.name)

    @classmethod
    def tearDownClass(cls):
        cls.mock.stop()
        cls.pki.cleanup()

    def setUp(self):
        self.mock.call("reset")
        self.mock.call("config", {"code": CODE, "reuse_code": True})
        directory = tempfile.TemporaryDirectory(prefix="vt-")
        self.addCleanup(directory.cleanup)
        self.home = pathlib.Path(directory.name)
        (self.home / "config").mkdir(mode=0o700)
        (self.home / "config/vtokenrc").write_text(
            f"[Server]\nRootUrl={self.mock.root}\nCaFile={self.mock.pki}/tls-ca.pem\n")

    def tearDown(self):
        violations = [entry["violation"] for entry in self.mock.call("log", method="GET") if entry["violation"]]
        self.assertEqual(violations, [])

    def start(self, *options):
        app = Headless(self.home, *options)
        self.addCleanup(lambda: app.process.poll() is None and app.stop(signal.SIGKILL))
        return app

    def start_signed_in(self, *options):
        app = self.start("--sign-in", "--approve", self.mock.root + "/_test/approve", *options)
        app.wait("login", phase="SignedIn")
        return app

    def assert_signed(self, client, certificate, message, how):
        status, payload = client.answer()
        self.assertEqual(status, OK)
        reader = Reader(payload)
        signature = reader.blob()
        self.assertEqual(reader.rest, b"")
        certificate.public_key().verify(signature, message, how, hashes.SHA256())

    def test_everything(self):
        app = self.start("--sign-in", "--code", "999999", "--code", CODE)
        app.wait("open-url")
        user_code = self.mock.call("state", method="GET")["pending"][0]
        self.mock.call("approve")
        app.wait("login", phase="SignedIn")
        certificates, generation = app.certificates()
        (label, (key_id, certificate)), = certificates.items()
        self.assertEqual(label, "Ștefan Țăranu-Test")
        self.assertEqual(app.request(STATUS).answer(), (OK, struct.pack(">II", 1, generation)))

        message = b"what a server or a document wants signed"
        digest = hashlib.sha256(message).digest()
        client = app.sign(key_id, digest, client=SigningPage)
        prompt = app.wait("prompt", phase="EnterCode", requester="vTOKEN")
        self.assertEqual((prompt["document"], prompt["certificate"], prompt["attemptsLeft"]), (DOCUMENT, label, 3))
        app.wait("prompt", phase="EnterCode", problem="WrongCode", attemptsLeft=2)
        self.assert_signed(client, certificate, message, padding.PKCS1v15())
        app.wait("delivered", document=DOCUMENT)
        pss = padding.PSS(padding.MGF1(hashes.SHA256()), 32)
        self.assert_signed(app.sign(key_id, digest, pss=True), certificate, message, pss)
        app.wait("delivered", document="")  # what this program says does not count

        modes = {str(path.relative_to(self.home)): path.stat().st_mode & 0o777
                 for path in sorted(self.home.rglob("*")) if "vtoken" in str(path) and "issuers/" not in str(path)}
        self.assertEqual(modes, {
            "cache/vtoken": 0o700, "cache/vtoken/issuers": modes["cache/vtoken/issuers"],
            "config/vtokenrc": modes["config/vtokenrc"],
            "data/vtoken": 0o700, "data/vtoken/certificates.json": 0o600,
            "runtime/vtoken": 0o700, "runtime/vtoken/agent.sock": 0o600,
            "state/vtoken": 0o700, "state/vtoken/vtoken.log": 0o600,
        })
        self.assertEqual(app.stop(), 0)
        self.assertFalse(app.path.exists())
        self.assert_no_secrets(app, user_code)

    def assert_no_secrets(self, app, user_code):
        log = (self.home / "state/vtoken/vtoken.log").read_text()
        self.assertIn("api/paperlessfilessign/authorize: 200", log)  # it is the log of what happened
        secrets = [CODE, "999999", user_code, "eyJ", "MII", "ranu", "Popescu", DOCUMENT,
                   "[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-", "[0-9a-fA-F]{24}", "[A-Za-z0-9+/_-]{40}"]
        for name, text in {"log": log, "stderr": (self.home / "stderr").read_text()}.items():
            for secret in secrets:
                self.assertIsNone(re.search(secret, text), f"{secret} in the {name}:\n{text}")
        for secret in (CODE, "999999", "eyJ"):
            self.assertNotIn(secret, app.output.decode())

    def test_crash(self):
        app = self.start_signed_in()
        before = app.certificates()
        app.stop(signal.SIGKILL)
        self.assertTrue(app.path.exists())

        # The certificates are still there. Signing with them takes a sign-in.
        app = self.start("--approve", self.mock.root + "/_test/approve", "--code", CODE)
        app.wait("ready")
        self.assertEqual(app.certificates(), before)
        key_id, certificate = before[0].popitem()[1]
        client = app.sign(key_id, hashlib.sha256(b"after the crash").digest())
        app.wait("sign-in-needed", mustRetry=False)
        app.wait("login", phase="SignedIn")
        self.assert_signed(client, certificate, b"after the crash", padding.PKCS1v15())
        self.assertEqual(app.stop(), 0)

    def test_second_instance(self):
        first = self.start()
        first.wait("ready")
        second = self.start()
        self.assertEqual(second.process.wait(PATIENCE), 1)
        self.assertIn("another vTOKEN is running", (self.home / "stderr").read_text())
        self.assertEqual(first.request(STATUS).answer(), (OK, bytes(8)))
        self.assertEqual(first.request(LIST).answer(), (NO_TOKEN, b""))
        self.assertEqual(first.stop(), 0)

    def test_refuse(self):
        app = self.start_signed_in("--refuse", "--delay", "300")
        key_id, _ = app.certificates()[0].popitem()[1]
        client = app.sign(key_id, bytes(32))
        prompt = app.wait("prompt", phase="EnterCode")
        asked = time.monotonic()
        app.wait("prompt-closed", id=prompt["id"])
        self.assertGreater(time.monotonic() - asked, 0.25)
        self.assertEqual(client.answer(), (CANCELLED, b""))
        # This is no browser, so nobody but the user can have asked again.
        client = app.sign(key_id, bytes(32))
        app.wait("prompt", phase="EnterCode", id=prompt["id"] + 1)
        self.assertEqual(client.answer(), (CANCELLED, b""))
        self.assertEqual(app.stop(), 0)

    def test_log_about_programs(self):
        """It says what is new about this one, and not how often it asks."""
        app = self.start_signed_in("--code", CODE)

        def ask():
            for _ in range(3):
                self.assertEqual(app.request(STATUS).answer()[0], OK)
                found = app.certificates()
            return found

        certificates, before = ask()
        self.mock.call("config", {"certificates": ["user", "other"]})
        self.mock.call("expire")
        (key_id, _), = certificates.values()
        self.assertEqual(app.sign(key_id, bytes(32)).answer()[0], OK)  # after another sign-in
        _, after = ask()
        self.assertEqual(app.stop(), 0)

        me = f"{pathlib.Path('/proc/self/exe').resolve().name}, process {os.getpid()}"
        log = (self.home / "state/vtoken/vtoken.log").read_text()
        self.assertEqual(re.findall(f" vtoken.core: {me}: (.*)", log), [
            "has loaded the module",
            f"read 2 certificates, generation {before:08x}",
            f"read 3 certificates, generation {after:08x}",
        ])

    def test_flood(self):
        """Nobody can fill the log, and so push out of it what happened before."""
        app = self.start_signed_in()
        key_id, _ = app.certificates()[0].popitem()[1]
        for _ in range(30):
            self.assertEqual(SigningPage(app.path, LIST).answer()[0], OK)
            for kind, payload in ((STATUS, b"?"), (SIGN, b"?"), (99, b"")):
                self.assertEqual(app.request(kind, payload).answer(), (PROTOCOL, b""))
            app.sign(key_id, bytes(32)).hang_up()
        self.assertEqual(app.request(STATUS).answer()[0], OK)
        self.assertEqual(app.stop(), 0)

        log = (self.home / "state/vtoken/vtoken.log").read_text()
        for line in (" vTOKEN, process [0-9]+: ", "Refused a request of process ", "Request [0-9]+ by "):
            with self.subTest(line):
                self.assertIn(len(re.findall(line, log)), range(1, 14))

    def test_exit_and_hanging_up(self):
        app = self.start_signed_in()
        key_id, _ = app.certificates()[0].popitem()[1]
        impatient = app.sign(key_id, bytes(32))
        first = app.wait("prompt", phase="EnterCode")
        waiting = [app.sign(key_id, bytes(32)) for _ in range(3)]
        app.wait("prompt", id=first["id"], waiting=3)
        impatient.hang_up()
        app.wait("prompt", phase="EnterCode", id=first["id"] + 1, waiting=2)
        self.assertEqual(app.stop(), 0)
        for client in waiting:
            self.assertEqual(client.answer(), (CANCELLED, b""))

    def test_failed_sign_in(self):
        app = self.start_signed_in()
        key_id, _ = app.certificates()[0].popitem()[1]
        app.stop()
        app = self.start("--approve", self.mock.root + "/_test/deny")
        app.wait("ready")
        client = app.sign(key_id, bytes(32))
        app.wait("login", phase="Failed", problem="SignInFailed")
        self.assertEqual(client.answer(), (CANCELLED, b""))
        self.assertEqual(app.stop(), 0)


if __name__ == "__main__":
    HEADLESS, fake_program = sys.argv.pop(1), sys.argv.pop(1)
    with tempfile.TemporaryDirectory(prefix="vt-") as programs:
        SIGNING_PAGE = shutil.copy(fake_program, pathlib.Path(programs, "vtoken-sign"))
        unittest.main()
