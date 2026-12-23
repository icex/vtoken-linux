# SPDX-License-Identifier: GPL-3.0-or-later
"""Who is kept out: every rule under "Loopback protections" in docs/design.md."""

import pathlib
import socket
import subprocess
import sys
import unittest
import xml.etree.ElementTree

import pdfs
from signserver import PAGE, SignTest

FORBIDDEN = (403, "forbidden")

CALLS = [("GET", "/api/state"), ("PUT", "/api/document?name=x.pdf"), ("POST", "/api/document/password"),
         ("DELETE", "/api/document"), ("GET", "/api/pages/0?document=1&width=100"), ("POST", "/api/sign"),
         ("GET", "/api/sign"), ("DELETE", "/api/sign"), ("GET", "/api/result"), ("POST", "/api/result/save"),
         ("PUT", "/api/prefs"), ("POST", "/api/app"), ("POST", "/api/bye")]

# Fetches the page like anybody who has seen its address.
FETCH = """
import http.client, sys
connection = http.client.HTTPConnection("127.0.0.1", int(sys.argv[1]), timeout=10)
try:
    connection.request("GET", "/")
    print(connection.getresponse().status)
except ConnectionError:
    print("refused")
"""
# Runs a program as somebody else, without needing root.
SOMEBODY_ELSE = ["unshare", "--user", "--map-auto", "--map-root-user",
                 "setpriv", "--reuid=1", "--regid=1", "--clear-groups"]

PROTECTIVE_HEADERS = {
    "Content-Security-Policy":
        "default-src 'none'; script-src 'self'; style-src 'self'; img-src 'self' blob:; connect-src 'self'; "
        "font-src 'self'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'",
    "X-Content-Type-Options": "nosniff",
    "Referrer-Policy": "no-referrer",
    "Cross-Origin-Opener-Policy": "same-origin",
    "Cross-Origin-Resource-Policy": "same-origin",
    "Cache-Control": "no-store",
}


class ProtectionsTest(SignTest):
    def assertOnlyAdmitted(self, server, header, *admitted, refused):
        """Checks a header with the page itself, and with a call that has the key."""
        for path in ("/", "/api/state"):
            for value in admitted:
                with self.subTest(path=path, admitted=value):
                    self.assertEqual(server.request("GET", path, headers={header: value}).status, 200)
            for value in refused:
                with self.subTest(path=path, refused=value):
                    self.assertEqual(server.request("GET", path, headers={header: value}).error, FORBIDDEN)

    def test_other_users_of_this_computer(self):
        def fetch(*wrapper):
            return subprocess.run([*wrapper, sys.executable, "-I", "-c", FETCH, str(server.port)], cwd="/",
                                  capture_output=True, text=True).stdout.strip()

        if subprocess.run([*SOMEBODY_ELSE, "true"], capture_output=True).returncode != 0:
            self.skipTest("this user has no subordinate user ids, see subuid(5)")
        server = self.start()
        self.assertEqual(fetch(), "200")
        self.assertEqual(fetch(*SOMEBODY_ELSE), "refused")
        server.open_session()  # still works

    def test_host(self):
        server = self.open()
        port = server.port
        self.assertOnlyAdmitted(server, "Host", f"127.0.0.1:{port}", refused=[
            "", "127.0.0.1", f"127.0.0.1:{port}0", f"localhost:{port}", f"[::1]:{port}", f"127.0.0.1.:{port}",
            f"attacker.example:{port}", "attacker.example", f"attacker.example, 127.0.0.1:{port}"])

    def test_requests_without_a_host_or_with_two(self):
        server = self.start()
        host = f"Host: 127.0.0.1:{server.port}\r\n"
        for request in ("GET / HTTP/1.0\r\n\r\n", "GET / HTTP/1.1\r\n\r\n", f"GET / HTTP/1.1\r\n{host}{host}\r\n",
                        f"GET / HTTP/1.1\r\n{host}Host: attacker.example\r\n\r\n"):
            with self.subTest(request), socket.create_connection(("127.0.0.1", server.port), 10) as connection:
                connection.sendall(request.encode())
                # libmicrohttpd itself answers 400 to what HTTP/1.1 does not allow.
                self.assertRegex(connection.recv(4096), rb"\AHTTP/1.1 40[03] ")

    def test_origin(self):
        server = self.open()
        port = server.port
        self.assertOnlyAdmitted(server, "Origin", None, f"http://127.0.0.1:{port}", refused=[
            "", "null", "http://attacker.example", f"https://127.0.0.1:{port}", f"http://localhost:{port}",
            "http://127.0.0.1", f"http://127.0.0.1:{port}0", f"http://127.0.0.1:{port}/"])

    def test_sec_fetch_site(self):
        self.assertOnlyAdmitted(self.open(), "Sec-Fetch-Site", None, "same-origin", "none",
                                refused=["", "same-site", "cross-site", "same-origin, cross-site"])

    def test_calls_need_the_key(self):
        server = self.open(self.home.document(pdfs.document()))
        key = server.key
        for method, path in CALLS:
            for wrong in (None, "", server.code, key[:-1], key + "A", f"{key}, {key}"):
                with self.subTest(f"{method} {path}", key=wrong):
                    answer = server.request(method, path, b"", headers={"X-VToken-Key": wrong})
                    self.assertEqual(answer.error, FORBIDDEN)
        self.assertEqual(server.state["document"]["name"], "contract.pdf")

    def test_launch_code_works_once(self):
        server = self.start()

        def exchange(body):
            answer = server.request("POST", "/api/session", body)
            return answer.error if answer.status != 200 else (200, answer.json["key"])

        self.assertRegex(server.code, r"\A[A-Za-z0-9_-]{43}\Z")  # 32 bytes
        self.assertEqual(exchange({"code": server.code[:-1]}), (403, "bad-code"))
        self.assertEqual(exchange({}), (403, "bad-code"))
        self.assertEqual(exchange(b"code"), (400, "bad-request"))
        status, server.key = exchange({"code": server.code})
        self.assertEqual(status, 200)
        self.assertRegex(server.key, r"\A[A-Za-z0-9_-]{43}\Z")
        self.assertNotEqual(server.key, server.code)
        self.assertEqual(exchange({"code": server.code}), (403, "bad-code"))
        self.assertEqual(server.request("GET", "/api/state").status, 200)

    def test_protective_headers_are_on_every_answer(self):
        server = self.open(self.home.document(pdfs.document()))
        answers = [
            server.request("GET", "/"), server.request("GET", "/api/state"), server.page(0),
            server.request("DELETE", "/api/sign"), server.request("PUT", "/api/prefs", b"[]"),
            server.request("GET", "/", headers={"Host": "attacker.example"}), server.request("GET", "/nothing"),
            server.request("OPTIONS", "/api/state"), server.request("POST", "/api/session", b" " * 100_000),
            server.request("PUT", "/api/document?name=x.pdf", b"text")]
        self.assertEqual([answer.status for answer in answers], [200, 200, 200, 204, 400, 403, 404, 405, 413, 415])
        for answer in answers:
            with self.subTest(answer.status):
                self.assertEqual({name: answer.headers[name] for name in PROTECTIVE_HEADERS}, PROTECTIVE_HEADERS)
                self.assertFalse([name for name in answer.headers if name.lower().startswith("access-control-")])

    def test_only_the_files_of_the_page_are_served(self):
        server = self.start()
        types = {".html": "text/html", ".css": "text/css", ".js": "text/javascript", ".svg": "image/svg+xml"}
        for entry in xml.etree.ElementTree.parse(PAGE / "web.qrc").iter("file"):
            file = PAGE / entry.text
            answer = server.request("GET", f"/{entry.text}")
            with self.subTest(entry.text):
                self.assertEqual((answer.status, answer.body), (200, file.read_bytes()))
                self.assertEqual(answer.headers.get_content_type(), types[file.suffix])
        self.assertEqual(server.request("GET", "/").body, (PAGE / "index.html").read_bytes())
        for path in ("/web.qrc", "/web/index.html", "//index.html", "/../web/index.html", "/%2e%2e/web/index.html",
                     "/index.html/", "/api", "/api/", "/api/nothing", "http://attacker.example/"):
            with self.subTest(path):
                server.key = server.key or server.open_session().key
                self.assertEqual(server.request("GET", path).error, (404, "not-found"))

    def test_wrong_method(self):
        server = self.open()
        for method, path in (("POST", "/"), ("HEAD", "/"), ("GET", "/api/session"), ("PUT", "/api/sign"),
                             ("DELETE", "/api/pages/0")):
            with self.subTest(f"{method} {path}"):
                self.assertEqual(server.request(method, path).status, 405)

    def test_listens_on_loopback_only(self):
        server = self.start()
        process = pathlib.Path(f"/proc/{server.process.pid}")
        sockets = {link.readlink().name for link in (process / "fd").iterdir()}
        listening = []
        for table in ("tcp", "tcp6", "udp", "udp6"):
            for line in (process / "net" / table).read_text().splitlines()[1:]:
                fields = line.split()
                if f"socket:[{fields[9]}]" in sockets and fields[3] in ("0A", "07"):
                    listening.append(fields[1])
        self.assertEqual(listening, [f"0100007F:{server.port:04X}"])


if __name__ == "__main__":
    unittest.main()
