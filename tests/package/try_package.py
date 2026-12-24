#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Uses a package the way somebody does who has just installed it: signs in to a
stand-in for webSIGN, connects Firefox, signs like a browser, and signs a PDF.

    try_package.py [--out DIR] [--trust COMMAND] [--kwin] [APPIMAGE]

Without an AppImage it tries the vtoken, vtoken-sign and vtoken-setup in PATH. It
has a home, a D-Bus session, a screen and a keyring of its own, but it is not as
tight as the end-to-end tests, so run it in a container. Logs and screenshots go to
DIR.

Needed are Xvfb, gnome-keyring, at-spi2-core, the NSS tools, openssl, ImageMagick
and the Python modules aiohttp, cryptography and gi.

COMMAND makes the system trust the authority in a file, which comes as an argument.
Then vTOKEN has to find it where it finds those of the real servers. Without a command
it is told where the file is.

With --kwin the desktop has KDE's window manager, and the popup has to come to the
front while the user is in another window. This needs kwin_x11, kdialog and xdotool.
"""

import argparse
import itertools
import os
import pathlib
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
import time

from gi.repository import Gio, GLib

HERE = pathlib.Path(__file__).resolve().parent
sys.path[:0] = [str(HERE.parent / "e2e"), str(HERE.parent / "sign")]
os.environ.setdefault("LANG", "C.UTF-8")
os.environ.setdefault("VTOKEN_BUILD", "/nonexistent")

import signserver  # noqa: E402
from bench import pdf  # noqa: E402
from bench.app import configure  # noqa: E402
from bench.home import Home, wait_for  # noqa: E402
from bench.nss import Database  # noqa: E402
from bench.servers import HOLDER, WebSign  # noqa: E402
from bench.windows import CONNECTION, Windows  # noqa: E402

PASSWORD = b"the password of the login"
OTHER_WINDOW = "another program"
CODES = itertools.count(123456)


class Computer:
    """The home of a user who is logged in to a desktop."""

    def __init__(self, directory, out, app_image, kwin):
        self.home = Home(directory, out)
        self.env = self.home.env
        self._screenshots = itertools.count(1)
        self._out = out
        self.opened = self.home.directory / "opened-in-browser"
        programs = self.home.directory / "bin"
        programs.mkdir()
        self.env["PATH"] = f"{programs}:{self.env['PATH']}"
        self.env["XDG_DATA_DIRS"] = "/usr/local/share:/usr/share"
        if "APPIMAGE_EXTRACT_AND_RUN" in os.environ:
            self.env["APPIMAGE_EXTRACT_AND_RUN"] = os.environ["APPIMAGE_EXTRACT_AND_RUN"]
        scripts = {"xdg-open": f'env >"{self.opened}.env"; echo "$1" >"{self.opened}.new"; '
                               f'mv "{self.opened}.new" "{self.opened}"'}
        if app_image:
            scripts |= {"vtoken": f'exec "{app_image}" "$@"', "vtoken-sign": f'exec "{app_image}" sign "$@"',
                        "vtoken-setup": f'exec "{app_image}" setup "$@"'}
        for name, command in scripts.items():
            (programs / name).write_text(f"#!/bin/sh\n{command}\n")
            (programs / name).chmod(0o755)
        self._start_session()
        self.kwin = kwin
        if kwin:
            self.home.start("kwin", "kwin_x11", env={"KWIN_COMPOSE": "N"})
            self.home.start("other", "kdialog", "--title", OTHER_WINDOW, "--msgbox", "The user is here.")

    def _start_session(self):
        read, write = os.pipe()
        self.home.start("screen", "Xvfb", "-displayfd", write, "-screen", "0", "1280x900x24", "-nolisten", "tcp",
                        pass_fds=[write])
        os.close(write)
        with os.fdopen(read) as display:
            number = display.readline().strip()
        bus = self.home.runtime / "bus"
        self.env |= {"DBUS_SESSION_BUS_ADDRESS": f"unix:path={bus}", "DISPLAY": f":{number}",
                     "XDG_SESSION_TYPE": "x11", "XDG_CURRENT_DESKTOP": "GNOME",
                     "QT_LINUX_ACCESSIBILITY_ALWAYS_ON": "1", "QT_FORCE_STDERR_LOGGING": "1"}
        self.home.start("dbus", "dbus-daemon", "--session", "--nofork", f"--address=unix:path={bus}")
        wait_for(bus.exists, "the D-Bus session")
        # As the login does it, with the password that was typed there.
        subprocess.run(["gnome-keyring-daemon", "--daemonize", "--components=secrets", "--login"], input=PASSWORD,
                       env=self.env, check=True, stdout=subprocess.DEVNULL)
        subprocess.run(["gnome-keyring-daemon", "--start", "--components=secrets"], env=self.env, check=True,
                       stdout=subprocess.DEVNULL)
        self.windows = Windows(self.env)

    def run(self, *command):
        return subprocess.run([str(part) for part in command], env=self.env, check=True, text=True,
                              stdin=subprocess.DEVNULL, stdout=subprocess.PIPE).stdout

    def program(self, name):
        return shutil.which(name, path=self.env["PATH"])

    def address_opened(self):
        """What a program has had opened in the browser since the last time."""
        address = wait_for(lambda: self.opened.exists() and self.opened.read_text().strip(), "a page in the browser")
        self.opened.unlink()
        return address

    def check_browser(self):
        """It goes on when an AppImage has ended, so nothing in it may lead to where that was mounted."""
        environment = self.opened.with_name(f"{self.opened.name}.env").read_text()
        assert not re.search("^(APPDIR|APPIMAGE|ARGV0|OWD)=", environment, re.MULTILINE), environment
        for name in ("PATH", "XDG_DATA_DIRS"):
            assert f"{name}={self.env[name]}\n" in environment, environment

    def screenshot(self, name):
        self.run("import", "-window", "root", self._out / f"{next(self._screenshots)}-{name}.png")

    def find_window(self, option, value):
        """Waits for a window with this --name or --class. xdotool asks all windows for theirs, and dies if one of
        them closes meanwhile, whichever it is."""
        def search():
            found = subprocess.run(["xdotool", "search", "--onlyvisible", option, value], env=self.env, text=True,
                                   stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
            return found.returncode == 0 and found.stdout.split()
        return wait_for(search, f"a window with {option} {value}")[0]

    def click_into(self, title):
        """What the user does before something asks for a code. KWin gives a new window the focus by itself only
        if nothing was clicked since its program last heard of a change, such as another active window."""
        if self.kwin:
            window = self.find_window("--name", title)
            self.run("xdotool", "windowactivate", "--sync", window, "mousemove", "--window", window, 10, 10,
                     "click", 1, "sleep", 0.5, "click", 1)

    def click_tray_icon(self, app):
        """Tells the program about a click, as Plasma 5 does, instead of opening the menu."""
        bus = Gio.DBusConnection.new_for_address_sync(self.env["DBUS_SESSION_BUS_ADDRESS"], CONNECTION, None, None)

        def call(name, path, interface, method, arguments=None):
            return bus.call_sync(name, path, interface, method, arguments, None, Gio.DBusCallFlags.NONE, 5000, None)

        def pid(name):
            return call(*daemon, "GetConnectionUnixProcessID", GLib.Variant("(s)", (name,))).unpack()[0]

        daemon = ("org.freedesktop.DBus", "/", "org.freedesktop.DBus")
        clicks = 0
        for name in call(*daemon, "ListNames").unpack()[0]:
            if name.startswith(":") and pid(name) == app.pid:
                try:
                    call(name, "/StatusNotifierItem", "org.kde.StatusNotifierItem", "Activate",
                         GLib.Variant("(ii)", (600, 400)))
                    clicks += 1
                except GLib.Error:
                    pass  # The icon has a connection of its own, and this is another one.
        assert clicks == 1, clicks

    def wait_until_in_front(self, title):
        def is_in_front():
            active = subprocess.run(["xdotool", "getactivewindow", "getwindowname"], env=self.env, text=True,
                                    stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
            return active.stdout.strip() == title
        if self.kwin:
            wait_for(is_in_front, f"{title} in front")

    def close(self):
        self.home.close()


def step(text):
    print(f"{time.monotonic() - step.start:6.1f} s  {text}", flush=True)


step.start = time.monotonic()


def enter_code(computer, websign, requester):
    """What the user does when the popup comes."""
    windows = computer.windows
    code = str(next(CODES))
    websign.configure(code=code)  # it takes each code only once
    text = windows.wait_for("codeWindow", "requesterText", timeout=60).text()
    assert requester in text, text
    computer.wait_until_in_front("vTOKEN: code")
    time.sleep(1.5)  # it takes no answer that comes too early to be meant for it
    windows.find("codeWindow", "codeField").fill_in(code)
    computer.screenshot("code")
    windows.find("codeWindow", "okButton").press()
    windows.wait_until_gone("codeWindow")


def try_everything(computer, trust):
    home, windows = computer.home, computer.windows
    for command in ("vtoken --version", "vtoken-sign --version", "vtoken-setup status"):
        step(computer.run(*command.split()).strip().replace("\n", "\n" + 10 * " "))

    websign = WebSign(home)
    if trust:
        subprocess.run([*trust, websign.pki / "tls-ca.pem"], check=True, stdout=subprocess.DEVNULL)
    configure(home, websign, is_trusted=bool(trust))
    profile = Database(home.path / ".mozilla/firefox/abcd1234.default")
    (profile.directory.parent / "profiles.ini").write_text(
        "[Profile0]\nName=default\nIsRelative=1\nPath=abcd1234.default\nDefault=1\n")

    app = home.start("vtoken", computer.program("vtoken"))
    windows.wait_for("loginWindow", "panelButton", timeout=60).press()
    windows.wait_for("browsersDialog", "connect:firefox").press()
    windows.wait_for("browsersDialog", "disconnect:firefox")
    computer.screenshot("connected")
    windows.find("browsersDialog", "closeButton").press()
    windows.wait_until_gone("browsersDialog")
    step("Firefox is connected")

    computer.click_into("vTOKEN for Linux")
    windows.wait_for("loginWindow", "signInButton").press()
    code = windows.wait_for("loginWindow", "userCode").text()
    assert code in computer.address_opened()
    computer.check_browser()
    computer.screenshot("sign-in")
    websign.approve()
    windows.wait_until_gone("loginWindow")
    step("signed in")
    if computer.kwin:
        computer.click_tray_icon(app)
        # A screen reader hears of menus in another way, so this is done with the keyboard.
        computer.find_window("--class", "vtoken")
        computer.screenshot("menu")
        computer.run("xdotool", "key", "Down", "Down", "Down", "Return")  # Connect browsers…
        windows.wait_for("browsersDialog", "closeButton").press()
        step("a click on the tray icon opens the menu")

    certificates = computer.run("certutil", "-L", "-h", "all", "-d", f"sql:{profile.directory}")
    token, = {line.split(":")[0] for line in certificates.splitlines() if "vToken" in line}
    nickname = f"{token}:{HOLDER}"
    message, signature = home.path / "message", home.path / "message.p7s"
    message.write_text("a message\n")
    computer.click_into(OTHER_WINDOW)
    # Without -Y NONE it wants to recommend the certificate for encryption too, for which it is not meant.
    signing = home.start("cmsutil", "cmsutil", "-S", "-G", "-Y", "NONE", "-N", nickname,
                         "-d", f"sql:{profile.directory}", "-i", message, "-o", signature)
    enter_code(computer, websign, "cmsutil")
    assert signing.popen.wait(20) == 0, signing.ending()
    signed = computer.run("openssl", "cms", "-verify", "-inform", "DER", "-in", signature, "-purpose", "any",
                          "-CAfile", websign.pki / "ca.pem", "-partial_chain")
    assert signed == message.read_text(), signed
    step("a program with the module has signed")

    app.stop()
    home.start("vtoken-again", computer.program("vtoken"), "--background")
    contract = home.path / "contract.pdf"
    contract.write_bytes(pdf.sample())
    signserver.PROGRAM = computer.program("vtoken-sign")
    server = signserver.Server(computer, contract).open_session()
    computer.check_browser()
    try:
        picture = server.page(0)
        assert picture.status == 200 and picture.body.startswith(b"\x89PNG"), picture
        (home.logs / "page.png").write_bytes(picture.body)
        wait_for(lambda: server.state["certificates"], "the certificate, after a restart of the app")
        computer.click_into(OTHER_WINDOW)
        answer = server.sign()
        assert answer.status in (200, 202), answer
        enter_code(computer, websign, "contract.pdf")
        assert server.outcome()["state"] == "done", server.outcome()
        assert HOLDER in pdf.signer(server.result(), websign.pki / "ca.pem")
    finally:
        server.process.terminate()
        server.process.wait(20)
    assert websign.count("device") == 1  # not another sign-in
    step("a PDF is signed, after a restart of the app and without signing in again")

    computer.run("vtoken-setup", "disconnect", "--all")
    assert "vToken" not in computer.run("modutil", "-list", "-dbdir", f"sql:{profile.directory}")
    assert websign.violations() == [], websign.violations()
    step("Firefox is disconnected")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=pathlib.Path)
    parser.add_argument("--trust", type=shlex.split, metavar="COMMAND")
    parser.add_argument("--kwin", action="store_true")
    parser.add_argument("app_image", type=pathlib.Path, nargs="?")
    args = parser.parse_args()
    out = (args.out or pathlib.Path(tempfile.mkdtemp(prefix="try-package-out-"))).resolve()
    out.mkdir(parents=True, exist_ok=True)
    # Some desktops mount a file system there for their document portal, and it can stay.
    with tempfile.TemporaryDirectory(prefix="try-", ignore_cleanup_errors=True) as directory:
        computer = Computer(directory, out, args.app_image and args.app_image.resolve(), args.kwin)
        try:
            try_everything(computer, args.trust)
        except BaseException:
            computer.screenshot("failed")
            print(f"The logs are in {out}", file=sys.stderr)
            raise
        finally:
            computer.close()


if __name__ == "__main__":
    main()
