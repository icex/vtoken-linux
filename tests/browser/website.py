# SPDX-License-Identifier: GPL-3.0-or-later
"""A web site whose PDFs are as hard to get as in real life."""

import collections
import http.server
import random
import threading
import time
import urllib.parse

LOGIN_PAGE = b"<!DOCTYPE html><title>Please log in</title>"


def pdf(label, size=0):
    """A PDF with an empty page. The label makes it different from others; size
    is how many bytes it has at least."""
    stream = label.encode() + random.Random(label).randbytes(size)
    result = b"%PDF-1.7\n"
    positions = []
    for number, content in enumerate((b"<</Type/Catalog/Pages 2 0 R>>",
                                      b"<</Type/Pages/Kids[3 0 R]/Count 1>>",
                                      b"<</Type/Page/Parent 2 0 R/MediaBox[0 0 595 842]>>",
                                      b"<</Length %d>>stream\n%s\nendstream" % (len(stream), stream)), 1):
        positions.append(b"%010d 00000 n \n" % len(result))
        result += b"%d 0 obj%s endobj\n" % (number, content)
    return result + (b"xref\n0 5\n0000000000 65535 f \n%strailer<</Size 5/Root 1 0 R>>\nstartxref\n%d\n%%%%EOF\n"
                     % (b"".join(positions), len(result)))


def options_of(path):
    return dict(urllib.parse.parse_qsl(urllib.parse.urlsplit(path).query))


class WebSite(http.server.ThreadingHTTPServer):
    """/page is a web page, but sends a PDF when a form is posted to it. /login
    gives the browser the cookies of somebody who is logged in. Every other path
    is a PDF of its own, and takes these options in its address:

        to=ADDRESS          leads to another address
        login=1             sends the login page to those who are not logged in
        once=1              answers "410 Gone" from the second time on
        slow=SECONDS        takes that long to answer, from the second time on
        stall=SECONDS       holds the last byte back for that long (also for /page)
        size=BYTES
        cache=…             Cache-Control
        disposition=…       Content-Disposition
    """

    daemon_threads = True

    def __init__(self):
        super().__init__(("127.0.0.1", 0), Handler)
        self.requests = collections.Counter()
        self.root = f"http://127.0.0.1:{self.server_port}"
        threading.Thread(target=self.serve_forever, daemon=True).start()

    def address(self, path, **options):
        return f"{self.root}{path}" + (f"?{urllib.parse.urlencode(options)}" if options else "")

    def page(self, body):
        return self.address("/page", body=body)

    def pdf(self, address):
        """The PDF at an address."""
        path = address.removeprefix(self.root)
        return pdf(path, int(options_of(path).get("size", 0)))

    def close(self):
        self.shutdown()
        self.server_close()


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.server.requests[self.path] += 1
        page = self.path.partition("?")[0]
        options = options_of(self.path)
        if page == "/login":
            self.answer(b"<!DOCTYPE html>Welcome", "text/html", [
                ("Set-Cookie", "lax=1; HttpOnly; Path=/; SameSite=Lax"),
                ("Set-Cookie", "strict=1; HttpOnly; Path=/; SameSite=Strict")])
        elif page == "/page":
            self.answer(f"<!DOCTYPE html><title>Page</title>{options['body']}".encode(), "text/html",
                        stall=float(options.get("stall", 0)))
        else:
            self.answer_with_pdf(options)

    def do_POST(self):
        self.rfile.read(int(self.headers["Content-Length"]))
        self.answer(pdf("result of a form"), "application/pdf")

    def answer_with_pdf(self, options):
        again = self.server.requests[self.path] > 1
        if again:
            time.sleep(float(options.get("slow", 0)))
        if "to" in options:
            return self.answer(b"", "text/html", [("Location", options["to"])], status=302)
        cookies = self.headers.get("Cookie", "")
        if "login" in options and not ("lax=1" in cookies and "strict=1" in cookies):
            return self.answer(LOGIN_PAGE, "text/html")
        if "once" in options and again:
            return self.answer(b"<!DOCTYPE html>Gone", "text/html", status=410)
        headers = [("Cache-Control", options["cache"])] if "cache" in options else []
        if "disposition" in options:
            headers.append(("Content-Disposition", options["disposition"].encode().decode("latin-1")))
        self.answer(self.server.pdf(self.path), "application/pdf", headers,
                    stall=float(options.get("stall", 0)))

    def answer(self, body, kind, headers=(), status=200, stall=0):
        self.send_response(status)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        for name, value in headers:
            self.send_header(name, value)
        self.end_headers()
        try:
            self.wfile.write(body[:-1])
            time.sleep(stall)
            self.wfile.write(body[-1:])
        except ConnectionError:
            pass  # the user has closed the tab

    def send_header(self, name, value):
        if name != "Date" or "undated" not in options_of(self.path):
            super().send_header(name, value)

    def log_message(self, *arguments):
        pass
