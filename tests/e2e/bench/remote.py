# SPDX-License-Identifier: GPL-3.0-or-later
"""Remote control of a browser.

Chromium's DevTools protocol and WebDriver BiDi look alike on the wire: JSON over
a websocket, requests with an id, an answer with the same id, and events, which
nobody here needs.
"""

import asyncio
import concurrent.futures
import itertools
import json
import threading

import aiohttp

from .home import PATIENCE


class PageError(Exception):
    """The browser could not open a page; says why in the browser's words."""


class RemoteError(Exception):
    """The browser refused a request."""


class Remote:
    """The methods may be called from several threads."""

    def __init__(self, url):
        self._ids = itertools.count(1)
        self._answers = {}
        self._loop = asyncio.new_event_loop()
        threading.Thread(target=self._loop.run_forever, daemon=True).start()
        self._socket = self._run(self._connect(url))

    def _run(self, coroutine, timeout=PATIENCE):
        return asyncio.run_coroutine_threadsafe(coroutine, self._loop).result(timeout)

    async def _connect(self, url):
        self._session = aiohttp.ClientSession()
        socket = await self._session.ws_connect(url, max_msg_size=0)
        self._reader = asyncio.create_task(self._read(socket))
        return socket

    async def _read(self, socket):
        async for message in socket:
            answer = json.loads(message.data)
            if future := self._answers.pop(answer.get("id"), None):
                future.set_result(answer)
        for future in self._answers.values():
            future.set_exception(ConnectionError("the browser has gone"))
        self._answers.clear()

    async def _send(self, message, future):
        self._answers[message["id"]] = future
        await self._socket.send_str(json.dumps(message))

    def call(self, method, parameters=None, *, timeout=PATIENCE, **more):
        """Sends a request and returns the result."""
        message = {"id": next(self._ids), "method": method, "params": parameters or {}, **more}
        future = concurrent.futures.Future()
        self._run(self._send(message, future))
        answer = future.result(timeout)
        if "error" in answer:
            raise RemoteError(f"{method}: {answer.get('message') or answer['error']}")
        return answer["result"]

    def close(self):
        """Closing it again does nothing, as with files."""
        async def close():
            await self._socket.close()
            await self._session.close()
        if self._loop.is_running():
            self._run(close())
            self._loop.call_soon_threadsafe(self._loop.stop)
