# SPDX-License-Identifier: GPL-3.0-or-later
"""NSS databases, where Brave and Firefox look for certificates and modules."""

import subprocess
import time

from cryptography import x509
from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.serialization import pkcs12

MODULE_NAME = "Paperless vToken (Linux)"  # as vtoken-setup calls it


def let_browsers_notice():
    """For when the token has come or gone: NSS looks at most once a second. Users are
    never that fast, but tests are."""
    time.sleep(1.5)


class Database:
    """A database without a password. Created if it does not exist."""

    def __init__(self, directory):
        self.directory = directory
        if not (directory / "cert9.db").exists():
            directory.mkdir(parents=True, exist_ok=True)
            self._run("certutil", "-N", "--empty-password")

    def _run(self, program, *arguments):
        option = "-dbdir" if program == "modutil" else "-d"
        result = subprocess.run([program, option, f"sql:{self.directory}", *map(str, arguments)],
                                stdin=subprocess.DEVNULL, capture_output=True, text=True)
        if result.returncode:
            raise RuntimeError(f"{program} {' '.join(map(str, arguments))}: {result.stderr or result.stdout}")
        return result.stdout

    def trust_server_ca(self, certificate):
        """Accept web servers with a certificate from this authority."""
        self._run("certutil", "-A", "-n", certificate.stem, "-t", "C,,", "-i", certificate)

    def import_key(self, certificate, key):
        """Import a certificate and its key, both PEM, as a user would import a .p12 file."""
        bundle = self.directory / "import.p12"
        bundle.write_bytes(pkcs12.serialize_key_and_certificates(
            b"software certificate", serialization.load_pem_private_key(key.read_bytes(), None),
            x509.load_pem_x509_certificate(certificate.read_bytes()), None,
            serialization.BestAvailableEncryption(b"test")))
        self._run("pk12util", "-i", bundle, "-W", "test")
        bundle.unlink()

    def add_module(self, library):
        self._run("modutil", "-force", "-add", MODULE_NAME, "-libfile", library)
