# SPDX-License-Identifier: GPL-3.0-or-later
"""How a document gets into the page."""

import unittest

import samples
from pagetest import PageTest


class Opening(PageTest):
    async def test_launch_code_leaves_the_address_and_a_reload_works(self):
        await self.open("contract.pdf")
        await self.page.appears("#workspace")
        history = await self.page.call("Page.getNavigationHistory")
        self.assertEqual([entry["url"] for entry in history["entries"]], ["about:blank", self.fake.origin + "/"])
        await self.page.reload()
        await self.page.appears("#workspace")
        self.assertEqual(len(self.fake.bodies("POST /api/session")), 1)

    async def test_link_works_only_once(self):
        await self.open()
        self.requests_may_fail = True
        for address in (self.fake.url, self.fake.origin + "/"):
            other = await self.browser.open(address)
            await other.appears("#expired")
            self.assertIn("The link to this page works once", await other.text("#expired"))

    async def test_choose_a_file(self):
        document = self.file("Contract nr. 5 & anexă #1 50%.pdf", samples.contract())
        await self.open()
        await self.page.choose_file("#start .choose-file", document)
        await self.page.appears("#workspace")
        self.assertEqual(await self.page.text("#name"), document.name)
        self.assertEqual(self.fake.document["name"], document.name)
        self.assertEqual(self.fake.document["path"].read_bytes(), document.read_bytes())

    async def test_drop_a_file(self):
        first, second = self.file("first.pdf", samples.contract()), self.file("second.pdf", samples.contract())
        await self.open()
        await self.page.drop_files(first, only_hover=True)
        self.assertEqual(await self.page.text("#drop"), "Release to open the PDF")
        # Both events have to be accepted, whatever comes under the pointer.
        self.assertTrue(await self.page.run("""['dragenter', 'dragover'].every(type => {
          const dataTransfer = new DataTransfer();
          dataTransfer.items.add(new File([], 'x.pdf'));
          return !document.body.dispatchEvent(new DragEvent(type, { dataTransfer, bubbles: true, cancelable: true }));
        })"""))
        await self.page.drop_files(first)
        await self.page.appears("#workspace")
        self.assertEqual(await self.page.text("#drop"), "")

        await self.page.drop_files(first, second)
        await self.page.until_text("#notice", "one at a time")
        self.assertEqual(await self.page.text("#name"), "first.pdf")
        await self.page.drop_files(second)
        await self.page.until_text("#name", "second.pdf")
        self.assertEqual(await self.page.text("#notice"), "")

    async def test_files_that_cannot_be_opened(self):
        self.requests_may_fail = True
        await self.open("contract.pdf")
        huge = self.file("huge.pdf", samples.contract())
        with huge.open("ab") as stream:
            stream.truncate(200 * 1024 * 1024 + 1)
        forbidden = self.file("forbidden.pdf", samples.contract())
        forbidden.chmod(0)
        fine = self.file("fine.pdf", samples.contract())
        for path, refusal, words in (
                (self.file("letter.docx", b"PK\3\4"), None, "is not a PDF"),
                (huge, None, "is larger than 200 MB"),
                (forbidden, None, "cannot be read"),
                (fine, (413, "too-large"), "is larger than 200 MB"),
                (fine, (415, "damaged"), "could not be opened. The file may be damaged"),
                (fine, (500, "internal"), "could not be opened")):
            with self.subTest(path=path.name, refusal=refusal):
                if refusal:
                    self.fake.refusals["PUT /api/document"] = refusal
                await self.page.drop_files(path)
                await self.page.until_text("#notice", f"“{path.name}” {words}")
                # The document from before is still there.
                self.assertEqual(await self.page.text("#name"), "contract.pdf")

    async def test_while_another_tab_waits_for_the_code(self):
        self.requests_may_fail = True
        await self.open("contract.pdf")
        self.fake.refusals["PUT /api/document"] = (409, "busy")
        await self.page.drop_files(self.file("next.pdf", samples.contract()))
        await self.page.until_text("#notice", "Another signature is still being made. Finish it or cancel it in the "
                                              "vTOKEN window, then open “next.pdf” again.")

    async def test_what_to_know_before_signing(self):
        names = ["D112.xml", "", "<b>.xml", "a & b.xml", "5.xml", "6.xml"]
        self.fake.about = {
            "form.pdf": {"xfa": True, "attachments": names[:3]},
            "many.pdf": {"attachments": names}}
        remarks = "[...document.querySelectorAll('#remarks p')].map(remark => remark.textContent)"
        await self.open("contract.pdf", width=400, height=800)
        self.assertEqual(await self.page.run(remarks), [])
        for name, *expected in (
                ("form.pdf", "This is an interactive form (XFA). You may be signing more than what is shown here, so "
                             "check the form first in the program in which it was filled in.",
                 "Files attached to this document: D112.xml, …, <b>.xml. They are signed along with it."),
                ("many.pdf", "Files attached to this document: D112.xml, …, <b>.xml, a & b.xml, 5.xml, …. They are "
                             "signed along with it.")):
            with self.subTest(name):
                self.fake.load(name, samples.contract())
                await self.page.reload()
                await self.page.until_text("#name", name)
                self.assertEqual(await self.page.run(remarks), expected)
                # Also in narrow windows, where the details are closed.
                x, y, width, height = await self.page.box("#remarks")
                self.assertTrue(0 <= y < y + height <= 800, (y, height))
        await self.sign()

    async def test_changes_are_forbidden(self):
        signature = {"field": "Signature1", "signer": "Ioana Popescu", "time": None, "reason": "", "location": "",
                     "status": "valid", "coversWholeDocument": True}
        self.fake.about["final.pdf"] = {"obstacle": "changes-forbidden", "xfa": True, "attachments": ["a.xml"],
                                        "signatures": [signature]}
        await self.open("final.pdf")
        self.assertEqual(await self.page.text("#remarks"),
                         "An earlier signature forbids any change to this document, so another signature would make it "
                         "invalid. Ask whoever signed it for a version that can still be signed.")
        self.assertIn("Ioana Popescu", await self.page.text("#signatures"))
        self.assertTrue(await self.page.run("document.querySelector('#next-step').disabled"))
        for element in ("#identity", "#place", "#options", "#copy-note", "#notice"):
            self.assertEqual(await self.page.text(element), "", element)
        self.assertFalse(await self.page.run("document.querySelector('#signature').checkVisibility()"))
        # Scrolling, zooming and the clock do not mind that there is no signature to be placed.
        await self.page.click("#next-page")
        await self.page.click("#zoom-in")
        await self.page.drop_files(self.file("contract.pdf", samples.contract()))
        await self.page.until_text("#name", "contract.pdf")
        self.assertEqual(await self.page.text("#remarks"), "")
        await self.sign()

    async def test_ambiguous_documents(self):
        """They can be looked at, as far as possible, but not signed."""
        self.fake.about["old.pdf"] = {"obstacle": "ambiguous", "damagedPages": [0]}
        await self.open("old.pdf")
        self.assertEqual(await self.page.text("#remarks"),
                         "This document is damaged or unusually built: other programs may show something else than "
                         "what you see here. That is why it cannot be signed. Print it to a new PDF, then sign that "
                         "one.")
        self.assertTrue(await self.page.run("document.querySelector('#next-step').disabled"))
        self.assertEqual(await self.page.text("#place"), "")
        # Nothing to click there: asking again would not help.
        self.assertEqual(await self.page.text(".page:nth-child(1)"), "This page could not be displayed.")
        await self.page.appears(".page:nth-child(2) img")

    async def test_not_a_pdf_at_the_start(self):
        self.requests_may_fail = True
        await self.open()
        await self.page.drop_files(self.file("photo.jpg", b"\xff\xd8"))
        await self.page.until_text("#start-problem", "“photo.jpg” is not a PDF")
        await self.page.drop_files(self.file("contract.pdf", samples.contract()))
        await self.page.appears("#workspace")

    async def test_file_from_the_command_line_cannot_be_opened(self):
        for error, words in (("not-a-pdf", "is not a PDF"), ("too-large", "is larger than 200 MB"),
                             ("unreadable", "cannot be read"), ("internal", "could not be opened")):
            with self.subTest(error=error):
                self.fake.file_problem = {"name": "Factură.pdf", "error": error}
                if error == "not-a-pdf":
                    await self.open()
                else:
                    await self.page.reload()
                await self.page.until_text("#start-problem", f"“Factură.pdf” {words}")
        await self.page.drop_files(self.file("contract.pdf", samples.contract()))
        await self.page.appears("#workspace")
        self.assertEqual(await self.page.text("#notice"), "")

    async def test_password(self):
        self.requests_may_fail = True
        self.fake.about["secret.pdf"] = {"password": "Parolă-1"}
        await self.open("secret.pdf")
        await self.page.appears("#locked")
        for password, words in (("parolă-1", "does not open the document"), ("Parolă-1", "")):
            await self.page.type("#password:focus", password)
            await self.page.press("Enter")
            if words:
                await self.page.until_text("#password-problem", words)
        await self.page.appears("#workspace")
        self.assertEqual(await self.page.run("document.querySelector('#password').value"), "")

    async def test_server_is_gone(self):
        self.requests_may_fail = True
        await self.open("contract.pdf")
        await self.fake.stop()
        await self.page.click("#next-step")
        await self.page.appears("#expired")
        self.assertIn("“Sign with vTOKEN”", await self.page.text("#expired"))

    async def test_goodbye(self):
        await self.open()
        await self.page.reload()
        await self.page.appears("#start")
        self.assertEqual(self.fake.goodbyes, 1)
        await self.page.close()
        await self.fake.until(lambda: self.fake.goodbyes == 2)

    async def test_nothing_is_loaded_from_markup_that_got_in(self):
        # Also shows that these tests would notice a violation of the policy.
        await self.open()
        await self.page.run("""document.body.insertAdjacentHTML('beforeend',
            '<p style="color: red">x</p><img src="http://192.0.2.1/x.png" onerror="window.broken = true">')""")
        for directive in ("style-src", "img-src", "script-src"):
            await self.fake.until(lambda: any("violates the following Content Security Policy directive" in text
                                              and directive in text for text in self.page.complaints))
        self.assertIsNone(await self.page.run("window.broken"))
        self.page.complaints.clear()


if __name__ == "__main__":
    unittest.main()
