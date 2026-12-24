#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Takes pictures of the page in every state, light and dark, wide and narrow.

    screenshots.py DIRECTORY [STATE...]

For looking at them after a change; nothing here is checked.
"""

import asyncio
import itertools
import pathlib
import sys

import samples
from browser import Browser
from fake_sign import EXPIRED, IOANA, STEFAN, FakeSign

STATES = {}
CONTRACT = "Contract prestări servicii.pdf"
# All pages in the visible part of the document are drawn.
SETTLED = """[...document.querySelectorAll('.page')].every(page => {
  const { top, bottom } = page.getBoundingClientRect();
  const visible = page.parentNode.getBoundingClientRect();
  return bottom < visible.top || top > visible.bottom || page.querySelector('img, .page-failure');
})"""

SIGNATURES = [
    {"field": "Signature1", "signer": "Ioana Popescu", "time": "2026-12-18T09:41:00Z", "reason": "Aprobare",
     "location": "Cluj-Napoca", "status": "valid", "coversWholeDocument": False},
    {"field": "Signature2", "signer": "Atelier Nordic SRL", "time": "2026-12-19T14:05:00Z", "reason": "",
     "location": "", "status": "invalid", "coversWholeDocument": False},
    {"field": "Signature3", "signer": "", "time": None, "reason": "", "location": "", "status": "unknown",
     "coversWholeDocument": True}]
FIELDS = [{"name": "Prestator", "page": 2, "rect": {"x": 0.12, "y": 0.85, "width": 0.3, "height": 0.07}},
          {"name": "Beneficiar", "page": 2, "rect": {"x": 0.6, "y": 0.85, "width": 0.3, "height": 0.07}}]


def state(function):
    STATES[function.__name__.replace("_", "-")] = function
    return function


class Stage:
    """A server and a tab for one picture."""

    def __init__(self, browser, **look):
        self.browser, self.look = browser, look
        self.fake = FakeSign()
        self.fake.language = "ro"

    async def open(self, name=CONTRACT, data=None, launch_code=None):
        if data is not None:
            self.fake.load(name, data)
        await self.fake.start()
        address = f"{self.fake.origin}/#{launch_code}" if launch_code else self.fake.url
        self.page = await self.browser.open(address, reduced_motion=True, **self.look)
        await self.page.until("document.querySelector('main:not([hidden])')")

    async def contract(self):
        await self.open(data=samples.contract())

    async def at_the_signature(self):
        await self.contract()
        await self.page.run("document.querySelector('#show-place').click()")

    async def sign(self, outcome):
        await self.at_the_signature()
        self.fake.outcome = outcome
        await self.page.click("#next-step")
        await self.page.until(f"!document.querySelector('#{'waiting' if outcome is None else 'action'}').hidden")
        if outcome is not None:
            await self.page.until("document.querySelector('#waiting').hidden")

    async def details(self):
        """In a narrow window they start closed."""
        if self.look["width"] < 760:
            await self.page.click("#toggle-details")

    def write(self, name, data):
        path = pathlib.Path(self.browser.downloads).with_name(name)
        path.write_bytes(data)
        return path


# ------------------------------------------------------------ No document yet

@state
async def start(stage):
    await stage.open()


@state
async def start_not_a_pdf(stage):
    await stage.open()
    await stage.page.drop_files(stage.write("Oferta de preț decembrie.docx", b"PK\3\4"))
    await stage.page.until("document.querySelector('#start-problem').textContent")


@state
async def drop(stage):
    await stage.open()
    await stage.page.drop_files(stage.write(CONTRACT, samples.contract()), only_hover=True)


@state
async def opening(stage):
    stage.fake.opening_time = 60
    await stage.open()
    await stage.page.drop_files(stage.write(CONTRACT, samples.contract()))
    await stage.page.until("!document.querySelector('#opening').hidden")


@state
async def password(stage):
    stage.fake.about[CONTRACT] = {"password": "secret"}
    await stage.contract()


@state
async def password_wrong(stage):
    await password(stage)
    await stage.page.type("#password", "Secret")
    await stage.page.press("Enter")
    await stage.page.until("document.querySelector('#password-problem').textContent")


@state
async def expired_link(stage):
    await stage.open(launch_code="used")


# --------------------------------------------------- Looking at the document

@state
async def review(stage):
    await stage.contract()


@state
async def review_signature(stage):
    await stage.at_the_signature()


@state
async def review_details(stage):
    await stage.at_the_signature()
    await stage.details()


@state
async def keyboard(stage):
    await stage.at_the_signature()
    await stage.details()
    await stage.page.press("Tab")
    await stage.page.run("document.querySelector('#signature').focus()")


@state
async def options(stage):
    stage.fake.certificates = [STEFAN, IOANA]
    stage.fake.prefs = {"reason": "Sunt de acord cu termenii contractului", "location": "București"}
    await stage.at_the_signature()
    await stage.details()


@state
async def earlier_signatures(stage):
    stage.fake.about[CONTRACT] = {"signatures": SIGNATURES}
    await stage.contract()
    await stage.details()


@state
async def remarks(stage):
    stage.fake.about[CONTRACT] = {"xfa": True, "attachments": ["D112_12_2026.xml", "Anexa 1.pdf"]}
    await stage.contract()


@state
async def changes_forbidden(stage):
    stage.fake.about[CONTRACT] = {"obstacle": "changes-forbidden", "signatures": SIGNATURES[:1]}
    await stage.contract()
    await stage.details()


@state
async def ambiguous(stage):
    stage.fake.about[CONTRACT] = {"obstacle": "ambiguous", "damagedPages": [0]}
    await stage.contract()


@state
async def fields(stage):
    stage.fake.about[CONTRACT] = {"fields": FIELDS}
    await stage.at_the_signature()


@state
async def field_chosen(stage):
    await fields(stage)
    await stage.page.click(".field")
    await stage.details()


@state
async def invisible(stage):
    await stage.contract()
    await stage.details()
    await stage.page.click("[name=kind][value=none]")


@state
async def page_failed(stage):
    stage.fake.refusals["GET /api/pages/0"] = (500, "internal")
    await stage.contract()


@state
async def long_names(stage):
    name = "Contractul de prestări servicii de amenajare nr. 114 din 15 decembrie 2026, varianta finală (2).pdf"
    stage.fake.certificates = [STEFAN | {"name": "Alexandru-Constantin Brâncoveanu-Mavrocordat Persoană Fizică"}]
    stage.fake.about[name] = {"signatures": [SIGNATURES[0] | {"signer": "Ministerul Dezvoltării, Lucrărilor Publice și "
                                                              "Administrației", "reason": "Aprobare " * 12}]}
    await stage.open(name, samples.contract())
    await stage.page.run("document.querySelector('#show-place').click()")
    await stage.details()


# ------------------------------------------------------------------- The app

@state
async def signed_out(stage):
    stage.fake.token = "signed-out"
    await stage.contract()


@state
async def signing_in(stage):
    await signed_out(stage)
    await stage.page.click("#next-step")
    await stage.page.until("!document.querySelector('#next-step').matches('.primary')")


@state
async def app_starting(stage):
    stage.fake.token = "not-running"
    await stage.contract()


@state
async def not_running(stage):
    await app_starting(stage)
    await stage.page.until("!document.querySelector('#next-step').disabled")


@state
async def certificate_expired(stage):
    stage.fake.certificates = [EXPIRED]
    await stage.contract()


# ------------------------------------------------------------------- Signing

@state
async def waiting(stage):
    await stage.sign(None)


@state
async def cancelled(stage):
    await stage.sign("cancelled")


@state
async def refused(stage):
    await stage.sign("refused")


@state
async def sign_in_required(stage):
    await stage.sign("sign-in-required")


@state
async def done(stage):
    await stage.sign("done")


@state
async def saved(stage):
    await stage.sign("done")
    await stage.page.click("#save")
    await stage.page.until("document.querySelector('#save-result').textContent")


async def main():
    directory = pathlib.Path(sys.argv[1])
    directory.mkdir(parents=True, exist_ok=True)
    async with Browser() as browser:
        for name in sys.argv[2:] or STATES:
            for dark, (shape, width, height) in itertools.product(
                    (False, True), (("wide", 1280, 860), ("narrow", 400, 800))):
                stage = Stage(browser, dark=dark, width=width, height=height)
                await STATES[name](stage)
                await stage.page.until(SETTLED)
                await stage.page.screenshot(directory / f"{name}-{shape}-{'dark' if dark else 'light'}.png")
                await stage.page.close()
                await stage.fake.stop()


if __name__ == "__main__":
    asyncio.run(main())
