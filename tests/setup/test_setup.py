#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""vtoken-setup against real NSS databases in throwaway homes.

Expects in the environment
    VTOKEN_SETUP        the program to test
    VTOKEN_TEST_MODULE  any PKCS#11 library that loads, to stand in for ours
"""

import contextlib
import json
import os
import pathlib
import resource
import shutil
import sqlite3
import unittest

from gi.repository import GLib

from throwaway_home import ThrowawayHome

MODULE_NAME = "Paperless vToken (Linux)"
EXTENSION_ID = "lmkckeapgjbhggolkmhbdhgipiglpbge"
MANIFEST = "NativeMessagingHosts/local.vtoken.sign.json"

# One modutil below crashes on purpose. That is no news for whoever collects the
# system's crash reports; 1 is the kernel's special value for "never".
resource.setrlimit(resource.RLIMIT_CORE, (1, 1))


class SetupTest(unittest.TestCase):
    def setUp(self):
        self.home = ThrowawayHome()
        self.addCleanup(self.home.cleanup)
        self.prefix = self.home.path / ".local"
        self.module = self.prefix / "lib/vtoken/libvtoken-pkcs11.so"
        self.host = self.prefix / "lib/vtoken/vtoken-browser-host"
        self.module.parent.mkdir(parents=True)
        (self.prefix / "bin").mkdir()
        shutil.copy(os.environ["VTOKEN_SETUP"], self.prefix / "bin/vtoken-setup")
        shutil.copy(os.environ["VTOKEN_TEST_MODULE"], self.module)
        self.home.write(self.prefix / "bin/vtoken", "#!/bin/sh\n", 0o755)
        self.home.write(self.host, "#!/bin/sh\n", 0o755)
        self.legacy = self.home.path / ".pki/nssdb"
        self.current = self.home.data / "pki/nssdb"

    # Helpers

    def setup(self, *arguments):
        return self.home.run(self.prefix / "bin/vtoken-setup", *arguments)

    def succeed(self, *arguments):
        result = self.setup(*arguments)
        self.assertEqual((result.returncode, result.stderr), (0, ""), result.stdout)
        return result.stdout

    def fail_with(self, reason, *arguments):
        """Runs the command, which has to fail, say why and leave everything as it was."""
        before = self.home.snapshot()
        result = self.setup(*arguments)
        self.assertEqual(result.returncode, 1, result.stdout)
        self.assertIn(reason, result.stderr)
        self.assertEqual(self.home.changes_since(before), set())

    def status(self):
        return json.loads(self.succeed("status", "--json"))

    def targets(self):
        return {target["id"]: target for target in self.status()["targets"]}

    def assertState(self, target, *, connected=False, outdated=False):
        found = self.targets()[target]
        self.assertEqual((found["connected"], found["outdated"]), (connected, outdated))

    def make_database(self, directory, extra=""):
        directory.mkdir(parents=True)
        result = self.home.run("modutil", "-force", "-dbdir", f"sql:{directory}", "-create")
        self.assertEqual(result.returncode, 0, result.stderr)
        with open(directory / "pkcs11.txt", "a") as modules:
            modules.write(extra)
        return directory / "pkcs11.txt"

    def loaded_modules(self, directory):
        """Name and library of the modules that NSS itself finds in the database and can load."""
        listing = self.home.run("modutil", "-force", "-dbdir", f"sql:{directory}", "-list").stdout
        modules = {}
        for block in listing.split("\n\n"):
            lines = [line.strip() for line in block.splitlines()]
            if "status: loaded" in lines and lines[0].split(".")[0].isdigit():
                library = [line.removeprefix("library name: ") for line in lines if line.startswith("library name: ")]
                modules[lines[0].split(". ", 1)[1]] = library[0] if library else None
        return modules

    def make_firefox(self, root, *profiles):
        """Each profile is (name, path as written to profiles.ini); the directories are created."""
        ini = "[Install4F96D1932A9F858E]\nDefault=whatever\nLocked=1\n\n"
        for number, (name, path) in enumerate(profiles):
            relative = int(not os.path.isabs(path))
            ini += f"[Profile{number}]\nName={name}\nIsRelative={relative}\nPath={path}\n\n"
            (root / path).mkdir(parents=True, exist_ok=True)
        ini += "[General]\nStartWithLastProfile=1\nVersion=2\n"
        self.home.write(root / "profiles.ini", ini)

    # Where the Chromium family keeps its certificates

    def test_without_a_database_the_current_location_is_created(self):
        self.assertEqual(self.targets()["chromium"]["paths"], [str(self.current)])
        self.assertFalse(self.current.exists(), "asking for the status must not create anything")
        self.succeed("connect", "chromium")
        self.assertState("chromium", connected=True)
        self.assertEqual(self.loaded_modules(self.current)[MODULE_NAME], str(self.module))
        self.assertFalse(self.legacy.exists())
        self.assertEqual({path.stat().st_mode & 0o077 for path in [self.current, *self.current.iterdir()]}, {0},
                         "others can read the database")

    def test_only_the_legacy_database(self):
        self.make_database(self.legacy)
        self.succeed("connect", "chromium")
        self.assertEqual(self.targets()["chromium"]["paths"], [str(self.legacy)])
        self.assertEqual(self.loaded_modules(self.legacy)[MODULE_NAME], str(self.module))
        self.assertFalse(self.current.exists())

    def test_legacy_directory_without_a_database(self):
        self.legacy.mkdir(parents=True)
        self.succeed("connect", "chromium")
        self.assertEqual(self.loaded_modules(self.legacy)[MODULE_NAME], str(self.module))

    def test_both_databases(self):
        self.make_database(self.current)
        self.succeed("connect", "chromium")
        # Browsers prefer the legacy location as soon as it exists.
        self.make_database(self.legacy)
        self.assertState("chromium", connected=False)
        self.succeed("connect", "chromium")
        self.assertState("chromium", connected=True)
        for database in (self.legacy, self.current):
            self.assertIn(MODULE_NAME, self.loaded_modules(database))
        self.succeed("disconnect", "chromium")
        for database in (self.legacy, self.current):
            self.assertNotIn(MODULE_NAME, self.loaded_modules(database))

    # Editing the module list

    def test_connect_and_disconnect_repeatedly(self):
        modules = self.make_database(self.legacy)
        original = modules.read_text()
        backup = self.legacy / "pkcs11.txt.before-vtoken"
        for _ in range(2):
            for _ in range(2):
                self.succeed("connect", "chromium")
                self.assertEqual(modules.read_text(), f"{original}library={self.module}\nname={MODULE_NAME}\n\n")
                self.assertEqual(backup.read_text(), original)
                self.assertEqual(modules.stat().st_mode & 0o777, 0o600)
            for _ in range(2):
                self.succeed("disconnect", "chromium")
                self.assertEqual(modules.read_text(), original)

    def test_other_modules_survive(self):
        """"modutil -add" on this database would delete the last three."""
        others = ("# card reader\nlibrary=/usr/lib/opensc.so\nname=OpenSC\nNSS=slotParams=(1={askpw=any})\n\n\n"
                  f"library={self.module}\nname=Added by hand\n\n"
                  f"library={self.module}.old\nname=An old copy\n\n"
                  f"library=/usr/lib/other.so\nname={MODULE_NAME} of somebody else")
        for ending in ("", "\n", "\n\n"):
            with self.subTest(ending=ending):
                modules = self.make_database(self.legacy, others + ending)
                original = modules.read_text()
                self.succeed("connect", "chromium")
                self.assertTrue(modules.read_text().startswith(original + "\n\n"[len(ending):]))
                self.assertLessEqual({"Added by hand", MODULE_NAME}, self.loaded_modules(self.legacy).keys())
                self.succeed("disconnect", "chromium")
                self.assertEqual(modules.read_text().rstrip("\n"), original.rstrip("\n"))
                shutil.rmtree(self.legacy)

    def test_block_shared_with_another_module_is_left_alone(self):
        glued = f"library=/usr/lib/other.so\nname=Other\nlibrary={self.module}\nname={MODULE_NAME}\n\n"
        modules = self.make_database(self.legacy, glued)
        self.succeed("disconnect", "chromium")
        self.assertIn(glued, modules.read_text())

    def test_outdated_entry(self):
        gone = f"library=/usr/lib/vtoken/libvtoken-pkcs11.so\nname={MODULE_NAME}\n\n"
        modules = self.make_database(self.legacy, gone)
        self.assertState("chromium", outdated=True)
        self.succeed("connect", "chromium")
        self.assertState("chromium", connected=True)
        self.assertEqual(modules.read_text().count(f"name={MODULE_NAME}\n"), 1)
        self.assertEqual(self.loaded_modules(self.legacy)[MODULE_NAME], str(self.module))

    def test_backup_stays_the_one_from_before_the_first_change(self):
        modules = self.make_database(self.legacy)
        original = modules.read_text()
        self.succeed("connect", "chromium")
        modules.write_text(modules.read_text().replace(str(self.module), "/usr/lib/vtoken/libvtoken-pkcs11.so"))
        self.succeed("connect", "chromium")
        self.assertEqual((self.legacy / "pkcs11.txt.before-vtoken").read_text(), original)

    def test_disconnect_removes_an_outdated_entry(self):
        modules = self.make_database(self.legacy)
        original = modules.read_text()
        modules.write_text(original + f"library=/usr/lib/vtoken/libvtoken-pkcs11.so\nname={MODULE_NAME}\n\n")
        self.succeed("disconnect", "chromium")
        self.assertEqual(modules.read_text(), original)

    def test_same_file_by_another_path_is_not_outdated(self):
        (self.home.path / "link").symlink_to(self.prefix)
        self.make_database(self.legacy, f"library={self.home.path}/link/lib/vtoken/{self.module.name}\n"
                                        f"name={MODULE_NAME}\n\n")
        self.assertState("chromium", connected=True)

    def test_symbolic_link_stays_a_link(self):
        modules = self.make_database(self.legacy)
        dotfiles = self.home.path / "pkcs11-from-dotfiles.txt"
        modules.rename(dotfiles)
        modules.symlink_to(dotfiles)
        self.succeed("connect", "chromium")
        self.assertTrue(modules.is_symlink())
        self.assertIn(MODULE_NAME, dotfiles.read_text())

    def test_database_in_use(self):
        """A running browser may hold locks on the databases."""
        self.make_database(self.legacy)
        with contextlib.ExitStack() as cleanup:
            for name in ("cert9.db", "key4.db"):
                database = cleanup.enter_context(contextlib.closing(
                    sqlite3.connect(self.legacy / name, isolation_level=None)))
                database.execute("BEGIN EXCLUSIVE")
            self.succeed("connect", "chromium")
            self.assertState("chromium", connected=True)

    # Failures

    def test_module_that_cannot_be_loaded(self):
        self.module.write_text("not a library")
        self.make_database(self.legacy)
        self.fail_with(str(self.module), "connect", "chromium")
        # Nor may it cost the user an entry for another installation.
        shutil.rmtree(self.legacy)
        self.make_database(self.legacy, f"library=/usr/lib/other/libvtoken-pkcs11.so\nname={MODULE_NAME}\n\n")
        self.fail_with(str(self.module), "connect", "chromium")
        self.module.unlink()
        self.assertFalse(self.status()["moduleExists"])
        self.fail_with(str(self.module), "connect", "chromium")
        self.succeed("disconnect", "chromium")

    def test_read_only_database(self):
        modules = self.make_database(self.legacy)
        cases = {"file": (modules, 0o400), "directory": (self.legacy, 0o500)}
        for action in ("connect", "disconnect"):
            for name, (path, mode) in cases.items():
                with self.subTest(action=action, read_only=name):
                    writable = path.stat().st_mode
                    path.chmod(mode)
                    self.fail_with(str(modules), action, "chromium")
                    path.chmod(writable)
            self.succeed("connect", "chromium")

    def test_unreadable_database(self):
        modules = self.make_database(self.legacy)
        modules.chmod(0)
        result = self.setup("status", "--json")
        self.assertEqual(result.returncode, 0)
        self.assertIn(f"Cannot read {modules}: Permission denied", result.stderr)
        self.assertFalse(json.loads(result.stdout)["targets"][0]["connected"])
        modules.chmod(0o600)

    def test_one_failure_does_not_stop_the_rest(self):
        self.make_database(self.legacy)
        self.make_database(self.current)
        self.make_firefox(self.home.path / ".mozilla/firefox", ("default", "a.default"))
        self.legacy.chmod(0o500)
        result = self.setup("connect", "--all")
        self.assertEqual(result.returncode, 1)
        self.assertIn(str(self.legacy), result.stderr)
        self.assertNotIn(str(self.current), result.stderr)
        self.assertIn(MODULE_NAME, self.loaded_modules(self.current))
        self.assertState("firefox:a.default", connected=True)

    def test_modutil_missing(self):
        self.make_database(self.legacy)
        self.home.env["PATH"] = "/nonexistent"
        self.fail_with("nss (Arch)", "connect", "chromium")
        self.succeed("disconnect", "chromium")

    def test_modutil_that_crashes_or_lies(self):
        self.make_database(self.legacy)
        fake = self.home.path / "fake/modutil"
        self.home.env["PATH"] = f"{fake.parent}:{self.home.env['PATH']}"
        # The second is what the real one does on a full disk. Its arguments start with -force -dbdir sql:DIRECTORY.
        for reason, script in {"crashed": "kill -SEGV $$", "disk full": ': > "${3#sql:}/pkcs11.txt"'}.items():
            with self.subTest(script=script):
                self.home.write(fake, f"#!/bin/sh\n{script}\n", 0o755)
                self.fail_with(reason, "connect", "chromium")

    # Firefox

    def test_firefox_profiles_in_both_locations(self):
        old, new = self.home.path / ".mozilla/firefox", self.home.config / "mozilla/firefox"
        elsewhere = self.home.path / "Profiles/for work"
        self.make_firefox(old, ("default-release", "a1b2c3d4.default-release"), ('Work, "private"', str(elsewhere)))
        self.make_firefox(new, ("default-release", "a1b2c3d4.default-release"), ("dev", "Profiles/x1.dev"),
                          ("deleted", "x2.deleted"))
        (new / "x2.deleted").rmdir()
        profiles = {id: (target["name"], target["paths"]) for id, target in self.targets().items() if id != "chromium"}
        self.assertEqual(profiles, {
            "firefox:a1b2c3d4.default-release": ("Firefox (default-release)", [f"{old}/a1b2c3d4.default-release"]),
            "firefox:for work": ('Firefox (Work, "private")', [str(elsewhere)]),
            f"firefox:{new}/a1b2c3d4.default-release":
                ("Firefox (default-release)", [f"{new}/a1b2c3d4.default-release"]),
            "firefox:x1.dev": ("Firefox (dev)", [f"{new}/Profiles/x1.dev"]),
        })

    def test_only_the_named_profile_is_touched(self):
        firefox = self.home.path / ".mozilla/firefox"
        self.make_firefox(firefox, ("one", "a.one"), ("two", "b.two"))
        before = self.home.snapshot()
        self.succeed("connect", "firefox:b.two")
        changed = self.home.changes_since(before)
        self.assertEqual({path.name for path in changed},
                         {"cert9.db", "key4.db", "pkcs11.txt", "pkcs11.txt.before-vtoken"})
        self.assertEqual({path.parent for path in changed}, {firefox / "b.two"})
        self.assertEqual(self.loaded_modules(firefox / "b.two")[MODULE_NAME], str(self.module))

    def test_location_that_links_to_the_other_is_listed_once(self):
        new = self.home.config / "mozilla/firefox"
        self.make_firefox(new, ("default", "a.default"))
        (self.home.path / ".mozilla").symlink_to(new.parent)
        self.assertEqual(self.targets().keys(), {"chromium", "firefox:a.default"})

    # The extension's native messaging host

    def test_extension(self):
        self.assertNotIn("extension", self.targets())
        browsers = [self.home.config / name for name in ("BraveSoftware/Brave-Browser", "vivaldi")]
        for browser in browsers:
            browser.mkdir(parents=True)
        foreign = self.home.write(browsers[0] / "NativeMessagingHosts/org.other.json", "{}")
        extension = self.targets()["extension"]
        self.assertEqual(extension, {
            "id": "extension", "name": "Brave, Vivaldi", "kind": "extension",
            "paths": [str(browser / MANIFEST) for browser in browsers], "connected": False, "outdated": False,
            "folder": str(self.prefix / "share/vtoken/extension"),
        })
        answer = self.succeed("connect", "extension")
        self.assertIn("PDF signing button in Brave, Vivaldi: connected", answer)
        self.assertIn(extension["folder"], answer)
        self.assertState("extension", connected=True)
        for browser in browsers:
            self.assertEqual(json.loads((browser / MANIFEST).read_text()), {
                "name": "local.vtoken.sign", "description": "Signs PDF files with vTOKEN", "type": "stdio",
                "path": str(self.host), "allowed_origins": [f"chrome-extension://{EXTENSION_ID}/"],
            })
        self.succeed("disconnect", "extension")
        self.assertFalse(any((browser / MANIFEST).exists() for browser in browsers))
        self.assertTrue(foreign.exists())

    def test_outdated_manifest(self):
        other_installation = {"name": "local.vtoken.sign", "path": "/usr/lib/vtoken/vtoken-browser-host"}
        for content in ("not JSON", json.dumps(other_installation)):
            with self.subTest(content=content):
                self.home.write(self.home.config / "chromium" / MANIFEST, content)
                self.assertState("extension", outdated=True)
                self.succeed("connect", "extension")
                self.assertState("extension", connected=True)

    def test_missing_host_is_not_registered(self):
        (self.home.config / "chromium").mkdir()
        self.host.unlink()
        self.fail_with(str(self.host), "connect", "extension")

    # Start at login

    def test_autostart(self):
        entry = self.home.config / "autostart/vtoken.desktop"
        for _ in range(2):
            self.succeed("autostart", "on")
            self.assertTrue(self.status()["autostart"])
            file = GLib.KeyFile()
            file.load_from_file(str(entry), GLib.KeyFileFlags.NONE)
            command = GLib.shell_parse_argv(file.get_string("Desktop Entry", "Exec"))[1]
            self.assertEqual(command, [str(self.prefix / "bin/vtoken"), "--background"])
        for change in ((str(self.prefix), "/usr"), ("Type=", "Hidden=true\nType=")):
            with self.subTest(change=change):
                text = entry.read_text()
                entry.write_text(text.replace(*change))
                self.assertFalse(self.status()["autostart"])
                entry.write_text(text)
        for _ in range(2):
            self.succeed("autostart", "off")
            self.assertFalse(self.status()["autostart"])
            self.assertFalse(entry.exists())

    def test_autostart_without_the_program(self):
        (self.prefix / "bin/vtoken").unlink()
        self.fail_with("bin/vtoken is missing", "autostart", "on")

    # The command line

    def test_status_describes_the_installation(self):
        status = self.status()
        self.assertEqual(status.keys(), {"module", "moduleExists", "autostart", "targets"})
        self.assertEqual((status["module"], status["moduleExists"], status["autostart"]),
                         (str(self.module), True, False))
        self.assertEqual(status["targets"], [{
            "id": "chromium", "name": "Brave, Chromium", "kind": "nss", "paths": [str(self.current)],
            "connected": False, "outdated": False,
        }])
        self.assertIn("Brave, Chromium: not connected", self.succeed("status"))

    def test_wrong_usage(self):
        before = self.home.snapshot()
        for arguments in ([], ["install"], ["status", "--xml"], ["connect"], ["disconnect"], ["connect", "--every"],
                          ["connect", "--all", "chromium"], ["autostart"], ["autostart", "maybe"]):
            with self.subTest(arguments=arguments):
                result = self.setup(*arguments)
                self.assertEqual((result.returncode, result.stdout), (2, ""))
                self.assertIn("Usage:", result.stderr)
        self.assertEqual(self.home.changes_since(before), set())

    def test_unknown_id_changes_nothing(self):
        self.fail_with("firefox:gone", "connect", "chromium", "firefox:gone")


if __name__ == "__main__":
    unittest.main(verbosity=2)
