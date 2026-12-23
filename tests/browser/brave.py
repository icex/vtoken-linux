# SPDX-License-Identifier: GPL-3.0-or-later
"""Brave with our extension, in a home of its own, under remote control."""

import collections
import contextlib
import itertools
import json
import os
import pathlib
import re
import select
import subprocess
import time
import urllib.request

HERE = pathlib.Path(__file__).resolve().parent
EXTENSION = HERE.parents[1] / "src/browser/extension"
ID = re.search(r'VTOKEN_EXTENSION_ID "(\w+)"',
               (HERE.parents[1] / "src/browser/host/extension_id.h").read_text()).group(1)


def wait_for(condition, what, timeout=15):
    """Returns the first true value of condition()."""
    deadline = time.monotonic() + timeout
    while not (value := condition()):
        if time.monotonic() > deadline:
            raise TimeoutError(f"waited {timeout} s for {what}")
        time.sleep(0.05)
    return value


class DevTools:
    """The DevTools protocol over two pipes, a zero byte after each message."""

    def __init__(self, incoming, outgoing):
        self._incoming = incoming
        self._outgoing = os.fdopen(outgoing, "wb")
        self._received = b""
        self._numbers = itertools.count(1)

    def call(self, method, session=None, timeout=30, **parameters):
        message = {"id": next(self._numbers), "method": method, "params": parameters}
        if session:
            message["sessionId"] = session
        self._outgoing.write(json.dumps(message).encode() + b"\0")
        self._outgoing.flush()
        deadline = time.monotonic() + timeout
        while (answer := self._receive(deadline, method)).get("id") != message["id"]:
            pass  # an event, which nobody here waits for
        if "error" in answer:
            raise RuntimeError(f"{method}: {answer['error']['message']}")
        return answer["result"]

    def _receive(self, deadline, method):
        while b"\0" not in self._received:
            if not select.select([self._incoming], [], [], max(0, deadline - time.monotonic()))[0]:
                raise TimeoutError(f"{method}: no answer from the browser")
            data = os.read(self._incoming, 1 << 20)
            if not data:
                raise ConnectionError(f"{method}: the browser has gone")
            self._received += data
        message, _, self._received = self._received.partition(b"\0")
        return json.loads(message)

    def close(self):
        self._outgoing.close()
        os.close(self._incoming)


Tab = collections.namedtuple("Tab", "id page")  # DevTools has a target for each of the two


class SigningPage:
    """The page of standin-vtoken-sign in a new tab."""

    def __init__(self, address):
        self.address = address
        server = address.partition("#")[0]
        with urllib.request.urlopen(server + "arguments") as reply:
            self.arguments = json.load(reply)
        with urllib.request.urlopen(server + "document") as reply:
            self.document = reply.read()
        urllib.request.urlopen(server + "quit").close()

    @property
    def name(self):
        return self.arguments[self.arguments.index("--name") + 1]


class Brave:
    """directory is for everything that the browser and its programs write.
    options and environment are for the browser in addition to the usual ones."""

    def __init__(self, directory, host, extension=EXTENSION, options=(), environment=None):
        self.directory = directory
        self.host = host
        home = directory / "home"
        self._manifest = home / ".config/BraveSoftware/Brave-Browser/NativeMessagingHosts/local.vtoken.sign.json"
        self._manifest.parent.mkdir(parents=True, exist_ok=True)
        self.connect_host()
        self.sign = directory / "prefix/bin/vtoken-sign"
        self.sign.parent.mkdir(parents=True, exist_ok=True)
        self.use_sign()
        (directory / "run").mkdir(mode=0o700, exist_ok=True)

        environment = {
            "PATH": os.environ["PATH"], "HOME": str(home), "XDG_CONFIG_HOME": str(home / ".config"),
            "XDG_RUNTIME_DIR": str(directory / "run"), "DBUS_SESSION_BUS_ADDRESS": "disabled:",
            "VTOKEN_PREFIX": str(directory / "prefix"), **(environment or {})}
        browser_in, ours_out = os.pipe()
        ours_in, browser_out = os.pipe()
        # The browser expects the pipes as descriptors 3 and 4.
        with open(directory / "brave.log", "ab") as log:
            self._process = subprocess.Popen(
                ["bash", "-c", f'exec "$@" 3<&{browser_in} 4>&{browser_out}', "bash", "brave",
                 f"--user-data-dir={directory / 'profile'}", "--remote-debugging-pipe",
                 "--enable-unsafe-extension-debugging", "--no-first-run", "--no-default-browser-check",
                 "--disable-background-networking", "--disable-component-update", "--disable-sync",
                 "--password-store=basic", "--disable-gpu",
                 "--host-resolver-rules=MAP * ~NOTFOUND, EXCLUDE 127.0.0.1, EXCLUDE localhost", *options],
                env=environment, pass_fds=(browser_in, browser_out), stdin=subprocess.DEVNULL, stdout=log, stderr=log)
        os.close(browser_in)
        os.close(browser_out)
        self._devtools = DevTools(ours_in, ours_out)
        if extension:
            loaded = self.call("Extensions.loadUnpacked", path=str(extension), enableInIncognito=True)
            assert loaded["id"] == ID
        self._seen = set()

    def connect_host(self):
        """What vtoken-setup does. Brave looks here and not in the profile."""
        self._manifest.write_text(json.dumps({
            "name": "local.vtoken.sign", "description": "test", "type": "stdio", "path": str(self.host),
            "allowed_origins": [f"chrome-extension://{ID}/"]}))

    def disconnect_host(self):
        self._manifest.unlink()

    def use_sign(self, program=HERE / "standin-vtoken-sign"):
        """Puts a program in the place of vtoken-sign."""
        self.sign.unlink(missing_ok=True)
        self.sign.symlink_to(program)

    def hosts(self):
        """The ids of the running vtoken-browser-host processes."""
        found = []
        for process in pathlib.Path("/proc").glob("[0-9]*"):
            try:
                command = (process / "cmdline").read_bytes()
            except OSError:
                continue
            if command.startswith(os.fsencode(self.host) + b"\0"):
                found.append(int(process.name))
        return found

    def call(self, method, session=None, timeout=30, **parameters):
        return self._devtools.call(method, session, timeout, **parameters)

    def targets(self, *kinds):
        """What there is of some kinds: "page", "tab" (which holds a page) or "service_worker"."""
        return self.call("Target.getTargets", filter=[{"type": kind} for kind in kinds])["targetInfos"]

    def open(self, address, until="document.readyState === 'complete'", how=None):
        """Opens a tab in front, or lets how(address) do it, and waits until the
        expression is true there."""
        known = {target["targetId"] for target in self.targets("tab", "page")}

        def find():
            new = {target["type"]: target["targetId"] for target in self.targets("tab", "page")
                   if target["targetId"] not in known}
            return Tab(new["tab"], new["page"]) if len(new) == 2 else None

        if how:
            how(address)
        else:
            self.call("Target.createTarget", url=address)
        tab = wait_for(find, "the tab")
        wait_for(lambda: self.run(tab.page, f"location.href !== 'about:blank' && ({until})"), f"{address} to load")
        return tab

    @contextlib.contextmanager
    def _session(self, target):
        session = self.call("Target.attachToTarget", targetId=target, flatten=True)["sessionId"]
        try:
            yield session
        finally:
            self.call("Target.detachFromTarget", sessionId=session)

    def run(self, target, script):
        """The value of a JavaScript expression or promise in a page."""
        with self._session(target) as session:
            answer = self.call("Runtime.evaluate", session, expression=script, awaitPromise=True, returnByValue=True,
                               userGesture=True)
        if "exceptionDetails" in answer:
            raise RuntimeError(answer["exceptionDetails"]["exception"]["description"])
        return answer["result"].get("value")

    def right_click(self, tab, x, y):
        with self._session(tab.page) as session:
            for event in ("mousePressed", "mouseReleased"):
                self.call("Input.dispatchMouseEvent", session, type=event, x=x, y=y, button="right", clickCount=1)

    def press_button(self, tab):
        """As good as a click on our button: the browser lets the extension into
        this tab, and only there."""
        self.call("Target.activateTarget", targetId=tab.page)
        self.call("Extensions.triggerAction", id=ID, targetId=tab.id)

    def _new_page(self, pattern, what, timeout):
        def find():
            for target in self.targets("page"):
                if re.match(pattern, target["url"]) and target["targetId"] not in self._seen:
                    return target
            return None
        target = wait_for(find, what, timeout)
        self._seen.add(target["targetId"])
        return target

    def signing_page(self, timeout=15):
        """Waits for the next signing page."""
        return SigningPage(self._new_page(r"http://127\.0\.0\.1:\d+/#", "the signing page", timeout)["url"])

    def explanation(self, timeout=15):
        """Waits for the next explanation why there is no signing page."""
        target = self._new_page(rf"chrome-extension://{ID}/explain\.html", "an explanation", timeout)["targetId"]
        wait_for(lambda: self.run(target, "document.querySelector('p')?.textContent"), "the explanation to load")
        return target

    def worker(self):
        """The extension's service worker, if it is running. To look at it keeps it running."""
        return next((target["targetId"] for target in self.targets("service_worker") if ID in target["url"]), None)

    def answers(self):
        """How many signing pages and explanations are there that nobody has waited for?"""
        return sum(1 for target in self.targets("page") if target["targetId"] not in self._seen
                   and re.match(rf"http://127\.0\.0\.1:\d+/#|chrome-extension://{ID}/", target["url"]))

    def close_tabs(self):
        """Leaves one empty tab. A window at our button closes by itself."""
        empty = self.open("data:,")
        for tab in self.targets("tab"):
            if tab["targetId"] != empty.id:
                self.call("Target.closeTarget", targetId=tab["targetId"])

    def __enter__(self):
        return self

    def __exit__(self, *exception):
        self.close()

    def close(self):
        self.call("Browser.close")
        self._process.wait(20)
        self._devtools.close()
