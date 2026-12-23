# SPDX-License-Identifier: GPL-3.0-or-later
"""The whole way, as somebody who has just installed the app goes it: with the
real windows of app and browser, on a desktop, typing on a keyboard."""

import itertools
import time

from bench.app import CODE, VTOKEN, configure
from bench.brave import Brave
from bench.desktop import Desktop
from bench.home import wait_for
from bench.remote import PageError
from bench.servers import HOLDER, Anaf, WebSign
from bench.testcase import BenchTest
from bench.windows import FOCUSED, Windows


class WholeWayTest(BenchTest):
    def setUp(self):
        self.require(Brave.PROGRAM, VTOKEN)
        self.require_module()
        super().setUp()
        self.websign = WebSign(self.home)
        self.anaf = Anaf(self.home, self.websign.pki)
        Brave.database(self.home).trust_server_ca(self.websign.pki / "tls-ca.pem")
        self.desktop = Desktop(self.home)
        self.windows = Windows(self.home.env)
        self.screenshot_numbers = itertools.count(1)
        configure(self.home, self.websign)
        self.home.start("vtoken", VTOKEN)

        self.connect_browser()
        self.browser = Brave(self.home, visible=True)
        self.addCleanup(self.browser.close)
        self.browser.become_default()
        self.sign_in()

    def tearDown(self):
        self.assertEqual(self.websign.violations(), [])

    def take_screenshot(self, name):
        self.desktop.screenshot(f"{next(self.screenshot_numbers)}-{name}")

    def connect_browser(self):
        self.windows.wait_for("loginWindow", "panelButton").press()
        self.windows.wait_for("browsersDialog", "connect:chromium").press()
        self.windows.wait_for("browsersDialog", "disconnect:chromium")
        self.take_screenshot("connected")
        self.windows.find("browsersDialog", "closeButton").press()
        self.windows.wait_until_gone("browsersDialog")

    def sign_in(self):
        """The app opens webSIGN's page in the browser; both show the same code."""
        self.windows.wait_for("loginWindow", "signInButton").press()
        code = self.windows.wait_for("loginWindow", "userCode").text()
        page = self.browser.wait_for_tab(f"user_code={code}")
        self.assertIn(code, page.text())
        self.take_screenshot("approval")
        page.run("document.getElementById('allow').click()")
        self.windows.wait_until_gone("loginWindow")

    def go_to_anaf(self):
        """Up to the moment when Brave wants a signature."""
        self.tab = self.browser.new_tab()
        self.login = self.in_background(self.tab.open, self.anaf.page, timeout=60)
        self.windows.wait_for_text("Select a certificate")
        self.take_screenshot("certificate")
        self.desktop.keyboard.type("Return")

    def wait_for_popup(self):
        """Returns the field for the code. The user can type at once."""
        field = self.windows.wait_for("codeWindow", "codeField")
        wait_for(lambda: field.has_state(FOCUSED), "the focus in the field for the code")
        self.assertIn("Brave", self.windows.find("codeWindow", "requesterText").text())
        return field

    def enter_code(self):
        field = self.wait_for_popup()
        self.desktop.keyboard.type(CODE)
        self.assertEqual(field.content(), CODE)
        self.take_screenshot("code")
        time.sleep(1)  # the popup ignores a Return that comes too early to be meant for it
        self.desktop.keyboard.type("Return")

    def assert_logged_in(self):
        self.login.result()
        self.windows.wait_until_gone("codeWindow")
        self.take_screenshot("logged-in")
        self.assertIn(HOLDER, self.tab.text())
        self.assertEqual(self.anaf.signatures(), ["rsa_pkcs1_sha256"])
        self.assertEqual(self.websign.count("signatures"), 1)

    def test_login(self):
        self.go_to_anaf()
        self.enter_code()
        self.assert_logged_in()

    def test_login_when_the_sign_in_has_expired(self):
        """The usual case, as a sign-in lasts an hour. The page for the new one
        opens in the same Brave that is waiting for the signature."""
        self.websign.expire_sign_in()
        self.go_to_anaf()
        self.windows.wait_for("loginWindow")
        self.take_screenshot("sign-in-needed")
        self.sign_in()
        self.enter_code()
        self.assert_logged_in()

    def test_refusing_with_escape(self):
        self.go_to_anaf()
        self.wait_for_popup()
        self.desktop.keyboard.type("Escape")
        with self.assertRaisesRegex(PageError, "ERR_SSL_CLIENT_AUTH_SIGNATURE_FAILED"):
            self.login.result()
        time.sleep(10)  # Brave could try again by itself
        self.take_screenshot("refused")
        self.assertIsNone(self.windows.find("codeWindow"))
        self.assertIsNone(self.windows.find_text("Select a certificate"))
        self.assertEqual(self.websign.count("signatures"), 0)
