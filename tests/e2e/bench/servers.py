# SPDX-License-Identifier: GPL-3.0-or-later
"""The two servers: certSIGN's webSIGN and ANAF, or rather their stand-ins."""

import json
import ssl
import sys
import urllib.request

from .home import Events
from .places import BUILD, SOURCE

HOLDER = "Ștefan Țăranu-Test"  # of user.pem in tests/mock/pki.py


class WebSign:
    """tests/mock/websign_mock.py. It also makes the certificates for all tests, in .pki"""

    def __init__(self, home):
        self.pki = home.directory / "pki"
        ready = home.directory / "websign.json"
        self.program = home.start("websign", sys.executable, "-B", SOURCE / "tests/mock/websign_mock.py",
                                  "--pki", self.pki, "--ready-file", ready)
        self.root = json.loads(self.program.wait_for_file(ready))["root"]
        self.approval_page = f"{self.root}/WSN.AuthorizationService_02/device"
        self._tls = ssl.create_default_context(cafile=self.pki / "tls-ca.pem")

    def _control(self, call, body=None):
        data = None if body is None else json.dumps(body).encode()
        with urllib.request.urlopen(f"{self.root}/_test/{call}", data, timeout=10, context=self._tls) as reply:
            return json.load(reply)

    def configure(self, **settings):
        """See Settings in the mock."""
        self._control("config", settings)

    def approve(self):
        """What a click on "Permite" does."""
        self._control("approve", {})

    def expire_sign_in(self):
        self._control("expire", {})

    def count(self, call):
        """How often a call of the API was made; "signatures" counts those that were authorized."""
        return self._control("state")["counters"].get(call, 0)

    def violations(self):
        """What was wrong with requests that the original app would not have sent."""
        return [f"{entry['path']}: {entry['violation']}" for entry in self._control("log") if entry["violation"]]


class Anaf:
    """The simulator of webserviced.anaf.ro in tests/anaf, where anaf_simulator.c
    describes the events."""

    def __init__(self, home, pki, *, client_ca="ca.pem", tls13=False, time_limit=180, name="anaf"):
        ready = home.directory / f"{name}.json"
        self.events = Events(home.logs / f"{name}.jsonl")
        self.program = home.start(
            name, BUILD / "tests/anaf/anaf-simulator", "--cert", pki / "tls.pem", "--key", pki / "tls.key",
            "--client-ca", pki / client_ca, "--time-limit", time_limit, "--log", self.events.path,
            "--ready-file", ready, *(["--tls13"] if tls13 else []))
        self.root = json.loads(self.program.wait_for_file(ready))["root"]
        self.page = f"{self.root}/SPVWS2/rest/listaMesaje?zile=1"

    def signatures(self):
        """The algorithm of each signature that a client made to log in."""
        return [event["signature"] for event in self.events("handshake") if event["signature"]]
