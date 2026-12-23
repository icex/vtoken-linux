# SPDX-License-Identifier: GPL-3.0-or-later
"""Windows, seen and operated the way a screen reader does it."""

from gi.repository import Gio, GLib

from .home import wait_for

ATSPI = "org.a11y.atspi."
REGISTRY = (ATSPI + "Registry", "/org/a11y/atspi/accessible/root")
CONNECTION = Gio.DBusConnectionFlags.AUTHENTICATION_CLIENT | Gio.DBusConnectionFlags.MESSAGE_BUS_CONNECTION

# Bits of the state set, from atspi-constants.h.
ENABLED, FOCUSED, SHOWING = 8, 12, 25


class Windows:
    """All windows on a desktop."""

    def __init__(self, desktop_env):
        session = Gio.DBusConnection.new_for_address_sync(
            desktop_env["DBUS_SESSION_BUS_ADDRESS"], CONNECTION, None, None)
        address, = session.call_sync("org.a11y.Bus", "/org/a11y/bus", "org.a11y.Bus", "GetAddress", None, None,
                                     Gio.DBusCallFlags.NONE, 10000, None).unpack()
        self._bus = Gio.DBusConnection.new_for_address_sync(address, CONNECTION, None, None)

    def _first(self, matches):
        """The first widget on screen that matches, or None."""
        def visit(widget):
            try:
                if matches(widget) and widget.has_state(SHOWING):
                    return widget
                children = widget.children()
            except GLib.Error:
                return None  # it was closed while we were looking
            return next(filter(None, map(visit, children)), None)
        return visit(Widget(self._bus, REGISTRY))

    def find(self, window, name=None):
        """The widget with this objectName, in the Qt window with that one, if it
        is on screen now. Without a name: the window itself."""
        def matches(widget):
            # Qt joins the names of all objects from the application to the widget.
            path = f".{widget.identifier()}."
            return f".{window}." in path and path.endswith(f".{name or window}.")
        return self._first(matches)

    def find_text(self, text):
        """The widget that says this, for windows without objectNames, such as
        Brave's. Brave may add a line, such as "Wants access to this site"."""
        return self._first(lambda widget: widget.text().partition("\n")[0] == text)

    def find_field(self, label):
        """The field for typing that has this label, in a window of KDE."""
        return self._first(lambda widget: widget.role() == "text" and widget.parent().text() == label)

    def wait_for(self, window, name=None, timeout=20):
        return wait_for(lambda: self.find(window, name), f"{name or 'the window'} in {window}", timeout)

    def wait_for_text(self, text, timeout=20):
        return wait_for(lambda: self.find_text(text), f'"{text}" on the screen', timeout)

    def wait_for_field(self, label, timeout=20):
        return wait_for(lambda: self.find_field(label), f'field "{label}"', timeout)

    def wait_until_gone(self, window, timeout=20):
        wait_for(lambda: not self.find(window), f"{window} closing", timeout)


class Widget:
    def __init__(self, bus, reference):
        self._bus = bus
        self._reference = reference

    def _call(self, interface, method, arguments=None):
        return self._bus.call_sync(*self._reference, interface, method, arguments, None,
                                   Gio.DBusCallFlags.NONE, 5000, None).unpack()

    def _property(self, name):
        return self._call("org.freedesktop.DBus.Properties", "Get",
                          GLib.Variant("(ss)", (ATSPI + "Accessible", name)))[0]

    def children(self):
        return [Widget(self._bus, reference) for reference in self._call(ATSPI + "Accessible", "GetChildren")[0]]

    def parent(self):
        return Widget(self._bus, self._property("Parent"))

    def role(self):
        return "" if self._reference == REGISTRY else self._call(ATSPI + "Accessible", "GetRoleName")[0]

    def identifier(self):
        return "" if self._reference == REGISTRY else self._property("AccessibleId")

    def has_state(self, state):
        low, high = self._call(ATSPI + "Accessible", "GetState")[0]
        return bool((low | high << 32) >> state & 1)

    def text(self):
        """What a label or a button says."""
        return "" if self._reference == REGISTRY else self._property("Name")

    def content(self):
        """What was typed into a field."""
        return self._call(ATSPI + "Text", "GetText", GLib.Variant("(ii)", (0, -1)))[0]

    def fill_in(self, text):
        self._call(ATSPI + "EditableText", "SetTextContents", GLib.Variant("(s)", (text,)))

    def press(self):
        self._call(ATSPI + "Action", "DoAction", GLib.Variant("(i)", (0,)))
