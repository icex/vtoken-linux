# SPDX-License-Identifier: GPL-3.0-or-later
"""Opening documents and looking at them, up to the point of signing."""

import io
import os
import stat
import unittest

from PIL import Image

import pdfs
from pdfs import Field, Page
from signserver import SignTest, wait_for

LARGEST = 200 * 1024 * 1024
# In fractions of the page as displayed, for a field at 100, 100, 300, 150 on a
# page of 595 x 842 points.
FIELD_AS_DISPLAYED = {
    0: (100 / 595, 1 - 150 / 842, 200 / 595, 50 / 842),
    90: (100 / 842, 100 / 595, 50 / 842, 200 / 595),
    180: (1 - 300 / 595, 100 / 842, 200 / 595, 50 / 842),
    270: (1 - 150 / 842, 1 - 300 / 595, 50 / 842, 200 / 595),
}


def rect(value):
    return tuple(value[name] for name in ("x", "y", "width", "height"))


class DocumentTest(SignTest):
    def assertPageSizes(self, document, pages):
        self.assertEqual([(page["width"], page["height"]) for page in document["pages"]],
                         [page.displayed for page in pages])

    def test_description(self):
        pdf = pdfs.document([Page(), Page(842, 595)], [Field("Semnătură client", page=1)])
        path = self.home.document(pdf, "Contract de închiriere.pdf")
        document = self.open(path).state["document"]
        self.assertEqual({key: document[key] for key in ("name", "size", "canSaveNextToOriginal", "needsPassword")},
                         {"name": "Contract de închiriere.pdf", "size": len(pdf), "canSaveNextToOriginal": True,
                          "needsPassword": False})
        self.assertPageSizes(document, [Page(), Page(842, 595)])
        self.assertEqual(document["signatures"], [])

    def test_rotated_and_cropped_pages(self):
        pages = [Page(rotate=angle, crop=crop) for angle in (0, 90, 180, 270)
                 for crop in (None, (100, 200, 400, 800))]
        server = self.open()
        document = server.put_document(pdfs.document(pages)).json
        self.assertPageSizes(document, pages)
        for index, page in enumerate(pages):
            with self.subTest(page):
                picture = Image.open(io.BytesIO(server.page(index).body))
                width, height = page.displayed
                self.assertEqual(picture.size, (600, round(600 * height / width)))

    def test_empty_fields(self):
        angles = list(FIELD_AS_DISPLAYED)
        fields = [Field(f"Signature{angle}", page) for page, angle in enumerate(angles)]
        fields += [Field("Name", kind="Tx"), Field("Agree", kind="Btn")]
        document = self.open().put_document(pdfs.document([Page(rotate=angle) for angle in angles], fields)).json
        self.assertEqual([(field["name"], field["page"]) for field in document["fields"]],
                         [(f"Signature{angle}", page) for page, angle in enumerate(angles)])
        for field, angle in zip(document["fields"], angles):
            with self.subTest(angle):
                for found, expected in zip(rect(field["rect"]), FIELD_AS_DISPLAYED[angle]):
                    self.assertAlmostEqual(found, expected, places=4)

    def test_passwords(self):
        # What programs up to PDF 1.7 write, and what later ones do.
        for cipher, user, owner in (("rc4", "façade", "clé"), ("aes256", "parolă", "șef")):
            pdf = pdfs.document(password=user, owner=owner, cipher=cipher)
            for password in (user, owner):
                with self.subTest(cipher=cipher, password=password):
                    server = self.open()
                    self.assertEqual(server.put_document(pdf).json, {
                        "id": 1, "name": "contract.pdf", "size": len(pdf), "canSaveNextToOriginal": False,
                        "needsPassword": True})
                    self.assertEqual(server.page(0).error, (404, "no-document"))
                    self.assertEqual(server.sign().error, (404, "no-document"))

                    def unlock(attempt):
                        return server.request("POST", "/api/document/password", {"password": attempt})

                    self.assertEqual(unlock("password").error, (403, "wrong-password"))
                    self.assertTrue(server.state["document"]["needsPassword"])
                    document = unlock(password).json
                    self.assertPageSizes(document, [Page()])
                    self.assertEqual(document["id"], 1)  # still the same
                    self.assertEqual(server.page(0).status, 200)

    def test_no_password_is_asked_for_if_only_changes_are_restricted(self):
        document = self.open().put_document(pdfs.document(password="", owner="secret")).json
        self.assertFalse(document["needsPassword"])

    def test_damaged_documents_are_only_shown(self):
        """Poppler repairs them. Other programs could do it in another way, and show something else."""
        server = self.open()
        document = server.put_document(pdfs.with_broken_index(pdfs.document())).json
        self.assertPageSizes(document, [Page()])
        self.assertEqual((server.page(0).status, document["obstacle"]), (200, "ambiguous"))
        self.assertEqual(server.sign().error, (409, "ambiguous"))

    def test_pages_that_cannot_be_read(self):
        server = self.open()
        document = server.put_document(pdfs.document([None, Page(300, 200), None])).json
        # Poppler moves them to the end.
        self.assertEqual([page["damaged"] for page in document["pages"]], [False, True, True])
        self.assertEqual((server.page(0).status, server.page(1).error), (200, (400, "damaged-page")))
        self.assertEqual(document["obstacle"], "ambiguous")

    def test_documents_with_two_indexes(self):
        """Programs go by the first one until something is added to the file, such as a signature. The page always
        shows what would be signed."""
        ordinary, other = pdfs.document(), pdfs.document([Page(rotate=180)])
        server = self.open()
        looks = []
        for pdf, obstacle in ((ordinary, None), (pdfs.linearized(ordinary), None),
                              (pdfs.linearized(ordinary, other), "ambiguous")):
            self.assertEqual(server.put_document(pdf).json["obstacle"], obstacle)
            looks.append(server.page(0).body)
        self.assertEqual(looks, looks[:1] * 3)

    def test_what_to_know_before_signing(self):
        server = self.open()

        def about(pdf):
            document = server.put_document(pdf).json
            return document["obstacle"], document["xfa"], document["attachments"]

        self.assertEqual(about(pdfs.document()), (None, False, []))
        self.assertEqual(about(pdfs.document(attachments=["D112.xml", "a\\nb.txt"])),
                         (None, False, ["D112.xml", "a b.txt"]))
        pinned = "".join(f"<< /Type /Annot /Subtype /FileAttachment /Rect [9 9 29 29] /F 4 /FS << /Type /Filespec "
                         f"/F ({name}) /EF << /F 5 0 R >> >> >>" for name in ("D112.xml", "pinned.xml"))
        self.assertEqual(about(pdfs.document([Page(notes=pinned)], attachments=["D112.xml"]))[2],
                         ["D112.xml", "pinned.xml"])
        self.assertEqual(about(pdfs.document(fields=[Field("Name", kind="Tx")], form_extra="/XFA [(a) 3 0 R]")),
                         (None, True, []))

    def test_changes_that_are_forbidden(self):
        server = self.open()
        for index in pdfs.INDEXES:
            for field, forbidden in ((pdfs.signed_field("A"), False), (pdfs.signed_field("A", "DocMDP", 1), True),
                                     (pdfs.signed_field("A", "DocMDP", 2), False),
                                     (pdfs.signed_field("A", "FieldMDP", 1), True),
                                     (pdfs.signed_field("A", lock=1), True), (pdfs.signed_field("A", lock=3), False)):
                with self.subTest(index=index, field=field):
                    pdf = pdfs.document(fields=[Field("Client"), field], index=index)
                    self.assertEqual(server.put_document(pdf).json["obstacle"],
                                     "changes-forbidden" if forbidden else None)
                    if forbidden:
                        self.assertEqual(server.sign().error, (409, "changes-forbidden"))

    def test_fields_that_the_form_does_not_list(self):
        """Nobody would find a signature there."""
        pdf = pdfs.document(fields=[Field("Client"), Field("Bank", rect=(100, 300, 300, 350))])
        listed, = {part for part in pdf.split(b"/Fields ")[1:]}
        numbers = listed[:listed.index(b"]") + 1]
        shorter = pdf.replace(numbers, numbers.split(b" 0 R")[0] + b" 0 R]" + b" " * 6)
        self.assertEqual(len(shorter), len(pdf))
        self.assertEqual([one["name"] for one in self.open().put_document(shorter).json["fields"]], ["Client"])

    def test_fields_that_are_not_offered(self):
        """A request only says the name. And what a field shows disappears with
        the signature: then what it covers could be seen for the first time."""
        client, bank, other = Field("Client"), (100, 300, 300, 350), (100, 500, 300, 550)
        for name, fields in (("something in it", [Field("Bank", rect=bank, picture="0 0 50 50 re f")]),
                             ("something under it", [Field("Bank", rect=bank, picture="1 g 0 0 200 50 re f")]),
                             ("the same name twice", [Field("Bank", rect=bank), Field("Bank", rect=other)]),
                             ("the name of a signed one", [Field("Bank", rect=bank), pdfs.signed_field("Bank")])):
            with self.subTest(name):
                server = self.open()
                document = server.put_document(pdfs.document(fields=[client, *fields])).json
                self.assertEqual([field["name"] for field in document["fields"]], ["Client"])
                self.assertEqual(server.sign(field="Bank").error, (400, "bad-request"))

    def test_fields_with_an_empty_picture(self):
        document = self.open().put_document(pdfs.document(fields=[Field("Client", picture="% empty")])).json
        self.assertEqual([field["name"] for field in document["fields"]], ["Client"])

    def test_the_same_signed_document_many_times(self):
        """NSS shares certificates between documents, and Poppler lends it their memory."""
        server = self.open()
        server.put_document(pdfs.document())
        for _ in range(2):
            server.sign()
            self.assertEqual(server.outcome()["state"], "done")
            pdf = server.result()
            server.put_document(pdf)
        # Now they are signatures of somebody else.
        self.app("certificates", "other", "ca")
        wait_for(lambda: [one["name"] for one in server.state["certificates"]] == ["Ioana Popescu: Test"], "a new holder")
        for _ in range(4):
            self.assertEqual([one["status"] for one in server.put_document(pdf).json["signatures"]], ["valid"] * 2)

    def test_what_is_not_a_document_leaves_the_former_one(self):
        server = self.open()
        server.put_document(pdfs.document(), "first.pdf")
        for content, code in ((b"", "not-a-pdf"), (b"text", "not-a-pdf"), (b"\0" * 5000, "not-a-pdf"),
                              (b"%PDF-1.7\n", "damaged"), (pdfs.document([]), "damaged"),
                              (pdfs.document([None, None]), "damaged"), (pdfs.document()[:300], "damaged")):
            with self.subTest(content[:20], size=len(content)):
                self.assertEqual(server.put_document(content).error, (415, code))
        self.assertEqual(server.state["document"]["name"], "first.pdf")

    def test_size_limit(self):
        server = self.open()

        pdf = pdfs.with_broken_index(pdfs.document())
        megabyte = b"%" + b"x" * (1024 * 1024 - 2) + b"\n"

        def put(size):
            """Uploads a PDF with a comment that fills it up to this size."""
            whole, rest = divmod(size - len(pdf), len(megabyte))
            pieces = [pdf[:9], *[megabyte] * whole, b"%" + b"x" * (rest - 2) + b"\n", pdf[9:]]
            return server.request("PUT", "/api/document?name=large.pdf", pieces)

        self.assertEqual(put(LARGEST).json["size"], LARGEST)
        self.assertEqual(put(LARGEST + 1).error, (413, "too-large"))
        self.assertEqual(server.state["document"]["size"], LARGEST)

    def test_names(self):
        server = self.open()
        for sent, shown in (("../../etc/passwd", "passwd"), ("C:\\Acte\\contract.pdf", "contract.pdf"),
                            ("fdp.exe\u202egnp.pdf", "fdp.exegnp.pdf"), ("Σύμβαση №7 & anexă.pdf",) * 2,
                            ("", "document.pdf")):
            with self.subTest(sent):
                self.assertEqual(server.put_document(pdfs.document(), sent).json["name"], shown)

    def test_pages_that_are_not_there(self):
        server = self.open()
        self.assertEqual(server.page(0).error, (404, "no-document"))
        document = server.put_document(pdfs.document()).json["id"]
        self.assertEqual(server.page(1).error, (404, "not-found"))
        for page, query in (("0", "width=49"), ("0", "width=3001"), ("0", "width="), ("0", ""), ("-1", "width=100"),
                            ("x", "width=100"), ("", "width=100")):
            with self.subTest(page=page, query=query):
                self.assertEqual(server.request("GET", f"/api/pages/{page}?document={document}&{query}").error,
                                 (400, "bad-request"))
        for query in ("width=100", "width=100&document=", "width=100&document=x"):
            with self.subTest(query):
                self.assertEqual(server.request("GET", f"/api/pages/0?{query}").error, (400, "bad-request"))

    def test_pages_of_the_document_before(self):
        server = self.open()
        before = server.put_document(pdfs.document()).json["id"]
        now = server.put_document(pdfs.document()).json["id"]
        self.assertNotEqual(before, now)
        path = "/api/pages/0?width=100&document="
        self.assertEqual(server.request("GET", f"{path}{before}").error, (409, "other-document"))
        self.assertEqual(server.request("GET", f"{path}{now}").status, 200)

    def test_closing(self):
        server = self.open(self.home.document(pdfs.document()))
        self.assertEqual(server.request("DELETE", "/api/document").status, 204)
        self.assertIsNone(server.state["document"])


class CommandLineTest(SignTest):
    def test_a_relative_path(self):
        self.home.document(pdfs.document())
        document = self.open("contract.pdf", cwd=self.home.documents).state["document"]
        self.assertTrue(document["canSaveNextToOriginal"])

    @unittest.skipIf(os.getuid() == 0, "root may write everywhere")
    def test_a_folder_that_cannot_be_written_to(self):
        path = self.home.document(pdfs.document())
        path.parent.chmod(0o500)
        self.addCleanup(path.parent.chmod, 0o700)
        self.assertFalse(self.open(path).state["document"]["canSaveNextToOriginal"])

    def test_files_that_cannot_be_opened(self):
        large = self.home.document(b"%PDF-1.7\n", "large.pdf")
        os.truncate(large, LARGEST + 1)
        for path, code in ((self.home.document(b"text", "text.pdf"), "not-a-pdf"), (large, "too-large"),
                           (self.home.documents / "missing.pdf", "unreadable"), (self.home.documents, "unreadable")):
            with self.subTest(code):
                server = self.open(path)
                state = server.state
                self.assertIsNone(state["document"])
                self.assertEqual(state["fileProblem"], {"name": path.name, "error": code})
                server.put_document(pdfs.document())
                self.assertIsNone(server.state["fileProblem"])


class PreferencesTest(SignTest):
    def test_they_are_remembered(self):
        prefs = {"reason": "Aprobare", "place": {"x": 0.5}, "text": "ăâîșț"}
        server = self.open()
        self.assertEqual(server.state["prefs"], {})
        self.assertEqual(server.request("PUT", "/api/prefs", prefs).status, 204)
        self.assertEqual(server.state["prefs"], prefs)
        self.assertEqual(self.open().state["prefs"], prefs)
        file = self.home.settings.parent / "vtoken/sign.json"
        self.assertEqual(stat.S_IMODE(file.stat().st_mode), 0o600)

    def test_what_is_refused(self):
        server = self.open()
        for body, error in ((b"[]", (400, "bad-request")), (b"{", (400, "bad-request")),
                            ({"reason": "x" * 16 * 1024}, (413, "too-large"))):
            self.assertEqual(server.request("PUT", "/api/prefs", body).error, error)
        self.assertEqual(server.state["prefs"], {})

    def test_language(self):
        server = self.open()
        for setting, language in (("ro", "ro"), ("", "en"), ("sq", "sq"), ("pt_BR", "en"), ("fr", "fr")):
            self.home.settings.write_text(f"[Session]\nClientId=x\n[General]\nLanguage={setting}\n")
            self.assertEqual(server.state["language"], language)


if __name__ == "__main__":
    unittest.main()
