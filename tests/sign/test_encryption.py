# SPDX-License-Identifier: GPL-3.0-or-later
"""Signatures in encrypted documents. Apart from the others, because there are many kinds of these."""

import unittest

import judge
import pdfs
from pdfs import Field
from signing import APPEARANCE, BOX, SigningTest


class EncryptionTest(SigningTest):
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


if __name__ == "__main__":
    unittest.main()
