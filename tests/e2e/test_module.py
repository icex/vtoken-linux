# SPDX-License-Identifier: GPL-3.0-or-later
"""Logging in to ANAF with the certificate in the cloud.

The browser is the real one and uses the module. The app has no windows here,
and its options say what the user does; test_windows.py has the windows as well.
"""

import json
import re
import time

from bench.app import CODE, HeadlessApp
from bench.brave import Brave
from bench.firefox import Firefox
from bench.home import PATIENCE, wait_for
from bench.nss import let_browsers_notice
from bench.places import MODULE
from bench.remote import PageError
from bench.servers import HOLDER, Anaf, WebSign
from bench.testcase import BenchTest


class Logins:
    """The same tests for both browsers."""

    def setUp(self):
        self.require(self.browser_type.PROGRAM, HeadlessApp.PROGRAM)
        self.require_module()
        super().setUp()
        self.websign = WebSign(self.home)
        database = self.browser_type.database(self.home)
        database.trust_server_ca(self.websign.pki / "tls-ca.pem")
        database.add_module(MODULE)

    def tearDown(self):
        self.assertEqual(self.websign.violations(), [])

    def start_app(self, *options):
        self.app = HeadlessApp(self.home, self.websign, *options)

    def start_browser(self, **anaf_options):
        self.anaf = Anaf(self.home, self.websign.pki, **anaf_options)
        self.browser = self.browser_type(self.home)
        self.addCleanup(self.browser.close)
        self.tab = self.browser.new_tab()

    def log_in(self, timeout=PATIENCE):
        """Opens ANAF's page. It is there when the user has typed the code."""
        self.tab.open(self.anaf.page, timeout)

    def assert_logged_in(self, algorithm="rsa_pkcs1_sha256"):
        """With one request, one popup and one signature."""
        self.assertIn(HOLDER, json.loads(self.tab.text())["subject"])
        self.assertEqual(self.anaf.signatures(), [algorithm])
        self.assertEqual(self.websign.count("CreateSession"), 1)
        self.assertEqual(self.websign.count("signatures"), 1)
        delivered, = self.app.events("delivered")
        self.assertEqual(delivered["requester"], self.browser_type.__name__)

    def assert_went_without_certificate(self, anaf):
        self.assertTrue(self.tab.address().endswith("/vdesk/hangup.php3"), self.tab.address())
        self.assertEqual(anaf.signatures(), [])

    def test_login(self):
        self.start_app("--code", CODE)
        self.start_browser()
        self.log_in()
        self.assert_logged_in()

    def test_login_over_tls13_with_pss_signature(self):
        self.start_app("--code", CODE)
        self.start_browser(tls13=True)
        self.log_in()
        self.assert_logged_in("rsa_pss_rsae_sha256")

    def test_wrong_code_first(self):
        self.start_app("--code", "000000", "--code", CODE)
        self.start_browser()
        self.log_in()
        self.assert_logged_in()
        self.assertTrue(self.app.events("prompt", phase="EnterCode", problem="WrongCode"))

    def test_user_who_takes_a_minute(self):
        self.start_app("--code", CODE, "--delay", 60_000)
        self.start_browser()
        self.log_in(timeout=60 + PATIENCE)
        self.assert_logged_in()

    def test_user_who_is_slower_than_anaf(self):
        """Both browsers load the page again by themselves, and the popup returns."""
        self.start_app("--code", CODE, "--delay", 8_000)
        self.start_browser(time_limit=5)
        self.in_background(self.log_in)
        self.app.events.wait_for("prompt", phase="EnterCode", id=2)
        self.assertEqual(self.anaf.signatures(), [])

    def test_site_that_accepts_other_certificates_only(self):
        """The page looks as if the browser was not connected. The log knows better."""
        self.start_app("--code", CODE)
        self.start_browser(client_ca="tls-ca.pem")
        self.log_in()
        self.assert_went_without_certificate(self.anaf)
        log = (self.logs / "vtoken/vtoken.log").read_text()
        about_browser = re.findall(rf"vtoken.core: {self.browser_type.__name__}, process \d+: (.*)", log)
        generation, = re.findall(r"The token has 2 certificates, (generation \w+)", log)
        self.assertEqual(about_browser, ["has loaded the module", f"read 2 certificates, {generation}"])

    def test_token_that_comes_and_goes_while_the_browser_runs(self):
        self.start_browser()
        self.log_in()
        self.assert_went_without_certificate(self.anaf)

        self.start_app("--code", CODE)
        let_browsers_notice()
        # Other sites, because Brave remembers that this one got no certificate:
        # see test_software_certificate.py.
        self.anaf = Anaf(self.home, self.websign.pki, name="second-anaf")
        self.log_in()
        self.assert_logged_in()

        self.app.program.stop()
        let_browsers_notice()
        self.anaf = Anaf(self.home, self.websign.pki, name="third-anaf")
        self.log_in()
        self.assert_went_without_certificate(self.anaf)

    def test_app_killed_while_the_browser_waits(self):
        """The tab gets no certificate, but the browser goes on as usual."""
        self.start_app()
        self.start_browser()
        self.first_try = self.in_background(self.log_in)
        self.app.events.wait_for("prompt", phase="EnterCode")
        self.app.program.kill()
        self.browser.new_tab().open(self.websign.approval_page, timeout=10)


class BraveTest(Logins, BenchTest):
    browser_type = Brave

    def test_sign_in_needed_in_the_middle(self):
        self.start_app("--code", CODE)
        self.websign.expire_sign_in()
        self.start_browser()
        self.log_in()
        self.assertIn(HOLDER, self.tab.text())
        self.assertEqual(len(self.app.events("sign-in-needed", requester="Brave", mustRetry=False)), 1)
        self.assertEqual(self.websign.count("signatures"), 1)

    def test_app_killed_while_the_browser_waits(self):
        super().test_app_killed_while_the_browser_waits()
        with self.assertRaisesRegex(PageError, "ERR_SSL_CLIENT_AUTH_SIGNATURE_FAILED"):
            self.first_try.result(10)

    def test_refused_request_ends_with_an_error(self):
        self.start_app("--refuse")
        self.start_browser()
        with self.assertRaisesRegex(PageError, "ERR_SSL_CLIENT_AUTH_SIGNATURE_FAILED"):
            self.log_in()
        time.sleep(10)
        self.assertEqual(len(self.app.events("prompt", phase="EnterCode")), 1)


class FirefoxTest(Logins, BenchTest):
    """In the middle of a connection, which is when ANAF asks for the
    certificate, Firefox does not notice that a signature has failed. It goes on
    waiting for the site, and the page seems to load for ever."""

    browser_type = Firefox

    def test_sign_in_needed(self):
        """It is turned away at once, and the user has to reload the page."""
        self.start_app("--code", CODE)
        self.websign.expire_sign_in()
        self.start_browser()
        first_try = self.in_background(self.log_in)
        self.app.events.wait_for("sign-in-needed", requester="Firefox", mustRetry=True)
        wait_for(lambda: len(self.app.events("login", phase="SignedIn")) == 2, "the second sign-in")
        self.assertFalse(first_try.done())
        self.log_in()
        self.assertIn(HOLDER, self.tab.text())
        self.assertEqual(self.websign.count("signatures"), 1)

    def test_refused_request_comes_back_when_the_site_hangs_up(self):
        """Then Firefox makes a new connection by itself, up to ten times."""
        self.start_app("--refuse")
        self.start_browser(time_limit=5)
        self.in_background(self.log_in)
        self.app.events.wait_for("prompt", phase="EnterCode", id=1)
        self.app.events.wait_for("prompt", phase="EnterCode", id=2)
        self.assertEqual(len(self.anaf.events("gave-up")), 1)

    def test_other_tabs_stand_still_while_it_waits_for_the_code(self):
        """This is why Firefox gets special treatment. If it fails one day,
        Firefox has learnt to wait in the background, and that can go."""
        self.start_app("--code", CODE, "--delay", 10_000)
        self.start_browser()
        other_tab = self.browser.new_tab()
        login = self.in_background(self.log_in)
        self.app.events.wait_for("prompt", phase="EnterCode")
        other_page = self.in_background(other_tab.open, self.websign.approval_page)
        time.sleep(5)
        self.assertFalse(other_page.done())
        login.result()
        other_page.result()
        self.assert_logged_in()
