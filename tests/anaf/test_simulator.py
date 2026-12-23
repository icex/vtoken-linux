#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""test_simulator.py PATH-OF-ANAF-SIMULATOR [unittest arguments]"""

import http.client
import json
import pathlib
import re
import select
import ssl
import subprocess
import sys
import tempfile
import time
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).parent.parent / "mock"))
from pki import Pki  # noqa: E402

PAGE = "/SPVWS2/rest/listaMesaje?zile=1"
SIMULATOR = None


class SimulatorTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.dir = pathlib.Path(cls.tmp.name)
        Pki(cls.dir).create()

    def start(self, *options):
        self.log = self.dir / f"{self.id()}.log"
        process = subprocess.Popen(
            [SIMULATOR, "--cert", self.dir / "tls.pem", "--key", self.dir / "tls.key",
             "--client-ca", self.dir / "ca.pem", "--log", self.log, *options],
            stdout=subprocess.PIPE, text=True)
        self.addCleanup(self.stop, process)
        self.port = int(json.loads(process.stdout.readline())["root"].rsplit(":", 1)[1])

    def stop(self, process):
        with process:
            process.terminate()
            self.assertEqual(process.wait(10), 0)

    def events(self, kind):
        return [event for event in map(json.loads, self.log.read_text().splitlines()) if event["event"] == kind]

    def connect(self, certificate=None, version=None):
        tls = ssl.create_default_context(cafile=self.dir / "tls-ca.pem")
        tls.set_ciphers("ECDHE-RSA-AES128-SHA")  # not among Python's defaults any more; browsers still have it
        if version:
            tls.minimum_version = tls.maximum_version = version
        if certificate:
            tls.load_cert_chain(self.dir / f"{certificate}.pem", self.dir / f"{certificate}.key")
        connection = http.client.HTTPSConnection("127.0.0.1", self.port, context=tls, timeout=20)
        self.addCleanup(connection.close)
        return connection

    def get(self, path, certificate=None, cookie=None, **options):
        connection = self.connect(certificate, **options)
        connection.request("GET", path, headers={"Cookie": cookie} if cookie else {})
        reply = connection.getresponse()
        reply.text = reply.read().decode()
        return reply

    def s_client(self, *options):
        """One GET of the login page with openssl, everything it prints."""
        request = f"GET /my.policy HTTP/1.1\r\nHost: 127.0.0.1:{self.port}\r\n\r\n"
        return subprocess.run(["openssl", "s_client", "-connect", f"127.0.0.1:{self.port}", "-ign_eof", *options],
                              input=request.encode(), capture_output=True, timeout=20).stdout.decode("latin1")

    def assert_leads_to(self, reply, location):
        self.assertEqual((reply.status, reply.getheader("Location")), (302, location))

    def test_login(self):
        self.start()
        reply = self.get(PAGE)
        self.assert_leads_to(reply, "/my.policy")
        self.assertEqual((reply.version, reply.getheader("Server")), (10, "BigIP"))
        self.assertEqual(self.events("certificate-requested"), [])

        reply = self.get("/my.policy", certificate="user")
        self.assert_leads_to(reply, PAGE)
        first, second = self.events("handshake")[-2:]
        self.assertEqual((first["connection"], first["kind"]), (second["connection"], "first"))
        self.assertIsNone(first["subject"])
        self.assertEqual(second["kind"], "second")
        self.assertEqual(second["signature"], "rsa_pkcs1_sha256")
        self.assertEqual(second["verification"], "ok")
        self.assertEqual(second["version"], "TLSv1.2")

        reply = self.get(PAGE, cookie=reply.getheader("Set-Cookie").partition(";")[0])
        self.assertEqual(reply.status, 200)
        self.assertIn("CN=Ștefan Țăranu-Test", json.loads(reply.text)["subject"])
        self.assertEqual(len(self.events("certificate-requested")), 1)

    def test_unknown_session_is_no_login(self):
        self.start()
        self.assert_leads_to(self.get(PAGE, cookie="MRHSession=" + "0" * 32), "/my.policy")

    def test_no_certificate(self):
        self.start()
        self.assert_leads_to(self.get("/my.policy"), "/vdesk/hangup.php3")
        self.assertIsNone(self.events("handshake")[-1]["verification"])

    def test_expired_certificate(self):
        self.start()
        self.assert_leads_to(self.get("/my.policy", certificate="expired"), "/vdesk/hangup.php3")
        self.assertEqual(self.events("handshake")[-1]["verification"], "certificate has expired")

    def test_certificate_of_an_unknown_issuer(self):
        self.start("--client-ca", self.dir / "tls-ca.pem")
        self.assert_leads_to(self.get("/my.policy", certificate="user"), "/vdesk/hangup.php3")
        self.assertEqual(self.events("handshake")[-1]["verification"], "unable to get local issuer certificate")

    def test_client_without_pkcs1_signatures_fails(self):
        self.start()
        credentials = ("-cert", self.dir / "user.pem", "-key", self.dir / "user.key")
        self.assertIn(f"Location: {PAGE}", self.s_client(*credentials))
        self.assertIn("Location: /vdesk/hangup.php3",
                      self.s_client(*credentials, "-client_sigalgs", "RSA-PSS+SHA256:RSA-PSS+SHA512"))

    def test_what_the_certificate_request_says(self):
        self.start()
        dump = self.s_client("-msg")
        message = bytes.fromhex(re.search(r"CertificateRequest\n((?: +(?:[0-9a-f]{2} ?)+\n)+)", dump)[1])
        types_end = 5 + message[4]
        names = types_end + 2 + int.from_bytes(message[types_end:types_end + 2])
        algorithms = message[types_end + 2:names]
        self.assertEqual({algorithms[i:i + 2].hex() for i in range(0, len(algorithms), 2)},
                         {"0401", "0501", "0601", "0201"})  # rsa_pkcs1 with SHA-256, 384, 512 and 1
        self.assertIn("vTOKEN Test Qualified CA".encode(), message[names:])

    def test_gives_up(self):
        self.start("--time-limit", "1")
        connection = self.connect()
        connection.request("GET", "/my.policy")
        started = time.monotonic()
        closed = select.poll()
        closed.register(connection.sock, select.POLLRDHUP)  # says nothing, like a browser that waits for a code
        self.assertTrue(closed.poll(10000))
        self.assertAlmostEqual(time.monotonic() - started, 1, delta=0.5)
        self.assertEqual(len(self.events("gave-up")), 1)

    def test_waiting_for_one_client_does_not_hold_up_others(self):
        self.start()
        waiting = self.connect(certificate="user")
        waiting.request("GET", "/my.policy")
        self.assert_leads_to(self.get("/my.policy", certificate="user"), PAGE)
        self.assert_leads_to(waiting.getresponse(), PAGE)

    def test_only_tls12(self):
        self.start()
        with self.assertRaises(ssl.SSLError):
            self.get(PAGE, version=ssl.TLSVersion.TLSv1_3)

    def test_tls13(self):
        self.start("--tls13")
        reply = self.get(PAGE, certificate="user")
        self.assertEqual(reply.status, 200)
        self.assertIn("CN=Ștefan Țăranu-Test", json.loads(reply.text)["subject"])
        handshake, = self.events("handshake")
        self.assertEqual((handshake["version"], handshake["kind"], handshake["signature"]),
                         ("TLSv1.3", "first", "rsa_pss_rsae_sha256"))
        self.assert_leads_to(self.get(PAGE), "/vdesk/hangup.php3")
        self.assert_leads_to(self.get(PAGE, certificate="tls"), "/vdesk/hangup.php3")
        with self.assertRaises(ssl.SSLError):
            self.get(PAGE, version=ssl.TLSVersion.TLSv1_2)


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    SIMULATOR = sys.argv.pop(1)
    unittest.main(verbosity=2)
