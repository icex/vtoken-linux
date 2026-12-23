#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Whether the windows really get in front of other programs, which only KWin
can say. Runs itself in a desktop of its own.

    test_focus.py PATH/TO/private-session.sh PATH/TO/vtoken-fake PATH/TO/otherprogram

Exits with 77 if KWin is not installed.
"""
import json
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile
import time
import unittest

import dbus
import dbus.mainloop.glib
import dbus.service

from runningprogram import RunningProgram, call, end, install_setup, wait_for

OTHER = "Other program"
POPUP = "Paperless vToken: authorization code"
SIGN_IN = "Paperless vToken"


class KWin(dbus.service.Object):
    """Runs scripts in KWin. In them, report(value) sends something here."""

    NAME = "local.vtoken.focustest"

    def __init__(self, bus):
        super().__init__(bus, "/", dbus.service.BusName(self.NAME, bus))
        self._bus = bus
        self._reports = []

    @dbus.service.method(NAME, in_signature="s")
    def report(self, value):
        self._reports.append(json.loads(value))

    def next_report(self):
        wait_for(lambda: self._reports, "a report from KWin")
        return self._reports.pop(0)

    def _scripting(self, method, *arguments):
        return call(self._bus, "org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting", method, *arguments)

    def load(self, code):
        """Starts a script, which has to report something at once. Returns that
        and a name with which the script can be unloaded."""
        with tempfile.NamedTemporaryFile("w", suffix=".js") as script:
            script.write(f'const report = value => callDBus("{self.NAME}", "/", "{self.NAME}", "report", '
                         f"JSON.stringify(value)); {code}")
            script.flush()
            self._scripting("loadScript", script.name, script.name)
            self._scripting("start")
            return self.next_report(), script.name

    def unload(self, name):
        self._scripting("unloadScript", name)

    def run(self, code):
        """What the script reports."""
        report, name = self.load(code)
        self.unload(name)
        return report

    def window(self, caption):
        """What KWin knows about a window, or None if it does not exist."""
        return self.run("""const stack = workspace.stackingOrder;
            const window = stack.find(window => window.caption === %s);
            report(window ? {height: stack.indexOf(window), active: window.active, above: window.keepAbove,
                             everywhere: window.onAllDesktops, inTaskbar: !window.skipTaskbar} : null);"""
                        % json.dumps(caption))

    def activate(self, caption):
        """Like a click on the window in the task bar."""
        self.run("""workspace.activeWindow = workspace.stackingOrder.find(window => window.caption === %s);
            report(true);""" % json.dumps(caption))
        self.wait_until_active(caption)

    def wait_until_active(self, caption):
        return wait_for(lambda: (window := self.window(caption)) and window["active"] and window, f"{caption} to be active")


class FocusTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory(prefix="vtoken-")
        self.addCleanup(directory.cleanup)
        prefix = pathlib.Path(directory.name) / "prefix"
        install_setup(prefix)
        env = os.environ | {"VTOKEN_PREFIX": str(prefix), "LC_ALL": "en_US.UTF-8", "PYTHONDONTWRITEBYTECODE": "1"}
        bus = dbus.SessionBus()
        self.program = RunningProgram([PROGRAM, "--background"], env, bus)
        self.addCleanup(end, self.program.process)
        self.kwin = KWin(bus)
        self.addCleanup(self.kwin.remove_from_connection)
        other = subprocess.Popen([OTHER_PROGRAM])
        self.addCleanup(end, other)
        wait_for(lambda: self.kwin.window(OTHER), "the other program")
        self.kwin.activate(OTHER)

    def test_the_popup_comes_to_the_front_and_stays_there(self):
        self.program.tell("askForCode", dbus.UInt64(1))
        popup = self.kwin.wait_until_active(POPUP)
        self.assertTrue(popup["above"] and popup["everywhere"] and popup["inTaskbar"], popup)
        self.assertEqual(self.program.tell("focus"), "codeField")

        # The user goes back to the other program. The popup lets go of the
        # keyboard, but stays visible.
        self.kwin.activate(OTHER)
        popup = self.kwin.window(POPUP)
        self.assertFalse(popup["active"])
        self.assertGreater(popup["height"], self.kwin.window(OTHER)["height"])
        self.assertEqual(self.program.tell("focus"), "")

        # The next question gets the attention again, with the window still open.
        self.program.tell("askForCode", dbus.UInt64(2))
        self.kwin.wait_until_active(POPUP)
        wait_for(lambda: self.program.tell("focus") == "codeField", "the code field to get the keys")

        # And also after the window was gone in between.
        self.program.tell("withdrawPrompt")
        wait_for(lambda: self.kwin.window(OTHER)["active"], "the other program to get the keys back")
        self.program.tell("askForCode", dbus.UInt64(3))
        self.assertTrue(self.kwin.wait_until_active(POPUP)["above"])

    def test_the_popup_comes_to_the_front_whatever_other_scripts_do(self):
        """KWin numbers scripts by how many there are. When one of them has
        gone, the next one gets a number that is still in use."""
        _, older = self.kwin.load("report(null);")
        _, newer = self.kwin.load("""workspace.windowAdded.connect(window =>
                window.keepAboveChanged.connect(() => report(window.caption)));
            report(null);""")
        self.addCleanup(self.kwin.unload, newer)
        self.kwin.unload(older)
        self.program.tell("askForCode", dbus.UInt64(1))
        self.assertEqual(self.kwin.next_report(), POPUP)

    def test_the_sign_in_window_comes_to_the_front(self):
        for _ in range(2):  # when it appears, and when it is already there, but behind the other window
            self.program.tell("needSignIn", "Brave", False)
            window = self.kwin.wait_until_active(SIGN_IN)
            self.assertGreater(window["height"], self.kwin.window(OTHER)["height"])
            self.assertFalse(window["above"])
            self.kwin.activate(OTHER)


def remove(directory):
    """Desktop services mount file systems in there, and take a moment to end."""
    for _ in range(100):
        shutil.rmtree(directory, ignore_errors=True)
        if not directory.exists():
            return
        time.sleep(0.05)
    shutil.rmtree(directory)  # says what is in the way


def run_in_a_desktop_of_its_own(private_session, *programs):
    if not shutil.which("kwin_wayland"):
        print("KWin is not installed")
        return 77
    state = pathlib.Path(tempfile.mkdtemp(prefix="vtoken-"))
    try:
        config = state / "home/.config"
        config.mkdir(parents=True)
        # The strictest level, so that nothing gets the focus by KWin's leave.
        (config / "kwinrc").write_text("[Windows]\nFocusStealingPreventionLevel=4\n")
        return subprocess.run([private_session, state, sys.executable, "-B", __file__, "--inside", *programs],
                              check=False).returncode
    finally:
        remove(state)


if __name__ == "__main__":
    if sys.argv[1] != "--inside":
        sys.exit(run_in_a_desktop_of_its_own(*sys.argv[1:]))
    PROGRAM, OTHER_PROGRAM = sys.argv[2:]
    dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
    # The session keeps stderr for KWin's messages. PyGObject itself uses what Python 3.14 deprecates.
    unittest.main(argv=sys.argv[:1], testRunner=unittest.TextTestRunner(sys.stdout, warnings="ignore"))
