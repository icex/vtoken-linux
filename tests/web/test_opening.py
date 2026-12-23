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
                (fine, (500, "internal"), "could not be opened")):
            with self.subTest(path=path.name, refusal=refusal):
                if refusal:
                    self.fake.refusals["PUT /api/document"] = refusal
                await self.page.drop_files(path)
                await self.page.until_text("#notice", f"“{path.name}” {words}")
                # The document from before is still there.
                self.assertEqual(await self.page.text("#name"), "contract.pdf")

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
