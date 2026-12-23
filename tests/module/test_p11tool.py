#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The module under GnuTLS: p11tool has to find what is on the token and sign
with it.

    test_p11tool.py P11TOOL MODULE PKI_DIR
"""

import os
import pathlib
import subprocess
import sys
import unittest
import urllib.parse

from cryptography import x509

HERE = pathlib.Path(__file__).parent
P11TOOL, MODULE, PKI = sys.argv[1], sys.argv[2], pathlib.Path(sys.argv[3])
USER = "pkcs11:token=Paperless%20vToken;object=" + urllib.parse.quote("Ștefan Țăranu-Test")


class P11ToolTest(unittest.TestCase):
    def setUp(self):
        self.app = subprocess.Popen([sys.executable, HERE / "fake_app.py", PKI], text=True,
                                    stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.addCleanup(self.app.communicate)  # ends it as well
        self.environment = os.environ | {"VTOKEN_SOCKET": self.app.stdout.readline().strip()}
        self.tell("certificates user ca")

    def tell(self, command):
        print(command, file=self.app.stdin, flush=True)
        return self.app.stdout.readline().strip()

    def p11tool(self, *arguments):
        result = subprocess.run([P11TOOL, "--batch", "--provider", MODULE, *arguments], env=self.environment,
                                stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                text=True, timeout=60)
        self.assertEqual(result.returncode, 0, result.stdout)
        self.assertEqual(self.tell("violations"), "")
        return result.stdout

    def test_lists_everything(self):
        listing = self.p11tool("--list-all")
        self.assertEqual(listing.count("Type: X.509 Certificate (RSA-2048)"), 2)
        self.assertEqual(listing.count("Type: Private key (RSA-2048)"), 1)
        self.assertEqual(listing.count("Type: Public key (RSA-2048)"), 1)
        self.assertEqual(listing.count("Label: Ștefan Țăranu-Test"), 3)
        self.assertEqual(listing.count("CKA_CERTIFICATE_CATEGORY=CA"), 1)

    def test_exports_the_certificate(self):
        exported = x509.load_pem_x509_certificate(self.p11tool("--export", USER + ";type=cert").encode())
        self.assertEqual(exported, x509.load_pem_x509_certificate((PKI / "user.pem").read_bytes()))

    def test_signs(self):
        for options in ([], ["--hash=SHA384"], ["--hash=SHA512"], ["--sign-params=RSA-PSS"],
                        ["--sign-params=RSA-PSS", "--hash=SHA384"]):
            with self.subTest(options=options):
                output = self.p11tool("--test-sign", *options, USER + ";type=private")
                self.assertRegex(output, "Signing using RSA-.*ok\n"
                                         "Verifying against private key parameters.*ok\n"
                                         "Verifying against public key in the token.*ok\n")

    def test_login_needs_no_pin(self):
        self.assertIn("Type: Private key", self.p11tool("--login", "--list-all-privkeys"))

    def test_no_token_when_signed_out(self):
        self.assertIn("Paperless vToken", self.p11tool("--list-tokens"))
        self.tell("certificates")
        self.assertNotIn("Paperless vToken", self.p11tool("--list-tokens"))


if __name__ == "__main__":
    unittest.main(argv=sys.argv[:1], verbosity=2)
