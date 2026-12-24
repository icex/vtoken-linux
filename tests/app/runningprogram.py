# SPDX-License-Identifier: GPL-3.0-or-later
"""For tests that run the whole program: vtoken-fake, which is vtoken with
fakecore.cpp in the place of src/core and does what it is told over D-Bus."""
import pathlib
import subprocess
import time

import dbus
from gi.repository import GLib

STATUS = """{"moduleExists": true, "autostart": false, "targets": [
{"id": "chromium", "name": "Brave", "connected": true, "outdated": false}]}"""


def wait_for(condition, what, seconds=10):
    """Answers calls on D-Bus until the condition is true, and returns its value."""
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        GLib.MainContext.default().iteration(False)
        if result := condition():
            return result
        time.sleep(0.01)
    raise AssertionError(f"waited in vain for {what}")


def call(bus, name, path, interface, method, *arguments):
    """Calls a method on D-Bus. Does not block, because the other side may call
    us before it answers."""
    answer = []
    bus.get_object(name, path, introspect=False).get_dbus_method(method, interface)(
        *arguments, reply_handler=lambda *values: answer.append(values), error_handler=answer.append)
    wait_for(lambda: answer, f"the answer to {method}")
    if isinstance(answer[0], dbus.DBusException):
        raise answer[0]
    return answer[0][0] if len(answer[0]) == 1 else answer[0]


def end(process):
    process.kill()
    process.wait()
    for stream in filter(None, (process.stdout, process.stderr)):
        stream.close()


def install_setup(prefix):
    """Puts a stand-in for vtoken-setup, with one connected browser, into a new
    installation prefix."""
    program = prefix / "bin/vtoken-setup"
    program.parent.mkdir(parents=True)
    program.write_bytes((pathlib.Path(__file__).resolve().parent / "fake-setup.py").read_bytes())
    program.chmod(0o755)
    (prefix / "status.json").write_text(STATUS)


class RunningProgram:
    """The first instance of vtoken-fake on a bus."""

    def __init__(self, command, env, bus):
        self._bus = bus
        self.process = subprocess.Popen(command, env=env, stderr=subprocess.PIPE, text=True)
        wait_for(lambda: bus.name_has_owner("local.vtoken.vtoken"), "the program's name on D-Bus")
        wait_for(self._answers, "the program")

    def quit(self):
        """Lets the program clean up, so that the sanitizers can look for leaks."""
        try:
            if self.process.poll() is None:
                self.tell("quit")
                _, errors = self.process.communicate(timeout=30)
                assert self.process.returncode == 0, f"exit status {self.process.returncode}:\n{errors}"
        finally:
            end(self.process)

    def _answers(self):
        try:
            self.windows()
            return True
        except dbus.DBusException:
            return False

    def tell(self, method, *arguments):
        """Calls a slot of RemoteControl in fakecore.cpp."""
        return call(self._bus, "local.vtoken.vtoken", "/test", "local.vtoken.test", method, *arguments)

    def click_tray_icon(self):
        """Tells the program about a click, as Plasma 5 does, instead of opening the menu."""
        daemon = ("org.freedesktop.DBus", "/", "org.freedesktop.DBus")
        clicks = 0
        for name in self._bus.list_names():
            if name.startswith(":") and call(self._bus, *daemon, "GetConnectionUnixProcessID", name) == self.process.pid:
                try:
                    call(self._bus, name, "/StatusNotifierItem", "org.kde.StatusNotifierItem", "Activate", 100, 100)
                    clicks += 1
                except dbus.DBusException:
                    pass  # The icon has a connection of its own, and this is another one.
        assert clicks == 1, clicks

    def windows(self):
        """The objectNames of the windows on the screen."""
        return [str(name) for name in self.tell("windows")]

    def calls(self):
        """What the interface has asked of the agent since the last time."""
        return [str(call) for call in self.tell("takeCalls")]
