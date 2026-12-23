#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The extension in the real Brave, without a window.

    test_extension.py VTOKEN_BROWSER_HOST [UNITTEST_ARGUMENT...]

Run it through contained.sh.
"""

import base64
import json
import os
import pathlib
import shutil
import sys
import tempfile
import time
import unittest
import urllib.parse

from brave import EXTENSION, ID, Brave, wait_for
from website import WebSite, pdf

HOST = None  # from the command line
MIB = 1024 * 1024


def on_another_site(path, **options):
    """The same as at SITE, but the extension may not read it in a page of SITE."""
    return SITE.address(path, **options).replace("127.0.0.1", "localhost")


def frame(address, width=600, height=600):
    return f'<iframe src="{address}" width={width} height={height}></iframe>'


def text(key, language="en"):
    messages = json.loads((EXTENSION / "_locales" / language / "messages.json").read_text())
    return messages[key]["message"]


def setUpModule():
    global DIRECTORY, SITE, BRAVE
    temporary = tempfile.TemporaryDirectory(prefix="vtoken-brave-", ignore_cleanup_errors=True)
    unittest.addModuleCleanup(temporary.cleanup)
    DIRECTORY = pathlib.Path(temporary.name)
    SITE = WebSite()
    unittest.addModuleCleanup(SITE.close)
    BRAVE = Brave(DIRECTORY, HOST, options=["--headless"])
    unittest.addModuleCleanup(BRAVE.close)


class ExtensionTest(unittest.TestCase):
    def setUp(self):
        self.addCleanup(BRAVE.close_tabs)

    def assertSigned(self, tab, content, name=None):
        """The button opens the signing page with this PDF."""
        BRAVE.press_button(tab)
        page = BRAVE.signing_page()
        self.assertTrue(page.document == content, page.arguments)
        if name:
            self.assertEqual(page.name, name)
        return page

    def assertExplained(self, tab, key):
        """The button leads to this explanation. Returns its page."""
        BRAVE.press_button(tab)
        explanation = BRAVE.explanation()
        self.assertEqual(self.shown(explanation), [text("problem_title"), text(key)])
        return explanation

    def shown(self, explanation):
        return BRAVE.run(explanation, "[...document.querySelectorAll('h1, p')].map((element) => element.innerText)")

    def assertEmptyPage(self, page):
        self.assertEqual((page.arguments, page.document), (["--print-url"], b""))


class SignOpenPdf(ExtensionTest):
    def test_behind_a_login(self):
        BRAVE.open(SITE.address("/login"))
        self.addCleanup(BRAVE.call, "Storage.clearCookies")
        # Not in the cache, so the browser has to ask with its cookies again.
        address = SITE.address("/act.pdf", login=1, cache="no-store")
        page = self.assertSigned(BRAVE.open(address), SITE.pdf(address), "act.pdf")
        self.assertIn("--refetched", page.arguments)
        self.assertEqual(SITE.requests[address.removeprefix(SITE.root)], 2)

    def test_opened_again_since(self):
        """The cache has only what came last."""
        address = SITE.address("/current.pdf", slow=3)
        tab = BRAVE.open(address)
        self.assertNotIn("--refetched", self.assertSigned(tab, SITE.pdf(address)).arguments)
        last = BRAVE.open(address)
        self.assertNotIn("--refetched", self.assertSigned(last, SITE.pdf(address)).arguments)
        self.assertIn("--refetched", self.assertSigned(tab, SITE.pdf(address)).arguments)

    def test_without_a_date(self):
        """It cannot be known whether the cache has what is on the screen."""
        address = SITE.address("/undated.pdf", undated=1)
        self.assertIn("--refetched", self.assertSigned(BRAVE.open(address), SITE.pdf(address)).arguments)

    def test_link_that_works_once(self):
        address = SITE.address("/once.pdf", once=1)
        self.assertSigned(BRAVE.open(address), SITE.pdf(address))

    def test_names(self):
        for path, disposition, name in (
            ("/show?id=1", None, "show.pdf"),
            ("/", None, "document.pdf"),
            ("/a/Declara%C8%9Bie%201.PDF", None, "Declarație 1.PDF"),
            ("/show?id=2", "inline; filename=act.pdf; size=5", "act.pdf"),
            ("/show?id=3", 'inline; filename="acte; anexe.pdf"', "acte; anexe.pdf"),
            ("/show?id=4", 'inline; filename="Declarație.pdf"', "Declarație.pdf"),
            ("/show?id=5", "inline; filename=\"x.pdf\"; filename*=UTF-8''Declara%C8%9Bie%202.pdf", "Declarație 2.pdf"),
        ):
            with self.subTest(path, disposition=disposition):
                address = SITE.root + path
                if disposition:
                    address += "&" + urllib.parse.urlencode({"disposition": disposition})
                self.assertSigned(BRAVE.open(address), SITE.pdf(address), name)

    def test_within_a_page(self):
        self.assertSigned(BRAVE.open(SITE.page(frame("/framed.pdf"))), SITE.pdf("/framed.pdf"), "framed.pdf")
        moved = BRAVE.open(SITE.page(frame("/old.pdf?to=/new.pdf")))
        self.assertSigned(moved, SITE.pdf("/new.pdf"), "new.pdf")
        blob = BRAVE.open(SITE.page("""<iframe width=600 height=600></iframe><script>
            fetch('/blob.pdf').then((response) => response.blob()).then((blob) => {
                document.querySelector('iframe').onload = () => { document.title = 'ready'; };
                document.querySelector('iframe').src = URL.createObjectURL(blob);
            })</script>"""), until="document.title === 'ready'")
        self.assertSigned(blob, SITE.pdf("/blob.pdf"), "document.pdf")
        address = "data:application/pdf;base64," + base64.b64encode(pdf("data")).decode()
        data = BRAVE.open(SITE.page(f'<embed type="application/pdf" src="{address}" width=600 height=600>'))
        self.assertSigned(data, pdf("data"), "document.pdf")

    def test_large(self):
        address = SITE.address("/large.pdf", size=60 * MIB)
        self.assertSigned(BRAVE.open(address), SITE.pdf(address))

    def test_still_loading(self):
        address = SITE.address("/stall.pdf", once=1, stall=2, size=MIB)
        tab = BRAVE.open(address, until="document.contentType === 'application/pdf'")
        self.assertSigned(tab, SITE.pdf(address))

    def test_slow_site(self):
        """The browser stops an idle extension after 30 seconds."""
        address = SITE.address("/slow.pdf", cache="no-store", slow=40)
        BRAVE.press_button(BRAVE.open(address))
        self.assertEqual(BRAVE.signing_page(timeout=60).document, SITE.pdf(address))

    def test_local_file(self):
        path = DIRECTORY / "fișier 1%.pdf"
        path.write_bytes(pdf("local"))
        page = self.assertSigned(BRAVE.open(path.as_uri()), pdf("local"))
        self.assertEqual(page.arguments, ["--print-url", str(path)])
        self.assertTrue(path.exists())

    def test_private_window(self):
        """It has cookies of its own."""
        ours = BRAVE.open(f"chrome-extension://{ID}/explain.html?problem=link").page

        def in_private_window(address):
            BRAVE.run(ours, f"void chrome.windows.create({{ incognito: true, url: '{address}' }})")

        BRAVE.open(SITE.address("/login"), how=in_private_window)
        address = SITE.address("/private.pdf", login=1, cache="no-store")
        self.assertSigned(BRAVE.open(address, how=in_private_window), SITE.pdf(address))

    def test_opens_next_to_the_pdf(self):
        address = SITE.address("/first.pdf")
        tab = BRAVE.open(address)
        BRAVE.open(SITE.page("Another tab"))
        page = self.assertSigned(tab, SITE.pdf(address))
        places = {target["url"]: target["embedderData"] for target in BRAVE.targets("tab")}
        self.assertTrue(places[page.address]["tabActive"])
        self.assertEqual(places[page.address]["tabStripIndex"], places[address]["tabStripIndex"] + 1)

    def test_second_click(self):
        """A click while the first is still being served opens nothing twice."""
        address = SITE.address("/twice.pdf", cache="no-store", slow=1)
        tab = BRAVE.open(address)
        BRAVE.press_button(tab)
        self.assertSigned(tab, SITE.pdf(address))
        wait_for(lambda: not BRAVE.hosts(), "the host to end")
        self.assertEqual(BRAVE.answers(), 0)


class NoPdf(ExtensionTest):
    def test_other_pages(self):
        for address in (SITE.page("<h1>No PDF</h1>"), "chrome://version/"):
            with self.subTest(address):
                BRAVE.press_button(BRAVE.open(address))
                self.assertEmptyPage(BRAVE.signing_page())

    def test_large_frame_of_another_site(self):
        """It can be a video, a map or a chat, and nothing tells whether it is a PDF."""
        video = frame(on_another_site("/page", body="Video", poster="act.pdf"), 1000, 700)
        BRAVE.press_button(BRAVE.open(SITE.page(video)))
        self.assertEmptyPage(BRAVE.signing_page())
        self.assertSigned(BRAVE.open(SITE.page(frame("/act.pdf", 300, 200) + video)), SITE.pdf("/act.pdf"))

    def test_page_that_does_not_finish_loading(self):
        # The browser lets nobody into a page that it has not painted yet, for
        # which it waits for some 200 letters.
        tab = BRAVE.open(SITE.address("/page", body="Some text. " * 40, stall=60),
                         until="performance.getEntriesByName('first-contentful-paint').length > 0")
        BRAVE.press_button(tab)
        self.assertEmptyPage(BRAVE.signing_page(timeout=5))


class Explanations(ExtensionTest):
    def assertLeadsToEmptyPage(self, explanation):
        BRAVE.run(explanation, "document.querySelector('button').click()")
        self.assertEmptyPage(BRAVE.signing_page())
        self.assertNotIn(explanation, [target["targetId"] for target in BRAVE.targets("page")])

    def assertNoButton(self, explanation):
        self.assertFalse(BRAVE.run(explanation, "document.querySelector('button').checkVisibility()"))

    def test_link_does_not_work_again(self):
        tab = BRAVE.open(SITE.address("/once.pdf", once=1, cache="no-store"))
        self.assertLeadsToEmptyPage(self.assertExplained(tab, "problem_not_again"))
        # The button does its own work again.
        self.assertExplained(tab, "problem_not_again")

    def test_logged_out(self):
        BRAVE.open(SITE.address("/login"))
        tab = BRAVE.open(SITE.address("/expired.pdf", login=1, cache="no-store"))
        BRAVE.call("Storage.clearCookies")
        self.assertExplained(tab, "problem_not_again")

    def test_result_of_a_form(self):
        tab = BRAVE.open(SITE.page("<form method=post><input name=a></form><script>"
                                   "document.querySelector('form').submit()</script>"),
                         until="document.contentType === 'application/pdf'")
        self.assertExplained(tab, "problem_not_again")

    def test_blob(self):
        tab = BRAVE.open(SITE.page("<script>fetch('/blob.pdf').then((response) => response.blob())"
                                   ".then((blob) => { location.href = URL.createObjectURL(blob); })</script>"),
                         until="location.protocol === 'blob:'")
        self.assertLeadsToEmptyPage(self.assertExplained(tab, "problem_no_access"))

    def test_pdf_of_another_site(self):
        for label, body in {
            "frame": frame(on_another_site("/act.pdf", id=1)),
            "object": f'<object data="{on_another_site("/act.pdf")}" width=600 height=600></object>',
            "only the type tells": f'<embed type="application/pdf" src="{on_another_site("/show")}" width=600 height=600>',
            "moved to another site": frame(SITE.address("/act.pdf", to=on_another_site("/show"))),
            "frame in a frame": frame(SITE.page(frame(on_another_site("/act.pdf"))).replace('"', "&quot;")),
            "two": frame(on_another_site("/one.pdf")) + frame(on_another_site("/two.pdf")),
        }.items():
            with self.subTest(label):
                self.assertLeadsToEmptyPage(self.assertExplained(BRAVE.open(SITE.page(body)), "problem_no_access"))

    def test_several_pdfs(self):
        for other in ("/two.pdf", on_another_site("/two.pdf")):
            with self.subTest(other):
                tab = BRAVE.open(SITE.page(frame("/one.pdf") + frame(other)))
                self.assertNoButton(self.assertExplained(tab, "problem_several"))
                # What the user does not see does not count.
                hidden = f"<div style='display: none'>{frame(other)}{frame(SITE.page(frame(other)))}</div>"
                self.assertSigned(BRAVE.open(SITE.page(frame("/one.pdf") + hidden)), SITE.pdf("/one.pdf"))

    def test_too_large(self):
        tab = BRAVE.open(SITE.address("/huge.pdf", size=200 * MIB))
        self.assertNoButton(self.assertExplained(tab, "problem_too_large"))

    def test_local_file_gone(self):
        path = DIRECTORY / "gone.pdf"
        path.write_bytes(pdf("gone"))
        tab = BRAVE.open(path.as_uri())
        path.unlink()
        self.assertExplained(tab, "problem_unreadable")

    def test_local_file_with_old_name(self):
        path = os.fsencode(DIRECTORY) + "/Declarație.pdf".encode("iso8859-16")
        pathlib.Path(os.fsdecode(path)).write_bytes(pdf("old"))
        tab = BRAVE.open("file://" + urllib.parse.quote_from_bytes(path))
        self.assertExplained(tab, "problem_unreadable")

    def test_not_connected(self):
        BRAVE.disconnect_host()
        self.addCleanup(BRAVE.connect_host)
        self.assertNoButton(self.assertExplained(BRAVE.open(SITE.address("/a.pdf")), "problem_no_host"))

    def test_signing_page_does_not_start(self):
        BRAVE.use_sign("/usr/bin/false")
        self.addCleanup(BRAVE.use_sign)
        self.assertExplained(BRAVE.open(SITE.address("/a.pdf")), "problem_cannot_start")

    def test_user_has_gone_to_another_tab(self):
        """The window at the button is for the tab in front only."""
        tab = BRAVE.open(SITE.address("/later.pdf", once=1, cache="no-store", slow=1))
        BRAVE.press_button(tab)
        BRAVE.open(SITE.page("Another tab"))
        explanation = BRAVE.explanation()
        self.assertEqual(self.shown(explanation)[1], text("problem_not_again"))
        self.assertLeadsToEmptyPage(explanation)

    def test_button_works_again(self):
        """Also when the explanation was not shown at the button."""
        address = SITE.address("/again.pdf", login=1, cache="no-store", slow=1)
        BRAVE.open(SITE.address("/login"))
        self.addCleanup(BRAVE.call, "Storage.clearCookies")
        tab = BRAVE.open(address)
        BRAVE.call("Storage.clearCookies")
        BRAVE.press_button(tab)
        BRAVE.open(SITE.page("Another tab"))
        BRAVE.explanation()
        BRAVE.open(SITE.address("/login"))
        self.assertSigned(tab, SITE.pdf(address))


class LeavingThePage(ExtensionTest):
    def test_nothing_more_happens(self):
        for leave in ("close", "go elsewhere"):
            with self.subTest(leave):
                tab = BRAVE.open(SITE.address("/slow.pdf", leave=leave, cache="no-store", slow=3))
                BRAVE.press_button(tab)
                wait_for(BRAVE.hosts, "the host to start")
                time.sleep(0.5)  # now it waits for the site
                if leave == "close":
                    BRAVE.call("Target.closeTarget", targetId=tab.page)
                else:
                    BRAVE.run(tab.page, f"void (location.href = {json.dumps(SITE.page('Elsewhere'))})")
                wait_for(lambda: not BRAVE.hosts(), "the host to end")
                time.sleep(0.5)
                self.assertEqual(BRAVE.answers(), 0)


class OtherBrowsers(unittest.TestCase):
    """What needs a browser of its own."""

    def start(self, extension=EXTENSION, **environment):
        return Brave(self.directory, HOST, extension, options=["--headless"], environment=environment)

    def setUp(self):
        self.directory = pathlib.Path(tempfile.mkdtemp(dir=DIRECTORY))

    def test_languages(self):
        for language in ("ro", "fr", "sq"):
            with self.subTest(language), self.start(LANGUAGE=language) as brave:
                brave.disconnect_host()
                brave.press_button(brave.open(SITE.address("/a.pdf")))
                self.assertEqual(brave.run(brave.explanation(), "document.querySelector('p').textContent"),
                                 text("problem_no_host", language))

    def test_update(self):
        """The browser goes on with its copy of the old worker when the files
        have changed, so that has to notice."""
        extension = self.directory / "extension"
        shutil.copytree(EXTENSION, extension)
        with self.start(extension) as brave:
            brave.run(brave.open("chrome://extensions/").page,
                      "chrome.developerPrivate.updateProfileConfiguration({ inDeveloperMode: true })")

        # What DevTools has loaded is forgotten when the browser ends. Without
        # this flag it is as if the user had chosen "Load unpacked".
        for_one_run = 1 << 15
        file = self.directory / "profile/Default/Preferences"
        preferences = json.loads(file.read_text())
        preferences["extensions"]["settings"][ID]["creation_flags"] &= ~for_one_run
        file.write_text(json.dumps(preferences))
        version = json.loads((extension / "manifest.json").read_text())["version"]
        for name in ("manifest.json", "worker.js"):
            (extension / name).write_text((extension / name).read_text().replace(version, version + ".1"))
        # Not the worker itself, because the other files have to be new as well.
        with open(extension / "pdf.js", "a") as module:
            module.write("self.isNew = true;")

        with self.start(extension=None) as brave:
            wait_for(lambda: brave.worker() and brave.run(brave.worker(), "self.isNew"), "the new worker")
            brave.press_button(brave.open(SITE.address("/a.pdf")))
            self.assertEqual(brave.signing_page().document, SITE.pdf("/a.pdf"))


if __name__ == "__main__":
    HOST = os.path.abspath(sys.argv.pop(1))
    unittest.main(verbosity=2)
