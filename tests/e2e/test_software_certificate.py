# SPDX-License-Identifier: GPL-3.0-or-later
"""Logging in to ANAF with an ordinary certificate that is stored in the browser.

Nothing of this project is involved. These tests show that the simulator and
the bench work, and what the browsers do by themselves.
"""

import json

from bench.brave import Brave
from bench.desktop import Desktop
from bench.firefox import Firefox
from bench.servers import HOLDER, Anaf, WebSign
from bench.testcase import BenchTest
from bench.windows import Windows


class SoftwareCertificateTest(BenchTest):
    def prepare(self, browser):
        self.pki = WebSign(self.home).pki
        self.database = browser.database(self.home)
        self.database.trust_server_ca(self.pki / "tls-ca.pem")

    def import_certificate(self):
        self.database.import_key(self.pki / "user.pem", self.pki / "user.key")


class HeadlessLogins:
    """The same tests for both browsers."""

    def setUp(self):
        self.require(self.browser_type.PROGRAM)
        super().setUp()

    def visit(self, *, with_certificate=True, **anaf_options):
        """Starts the browser and opens ANAF's page."""
        self.prepare(self.browser_type)
        if with_certificate:
            self.import_certificate()
        self.anaf = Anaf(self.home, self.pki, **anaf_options)
        self.start_browser()
        self.tab.open(self.anaf.page)

    def start_browser(self):
        self.browser = self.browser_type(self.home)
        self.addCleanup(self.browser.close)
        self.tab = self.browser.new_tab()

    def test_login_with_pkcs1_signature(self):
        self.visit()
        self.assertIn(HOLDER, json.loads(self.tab.text())["subject"])
        self.assertEqual(self.anaf.signatures(), ["rsa_pkcs1_sha256"])

    def test_login_over_tls13_with_pss_signature(self):
        self.visit(tls13=True)
        self.assertIn(HOLDER, json.loads(self.tab.text())["subject"])
        self.assertEqual(self.anaf.signatures(), ["rsa_pss_rsae_sha256"])

    # When none fits, the browser tells the user nothing and goes on without a
    # certificate. All there is to see is ANAF's refusal.

    def test_no_fitting_certificate(self):
        self.visit(client_ca="tls-ca.pem")
        self.assert_refused()

    def test_no_fitting_certificate_over_tls13(self):
        self.visit(client_ca="tls-ca.pem", tls13=True)
        self.assert_refused()

    def assert_refused(self):
        self.assertTrue(self.tab.address().endswith("/vdesk/hangup.php3"), self.tab.address())
        self.assertEqual(self.anaf.signatures(), [])


class BraveTest(HeadlessLogins, SoftwareCertificateTest):
    browser_type = Brave

    def test_certificate_that_comes_after_the_first_visit(self):
        """Until it is restarted, Brave remembers that a site got none."""
        self.visit(with_certificate=False)
        self.assert_refused()
        self.import_certificate()
        self.tab.open(self.anaf.page)
        self.assert_refused()
        self.browser.close()
        self.start_browser()
        self.tab.open(self.anaf.page)
        self.assertEqual(self.anaf.signatures(), ["rsa_pkcs1_sha256"])


class FirefoxTest(HeadlessLogins, SoftwareCertificateTest):
    browser_type = Firefox

    def test_certificate_that_comes_after_the_first_visit(self):
        self.visit(with_certificate=False)
        self.assert_refused()
        self.import_certificate()
        self.tab.open(self.anaf.page)
        self.assertEqual(self.anaf.signatures(), ["rsa_pkcs1_sha256"])


class BraveWindowTest(SoftwareCertificateTest):
    def test_choosing_the_certificate_in_the_real_dialog(self):
        self.require(Brave.PROGRAM)
        self.prepare(Brave)
        self.import_certificate()
        desktop = Desktop(self.home)
        windows = Windows(self.home.env)
        anaf = Anaf(self.home, self.pki)
        browser = Brave(self.home, visible=True)
        self.addCleanup(browser.close)
        tab = browser.new_tab()
        login = self.in_background(tab.open, anaf.page)
        windows.wait_for_text("Select a certificate")
        self.assertTrue(windows.find_text(HOLDER))
        desktop.screenshot("chooser")
        desktop.keyboard.type("Return")
        login.result()
        desktop.screenshot("logged-in")
        self.assertIn(HOLDER, tab.text())
