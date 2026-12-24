# SPDX-License-Identifier: GPL-3.0-or-later
"""What the tests share that sign documents."""

import hashlib

import judge
from signserver import SignTest, pki

BOX = {"x": 0.5, "y": 0.25, "width": 0.375, "height": 0.125}
APPEARANCE = {"page": 0, "rect": BOX, "text": "Semnat digital de\nȘtefan Țăranu", "fontSize": 9}
KINDS = {"pkcs7": "adbe.pkcs7.detached", "pades": "ETSI.CAdES.detached"}


class SigningTest(SignTest):
    """Signs, and looks at who has signed."""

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
