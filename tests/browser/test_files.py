#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Checks what in the extension's files has to fit together.

    test_files.py PROJECT_VERSION BUILT_EXTENSION [UNITTEST_ARGUMENT...]
"""

import base64
import hashlib
import json
import pathlib
import re
import sys
import unittest

from PIL import Image

SOURCE = pathlib.Path(__file__).resolve().parents[2] / "src/browser"
EXTENSION = SOURCE / "extension"
MANIFEST = json.loads((EXTENSION / "manifest.json").read_text())
PROJECT_VERSION = BUILT = None  # from the command line


def texts(language):
    messages = json.loads((EXTENSION / "_locales" / language / "messages.json").read_text())
    return {key: message["message"] for key, message in messages.items()}


class Files(unittest.TestCase):
    def test_id_follows_from_key(self):
        digest = hashlib.sha256(base64.b64decode(MANIFEST["key"])).hexdigest()[:32]
        extension_id = "".join(chr(ord("a") + int(digit, 16)) for digit in digest)
        self.assertIn(f'#define VTOKEN_EXTENSION_ID "{extension_id}"\n', (SOURCE / "host/extension_id.h").read_text())

    def test_version(self):
        self.assertEqual(MANIFEST["version"], PROJECT_VERSION)
        # With another one, the extension would restart itself forever.
        self.assertIn(f"\nconst VERSION = '{PROJECT_VERSION}';\n", (EXTENSION / "worker.js").read_text())

    def test_built_extension(self):
        manifest = json.loads((BUILT / "manifest.json").read_text())
        version = manifest["version"]
        self.assertRegex(version, rf"^{re.escape(PROJECT_VERSION)}\.[1-9]\d{{0,4}}$")
        self.assertLessEqual(int(version.rpartition(".")[2]), 65535)
        self.assertEqual(manifest, MANIFEST | {"version": version, "version_name": PROJECT_VERSION})
        worker = (EXTENSION / "worker.js").read_text()
        self.assertEqual((BUILT / "worker.js").read_text(),
                         worker.replace(f"VERSION = '{PROJECT_VERSION}'", f"VERSION = '{version}'"))
        files = {path.relative_to(EXTENSION) for path in EXTENSION.rglob("*") if path.is_file()}
        self.assertEqual({path.relative_to(BUILT) for path in BUILT.rglob("*") if path.is_file()}, files)
        for file in files - {pathlib.Path("manifest.json"), pathlib.Path("worker.js")}:
            self.assertEqual((BUILT / file).read_bytes(), (EXTENSION / file).read_bytes(), file)

    def test_languages(self):
        languages = sorted(path.name for path in (EXTENSION / "_locales").iterdir())
        self.assertEqual(languages, ["en", "fr", "ro", "sq"])
        for language in languages:
            with self.subTest(language):
                translated = texts(language)
                self.assertEqual(translated.keys(), texts("en").keys())
                self.assertLessEqual(len(translated["description"]), 132)  # the browser refuses more
                # Romanian has a comma below these letters. The cedilla is a common mistake.
                self.assertNotRegex("".join(translated.values()), "[şţŞŢ]")
                # This one tells the user which menu entry to choose.
                self.assertIn(translated["sign_pdf"], translated["problem_several"])

    def test_every_problem_has_a_text(self):
        from_host = set(re.findall(r'constexpr auto k\w+ = "([a-z-]+)"_L1;', (SOURCE / "host/conversation.cpp").read_text()))
        self.assertIn("too-large", from_host)
        ours = {"no-access", "several", "not-again", "link", "no-host"}
        # A bad message would be a mistake of ours, not something to explain.
        for code in (from_host | ours) - {"bad-message"}:
            with self.subTest(code):
                self.assertIn("problem_" + code.replace("-", "_"), texts("en"))

    def test_icons(self):
        for size, name in MANIFEST["icons"].items():
            with self.subTest(name), Image.open(EXTENSION / name) as image:
                self.assertEqual(image.size, (int(size), int(size)))


if __name__ == "__main__":
    PROJECT_VERSION = sys.argv.pop(1)
    BUILT = pathlib.Path(sys.argv.pop(1))
    unittest.main(verbosity=2)
