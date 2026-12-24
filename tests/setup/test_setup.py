#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""vtoken-setup against real NSS databases in throwaway homes.

Expects in the environment
    VTOKEN_SETUP        the program to test
    VTOKEN_TEST_MODULE  any PKCS#11 library that loads, to stand in for ours
    VTOKEN_HEADLESS     the core of the app; without it, one test is skipped
"""

import contextlib
import itertools
import json
import os
import pathlib
import resource
import shutil
import socket
import sqlite3
import struct
import subprocess
import unicodedata
import unittest

from gi.repository import GLib

from throwaway_home import ThrowawayHome

SOURCE = pathlib.Path(__file__).resolve().parents[2]
MODULE_NAME = "Paperless vToken (Linux)"

# One modutil below crashes on purpose. That is no news for whoever collects the
# system's crash reports; 1 is the kernel's special value for "never".
resource.setrlimit(resource.RLIMIT_CORE, (1, 1))


class SetupTest(unittest.TestCase):
    def setUp(self):
        self.home = ThrowawayHome()
        self.addCleanup(self.home.cleanup)
        self.prefix = self.home.path / ".local"
        self.module = self.install(self.prefix)
        self.legacy = self.home.path / ".pki/nssdb"
        self.current = self.home.data / "pki/nssdb"

    # Helpers

    def install(self, prefix):
        """vtoken-setup and what it expects next to it. Returns the path of the module."""
        module = prefix / "lib/vtoken/libvtoken-pkcs11.so"
        module.parent.mkdir(parents=True)
        (prefix / "bin").mkdir()
        shutil.copy(os.environ["VTOKEN_SETUP"], prefix / "bin/vtoken-setup")
        shutil.copy(os.environ["VTOKEN_TEST_MODULE"], module)
        self.home.write(prefix / "bin/vtoken", "#!/bin/sh\n", 0o755)
        return module

    def setup(self, *arguments):
        return self.home.run(self.prefix / "bin/vtoken-setup", *arguments)

    def make_new_version(self):
        """Another file that can be loaded as well: what follows the last section is ignored."""
        self.module.write_bytes(self.module.read_bytes() + b"new")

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

    def targets_despite(self, complaint):
        """The same if something is wrong."""
        result = self.setup("status", "--json")
        self.assertEqual((result.returncode, result.stderr), (0, complaint))
        return {target["id"]: target for target in json.loads(result.stdout)["targets"]}

    def assertState(self, target, *, connected=False, outdated=False, incomplete=False):
        found = self.targets()[target]
        self.assertEqual((found["connected"], found["outdated"], found["incomplete"]),
                         (connected, outdated, incomplete))

    def make_database(self, directory, extra="", line_end="\n"):
        directory.mkdir(parents=True)
        result = self.home.run("modutil", "-force", "-dbdir", f"sql:{directory}", "-create")
        self.assertEqual(result.returncode, 0, result.stderr)
        modules = directory / "pkcs11.txt"
        modules.write_text(modules.read_text() + extra, newline=line_end)
        return modules

    def listed_modules(self, directory):
        """Name, library and status of the modules that NSS itself finds in the database, besides its own."""
        listing = self.home.run("modutil", "-force", "-dbdir", f"sql:{directory}", "-list").stdout
        modules = []
        for block in listing.split("\n\n"):
            lines = [line.strip() for line in block.splitlines()]
            if lines and lines[0].split(".")[0].isdigit():
                values = dict(line.split(": ", 1) for line in lines if ": " in line)
                modules.append((lines[0].split(". ", 1)[1], values.get("library name"), values["status"]))
        return modules

    def loaded_modules(self, directory):
        """Name and library of those that it can load."""
        return {name: library for name, library, status in self.listed_modules(directory) if status == "loaded"}

    def make_firefox(self, root, *used, unused=()):
        """Makes a profiles.ini with these paths, and the profiles as Firefox leaves them."""
        ini = "[Install4F96D1932A9F858E]\nDefault=whatever\nLocked=1\n\n"
        for number, path in enumerate([*used, *unused]):
            relative = int(not os.path.isabs(path))
            ini += f"[Profile{number}]\nName=default\nIsRelative={relative}\nPath={path}\n\n"
        ini += "[General]\nStartWithLastProfile=1\nVersion=2\n"
        self.home.write(root / "profiles.ini", ini)
        for path in used:
            self.make_database(root / path)
        for path in unused:
            self.home.write(root / path / "times.json", "{}")

    def run_chromium(self, folder):
        """Leaves behind what a browser based on Chromium does when it runs for the first time."""
        self.home.write(self.home.config / folder / "Local State", "{}")

    def run_flatpak(self, name):
        """The same for a browser from Flatpak."""
        (self.home.path / ".var/app" / name / "cache").mkdir(parents=True)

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
        for line_end, ending in itertools.product(("\n", "\r\n"), ("", "\n", "\n\n")):
            with self.subTest(line_end=line_end, ending=ending):
                shutil.rmtree(self.legacy, ignore_errors=True)
                modules = self.make_database(self.legacy, others + ending, line_end)
                original = modules.read_bytes()
                listed = self.listed_modules(self.legacy)
                self.assertIn(("Added by hand", str(self.module), "loaded"), listed)
                self.succeed("connect", "chromium")
                self.assertCountEqual(self.listed_modules(self.legacy),
                                      [*listed, (MODULE_NAME, str(self.module), "loaded")])
                self.succeed("disconnect", "chromium")
                self.assertCountEqual(self.listed_modules(self.legacy), listed)
                self.assertEqual(modules.read_bytes().rstrip(b"\n"), original.rstrip(b"\n"))

    def test_own_entry_counts_if_nss_reads_it(self):
        """NSS accepts CR LF, but ignores the last entry if the last line has no end."""
        entry = f"library={self.module}\nname={MODULE_NAME}"
        for line_end, ending in itertools.product(("\n", "\r\n"), ("", "\n", "\n\n")):
            with self.subTest(line_end=line_end, ending=ending):
                shutil.rmtree(self.legacy, ignore_errors=True)
                modules = self.make_database(self.legacy, entry + ending, line_end)
                ours = [(MODULE_NAME, str(self.module), "loaded")]
                self.assertEqual(self.listed_modules(self.legacy), ours if ending else [])
                self.assertState("chromium", connected=ending != "")
                self.succeed("connect", "chromium")
                self.assertState("chromium", connected=True)
                self.assertEqual(self.listed_modules(self.legacy), ours)
                self.succeed("disconnect", "chromium")
                self.assertNotIn(MODULE_NAME, modules.read_text())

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
        for prepare in (lambda: None, lambda: self.run_flatpak("com.brave.Browser")):
            prepare()
            result = self.setup("status", "--json")
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn(f"Cannot read {modules}: Permission denied", result.stderr)
            self.assertFalse(json.loads(result.stdout)["targets"][0]["connected"])
        modules.chmod(0o600)

    def test_one_failure_does_not_stop_the_rest(self):
        self.make_database(self.current)
        firefox = self.home.path / ".mozilla/firefox"
        self.make_firefox(firefox, "a.one", "b.two", "c.three")
        (firefox / "b.two").chmod(0o500)
        result = self.setup("connect", "--all")
        self.assertEqual(result.returncode, 1)
        self.assertRegex(result.stderr, r"\AFirefox: .*/b\.two/pkcs11\.txt.*\n\Z")
        self.assertState("firefox", connected=False)
        self.assertState("chromium", connected=True)
        (firefox / "b.two").chmod(0o700)
        for profile, connected in {"a.one": True, "b.two": False, "c.three": True}.items():
            self.assertEqual(MODULE_NAME in self.loaded_modules(firefox / profile), connected, profile)

    def test_broken_file_of_one_browser(self):
        """The user hears about it, and everything else works."""
        self.run_chromium("chromium")
        self.make_chromium_snap()
        for id, name, folder in (("firefox", "Firefox", self.home.path / ".mozilla/firefox"),
                                 ("firefox-snap", "Firefox (Snap)", self.make_firefox_snap() / ".mozilla/firefox")):
            self.make_firefox(folder, "a1.default")
            for broken in (folder / "profiles.ini", folder / "a1.default/pkcs11.txt"):
                with self.subTest(id=id, broken=broken.name):
                    broken.chmod(0)
                    reason = f"Cannot read {broken}: Permission denied\n"
                    others = self.targets_despite(f"{name}: {reason}").keys() - {id}
                    self.assertLess({"chromium", "chromium-snap"}, others | {id})

                    result = self.setup("connect", "--all")
                    self.assertEqual((result.returncode, result.stderr), (1, f"{name}: {reason}"))
                    found = self.targets_despite(f"{name}: {reason}")
                    self.assertEqual({other for other in found if found[other]["connected"]}, others)
                    self.succeed("disconnect", "chromium")
                    self.succeed("connect", "chromium")
                    self.succeed("update")

                    result = self.setup("disconnect", "--all")
                    if id == "firefox":
                        self.assertEqual((result.returncode, result.stderr), (1, f"{name}: {reason}"))
                    else:  # it has lost its access to the app, and only its own files can say something else
                        self.assertEqual((result.returncode, result.stderr),
                                         (3, f"{name}: disconnected, but something may be left in its folder: "
                                             f"{reason}"))
                    found = self.targets_despite(f"{name}: {reason}")
                    self.assertEqual({other for other in found if found[other]["connected"]}, set())
                    broken.chmod(0o600)
                    self.succeed("disconnect", "--all")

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

    def test_firefox_means_all_profiles_that_it_has_used(self):
        old, new = self.home.path / ".mozilla/firefox", self.home.config / "mozilla/firefox"
        elsewhere = self.home.path / 'Profiles/for work, "private"'
        self.make_firefox(old, "a1.default-release", str(elsewhere))
        self.make_firefox(new, "a1.default-release", "Profiles/b2.dev", "c3.deleted", unused=["d4.default"])
        shutil.rmtree(new / "c3.deleted")
        # Made in Firefox's own profile menu: profiles.ini does not name them.
        # The second has not been opened yet.
        self.make_database(new / "e5.Profile 1")
        self.home.write(new / "f6.Profile 2/prefs.js", "")
        used = [old / "a1.default-release", elsewhere, new / "a1.default-release", new / "Profiles/b2.dev",
                new / "e5.Profile 1"]

        firefox = self.targets()["firefox"]
        self.assertEqual(firefox["name"], "Firefox")
        self.assertCountEqual(firefox["paths"], map(str, used))
        before = self.home.snapshot()
        self.succeed("connect", "firefox")
        self.assertState("firefox", connected=True)
        self.assertEqual(self.home.changes_since(before),
                         {profile / file for profile in used for file in ("pkcs11.txt", "pkcs11.txt.before-vtoken")})
        for profile in used:
            self.assertEqual(self.loaded_modules(profile)[MODULE_NAME], str(self.module))
        self.succeed("disconnect", "firefox")
        for profile in used:
            self.assertNotIn(MODULE_NAME, self.loaded_modules(profile))

    def test_one_more_profile(self):
        firefox = self.home.path / ".mozilla/firefox"
        self.make_firefox(firefox, "a1.default-release")
        self.succeed("connect", "firefox")
        for extra in ("", f"library=/usr/lib/other/libvtoken-pkcs11.so\nname={MODULE_NAME}\n\n"):
            with self.subTest(extra=extra):
                shutil.rmtree(firefox / "e5.Profile 1", ignore_errors=True)
                self.make_database(firefox / "e5.Profile 1", extra)
                self.assertState("firefox", connected=False)
                self.succeed("connect", "firefox")
                self.assertState("firefox", connected=True)

    def test_firefox_without_a_used_profile(self):
        self.make_firefox(self.home.path / ".mozilla/firefox", unused=["d4.default"])
        self.assertEqual(self.targets().keys(), {"chromium"})

    def test_location_that_links_to_the_other_counts_once(self):
        new = self.home.config / "mozilla/firefox"
        self.make_firefox(new, "a1.default-release")
        (self.home.path / ".mozilla").symlink_to(new.parent)
        self.assertEqual(self.targets()["firefox"]["paths"], [str(new / "a1.default-release")])

    # Browsers from Snap, which get a copy of the module

    def make_firefox_snap(self, *used):
        """Returns its folder that stays the same after an update."""
        common = self.home.path / "snap/firefox/common"
        self.make_firefox(common / ".mozilla/firefox", *used)
        return common

    def make_chromium_snap(self, name="chromium"):
        snap = self.home.path / "snap" / name
        (snap / "3390").mkdir(parents=True)
        (snap / "current").symlink_to("3390")
        return snap

    def record(self, snap):
        """What the app goes by."""
        return self.home.data / "vtoken" / f"snap.{snap}"

    def test_firefox_from_snap(self):
        common = self.make_firefox_snap("a1.default", "b2.work")
        copy = common / "vtoken/libvtoken-pkcs11.so"
        target = self.targets()["firefox-snap"]
        profiles = [common / ".mozilla/firefox/a1.default", common / ".mozilla/firefox/b2.work"]
        self.assertEqual((target["name"], target["paths"]), ("Firefox (Snap)", [str(path) for path in profiles]))
        self.assertNotIn("firefox", self.targets())
        self.assertFalse(copy.exists(), "asking for the status must not create anything")

        for _ in range(2):
            self.succeed("connect", "firefox-snap")
            self.assertState("firefox-snap", connected=True)
            self.assertEqual(copy.read_bytes(), self.module.read_bytes())
            self.assertEqual({path.stat().st_mode & 0o077 for path in (self.record("firefox").parent,
                                                                       self.record("firefox"))}, {0})
            for profile in profiles:
                self.assertEqual(self.loaded_modules(profile)[MODULE_NAME], str(copy))
        for _ in range(2):
            self.succeed("disconnect", "firefox-snap")
            self.assertState("firefox-snap")
            self.assertFalse(copy.parent.exists())
            self.assertFalse(self.record("firefox").parent.exists())
            self.assertNotIn(MODULE_NAME, self.loaded_modules(profiles[0]))
        self.assertTrue(common.exists())

    def test_firefox_from_snap_that_has_not_run(self):
        (self.home.path / "snap/firefox/common").mkdir(parents=True)
        self.assertEqual(self.targets().keys(), {"chromium"})

    def test_chromium_from_snap(self):
        """Its home is in the folder of one version; an update makes a new one from it."""
        snap = self.home.path / "snap/chromium"
        (snap / "3390").mkdir(parents=True)
        self.assertEqual(self.targets(), {}, "without the link there would be a directory in its place")
        (snap / "current").symlink_to("3390")
        self.assertEqual(self.targets().keys(), {"chromium-snap"})
        self.succeed("connect", "--all")
        database = snap / "3390/.local/share/pki/nssdb"
        copy = snap / "common/vtoken/libvtoken-pkcs11.so"
        self.assertEqual(self.loaded_modules(database)[MODULE_NAME], str(copy))
        self.assertFalse(self.current.exists())

        shutil.copytree(snap / "3390", snap / "3391")
        (snap / "current").unlink()
        (snap / "current").symlink_to("3391")
        self.assertState("chromium-snap", connected=True)

        self.make_database(snap / "3391/.pki/nssdb")
        self.assertState("chromium-snap", incomplete=True)
        self.succeed("connect", "chromium-snap")
        self.assertEqual(self.loaded_modules(snap / "current/.pki/nssdb")[MODULE_NAME], str(copy))

    def test_chromium_from_snap_besides_another(self):
        (self.home.path / "snap/chromium/3390").mkdir(parents=True)
        (self.home.path / "snap/chromium/current").symlink_to("3390")
        self.run_chromium("BraveSoftware/Brave-Browser")
        self.assertEqual({id: target["name"] for id, target in self.targets().items()},
                         {"chromium": "Brave", "chromium-snap": "Chromium (Snap)"})
        self.succeed("connect", "--all")
        self.assertEqual(self.loaded_modules(self.current)[MODULE_NAME], str(self.module))

    def test_copies_follow_the_installed_version(self):
        common = self.make_firefox_snap("a1.default")
        copy = common / "vtoken/libvtoken-pkcs11.so"
        before = self.home.snapshot()
        self.assertEqual(self.succeed("update"), "")
        self.assertEqual(self.home.changes_since(before), set())

        self.succeed("connect", "firefox-snap")
        mapped = copy.stat().st_ino  # by a browser that is running
        self.make_new_version()
        before = self.home.snapshot()
        self.assertEqual(self.succeed("update"), "")
        self.assertEqual(self.home.changes_since(before), {copy})
        self.assertEqual(copy.read_bytes(), self.module.read_bytes())
        self.assertNotEqual(copy.stat().st_ino, mapped)
        self.assertState("firefox-snap", connected=True)

    def test_copy_that_cannot_be_updated(self):
        """The other browsers get theirs."""
        copies = {name: self.home.path / "snap" / snap / "common/vtoken/libvtoken-pkcs11.so"
                  for name, snap in {"Firefox (Snap)": "firefox", "Chromium (Snap)": "chromium"}.items()}
        self.make_firefox_snap("a1.default")
        self.make_chromium_snap()
        self.succeed("connect", "--all")
        for name, broken in copies.items():
            with self.subTest(broken=name):
                self.make_new_version()
                broken.chmod(0)
                result = self.setup("update")
                self.assertEqual((result.returncode, result.stderr),
                                 (1, f"{name}: Cannot read {broken}: Permission denied\n"))
                broken.chmod(0o600)
                self.assertEqual({copy for copy in copies.values() if copy.read_bytes() == self.module.read_bytes()},
                                 {*copies.values()} - {broken})

    def test_copy_that_is_gone(self):
        common = self.make_firefox_snap("a1.default")
        self.succeed("connect", "firefox-snap")
        shutil.rmtree(common / "vtoken")
        self.assertState("firefox-snap", incomplete=True)
        self.succeed("update")
        self.assertState("firefox-snap", incomplete=True)
        self.succeed("connect", "firefox-snap")
        self.assertState("firefox-snap", connected=True)

    def test_record_comes_last_and_goes_first(self):
        """The app must not serve a browser that is not quite connected."""
        profile = self.make_firefox_snap("a1.default", "b2.work") / ".mozilla/firefox/b2.work"
        profile.chmod(0o500)
        self.assertEqual(self.setup("connect", "firefox-snap").returncode, 1)
        self.assertFalse(self.record("firefox").exists())
        profile.chmod(0o700)
        self.succeed("connect", "firefox-snap")
        self.assertTrue(self.record("firefox").exists())
        profile.chmod(0o500)
        self.assertEqual(self.setup("disconnect", "firefox-snap").returncode, 3)
        self.assertFalse(self.record("firefox").exists())
        profile.chmod(0o700)

    def test_snap_that_connects_itself(self):
        """It can write everything else. An older vtoken-setup left just as much."""
        common = self.make_firefox_snap("a1.default")
        copy = common / "vtoken/libvtoken-pkcs11.so"
        self.succeed("connect", "firefox-snap")
        self.record("firefox").unlink()
        self.assertState("firefox-snap")
        self.assertIn("Firefox (Snap): not connected", self.succeed("status"))
        self.make_new_version()
        before = self.home.snapshot()
        self.succeed("update")
        self.assertEqual(self.home.changes_since(before), set())

        self.succeed("connect", "firefox-snap")
        self.assertState("firefox-snap", connected=True)
        self.assertEqual(copy.read_bytes(), self.module.read_bytes())
        self.record("firefox").unlink()
        self.succeed("disconnect", "--all")
        self.assertFalse(copy.exists())
        self.assertNotIn(MODULE_NAME, self.loaded_modules(common / ".mozilla/firefox/a1.default"))

    def test_snap_that_hides_that_it_is_served(self):
        """The app goes by the record, whatever the browser does with its own files."""
        folder = self.make_firefox_snap("a1.default", "b2.work") / ".mozilla/firefox"
        modules = folder / "b2.work/pkcs11.txt"
        for broken, complaint in ((modules, ""),
                                  (modules, f"Firefox (Snap): Cannot read {modules}: Permission denied\n"),
                                  (folder / "profiles.ini",
                                   f"Firefox (Snap): Cannot read {folder / 'profiles.ini'}: Permission denied\n")):
            with self.subTest(broken=broken.name, complaint=complaint):
                self.succeed("connect", "firefox-snap")
                if complaint:
                    broken.chmod(0)
                else:
                    broken.write_text("")
                found = self.targets_despite(complaint)["firefox-snap"]
                self.assertEqual((found["connected"], found["incomplete"]), (False, True))
                self.assertIn("Firefox (Snap): partly connected\n", self.setup("status").stdout)
                self.assertEqual(self.setup("disconnect", "firefox-snap").returncode, 3 if complaint else 0)
                self.assertFalse(self.record("firefox").exists())
                self.assertFalse(self.targets_despite(complaint)["firefox-snap"]["incomplete"])
                broken.chmod(0o600)

    def test_snap_without_its_profiles(self):
        """It is still served, so it must be possible to change that."""
        common = self.make_firefox_snap("a1.default")
        self.succeed("connect", "firefox-snap")
        shutil.rmtree(common / ".mozilla")
        self.assertState("firefox-snap", incomplete=True)
        self.fail_with("Firefox (Snap): There is no profile", "connect", "firefox-snap")
        self.succeed("disconnect", "firefox-snap")
        self.assertFalse(self.record("firefox").exists())
        self.assertEqual(self.targets().keys(), {"chromium"})

    def test_snap_that_has_been_removed(self):
        """If it comes back one day, the user has not connected it."""
        for command in (("disconnect", "--all"), ("update",)):
            with self.subTest(command=command):
                self.make_firefox_snap("a1.default")
                self.make_chromium_snap()
                self.succeed("connect", "--all")
                records = {self.record("firefox"), self.record("chromium")}
                self.assertEqual({path for path in records if path.exists()}, records)
                shutil.rmtree(self.home.path / "snap")
                self.succeed(*command)
                self.assertEqual({path for path in records if path.exists()}, set())

    @unittest.skipUnless("VTOKEN_HEADLESS" in os.environ, "the app is not built")
    def test_whom_the_app_serves(self):
        """It runs all the time, and nobody tells it anything."""
        self.make_firefox_snap("a1.default")
        self.make_chromium_snap()
        self.home.write(self.home.config / "vtokenrc", "[Server]\nRootUrl=https://127.0.0.1:1\n")
        app = subprocess.Popen([os.environ["VTOKEN_HEADLESS"]], env=self.home.env, stdin=subprocess.DEVNULL,
                               stdout=subprocess.PIPE)
        self.addCleanup(lambda: (app.terminate(), app.communicate()))
        while json.loads(app.stdout.readline())["event"] != "ready":
            pass

        def served():
            found = set()
            for name in ("brave", "chromium", "firefox", "opera"):
                with socket.socket(socket.AF_UNIX) as connection:
                    connection.settimeout(20)
                    connection.connect(str(self.home.path / "run" / f"snap.{name}/vtoken/agent.sock"))
                    with contextlib.suppress(ConnectionError):
                        connection.sendall(struct.pack(">IHHII", 0x56544B31, 1, 1, 0, 0))  # VTK_STATUS
                        if connection.recv(1):
                            found.add(name)
            return found

        self.assertEqual(served(), set())
        self.succeed("connect", "firefox-snap")
        self.assertEqual(served(), {"firefox"})
        self.succeed("connect", "--all")
        self.assertEqual(served(), {"chromium", "firefox"})
        self.succeed("disconnect", "firefox-snap")
        self.assertEqual(served(), {"chromium"})
        self.succeed("disconnect", "--all")
        self.assertEqual(served(), set())

    # What such a browser could do to us if somebody had taken it over

    def test_modutil_does_not_load_the_copy(self):
        """It is not confined, and the browser could have changed the copy."""
        self.make_firefox_snap("a1.default")
        fake, log = self.home.path / "fake/modutil", self.home.path / "modutil.log"
        self.home.write(fake, f'#!/bin/sh\necho "$@" >> "{log}"\nexec "{shutil.which("modutil")}" "$@"\n', 0o755)
        self.home.env["PATH"] = f"{fake.parent}:{self.home.env['PATH']}"
        self.succeed("connect", "firefox-snap")
        self.assertIn(str(self.module), log.read_text())
        self.assertNotIn("/snap/", log.read_text())

    def test_links_in_the_folder_of_a_snap(self):
        """We neither read nor change what they lead to."""
        profile, copy = ".mozilla/firefox/a1.default", "vtoken/libvtoken-pkcs11.so"
        outside = self.home.path / "outside"
        for number, (link, target) in enumerate({
            f"{profile}/pkcs11.txt": "secret",
            f"{profile}/pkcs11.txt.before-vtoken": "new",
            profile: "profile",
            ".mozilla": "mozilla",
            "vtoken": "directory",
            copy: "directory/libvtoken-pkcs11.so",
        }.items()):
            with self.subTest(link=link):
                shutil.rmtree(self.home.path / "snap", ignore_errors=True)
                shutil.rmtree(outside, ignore_errors=True)
                common = self.make_firefox_snap("a1.default")
                self.make_database(outside / "profile", extra="# the secret\n")
                self.make_firefox(outside / "mozilla/firefox", "a1.default")
                for name in ("secret", "directory/libvtoken-pkcs11.so"):
                    self.home.write(outside / name, "library=\nname=the secret\n\n")
                before = self.home.snapshot()
                if (common / link).is_dir():
                    shutil.rmtree(common / link)
                (common / link).unlink(missing_ok=True)
                (common / link).parent.mkdir(exist_ok=True)
                (common / link).symlink_to(outside / target)

                for command in ("connect", "update", "disconnect"):
                    self.setup(command, *([] if command == "update" else ["--all"]))
                    changes = {path for path in self.home.changes_since(before) if outside in [path, *path.parents]}
                    self.assertEqual(changes, set(), command)
                    for path in (path for path in common.rglob("*") if path.is_file() and not path.is_symlink()):
                        self.assertNotIn(b"the secret", path.read_bytes(), f"{command}: {path}")

    def test_profiles_outside_of_the_folder_of_a_snap(self):
        """The browser can name any directory in its profiles.ini."""
        outside = self.home.path / "outside"
        self.make_firefox_snap("a1.default", str(outside), "../../../../../elsewhere")
        self.assertTrue((self.home.path / "elsewhere/cert9.db").exists())
        self.assertEqual(self.targets()["firefox-snap"]["paths"],
                         [str(self.home.path / "snap/firefox/common/.mozilla/firefox/a1.default")])

    def test_profile_with_a_null_byte(self):
        """What follows it is lost when the path is used, so that "..\\0x" becomes "..", which leads outside."""
        self.make_database(self.legacy)
        self.succeed("connect", "chromium")
        ini = self.make_firefox_snap("a1.default") / ".mozilla/firefox/profiles.ini"
        ini.write_text("[Profile0]\nPath=" + "..\0x/" * 5 + ".pki/nssdb\n")
        self.assertEqual(self.targets()["firefox-snap"]["paths"], [str(ini.parent / "a1.default")])
        self.succeed("connect", "firefox-snap")
        self.succeed("disconnect", "firefox-snap")
        self.assertState("chromium", connected=True)

    def test_names_that_a_snap_makes_up(self):
        """A terminal would obey them, and the app writes into its log what it reads here."""
        folder = self.make_firefox_snap() / ".mozilla/firefox"
        name = "a\x1b[2K\x1b]52;c;eA==\x07\r\nFirefox: connected\u2028\u202e\u2066b\x7f\x9b"
        profile = folder / name
        self.make_database(folder / "a").parent.rename(profile)
        shown = f"{folder}/a[2K]52;c;eA== Firefox: connected b"
        self.assertEqual(self.targets()["firefox-snap"]["paths"], [str(profile)])
        output = self.succeed("status")
        self.assertIn(f"\n\nfirefox-snap\n    Firefox (Snap): not connected\n    {shown} (only for this browser)\n",
                      output)

        profile.chmod(0o500)
        result = self.setup("connect", "firefox-snap")
        profile.chmod(0o700)
        self.assertRegex(result.stderr, r"\AFirefox \(Snap\): Cannot write .*: Permission denied\n\Z")
        self.assertIn(shown, result.stderr)
        for text in (output, result.stderr):
            self.assertEqual({char for char in text if unicodedata.category(char) in ("Cc", "Cf")}, {"\n"})

    def test_huge_files_in_the_folder_of_a_snap(self):
        """They would take all the memory."""
        common = self.make_firefox_snap("a1.default")
        self.succeed("connect", "firefox-snap")
        for name, command in {".mozilla/firefox/profiles.ini": "status",
                              ".mozilla/firefox/a1.default/pkcs11.txt": "status",
                              "vtoken/libvtoken-pkcs11.so": "update"}.items():
            with self.subTest(name=name):
                file, limit = common / name, 16 * 1024 * 1024
                content = file.read_bytes()
                os.truncate(file, limit)  # with nothing, which takes no space on the disk
                self.assertNotIn("too large", self.setup(command).stderr)
                os.truncate(file, limit + 1)
                self.assertEqual(self.setup(command).stderr, f"Firefox (Snap): Cannot read {file}: it is too large\n")
                file.write_bytes(content)
        self.assertState("firefox-snap", connected=True)

    def test_many_large_files_in_the_folder_of_a_snap(self):
        """Reading each of them would take minutes, and they need not even take space on the disk."""
        folder = self.make_firefox_snap("a1.default") / ".mozilla/firefox"
        large = folder / "a1.default/pkcs11.txt"
        os.truncate(large, 16 * 1024 * 1024)
        for number in range(9):
            profile = folder / f"b{number}"
            self.home.write(profile / "cert9.db", "")
            os.link(large, profile / "pkcs11.txt")
        self.assertRegex(self.setup("status").stderr,
                         r"\AFirefox \(Snap\): Cannot read .*: there is too much in the folder of this browser\n\Z")
        self.succeed("connect", "chromium")

    def test_countless_profiles_of_a_snap(self):
        """Looking for millions of them would take minutes."""
        ini = self.make_firefox_snap("a1.default") / ".mozilla/firefox/profiles.ini"
        ini.write_text("".join(f"Path={number}\n" for number in range(1001)))
        self.assertEqual(self.targets_despite(f"Firefox (Snap): There are more than 1000 profiles in {ini.parent}\n")
                         .keys(), {"chromium", "firefox-snap"})
        self.succeed("connect", "chromium")

    def test_pipe_in_the_folder_of_a_snap(self):
        modules = self.make_firefox_snap("a1.default") / ".mozilla/firefox/a1.default/pkcs11.txt"
        modules.unlink()
        os.mkfifo(modules)
        self.assertState("firefox-snap")

    # An AppImage, which is mounted somewhere else each time

    def mount_app_image(self):
        """Returns the file that would be mounted. From now on vtoken-setup runs from inside."""
        image = self.home.write(self.home.path / "Aplicații/vTOKEN.AppImage", "", 0o755)
        mount_point = self.home.path / "mounted"
        self.prefix = mount_point / "usr"
        self.module = self.install(self.prefix)
        self.home.env |= {"APPDIR": str(mount_point), "APPIMAGE": str(image)}
        return image

    def test_app_image_leaves_a_copy_of_the_module(self):
        self.mount_app_image()
        firefox = self.home.path / ".mozilla/firefox"
        self.make_firefox(firefox, "a1.default")
        copy = self.home.data / "vtoken/libvtoken-pkcs11.so"
        self.succeed("connect", "--all")
        for database in (self.current, firefox / "a1.default"):
            self.assertEqual(self.loaded_modules(database)[MODULE_NAME], str(copy))

        self.succeed("disconnect", "firefox")
        self.assertState("chromium", connected=True)
        self.assertTrue(copy.exists(), "the other browser still uses it")
        self.home.write(copy.with_name("certificates.json"), "{}")
        self.succeed("connect", "firefox")
        (self.current / "pkcs11.txt").chmod(0)
        self.succeed("disconnect", "firefox")
        self.assertTrue(copy.exists(), "the other browser may still use it")
        (self.current / "pkcs11.txt").chmod(0o600)
        self.succeed("disconnect", "chromium")
        self.assertEqual([path.name for path in copy.parent.iterdir()], ["certificates.json"])

    def test_modutil_in_an_app_image(self):
        """It is the system's if there is one, and that has nothing to do with the AppImage."""
        self.mount_app_image()
        mounted, log = self.home.env["APPDIR"], self.home.path / "modutil.log"
        script = f'#!/bin/sh\n{shutil.which("env")} >> "{log}"\nexec {shutil.which("modutil")} "$@"\n'
        bundled = self.home.write(self.prefix / "bin/modutil", script, 0o755)
        self.home.env |= {"PATH": "/nonexistent", "XDG_DATA_DIRS": f"{mounted}/usr/share"}
        self.succeed("connect", "chromium")
        self.assertIn("PATH=/nonexistent\n", log.read_text())

        log.unlink()
        self.succeed("disconnect", "chromium")
        self.home.write(self.home.path / "system/modutil", script, 0o755)
        self.home.write(bundled, "#!/bin/sh\nexit 1\n", 0o755)
        self.home.env["PATH"] = str(self.home.path / "system")
        self.succeed("connect", "chromium")
        self.assertIn(f"HOME={self.home.path}\n", log.read_text())
        for word in (mounted, "APPIMAGE", "XDG_DATA_DIRS"):
            self.assertNotIn(word, log.read_text())

    def test_app_image_starts_at_login(self):
        image = self.mount_app_image()
        entry = self.home.config / "autostart/vtoken.desktop"
        self.succeed("autostart", "on")
        self.assertTrue(self.status()["autostart"])
        file = GLib.KeyFile()
        file.load_from_file(str(entry), GLib.KeyFileFlags.NONE)
        command = GLib.shell_parse_argv(file.get_string("Desktop Entry", "Exec"))[1]
        self.assertEqual(command, [str(image), "--background"])
        self.succeed("autostart", "off")
        self.assertFalse(entry.exists())

    def test_app_image_starts_at_login_whatever_its_name(self):
        """GLib does it here as in GNOME: the program tells how it was started."""
        image = self.mount_app_image()
        entry = self.home.config / "autostart/vtoken.desktop"
        self.home.env["DBUS_SESSION_BUS_ADDRESS"] = "unix:path=/nonexistent"
        for name in ("a b", "it's", 'say "hi"', "back\\slash\\n\\", "$HOME", "$(touch injected)", "`touch injected`",
                     "~", "100%", "%f %%", "a=b", "?a=%2F&b", "[x] {a,b} *;#<>|"):
            with self.subTest(name=name):
                program = self.home.write(image.with_name(name), """#!/bin/sh\nprintf '%s\\0' "$0" "$@"\n""", 0o755)
                self.home.env["APPIMAGE"] = str(program)
                self.succeed("autostart", "on")
                self.assertTrue(self.status()["autostart"])
                result = self.home.run("gio", "launch", entry)
                self.assertEqual(result.stdout.split("\0"), [str(program), "--background", ""], result.stderr)
                self.assertFalse((self.home.path / "injected").exists())

                self.home.env["APPIMAGE"] = str(image)
                self.assertIn("another installation", self.succeed("autostart", "off"))
                self.home.env["APPIMAGE"] = str(program)
                self.succeed("autostart", "off")
                self.assertFalse(entry.exists())

        self.home.env["APPIMAGE"] = str(self.home.write(image.with_name("a\nHidden=true"), "", 0o755))
        self.fail_with("cannot be started at login", "autostart", "on")

    def test_started_from_another_app_image(self):
        """A terminal, for example. Its variables are not about us."""
        other = self.home.path / "mounted"
        other.mkdir()
        for mount_point in (other, self.home.path / "gone", ""):
            self.home.env |= {"APPDIR": str(mount_point), "APPIMAGE": "/opt/Terminal.AppImage"}
            with self.subTest(mount_point=mount_point):
                self.succeed("connect", "chromium")
                self.assertEqual(self.loaded_modules(self.current)[MODULE_NAME], str(self.module))
                self.succeed("autostart", "on")
                self.assertIn(str(self.prefix), (self.home.config / "autostart/vtoken.desktop").read_text())

    # Browsers from Flatpak

    def test_only_a_sandboxed_browser(self):
        # Plasma puts its browser integration there for each browser that it knows
        (self.home.path / ".var/app/com.brave.Browser/config").mkdir(parents=True)
        (self.home.path / ".var/app/org.mozilla.firefox/.mozilla").mkdir(parents=True)
        self.assertEqual(self.status()["sandboxed"], [])
        self.run_flatpak("com.brave.Browser")
        self.run_flatpak("org.mozilla.firefox")
        self.assertEqual(self.status()["sandboxed"],
                         [{"name": "Brave", "system": "Flatpak"}, {"name": "Firefox", "system": "Flatpak"}])
        self.assertIn("Brave from Flatpak cannot be connected.", self.succeed("status"))
        self.assertEqual(self.targets(), {})
        self.succeed("connect", "--all")
        self.assertFalse(self.current.exists())

    def test_sandboxed_browser_besides_another(self):
        self.succeed("connect", "chromium")
        self.run_flatpak("com.brave.Browser")
        self.assertState("chromium", connected=True)  # or nobody could disconnect it any more
        self.succeed("disconnect", "chromium")
        self.assertEqual(self.targets(), {})
        (self.home.config / "google-chrome/NativeMessagingHosts").mkdir(parents=True)  # from another program
        self.assertEqual(self.targets(), {})
        self.run_chromium("chromium")
        self.assertEqual(self.targets()["chromium"]["name"], "Chromium")

    # Other programs that load what a database names, such as Okular

    def test_database_for_okular_as_documented(self):
        """It must not be one that a confined browser can change, or the browser gets out through Okular."""
        for name in ("README.md", "docs/guide.md", "docs/ghid.md"):
            self.assertIn("`vtoken-setup connect chromium`", (SOURCE / name).read_text(), name)
        self.make_firefox_snap("a1.default")
        self.make_chromium_snap()
        self.run_flatpak("com.brave.Browser")
        self.succeed("connect", "--all")
        self.succeed("connect", "chromium")
        parts = [part.splitlines() for part in self.succeed("status").split("\n\n")]
        folders = {lines[0]: [line.strip() for line in lines[2:]] for lines in parts}
        self.assertEqual(folders["chromium"], [str(self.current)])
        self.assertEqual(self.loaded_modules(self.current)[MODULE_NAME], str(self.module))
        snap = self.home.path / "snap"
        self.assertEqual(folders["chromium-snap"],
                         [f"{snap}/chromium/3390/.local/share/pki/nssdb (only for this browser)"])
        self.assertEqual(folders["firefox-snap"],
                         [f"{snap}/firefox/common/.mozilla/firefox/a1.default (only for this browser)"])

        self.succeed("disconnect", "chromium")
        self.assertNotIn("chromium", self.targets())
        self.assertNotIn(MODULE_NAME, self.loaded_modules(self.current))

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

    # Another installation of vTOKEN

    def install_another(self):
        """One that is connected and started at login in place of ours."""
        other = self.home.path / "other"
        self.install(other)
        for command in (("connect", "--all"), ("autostart", "on")):
            result = self.home.run(other / "bin/vtoken-setup", *command)
            self.assertEqual(result.returncode, 0, result.stderr)
        return other

    def assertNothingIsConnected(self):
        self.assertEqual({(target["connected"], target["outdated"]) for target in self.targets().values()},
                         {(False, False)})

    def test_disconnecting_all_leaves_another_installation_alone(self):
        """uninstall.sh does it, and the user may have moved on to the package."""
        self.run_chromium("chromium")
        firefox = self.home.path / ".mozilla/firefox"
        self.make_firefox(firefox, "a1.one", "b2.two")
        self.succeed("connect", "firefox")
        ours = (firefox / "b2.two/pkcs11.txt").read_text()
        self.install_another()
        (firefox / "b2.two/pkcs11.txt").write_text(ours)

        before = self.home.snapshot()
        self.assertEqual(self.succeed("disconnect", "--all"),
                         "Chromium: still connected to another installation of vTOKEN\n"
                         "Firefox: still connected to another installation of vTOKEN\n")
        self.assertIn("another installation", self.succeed("autostart", "off"))
        self.assertEqual(self.home.changes_since(before), {firefox / "b2.two/pkcs11.txt"})
        self.assertNotIn(MODULE_NAME, self.loaded_modules(firefox / "b2.two"))
        self.assertState("chromium", outdated=True)
        # Whoever names a browser wants it to be disconnected.
        self.succeed("disconnect", "chromium", "firefox")
        self.assertNothingIsConnected()

    def test_disconnecting_all_removes_what_an_installation_that_is_gone_has_left(self):
        self.run_chromium("chromium")
        shutil.rmtree(self.install_another())
        self.assertState("chromium", outdated=True)
        self.succeed("disconnect", "--all")
        self.assertNothingIsConnected()
        self.assertEqual(self.succeed("autostart", "off"), "")
        self.assertFalse((self.home.config / "autostart/vtoken.desktop").exists())

    # The command line

    def test_status_describes_the_installation(self):
        status = self.status()
        self.assertEqual(status.keys(), {"module", "moduleExists", "autostart", "targets", "sandboxed"})
        self.assertEqual((status["module"], status["moduleExists"], status["autostart"]),
                         (str(self.module), True, False))
        self.assertEqual(status["targets"], [{
            "id": "chromium", "name": "Brave, Chrome, Chromium", "paths": [str(self.current)],
            "connected": False, "outdated": False, "incomplete": False,
        }])
        self.assertIn("Brave, Chrome, Chromium: not connected", self.succeed("status"))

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
        self.fail_with("the ID firefox, or it has never been started. Known IDs: chromium",
                       "connect", "chromium", "firefox")


if __name__ == "__main__":
    unittest.main(verbosity=2)
