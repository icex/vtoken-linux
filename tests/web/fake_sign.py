#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""A stand-in for vtoken-sign: the real page with a fake HTTP API behind it.

It is as strict as docs/design.md asks the real server to be, and notes in
`violations` whatever the page does wrong. The tests use the class FakeSign and
set its attributes. To look at the page by hand:

    fake_sign.py [--language ro] [--token signed-out] [--outcome refused] [FILE]

prints the address to open. Pages are drawn with poppler's pdftoppm.
"""

import argparse
import asyncio
import datetime as dt
import json
import math
import pathlib
import re
import secrets
import subprocess
import tempfile
import time
import urllib.parse
import xml.etree.ElementTree as ET

from aiohttp import web

WEB = pathlib.Path(__file__).resolve().parents[2] / "src/sign/web"
TYPES = {".html": "text/html; charset=utf-8", ".css": "text/css; charset=utf-8",
         ".js": "text/javascript; charset=utf-8", ".svg": "image/svg+xml"}
HEADERS = {
    "Content-Security-Policy":
        "default-src 'none'; script-src 'self'; style-src 'self'; img-src 'self' blob:; connect-src 'self'; "
        "font-src 'self'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'",
    "X-Content-Type-Options": "nosniff",
    "Referrer-Policy": "no-referrer",
    "Cross-Origin-Opener-Policy": "same-origin",
    "Cross-Origin-Resource-Policy": "same-origin",
    "Cache-Control": "no-store",
}
LARGEST = 200 * 1024 * 1024
NOTHING = {"state": "idle", "error": None, "result": None}
ORDINARY = {"refetched": False, "changesForbidden": False, "xfa": False, "attachments": [], "signatures": []}

STEFAN = {"id": "a1" * 32, "label": "Ștefan Țăranu-Test", "name": "Ștefan Țăranu-Test",
          "issuer": "vTOKEN Test Qualified CA", "notAfter": "2027-12-20T10:00:00Z", "expired": False}
IOANA = {"id": "b2" * 32, "label": "Ioana Popescu 2028", "name": "Ioana Popescu",
         "issuer": "vTOKEN Test Qualified CA", "notAfter": "2028-05-02T10:00:00Z", "expired": False}
EXPIRED = {"id": "c3" * 32, "label": "Ștefan Țăranu-Test 2026", "name": "Ștefan Țăranu-Test",
           "issuer": "vTOKEN Test Qualified CA", "notAfter": "2026-10-14T10:00:00Z", "expired": True}


class Refusal(Exception):
    """An error answer of the API."""

    def __init__(self, status, code):
        super().__init__(code)
        self.status, self.code = status, code


def static_files():
    """The files the program will contain, by path: those listed in web.qrc."""
    names = [entry.text for entry in ET.parse(WEB / "web.qrc").iter("file")]
    return {"/" if name == "index.html" else f"/{name}": WEB / name for name in names}


def now():
    return dt.datetime.now(dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


class FakeSign:
    def __init__(self):
        # What the page is told.
        self.language = "en"
        self.token = "ready"
        self.certificates = [STEFAN]
        self.prefs = {}
        self.file_problem = None  # {"name": …, "error": …} of a file that could not be opened at the start
        self.about = {}           # by document name: password, damagedPages, fields, and what is in ORDINARY
        # How things go.
        self.outcome = "done"  # of signing: "done", an error code, or None to wait for finish()
        self.refusals = {}     # "PUT /api/document": (status, code), for the next such request only
        self.opening_time = 0  # seconds it takes to open a document
        self.page_time = 0     # seconds it takes to draw a page
        self.result_time = 0   # seconds it takes to hand out the signed copy
        # What the page did.
        self.requests = []     # (time, "PUT /api/document", decoded JSON or None)
        self.violations = []
        self.goodbyes = 0

        self.document = None
        self._documents = 0  # how many there have been
        self.signing = dict(NOTHING)
        self._code = secrets.token_urlsafe(32)
        self._key = None
        self._result = None
        self._artist = asyncio.Lock()
        self._files = tempfile.TemporaryDirectory(prefix="fake-sign-")
        self._static = static_files()

    # ------------------------------------------------------------ for tests

    async def start(self):
        app = web.Application(middlewares=[self._guard], client_max_size=LARGEST + 1)
        app.add_routes([
            web.post("/api/session", self._open_session),
            web.get("/api/state", self._state),
            web.put("/api/document", self._put_document),
            web.post("/api/document/password", self._unlock),
            web.delete("/api/document", self._close_document),
            web.get("/api/pages/{index}", self._page),
            web.post("/api/sign", self._sign),
            web.get("/api/sign", self._sign_status),
            web.delete("/api/sign", self._cancel),
            web.get("/api/result", self._get_result),
            web.post("/api/result/save", self._save_result),
            web.put("/api/prefs", self._put_prefs),
            web.post("/api/app", self._app),
            web.post("/api/bye", self._bye),
            *(web.get(path, self._file) for path in self._static)])
        self._runner = web.AppRunner(app, access_log=None, handler_cancellation=True, shutdown_timeout=1)
        await self._runner.setup()
        await web.TCPSite(self._runner, "127.0.0.1", 0).start()
        self.port = self._runner.addresses[0][1]
        self.origin = f"http://127.0.0.1:{self.port}"
        self.url = f"{self.origin}/#{self._code}"

    async def stop(self):
        await self._runner.cleanup()
        self._files.cleanup()

    def load(self, name, data, on_disk=True):
        """Opens a document, as when vtoken-sign is started with one."""
        path = pathlib.Path(self._files.name) / f"{secrets.token_hex(8)}.pdf"
        path.write_bytes(data)
        info = subprocess.run(["pdfinfo", "-l", "100000", path], capture_output=True, text=True)
        if info.returncode != 0:
            raise Refusal(500, "internal")
        sizes = re.findall(r"^Page +\d+ size: +([\d.]+) x ([\d.]+) pts", info.stdout, re.M)
        turns = re.findall(r"^Page +\d+ rot: +(\d+)", info.stdout, re.M)
        pages = [{"width": float(w), "height": float(h)} if turn in ("0", "180") else
                 {"width": float(h), "height": float(w)} for (w, h), turn in zip(sizes, turns, strict=True)]
        about = self.about.get(name, {})
        for index, page in enumerate(pages):
            page["damaged"] = index in about.get("damagedPages", [])
        self._documents += 1
        self.document = ORDINARY | about | {
            "id": self._documents, "path": path, "name": name, "size": len(data), "onDisk": on_disk, "pages": pages,
            "turned": [turn in ("90", "270") for turn in turns], "password": about.get("password"),
            "fields": [{"rotation": 0} | field for field in about.get("fields", [])]}
        self.signing = dict(NOTHING)
        self._result = None

    def finish(self, outcome):
        """Ends a signature, as if the user had typed the code or something had failed."""
        if self.signing["state"] != "working":
            return
        if outcome != "done":
            self.signing = {"state": "failed", "error": outcome, "result": None}
            return
        request = self.sign_request
        self._result = self.document["path"].read_bytes() + b"% signed\n"
        signer = next(c["name"] for c in self.certificates if c["id"] == request["certificate"])
        stem = self.document["name"].removesuffix(".pdf")
        self.signing = {"state": "done", "error": None, "result": {
            "name": f"{stem}-semnat.pdf", "size": len(self._result), "savedTo": None,
            "signature": {"field": request["field"] or "Signature1", "signer": signer, "time": now(),
                          "reason": request["reason"], "location": request["location"], "status": "valid",
                          "coversWholeDocument": True}}}

    async def until(self, condition, timeout=10):
        """Waits until condition() is true."""
        async with asyncio.timeout(timeout):
            while not condition():
                await asyncio.sleep(0.03)

    def bodies(self, call):
        """What the page sent with these calls, such as "PUT /api/prefs"."""
        return [body for _, done, body in self.requests if done == call]

    @property
    def sign_request(self):
        return self.bodies("POST /api/sign")[-1]

    # ------------------------------------------------------------- requests

    @web.middleware
    async def _guard(self, request, handler):
        try:
            response = await self._answer(request, handler)
        except Refusal as refusal:
            response = web.json_response({"error": refusal.code}, status=refusal.status)
        except web.HTTPException as error:
            self.violations.append(f"{request.method} {request.path}: {error.status}")
            response = web.json_response({"error": "not-found"}, status=error.status)
        response.headers.update(HEADERS)
        return response

    async def _answer(self, request, handler):
        if (request.headers.get("Host") != f"127.0.0.1:{self.port}"
                or request.headers.get("Origin", self.origin) != self.origin
                or request.headers.get("Sec-Fetch-Site", "none") not in ("same-origin", "none")):
            raise Refusal(403, "forbidden")
        if not request.path.startswith("/api/"):
            return await handler(request)
        call = f"{request.method} {request.path}"
        body = None
        if request.content_type == "application/json" and request.can_read_body:
            body = await request.json()
        self.requests.append((time.monotonic(), call, body))
        if request.path != "/api/session" and (
                self._key is None or request.headers.get("X-VToken-Key") != self._key):
            raise Refusal(403, "forbidden")
        if refusal := self.refusals.pop(call, None):
            raise Refusal(*refusal)
        return await handler(request)

    def _wrong(self, what):
        self.violations.append(what)
        raise Refusal(400, "bad-request")

    async def _json(self, request):
        """The body, which has to be a JSON object."""
        if request.content_type != "application/json":
            self._wrong(f"{request.path}: content type {request.content_type}")
        body = await request.json()
        return body if isinstance(body, dict) else self._wrong(f"{request.path}: {body!r}")

    async def _file(self, request):
        path = self._static[request.path]
        return web.Response(body=path.read_bytes(), headers={"Content-Type": TYPES[path.suffix]})

    async def _open_session(self, request):
        if self._code is None or (await self._json(request)).get("code") != self._code:
            raise Refusal(403, "bad-code")
        self._code = None
        self._key = secrets.token_urlsafe(32)
        return web.json_response({"key": self._key})

    async def _state(self, request):
        return web.json_response({
            "version": "0.1.0", "language": self.language, "token": self.token,
            "certificates": self.certificates if self.token == "ready" else [],
            "document": self._describe(), "fileProblem": self.file_problem, "prefs": self.prefs})

    def _describe(self):
        if self.document is None:
            return None
        document = self.document
        answer = {"id": document["id"], "name": document["name"], "size": document["size"],
                  "canSaveNextToOriginal": document["onDisk"], "refetched": document["refetched"],
                  "needsPassword": bool(document["password"])}
        if not document["password"]:
            answer |= {part: document[part] for part in (
                "changesForbidden", "xfa", "attachments", "pages", "signatures", "fields")}
        return answer

    async def _put_document(self, request):
        if (request.content_length or 0) > LARGEST:
            raise Refusal(413, "too-large")
        data = await request.read()
        await asyncio.sleep(self.opening_time)
        if b"%PDF-" not in data[:1024]:
            raise Refusal(415, "not-a-pdf")
        self.load(request.query["name"], data, on_disk=False)
        self.file_problem = None
        return web.json_response(self._describe())

    async def _unlock(self, request):
        if (await self._json(request)).get("password") != self.document["password"]:
            raise Refusal(403, "wrong-password")
        self.document["password"] = None
        return web.json_response(self._describe())

    async def _close_document(self, request):
        self.document = None
        self.signing = dict(NOTHING)
        return web.Response(status=204)

    def _current(self, document_id):
        """The document, if it is the one that the page means."""
        if self.document is None:
            raise Refusal(404, "no-document")
        if self.document["id"] != document_id:
            raise Refusal(409, "other-document")
        return self.document

    async def _page(self, request):
        document = self._current(int(request.query["document"]))
        index, width = int(request.match_info["index"]), int(request.query["width"])
        if not 50 <= width <= 3000 or not 0 <= index < len(document["pages"]) or document["pages"][index]["damaged"]:
            self._wrong(f"page {index} at width {width}")
        async with self._artist:  # Like the real one, which has one thread for this.
            await asyncio.sleep(self.page_time)
            page = str(index + 1)
            # pdftoppm means the size before the page is turned.
            given, free = "yx" if document["turned"][index] else "xy"
            process = await asyncio.create_subprocess_exec(
                "pdftoppm", "-png", "-singlefile", "-f", page, "-l", page, f"-scale-to-{given}", str(width),
                f"-scale-to-{free}", "-1", document["path"], stdout=subprocess.PIPE)
            image, _ = await process.communicate()
        return web.Response(body=image, content_type="image/png")

    async def _sign(self, request):
        body = await self._json(request)
        self._check(body)
        if self.signing["state"] == "working":
            raise Refusal(409, "busy")
        if self.token != "ready" or body["certificate"] not in [c["id"] for c in self.certificates]:
            raise Refusal(404, "unknown-certificate")
        self.signing = {"state": "working", "error": None, "result": None}
        if self.outcome:
            asyncio.get_running_loop().call_later(0.3, self.finish, self.outcome)
        return web.Response(status=202)

    def _check(self, body):
        """The SignRequest has to be exactly what docs/design.md describes."""
        if self._current(body.get("document"))["changesForbidden"]:
            self._wrong("a signature that is not allowed")
        if set(body) != {"document", "certificate", "format", "reason", "location", "field", "appearance"}:
            self._wrong(f"SignRequest with {sorted(body)}")
        if body["format"] not in ("pkcs7", "pades") or not isinstance(body["reason"], str) \
                or not isinstance(body["location"], str):
            self._wrong(f"SignRequest {body}")
        if body["field"] is not None and body["field"] not in [f["name"] for f in self.document["fields"]]:
            self._wrong(f"field {body['field']!r}")
        if (appearance := body["appearance"]) is None:
            return
        if set(appearance) != {"page", "rect", "text", "fontSize"} or set(appearance["rect"]) != {
                "x", "y", "width", "height"}:
            self._wrong(f"appearance {appearance}")
        rect = appearance["rect"]
        numbers = [*rect.values(), appearance["fontSize"]]
        if not all(isinstance(n, (int, float)) and math.isfinite(n) and n >= 0 for n in numbers) \
                or rect["x"] + rect["width"] > 1 or rect["y"] + rect["height"] > 1:
            self._wrong(f"rectangle {rect}")
        if appearance["page"] not in range(len(self.document["pages"])) or not appearance["text"].strip() \
                or not 1 <= appearance["fontSize"] <= 72:
            self._wrong(f"appearance {appearance}")
        if self.document["pages"][appearance["page"]]["damaged"]:
            raise Refusal(400, "damaged-page")

    async def _sign_status(self, request):
        return web.json_response(self.signing)

    async def _cancel(self, request):
        self.finish("cancelled")
        return web.Response(status=204)

    async def _get_result(self, request):
        if self._result is None:
            raise Refusal(404, "no-result")
        name, content = urllib.parse.quote(self.signing["result"]["name"]), self._result
        await asyncio.sleep(self.result_time)
        return web.Response(body=content, content_type="application/pdf",
                            headers={"Content-Disposition": f"attachment; filename*=UTF-8''{name}"})

    async def _save_result(self, request):
        if not self.document["onDisk"]:
            raise Refusal(409, "no-path")
        path = f"/home/stefan/Documente/{self.signing['result']['name']}"
        self.signing["result"]["savedTo"] = path
        return web.json_response({"path": path})

    async def _put_prefs(self, request):
        self.prefs = await self._json(request)
        if len(json.dumps(self.prefs)) > 16 * 1024:
            self._wrong("preferences larger than 16 KiB")
        return web.Response(status=204)

    async def _app(self, request):
        if (await self._json(request)) != {"action": "sign-in"}:
            self._wrong("unknown action for the app")
        return web.Response(status=202)

    async def _bye(self, request):
        self.goodbyes += 1
        return web.Response(status=204)


async def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("file", nargs="?", type=pathlib.Path)
    parser.add_argument("--language", default="en")
    parser.add_argument("--token", default="ready", choices=("ready", "signed-out", "not-running"))
    parser.add_argument("--outcome", default="done", help="done, or an error code of SignStatus")
    args = parser.parse_args()
    fake = FakeSign()
    fake.language, fake.token, fake.outcome = args.language, args.token, args.outcome
    if args.file:
        fake.load(args.file.name, args.file.read_bytes())
    await fake.start()
    print(fake.url, flush=True)
    try:
        await asyncio.Event().wait()
    finally:
        await fake.stop()


if __name__ == "__main__":
    try:
        asyncio.run(main())
    except KeyboardInterrupt:
        pass
