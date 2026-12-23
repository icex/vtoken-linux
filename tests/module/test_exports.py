#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""What the module shows to the program that loads it, and what it needs.

    test_exports.py NM READELF MODULE
"""

import re
import subprocess
import sys
import unittest

NM, READELF, MODULE = sys.argv[1:4]

# A guest in a browser must not print, end the process, start another one or
# change how signals are handled. getenv is not for set-uid programs.
UNWELCOME = set("""
    printf fprintf vprintf vfprintf puts fputs putchar putc fputc fwrite write perror syslog
    exit _exit abort raise kill __assert_fail fork vfork system popen execve execvp posix_spawn posix_spawnp
    signal sigaction sigprocmask pthread_sigmask getenv setenv setlocale
""".split())


def output(*command):
    return subprocess.run(command, check=True, capture_output=True, text=True).stdout


def symbols(kind):
    """The dynamic symbols of that kind, without version and FORTIFY's suffix."""
    names = (line.split()[0].split("@")[0] for line in output(NM, "-D", "-P", kind, MODULE).splitlines())
    return {re.sub("^__(.*)_chk$", r"\1", name) for name in names}


class ExportsTest(unittest.TestCase):
    def test_exports_nothing_else(self):
        self.assertEqual(symbols("--defined-only"),
                         {"C_GetFunctionList", "vtoken_set_document", "vtoken_cancel_pending"})

    def test_needs_only_the_c_library(self):
        needed = set(re.findall(r"\(NEEDED\).*\[(.*)\]", output(READELF, "-d", MODULE)))
        self.assertLessEqual(needed, {"libc.so.6", "libpthread.so.0"})

    def test_behaves_like_a_guest(self):
        self.assertIn("connect", symbols("--undefined-only"))
        self.assertEqual(symbols("--undefined-only") & UNWELCOME, set())


if __name__ == "__main__":
    unittest.main(argv=sys.argv[:1], verbosity=2)
