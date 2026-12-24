# SPDX-License-Identifier: GPL-3.0-or-later
"""What the tests of the page have in common."""

import pathlib
import re
import tempfile
import unittest

import samples
from browser import Browser, find_browser
from fake_sign import FakeSign


@unittest.skipUnless(find_browser(), "needs Brave, Chromium or Google Chrome")
class PageTest(unittest.IsolatedAsyncioTestCase):
    """A fake server and a browser of its own for every test.

    In the end the browser must not have complained about anything, such as a
    violation of the Content-Security-Policy, nor the server about a request.
    """

    browser_arguments = ()

    async def asyncSetUp(self):
        self.browser = await self.enterAsyncContext(Browser(*self.browser_arguments))
        self.fake = FakeSign()
        await self.fake.start()
        self.addAsyncCleanup(self.fake.stop)
        # Browsers log requests that fail. Tests that make them fail set this.
        self.requests_may_fail = False

    async def asyncTearDown(self):
        complaints = [text for page in self.browser.sessions.values() for text in page.complaints]
        if self.requests_may_fail:
            complaints = [text for text in complaints if "Failed to load resource" not in text]
        # The page may still have asked for pictures of a document that the test has replaced.
        complaints = [text for text in complaints if not re.search(r"status of 409 .*/api/pages/", text)]
        self.assertEqual(complaints, [])
        self.assertEqual(self.fake.violations, [])

    async def open(self, name=None, data=None, **look):
        """Opens the page, with a document in it if there is a name for one."""
        if name:
            self.fake.load(name, data or samples.contract())
        self.page = await self.browser.open(self.fake.url, **look)
        await self.page.until("document.querySelector('main:not([hidden])')")

    def file(self, name, data):
        path = pathlib.Path(self.enterContext(tempfile.TemporaryDirectory()), name)
        path.write_bytes(data)
        return path

    async def sign(self):
        """Presses the button and waits for the end. Returns what was asked of the server."""
        await self.page.click("#next-step")
        await self.page.appears("#done")
        return self.fake.sign_request

    async def downloaded(self, name):
        """The content of a downloaded file, which is then removed: the next one gets the same name."""
        path = self.browser.downloads / name
        # At first the browser only makes an empty file with this name.
        await self.fake.until(lambda: path.exists() and path.stat().st_size)
        content = path.read_bytes()
        path.unlink()
        return content
