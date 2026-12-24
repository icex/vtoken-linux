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

    async def seconds_in(self, duration):
        """How many seconds pass for the page, whose clock is one of its timers."""
        before = await self.page.run("seconds")
        await asyncio.sleep(duration)
        return await self.page.run("seconds") - before

    async def test_hidden_page_is_heard_of_every_minute(self):
        await self.open("contract.pdf")
        # Another tab would not do: some browsers open it in a window of its own.
        window = (await self.browser.call("Browser.getWindowForTarget", targetId=self.page.target))["windowId"]
        await self.browser.call("Browser.setWindowBounds", windowId=window, bounds={"windowState": "minimized"})
        await self.page.until("document.hidden")
        hidden = time.monotonic()
        await self.page.run("window.seconds = 0; setInterval(() => { seconds += 1; }, 1000);")
        # Before the browser slows the page down it waits until everything is quiet. If that
        # does not happen, because the computer is busy, it goes ahead after a minute.
        async with asyncio.timeout(120):
            while await self.seconds_in(5) > 2:
                pass
        self.assertLess(await self.seconds_in(75), 10, "the browser has not slowed down the page")
        heard = [at for at, call, _ in self.fake.requests if call == "GET /api/state" and at > hidden]
        silence = [later - earlier for earlier, later in itertools.pairwise([hidden, *heard, time.monotonic()])]
        self.assertLess(max(silence), 40)


if __name__ == "__main__":
    unittest.main()
