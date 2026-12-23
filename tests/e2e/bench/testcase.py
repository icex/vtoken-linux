# SPDX-License-Identifier: GPL-3.0-or-later
"""What the tests have in common."""

import concurrent.futures
import shutil
import tempfile
import unittest

from .home import Home
from .places import BUILD, MODULE, OUT


class BenchTest(unittest.TestCase):
    """Every test has a home of its own and a directory for logs, named after the test."""

    def setUp(self):
        self.logs = OUT / self.id()
        shutil.rmtree(self.logs, ignore_errors=True)
        self.logs.mkdir()
        self._threads = concurrent.futures.ThreadPoolExecutor()
        self.addCleanup(self._threads.shutdown)
        directory = tempfile.mkdtemp(dir="/tmp")
        self.addCleanup(shutil.rmtree, directory, ignore_errors=True)
        self.home = Home(directory, self.logs)
        self.addCleanup(self.home.close)

    def require(self, *files):
        """Skips the test if a program or library that it needs is not there."""
        for file in files:
            if not file.exists():
                self.skipTest(f"{file} is missing")

    def require_module(self):
        """Skips the test if there is no module that a browser can load."""
        self.require(MODULE)
        if "VTOKEN_SANITIZE:BOOL=ON" in (BUILD / "CMakeCache.txt").read_text():
            self.skipTest("a browser cannot load a module that was built with VTOKEN_SANITIZE")

    def in_background(self, function, *arguments, **options):
        """Calls a function that takes its time, such as opening a page that
        waits for a code. The result() of what this returns waits for the end."""
        return self._threads.submit(function, *arguments, **options)
