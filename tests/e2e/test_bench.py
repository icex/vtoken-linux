# SPDX-License-Identifier: GPL-3.0-or-later
"""The bench itself: whether its isolation holds, and whether its less obvious
tools say the truth. If these fail, no other result here means anything."""

import os
import pathlib
import signal
import socket
import subprocess

from bench import pdf
from bench.desktop import Desktop
from bench.home import wait_for
from bench.servers import HOLDER, WebSign
from bench.testcase import BenchTest
from bench.windows import ENABLED, FOCUSED, Windows


class ContainerTest(BenchTest):
    def test_the_real_desktop_is_out_of_reach(self):
        self.assertEqual(list(pathlib.Path("/run").iterdir()), [])  # where buses and displays are
        for name in (".pki", ".mozilla", ".config", ".local"):
            self.assertFalse((pathlib.Path.home() / name).exists(), name)
        with self.assertRaises(OSError):
            (pathlib.Path("/usr") / "vtoken-test").touch()

    def test_the_network_leads_nowhere(self):
        self.assertEqual([name for _, name in socket.if_nameindex()], ["lo", "net0"])
        with self.assertRaises(TimeoutError):
            socket.create_connection(("198.51.100.1", 443), timeout=1)

    def test_the_real_crash_handler_hears_of_no_crash(self):
        program = os.posix_spawn("/bin/sh", ["sh", "-c", "kill -SEGV $$"], os.environ)
        _, status = os.waitpid(program, 0)
        self.assertEqual(os.WTERMSIG(status), signal.SIGSEGV)
        self.assertFalse(os.WCOREDUMP(status))


class HomeTest(BenchTest):
    def test_a_program_that_crashes_does_not_go_unnoticed(self):
        program = self.home.start("crash", "sh", "-c", "kill -SEGV $$")
        wait_for(lambda: not program.is_running(), "the crash")
        with self.assertRaisesRegex(RuntimeError, "sh ended with status -11, see .*crash.log"):
            self.home.close()


class DesktopTest(BenchTest):
    def test_typing_into_a_dialog(self):
        self.require(pathlib.Path("/usr/bin/kdialog"))
        desktop = Desktop(self.home)
        windows = Windows(self.home.env)
        dialog = self.home.start("kdialog", "kdialog", "--inputbox", "Code:")
        # It has no objectNames of its own; Qt uses the class names then.
        field = windows.wait_for("QInputDialog", "QLineEdit")
        wait_for(lambda: field.has_state(FOCUSED), "the focus in the field")
        desktop.keyboard.type("1234567890")
        wait_for(lambda: field.content() == "1234567890", "the digits in the field")
        self.assertTrue(windows.find_text("OK").has_state(ENABLED))
        desktop.screenshot("dialog")
        desktop.keyboard.type("Return")
        windows.wait_until_gone("QInputDialog")
        self.assertIn("1234567890", dialog.log.read_text())


class PdfCheckTest(BenchTest):
    def setUp(self):
        super().setUp()
        self.pki = WebSign(self.home).pki

    def sign(self, certificate):
        """Signs the sample PDF with openssl, just far enough for the check."""
        room = 8192
        after = b" >>\n%%EOF\n"
        dictionary = b"<< /ByteRange [0 %010d %010d %010d] /Contents "
        start = len(pdf.sample() + dictionary % (0, 0, 0))
        before = pdf.sample() + dictionary % (start, start + room + 2, len(after))
        content = self.home.directory / "content"
        content.write_bytes(before + after)
        signature = subprocess.run(
            ["openssl", "cms", "-sign", "-binary", "-in", content, "-outform", "DER",
             "-signer", self.pki / f"{certificate}.pem", "-inkey", self.pki / f"{certificate}.key"],
            check=True, capture_output=True).stdout
        return before + b"<" + signature.hex().encode().ljust(room, b"0") + b">" + after

    def test_good_signature(self):
        self.assertIn(HOLDER, pdf.signer(self.sign("user"), self.pki / "ca.pem"))

    def test_bad_signatures(self):
        good = self.sign("user")
        for what, bad, reason in (
                ("unsigned", pdf.sample(), "0 signatures"),
                ("changed", good.replace(b"Contract", b"Contrast"), "content verify error"),
                ("extended", good + b"\n", "covers"),
                ("unknown issuer", self.sign("tls"), "issuer")):
            with self.subTest(what), self.assertRaisesRegex(ValueError, reason):
                pdf.signer(bad, self.pki / "ca.pem")
