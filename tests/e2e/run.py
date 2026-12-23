#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the end-to-end tests with the real browsers, see README.md.

    run.py --build DIR [--out DIR] [TEST...]

DIR is a finished CMake build directory. TEST is a test file, class or method,
such as test_module or test_module.BraveTest.test_login; without one, all tests
run. Logs and screenshots go to --out, by default DIR/tests/e2e/out. The exit
status is 77 if every test was skipped.
"""

import argparse
import pathlib
import sys

from bench import container

HERE = pathlib.Path(__file__).resolve().parent


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--build", type=pathlib.Path, required=True)
    parser.add_argument("--out", type=pathlib.Path)
    parser.add_argument("tests", nargs="*", metavar="TEST")
    args = parser.parse_args()
    build = args.build.resolve()
    if not (build / "CMakeCache.txt").exists():
        parser.error(f"{build} is not a CMake build directory")
    out = (args.out or build / "tests/e2e/out").resolve()
    out.mkdir(parents=True, exist_ok=True)
    tests = args.tests or sorted(path.stem for path in HERE.glob("test_*.py"))
    return container.run([sys.executable, "-B", "-m", "bench.inside", *tests],
                         source=HERE.parents[1], build=build, out=out, start_in=HERE)


if __name__ == "__main__":
    sys.exit(main())
