# SPDX-License-Identifier: GPL-3.0-or-later
"""The whole way, as somebody who has just installed the app goes it: with the
real windows of app and browser, on a desktop, typing on a keyboard."""

import itertools
import time

from bench import pdf
from bench.app import CODE, VTOKEN, configure
from bench.brave import Brave
from bench.desktop import Desktop
from bench.home import wait_for
from bench.nss import let_browsers_notice
from bench.places import STAGE
from bench.remote import PageError
from bench.servers import HOLDER, Anaf, WebSign
from bench.testcase import BenchTest
from bench.wallet import open_wallet
from bench.windows import FOCUSED, Windows

VTOKEN_SIGN = STAGE / "bin/vtoken-sign"


class WindowsTest(BenchTest):
    def setUp(self):
        self.require(Brave.PROGRAM, VTOKEN)
        super().setUp()
        self.websign = WebSign(self.home)
        Brave.database(self.home).trust_server_ca(self.websign.pki / "tls-ca.pem")
        self.desktop = Desktop(self.home)
        self.windows = Windows(self.home.env)
        self.screenshot_numbers = itertools.count(1)
        configure(self.home, self.websign)
        open_wallet(self.home)
        self.app = self.home.start("vtoken", VTOKEN)

    def tearDown(self):
        self.assertEqual(self.websign.violations(), [])

    def take_screenshot(self, name):
        self.desktop.screenshot(f"{next(self.screenshot_numbers)}-{name}")

    def connect(self, target):
        """Leaves the window open, as it says what to do next."""
        self.windows.wait_for("loginWindow", "panelButton").press()
        self.windows.wait_for("browsersDialog", f"connect:{target}").press()
        self.windows.wait_for("browsersDialog", f"disconnect:{target}")
        self.take_screenshot("connected")

    def start_browser(self):
        self.windows.find("browsersDialog", "closeButton").press()
        self.windows.wait_until_gone("browsersDialog")
        self.browser = Brave(self.home, visible=True)
        self.addCleanup(self.browser.close)
        self.browser.become_default()

    def sign_in(self):
        """The app opens webSIGN's page in the browser; both show the same code."""
        self.windows.wait_for("loginWindow", "signInButton").press()
        code = self.windows.wait_for("loginWindow", "userCode").text()
        page = self.browser.wait_for_tab(f"user_code={code}")
        self.assertIn(code, page.text())
        self.take_screenshot("approval")
        page.run("document.getElementById('allow').click()")
        self.windows.wait_until_gone("loginWindow")

    def restart(self):
        """As when the user logs out of the desktop and in again."""
        self.app.stop()
        self.app = self.home.start("vtoken", VTOKEN, "--background")

    def wait_for_popup(self, *texts):
        """Returns the field for the code. The user can type at once."""
        field = self.windows.wait_for("codeWindow", "codeField")
        wait_for(lambda: field.has_state(FOCUSED), "the focus in the field for the code")
        for text in texts:
            self.assertIn(text, self.windows.find("codeWindow", "requesterText").text())
        return field

    def enter_code(self, *texts):
        field = self.wait_for_popup(*texts)
        self.desktop.keyboard.type(CODE)
        wait_for(lambda: field.content() == CODE, "the code in the field")
        self.take_screenshot("code")
        time.sleep(1)  # the popup ignores a Return that comes too early to be meant for it
        self.desktop.keyboard.type("Return")


class LoginTest(WindowsTest):
    def setUp(self):
        self.require_module()
        super().setUp()
        self.anaf = Anaf(self.home, self.websign.pki)
        self.connect("chromium")
        self.start_browser()
        self.sign_in()
        let_browsers_notice()

    def go_to_anaf(self):
        """Up to the moment when Brave wants a signature."""
        self.tab = self.browser.new_tab()
        self.login = self.in_background(self.tab.open, self.anaf.page, timeout=150)
        self.windows.wait_for_text("Select a certificate")
        self.take_screenshot("certificate")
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
        self.enter_code("Brave")
        self.assert_logged_in()

    def test_login_when_the_session_is_over(self):
        """The page for the new one opens in the same Brave that is waiting for the
        signature."""
        self.websign.expire_sign_in()
        self.go_to_anaf()
        self.windows.wait_for("loginWindow")
        self.take_screenshot("sign-in-needed")
        self.sign_in()
        self.enter_code("Brave")
        self.assert_logged_in()

    def test_popup_that_was_minimized(self):
        """The app's entry in the menu brings it back, with the focus."""
        self.go_to_anaf()
        field = self.wait_for_popup("Brave")
        self.desktop.minimize_active_window()
        wait_for(lambda: not field.has_state(FOCUSED), "the popup losing the focus")
        self.home.start("vtoken-again", VTOKEN)
        self.enter_code("Brave")
        self.assert_logged_in()

    def test_refusing_with_the_link(self):
        """Tab goes from the complete code past OK to "Refuse"."""
        self.go_to_anaf()
        self.wait_for_popup("Brave")
        self.desktop.keyboard.type(CODE)
        time.sleep(1)
        refuse = self.windows.find("codeWindow", "refuseButton")
        for _ in range(5):
            if refuse.has_state(FOCUSED):
                break
            self.desktop.keyboard.type("Tab")
            time.sleep(0.2)
        self.assertTrue(refuse.has_state(FOCUSED))
        self.desktop.keyboard.type("Return")
        self.windows.wait_until_gone("codeWindow")
        with self.assertRaises(PageError):
            self.login.result()
        self.assertEqual(self.websign.count("signatures"), 0)

    def test_refusing_with_escape(self):
        self.go_to_anaf()
        self.wait_for_popup("Brave")
        self.desktop.keyboard.type("Escape")
        with self.assertRaisesRegex(PageError, "ERR_SSL_CLIENT_AUTH_SIGNATURE_FAILED"):
            self.login.result()
        time.sleep(10)  # Brave could try again by itself
        self.take_screenshot("refused")
        self.assertIsNone(self.windows.find("codeWindow"))
        self.assertIsNone(self.windows.find_text("Select a certificate"))
        self.assertEqual(self.websign.count("signatures"), 0)


class SigningTest(WindowsTest):
    def test_from_the_file_to_the_download(self):
        """What the tray menu and the file manager start for a PDF, then the code.
        The user has signed in some time ago, before the app was restarted."""
        self.require(VTOKEN_SIGN)
        self.connect("chromium")
        self.start_browser()
        self.sign_in()
        self.restart()
        contract = self.home.path / "contract.pdf"
        contract.write_bytes(pdf.sample())
        self.home.start("vtoken-sign", VTOKEN_SIGN, contract)
        page = self.browser.wait_for_tab("http://127.0.0.1:")
        sign = "document.getElementById('next-step')"
        wait_for(lambda: page.run(f"{sign}.offsetParent !== null && !{sign}.disabled"), "the button for signing")
        self.take_screenshot("page")
        page.run(f"{sign}.click()")
        self.enter_code("contract.pdf")
        download, = wait_for(lambda: list(self.browser.downloads.glob("*.pdf")), "the signed copy")
        self.windows.wait_until_gone("codeWindow")
        self.take_screenshot("signed")

        self.assertIn(HOLDER, pdf.signer(download.read_bytes(), self.websign.pki / "ca.pem"))
        self.assertEqual(contract.read_bytes(), pdf.sample())
        self.assertEqual(self.websign.count("signatures"), 1)
        self.assertEqual(self.websign.count("device"), 1)  # not another sign-in
