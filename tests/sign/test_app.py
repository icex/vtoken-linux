# SPDX-License-Identifier: GPL-3.0-or-later
"""How the signing page and the app get along, above all when something goes
wrong. A signature costs the user a code, so each may ask for only one."""

import os
import resource
import shutil
import signal
import threading
import time
import unittest

import pdfs
from signserver import App, SignTest, pki, wait_for


class StateTest(SignTest):
    def test_token(self):
        server = self.open()
        state = server.state
        self.assertEqual((state["token"], [one["name"] for one in state["certificates"]]),
                         ("ready", ["Ștefan Țăranu-Test"]))
        self.app("certificates")
        self.assertEqual((server.state["token"], server.state["certificates"]), ("signed-out", []))
        self.app("stop")
        self.assertEqual((server.state["token"], server.state["certificates"]), ("not-running", []))
        self.app("start")
        self.app("certificates", "expired", "other", "ca")
        # NSS looks for a new token once a second. Until it has found one, there
        # is nothing to choose from.
        state = wait_for(lambda: (state := server.state)["token"] == "ready" and state, "the new certificates", 3)
        self.assertEqual([(one["name"], one["issuer"], one["expired"]) for one in state["certificates"]],
                         [("Ștefan Țăranu-Test", "vTOKEN Test Qualified CA", True),
                          ("Ioana Popescu: Test", "vTOKEN Test Qualified CA", False)])

    def test_an_app_that_does_not_answer_counts_as_not_running(self):
        server = self.open()
        self.app("on", "status", "never")
        start = time.monotonic()
        self.assertEqual(server.state["token"], "not-running")
        self.assertLess(time.monotonic() - start, 4)

    def test_the_app_is_started_if_it_is_not_running(self):
        self.open()
        self.assertFalse(self.home.started.exists())
        self.app("stop")
        self.open()
        wait_for(self.home.started.exists, "the start of the app")
        self.assertEqual(self.home.started.read_text(), "--background\n")

    def test_sign_in(self):
        server = self.open()
        self.assertEqual(server.request("POST", "/api/app", {"action": "quit"}).error, (400, "bad-request"))
        self.assertEqual(server.request("POST", "/api/app", {"action": "sign-in"}).status, 202)
        wait_for(self.home.started.exists, "the sign-in window")
        self.assertEqual(self.home.started.read_text(), "--sign-in\n")
        (self.home.path / "bin/vtoken").unlink()
        self.assertEqual(server.request("POST", "/api/app", {"action": "sign-in"}).error, (500, "internal"))


class SigningTest(SignTest):
    def setUp(self):
        super().setUp()
        self.server = self.open(self.home.document(pdfs.document()))

    def start_signing(self):
        """Signs until the app waits for the code."""
        self.app("on", "sign", "when-released")
        self.assertEqual(self.server.sign().status, 202)
        wait_for(lambda: self.app("waiting") == "1", "the request for a signature")

    def assertFailed(self, problem):
        self.assertEqual(self.server.outcome(), {"state": "failed", "error": problem, "page": None, "result": None})
        self.assertEqual(self.server.request("GET", "/api/result").error, (404, "no-result"))

    def test_the_app_learns_what_is_signed(self):
        self.server.sign()
        self.assertEqual(self.server.outcome()["state"], "done")
        self.assertEqual(self.app("signed", "document"), "contract.pdf")

    def test_every_failure_has_a_name(self):
        for answer, problem in (
                ("error 1", "internal"),          # another version of the app
                ("error 3", "certificate-gone"),
                ("error 4", "internal"),          # we have asked for something impossible
                ("error 5", "cancelled"),
                ("error 6", "sign-in-required"),
                ("error 7", "refused"),           # too many requests are waiting
                ("error 8", "refused"),
                ("broken signature-too-short", "internal")):
            with self.subTest(answer):
                before = int(self.app("count", "sign"))
                self.app("on", "sign", *answer.split())
                self.server.sign()
                self.assertFailed(problem)
                self.assertEqual(int(self.app("count", "sign")) - before, 1)
        # None of them is in the way of the next try.
        self.app("on", "sign", "normally")
        self.server.sign()
        self.assertEqual(self.server.outcome()["state"], "done")

    def test_a_signature_by_another_key_is_not_delivered(self):
        shutil.copy(pki() / "user.pem", pki() / "mismatch.pem")
        shutil.copy(pki() / "renewed.key", pki() / "mismatch.key")
        self.app("certificates", "mismatch", "ca")
        self.server.sign()
        self.assertFailed("internal")

    def test_no_room_for_the_signed_copy(self):
        self.server.sign()
        self.assertEqual(self.server.outcome()["state"], "done")
        size = len(self.server.result())
        original = pdfs.document()

        def limit():
            signal.signal(signal.SIGXFSZ, signal.SIG_IGN)  # so that writing fails instead of ending the process
            resource.setrlimit(resource.RLIMIT_FSIZE, (room, room))

        # Poppler itself notices nothing if only the last bytes are missing.
        for room in (len(original) - 1, len(original), len(original) + 1000, size - 14, size - 1):
            with self.subTest(room):
                self.server = self.open(self.home.document(original), preexec_fn=limit)
                self.server.sign()
                self.assertFailed("write-failed")

    def test_the_app_ends_while_it_waits_for_the_code(self):
        self.start_signing()
        self.app.kill()
        self.assertFailed("not-running")
        self.assertEqual(self.server.sign().error, (404, "unknown-certificate"))

    def test_the_app_is_replaced_by_one_that_is_signed_out(self):
        self.start_signing()
        successor = App()
        self.addCleanup(successor.kill)
        successor("certificates")
        os.rename(successor.socket, self.app.socket)
        self.app.kill()
        self.assertFailed("sign-in-required")

    def test_cancelling(self):
        self.start_signing()
        self.assertEqual(self.server.request("DELETE", "/api/sign").status, 204)
        self.assertFailed("cancelled")
        wait_for(lambda: self.app("hang-ups") == "1", "the end of the request")
        self.assertEqual(self.server.request("DELETE", "/api/sign").status, 204)
        self.assertFailed("cancelled")

    def test_cancelling_before_the_app_was_asked(self):
        self.app("on", "sign", "when-released")
        for _ in range(5):
            self.server.sign()
            self.assertEqual(self.server.request("DELETE", "/api/sign").status, 204)
            self.assertFailed("cancelled")

    def test_cancelling_while_the_pages_are_drawn(self):
        # That would take minutes.
        slow = pdfs.Page(more="0 0 595 842 re f " * 200_000)
        self.server.put_document(pdfs.document([slow, slow]))
        start = time.monotonic()
        self.server.sign()
        time.sleep(0.5)
        self.assertEqual(self.server.get("/api/sign")["state"], "working")
        self.assertEqual(self.server.request("DELETE", "/api/sign").status, 204)
        self.assertFailed("cancelled")
        self.assertLess(time.monotonic() - start, 10)
        self.assertEqual(self.app("count", "sign"), "0")

    def test_the_page_goes_on_working_while_the_app_waits_for_the_code(self):
        self.start_signing()
        start = time.monotonic()
        self.assertEqual(self.server.get("/api/sign"),
                         {"state": "working", "error": None, "page": None, "result": None})
        self.assertEqual(len(self.server.state["certificates"]), 1)
        self.assertEqual(self.server.page(0, 800).status, 200)
        self.assertEqual(self.server.sign().error, (409, "busy"))
        self.assertEqual(self.server.put_document(pdfs.document(), "other.pdf").error, (409, "busy"))
        self.assertEqual(self.server.request("DELETE", "/api/document").error, (409, "busy"))
        self.assertEqual(self.server.request("POST", "/api/document/password", {}).error, (409, "busy"))
        self.assertEqual(self.server.state["document"]["name"], "contract.pdf")
        self.assertLess(time.monotonic() - start, 5)
        self.app("release")
        self.assertEqual(self.server.outcome()["state"], "done")
        self.assertEqual(self.app("count", "sign"), "1")

    def test_two_tabs_cannot_sign_at_the_same_time(self):
        self.app("on", "sign", "when-released")
        answers = []
        tabs = [threading.Thread(target=lambda: answers.append(self.server.sign().status)) for _ in range(8)]
        for tab in tabs:
            tab.start()
        for tab in tabs:
            tab.join()
        self.assertEqual(sorted(answers), [202] + [409] * 7)
        wait_for(lambda: self.app("waiting") == "1", "the request for a signature")
        self.app("release")
        self.assertEqual(self.server.outcome()["state"], "done")
        self.assertEqual(self.app("count", "sign"), "1")


if __name__ == "__main__":
    unittest.main()
