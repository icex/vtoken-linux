# SPDX-License-Identifier: GPL-3.0-or-later
"""Firefox, driven over WebDriver BiDi."""

import json
import pathlib

from .home import PATIENCE
from .nss import Database
from .remote import PageError, Remote, RemoteError

PREFERENCES = {
    "security.default_personal_cert": "Select Automatically",  # or it would ask which certificate to use
    "devtools.jsonview.enabled": False,  # show JSON as it is
}


class Tab:
    def __init__(self, remote):
        self._remote = remote
        self._context = remote.call("browsingContext.create", {"type": "tab"})["context"]

    def open(self, url, timeout=PATIENCE):
        """Opens a page and waits until it is there, which includes logging in to it."""
        try:
            self._remote.call("browsingContext.navigate",
                              {"context": self._context, "url": url, "wait": "complete"}, timeout=timeout)
        except RemoteError as error:
            raise PageError(str(error)) from None

    def run(self, script):
        """Evaluates JavaScript in the page and returns the value."""
        answer = self._remote.call("script.evaluate", {
            "expression": f"Promise.resolve({script}).then(value => JSON.stringify(value ?? null))",
            "target": {"context": self._context}, "awaitPromise": True})
        if answer["type"] == "exception":
            raise RemoteError(answer["exceptionDetails"]["text"])
        return json.loads(answer["result"]["value"])

    def text(self):
        return self.run("document.body.innerText")

    def address(self):
        return self.run("location.href")


class Firefox:
    PROGRAM = pathlib.Path("/usr/lib/firefox/firefox")

    def __init__(self, home):
        self._home = home
        profile = self.database(home).directory
        (profile / "user.js").write_text("".join(
            f"user_pref({json.dumps(name)}, {json.dumps(value)});\n" for name, value in PREFERENCES.items()))
        self.program = home.start("firefox", self.PROGRAM, "--headless", "--no-remote", "--profile", profile,
                                  "--remote-debugging-port", 0, "about:blank")
        port = json.loads(self.program.wait_for_file(profile / "WebDriverBiDiServer.json"))["ws_port"]
        self._remote = Remote(f"ws://127.0.0.1:{port}/session")
        self._remote.call("session.new", {"capabilities": {}})

    @staticmethod
    def database(home):
        """The NSS database that Firefox will use, in its profile."""
        return Database(home.path / "firefox-profile")

    def new_tab(self):
        return Tab(self._remote)

    def close(self):
        self._remote.close()
        self.program.stop()
