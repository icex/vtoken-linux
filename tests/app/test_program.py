#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The program vtoken as a whole: its command line, the single instance, the
tray icon and the notifications. It is built with fakecore.cpp in the place of
src/core and runs on a D-Bus of its own, on which this file plays the desktop.

    test_program.py PATH/TO/vtoken-fake
"""
import os
import pathlib
import subprocess
import sys
import tempfile
import unittest

import dbus
import dbus.mainloop.glib
import dbus.service

from runningprogram import RunningProgram, call, end, install_setup, wait_for

PROGRAM = sys.argv.pop(1)
APP_RUN = pathlib.Path(__file__).resolve().parents[2] / "packaging/bundle/AppRun"
MENU = "com.canonical.dbusmenu"

# Without service directories, so that nothing of the real desktop is started.
BUS_CONFIG = """<busconfig><type>session</type><listen>unix:dir={}</listen><policy context="default">
<allow send_destination="*"/><allow receive_sender="*"/><allow own="*"/></policy></busconfig>"""


class Notifications(dbus.service.Object):
    """The desktop's notification server."""

    NAME = "org.freedesktop.Notifications"

    def __init__(self, bus):
        super().__init__(bus, "/org/freedesktop/Notifications", dbus.service.BusName(self.NAME, bus))
        self.shown = {}
        self.texts = []

    @dbus.service.method(NAME, out_signature="as")
    def GetCapabilities(self):
        return ["actions", "body", "body-markup"]

    @dbus.service.method(NAME, out_signature="ssss")
    def GetServerInformation(self):
        return "test", "test", "1", "1.2"

    @dbus.service.method(NAME, in_signature="susssasa{sv}i", out_signature="u")
    def Notify(self, app, replaces, icon, title, body, actions, hints, timeout):
        self.texts.append(f"{title}: {body}")
        number = len(self.texts)
        self.shown[number] = str(body)
        return dbus.UInt32(number)

    @dbus.service.method(NAME, in_signature="u")
    def CloseNotification(self, number):
        self.shown.pop(int(number), None)

    @dbus.service.signal(NAME, signature="us")
    def ActionInvoked(self, number, action):
        pass


class Tray(dbus.service.Object):
    """The part of the desktop that tray icons register with."""

    NAME = "org.kde.StatusNotifierWatcher"

    def __init__(self, bus):
        super().__init__(bus, "/StatusNotifierWatcher", dbus.service.BusName(self.NAME, bus))
        self.items = []

    @dbus.service.method(NAME, in_signature="s")
    def RegisterStatusNotifierItem(self, service):
        self.items.append(str(service))

    @dbus.service.method(dbus.PROPERTIES_IFACE, in_signature="ss", out_signature="v")
    def Get(self, interface, name):
        return {"IsStatusNotifierHostRegistered": True, "ProtocolVersion": dbus.Int32(0),
                "RegisteredStatusNotifierItems": dbus.Array(self.items, signature="s")}[name]


class ProgramTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory(prefix="vtoken-")
        self.addCleanup(directory.cleanup)
        self.directory = pathlib.Path(directory.name)
        self.prefix = self.directory / "prefix"
        install_setup(self.prefix)
        self.env = {"PATH": os.environ["PATH"], "LC_ALL": "en_US.UTF-8", "QT_QPA_PLATFORM": "offscreen",
                    "QT_FORCE_STDERR_LOGGING": "1", "PYTHONDONTWRITEBYTECODE": "1", "VTOKEN_PREFIX": str(self.prefix),
                    "DBUS_SESSION_BUS_ADDRESS": "unix:path=/nonexistent"}
        for name in ("HOME", "XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME", "XDG_CACHE_HOME", "XDG_RUNTIME_DIR"):
            (self.directory / name).mkdir(mode=0o700)
            self.env[name] = str(self.directory / name)
        self.env |= {name: os.environ[name] for name in ("ASAN_OPTIONS", "LSAN_OPTIONS") if name in os.environ}
        events = self.directory / "XDG_DATA_HOME/knotifications6"
        events.mkdir()
        (events / "vtoken.notifyrc").write_text("[Global]\nIconName=vtoken\nName=vTOKEN\n" + "".join(
            f"[Event/{event}]\nName={event}\nAction=Popup\n" for event in ("ready", "signInNeeded", "problem")))

    def run_once(self, *arguments):
        return subprocess.run([PROGRAM, *arguments], env=self.env, capture_output=True, text=True, timeout=20)


class CommandLineTest(ProgramTest):
    def test_help_lists_the_commands(self):
        result = self.run_once("--help")
        self.assertEqual(result.returncode, 0)
        for option in ("--background", "--sign-in", "--sign-pdf", "--connect-browsers", "[FILE]"):
            self.assertIn(option, result.stdout)

    def test_version(self):
        result = self.run_once("--version")
        self.assertEqual(result.returncode, 0)
        self.assertRegex(result.stdout, r"^vtoken \d+\.\d+\.\d+\n$")

    def test_nonsense_is_refused(self):
        self.assertEqual(self.run_once("--frobnicate").returncode, 1)
        self.assertEqual(self.run_once("contract.pdf").returncode, 1)
        self.assertEqual(self.run_once("--sign-pdf", "a.pdf", "b.pdf").returncode, 1)


class DesktopTest(ProgramTest):
    """With a desktop, in as far as the program needs one."""

    def setUp(self):
        super().setUp()
        config = self.directory / "bus.conf"
        config.write_text(BUS_CONFIG.format(self.directory))
        daemon = subprocess.Popen(["dbus-daemon", f"--config-file={config}", "--nofork", "--print-address"],
                                  stdout=subprocess.PIPE, text=True)
        self.addCleanup(end, daemon)
        self.env["DBUS_SESSION_BUS_ADDRESS"] = daemon.stdout.readline().strip()
        self.bus = dbus.bus.BusConnection(self.env["DBUS_SESSION_BUS_ADDRESS"])
        self.bus.set_exit_on_disconnect(False)
        self.addCleanup(self.bus.close)
        self.notifications = Notifications(self.bus)
        self.tray = Tray(self.bus)

    def start(self, *arguments, **extra_env):
        self.program = RunningProgram([PROGRAM, *arguments], self.env | extra_env, self.bus)
        self.addCleanup(self.program.quit)
        return self.program


class InstanceTest(DesktopTest):
    def test_a_start_shows_the_sign_in_window(self):
        program = self.start()
        self.assertEqual(program.windows(), ["loginWindow"])
        self.assertEqual(program.calls(), [])

    def test_later_starts_hand_over_to_the_first(self):
        program = self.start("--background")
        self.assertEqual(program.windows(), [])

        self.assertEqual(self.run_once("--background").returncode, 0)
        self.assertEqual(program.windows(), [])
        self.assertEqual(self.run_once("--sign-in").returncode, 0)
        wait_for(lambda: program.windows() == ["loginWindow"], "the sign-in window")
        self.assertEqual(program.calls(), ["signIn"])
        self.assertEqual(self.run_once("--connect-browsers").returncode, 0)
        wait_for(lambda: "browsersDialog" in program.windows(), "the browsers")

    def test_a_pdf_is_found_from_where_it_was_named(self):
        sign = self.prefix / "bin/vtoken-sign"
        sign.write_text('#!/bin/sh\nprintf %s "$1" > "$0.file"\n')
        sign.chmod(0o755)
        self.start("--background")
        elsewhere = self.directory / "Documente"
        elsewhere.mkdir()
        subprocess.run([PROGRAM, "--sign-pdf", "contract nr. 5.pdf"], env=self.env, cwd=elsewhere, check=True, timeout=20)
        result = self.prefix / "bin/vtoken-sign.file"
        wait_for(lambda: result.exists() and result.read_text() == f"{elsewhere}/contract nr. 5.pdf", "the PDF")

    def test_other_programs_have_no_hand_in_the_popup(self):
        """KDBusService exports the whole QApplication: its style sheet can change the text of a label, and
        closing the popup means no."""
        program = self.start("--background")
        program.tell("askForCode", dbus.UInt64(1))
        wait_for(lambda: program.windows() == ["codeWindow"], "the popup")
        program.calls()
        application = ("local.vtoken.vtoken", "/MainApplication")
        for name, method, *arguments in (("QApplication", "setStyleSheet", "QLabel { qproperty-text: 'Hello' }"),
                                         ("QApplication", "closeAllWindows"), ("QCoreApplication", "quit")):
            with self.subTest(method):
                with self.assertRaises(dbus.DBusException) as refusal:
                    call(self.bus, *application, f"org.qtproject.Qt.{name}", method, *arguments)
                self.assertEqual(refusal.exception.get_dbus_name(), "org.freedesktop.DBus.Error.UnknownObject")
        self.assertEqual(program.windows(), ["codeWindow"])
        self.assertEqual(program.calls(), [])

    def test_a_failure_to_start_is_explained(self):
        program = self.start("--background", FAKE_START_ERROR="no socket")
        message, = wait_for(program.windows, "the error message")
        program.tell("closeWindow", message)
        _, log = program.process.communicate(timeout=10)
        self.assertEqual(program.process.returncode, 1)
        self.assertIn("vTOKEN cannot start: no socket", log)
        self.assertNotIn("LeakSanitizer", log)  # which would have the same exit status


class AppImageTest(DesktopTest):
    """The program in an AppImage, which is mounted only as long as the program runs."""

    def setUp(self):
        super().setUp()
        self.mounted = self.directory.resolve() / ".mount_vTOKEN"
        self.mounted.mkdir()
        self.prefix = self.prefix.rename(self.mounted / "usr")
        self.env["VTOKEN_PREFIX"] = str(self.prefix)
        (self.prefix / "bin/vtoken").symlink_to(PROGRAM)
        self.browser = self.directory / "programs/xdg-open"
        self.browser.parent.mkdir()
        for program in (self.browser, self.prefix / "bin/vtoken-sign"):
            program.write_text('#!/bin/sh\nenv -0 >"$0.new" && mv "$0.new" "$0.env"\n')
            program.chmod(0o755)
        self.env["PATH"] = f"{self.browser.parent}:{self.env['PATH']}"

    def start_app_image(self, **extra_env):
        """With the variables that its runtime sets."""
        image = str(self.directory / "vTOKEN.AppImage")
        runtime = {"APPDIR": str(self.mounted), "APPIMAGE": image, "ARGV0": image, "OWD": str(self.directory)}
        self.program = RunningProgram([APP_RUN, "--background"], self.env | runtime | extra_env, self.bus)
        self.addCleanup(end, self.program.process)
        return self.program

    def environment_of(self, program):
        """What a program has been given that was started just now."""
        file = program.with_name(f"{program.name}.env")
        wait_for(file.exists, f"the start of {program.name}")
        variables = file.read_text().split("\0")
        file.unlink()
        return dict(variable.split("=", 1) for variable in variables if variable)

    def test_the_browser_lives_longer(self):
        linked = self.directory / "link" / self.mounted.name
        linked.parent.symlink_to(self.mounted.parent)
        usual = "/usr/local/share:/usr/share"
        for extra_env, data_dirs in (
                ({}, usual), ({"XDG_DATA_DIRS": "/opt/share"}, "/opt/share"),
                ({"APPDIR": str(linked), "PATH": f"{self.env['PATH']}:{linked}/usr/bin"}, usual)):
            with self.subTest(extra_env):
                program = self.start_app_image(**extra_env)
                program.tell("openUrl", "https://example.org/")
                environment = self.environment_of(self.browser)
                del environment["VTOKEN_PREFIX"]  # only tests have it
                self.assertEqual([name for name, value in environment.items() if self.mounted.name in value], [])
                self.assertEqual(environment.keys() & {"APPDIR", "APPIMAGE", "ARGV0", "OWD"}, set())
                self.assertEqual((environment["PATH"], environment["XDG_DATA_DIRS"]), (self.env["PATH"], data_dirs))
                end(program.process)

    def test_its_own_programs_need_all_of_it(self):
        self.start_app_image()
        self.assertEqual(self.run_once("--sign-pdf", "contract.pdf").returncode, 0)
        environment = self.environment_of(self.prefix / "bin/vtoken-sign")
        self.assertEqual(environment["APPDIR"], str(self.mounted))
        self.assertIn(f"{self.mounted}/usr/share", environment["XDG_DATA_DIRS"].split(":"))


class TrayTest(DesktopTest):
    def start_in_tray(self):
        program = self.start("--background")
        wait_for(lambda: self.tray.items, "the tray icon")
        return program

    def item(self, name):
        return call(self.bus, self.tray.items[0], "/StatusNotifierItem", dbus.PROPERTIES_IFACE, "Get",
                    "org.kde.StatusNotifierItem", name)

    def menu(self):
        """The visible entries: {text: number}."""
        _, (_, _, entries) = call(self.bus, self.tray.items[0], self.item("Menu"), MENU, "GetLayout",
                                  dbus.Int32(0), dbus.Int32(1), dbus.Array([], signature="s"))
        return {str(properties["label"]).replace("_", ""): int(number) for number, properties, _ in entries
                if "label" in properties and properties.get("visible", True)}

    def choose(self, text):
        call(self.bus, self.tray.items[0], self.item("Menu"), MENU, "Event", dbus.Int32(self.menu()[text]), "clicked",
             dbus.String("", variant_level=1), dbus.UInt32(0))

    def test_the_icon_shows_the_state(self):
        program = self.start_in_tray()
        self.assertTrue(self.item("ItemIsMenu"))  # a left click opens the menu, too
        self.assertEqual(self.item("IconName"), "vtoken-off-symbolic")
        self.assertEqual(self.item("Status"), "Active")
        self.assertEqual(self.item("ToolTip")[2:], ("vTOKEN for Linux", "Not signed in"))

        program.tell("setPhase", "SignedIn", "")
        self.assertEqual(self.item("IconName"), "vtoken-symbolic")
        self.assertEqual(self.item("ToolTip")[3], "Signed in as POPESCU ION")
        program.tell("askForCode", dbus.UInt64(1))
        self.assertEqual(self.item("Status"), "NeedsAttention")
        self.assertEqual(self.item("AttentionIconName"), "vtoken-attention-symbolic")
        program.tell("withdrawPrompt")
        self.assertEqual(self.item("Status"), "Active")

        program.tell("setPhase", "Idle", "Brave")
        self.assertEqual(self.item("Status"), "NeedsAttention")

    def test_the_menu_offers_what_is_possible(self):
        program = self.start_in_tray()
        always = ["Sign a PDF…", "Connect browsers…", "Start at login", "User manual", "About", "Exit"]
        self.assertEqual(list(self.menu()), ["Not signed in", "Sign in…", *always])
        program.tell("setPhase", "SignedIn", "")
        self.assertEqual(list(self.menu()), ["Signed in as POPESCU ION", "Sign out", *always])
        self.choose("Sign out")
        wait_for(lambda: program.calls() == ["signOut"], "the sign-out")

    def test_exit(self):
        program = self.start_in_tray()
        self.choose("Exit")
        self.assertEqual(program.process.wait(timeout=10), 0)


class NotificationTest(DesktopTest):
    def newest(self):
        """Title and text of the next notification, which must be the only new one."""
        wait_for(lambda: self.notifications.texts, "a notification")
        text, = self.notifications.texts
        self.notifications.texts.clear()
        return text

    def test_a_program_needs_a_sign_in(self):
        program = self.start("--background")
        program.tell("setPhase", "Idle", "<b>Brave</b>")
        program.tell("needSignIn", "<b>Brave</b>", False)
        self.assertEqual(program.windows(), ["loginWindow"])
        self.assertIn("Sign-in needed: &lt;b&gt;Brave&lt;/b&gt; needs your certificate", self.newest())

        # It goes away when the user reacts, and the next one says that it worked.
        self.assertTrue(self.notifications.shown)
        program.tell("setPhase", "Connecting", "<b>Brave</b>")
        wait_for(lambda: not self.notifications.shown, "the end of the notification")
        program.tell("setPhase", "SignedIn", "")
        self.assertEqual(self.newest(), "Token connected: The virtual token was connected automatically.")
        self.assertEqual(program.windows(), [])

    def test_an_unknown_program_needs_a_sign_in(self):
        program = self.start("--background")
        program.tell("needSignIn", "some-signer", False, True)
        self.assertIn("Sign-in needed: “some-signer” needs your certificate", self.newest())

    def test_the_program_gives_up_waiting(self):
        program = self.start("--background")
        program.tell("setPhase", "Idle", "Brave")
        program.tell("needSignIn", "Brave", False)
        wait_for(lambda: self.notifications.shown, "the notification")
        program.tell("setPhase", "Idle", "")
        wait_for(lambda: not self.notifications.shown, "the end of the notification")

    def test_firefox_has_to_try_again(self):
        program = self.start("--background")
        program.tell("needSignIn", "Firefox", True)
        self.assertIn("Firefox needs your certificate", self.newest())
        program.tell("needSignIn", "Firefox", True)  # it tries more than once by itself
        self.assertIn("Firefox needs your certificate", self.newest())
        wait_for(lambda: len(self.notifications.shown) == 1, "the end of the older notification")
        program.tell("setPhase", "SignedIn", "")
        self.assertIn("go back to Firefox and reload the page", self.newest())

    def test_a_click_opens_the_window_again(self):
        program = self.start("--background")
        program.tell("needSignIn", "Firefox", True)
        self.newest()
        program.tell("closeWindow", "loginWindow")
        self.assertEqual(program.windows(), [])
        number, = self.notifications.shown
        self.notifications.ActionInvoked(dbus.UInt32(number), "default")
        wait_for(lambda: program.windows() == ["loginWindow"], "the sign-in window")

    def test_a_failure_behind_closed_windows(self):
        program = self.start("--background")
        program.tell("setPhase", "Failed", "")
        self.assertIn("Problem with the sign-in: webSIGN cannot be reached", self.newest())

    def test_the_password_store_keeps_the_session(self):
        program = self.start("--background")
        program.tell("keepSession")
        self.assertIn("Problem with the sign-out: The password store", self.newest())


if __name__ == "__main__":
    dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
    unittest.main(warnings="ignore")  # PyGObject itself uses what Python 3.14 deprecates
