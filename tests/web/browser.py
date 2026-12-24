# SPDX-License-Identifier: GPL-3.0-or-later
"""Drives a headless Chromium-family browser over the DevTools protocol.

The browser gets a home, a profile and an environment of its own below a
temporary directory, no session bus, no display and no names to look up in the
network, so it cannot meet anything that belongs to the user. It is controlled
through a pipe rather than a port, which nobody else can connect to.
"""

import asyncio
import base64
import fcntl
import itertools
import json
import os
import pathlib
import shutil
import subprocess
import tempfile

CANDIDATES = ("/opt/brave-bin/brave", "brave", "brave-browser", "chromium", "google-chrome-stable")
KEYS = {"Tab": 9, "Enter": 13, "Escape": 27, "PageUp": 33, "PageDown": 34,
        "ArrowLeft": 37, "ArrowUp": 38, "ArrowRight": 39, "ArrowDown": 40}
MODIFIERS = {"Alt": 1, "Control": 2, "Meta": 4, "Shift": 8}


def find_browser():
    """The program to use, or None. VTOKEN_TEST_BROWSER overrides the choice."""
    names = [os.environ["VTOKEN_TEST_BROWSER"]] if "VTOKEN_TEST_BROWSER" in os.environ else CANDIDATES
    return next(filter(None, map(shutil.which, names)), None)


class Browser:
    """`async with Browser() as browser: page = await browser.open(url)`"""

    def __init__(self, *arguments):
        self.arguments = arguments
        self.sessions = {}
        self._replies = {}
        self._numbers = itertools.count(1)

    async def __aenter__(self):
        self._home = tempfile.TemporaryDirectory(prefix="browser-", ignore_cleanup_errors=True)
        home = pathlib.Path(self._home.name)
        self.downloads = home / "downloads"
        # TMPDIR is not in the new home, because the browser makes a socket
        # there, and its path may only have 107 characters.
        environment = {"PATH": "/usr/bin:/bin", "LANG": "C.UTF-8", "TZ": "Europe/Bucharest", "HOME": str(home),
                       "TMPDIR": tempfile.gettempdir(), "DBUS_SESSION_BUS_ADDRESS": "unix:path=/nonexistent"}
        for name in ("config", "data", "state", "cache", "runtime"):
            (home / name).mkdir(mode=0o700)
            environment[f"XDG_{name.upper()}_{'DIR' if name == 'runtime' else 'HOME'}"] = str(home / name)

        # The browser reads commands from descriptor 3 and writes to 4.
        def above_ten(descriptor):
            copy = fcntl.fcntl(descriptor, fcntl.F_DUPFD, 10)
            os.close(descriptor)
            return copy

        commands, self._commands = map(above_ten, os.pipe())
        answers, events = map(above_ten, os.pipe())
        self._log = open(home / "log", "w+b")
        self._process = subprocess.Popen(
            [find_browser(), "--headless=new", "--remote-debugging-pipe", f"--user-data-dir={home}/profile",
             "--no-first-run", "--password-store=basic", "--disable-background-networking",
             "--disable-component-update", "--host-resolver-rules=MAP * ~NOTFOUND , EXCLUDE 127.0.0.1",
             *self.arguments, "about:blank"],
            env=environment, stdout=subprocess.DEVNULL, stderr=self._log, close_fds=False,
            preexec_fn=lambda: (os.dup2(commands, 3), os.dup2(events, 4)))
        os.close(commands)
        os.close(events)
        self._reader = asyncio.StreamReader(limit=1 << 28)
        await asyncio.get_running_loop().connect_read_pipe(
            lambda: asyncio.StreamReaderProtocol(self._reader), os.fdopen(answers, "rb"))
        self._listener = asyncio.create_task(self._listen())
        await self.call("Browser.setDownloadBehavior", behavior="allow", downloadPath=str(self.downloads))
        return self

    async def __aexit__(self, *_):
        try:
            await asyncio.wait_for(self.call("Browser.close"), 5)
        except (TimeoutError, ConnectionError):
            pass
        try:
            await asyncio.to_thread(self._process.wait, 10)
        except subprocess.TimeoutExpired:
            self._process.kill()
            self._process.wait()
        self._listener.cancel()
        os.close(self._commands)
        self._log.close()
        self._home.cleanup()

    async def _listen(self):
        while True:
            try:
                message = json.loads((await self._reader.readuntil(b"\0"))[:-1])
            except asyncio.IncompleteReadError:
                self._log.seek(0)
                error = ConnectionError(f"the browser is gone:\n{self._log.read().decode(errors='replace')[-2000:]}")
                for reply in self._replies.values():
                    reply.set_exception(error)
                return
            if "id" in message:
                self._replies.pop(message["id"]).set_result(message)
            elif page := self.sessions.get(message.get("sessionId")):
                page.receive(message["method"], message["params"])

    async def call(self, method, session=None, **parameters):
        number = next(self._numbers)
        message = {"id": number, "method": method, "params": parameters}
        if session:
            message["sessionId"] = session
        reply = self._replies[number] = asyncio.get_running_loop().create_future()
        os.write(self._commands, json.dumps(message).encode() + b"\0")
        answer = await asyncio.wait_for(reply, 30)
        if "error" in answer:
            raise RuntimeError(f"{method}: {answer['error']}")
        return answer["result"]

    async def open(self, url, *, width=1280, height=860, scale=1, dark=False, reduced_motion=False):
        """Opens a tab of this size and waits until the page has settled."""
        target = (await self.call("Target.createTarget", url="about:blank"))["targetId"]
        session = (await self.call("Target.attachToTarget", targetId=target, flatten=True))["sessionId"]
        page = self.sessions[session] = Page(self, session, target)
        for domain in ("Page", "Runtime", "Log", "DOM"):
            await page.call(f"{domain}.enable")
        await page.resize(width, height, scale)
        await page.prefer(dark, reduced_motion)
        await page.call("Page.setInterceptFileChooserDialog", enabled=True)
        await page.go(url)
        return page


class Page:
    def __init__(self, browser, session, target):
        self.browser, self.session, self.target = browser, session, target
        self.complaints = []  # everything the browser wrote to the console
        self._events = {}

    async def call(self, method, **parameters):
        return await self.browser.call(method, self.session, **parameters)

    def receive(self, method, params):
        if method == "Runtime.consoleAPICalled" and params["type"] in ("error", "warning", "assert"):
            self.complaints.append(" ".join(str(a.get("value", a.get("description"))) for a in params["args"]))
        elif method == "Runtime.exceptionThrown":
            details = params["exceptionDetails"]
            self.complaints.append(details.get("exception", {}).get("description", details["text"]))
        elif method == "Log.entryAdded":  # includes violations of the Content-Security-Policy
            entry = params["entry"]
            self.complaints.append(f"{entry['source']}: {entry['text']} {entry.get('url', '')}".rstrip())
        for waiting in self._events.pop(method, []):
            waiting.set_result(params)

    def event(self, method):
        """A future for the next such event."""
        waiting = asyncio.get_running_loop().create_future()
        self._events.setdefault(method, []).append(waiting)
        return waiting

    async def go(self, url):
        loaded = self.event("Page.loadEventFired")
        await self.call("Page.navigate", url=url)
        await asyncio.wait_for(loaded, 20)

    async def close(self):
        await self.browser.call("Target.closeTarget", targetId=self.target)

    async def reload(self):
        loaded = self.event("Page.loadEventFired")
        await self.call("Page.reload")
        await asyncio.wait_for(loaded, 20)

    async def resize(self, width, height, scale=1):
        # An emulated change of the scale alone is not announced to the page, so
        # the width changes as well for a moment.
        for nudge in (1, 0):
            await self.call("Emulation.setDeviceMetricsOverride", width=width + nudge, height=height,
                            deviceScaleFactor=scale, mobile=False)

    async def prefer(self, dark, reduced_motion=False):
        """What the user has set in the desktop."""
        await self.call("Emulation.setEmulatedMedia", features=[
            {"name": "prefers-color-scheme", "value": "dark" if dark else "light"},
            {"name": "prefers-reduced-motion", "value": "reduce" if reduced_motion else "no-preference"}])

    async def run(self, script):
        """The value of a JavaScript expression; promises are awaited."""
        reply = await self.call("Runtime.evaluate", expression=script, returnByValue=True, awaitPromise=True)
        if "exceptionDetails" in reply:
            raise RuntimeError(reply["exceptionDetails"].get("exception", {}).get("description"))
        return reply["result"].get("value")

    async def until(self, script, timeout=10):
        """Waits until a JavaScript expression counts as true."""
        end = asyncio.get_running_loop().time() + timeout
        while not await self.run(f"Boolean({script})"):
            if asyncio.get_running_loop().time() > end:
                raise AssertionError(f"still not true after {timeout} s: {script}")
            await asyncio.sleep(0.03)

    async def appears(self, selector):
        """Waits until the user can see an element, except for scrolling."""
        await self.until(f"document.querySelector({json.dumps(selector)})?.checkVisibility()")

    async def text(self, selector):
        """The text of an element as the user sees it, so empty if it is hidden."""
        return await self.run(f"(e => e.checkVisibility() ? e.innerText.trim() : '')"
                              f"(document.querySelector({json.dumps(selector)}))")

    async def until_text(self, selector, words, timeout=10):
        """Waits until the user can read these words there."""
        await self.until(f"(e => e.checkVisibility() && e.innerText.includes({json.dumps(words)}))"
                         f"(document.querySelector({json.dumps(selector)}))", timeout)

    async def box(self, selector):
        """x, y, width and height of an element in the window."""
        return await self.run(f"(({{x, y, width, height}}) => [x, y, width, height])"
                              f"(document.querySelector({json.dumps(selector)}).getBoundingClientRect())")

    async def center(self, selector):
        x, y, width, height = await self.box(selector)
        return x + width / 2, y + height / 2

    async def mouse(self, kind, x, y, buttons=1, **more):
        await self.call("Input.dispatchMouseEvent", type=kind, x=x, y=y, buttons=buttons,
                        button="none" if kind == "mouseMoved" and not buttons else "left", **more)

    async def click(self, selector):
        """Clicks where a user would, after checking that nothing covers the element."""
        await self.run(f"document.querySelector({json.dumps(selector)}).scrollIntoView({{block: 'nearest'}})")
        x, y = await self.center(selector)
        hit = await self.run(f"(e => !!e?.closest({json.dumps(selector)}) || e?.outerHTML.slice(0, 200) || 'nothing')"
                             f"(document.elementFromPoint({x}, {y}))")
        if hit is not True:
            raise AssertionError(f"{selector} at {x}, {y} is covered by {hit}")
        await self.mouse("mouseMoved", x, y, buttons=0)
        await self.mouse("mousePressed", x, y, clickCount=1)
        await self.mouse("mouseReleased", x, y, buttons=0, clickCount=1)

    async def drag(self, start, end, steps=8, release=True):
        (x, y), (to_x, to_y) = start, end
        await self.mouse("mouseMoved", x, y, buttons=0)
        await self.mouse("mousePressed", x, y, clickCount=1)
        for step in range(1, steps + 1):
            await self.mouse("mouseMoved", x + (to_x - x) * step / steps, y + (to_y - y) * step / steps)
        if release:
            await self.mouse("mouseReleased", to_x, to_y, buttons=0, clickCount=1)

    async def press(self, key, *modifiers):
        parameters = {"key": key, "code": key, "windowsVirtualKeyCode": KEYS.get(key, 0),
                      "modifiers": sum(MODIFIERS[name] for name in modifiers)}
        text = {"text": "\r"} if key == "Enter" else {}
        await self.call("Input.dispatchKeyEvent", type="keyDown", **parameters, **text)
        await self.call("Input.dispatchKeyEvent", type="keyUp", **parameters)

    async def type(self, selector, text):
        """Replaces the text of an input field."""
        await self.run(f"document.querySelector({json.dumps(selector)}).select()")
        await self.call("Input.insertText", text=text)

    async def choose_file(self, button, path):
        """Clicks a button that opens a file dialog, and picks a file there."""
        opened = self.event("Page.fileChooserOpened")
        await self.click(button)
        chooser = await asyncio.wait_for(opened, 5)
        await self.call("DOM.setFileInputFiles", files=[str(path)], backendNodeId=chooser["backendNodeId"])

    async def drop_files(self, *paths, only_hover=False):
        data = {"items": [], "files": [str(path) for path in paths], "dragOperationsMask": 1}
        for kind in ("dragEnter", "dragOver", *(() if only_hover else ("drop",))):
            await self.call("Input.dispatchDragEvent", type=kind, x=200, y=300, data=data)

    async def screenshot(self, path):
        image = await self.call("Page.captureScreenshot", format="png")
        pathlib.Path(path).write_bytes(base64.b64decode(image["data"]))
