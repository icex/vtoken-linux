#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Talks to vtoken-browser-host the way a browser does.

    test_host.py VTOKEN_BROWSER_HOST [UNITTEST_ARGUMENT...]
"""

import base64
import json
import os
import pathlib
import random
import re
import resource
import signal
import stat
import struct
import subprocess
import sys
import tempfile
import time
import unittest
import urllib.request

HERE = pathlib.Path(__file__).resolve().parent
HOST = None  # from the command line
ID = re.search(r'VTOKEN_EXTENSION_ID "(\w+)"',
               (HERE / "../../src/browser/host/extension_id.h").read_text()).group(1)
ORIGIN = f"chrome-extension://{ID}/"
MIB = 1024 * 1024
CHUNK = 512 * 1024
PDF = b"%PDF-1.7\n" + random.Random(1).randbytes(CHUNK + 1000)


def frame(message):
    data = message if isinstance(message, bytes) else json.dumps(message).encode()
    return struct.pack("=I", len(data)) + data


def data(content):
    return {"type": "data", "base64": base64.b64encode(content).decode()}


def transfer(content, name="x.pdf", size=None):
    yield {"type": "begin", "name": name, "size": len(content) if size is None else size}
    for start in range(0, len(content), CHUNK):
        yield data(content[start:start + CHUNK])
    yield {"type": "end"}


class HostTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory(prefix="vtoken-host-")
        self.addCleanup(directory.cleanup)
        self.tmp = pathlib.Path(directory.name)
        self.sign = self.tmp / "prefix/bin/vtoken-sign"
        self.sign.parent.mkdir(parents=True)
        self.sign.symlink_to(HERE / "standin-vtoken-sign")
        self.runtime = self.tmp / "run"
        self.runtime.mkdir(mode=0o700)
        self.process = None

    def start(self, *arguments, sign="", **options):
        """Starts a host; sign tells the stand-in how to misbehave."""
        environment = {"PATH": os.environ["PATH"], "HOME": str(self.tmp), "XDG_RUNTIME_DIR": str(self.runtime),
                       "VTOKEN_PREFIX": str(self.tmp / "prefix"), "STANDIN_SIGN": sign}
        environment |= {name: os.environ[name] for name in ("ASAN_OPTIONS", "UBSAN_OPTIONS") if name in os.environ}
        self.process = subprocess.Popen([HOST, *(arguments or [ORIGIN])], env=environment, stdin=subprocess.PIPE,
                                        stdout=subprocess.PIPE, stderr=subprocess.PIPE, **options)
        self.addCleanup(self.stop, self.process)

    def stop(self, process):
        process.kill()
        process.wait()
        for pipe in (process.stdin, process.stdout, process.stderr):
            pipe.close()

    def send(self, *messages):
        for message in messages:
            self.process.stdin.write(frame(message))
        self.process.stdin.flush()

    def receive(self):
        length, = struct.unpack("=I", self.process.stdout.read(4))
        return json.loads(self.process.stdout.read(length))

    def ask(self, *messages):
        self.send(*messages)
        return self.receive()

    def hang_up(self):
        """Ends the conversation; the host must have said nothing more."""
        self.process.stdin.close()
        self.assertEqual(self.process.stdout.read(), b"")
        return self.process.wait(10)

    def given(self, answer):
        """What the stand-in was started with, and the PDF as it read it."""
        self.assertEqual(answer["type"], "page", answer)
        self.assertRegex(answer["url"], r"^http://127\.0\.0\.1:\d+/#[\w-]{43}$")
        page = answer["url"].partition("#")[0]
        with urllib.request.urlopen(page + "arguments") as reply:
            arguments = json.load(reply)
        with urllib.request.urlopen(page + "document") as reply:
            document = reply.read()
        urllib.request.urlopen(page + "quit").close()
        return arguments, document

    def temporary_files(self):
        directory = self.runtime / "vtoken"
        return sorted(directory.iterdir()) if directory.exists() else []

    def assertError(self, answer, code):
        self.assertEqual(answer, {"type": "error", "error": code})
        self.assertEqual(self.temporary_files(), [])


class Origin(HostTest):
    def test_only_our_extension(self):
        for arguments in (["chrome-extension://" + "a" * 32 + "/"], [ORIGIN + "x"], ["https://example.com/"], [""]):
            with self.subTest(arguments):
                self.start(*arguments)
                output, errors = self.process.communicate(frame({"type": "open"}), timeout=10)
                self.assertEqual((output, self.process.returncode), (b"", 2))
                self.assertIn(b"for the vTOKEN extension only", errors)


class Framing(HostTest):
    def test_message_in_pieces(self):
        self.start()
        for byte in frame({"type": "open"}):
            self.process.stdin.write(bytes([byte]))
            self.process.stdin.flush()
        self.given(self.receive())
        self.assertEqual(self.hang_up(), 0)

    def test_message_too_long(self):
        self.start()
        self.process.stdin.write(struct.pack("=I", MIB + 1))
        self.process.stdin.flush()
        self.assertError(self.receive(), "bad-message")
        self.assertEqual(self.process.wait(10), 1)

    def test_hang_up_within_a_message(self):
        for sent in (b"", b"\x10\x00", struct.pack("=I", 100) + b'{"type":"open"'):
            with self.subTest(sent):
                self.start()
                self.process.stdin.write(sent)
                self.assertEqual(self.hang_up(), 0)

    def test_nonsense(self):
        self.start()
        for message in (b"", b"\xff\xfe", b"[1,2]", b"{", {"type": 7}, {"type": "sign"}, {"no": "type"}):
            with self.subTest(message):
                self.assertError(self.ask(message), "bad-message")
        self.given(self.ask({"type": "open"}))


class Pages(HostTest):
    def test_empty_page(self):
        self.start()
        self.assertEqual(self.given(self.ask({"type": "open"})), (["--print-url"], b""))
        self.assertEqual(self.hang_up(), 0)

    def test_pdf(self):
        self.start()
        arguments, document = self.given(self.ask(*transfer(PDF, "Declarație 112.pdf")))
        self.assertEqual(arguments[:-1], ["--print-url", "--take", "--name", "Declarație 112.pdf"])
        begin, *rest = transfer(PDF)
        arguments, _ = self.given(self.ask(begin | {"refetched": True}, *rest))
        self.assertEqual(arguments[:-1], ["--print-url", "--refetched", "--take", "--name", "x.pdf"])
        self.assertEqual(pathlib.Path(arguments[-1]).parent, self.runtime / "vtoken")
        self.assertEqual(document, PDF)
        # Again, to see that nothing of the first is left.
        self.assertEqual(self.given(self.ask(*transfer(PDF[:100])))[1], PDF[:100])
        self.assertEqual(self.hang_up(), 0)
        self.assertEqual(self.temporary_files(), [])

    def test_temporary_file_is_private(self):
        self.sign.unlink()
        self.sign.write_text('#!/bin/sh\nstat -c %a "$5" "${5%/*}" >&2\n')
        self.sign.chmod(0o755)
        self.start()
        self.assertError(self.ask(*transfer(PDF)), "cannot-start")
        self.process.stdin.close()
        self.assertEqual(self.process.stderr.read(), b"600\n700\n")

    def test_largest_pdf(self):
        content = b"%PDF-1.7\n" + bytes(200 * MIB - 9)
        self.start()
        document = self.given(self.ask(*transfer(content)))[1]
        self.assertTrue(document == content)

    def test_names(self):
        self.start()
        for name, passed_on in {
            "../../.bashrc": ".bashrc",
            "/etc/contract.pdf": "contract.pdf",
            "C:\\Users\\Ana\\act.PDF": "act.PDF",
            "a\nb\tc.pdf": "a b c.pdf",
            "x\u202efdp.exe\x00\x1b[1m\u200b.pdf": "xfdp.exe[1m.pdf",
            "- --take": "take",
            "": "document.pdf",
            "/": "document.pdf",
            "..": "document.pdf",
            " \u202e ": "document.pdf",
            "smile \U0001f600.pdf": "smile \U0001f600.pdf",
            "ț" * 300 + ".pdf": "ț" * 98 + ".pdf",
            "\U0001f600" * 300: "\U0001f600" * 50,
        }.items():
            with self.subTest(name):
                arguments = self.given(self.ask(*transfer(b"%PDF-1.7", name)))[0]
                self.assertEqual(arguments[2:4], ["--name", passed_on])


class BadTransfers(HostTest):
    def test_protocol(self):
        begin, chunk, end = transfer(b"%PDF-1.7")
        self.start()
        for label, *messages in (
            ("end only", end),
            ("data only", chunk),
            ("begin twice", begin, begin),
            ("open in between", begin, {"type": "open"}),
            ("too little", begin, data(b"%PDF"), end),
            ("too much", begin, chunk, data(b"!")),
            ("not base64", begin, {"type": "data", "base64": "JVBERi0xLjc=?"}),
            ("no base64", begin, {"type": "data"}, end),
            ("no size", {"type": "begin", "name": "x.pdf"}),
            ("negative size", begin | {"size": -1}),
            ("fractional size", begin | {"size": 8.5}),
            ("size as text", begin | {"size": "8"}),
            ("no name", {"type": "begin", "size": 8}),
        ):
            with self.subTest(label):
                self.assertError(self.ask(*messages), "bad-message")
                self.given(self.ask(begin, chunk, end))

    def test_not_a_pdf(self):
        self.start()
        for content in (b"", b"<!DOCTYPE html>Log in", b" " * 1020 + b"%PDF-1.7"):
            with self.subTest(content[:20]):
                self.assertError(self.ask(*transfer(content)), "not-a-pdf")
        self.given(self.ask(*transfer(b" " * 1019 + b"%PDF-1.7")))

    def test_too_large(self):
        self.start()
        self.assertError(self.ask(*transfer(PDF, size=200 * MIB + 1)), "too-large")
        self.given(self.ask({"type": "open"}))


class LocalFiles(HostTest):
    def path(self, name, content=b"%PDF-1.7"):
        path = self.tmp / name
        path.write_bytes(content)
        return path

    def test_pdf(self):
        path = self.path("scan ț 1%.pdf")
        link = self.tmp / "link.pdf"
        link.symlink_to(path)
        self.start()
        for name in (path, link):
            arguments, document = self.given(self.ask({"type": "file", "path": str(name)}))
            self.assertEqual((arguments, document), (["--print-url", str(name)], b"%PDF-1.7"))
        self.assertTrue(path.exists())

    def test_refused(self):
        os.mkfifo(self.tmp / "fifo.pdf")
        secret = self.path("secret.pdf")
        secret.chmod(0)
        large = self.path("large.pdf")
        os.truncate(large, 200 * MIB + 1)
        self.start()
        for path, code in {
            "x.pdf": "bad-message",
            "": "bad-message",
            None: "bad-message",
            self.tmp / "missing.pdf": "unreadable",
            secret: "unreadable",
            f"{large}\0.txt": "bad-message",
            self.tmp: "not-a-pdf",
            self.tmp / "fifo.pdf": "not-a-pdf",
            self.path("page.pdf", b"<html>"): "not-a-pdf",
            large: "too-large",
        }.items():
            with self.subTest(path):
                self.assertError(self.ask({"type": "file", "path": path and str(path)}), code)


class SigningPage(HostTest):
    """vtoken-sign does not do what it should."""

    def test_no_address(self):
        for sign in ("fail", "Hello", "http://127.0.0.1:80/", "http://127.0.0.1:99999/#x", "http://127.0.0.1/#x",
                     "http://127.0.0.1:80/#x\nhttp://127.0.0.1:80/#x", "http://127.0.0.1:80/#x y", "x" * 5000,
                     "https://127.0.0.1:80/#x", "http://127.0.0.1:80@example.com/#x", "http://example.com:80/#x"):
            with self.subTest(sign[:60]):
                self.start(sign=sign)
                self.assertError(self.ask({"type": "open"}), "cannot-start")
                self.assertError(self.ask(*transfer(PDF)), "cannot-start")
                self.assertEqual(self.hang_up(), 0)

    def test_not_installed(self):
        self.sign.unlink()
        self.start()
        self.assertError(self.ask(*transfer(PDF)), "cannot-start")
        self.process.stdin.close()
        self.assertIn(f"{self.sign}: ", self.process.stderr.read().decode())

    def test_no_runtime_directory(self):
        self.runtime.chmod(0o500)
        self.start()
        self.assertError(self.ask(*transfer(PDF)), "cannot-start")

    def test_disk_full(self):
        # The limit makes write() fail in the middle, provided its signal is
        # ignored, as Python does for itself.
        self.start(restore_signals=False,
                   preexec_fn=lambda: resource.setrlimit(resource.RLIMIT_FSIZE, (MIB, MIB)))
        self.assertError(self.ask(*transfer(PDF * 20)), "cannot-start")


class BrowserGone(HostTest):
    def test_during_transfer(self):
        self.start()
        self.send(*list(transfer(PDF * 5))[:-1])
        self.assertEqual(self.hang_up(), 0)
        self.assertEqual(self.temporary_files(), [])

    def test_before_the_answer(self):
        self.start(sign="fail")
        self.process.stdout.close()
        self.send(*transfer(PDF))
        self.assertEqual(self.process.wait(10), 0)
        self.assertEqual(self.temporary_files(), [])

    def test_while_waiting_for_vtoken_sign(self):
        self.start(sign="hang")
        self.send(*transfer(PDF))
        deadline = time.monotonic() + 10
        while not self.temporary_files() and time.monotonic() < deadline:
            time.sleep(0.02)
        self.assertEqual([stat.filemode(file.stat().st_mode) for file in self.temporary_files()], ["-rw-------"])
        self.process.stdin.close()
        self.assertEqual(self.process.wait(2), 0)
        self.assertEqual(self.temporary_files(), [])

    def test_killed(self):
        # Browsers kill a host that has not ended two seconds after they closed
        # its pipes. The file has no name yet, so nothing stays behind.
        self.start()
        self.send(*list(transfer(PDF * 5))[:-1])
        self.assertEqual(self.temporary_files(), [])
        self.process.send_signal(signal.SIGKILL)
        self.process.wait(10)
        self.assertEqual(self.temporary_files(), [])


if __name__ == "__main__":
    HOST = os.path.abspath(sys.argv.pop(1))
    unittest.main(verbosity=2)
