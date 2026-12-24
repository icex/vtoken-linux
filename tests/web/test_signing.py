# SPDX-License-Identifier: GPL-3.0-or-later
"""From the button "Sign" to the signed copy, and everything that can go wrong in between."""

import asyncio
import unittest

import samples
from fake_sign import EXPIRED, IOANA, STEFAN
from pagetest import PageTest


class Signing(PageTest):
    async def sign_until_the_code_is_asked_for(self):
        """Presses the button. The signature then waits for self.fake.finish()."""
        self.fake.outcome = None
        await self.page.click("#next-step")
        await self.fake.until(lambda: self.fake.signing["state"] == "working")

    async def assert_next_step(self, notice, button):
        await self.page.until_text("#notice", notice)
        self.assertEqual(await self.page.text("#next-step"), button)

    async def test_whole_flow(self):
        await self.open("Contract nr. 5.pdf")
        await self.sign_until_the_code_is_asked_for()
        await self.page.until_text("#waiting", "Enter the code in the vTOKEN window")
        self.fake.finish("done")
        await self.page.appears("#done")
        await self.page.until_text("#delivery", "The download of “Contract nr. 5-semnat.pdf” (6 kB) has started.")
        signed = samples.contract() + b"% signed\n"
        self.assertEqual(await self.downloaded("Contract nr. 5-semnat.pdf"), signed)
        self.assertIn("Ștefan Țăranu-Test", await self.page.text("#new-signature"))
        self.assertIn("Valid signature", await self.page.text("#new-signature"))

        await self.page.click("#save")
        await self.page.until_text("#save-result", "Saved as /home/stefan/Documente/Contract nr. 5-semnat.pdf")
        self.assertEqual(await self.page.text("#save"), "")

        # The copy is at hand even without the server.
        await self.fake.stop()
        await self.page.click("#download")
        self.assertEqual(await self.downloaded("Contract nr. 5-semnat.pdf"), signed)

    async def test_with_the_keyboard_alone(self):
        async def tab_to(element):
            for _ in range(30):
                await self.page.press("Tab")
                if await self.page.run("document.activeElement.id") == element:
                    return
            self.fail(f"#{element} cannot be reached with the Tab key")

        await self.open("contract.pdf")
        await tab_to("signature")
        await self.page.press("ArrowUp")
        await tab_to("next-step")
        await self.page.press("Enter")
        await self.page.appears("#done")
        # Screen readers continue where the news is.
        self.assertEqual(await self.page.run("document.activeElement.textContent"), "The document is signed")
        await tab_to("save")
        await self.page.press("Enter")
        await self.page.until_text("#save-result", "Saved as")

    async def test_nothing_moves_if_the_user_does_not_want_that(self):
        await self.open("contract.pdf")
        await self.sign_until_the_code_is_asked_for()
        for reduced_motion in (False, True):
            await self.page.prefer(dark=False, reduced_motion=reduced_motion)
            moving = await self.page.run("document.querySelector('#waiting .dots').getAnimations().length")
            self.assertEqual(bool(moving), not reduced_motion)

    async def test_sign_another(self):
        await self.open("contract.pdf")
        await self.sign()
        await self.page.click("#sign-another")
        await self.page.appears("#start")
        await self.fake.until(lambda: self.fake.document is None)
        await self.page.drop_files(self.file("next.pdf", samples.contract()))
        await self.page.appears("#review")
        # This one came through the browser, so nobody knows where the original is.
        await self.sign()
        self.assertEqual(await self.page.text("#save"), "")

    async def test_choices_reach_the_server_and_are_remembered(self):
        self.fake.certificates = [EXPIRED, STEFAN, IOANA]
        await self.open("contract.pdf")
        # The one that is valid for longest is chosen, expired ones are not offered.
        self.assertEqual(await self.page.run("[...document.querySelectorAll('#certificate option')]"
                                             ".map(option => [option.value, option.selected])"),
                         [[STEFAN["id"], False], [IOANA["id"], True]])
        await self.page.run(f"(select => {{ select.value = '{STEFAN['id']}'; "
                            "select.dispatchEvent(new Event('input')); })(document.querySelector('#certificate'))")
        await self.page.click("#options summary")
        await self.page.type("#reason", "Sunt de acord ")
        await self.page.type("#location", " Cluj-Napoca")
        await self.page.click("[name=format][value=pades]")
        request = await self.sign()
        self.assertEqual([request[key] for key in ("certificate", "reason", "location", "format")],
                         [STEFAN["id"], "Sunt de acord", "Cluj-Napoca", "pades"])
        lines = request["appearance"]["text"].split("\n")
        self.assertEqual(lines[:2] + lines[3:], ["Digitally signed by", "Ștefan Țăranu-Test",
                                                 "Reason: Sunt de acord", "Location: Cluj-Napoca"])
        self.assertRegex(lines[2], r"^\d\d \w{3,4} 20\d\d, \d\d:\d\d GMT\+[23]$")

        # With another document, as if the program had been started again.
        await self.downloaded("contract-semnat.pdf")
        self.fake.load("other.pdf", samples.contract())
        await self.page.reload()
        await self.page.appears("#workspace")
        again = await self.sign()
        self.assertEqual([again[key] for key in ("certificate", "reason", "location", "format")],
                         [STEFAN["id"], "Sunt de acord", "Cluj-Napoca", "pades"])

    async def test_cancel(self):
        await self.open("contract.pdf")
        await self.sign_until_the_code_is_asked_for()
        await self.page.until("!document.querySelector('#cancel').disabled")
        await self.page.click("#cancel")
        await self.assert_next_step("Cancelled. Nothing was signed.", "Sign")
        self.assertEqual(self.fake.signing["error"], "cancelled")

    async def test_double_click_signs_once_and_does_not_cancel(self):
        self.fake.outcome = None
        await self.open("contract.pdf", width=400, height=800)
        x, y, _, height = await self.page.box("#next-step")
        for count in (1, 2):
            await self.page.mouse("mousePressed", x + 30, y + height / 2, clickCount=count)
            await self.page.mouse("mouseReleased", x + 30, y + height / 2, buttons=0, clickCount=count)
            await asyncio.sleep(0.2)
        await self.page.appears("#waiting")
        self.assertEqual(self.fake.signing["state"], "working")
        self.assertEqual(len(self.fake.bodies("POST /api/sign")), 1)

    async def test_failures_say_what_to_do(self):
        await self.open("contract.pdf")
        for code, notice, button in (
                ("refused", "the vTOKEN window says why", "Sign"),
                ("unsupported-form", "Print the document to a new PDF, then sign that one.", "Sign"),
                ("incomplete", "Page 2 could not be drawn reliably", "Sign"),
                ("altered", "So there is no signed copy.", "Sign"),
                ("write-failed", "Check that there is free disk space", "Sign"),
                ("internal", "Something went wrong", "Sign"),
                ("certificate-gone", "Check the name above, then press Sign again", "Sign")):
            with self.subTest(code=code):
                self.fake.outcome = code
                await self.page.click("#next-step")
                await self.assert_next_step(notice, button)
        self.fake.outcome = "done"
        await self.sign()

    async def test_refusals_say_what_to_do(self):
        self.requests_may_fail = True
        await self.open("contract.pdf")
        for refusal, notice in (((409, "busy"), "Another signature is still being made"),
                                ((404, "unknown-certificate"), "no longer in vTOKEN"),
                                ((400, "bad-request"), "Something went wrong"),
                                ((500, "internal"), "Something went wrong")):
            with self.subTest(refusal=refusal):
                self.fake.refusals["POST /api/sign"] = refusal
                await self.page.click("#next-step")
                await self.assert_next_step(notice, "Sign")
        await self.sign()

    async def test_certificate_is_gone(self):
        self.fake.certificates = [STEFAN, IOANA]
        await self.open("contract.pdf")
        await self.sign_until_the_code_is_asked_for()
        self.fake.certificates = [STEFAN, STEFAN | {"id": "d4" * 32, "label": "Ștefan Țăranu-Test 2026"}]
        self.fake.finish("certificate-gone")
        await self.assert_next_step("Choose another one, then press Sign again", "Sign")
        self.fake.outcome = "done"
        self.assertEqual((await self.sign())["certificate"], STEFAN["id"])

    async def test_sign_in_and_go_on(self):
        self.fake.token = "signed-out"
        await self.open("contract.pdf")
        await self.assert_next_step("To sign, first sign in to vTOKEN.", "Sign in to vTOKEN")
        await self.page.click("#next-step")
        await self.assert_next_step("Sign in in the vTOKEN window.", "Open the window again")
        self.assertEqual(self.fake.bodies("POST /api/app"), [{"action": "sign-in"}])
        self.fake.token = "ready"
        await self.page.until_text("#next-step", "Sign")
        await self.page.until("document.querySelector('#next-step').matches('.primary')")
        self.assertEqual(await self.page.text("#next-step"), "Sign")
        self.assertIn("Ștefan Țăranu-Test", await self.page.text("#identity"))
        # Nobody has asked for a signature yet.
        self.assertEqual(self.fake.bodies("POST /api/sign"), [])
        await self.sign()

    async def test_app_is_gone_while_signing(self):
        await self.open("contract.pdf")
        await self.sign_until_the_code_is_asked_for()
        self.fake.token = "not-running"
        self.fake.finish("not-running")
        await self.page.until_text("#notice", "vTOKEN was not running, so nothing was signed.")
        # At first the page waits a little, because vtoken-sign starts the app.
        await self.page.until("!document.querySelector('#next-step').disabled")
        self.assertEqual(await self.page.text("#next-step"), "Start vTOKEN")
        await self.page.click("#next-step")
        await self.assert_next_step("This page then continues by itself.", "Open the window again")
        # The signature that was asked for is made now.
        self.fake.outcome = "done"
        self.fake.token = "ready"
        await self.page.appears("#done")

    async def test_sign_in_has_lapsed(self):
        self.fake.outcome = "sign-in-required"
        await self.open("contract.pdf")
        await self.page.click("#next-step")
        await self.assert_next_step("vTOKEN needs you to sign in again. Nothing was signed yet.", "Sign in to vTOKEN")
        await self.page.click("#next-step")
        await self.assert_next_step("Sign in in the vTOKEN window, then press Sign again.", "Sign")
        self.fake.outcome = "done"
        await self.sign()

    async def test_app_starts_late(self):
        self.fake.token = "not-running"
        await self.open("contract.pdf")
        await self.page.until_text("#notice", "vTOKEN is starting…")
        self.assertTrue(await self.page.run("document.querySelector('#next-step').disabled"))
        self.fake.token = "ready"
        await self.page.until("!document.querySelector('#next-step').disabled")
        self.assertEqual(await self.page.text("#notice"), "")
        await self.sign()

    async def test_app_cannot_be_opened(self):
        self.requests_may_fail = True
        self.fake.token = "signed-out"
        self.fake.refusals["POST /api/app"] = (500, "internal")
        await self.open("contract.pdf")
        await self.page.click("#next-step")
        await self.assert_next_step("Start it from the application menu.", "Sign in to vTOKEN")

    async def test_all_certificates_have_expired(self):
        self.fake.certificates = [EXPIRED]
        await self.open("contract.pdf")
        await self.assert_next_step("Your certificate expired on 14 Oct 2026.", "Sign in to vTOKEN")
        await self.page.click("#next-step")
        self.fake.certificates = [EXPIRED, IOANA]
        await self.page.until_text("#certificate-name", "Ioana Popescu")
        self.assertEqual((await self.sign())["certificate"], IOANA["id"])

    async def test_reload_while_signing(self):
        await self.open("contract.pdf")
        await self.sign_until_the_code_is_asked_for()
        await self.page.reload()
        await self.page.appears("#waiting")
        self.fake.finish("done")
        await self.page.appears("#done")
        self.assertEqual(await self.downloaded("contract-semnat.pdf"), samples.contract() + b"% signed\n")

    async def test_reload_afterwards(self):
        await self.open("contract.pdf")
        await self.sign()
        await self.downloaded("contract-semnat.pdf")
        await self.page.click("#save")
        await self.page.until_text("#save-result", "Saved as")
        await self.page.reload()
        await self.page.until_text("#delivery", "The signed copy is ready: “contract-semnat.pdf” (6 kB).")
        self.assertIn("Saved as /home/stefan/Documente/contract-semnat.pdf", await self.page.text("#save-result"))
        # It is not downloaded twice unless the user wants to.
        self.assertEqual(len(self.fake.bodies("GET /api/result")), 1)
        await self.page.click("#download")
        await self.downloaded("contract-semnat.pdf")

    async def test_next_document_before_the_download_has_begun(self):
        self.fake.result_time = 1
        await self.open("contract.pdf")
        await self.sign()
        await self.page.click("#sign-another")
        await self.page.appears("#start")
        await asyncio.sleep(1.5)
        self.assertFalse(self.browser.downloads.exists() and list(self.browser.downloads.iterdir()))

    async def test_only_what_is_on_display_is_signed(self):
        self.requests_may_fail = True
        await self.open("contract.pdf", samples.contract(pages=1))
        # Asking for a picture would also tell the page, before the button does.
        await self.page.appears(".page img")
        # As if another tab had done this.
        self.fake.load("other.pdf", samples.contract(pages=1))
        await self.page.click("#next-step")
        await self.assert_next_step("A different document was opened in the meantime.", "Sign")
        self.assertEqual(await self.page.text("#name"), "other.pdf")
        await self.page.appears(".page img")
        self.fake.document = None
        await self.page.click("#next-step")
        await self.page.until_text("#start-problem", "The document was closed in the meantime.")
        self.assertEqual(self.fake.signing["state"], "idle")
        await self.page.drop_files(self.file("third.pdf", samples.contract()))
        await self.page.appears("#review")

    async def test_document_is_replaced_while_it_is_read(self):
        self.requests_may_fail = True
        await self.open("contract.pdf", samples.contract(pages=12))
        await self.page.appears(".page img")
        self.fake.load("other.pdf", samples.contract())
        await self.page.run("document.querySelector('.page:last-child').scrollIntoView()")
        await self.assert_next_step("A different document was opened in the meantime.", "Sign")
        self.assertEqual(await self.page.text("#name"), "other.pdf")

    async def test_result_cannot_be_fetched_or_saved(self):
        self.requests_may_fail = True
        await self.open("contract.pdf")
        self.fake.refusals["GET /api/result"] = (500, "internal")
        self.fake.refusals["POST /api/result/save"] = (500, "write-failed")
        await self.sign()
        await self.page.until_text("#delivery", "The document is signed, but “contract-semnat.pdf” could not be downloaded")
        await self.page.click("#save")
        await self.page.until_text("#save-result", "could not be saved next to the original")
        await self.page.click("#download")
        await self.page.until_text("#delivery", "has started")
        await self.page.click("#save")
        await self.page.until_text("#save-result", "Saved as")

    async def test_the_copy_can_be_had_even_if_the_server_is_gone(self):
        self.requests_may_fail = True
        await self.open("contract.pdf")
        await self.sign()
        await self.page.until_text("#delivery", "has started")
        await self.downloaded("contract-semnat.pdf")
        await self.fake.stop()
        await self.page.click("#save")
        await self.page.until_text("#save-result", "could not be saved next to the original")
        await self.page.click("#download")
        await self.downloaded("contract-semnat.pdf")

    async def test_the_copy_is_gone(self):
        """Another tab has closed or replaced the document as soon as it was signed."""
        self.requests_may_fail = True

        def replaced():
            self.fake.load("other.pdf", samples.contract())

        def replaced_before_the_download():
            self.fake.finish("done")
            signing = self.fake.signing
            replaced()
            self.fake.signing = signing

        def closed():
            self.fake.document = None
            self.fake.signing = {"state": "idle", "error": None, "page": None, "result": None}

        await self.open("contract.pdf")
        for happens in (replaced, replaced_before_the_download, closed):
            with self.subTest(happens.__name__):
                name = await self.page.text("#name")
                await self.sign_until_the_code_is_asked_for()
                await self.page.appears("#waiting")
                happens()
                await self.page.until("document.querySelector('#waiting').hidden && "
                                      "document.querySelector('#done').hidden")
                await self.page.until_text("#start-problem" if happens is closed else "#notice",
                                           f"“{name}” was closed or replaced in another tab before the signed copy "
                                           "arrived here. Open it and sign it again.")
                self.assertNotEqual(await self.page.text("#name"), "contract.pdf")

    async def test_preferences_cannot_be_saved(self):
        self.requests_may_fail = True
        self.fake.refusals["PUT /api/prefs"] = (500, "write-failed")
        await self.open("contract.pdf")
        await self.sign()
        self.page.complaints.remove("The preferences were not saved: write-failed")


if __name__ == "__main__":
    unittest.main()
