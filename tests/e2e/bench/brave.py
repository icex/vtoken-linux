# SPDX-License-Identifier: GPL-3.0-or-later
"""Brave, driven over the DevTools protocol."""

import json
import pathlib

from .home import PATIENCE, wait_for
from .nss import Database
from .remote import PageError, Remote, RemoteError

POLICIES = pathlib.Path("/etc/brave/policies/managed")  # the container's own /etc
# Accessibility is what makes its dialogs visible to bench.windows.
VISIBLE = ["--ozone-platform=wayland", "--force-renderer-accessibility=complete"]


class Tab:
    def __init__(self, remote, target):
        self.target = target
        self._remote = remote
        self._session = remote.call("Target.attachToTarget", {"targetId": target, "flatten": True})["sessionId"]

    def _call(self, method, parameters=None, **options):
        return self._remote.call(method, parameters, sessionId=self._session, **options)

    def open(self, url, timeout=PATIENCE):
        """Opens a page and waits until it is there, which includes logging in to it."""
        error = self._call("Page.navigate", {"url": url}, timeout=timeout).get("errorText")
        if error:
            raise PageError(error)
        self.wait_until_loaded(timeout)

    def wait_until_loaded(self, timeout=PATIENCE):
        wait_for(lambda: self.run("document.readyState") == "complete", "the page to finish loading", timeout)

    def run(self, script):
        """Evaluates JavaScript in the page and returns the value."""
        answer = self._call("Runtime.evaluate", {"expression": script, "awaitPromise": True, "returnByValue": True})
        if "exceptionDetails" in answer:
            raise RemoteError(answer["exceptionDetails"]["exception"]["description"])
        return answer["result"].get("value")

    def text(self):
        return self.run("document.body.innerText")

    def address(self):
        return self.run("location.href")

    def close(self):
        """As the user does it, so that the page hears of it."""
        self._call("Page.close")


class Brave:
    """By default it runs without a window and uses the first certificate that
    fits. With visible=True it opens on the desktop and asks the user which one."""

    PROGRAM = pathlib.Path("/opt/brave-bin/brave")

    def __init__(self, home, *, visible=False):
        self.downloads = home.logs / "downloads"
        self._home = home
        POLICIES.mkdir(parents=True, exist_ok=True)
        (POLICIES / "bench.json").write_text(json.dumps({
            "AutoSelectCertificateForUrls": [] if visible else ['{"pattern": "https://127.0.0.1", "filter": {}}'],
        }))
        profile = home.path / "brave-profile"  # remote control is refused for the default one
        address = profile / "DevToolsActivePort"
        address.unlink(missing_ok=True)  # from before a restart
        self._command = f"{self.PROGRAM} --user-data-dir={profile}"
        self.program = home.start(
            "brave", *self._command.split(), "--remote-debugging-port=0",
            "--no-first-run", "--no-default-browser-check", "--password-store=basic",
            *(VISIBLE if visible else ["--headless=new"]), "about:blank",
            env={"ACCESSIBILITY_ENABLED": "1"})
        port, path = self.program.wait_for_file(address).split()
        self._remote = Remote(f"ws://127.0.0.1:{port}{path}")
        self._remote.call("Browser.setDownloadBehavior", {"behavior": "allow", "downloadPath": str(self.downloads)})

    @staticmethod
    def database(home):
        """The NSS database that Brave will use; it prefers this one to ~/.local/share/pki/nssdb if both exist."""
        return Database(home.path / ".pki/nssdb")

    def new_tab(self):
        return Tab(self._remote, self._remote.call("Target.createTarget", {"url": "about:blank"})["targetId"])

    def wait_for_tab(self, part_of_address, timeout=PATIENCE, but_not=()):
        """Finds a tab that somebody else has opened, such as the app. but_not
        are the tabs that it is not."""
        others = {tab.target for tab in but_not}

        def find():
            targets = self._remote.call("Target.getTargets")["targetInfos"]
            return next((target["targetId"] for target in targets if target["type"] == "page"
                         and part_of_address in target["url"] and target["targetId"] not in others), None)
        tab = Tab(self._remote, wait_for(find, f"tab with {part_of_address}", timeout))

        def has_arrived():
            """The tab has its address before it has left about:blank."""
            try:
                return part_of_address in tab.run("document.readyState === 'complete' ? location.href : ''")
            except RemoteError:
                return False  # between two pages there is none that could answer
        wait_for(has_arrived, f"page {part_of_address}", timeout)
        return tab

    def become_default(self):
        """Makes other programs open their links in this Brave."""
        applications = self._home.path / ".local/share/applications"
        applications.mkdir(exist_ok=True)
        (applications / "brave.desktop").write_text(
            f"[Desktop Entry]\nType=Application\nName=Brave\nExec={self._command} %U\n")
        (self._home.path / ".config/mimeapps.list").write_text(
            "[Default Applications]\nx-scheme-handler/http=brave.desktop\nx-scheme-handler/https=brave.desktop\n")

    def close(self):
        self._remote.close()
        self.program.stop()
