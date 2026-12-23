#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The extension's button and menu entries, in a Brave with a window. They are
found and pressed through the accessibility bus.

    test_buttons.py VTOKEN_BROWSER_HOST [UNITTEST_ARGUMENT...]

Run it in the desktop of tests/tools/private-session.sh, through contained.sh.
"""

import os
import pathlib
import sys
import tempfile
import unittest

import gi

gi.require_version("Atspi", "2.0")
from gi.repository import Atspi, GLib  # noqa: E402

from brave import Brave, wait_for  # noqa: E402
from website import WebSite  # noqa: E402

HOST = None  # from the command line
SIGN_PDF = "Sign this PDF with vTOKEN"
SIGN_LINK = "Sign the linked PDF with vTOKEN"


def on_screen(role):
    """The widgets with this role that can be seen, by their names."""
    found = {}

    def search(widget):
        if widget.get_role_name() == role and widget.get_state_set().contains(Atspi.StateType.SHOWING):
            found[widget.get_name()] = widget
        for index in range(widget.get_child_count()):
            if child := widget.get_child_at_index(index):
                search(child)

    try:
        search(Atspi.get_desktop(0))
    except GLib.Error:
        return {}  # something has disappeared meanwhile
    return found


def press(role, name):
    """The browser may add something to the name, such as a shortcut."""
    widget = wait_for(lambda: next((widget for full_name, widget in on_screen(role).items()
                                    if full_name.startswith(name)), None), f"{role} “{name}”")
    widget.get_action_iface().do_action(0)


def setUpModule():
    global SITE, BRAVE
    temporary = tempfile.TemporaryDirectory(prefix="vtoken-brave-", ignore_cleanup_errors=True)
    unittest.addModuleCleanup(temporary.cleanup)
    SITE = WebSite()
    unittest.addModuleCleanup(SITE.close)
    session = {name: os.environ[name] for name in ("WAYLAND_DISPLAY", "XDG_RUNTIME_DIR", "DBUS_SESSION_BUS_ADDRESS")}
    BRAVE = Brave(pathlib.Path(temporary.name), HOST,
                  options=["--ozone-platform=wayland", "--force-renderer-accessibility", "--window-size=1200,800"],
                  environment={**session, "GNOME_ACCESSIBILITY": "1", "ACCESSIBILITY_ENABLED": "1"})
    unittest.addModuleCleanup(BRAVE.close)


class ButtonTest(unittest.TestCase):
    def setUp(self):
        self.addCleanup(BRAVE.close_tabs)

    def open_pdf(self, address, **options):
        tab = BRAVE.open(address, **options)
        wait_for(lambda: "Download" in on_screen("button"), "the PDF viewer")
        return tab

    def assertSigns(self, content):
        self.assertTrue(BRAVE.signing_page().document == content)

    def assertExplained(self, beginning):
        explanation = BRAVE.run(BRAVE.explanation(), "document.querySelector('p').textContent")
        self.assertEqual(explanation[:len(beginning)], beginning)


class ToolbarButton(ButtonTest):
    def test_pdf(self):
        self.open_pdf(SITE.address("/act.pdf"))
        press("button", SIGN_PDF)
        self.assertSigns(SITE.pdf("/act.pdf"))

    def test_explanation(self):
        self.open_pdf(SITE.address("/once.pdf", once=1, cache="no-store"))
        press("button", SIGN_PDF)
        self.assertExplained("The site did not send the PDF again.")
        press("button", "Open the signing page")
        self.assertSigns(b"")
        self.assertNotIn("Open the signing page", on_screen("button"))


class Menu(ButtonTest):
    def assertOffers(self, tab, *expected):
        """Opens the menu of what is in the middle of the tab."""
        BRAVE.right_click(tab, 500, 300)
        entries = wait_for(lambda: on_screen("menu item"), "the menu")
        self.assertEqual({name for name in entries if "vTOKEN" in name}, set(expected))

    def open_link(self, address):
        return BRAVE.open(SITE.page(f'<a href="{address}" style="font-size: 500px">Link</a>'))

    def test_pdf(self):
        self.assertOffers(self.open_pdf(SITE.address("/act.pdf")), SIGN_PDF)
        press("menu item", SIGN_PDF)
        self.assertSigns(SITE.pdf("/act.pdf"))

    def test_one_of_several_pdfs(self):
        frame = '<iframe src="{}" width=350 height=600></iframe>'
        tab = self.open_pdf(SITE.page(frame.format("/one.pdf") + frame.format("/two.pdf")))
        self.assertOffers(tab, SIGN_PDF)
        press("menu item", SIGN_PDF)
        self.assertSigns(SITE.pdf("/two.pdf"))

    def test_pdf_of_another_site(self):
        """It must not be mistaken for the one that can be read."""
        frame = '<iframe src="{}" width=350 height=600></iframe>'
        foreign = SITE.address("/foreign.pdf").replace("127.0.0.1", "localhost")
        self.assertOffers(self.open_pdf(SITE.page(frame.format("/own.pdf") + frame.format(foreign))), SIGN_PDF)
        press("menu item", SIGN_PDF)
        self.assertExplained("The browser does not let extensions read this tab.")

    def test_link_to_download(self):
        BRAVE.open(SITE.address("/login"))
        path = "/linked.pdf?login=1&disposition=attachment"
        self.assertOffers(self.open_link(path.replace("&", "&amp;")), SIGN_LINK)
        press("menu item", SIGN_LINK)
        self.assertSigns(SITE.pdf(path))

    def test_link_to_another_site(self):
        self.assertOffers(self.open_link(SITE.address("/act.pdf").replace("127.0.0.1", "localhost")), SIGN_LINK)
        press("menu item", SIGN_LINK)
        self.assertExplained("The PDF behind this link cannot be read from here.")

    def test_link_in_frame_of_another_site(self):
        address = BRAVE.run(self.open_link("/act.pdf").page, "location.href").replace("127.0.0.1", "localhost")
        tab = BRAVE.open(SITE.page(f'<iframe src="{address}" width=1000 height=600></iframe>'))
        # In a frame there are both entries, which the browser puts into a menu of their own.
        self.assertOffers(tab, "vTOKEN PDF signing")
        press("menu item", "vTOKEN PDF signing")
        press("menu item", SIGN_LINK)
        self.assertExplained("The PDF behind this link cannot be read from here.")

    def test_not_in_the_way(self):
        self.assertOffers(self.open_link("/something"))
        press("menu item", "Copy link address")
        self.assertOffers(BRAVE.open(SITE.page("Some text")))


class WindowWithoutToolbar(ButtonTest):
    def open_window(self, address):
        opener = BRAVE.open(SITE.page("Opener")).page
        return self.open_pdf(address, how=lambda address: BRAVE.run(
            opener, f"void open('{address}', '', 'popup, width=900, height=700')"))

    def test_pdf(self):
        BRAVE.right_click(self.open_window(SITE.address("/act.pdf")), 500, 300)
        press("menu item", SIGN_PDF)
        self.assertSigns(SITE.pdf("/act.pdf"))

    def test_explanation(self):
        BRAVE.right_click(self.open_window(SITE.address("/window.pdf", once=1, cache="no-store")), 500, 300)
        press("menu item", SIGN_PDF)
        self.assertExplained("The site did not send the PDF again.")


if __name__ == "__main__":
    HOST = os.path.abspath(sys.argv.pop(1))
    # private-session.sh keeps what goes to stderr.
    unittest.main(testRunner=unittest.TextTestRunner(stream=sys.stdout, verbosity=2))
