# SPDX-License-Identifier: GPL-3.0-or-later
"""The part of run.py that runs in the container: installs the project, then
runs the tests that are named on the command line."""

import subprocess
import sys
import unittest

from .places import BUILD, STAGE


def main():
    if subprocess.run(["cmake", "--install", BUILD, "--prefix", STAGE], stdout=subprocess.DEVNULL).returncode:
        sys.exit(f"{BUILD} cannot be installed. Has it been built?")
    result = unittest.TextTestRunner(verbosity=2).run(unittest.defaultTestLoader.loadTestsFromNames(sys.argv[1:]))
    if not result.wasSuccessful():
        return 1
    return 77 if len(result.skipped) == result.testsRun else 0


if __name__ == "__main__":
    sys.exit(main())
