# SPDX-License-Identifier: GPL-3.0-or-later
"""The sign of life while the user looks at something else. Takes more than a minute."""

import asyncio
import itertools
import time
import unittest

from pagetest import PageTest


class Background(PageTest):
    # Usually browsers wait five minutes before they slow down a hidden tab.
    browser_arguments = ("--enable-features=IntensiveWakeUpThrottling:grace_period_seconds/10",)

    async def test_hidden_page_is_heard_of_every_minute(self):
        await self.open("contract.pdf")
        other = await self.browser.open("about:blank")
        await self.browser.call("Target.activateTarget", targetId=other.target)
        await self.page.until("document.hidden")
        await self.page.run("window.seconds = 0; setInterval(() => { seconds += 1; }, 1000);")
        hidden = time.monotonic()
        await asyncio.sleep(75)
        # Without this the test would prove nothing.
        self.assertLess(await self.page.run("seconds"), 40, "the browser has not slowed down the page")
        heard = [at for at, call, _ in self.fake.requests if call == "GET /api/state" and at > hidden]
        silence = [later - earlier for earlier, later in itertools.pairwise([hidden, *heard, time.monotonic()])]
        self.assertLess(max(silence), 40)


if __name__ == "__main__":
    unittest.main()
