# SPDX-License-Identifier: GPL-3.0-or-later
"""The app, set up to talk to the webSIGN mock."""

from .home import Events
from .places import BUILD, STAGE

CODE = "123456"  # the one that the mock accepts
VTOKEN = STAGE / "bin/vtoken"


def configure(home, websign, *, is_trusted=False):
    """Writes the settings, for the real app as well as for the one without windows.
    is_trusted says that the system trusts the server already."""
    (home.path / ".config/vtokenrc").write_text(
        f"[General]\nLanguage=en\n[Server]\nRootUrl={websign.root}\n"
        + ("" if is_trusted else f"CaFile={websign.pki / 'tls-ca.pem'}\n"))


class HeadlessApp:
    """tests/core's vtoken-headless: the real core, and in place of the windows a
    user who does what the options say, such as "--code", CODE or "--refuse".
    The options and the events are described in headless.cpp."""

    PROGRAM = BUILD and BUILD / "tests/core/vtoken-headless"

    def __init__(self, home, websign, *options):
        configure(home, websign)
        self.events = Events(home.logs / "vtoken-events.jsonl")
        with open(self.events.path, "ab") as output:
            self.program = home.start("vtoken-headless", self.PROGRAM, "--sign-in",
                                      "--approve", f"{websign.root}/_test/approve", *options, stdout=output)
        self.events.wait_for("login", phase="SignedIn")
