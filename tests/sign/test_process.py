# SPDX-License-Identifier: GPL-3.0-or-later
"""vtoken-sign as a process: how it starts, when it ends, what it leaves behind."""

import contextlib
import ctypes
import os
import pathlib
import re
import signal
import subprocess
import time
import unittest
import unittest.mock

import pdfs
from signserver import MODULE, PROGRAM, TESTS, Server, SignTest, wait_for


class StartTest(SignTest):
    def run_program(self, *arguments):
        """Returns when the program has ended and nobody holds its output."""
        return subprocess.run([PROGRAM, *arguments], env=self.home.env, stdin=subprocess.DEVNULL, capture_output=True,
                              text=True, timeout=20)

    def adopt_orphans(self):
        """Makes programs that detach from their parent children of this process."""
        PR_SET_CHILD_SUBREAPER = 36
        ctypes.CDLL(None).prctl(PR_SET_CHILD_SUBREAPER, 1)
        self.addCleanup(ctypes.CDLL(None).prctl, PR_SET_CHILD_SUBREAPER, 0)

    def children(self):
        return {int(pid) for pid in pathlib.Path(f"/proc/self/task/{os.getpid()}/children").read_text().split()}

    def test_print_url(self):
        self.adopt_orphans()
        self.app("stop")  # so that there is an app to be started, which must not hold the output either
        self.home.replace_program("vtoken", "sleep 5")
        before = self.children()
        result = self.run_program("--print-url", self.home.document(pdfs.document()))
        self.assertEqual((result.returncode, result.stderr), (0, ""))
        self.assertRegex(result.stdout, r"\Ahttp://127\.0\.0\.1:\d+/#[A-Za-z0-9_-]{43}\n\Z")
        self.assertFalse(self.home.opened.exists())

        server, = {pid for pid in self.children() - before
                   if pathlib.Path(f"/proc/{pid}/exe").resolve() == PROGRAM.resolve()}
        self.assertEqual(os.getsid(server), server)
        self.assertEqual({os.readlink(f"/proc/{server}/fd/{number}") for number in range(3)}, {"/dev/null"})
        os.kill(server, signal.SIGTERM)
        self.assertEqual(os.waitpid(server, 0)[1], 0)

    def test_nss_gets_copies_of_certificates(self):
        """Poppler would lend it memory that is gone soon, so it has to use our function."""
        report = subprocess.run([PROGRAM, "--version"], env=self.home.env | {"LD_DEBUG": "bindings", "LD_BIND_NOW": "1"},
                                capture_output=True, text=True, timeout=60).stderr
        users = {user: provider for user, provider in re.findall(
            r"binding file (\S+) \[0\] to (\S+) \[0\]: normal symbol `CERT_NewTempCertificate'", report)}
        poppler, = (user for user in users if "/libpoppler.so" in user)
        self.assertEqual(pathlib.Path(users[poppler]).name, "vtoken-sign")

    def test_nobody_reads_the_address(self):
        reader, writer = os.pipe()
        os.close(reader)
        self.addCleanup(os.close, writer)
        # The process that we wait for reports how the one behind it has ended.
        result = subprocess.run([PROGRAM, "--print-url"], env=self.home.env, stdin=subprocess.DEVNULL, stdout=writer,
                                timeout=20)
        self.assertEqual(result.returncode, 1)

    def test_failure_to_start(self):
        (self.home.path / "lib/vtoken" / MODULE.name).unlink()
        for arguments in ((), ("--print-url",)):
            with self.subTest(arguments):
                result = self.run_program(*arguments)
                self.assertEqual((result.returncode, result.stdout), (1, ""))
                self.assertIn(f"cannot load {self.home.path}/lib/vtoken/{MODULE.name}", result.stderr)

    def test_no_browser(self):
        (self.home.path / "bin/xdg-open").unlink()
        self.home.env["PATH"] = str(self.home.path / "bin")
        result = self.run_program()
        self.assertEqual(result.returncode, 1)
        self.assertIn("cannot open a browser", result.stderr)

    def test_log(self):
        """What happened is in the file of the app, but not whose documents these are."""
        del self.home.env["QT_FORCE_STDERR_LOGGING"]
        server = self.open(self.home.document(pdfs.document(), "Contract secret.pdf"))
        server.sign(reason="Motiv ascuns")
        self.assertEqual(server.outcome()["state"], "done")
        server.put_document(b"text", "Alt secret.pdf")
        server.put_document(pdfs.document())
        (self.home.path / "lib/vtoken" / MODULE.name).unlink()
        result = self.run_program()
        self.assertEqual(result.returncode, 1)
        self.assertIn("vtoken-sign: cannot load", result.stderr)  # also without a terminal

        path = self.home.path / ".local/state/vtoken/vtoken.log"
        self.assertEqual(path.stat().st_mode & 0o777, 0o600)
        log = path.read_text()
        for words in ("Poppler 2", "Document 1: ", "1 pages", "Signing document 1: ", "Signed: ", "opened: not-a-pdf",
                      "Failed: cannot load"):
            self.assertIn(words, log)
        for secret in ("ecret", "Motiv", "ranu", server.code):
            self.assertNotIn(secret, log)

    def test_usage(self):
        for arguments, status in ((["--help"], 0), (["--version"], 0), (["--nothing"], 2), (["a.pdf", "b.pdf"], 2)):
            with self.subTest(arguments):
                result = self.run_program(*arguments)
                self.assertEqual(result.returncode, status)
                self.assertTrue(result.stderr if status else result.stdout)


class AppImageTest(SignTest):
    """The program in an AppImage, which is mounted only as long as the program runs."""

    def setUp(self):
        super().setUp()
        mounted = self.home.path.resolve() / ".mount_vTOKEN"
        mounted.mkdir()
        (mounted / "usr").symlink_to(self.home.path)
        (mounted / "usr/bin/vtoken-sign").symlink_to(PROGRAM)
        self.mounted = str(mounted)
        # What its runtime sets.
        self.home.env |= {"APPDIR": self.mounted, "APPIMAGE": "/opt/vTOKEN.AppImage", "ARGV0": "vTOKEN.AppImage",
                          "OWD": "/", "VTOKEN_PREFIX": f"{self.mounted}/usr"}
        for name in ("vtoken", "xdg-open"):
            program = self.home.path / "bin" / name
            shebang, command = program.read_text().split("\n", 1)
            program.write_text(f'{shebang}\nenv -0 > "$0.new" && mv "$0.new" "$0.env"\n{command}')

    def environment_of(self, name):
        """What a program has been given that was started."""
        file = self.home.path / "bin" / f"{name}.env"
        wait_for(file.exists, f"the start of {name}")
        return dict(variable.split("=", 1) for variable in file.read_text().split("\0") if variable)

    def test_the_browser_lives_longer_and_the_app_needs_all_of_it(self):
        self.app("stop")
        with unittest.mock.patch("signserver.PROGRAM", TESTS.parent / "packaging/bundle/AppRun"):
            self.start("sign")
        app, browser = self.environment_of("vtoken"), self.environment_of("xdg-open")
        self.assertEqual(app["APPDIR"], self.mounted)
        self.assertIn(f"{self.mounted}/usr/share", app["XDG_DATA_DIRS"].split(":"))
        del browser["VTOKEN_PREFIX"]  # only tests have it
        self.assertEqual([name for name, value in browser.items() if self.mounted in value], [])
        self.assertEqual(browser.keys() & {"APPDIR", "APPIMAGE", "ARGV0", "OWD"}, set())
        self.assertEqual((browser["PATH"], browser["XDG_DATA_DIRS"]),
                         (self.home.env["PATH"], "/usr/local/share:/usr/share"))


class EndTest(SignTest):
    def signing(self):
        """A server that waits for a code."""
        server = self.open(self.home.document(pdfs.document()))
        self.app("on", "sign", "when-released")
        server.sign()
        wait_for(lambda: self.app("waiting") == "1", "the request for a signature")
        return server

    def test_goodbye(self):
        busy = self.signing()
        idle = self.open()
        for server in (busy, idle):
            self.assertEqual(server.request("POST", "/api/bye").status, 204)
        start = time.monotonic()
        self.assertEqual(idle.process.wait(30), 0)
        self.assertAlmostEqual(time.monotonic() - start, 15, delta=3)
        # The other one still waits, and then there is time to fetch the result.
        self.app("release")
        self.assertEqual(busy.outcome()["state"], "done")
        self.assertTrue(busy.result())

    def test_signals(self):
        for number in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP):
            with self.subTest(number):
                before = int(self.app("hang-ups"))
                server = self.signing()
                server.process.send_signal(number)
                self.assertEqual(server.process.wait(10), 0)
                wait_for(lambda: int(self.app("hang-ups")) == before + 1, "the end of the request")

    def test_nothing_is_left_behind(self):
        def files():
            return {path: path.is_file() and path.read_bytes() for path in self.home.path.rglob("*")
                    if path != self.home.opened and not path.is_relative_to(self.home.path / ".local")}
        before = files()
        server = Server(self.home).open_session()
        self.addCleanup(server.process.wait)
        self.addCleanup(server.process.kill)
        server.put_document(pdfs.document())
        server.sign()
        self.assertEqual(server.outcome()["state"], "done")
        # Not even while it runs, so it does not matter how it ends.
        self.assertEqual(files(), before)
        kept = [path for path in (self.home.path / ".local").rglob("*") if path.is_file()]
        self.assertEqual(kept, [self.home.path / ".local/state/vtoken/vtoken.log"])


class CertificateStoreTest(SignTest):
    def test_the_stores_of_browsers_stay_closed(self):
        stores = [self.home.path / directory for directory in (
            ".mozilla/firefox/a.default", ".config/mozilla/firefox/a.default", ".pki/nssdb", ".local/share/pki/nssdb")]
        for store in stores:
            store.mkdir(parents=True)
            subprocess.run(["certutil", "-N", "-d", f"sql:{store}", "--empty-password"], check=True)
        server = self.open(self.home.document(pdfs.document()))
        server.sign()
        server.put_document(server.outcome() and server.result())
        self.assertEqual([one["status"] for one in server.state["document"]["signatures"]], ["valid"])
        opened = []
        for link in pathlib.Path(f"/proc/{server.process.pid}/fd").iterdir():
            with contextlib.suppress(FileNotFoundError):  # the last connection is just being closed
                opened.append(os.readlink(link))
        self.assertEqual([path for path in opened if path.endswith(".db")], [])


if __name__ == "__main__":
    unittest.main()
