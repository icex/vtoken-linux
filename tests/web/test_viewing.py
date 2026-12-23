# SPDX-License-Identifier: GPL-3.0-or-later
"""Looking at the pages of a document."""

import unittest

import samples
from pagetest import PageTest

# Images, as [index of the page, pixels in the image, device pixels on the screen].
IMAGES = """[...document.querySelectorAll('.page img')].map(image => [
  Number(image.parentNode.dataset.index),
  image.naturalWidth,
  image.getBoundingClientRect().width * devicePixelRatio,
])"""
# How far down the document the middle of the window is, in pages.
MIDDLE = """(() => {
  const view = document.querySelector('#pages').getBoundingClientRect();
  const middle = view.y + view.height / 2;
  for (const page of document.querySelectorAll('.page')) {
    const { y, height, bottom } = page.getBoundingClientRect();
    if (bottom >= middle)
      return Number(page.dataset.index) + (middle - y) / height;
  }
})()"""


class Viewing(PageTest):
    async def assert_sharp(self):
        """Every pixel of the images is one pixel on the screen."""
        await self.page.until(f"{IMAGES}.length && {IMAGES}.every(([, own, shown]) => Math.abs(own - shown) < 0.1)")

    async def test_images_have_the_resolution_of_the_screen(self):
        await self.open("contract.pdf")
        for scale in (1, 1.25, 2):
            with self.subTest(scale=scale):
                await self.page.resize(1280, 860, scale)
                await self.assert_sharp()
                await self.page.click("#zoom-out")
                await self.assert_sharp()
                await self.page.resize(1000, 700, scale)
                await self.assert_sharp()

    async def test_very_large_images_are_not_asked_for(self):
        await self.open("contract.pdf", scale=3)
        for _ in range(5):
            await self.page.click("#zoom-in")
        await self.page.until(f"{IMAGES}.some(([, own]) => own === 3000)")

    async def test_long_document(self):
        await self.open("book.pdf", samples.book(500))
        await self.page.until_text("#page-count", "of 500")
        await self.page.appears(".page img")
        await self.page.type("#page", "400")
        await self.page.press("Enter")
        await self.page.until(f"{IMAGES}.some(([index]) => index === 399)")
        self.assertEqual(int(await self.page.run(MIDDLE)), 399)
        # Only what is near the window is kept, and nothing was fetched on the way.
        await self.page.until(f"{IMAGES}.length && {IMAGES}.every(([index]) => Math.abs(index - 399) < 5)")
        self.assertLess(sum("/api/pages/" in call for _, call, _ in self.fake.requests), 15)

    async def test_page_number(self):
        await self.open("contract.pdf")
        value = "document.querySelector('#page').value"
        disabled = "['previous', 'next'].map(way => document.querySelector(`#${way}-page`).disabled)"
        self.assertEqual(await self.page.run(disabled), [True, False])
        await self.page.click("#next-page")
        await self.page.until(f"{value} === '2'")
        self.assertEqual(await self.page.run(disabled), [False, False])
        await self.page.run("document.querySelector('#pages').scrollTo(0, 1e6)")
        await self.page.until(f"{value} === '3'")
        self.assertEqual(await self.page.run(disabled), [False, True])
        # Nonsense is put right.
        for typed, becomes in (("99", "3"), ("0", "1"), ("abc", "1"), ("2.", "2")):
            await self.page.type("#page", typed)
            await self.page.press("Enter")
            await self.page.until(f"{value} === '{becomes}'")

    async def test_zoom_keeps_the_place(self):
        await self.open("contract.pdf")
        await self.page.click("#next-page")
        await self.page.run("document.querySelector('#pages').scrollBy(0, 250)")
        before = await self.page.run(MIDDLE)
        # At first the page is as wide as the window, which is 116 % here.
        for button, zoom in (("in", 1.25), ("in", 1.5), ("out", 1.25), ("out", 1), ("out", 0.75)):
            await self.page.click(f"#zoom-{button}")
            self.assertAlmostEqual(await self.page.run("document.querySelector('.page').offsetWidth"),
                                   samples.A4[0] * 96 / 72 * zoom, delta=1)
            self.assertAlmostEqual(await self.page.run(MIDDLE), before, delta=0.01)

    async def test_zoom_modes(self):
        await self.open("rotated.pdf", samples.rotated())  # upright and wide pages
        for mode, fits in (("width", "Math.max(...pages.map(p => p.width)) + 32 === view.clientWidth"),
                           ("page", "Math.round(pages[0].height) + 32 === view.clientHeight"),
                           ("1", "Math.round(pages[0].width) === 794")):
            await self.page.run(f"""(() => {{
              const zoom = document.querySelector('#zoom');
              zoom.value = '{mode}';
              zoom.dispatchEvent(new Event('change'));
            }})()""")
            self.assertTrue(await self.page.run(f"""(() => {{
              const view = document.querySelector('#pages');
              const pages = [...document.querySelectorAll('.page')].map(page => page.getBoundingClientRect());
              return {fits};
            }})()"""), mode)

    async def test_rotated_pages_are_shown_as_they_are_read(self):
        await self.open("rotated.pdf", samples.rotated(), height=3000)
        await self.page.until(f"{IMAGES}.length === 4")
        shapes = await self.page.run("[...document.querySelectorAll('.page')].map(page => "
                                     "page.offsetWidth > page.offsetHeight)")
        self.assertEqual(shapes, [False, True, False, True])
        await self.assert_sharp()
        # The images are not distorted.
        self.assertTrue(await self.page.run("[...document.querySelectorAll('.page img')].every(image => "
                                            "Math.abs(image.naturalHeight - image.offsetHeight) <= 1)"))

    async def test_page_that_could_not_be_drawn(self):
        self.requests_may_fail = True
        self.fake.refusals["GET /api/pages/0"] = (500, "internal")
        await self.open("contract.pdf")
        await self.page.until_text(".page", "could not be displayed")
        await self.page.click(".page-failure button")
        await self.page.appears(".page:first-child img")
        self.assertEqual(await self.page.text(".page"), "")


if __name__ == "__main__":
    unittest.main()
