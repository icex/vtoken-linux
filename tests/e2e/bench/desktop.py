# SPDX-License-Identifier: GPL-3.0-or-later
"""An invisible desktop: windows to look at and a keyboard to type on."""

import itertools
import os
import socket
import struct
import subprocess

from .places import BUILD, SOURCE, STAGE

KEYS = {"Escape": 1, "Tab": 15, "Return": 28, **{str(digit): 1 + (digit or 10) for digit in range(10)}}


class Desktop:
    """KWin and a D-Bus session, started by tests/tools/private-session.sh. All
    programs that the home starts from now on run in it."""

    def __init__(self, home):
        self._home = home
        environment, end = home.directory / "desktop.env", home.directory / "end"
        os.mkfifo(end)
        (home.runtime / "kwin.log").symlink_to(home.logs / "kwin.log")
        self.program = home.start(
            "desktop", SOURCE / "tests/tools/private-session.sh", home.directory,
            "sh", "-c", 'env -0 > "$0.new" && mv "$0.new" "$0" && cat "$1"', environment, end,
            env={"VTOKEN_TEST_DATA_DIRS": f"{STAGE}/share", "VTOKEN_TEST_TIMEOUT": "3600",
                 # The other one, dbus-broker, needs systemd's journal.
                 "VTOKEN_TEST_ENV": "ATSPI_DBUS_IMPLEMENTATION=dbus-daemon"})
        variables = self.program.wait_for_file(environment).split("\0")
        home.env |= dict(variable.split("=", 1) for variable in variables if variable)
        self.keyboard = Keyboard(home.runtime / home.env["WAYLAND_DISPLAY"])

    def screenshot(self, name):
        subprocess.run([BUILD / "tests/tools/kwinshot", self._home.logs / f"{name}.png"],
                       env=self._home.env, check=True, capture_output=True)

    def minimize_active_window(self):
        script = self._home.directory / "minimize.js"
        script.write_text("workspace.activeWindow.minimized = true;")
        for method, *arguments in (("loadScript", script, "minimize"), ("start",), ("unloadScript", "minimize")):
            subprocess.run(["gdbus", "call", "--session", "--dest", "org.kde.KWin", "--object-path", "/Scripting",
                            "--method", f"org.kde.kwin.Scripting.{method}", *map(str, arguments)],
                           env=self._home.env, check=True, capture_output=True)


class Keyboard:
    """Presses keys through KWin's fake input protocol. The window with the
    focus gets them, as with a real keyboard.

    This is a complete Wayland client: it needs so little of the protocol that
    speaking it directly is simpler than building one with generated code.
    """

    DISPLAY = 1
    INTERFACE, VERSION = "org_kde_kwin_fake_input", 4

    def __init__(self, path):
        self._socket = socket.socket(socket.AF_UNIX)
        self._socket.settimeout(10)
        self._socket.connect(str(path))
        self._ids = itertools.count(2)
        self._globals = {}
        self._registry = next(self._ids)
        self._send(self.DISPLAY, 1, self._registry)  # wl_display.get_registry
        self._wait_until_handled()
        self._fake_input = next(self._ids)
        self._send(self._registry, 0, self._globals[self.INTERFACE], self.INTERFACE, self.VERSION,
                   self._fake_input)  # wl_registry.bind
        self._send(self._fake_input, 0, "vtoken tests", "typing")  # authenticate
        self._wait_until_handled()

    def type(self, *keys):
        """Digits as one string, other keys by their name: type("123456", "Return")."""
        for key in keys:
            for code in [KEYS[key]] if key in KEYS else [KEYS[digit] for digit in key]:
                for state in (1, 0):
                    self._send(self._fake_input, 10, code, state)  # keyboard_key
        self._wait_until_handled()

    def _send(self, target, opcode, *arguments):
        body = b""
        for argument in arguments:
            if isinstance(argument, str):
                data = argument.encode() + b"\0"
                body += struct.pack("=I", len(data)) + data + bytes(-len(data) % 4)
            else:
                body += struct.pack("=I", argument)
        self._socket.sendall(struct.pack("=IHH", target, opcode, 8 + len(body)) + body)

    def _read(self, size):
        data = b""
        while len(data) < size:
            if not (part := self._socket.recv(size - len(data))):
                raise ConnectionError("KWin has closed the connection")
            data += part
        return data

    def _wait_until_handled(self):
        """Has KWin answer when it has worked through everything sent so far."""
        callback = next(self._ids)
        self._send(self.DISPLAY, 0, callback)  # wl_display.sync
        while True:
            sender, opcode, size = struct.unpack("=IHH", self._read(8))
            body = self._read(size - 8)
            if sender == callback:
                return
            if (sender, opcode) == (self.DISPLAY, 0):
                raise RuntimeError(f"Wayland error: {body[12:].rstrip(bytes(1)).decode()}")
            if (sender, opcode) == (self._registry, 0):  # a global: name, interface, version
                name, length = struct.unpack_from("=II", body)
                self._globals[body[8:7 + length].decode()] = name
