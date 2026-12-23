# SPDX-License-Identifier: GPL-3.0-or-later
"""Signing a PDF in Brave, from the file on the disk to the signed copy among
the downloads. openssl judges the result."""

import socket
import subprocess
import urllib.parse

from bench import pdf
from bench.app import CODE, HeadlessApp
from bench.brave import Brave
from bench.home import wait_for
from bench.places import MODULE, STAGE
from bench.servers import HOLDER, WebSign
from bench.testcase import BenchTest

VTOKEN_SIGN = STAGE / "bin/vtoken-sign"


class PdfSigningTest(BenchTest):
    def test_from_the_file_to_the_download(self):
        self.require(Brave.PROGRAM, VTOKEN_SIGN, MODULE, HeadlessApp.PROGRAM)
        websign = WebSign(self.home)
        app = HeadlessApp(self.home, websign, "--code", CODE)
        document = self.home.path / "contract.pdf"
        document.write_bytes(pdf.sample())
        address = subprocess.run([VTOKEN_SIGN, "--print-url", document], env=self.home.env, check=True,
                                 stdout=subprocess.PIPE, text=True, timeout=20).stdout.strip()

        browser = Brave(self.home)
        self.addCleanup(browser.close)
        page = browser.new_tab()
        page.open(address)
        sign = "document.getElementById('next-step')"
        wait_for(lambda: page.run(f"{sign}.offsetParent !== null && !{sign}.disabled"), "the button for signing")
        page.run(f"{sign}.click()")
        app.events.wait_for("delivered", document="contract.pdf")
        download, = wait_for(lambda: list(browser.downloads.glob("*.pdf")), "the signed copy")

        self.assertIn(HOLDER, pdf.signer(download.read_bytes(), websign.pki / "ca.pem"))
        self.assertEqual(document.read_bytes(), pdf.sample())
        self.assertEqual(websign.count("signatures"), 1)
        self.assertEqual(websign.violations(), [])

        page.close()
        wait_for(lambda: not is_served(address), "vtoken-sign to end after its page", timeout=30)


def is_served(address):
    parts = urllib.parse.urlsplit(address)
    try:
        socket.create_connection((parts.hostname, parts.port)).close()
        return True
    except ConnectionRefusedError:
        return False
