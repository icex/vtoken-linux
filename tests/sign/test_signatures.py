# SPDX-License-Identifier: GPL-3.0-or-later
"""Real signatures, made through the PKCS#11 module, and what becomes of them."""

import hashlib
import io
import re
import unittest

from PIL import Image, ImageChops

import judge
import pdfs
from pdfs import Field, Page
from signserver import SignTest, pki, wait_for

BOX = {"x": 0.5, "y": 0.25, "width": 0.375, "height": 0.125}
APPEARANCE = {"page": 0, "rect": BOX, "text": "Semnat digital de\nȘtefan Țăranu", "fontSize": 9}
KINDS = {"pkcs7": "adbe.pkcs7.detached", "pades": "ETSI.CAdES.detached"}


def pages(server, count):
    """What every page looks like."""
    return [Image.open(io.BytesIO(server.page(index).body)) for index in range(count)]


class SignatureTest(SignTest):
    def assertMadeBy(self, signature, holder, kind="pkcs7"):
        self.assertEqual(signature.kind, KINDS[kind])
        self.assertEqual(judge.signer(signature, pki() / "root.pem"), (pki() / f"{holder}.pem").read_text())
        # Ties the signature to this very certificate; PAdES demands it.
        self.assertIn("signingCertificateV2", judge.signed_attributes(signature))
        self.assertIn(hashlib.sha256((pki() / f"{holder}.der").read_bytes()).digest(), signature.cms)

    def sign(self, server, **changes):
        """Signs what is open, and returns the signed copy."""
        self.assertEqual(server.sign(**changes).status, 202)
        outcome = server.outcome()
        self.assertEqual((outcome["state"], outcome["error"]), ("done", None))
        pdf = server.result()
        self.assertEqual(outcome["result"]["size"], len(pdf))
        return pdf

    def test_both_formats(self):
        original = pdfs.document()
        server = self.open(self.home.document(original))
        for kind in KINDS:
            with self.subTest(kind):
                pdf = self.sign(server, format=kind, appearance=APPEARANCE, reason="Aprobare în ședință",
                                location="Târgu Mureș")
                self.assertTrue(pdf.startswith(original))
                signature, = judge.signatures(pdf)
                self.assertEqual(signature.end, len(pdf))
                self.assertMadeBy(signature, "user", kind)
                result = server.get("/api/sign")["result"]
                self.assertRegex(result["signature"].pop("time"), r"\A\d{4}-\d\d-\d\dT\d\d:\d\d:\d\dZ\Z")
                self.assertEqual(result, {
                    "name": "contract-signed.pdf", "size": len(pdf), "savedTo": None,
                    "signature": {"field": "Signature1", "signer": "Ștefan Țăranu-Test", "reason": "Aprobare în ședință",
                                  "location": "Târgu Mureș", "status": "valid", "coversWholeDocument": True}})
        self.assertEqual(self.app("count", "sign"), "2")
        self.assertEqual(self.app("violations"), "")

    def test_a_second_signature_leaves_the_first_one_valid(self):
        server = self.open()
        server.put_document(pdfs.document())
        first = self.sign(server, appearance=APPEARANCE)
        server.put_document(first)
        self.app("certificates", "other", "ca")
        wait_for(lambda: [one["name"] for one in server.state["certificates"]] == ["Ioana Popescu: Test"], "a new holder")
        second = self.sign(server, format="pades", appearance=APPEARANCE | {"rect": BOX | {"y": 0.5}})

        self.assertTrue(second.startswith(first))
        former, latter = judge.signatures(second)
        self.assertEqual((former.end, latter.end), (len(first), len(second)))
        self.assertMadeBy(former, "user", "pkcs7")
        self.assertMadeBy(latter, "other", "pades")
        described = server.put_document(second).json["signatures"]
        self.assertEqual([(one["signer"], one["status"], one["coversWholeDocument"]) for one in described],
                         [("Ștefan Țăranu-Test", "valid", False), ("Ioana Popescu: Test", "valid", True)])

    def test_changes_after_signing_are_noticed(self):
        server = self.open()
        server.put_document(pdfs.document())
        pdf = self.sign(server)
        forged = pdf.replace(b"(page 1)", b"(page 7)", 1)
        self.assertEqual([one["status"] for one in server.put_document(forged).json["signatures"]], ["invalid"])

    def test_it_appears_where_the_page_shows_it(self):
        layout = [Page(rotate=angle, crop=crop) for angle in (0, 90, 180, 270) for crop in (None, (100, 200, 500, 800))]
        original = pdfs.document(layout)
        server = self.open()
        for index, page in enumerate(layout):
            with self.subTest(page):
                server.put_document(original)
                before = pages(server, len(layout))
                server.put_document(self.sign(server, appearance=APPEARANCE | {"page": index}))
                changes = [ImageChops.difference(old, new).getbbox()
                           for old, new in zip(before, pages(server, len(layout)))]
                self.assertBox(changes.pop(index), before[index].size)
                self.assertEqual(changes, [None] * len(changes))

    def assertBox(self, found, size, box=None):
        box = box or BOX
        expected = (box["x"], box["y"], box["x"] + box["width"], box["y"] + box["height"])
        for value, fraction, length in zip(found, expected, size * 2):
            self.assertAlmostEqual(value, fraction * length, delta=2)

    def test_existing_fields(self):
        original = pdfs.document([Page(rotate=90)], [Field("Client"), Field("Bank", rect=(100, 300, 300, 350))])
        server = self.open()
        field = server.put_document(original).json["fields"][1]
        before, = pages(server, 1)
        pdf = self.sign(server, field="Bank", appearance=APPEARANCE | {"rect": field["rect"]})
        document = server.put_document(pdf).json
        self.assertEqual([one["field"] for one in document["signatures"]], ["Bank"])
        self.assertEqual([one["name"] for one in document["fields"]], ["Client"])
        after, = pages(server, 1)
        self.assertBox(ImageChops.difference(before, after).getbbox(), before.size, field["rect"])
        self.assertMadeBy(judge.signatures(pdf)[0], "user")

    def test_existing_fields_on_turned_pages(self):
        """They come out like new signatures in the same place."""
        for angle in (0, 90, 180, 270):
            with self.subTest(angle):
                rect = (300, 100, 350, 300) if angle % 180 else (100, 300, 300, 350)
                original = pdfs.document([Page(rotate=angle)], [Field("Client"), Field("Bank", rect=rect)])
                server = self.open()
                field = server.put_document(original).json["fields"][1]
                self.assertEqual(field["rotation"], 0)
                appearance = APPEARANCE | {"rect": field["rect"]}
                looks = []
                for name in ("Bank", None):
                    server.put_document(original)
                    signed = server.put_document(self.sign(server, field=name, appearance=appearance)).json
                    self.assertEqual([one["status"] for one in signed["signatures"]], ["valid"])
                    looks += pages(server, 1)
                self.assertEqual(*looks)

    def test_fields_of_signed_documents_stay_as_they_are(self):
        """Moving them could invalidate the other signatures, so the text is turned like the page."""
        rect = (100, 300, 300, 350)
        texts = []
        for angle in (0, 90, 180, 270):
            with self.subTest(angle):
                server = self.open()
                server.put_document(pdfs.document([Page(rotate=angle)], [Field("Client"), Field("Bank", rect=rect)]))
                first = self.sign(server, field="Client")
                field, = server.put_document(first).json["fields"]
                self.assertEqual((field["name"], field["rotation"]), ("Bank", angle))
                before, = pages(server, 1)

                second = self.sign(server, field="Bank", appearance=APPEARANCE | {"rect": field["rect"]})
                places = re.findall(rb"/Rect ?\[([^]]*)\]", second[len(first):])
                self.assertEqual([tuple(map(float, place.split())) for place in places], [rect])
                server.put_document(second)
                after, = pages(server, 1)
                changes = ImageChops.difference(before, after).convert("L").rotate(angle, expand=True)
                black = changes.point(lambda value: 255 * (value > 160)).getbbox()
                texts.append([length / whole for length, whole in zip(black, changes.size * 2)])
        for text in texts:
            for one, other in zip(text, texts[0]):
                self.assertAlmostEqual(one, other, delta=0.01)

    def test_invisible(self):
        server = self.open()
        server.put_document(pdfs.document(fields=[Field("Client")]))
        before = pages(server, 1)
        for field in (None, "Client"):
            with self.subTest(field=field):
                pdf = self.sign(server, field=field)
                self.assertMadeBy(judge.signatures(pdf)[0], "user")
                other = self.open()
                other.put_document(pdf)
                self.assertEqual(pages(other, 1), before)

    def test_the_name_of_a_field_is_not_taken_twice(self):
        server = self.open()
        server.put_document(pdfs.document(fields=[Field("Signature1", kind="Tx"), Field("Signature2")]))
        self.sign(server)
        self.assertEqual(server.get("/api/sign")["result"]["signature"]["field"], "Signature3")

    def test_every_kind_of_form(self):
        """Other programs find the signature only if the form in the catalog lists its field."""
        fields = [Field("Client", rect=(100, 300, 300, 350)), Field("Name", kind="Tx")]
        for index in pdfs.INDEXES:
            for form in pdfs.FORMS:
                original = pdfs.document(fields=fields, index=index, form=form)
                server = self.open()
                for name in (None, "Client"):
                    with self.subTest(index=index, form=form, field=name):
                        server.put_document(original)
                        pdf = self.sign(server, field=name, appearance=APPEARANCE)
                        self.assertTrue(pdf.startswith(original))
                        self.assertEqual(judge.Form(pdf).signature, name or "Signature1")
                        self.assertRegex(pdf[len(original):], rb"/SigFlags 3")
                        self.assertMadeBy(judge.signatures(pdf)[0], "user")

    def test_every_kind_of_encryption(self):
        """What other programs read afterwards is what was there before, and the new signature."""
        fields = [Field("Client", rect=(100, 300, 300, 350)), Field("Name", kind="Tx")]
        look = "/F1 12 Tf 0 g"
        for index in pdfs.INDEXES:
            for cipher in pdfs.CIPHERS:
                for form in pdfs.FORMS:
                    with self.subTest(index=index, cipher=cipher, form=form):
                        encryption = pdfs.encryption("user", "owner", cipher)
                        original = pdfs.document(fields=fields, form=form, form_extra=f"/DA ({look}) /SigFlags 0",
                                                 catalog_extra="/Lang (ro) ", password="user", cipher=encryption,
                                                 index=index)
                        self.assertSignable(original, encryption, ("user", "owner"), look)

    def assertSignable(self, original, encryption, passwords, look):
        """Signs with one password in a new field, then with the other in an existing one."""
        server = self.open()
        pdf, names = original, ["Client", "Name"]
        for field, password in zip((None, "Client"), passwords):
            server.put_document(pdf)
            document = server.request("POST", "/api/document/password", {"password": password}).json
            self.assertIsNone(document["obstacle"])
            self.assertEqual([one["name"] for one in document["fields"]], ["Client"])
            before, pdf = pdf, self.sign(server, field=field, appearance=APPEARANCE)
            self.assertTrue(pdf.startswith(before))
            names += [] if field else ["Signature1"]
            form = judge.Form(pdf, encryption)
            self.assertEqual((form.signature, form.names), (field or "Signature1", names))
            self.assertIn(f"/DA ({look})".encode(), form.text)
        for signature in judge.signatures(pdf):
            self.assertMadeBy(signature, "user")
        server.put_document(pdf)
        document = server.request("POST", "/api/document/password", {"password": passwords[0]}).json
        self.assertEqual(sorted((one["field"], one["status"]) for one in document["signatures"]),
                         [("Client", "valid"), ("Signature1", "valid")])
        self.assertEqual(document["fields"], [])

    def test_restricted_documents(self):
        """They open without a password, as most encrypted documents do."""
        for index in pdfs.INDEXES:
            for cipher in pdfs.CIPHERS:
                for fields in ((), (Field("Name", kind="Tx"),)):
                    with self.subTest(index=index, cipher=cipher, fields=len(fields)):
                        pdf = pdfs.document(fields=fields, form="own list", password="", owner="x", cipher=cipher,
                                            index=index)
                        server = self.open()
                        for number in range(2):
                            document = server.put_document(pdf).json
                            self.assertEqual((document["needsPassword"], document["obstacle"]), (False, None))
                            pdf = self.sign(server, appearance=APPEARANCE | {"rect": BOX | {"y": 0.25 * number}})
                        self.assertEqual([one["status"] for one in server.put_document(pdf).json["signatures"]],
                                         ["valid"] * 2)

    def test_signatures_of_other_programs(self):
        server = self.open()
        pdf = pdfs.document(fields=[Field("Bank", extra=pdfs.UNSIGNED)])
        for kind, original in (("ordinary", pdf), ("linearized", pdfs.linearized(pdf))):
            with self.subTest(kind):
                signed = pdfs.signed(original, pki() / "other.pem", pki() / "other.key")
                signature, = server.put_document(signed).json["signatures"]
                self.assertEqual((signature["signer"], signature["status"], signature["coversWholeDocument"]),
                                 ("Ioana Popescu: Test", "valid", True))

    def test_broken_certificates(self):
        """The one behind it stays in the memory of NSS, for the next document that contains it."""
        original = pdfs.document(fields=[Field("Bank", extra=pdfs.UNSIGNED)])
        server = self.open()
        for broken in (True, False, True, False):
            signed = pdfs.signed(original, pki() / "other.pem", pki() / "other.key", broken_certificate=broken)
            signature, = server.put_document(signed).json["signatures"]
            self.assertEqual((signature["signer"], signature["status"]), ("Ioana Popescu: Test", "valid"))

    def test_pages_on_which_something_is_missing(self):
        """Nobody should sign what they cannot see, so the app is not even asked."""
        server = self.open()
        server.put_document(pdfs.document([Page(), Page(more="/Picture Do")]))
        self.assertEqual(server.sign().status, 202)
        self.assertEqual(server.outcome(), {"state": "failed", "error": "incomplete", "page": 1, "result": None})
        self.assertEqual(self.app("count", "sign"), "0")

    def test_tables_for_asian_characters(self):
        """Such a document counts on every program having them. Our packages bring them along, and Poppler looks
        for them there; that is why an empty directory makes a difference."""
        font = ("/F2 << /Type /Font /Subtype /Type0 /BaseFont /SimSun /Encoding /GBK-EUC-H /DescendantFonts [<< "
                "/Type /Font /Subtype /CIDFontType2 /BaseFont /SimSun "
                "/CIDSystemInfo << /Registry (Adobe) /Ordering (GB1) /Supplement 2 >> /FontDescriptor << "
                "/Type /FontDescriptor /FontName /SimSun /Flags 4 /FontBBox [0 -141 1000 859] /ItalicAngle 0 "
                "/Ascent 859 /Descent -141 /CapHeight 683 /StemV 80 >> >>] >>")
        document = pdfs.document([Page(fonts=font, more="BT /F2 24 Tf 72 700 Td <BACFCDAC> Tj ET")])
        ours = self.home.path / "share/vtoken/poppler"
        self.sign(self.open(self.home.document(document)))
        ours.mkdir(parents=True)
        server = self.open(self.home.document(document))
        self.assertEqual(server.sign().status, 202)
        self.assertEqual(server.outcome()["error"], "incomplete")
        ours.rmdir()
        ours.symlink_to("/usr/share/poppler")
        self.sign(self.open(self.home.document(document)))

    def test_copies_that_look_different(self):
        """Poppler adds the signature to a list that belongs to both pages, so it would be on both."""
        original = pdfs.document([Page(), Page()], shared_annotations=True)
        server = self.open()
        server.put_document(original)
        self.assertEqual(server.sign(appearance=APPEARANCE).status, 202)
        self.assertEqual(server.outcome(), {"state": "failed", "error": "altered", "page": None, "result": None})
        self.assertEqual(server.request("GET", "/api/result").error, (404, "no-result"))
        # As long as nobody can see it, it can be on as many pages as it wants.
        self.assertTrue(self.sign(server).startswith(original))

    def test_missing_fonts(self):
        """Poppler remembers what it has chosen for them. That can change what
        it chooses for others, so the document may look different the next time."""
        def font(flags):
            return ("<< /Type /Font /Subtype /TrueType /BaseFont /Missing /Encoding /WinAnsiEncoding /FontDescriptor "
                    f"<< /Type /FontDescriptor /FontName /Missing /Flags {flags} >> >>")
        ordinary, bold = 32, 32 | 1 << 18
        page = Page(more="BT /A 30 Tf 50 300 Td (First) Tj /B 30 Tf 0 50 Td (Second) Tj ET",
                    fonts=f"/A {font(bold)} /B {font(ordinary)}")
        server = self.open()
        server.put_document(pdfs.document([page]))
        self.sign(server, appearance=APPEARANCE)

    def test_documents_that_need_care(self):
        for name, original, password in (
                ("linearized", pdfs.linearized(pdfs.document()), None),
                ("RC4", pdfs.document(password="façade", owner="clé", cipher="rc4"), "façade"),
                ("AES", pdfs.document(password="parolă", owner="șef"), "parolă"),
                ("AES, opened by its owner", pdfs.document(password="parolă", owner="șef"), "șef"),
                ("restricted", pdfs.document(password="", owner="șef"), None)):
            with self.subTest(name):
                server = self.open()
                server.put_document(original)
                if password:
                    server.request("POST", "/api/document/password", {"password": password})
                pdf = self.sign(server, appearance=APPEARANCE, reason="Aprobare în ședință")
                self.assertTrue(pdf.startswith(original))
                signature, = judge.signatures(pdf)
                self.assertEqual(signature.end, len(pdf))
                self.assertMadeBy(signature, "user")
                document = server.put_document(pdf).json
                if password:
                    self.assertTrue(document["needsPassword"])
                    document = server.request("POST", "/api/document/password", {"password": password}).json
                self.assertEqual([(one["status"], one["reason"]) for one in document["signatures"]],
                                 [("valid", "Aprobare în ședință")])

    def test_what_comes_before_the_document_is_left_out(self):
        original = pdfs.document()
        server = self.open()
        server.put_document(b"\r\n\r\n" + original)
        pdf = self.sign(server)
        self.assertTrue(pdf.startswith(original))
        self.assertMadeBy(judge.signatures(pdf)[0], "user")

    def test_requests_that_make_no_sense(self):
        server = self.open()
        self.assertEqual(server.sign().error, (404, "no-document"))
        server.put_document(pdfs.document(fields=[Field("Client"), Field("Name", kind="Tx")]))
        for changes in (
                {"document": None}, {"document": "1"}, {"format": "xades"}, {"format": None}, {"reason": None}, {"location": 1}, {"certificate": None},
                {"field": "Name"}, {"field": ""}, {"field": "nothing"}, {"field": 1}, {"appearance": "none"},
                *({"appearance": APPEARANCE | change} for change in (
                    {"page": -1}, {"page": 1}, {"page": 0.5}, {"page": None}, {"text": " \n"}, {"text": None},
                    {"fontSize": 0}, {"fontSize": 73}, {"fontSize": "9"}, {"rect": None})),
                *({"appearance": APPEARANCE | {"rect": BOX | change}} for change in (
                    {"x": -0.1}, {"x": 0.7}, {"y": 0.9}, {"width": 0}, {"height": 0}, {"height": None}))):
            with self.subTest(changes):
                self.assertEqual(server.sign(**changes).error, (400, "bad-request"))
        for certificate in ("", "00" * 32, "x"):
            self.assertEqual(server.sign(certificate=certificate).error, (404, "unknown-certificate"))
        for document in (0, server.state["document"]["id"] + 1):
            self.assertEqual(server.sign(document=document).error, (409, "other-document"))
        self.assertEqual(server.request("POST", "/api/sign", b"{").error, (400, "bad-request"))
        self.assertEqual(server.get("/api/sign"), {"state": "idle", "error": None, "page": None, "result": None})
        self.assertEqual(self.app("count", "sign"), "0")


class ResultTest(SignTest):
    def signed(self, *arguments):
        server = self.open(*arguments)
        self.assertEqual(server.sign().status, 202)
        self.assertEqual(server.outcome()["state"], "done")
        return server

    def test_download(self):
        self.home.settings.write_text("[General]\nLanguage=ro\n")
        server = self.signed(self.home.document(pdfs.document(), 'Ședință "A".pdf'))
        answer = server.request("GET", "/api/result")
        self.assertEqual(answer.headers["Content-Type"], "application/pdf")
        self.assertEqual(answer.headers["Content-Disposition"],
                         "attachment; filename=\"_edin__ _A_-semnat.pdf\"; "
                         "filename*=UTF-8''%C8%98edin%C8%9B%C4%83%20%22A%22-semnat.pdf")
        self.assertTrue(answer.body.startswith(pdfs.document()))

    def test_saving_next_to_the_original(self):
        original = self.home.document(pdfs.document())
        occupied = self.home.document(b"mine", "contract-signed.pdf")
        server = self.signed(original)
        answer = server.request("POST", "/api/result/save")
        saved = self.home.documents / "contract-signed (1).pdf"
        self.assertEqual(answer.json, {"path": str(saved)})
        self.assertEqual(server.get("/api/sign")["result"]["savedTo"], str(saved))
        self.assertEqual(saved.read_bytes(), server.result())
        self.assertEqual((original.read_bytes(), occupied.read_bytes()), (pdfs.document(), b"mine"))
        # Asking twice, in another tab or after a reload, does not make a second copy.
        self.assertEqual(server.request("POST", "/api/result/save").json, {"path": str(saved)})
        self.assertEqual(len(list(self.home.documents.iterdir())), 3)

    def test_nothing_to_deliver(self):
        server = self.open(self.home.document(pdfs.document()))
        for method, path in (("GET", "/api/result"), ("POST", "/api/result/save")):
            self.assertEqual(server.request(method, path).error, (404, "no-result"))

    def test_an_uploaded_document_has_no_place(self):
        server = self.open()
        server.put_document(pdfs.document())
        server.sign()
        server.outcome()
        self.assertEqual(server.request("POST", "/api/result/save").error, (409, "no-path"))

    def test_another_document_takes_the_place_of_the_result(self):
        server = self.signed(self.home.document(pdfs.document()))
        self.assertEqual(server.put_document(b"text").error, (415, "not-a-pdf"))
        self.assertEqual(server.get("/api/sign")["state"], "done")
        server.put_document(pdfs.document())
        self.assertEqual(server.get("/api/sign")["state"], "idle")
        self.assertEqual(server.request("GET", "/api/result").error, (404, "no-result"))


if __name__ == "__main__":
    unittest.main()
