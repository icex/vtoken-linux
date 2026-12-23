#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Checks the mock itself, with requests shaped like the original app's."""

import base64
import hashlib
import json
import pathlib
import ssl
import subprocess
import sys
import tempfile
import time
import unittest
import urllib.error
import urllib.parse
import urllib.request

from cryptography import x509
from cryptography.hazmat.primitives import hashes
from cryptography.hazmat.primitives.asymmetric import padding

HERE = pathlib.Path(__file__).parent
GROUP = "FC8CBC92-38FC-439D-A3B2-E063E1F82181"
SHA256_PREFIX = bytes.fromhex("3031300d060960864801650304020105000420")


class MockTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.process = subprocess.Popen([sys.executable, HERE / "websign_mock.py", "--pki", cls.tmp.name],
                                       stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
        ready = json.loads(cls.process.stdout.readline())
        cls.root, cls.aia = ready["root"], ready["aia"]
        cls.tls = ssl.create_default_context(cafile=f"{cls.tmp.name}/tls-ca.pem")

    @classmethod
    def tearDownClass(cls):
        cls.process.terminate()
        cls.process.wait()
        cls.process.stdout.close()
        cls.tmp.cleanup()

    def setUp(self):
        self.control("reset")
        self.version = "1.0.9581.20968"
        self.token = None
        config = self.call("GET", "/assets/data/appConfig.json")[1]
        self.api = config["apiUrl"].removeprefix(self.root) + "/api/"
        self.auth = config["authorizationServerUrl"].removeprefix(self.root)

    def request(self, method, path, body=None, headers=None):
        request = urllib.request.Request(self.root + path, data=body, method=method, headers=headers or {})
        try:
            with urllib.request.urlopen(request, context=self.tls) as reply:
                return reply.status, reply.read()
        except urllib.error.HTTPError as error:
            with error:
                return error.code, error.read()

    def call(self, method, path, body=None, *, form=None, accept=None):
        headers = {"User-Agent": f"vToken-x64/{self.version} (Linux; x64) vtoken-linux/0.1.0",
                   "X-Machine-Id": "value " + "ab" * 32}
        data = b"" if method == "POST" else None
        if body is not None:
            data = json.dumps(body).encode()
            headers["Content-Type"] = "application/json; charset=utf-8"
        if form is not None:
            data = urllib.parse.urlencode(form).encode()
            headers["Content-Type"] = "application/x-www-form-urlencoded"
        if self.token:
            headers["Authorization"] = "Bearer " + self.token
        if accept:
            headers["Accept"] = accept
        status, reply = self.request(method, path, data, headers)
        return status, (reply if accept else json.loads(reply or b"null"))

    def control(self, call, body=None, method="POST"):
        return json.loads(self.request(method, "/_test/" + call,
                                       json.dumps(body or {}).encode() if method == "POST" else None)[1])

    def violations(self):
        return [entry["violation"] for entry in self.control("log", method="GET") if entry["violation"]]

    def sign_in(self, **account):
        account = account or {"group_id": GROUP}
        query = urllib.parse.urlencode({**account, "applicationName": "paperLESS vTOKEN"},
                                       quote_via=urllib.parse.quote)
        status, device = self.call("POST", f"{self.auth}/oauth2/device?{query}")
        self.assertEqual(status, 200)
        form = {"grant_type": "urn:ietf:params:oauth:grant-type:device_code",
                "device_code": device["device_code"], **account}
        self.assertEqual(self.call("POST", f"{self.auth}/oauth2/token", form=form),
                         (400, {"error": "authorization_pending"}))
        self.assertEqual(self.call("POST", f"{self.auth}/oauth2/token", form=form)[1], {"error": "slow_down"})
        self.control("approve")
        status, reply = self.call("POST", f"{self.auth}/oauth2/token", form=form)
        self.assertEqual(status, 200)
        self.token = reply["access_token"]
        self.refresh_token = reply.get("refresh_token")
        claims = self.token.split(".")[1]
        return json.loads(base64.urlsafe_b64decode(claims + "=" * (-len(claims) % 4)))

    def start_signature(self, name, data, pss=None):
        session = self.call("POST", self.api + "signingsession/CreateSession", {})[1]["response"]["signingSessionId"]
        file = self.call("POST", self.api + "file/uploadjson", {
            "signingSessionId": session,
            "files": [{"name": name, "content": base64.b64encode(data).decode()}]})[1]["response"]["fileId"]
        body = {"signingSessionId": session, **({"pssparams": pss} if pss else {})}
        self.assertEqual(self.call("POST", self.api + "paperlessfilessign/sign", body)[0], 200)
        return session, file

    def authorize(self, session, code="123456"):
        status, reply = self.call("POST", self.api + "paperlessfilessign/authorize",
                                  {"signingSessionId": session, "authorizationCode": code})
        return reply["response"]["authorizationSucceded"] if status == 200 else status

    def public_key(self, name="user"):
        cert = x509.load_pem_x509_certificate((pathlib.Path(self.tmp.name) / f"{name}.pem").read_bytes())
        return cert.public_key()

    def test_version(self):
        reply = self.call("GET", self.api + "vToken/CheckVersion")[1]["response"]
        self.assertEqual(set(reply), {"upgrade", "downloadURL", "upgradeMandatoryDate"})
        self.version = "banana"
        self.assertEqual(self.call("GET", self.api + "vToken/CheckVersion")[0], 404)

    def test_sign_in_then_certificates(self):
        self.assertEqual(self.call("GET", self.api + "certificates/get")[0], 400)  # no token
        claims = self.sign_in()
        self.assertEqual(claims["base_uri"], self.root)
        self.sign_in(client_id=claims["issued_for"])
        certificate = self.call("GET", self.api + "certificates/get")[1]["response"]["certificates"][0]
        der = base64.b64decode(certificate["value"])
        self.assertEqual(der, (pathlib.Path(self.tmp.name) / "user.der").read_bytes())
        self.assertTrue(certificate["serial"]["value"] and certificate["keyId"]["value"])

    def test_pkcs1_signature(self):
        self.sign_in()
        message = b"hello"
        session, file = self.start_signature("data.digestinfo.pkcs1", SHA256_PREFIX + hashlib.sha256(message).digest())
        params = self.call("GET", self.api + "paperlessfilessign/signingParams/" + session)[1]
        self.assertEqual(params["authorizationMechanism"], "TOTP")
        download = self.api + "file/download/" + file
        self.assertEqual(self.call("GET", download, accept="application/octet-stream")[0], 404)
        self.assertIs(self.authorize(session, "000000"), False)
        self.assertIs(self.authorize(session), True)
        signature = self.call("GET", download, accept="application/octet-stream")[1]
        self.public_key().verify(signature, message, padding.PKCS1v15(), hashes.SHA256())
        self.assertEqual(self.violations(), [])

    def test_code_works_once(self):
        self.sign_in()
        data = SHA256_PREFIX + bytes(32)
        self.assertIs(self.authorize(self.start_signature("data.digestinfo.pkcs1", data)[0]), True)
        self.assertIs(self.authorize(self.start_signature("data.digestinfo.pkcs1", data)[0]), False)

    def test_refusals(self):
        self.sign_in()
        self.control("config", {"max_tries": 2, "refusals": ["service_unavailable"]})
        session = self.start_signature("data.digestinfo.pkcs1", SHA256_PREFIX + bytes(32))[0]

        def error_code(code):
            reply = self.call("POST", self.api + "paperlessfilessign/authorize",
                              {"signingSessionId": session, "authorizationCode": code})[1]["response"]
            self.assertIs(reply["authorizationSucceded"], False)
            return reply["errorCode"]

        self.assertEqual(error_code("123456"), "service_unavailable")
        self.assertEqual(error_code("000000"), "authorization_failed")
        self.assertEqual(error_code("000000"), "max_invalid_codes")
        self.assertEqual(error_code("123456"), "max_invalid_codes")  # the right code comes too late

    def test_pss_signature(self):
        self.sign_in()
        message = b"hello"
        session, file = self.start_signature(
            "data.hash.pkcs1", hashlib.sha256(message).digest(),
            {"hashalgorithm": "sha256", "maskalgorithm": "mgf1sha256", "saltlength": "32"})
        self.assertIs(self.authorize(session), True)
        signature = self.call("GET", self.api + "file/download/" + file, accept="application/octet-stream")[1]
        self.public_key().verify(signature, message, padding.PSS(padding.MGF1(hashes.SHA256()), 32), hashes.SHA256())

    def test_failures(self):
        self.sign_in()
        self.control("config", {"fail_once": {"CreateSession": 500}})
        self.assertEqual(self.call("POST", self.api + "signingsession/CreateSession", {})[0], 500)
        self.assertEqual(self.call("POST", self.api + "signingsession/CreateSession", {})[0], 200)
        self.control("config", {"min_version": "9.0.0.0"})
        self.assertEqual(self.call("GET", self.api + "certificates/get")[0], 427)
        self.control("expire")
        self.assertEqual(self.call("GET", self.api + "certificates/get")[0], 401)

    def test_refresh_token(self):
        self.control("config", {"refresh_tokens": True})
        account = {"client_id": self.sign_in()["issued_for"]}
        self.assertRegex(self.refresh_token, r"\A\S+\Z")
        form = {"grant_type": "refresh_token", "refresh_token": self.refresh_token, **account}
        self.control("expire")
        self.assertEqual(self.call("GET", self.api + "certificates/get")[0], 401)

        status, reply = self.call("POST", f"{self.auth}/oauth2/token", form=form)
        self.assertEqual(status, 200)
        self.token = reply["access_token"]
        self.assertEqual(self.call("GET", self.api + "certificates/get")[0], 200)
        self.assertNotEqual(reply["refresh_token"], form["refresh_token"])
        self.assertEqual(self.call("POST", f"{self.auth}/oauth2/token", form=form), (400, {"error": "invalid_grant"}))

        self.control("revoke")
        form["refresh_token"] = reply["refresh_token"]
        self.assertEqual(self.call("POST", f"{self.auth}/oauth2/token", form=form), (400, {"error": "invalid_grant"}))
        self.assertEqual(self.violations(), [])

    def test_token_that_is_accepted_for_longer_than_it_says(self):
        self.control("config", {"token_lifetime": -1})
        self.sign_in()
        self.assertEqual(self.call("GET", self.api + "certificates/get")[0], 401)
        self.control("config", {"token_grace": 60})
        self.sign_in()
        self.assertEqual(self.call("GET", self.api + "certificates/get")[0], 200)

    def test_strictness(self):
        self.sign_in()
        session = self.call("POST", self.api + "signingsession/CreateSession", {})[1]["response"]["signingSessionId"]
        bad = {"signingSessionId": session, "files": [{"name": "x.pdf", "content": ""}]}
        self.assertEqual(self.call("POST", self.api + "file/uploadjson", bad)[0], 400)
        self.assertEqual(self.call("POST", self.api + "paperlessfilessign/sign", {"signingSessionId": session})[0], 400)
        self.assertEqual(len(self.violations()), 2)

    def test_silent_client_does_not_block(self):
        import socket
        with socket.create_connection(("127.0.0.1", int(self.root.rsplit(":", 1)[1]))):
            started = time.monotonic()
            self.assertEqual(self.call("GET", "/assets/data/appConfig.json")[0], 200)
            self.assertLess(time.monotonic() - started, 2)

    def test_issuer_download(self):
        with urllib.request.urlopen(self.aia + "/ca.der") as reply:
            issuer = x509.load_der_x509_certificate(reply.read())
        cert = x509.load_pem_x509_certificate((pathlib.Path(self.tmp.name) / "user.pem").read_bytes())
        cert.verify_directly_issued_by(issuer)


if __name__ == "__main__":
    unittest.main(verbosity=2)
