# SPDX-License-Identifier: GPL-3.0-or-later
"""What the page says: in every language, to everybody, and in windows of any width."""

import re
import unittest

import samples
from fake_sign import IOANA, STEFAN, WEB
from pagetest import PageTest

LANGUAGES = ["en", "ro", "fr", "sq"]
SIGNATURE = {"field": "Signature1", "signer": "Ioana Popescu", "time": "2026-12-01T09:30:00Z", "reason": "Aprobat",
             "location": "Cluj-Napoca", "status": "valid", "coversWholeDocument": False}
FIELD = {"name": "Beneficiar", "page": 2, "rect": {"x": 0.6, "y": 0.6, "width": 0.3, "height": 0.07}}
# What a screen reader stops at.
CONTROLS = {"button", "textbox", "combobox", "radio", "application", "region", "DisclosureTriangle", "image"}

STICKING_OUT = """[...document.querySelectorAll('main:not([hidden]) *')]
  .filter(element => element.checkVisibility() && !element.closest('#pages, option'))
  .filter(element => {
    const { left, right } = element.getBoundingClientRect();
    return left < -0.5 || right > innerWidth + 0.5;
  }).map(element => element.outerHTML.slice(0, 120))"""

# Texts and icons with less contrast than WCAG 2 asks for, except on controls that are disabled.
TOO_FAINT = """(() => {
  const brush = new OffscreenCanvas(1, 1).getContext('2d', { willReadFrequently: true });
  const paint = color => {
    brush.fillStyle = color;
    brush.fillRect(0, 0, 1, 1);
    const [r, g, b] = [...brush.getImageData(0, 0, 1, 1).data].map(value => value / 255)
      .map(value => (value <= 0.04045 ? value / 12.92 : ((value + 0.055) / 1.055) ** 2.4));
    return 0.2126 * r + 0.7152 * g + 0.0722 * b;
  };
  const ancestors = element => (element ? [...ancestors(element.parentElement), element] : []);
  const hasText = element => [...element.childNodes].some(node => node.nodeType === 3 && node.data.trim());
  return [...document.querySelectorAll('main:not([hidden]) *')]
    .filter(element => element.checkVisibility() && !element.closest(':disabled, #pages, option'))
    .filter(element => hasText(element) || element.matches('.icon, input[type=text], select'))
    .flatMap(element => {
      const { color, fontSize, fontWeight } = getComputedStyle(element);
      const behind = ancestors(element).map(each => paint(getComputedStyle(each).backgroundColor)).at(-1);
      const [dark, light] = [behind, paint(color)].sort((a, b) => a - b);
      const contrast = (light + 0.05) / (dark + 0.05);
      const large = element.matches('.icon') || parseFloat(fontSize) >= (fontWeight >= 700 ? 18.66 : 24);
      return contrast < (large ? 3 : 4.5) ? [`${contrast.toFixed(2)}: ${element.outerHTML.slice(0, 120)}`] : [];
    });
})()"""


class Texts(PageTest):
    async def asyncSetUp(self):
        await super().asyncSetUp()
        self.fake.certificates = [STEFAN, IOANA]
        self.fake.about["Contract.pdf"] = {
            "signatures": [SIGNATURE], "fields": [FIELD], "refetched": True, "xfa": True,
            "attachments": ["Declaratie_unica_privind_contributiile_sociale_2026_12_varianta_finala.xml", "b.xml"]}

    async def every_view(self):
        """Goes through the steps of the page and stops at each."""
        await self.page.reload()
        await self.page.appears("#start")
        yield "start"
        self.fake.load("Contract.pdf", samples.contract())
        await self.page.reload()
        await self.page.appears("#workspace")
        await self.page.run("document.querySelector('#toggle-details').click()")
        await self.page.run("document.querySelector('#options').open = true")
        yield "review"
        self.fake.outcome = None
        await self.page.run("document.querySelector('#next-step').click()")
        await self.fake.until(lambda: self.fake.signing["state"] == "working")
        yield "waiting"
        self.fake.finish("done")
        await self.page.appears("#done")
        await self.downloaded("Contract-semnat.pdf")
        yield "done"
        await self.page.run("document.querySelector('#sign-another').click()")
        await self.page.appears("#start")

    async def texts(self):
        await self.open()
        return await self.page.run("import('/texts.js').then(({ texts }) => texts)")

    async def test_translations_are_complete(self):
        for key, words in (await self.texts()).items():
            with self.subTest(key=key):
                self.assertEqual(list(words), LANGUAGES)
                placeholders = {tuple(sorted(re.findall(r"{\w+}", text))) for text in words.values()}
                self.assertEqual(len(placeholders), 1, placeholders)
                # Look-alikes with a cedilla, which are Turkish.
                self.assertNotRegex(words["ro"], "[şţŞŢ]")

    async def test_every_text_is_used_and_exists(self):
        texts = await self.texts()
        code = "".join(path.read_text() for path in WEB.glob("*.[hj]*") if path.name != "texts.js")
        self.assertLessEqual(set(re.findall(r"\bt\('(\w+)'", code) + re.findall(r'data-(?:text|label)="(\w+)"', code)),
                             set(texts))
        self.assertLessEqual(set(texts), set(re.findall(r"""['"](\w+)['"]""", code)))

    async def test_language_of_the_app(self):
        await self.open("contract.pdf")
        for language, button, lines in (
                ("en", "Sign", ["Digitally signed by", r"\d\d \w{3,4} 20\d\d, \d\d:\d\d GMT\+[23]"]),
                ("ro", "Semnează", ["Semnat digital de", r"\d\d\.\d\d\.20\d\d, \d\d:\d\d GMT\+[23]"]),
                ("fr", "Signer", ["Signé numériquement par", r"\d\d/\d\d/20\d\d \d\d:\d\d UTC\+[23]"]),
                ("sq", "Nënshkruaj", ["Nënshkruar në mënyrë dixhitale nga", r"\d\d\.\d\d\.20\d\d, \d\d:\d\d GMT\+[23]"])):
            with self.subTest(language=language):
                self.fake.language = language
                self.fake.load("contract.pdf", samples.contract())
                await self.page.reload()
                await self.page.until_text("#next-step", button)
                self.assertEqual(await self.page.run("document.documentElement.lang"), language)
                text = (await self.sign())["appearance"]["text"]
                self.assertRegex(text, rf"^{lines[0]}\nIoana Popescu\n{lines[1]}$")
                # Nothing that the font of the signature does not have.
                self.assertRegex(text, r"^[\n -~\u00a0-\u024f]*$")
                await self.downloaded("contract-semnat.pdf")

    async def test_everything_has_a_name(self):
        await self.open()
        async for view in self.every_view():
            with self.subTest(view=view):
                nodes = (await self.page.call("Accessibility.getFullAXTree"))["nodes"]
                shown = [(node["role"]["value"], node.get("name", {}).get("value")) for node in nodes
                         if not node["ignored"]]
                self.assertIn("button", dict(shown))
                self.assertEqual([role for role, name in shown if role in CONTROLS and not name], [])

    async def test_everything_is_legible(self):
        await self.open()
        async for view in self.every_view():
            for dark in (False, True):
                with self.subTest(view=view, dark=dark):
                    await self.page.prefer(dark)
                    self.assertEqual(await self.page.run(TOO_FAINT), [])

    async def test_nothing_sticks_out(self):
        await self.open()
        for language in LANGUAGES:
            self.fake.language = language
            async for view in self.every_view():
                for width in (400, 760, 1000):
                    with self.subTest(language=language, view=view, width=width):
                        await self.page.resize(width, 800)
                        self.assertEqual(await self.page.run(STICKING_OUT), [])


if __name__ == "__main__":
    unittest.main()
