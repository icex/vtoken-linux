#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""A stand-in for certSIGN's webSIGN, for tests.

    websign_mock.py --pki DIR [--port N] [--aia-port N] [--ready-file FILE]

Speaks the protocol described in docs/design.md over https and signs with the
keys that pki.py made. It is deliberately strict: a request that the original
app would not have sent gets HTTP 400 and is recorded in /_test/log with a
"violation", so tests should finish by checking that there are none.

Once listening, it writes {"root": "https://127.0.0.1:N", "aia": "http://…"} to
the ready file (and to stdout).

Control, all without authentication:

    GET  /_test/log        every request so far, with violations
    GET  /_test/state      settings and counters
    POST /_test/config     change settings (JSON object, see Settings)
    POST /_test/approve    approve the pending sign-in, like a click on "Permite"
    POST /_test/deny       refuse it
    POST /_test/expire     make every access token invalid
    POST /_test/revoke     make every refresh token invalid
    POST /_test/reset      forget everything, back to the defaults
"""

import argparse
import base64
import dataclasses
import hashlib
import html
import http.server
import json
import pathlib
import re
import secrets
import ssl
import sys
import threading
import time
import urllib.parse
import uuid

from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import padding, utils

GROUP_ID = "fc8cbc92-38fc-439d-a3b2-e063e1f82181"
API = "/WSN.ApiService_01/00000000-1111-2222-3333-444444444444"
AUTH = "/WSN.AuthorizationService_02"
USER_AGENT = re.compile(r"vToken-x64/(\d+\.\d+\.\d+\.\d+) \([^;()]+; x64\)( vtoken-linux/[\w.]+)?")
MACHINE_ID = re.compile(r"value [0-9a-f]{64}|error \S+ .+")
DIGEST_INFO = {  # DER up to the hash itself
    "sha1": (bytes.fromhex("3021300906052b0e03021a05000414"), hashes.SHA1()),
    "sha256": (bytes.fromhex("3031300d060960864801650304020105000420"), hashes.SHA256()),
    "sha384": (bytes.fromhex("3041300d060960864801650304020205000430"), hashes.SHA384()),
    "sha512": (bytes.fromhex("3051300d060960864801650304020305000440"), hashes.SHA512()),
}


@dataclasses.dataclass
class Settings:
    certificates: list = dataclasses.field(default_factory=lambda: ["user"])  # names of pki.py files
    sign_with: str = "user"          # whose key really signs
    mechanism: str = "TOTP"          # "OTP over email", "OTP over SMS", "No OTP", or anything
    phone: str = "07xx xxx x12"
    code: str = "123456"             # the code that is accepted, once unless reuse_code
    reuse_code: bool = False         # True: the same code works again and again
    wrong_code_status: int = 200     # 200: {"authorizationSucceded": false}; else this HTTP status
    max_tries: int = 5               # wrong codes per session, the last one gets "max_invalid_codes"
    refusals: list = dataclasses.field(default_factory=list)  # errorCodes for the next codes, right or wrong
    auto_approve: bool = False       # sign-in succeeds without anybody clicking
    upgrade: str = "no"              # "can", "must"
    min_version: str = "1.0.0.0"     # older clients get HTTP 427 from the API
    token_lifetime: int = 3600       # seconds, as said by the answer that brings the access token
    token_grace: int = 0             # seconds for which it is accepted after that
    refresh_tokens: bool = False     # access tokens come with a refresh token, which is good for one use
    renewal: str = "always"          # "real": like webSIGN, counts from the one before; "useless": for 0 seconds
    poll_interval: int = 1           # advertised only when send_interval is set
    send_interval: bool = True       # the real server leaves "interval" out
    delay_ms: dict = dataclasses.field(default_factory=dict)  # {"authorize": 500, "*": 20}
    fail: dict = dataclasses.field(default_factory=dict)      # {"sign": 500}, applies until cleared; -1: no answer
    fail_once: dict = dataclasses.field(default_factory=dict) # {"uploadjson": 401}, applies one time


class State:
    def __init__(self, pki):
        self.pki = pathlib.Path(pki)
        self.lock = threading.RLock()
        self.reset()

    def reset(self):
        with self.lock:
            self.settings = Settings()
            self.log = []
            self.counters = {}
            self.devices = {}   # device code -> dict
            self.tokens = {}    # access token -> expiry
            self.refresh_tokens = {}  # refresh token -> when it was made
            self.sessions = {}  # signing session id -> dict
            self.files = {}     # file id -> signature
            self.used_codes = set()
            self.logouts = 0
            self.client_id = str(uuid.UUID(int=0x11112222333344445555666677778888))

    def certificate(self, name):
        return x509.load_pem_x509_certificate((self.pki / f"{name}.pem").read_bytes())

    def key(self, name):
        return serialization.load_pem_private_key((self.pki / f"{name}.key").read_bytes(), None)


class Violation(Exception):
    """The client did something the original would not do."""


class HangUp(Exception):
    """The connection ends without an answer."""


class Reply(Exception):
    def __init__(self, status, body=None, content_type="application/json; charset=utf-8", headers=None):
        super().__init__(status)
        self.status, self.body, self.content_type, self.headers = status, body, content_type, headers or {}


def b64url(data):
    return base64.urlsafe_b64encode(data).rstrip(b"=").decode()


def require(condition, message):
    if not condition:
        raise Violation(message)


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    server_version = "Mock"
    disable_nagle_algorithm = True  # headers and body are separate writes, which would wait 40 ms for each other
    state: State = None
    root: str = None

    def log_message(self, *args):
        pass

    # --- plumbing ----------------------------------------------------------

    def do_GET(self):
        self.handle_request("GET")

    def do_POST(self):
        self.handle_request("POST")

    def handle_request(self, method):
        self.url = urllib.parse.urlsplit(self.path)
        self.query = dict(urllib.parse.parse_qsl(self.url.query, keep_blank_values=True))
        length = int(self.headers.get("Content-Length") or 0)
        self.body = self.rfile.read(length)
        path = self.url.path
        entry = {"time": time.time(), "method": method, "path": path, "status": None, "violation": None}
        try:
            try:
                if path.startswith("/_test/"):
                    entry = None
                    self.control(method, path.removeprefix("/_test/"))
                elif path.startswith(AUTH + "/device"):
                    self.approval_page(method)
                else:
                    with self.state.lock:
                        self.state.log.append(entry)
                        self.state.counters[path.rsplit("/", 1)[-1]] = \
                            self.state.counters.get(path.rsplit("/", 1)[-1], 0) + 1
                    self.check_client()
                    self.route(method, path)
                raise Reply(404, {"error": "no such path"})
            except Violation as violation:
                print(f"violation: {method} {path}: {violation}", file=sys.stderr, flush=True)
                if entry is not None:
                    entry["violation"] = str(violation)
                raise Reply(400, {"error": f"mock: {violation}"}) from None
        except HangUp:
            self.close_connection = True
        except Reply as reply:
            if entry is not None:
                entry["status"] = reply.status
            self.send(reply)

    def send(self, reply):
        body = reply.body
        if body is None:
            body = b""
        elif isinstance(body, (dict, list)):
            body = json.dumps(body).encode()
        elif isinstance(body, str):
            body = body.encode()
        try:
            self.send_response(reply.status)
            self.send_header("Content-Type", reply.content_type)
            self.send_header("Content-Length", str(len(body)))
            for key, value in reply.headers.items():
                self.send_header(key, value)
            self.end_headers()
            self.wfile.write(body)
        except (BrokenPipeError, ConnectionResetError, ssl.SSLError):
            self.close_connection = True

    def behave(self, name):
        """Apply the configured delay and failure for a call."""
        settings = self.state.settings
        delay = settings.delay_ms.get(name, settings.delay_ms.get("*", 0))
        if delay:
            time.sleep(delay / 1000)
        with self.state.lock:
            status = settings.fail_once.pop(name, None) or settings.fail.get(name)
        if status == -1:
            raise HangUp
        if status:
            if status in (401, 409):  # 409: the same user signed in somewhere else, which ends this session
                with self.state.lock:
                    self.state.tokens.clear()
            raise Reply(status, {"error": f"mock: configured failure of {name}"})

    def json_body(self, *keys, optional=()):
        require((self.headers.get("Content-Type") or "").lower().replace(" ", "")
                == "application/json;charset=utf-8", "POST needs Content-Type application/json; charset=utf-8")
        try:
            body = json.loads(self.body)
        except ValueError:
            raise Violation("body is not JSON") from None
        require(isinstance(body, dict), "body is not an object")
        require(set(keys) <= set(body) <= set(keys) | set(optional),
                f"body has {sorted(body)}, expected {sorted(keys)}")
        return body

    # --- what every request must look like ---------------------------------

    def check_client(self):
        match = USER_AGENT.fullmatch(self.headers.get("User-Agent") or "")
        if not match:
            raise Reply(404, {"error": "unknown user agent"})
        self.client_version = tuple(int(part) for part in match[1].split("."))
        require(MACHINE_ID.fullmatch(self.headers.get("X-Machine-Id") or ""), "bad X-Machine-Id")

    def check_account(self, values):
        """group_id before the first sign-in, client_id afterwards; never both."""
        if "client_id" in values:
            require("group_id" not in values, "both client_id and group_id")
            require(values["client_id"].lower() == self.state.client_id, "unknown client_id")
        else:
            require(values.get("group_id", "").lower() == GROUP_ID, "wrong or missing group_id")

    def check_token(self):
        scheme, _, token = (self.headers.get("Authorization") or "").partition(" ")
        require(scheme == "Bearer" and token, "no bearer token")
        with self.state.lock:
            expiry = self.state.tokens.get(token)
        if expiry is None or expiry < time.time():
            raise Reply(401, {"error": "token expired"})
        minimum = tuple(int(part) for part in self.state.settings.min_version.split("."))
        if self.client_version < minimum:
            raise Reply(427, {"error": "update required"})

    # --- routes --------------------------------------------------------------

    def route(self, method, path):
        if path == "/assets/data/appConfig.json":
            require(method == "GET", "GET expected")
            self.behave("appConfig")
            raise Reply(200, {"apiUrl": self.root + API, "authorizationServerUrl": self.root + AUTH,
                              "clientId": str(uuid.uuid4()), "redirectUri": self.root + "/",
                              "webSignApiResourceId": "mock"})
        if path == API + "/api/vToken/CheckVersion":
            require(method == "GET", "GET expected")
            self.behave("CheckVersion")
            raise Reply(200, {"response": {"upgrade": self.state.settings.upgrade,
                                           "downloadURL": self.root + "/download/setup.exe",
                                           "upgradeMandatoryDate": "2027-06-30T00:00:00"}})
        if path == AUTH + "/oauth2/device":
            self.device_authorization(method)
        if path == AUTH + "/oauth2/token":
            self.token(method)
        if path.startswith(API + "/api/"):
            self.check_token()
            self.api(method, path.removeprefix(API + "/api/"))

    def device_authorization(self, method):
        require(method == "POST", "POST expected")
        require(not self.body, "the body must be empty")
        require(self.query.get("applicationName") == "paperLESS vTOKEN", "wrong applicationName")
        self.check_account(self.query)
        self.behave("device")
        settings = self.state.settings
        code = b64url(secrets.token_bytes(32))
        user_code = "-".join(f"{secrets.randbelow(10000):04d}" for _ in range(3))
        with self.state.lock:
            self.state.devices[code] = {"user_code": user_code, "last_poll": 0.0, "expires": time.time() + 594,
                                        "status": "approved" if settings.auto_approve else "pending"}
        page = f"{self.root}{AUTH}/device"
        reply = {"device_code": code, "user_code": user_code, "verification_uri": page,
                 "verification_uri_complete": f"{page}?user_code={user_code}", "expires_in": 594}
        if settings.send_interval:
            reply["interval"] = settings.poll_interval
        raise Reply(200, reply, headers={"Cache-Control": "no-store, no-cache"})

    def token(self, method):
        no_cache = {"Cache-Control": "no-store, no-cache"}
        require(method == "POST", "POST expected")
        require((self.headers.get("Content-Type") or "").startswith("application/x-www-form-urlencoded"),
                "form expected")
        form = dict(urllib.parse.parse_qsl(self.body.decode(), keep_blank_values=True))
        self.check_account(form)
        redeem = {"urn:ietf:params:oauth:grant-type:device_code": self.redeem_device_code,
                  "refresh_token": self.redeem_refresh_token}.get(form.get("grant_type"))
        require(redeem, "wrong grant_type")
        self.behave("token")
        with self.state.lock:
            self.lifetime = self.state.settings.token_lifetime
            if error := redeem(form):
                raise Reply(400, {"error": error}, headers=no_cache)
            raise Reply(200, self.new_tokens(), headers=no_cache)

    def redeem_device_code(self, form):
        """Returns why there is no access token, or None."""
        device = self.state.devices.get(form.get("device_code"))
        require(device is not None, "unknown device_code")
        now = time.time()
        too_fast = now - device["last_poll"] < self.state.settings.poll_interval * 0.8
        device["last_poll"] = now
        if device["expires"] < now:
            return "expired_token"
        if device["status"] == "denied":
            return "access_denied"
        if device["status"] == "pending":
            return "slow_down" if too_fast else "authorization_pending"
        require(device["status"] == "approved", "device code used twice")
        device["status"] = "used"

    def redeem_refresh_token(self, form):
        """The same for a refresh token."""
        if form.get("refresh_token") not in self.state.refresh_tokens:
            return "invalid_grant"
        begin = self.state.refresh_tokens.pop(form["refresh_token"])
        self.state.counters["renewals"] = self.state.counters.get("renewals", 0) + 1
        renewal = self.state.settings.renewal
        if renewal == "useless":
            self.lifetime = 0
        elif renewal == "real":
            self.lifetime = max(int(begin + self.lifetime - time.time()), 0)

    def new_tokens(self):
        settings, now = self.state.settings, time.time()
        lifetime = self.lifetime
        claims = {"base_uri": self.root, "issued_for": self.state.client_id,
                  "exp": int(now + lifetime), "jti": secrets.token_hex(8)}
        access_token = ".".join((b64url(b'{"alg":"RS256","typ":"JWT"}'),
                                 b64url(json.dumps(claims).encode()), b64url(secrets.token_bytes(64))))
        self.state.tokens[access_token] = now + lifetime + (settings.token_grace if lifetime else 0)
        tokens = {"access_token": access_token, "token_type": "Bearer", "expires_in": lifetime}
        if settings.refresh_tokens:
            # base64 has characters that mean something else in a form
            tokens["refresh_token"] = "refresh+/" + base64.b64encode(secrets.token_bytes(32)).decode()
            self.state.refresh_tokens[tokens["refresh_token"]] = now
        return tokens

    def approval_page(self, method):
        """The page the user sees in the browser; also webSIGN's logout page."""
        user_code = self.query.get("user_code", "")
        if method == "POST":
            self.decide("approved" if b"permite" in self.body else "denied", user_code)
            raise Reply(200, "<!doctype html><title>webSIGN (mock)</title><h1>Gata</h1>"
                             "<p>Puteți închide această pagină.", "text/html; charset=utf-8")
        raise Reply(200, "<!doctype html><title>webSIGN (mock)</title><h1>Conectare vTOKEN</h1>"
                         f"<p>Cod: <b>{html.escape(user_code)}</b><form method=post>"
                         "<button id=allow name=answer value=permite>Permite</button> "
                         "<button id=deny name=answer value=refuza>Refuză</button></form>",
                    "text/html; charset=utf-8")

    def decide(self, status, user_code=None):
        with self.state.lock:
            for device in self.state.devices.values():
                if device["status"] == "pending" and user_code in (None, device["user_code"]):
                    device["status"] = status

    def api(self, method, call):
        name = call.split("/")[-1] if method == "POST" else call.split("/")[1]
        settings = self.state.settings
        self.behave({"get": "certificates"}.get(name, name))

        if (method, call) == ("GET", "certificates/get"):
            raise Reply(200, {"response": {"certificates": [self.describe(c) for c in settings.certificates]}})

        if (method, call) == ("POST", "signingsession/CreateSession"):
            self.json_body()
            session = str(uuid.uuid4())
            with self.state.lock:
                self.state.sessions[session] = {"step": "created", "tries": 0}
            raise Reply(200, {"response": {"signingSessionId": session}})

        if (method, call) == ("POST", "file/uploadjson"):
            body = self.json_body("signingSessionId", "files")
            session = self.session(body["signingSessionId"], "created")
            require(isinstance(body["files"], list) and len(body["files"]) == 1, "exactly one file expected")
            file = body["files"][0]
            require(isinstance(file, dict) and set(file) == {"name", "content"}, "file needs name and content")
            require(file["name"] in ("data.digestinfo.pkcs1", "data.hash.pkcs1"), f"file name {file['name']}")
            try:
                data = base64.b64decode(file["content"], validate=True)
            except ValueError:
                raise Violation("content is not base64") from None
            file_id = str(uuid.uuid4())
            session.update(step="uploaded", name=file["name"], data=data, file=file_id)
            raise Reply(200, {"response": {"fileId": file_id}})

        if (method, call) == ("POST", "paperlessfilessign/sign"):
            body = self.json_body("signingSessionId", optional=("pssparams",))
            session = self.session(body["signingSessionId"], "uploaded")
            session["signature"] = self.sign(session, body.get("pssparams"))
            session["step"] = "waiting"
            raise Reply(200, {"response": {}})

        if method == "GET" and call.startswith("paperlessfilessign/signingParams/"):
            self.session(call.rsplit("/", 1)[1], "waiting")
            raise Reply(200, {"authorizationMechanism": settings.mechanism,
                              "censoredPhoneNumber": settings.phone if "SMS" in settings.mechanism else None})

        if (method, call) == ("POST", "paperlessfilessign/resendAuthorizationCode"):
            self.session(self.json_body("signingSessionId")["signingSessionId"], "waiting")
            require(settings.mechanism.startswith("OTP over"), f"nothing to resend for {settings.mechanism}")
            raise Reply(200, {"response": {}})

        if (method, call) == ("POST", "paperlessfilessign/authorize"):
            body = self.json_body("signingSessionId", "authorizationCode")
            session = self.session(body["signingSessionId"], "waiting")
            code = body["authorizationCode"]
            require(isinstance(code, str) and re.fullmatch(r"\d{4,}", code), "code must be a string of digits")
            with self.state.lock:
                if settings.refusals:
                    raise self.refusal(settings.refusals.pop(0))
                good = code == settings.code and (settings.reuse_code or code not in self.state.used_codes)
                if not good or session["tries"] >= settings.max_tries:
                    session["tries"] += 1
                    if settings.wrong_code_status != 200:
                        raise Reply(settings.wrong_code_status, {"error": "wrong code"})
                    raise self.refusal("max_invalid_codes" if session["tries"] >= settings.max_tries
                                       else "authorization_failed")
                self.state.used_codes.add(code)
                session["step"] = "done"
                self.state.files[session["file"]] = session["signature"]
                self.state.counters["signatures"] = self.state.counters.get("signatures", 0) + 1
            raise Reply(200, {"response": {"authorizationSucceded": True}})

        if method == "GET" and call.startswith("file/download/"):
            require(self.headers.get("Accept") == "application/octet-stream", "Accept: application/octet-stream")
            signature = self.state.files.get(call.rsplit("/", 1)[1])
            if signature is None:
                raise Reply(404, {"error": "no such file"})
            raise Reply(200, signature, "application/octet-stream")

    @staticmethod
    def refusal(error_code):
        """What the server says instead of a signature. The codes are those that webSIGN's own web app knows."""
        return Reply(200, {"response": {"authorizationSucceded": False, "errorCode": error_code}})

    def session(self, session_id, step):
        with self.state.lock:
            session = self.state.sessions.get(session_id)
        if session is None:
            raise Reply(404, {"error": "no such session"})
        require(session["step"] == step, f"session is {session['step']}, not {step}")
        return session

    def describe(self, name):
        cert = self.state.certificate(name)
        serial = cert.serial_number
        encoded = {
            "value": cert.public_bytes(serialization.Encoding.DER),
            "keyId": hashlib.sha1(cert.public_bytes(serialization.Encoding.DER)).digest(),
            "issuer": cert.issuer.public_bytes(),
            "serial": serial.to_bytes(serial.bit_length() // 8 + 1, "big"),
            "subject": cert.subject.public_bytes(),
        }
        encoded = {key: base64.b64encode(value).decode() for key, value in encoded.items()}
        return {"value": encoded.pop("value"), **{key: {"value": value} for key, value in encoded.items()}}

    def sign(self, session, pss):
        key = self.state.key(self.state.settings.sign_with)
        data = session["data"]
        if session["name"] == "data.digestinfo.pkcs1":
            require(pss is None, "pssparams with a DigestInfo")
            for prefix, algorithm in DIGEST_INFO.values():
                if data.startswith(prefix) and len(data) == len(prefix) + algorithm.digest_size:
                    return key.sign(data[len(prefix):], padding.PKCS1v15(), utils.Prehashed(algorithm))
            raise Violation("content is not a DigestInfo")
        require(isinstance(pss, dict) and set(pss) == {"hashalgorithm", "maskalgorithm", "saltlength"},
                "pssparams needs hashalgorithm, maskalgorithm and saltlength")
        require(pss["hashalgorithm"] in DIGEST_INFO, f"hashalgorithm {pss['hashalgorithm']}")
        algorithm = DIGEST_INFO[pss["hashalgorithm"]][1]
        mask = pss["maskalgorithm"].removeprefix("mgf1")
        require(pss["maskalgorithm"].startswith("mgf1") and mask in DIGEST_INFO, f"maskalgorithm {pss['maskalgorithm']}")
        require(isinstance(pss["saltlength"], str) and pss["saltlength"].isdigit(), "saltlength must be a string")
        require(len(data) == algorithm.digest_size, "hash has the wrong length")
        return key.sign(data, padding.PSS(padding.MGF1(DIGEST_INFO[mask][1]), int(pss["saltlength"])),
                        utils.Prehashed(algorithm))

    # --- control ---------------------------------------------------------------

    def control(self, method, call):
        state = self.state
        if (method, call) == ("GET", "log"):
            raise Reply(200, list(state.log))
        if (method, call) == ("GET", "state"):
            raise Reply(200, {"settings": dataclasses.asdict(state.settings), "counters": state.counters,
                              "logouts": state.logouts, "client_id": state.client_id,
                              "pending": [d["user_code"] for d in state.devices.values() if d["status"] == "pending"]})
        if method == "POST":
            with state.lock:
                if call == "config":
                    changes = json.loads(self.body)
                    known = {field.name for field in dataclasses.fields(Settings)}
                    require(set(changes) <= known, f"unknown settings {sorted(set(changes) - known)}")
                    if "code" in changes:
                        state.used_codes.discard(changes["code"])
                    state.settings = dataclasses.replace(state.settings, **changes)
                elif call == "approve":
                    self.decide("approved")
                elif call == "deny":
                    self.decide("denied")
                elif call == "expire":
                    state.tokens.clear()
                elif call == "revoke":
                    state.refresh_tokens.clear()
                elif call == "reset":
                    state.reset()
                else:
                    raise Reply(404)
            raise Reply(200, {})


class LogoutMixin:
    """/account/forcelogout is opened by the browser, so it has a browser's user agent."""

    def handle_request(self, method):
        if urllib.parse.urlsplit(self.path).path == AUTH + "/account/forcelogout":
            with self.state.lock:
                self.state.logouts += 1
            self.send(Reply(200, "<!doctype html><title>webSIGN (mock)</title><h1>Deconectat</h1>",
                            "text/html; charset=utf-8"))
            return
        super().handle_request(method)


class AiaHandler(http.server.BaseHTTPRequestHandler):
    pki: pathlib.Path = None

    def log_message(self, *args):
        pass

    def do_GET(self):
        name = self.path.strip("/")
        body = (self.pki / name).read_bytes() if re.fullmatch(r"(ca|root)\.der", name) else b""
        self.send_response(200 if body else 404)
        self.send_header("Content-Type", "application/pkix-cert")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


class Server(http.server.ThreadingHTTPServer):
    daemon_threads = True
    tls = None

    def finish_request(self, request, client_address):
        # The handshake happens here, in the connection's own thread, so that a
        # client that connects and says nothing cannot block the others.
        if self.tls:
            request.settimeout(30)
            try:
                request = self.tls.wrap_socket(request, server_side=True)
            except (OSError, ssl.SSLError):
                return
            request.settimeout(None)
        super().finish_request(request, client_address)

    def handle_error(self, request, client_address):
        if not isinstance(sys.exc_info()[1], (ConnectionError, ssl.SSLError)):
            super().handle_error(request, client_address)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--pki", required=True, help="directory for the certificates; created anew")
    parser.add_argument("--port", type=int, default=0)
    parser.add_argument("--aia-port", type=int, default=0)
    parser.add_argument("--ready-file")
    args = parser.parse_args()

    sys.path.insert(0, str(pathlib.Path(__file__).parent))
    from pki import Pki

    aia = Server(("127.0.0.1", args.aia_port), type("Aia", (AiaHandler,), {"pki": pathlib.Path(args.pki)}))
    aia_base = f"http://127.0.0.1:{aia.server_address[1]}"
    Pki(args.pki, aia_base).create()
    threading.Thread(target=aia.serve_forever, daemon=True).start()

    server = Server(("127.0.0.1", args.port), None)
    root = f"https://127.0.0.1:{server.server_address[1]}"
    server.RequestHandlerClass = type("Mock", (LogoutMixin, Handler), {"state": State(args.pki), "root": root})
    server.tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    server.tls.load_cert_chain(pathlib.Path(args.pki) / "tls.pem", pathlib.Path(args.pki) / "tls.key")

    ready = json.dumps({"root": root, "aia": aia_base})
    print(ready, flush=True)
    if args.ready_file:
        temporary = pathlib.Path(args.ready_file + ".tmp")
        temporary.write_text(ready)
        temporary.rename(args.ready_file)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
