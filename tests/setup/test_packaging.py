#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""install.sh, uninstall.sh and the PKGBUILD in throwaway homes, and the desktop files that they install."""

import configparser
import os
import pathlib
import re
import shlex
import shutil
import struct
import tarfile
import unittest

from throwaway_home import ThrowawayHome

SOURCE = pathlib.Path(__file__).resolve().parents[2]
PACKAGING = SOURCE / "packaging"
LANGUAGES = ("fr", "ro", "sq")


def read_desktop_file(path):
    parser = configparser.RawConfigParser(delimiters="=", comment_prefixes="#")
    parser.optionxform = str
    parser.read(path, encoding="utf-8")
    return parser


class Version(unittest.TestCase):
    def test_everything_names_the_same(self):
        """A command with a wildcard would also take what a website has put into the same directory, so the documents
        have the full names of the files."""
        version, = re.findall(r"^project\(vtoken VERSION ([\d.]+)", (SOURCE / "CMakeLists.txt").read_text(), re.MULTILINE)
        self.assertIn(f"\npkgver={version}\n", (PACKAGING / "arch/PKGBUILD").read_text())
        for name in ("README.md", "docs/guide.md", "docs/ghid.md"):
            with self.subTest(name):
                files = re.findall(r"(?:vtoken-linux_|vTOKEN-)([^\s`]*?)(?:_amd64\.deb|-x86_64\.AppImage)",
                                   (SOURCE / name).read_text())
                self.assertEqual(set(files), {version})


class Packaging(unittest.TestCase):
    def setUp(self):
        self.home = ThrowawayHome()
        self.addCleanup(self.home.cleanup)
        self.build = self.home.path.parent / "build"
        # Everything but the big programs, which take long to build.
        self.home.env |= {"VTOKEN_BUILD_DIR": str(self.build),
                          "VTOKEN_COMPONENTS": "src/module;src/setup;data"}
        self.prefix = self.home.path / ".local"
        self.manifest = self.prefix / "share/vtoken/installed-files.txt"
        self.setup = self.prefix / "bin/vtoken-setup"
        self.shared_database = self.home.data / "pki/nssdb/pkcs11.txt"

    def run_script(self, name, expect=0):
        result = self.home.run(PACKAGING / name, timeout=300)
        self.assertEqual(result.returncode, expect, result.stdout + result.stderr)
        return result

    def fake(self, program, script):
        path = self.home.write(self.home.path / "fake" / program, f"#!/bin/sh\n{script}\n", mode=0o755)
        self.home.env["PATH"] = f"{path.parent}:{self.home.env['PATH']}"

    def clone(self, *components):
        """A copy of the source tree with only these components, so that it is built quickly."""
        clone = self.home.path / "clone"
        shutil.copytree(PACKAGING, clone / "packaging", ignore=shutil.ignore_patterns("src", "pkg", "*.pkg.tar.*"))
        for directory in ("cmake", "src/common", *components):
            shutil.copytree(SOURCE / directory, clone / directory)
        shutil.copy(SOURCE / "CMakeLists.txt", clone)
        return clone

    def changes_since(self, snapshot):
        """Changed files as text relative to the home, without the caches that desktops keep."""
        changes = {str(path.relative_to(self.home.path))
                   for path in self.home.changes_since(snapshot) if not path.is_dir()}
        return {path for path in changes if not path.startswith(".cache/ksycoca6")
                and path not in (".local/share/applications/mimeinfo.cache", ".local/share/applications/intent.cache")}

    def use(self):
        """What a user leaves behind: a connected browser, start at login, settings."""
        (self.home.config / "chromium").mkdir()
        app = self.home.write(self.prefix / "bin/vtoken", "", mode=0o755)
        for command in (("connect", "--all"), ("autostart", "on")):
            result = self.home.run(self.setup, *command)
            self.assertEqual(result.returncode, 0, result.stderr)
        app.unlink()
        self.assertIn("libvtoken-pkcs11.so", self.shared_database.read_text())
        self.home.write(self.home.config / "vtokenrc", "[General]\nLanguage=ro\n")
        self.home.write(self.home.data / "vtoken/certificates.json", "{}")


class InstallTest(Packaging):
    def test_installs_for_this_user_and_leaves_browsers_alone(self):
        for file in (".pki/nssdb/pkcs11.txt", ".config/chromium/Local State", ".mozilla/firefox/profiles.ini"):
            self.home.write(self.home.path / file, "as it was")
        before = self.home.snapshot()
        output = self.run_script("install.sh").stdout

        installed = self.manifest.read_text().splitlines()
        self.assertEqual({f".local/{file}" for file in installed}, self.changes_since(before))
        for file in ("bin/vtoken-setup", "lib/vtoken/libvtoken-pkcs11.so", "share/applications/vtoken.desktop",
                     "share/icons/hicolor/scalable/apps/vtoken.svg", "share/knotifications6/vtoken.notifyrc"):
            self.assertIn(file, installed)
        self.assertIn(f"{self.setup} connect --all", output)

    def test_programs_have_no_fixed_address_whatever_the_compiler(self):
        """The compilers of most distributions see to that by themselves, but not all of them."""
        for compiler in ("cc", "c++"):
            self.fake(compiler, f'exec {shutil.which(compiler)} -fno-pie -no-pie "$@"')
        self.run_script("install.sh")
        kind, = struct.unpack_from("<H", self.setup.read_bytes(), 16)
        self.assertEqual(kind, 3, "ET_DYN is 3; ET_EXEC, with a fixed address, is 2")

    def test_update_removes_what_the_new_version_does_not_have(self):
        self.run_script("install.sh")
        fresh = self.manifest.read_text()
        self.manifest.write_text("share/vtoken/old.js\n" + fresh)
        old = self.home.write(self.prefix / "share/vtoken/old.js", "")
        settings = self.home.write(self.home.data / "vtoken/certificates.json", "{}")

        self.assertIn("vTOKEN is updated", self.run_script("install.sh").stdout)
        self.assertFalse(old.exists())
        self.assertEqual(self.manifest.read_text(), fresh)
        self.assertTrue(settings.exists())
        self.assertTrue(self.setup.exists())

    def test_update_does_not_write_into_installed_files(self):
        """A browser that has the module loaded goes on when it is replaced, but crashes when it changes."""
        self.run_script("install.sh")
        # The symbols are left out when linking, because strip would change the installed file.
        self.assertEqual((self.prefix / "lib/vtoken/libvtoken-pkcs11.so").read_bytes(),
                         (self.build / "src/module/libvtoken-pkcs11.so").read_bytes())

        installed = [self.prefix / line for line in self.manifest.read_text().splitlines()]
        installed.remove(self.manifest)
        opened = [path.open("rb") for path in installed]
        for file in opened:
            self.addCleanup(file.close)
        before = [os.fstat(file.fileno()).st_mtime_ns for file in opened]
        self.run_script("install.sh")
        self.assertEqual([os.fstat(file.fileno()).st_mtime_ns for file in opened], before)

    def test_update_links_anew(self):
        """make sees no reason to, although a library may have been replaced by one older than the last build."""
        program = self.build / "src/setup/vtoken-setup"
        self.run_script("install.sh")
        linked = program.stat().st_mtime_ns
        self.run_script("install.sh")
        self.assertGreater(program.stat().st_mtime_ns, linked)

    def test_update_after_the_clone_was_moved(self):
        """The build directory moves along, and CMake has noted there where everything was."""
        del self.home.env["VTOKEN_BUILD_DIR"]
        clone = self.clone("src/module")
        self.run_script(clone / "packaging/install.sh")
        moved = clone.rename(self.home.path / "moved")
        self.run_script(moved / "packaging/install.sh")

    @unittest.skipUnless(shutil.which("gtk-update-icon-cache"), "gtk-update-icon-cache is not installed")
    def test_existing_icon_cache_is_updated(self):
        """Programs that find a cache do not look into the directories."""
        theme = self.prefix / "share/icons/hicolor"
        self.home.write(theme / "scalable/apps/other.svg", "<svg/>")
        self.home.run("gtk-update-icon-cache", "--ignore-theme-index", theme)
        cache = theme / "icon-theme.cache"
        self.assertIn(b"other", cache.read_bytes())
        self.run_script("install.sh")
        self.assertIn(b"vtoken", cache.read_bytes())
        self.run_script("uninstall.sh")
        self.assertNotIn(b"vtoken", cache.read_bytes())

    def test_running_programs_learn_of_the_icons(self):
        self.home.env |= {"VTOKEN_COMPONENTS": "data", "DBUS_SESSION_BUS_ADDRESS": "unix:path=/nonexistent"}
        self.fake("dbus-send", 'echo "$@" >> "$HOME/signals"')
        self.run_script("install.sh")
        self.assertEqual((self.home.path / "signals").read_text().splitlines(),
                         [f"--session --type=signal /KIconLoader org.kde.KIconLoader.iconChanged int32:{group}"
                          for group in range(6)])

    def test_cache_that_cannot_be_updated_is_mentioned(self):
        self.fake("update-desktop-database", "echo no space; exit 1")
        result = self.run_script("install.sh")
        self.assertIn("update-desktop-database failed", result.stderr)
        self.assertIn("no space", result.stderr)
        self.assertIn("vTOKEN is installed", result.stdout)

    def test_missing_packages_are_named(self):
        self.fake("pacman", "echo libmicrohttpd; echo 'poppler-qt6>=26.09'; exit 127")
        before = self.home.snapshot()
        problem = self.run_script("install.sh", expect=1).stderr
        self.assertIn("sudo pacman -Syu --needed libmicrohttpd poppler-qt6\n", problem)
        self.assertEqual(self.changes_since(before), set())

    def test_nothing_is_installed_if_it_cannot_be_built(self):
        self.home.env["CXX"] = "false"
        problem = self.run_script("install.sh", expect=1).stderr
        for package in ("gcc", "cmake", "qt6-base", "knotifications"):
            self.assertIn(package, problem)
        self.assertFalse((self.prefix / "bin").exists())


class UninstallTest(Packaging):
    def test_removes_what_was_installed_and_keeps_settings(self):
        self.home.write(self.prefix / "share/applications/other.desktop",
                        "[Desktop Entry]\nType=Application\nName=Other\nExec=true\n")
        self.home.write(self.prefix / "bin/other", "")
        before = self.home.snapshot()
        self.run_script("install.sh")
        self.use()
        output = self.run_script("uninstall.sh").stdout

        self.assertNotIn("Paperless", self.shared_database.read_text())
        self.assertEqual({path for path in self.changes_since(before) if "/pki/nssdb/" not in path},
                         {".config/vtokenrc", ".local/share/vtoken/certificates.json"})
        self.assertFalse((self.prefix / "lib/vtoken").exists())
        kept = shlex.split(output.partition("To delete them:")[2])
        self.assertEqual(kept, ["rm", "-r", str(self.home.config / "vtokenrc"), str(self.home.data / "vtoken")])

    def test_removes_nothing_while_a_browser_is_still_connected(self):
        self.run_script("install.sh")
        self.use()
        self.shared_database.chmod(0o444)
        before = self.home.snapshot()
        problem = self.run_script("uninstall.sh", expect=1).stderr
        self.assertIn(str(self.shared_database), problem)
        self.assertIn("vTOKEN was not removed", problem)
        self.assertEqual(self.changes_since(before), set())

        self.shared_database.chmod(0o644)
        self.run_script("uninstall.sh")
        self.assertFalse(self.setup.exists())

    def test_files_of_a_browser_from_snap_cannot_prevent_it(self):
        """The browser can do anything with them, but the app does not answer it any more."""
        self.run_script("install.sh")
        firefox = self.home.path / "snap/firefox/common/.mozilla/firefox"
        self.home.write(firefox / "a1.default/cert9.db", "")
        profiles = self.home.write(firefox / "profiles.ini", "[Profile0]\nPath=a1.default\n")
        self.use()
        profiles.chmod(0)
        self.assertIn(f"Firefox (Snap): disconnected, but something may be left in its folder: Cannot read {profiles}",
                      self.run_script("uninstall.sh").stderr)
        self.assertFalse(self.setup.exists())
        self.assertNotIn("libvtoken-pkcs11.so", self.shared_database.read_text())

    def test_home_may_end_in_a_slash(self):
        """CMake's list of the files has no double slashes."""
        before = self.home.snapshot()
        self.home.env["HOME"] += "/"
        self.run_script("install.sh")
        self.run_script("uninstall.sh")
        self.assertEqual(self.changes_since(before), set())

    def test_leaves_another_installation_connected(self):
        (self.home.config / "chromium").mkdir()
        self.run_script("install.sh")
        other = self.home.path / "other"
        self.home.write(other / "bin/vtoken", "", mode=0o755)
        for command in (("cmake", "--install", self.build, "--prefix", other),
                        (other / "bin/vtoken-setup", "connect", "--all"),
                        (other / "bin/vtoken-setup", "autostart", "on")):
            result = self.home.run(*command)
            self.assertEqual(result.returncode, 0, result.stderr)

        before = self.home.snapshot()
        output = self.run_script("uninstall.sh").stdout
        self.assertIn("Chromium: still connected to another installation of vTOKEN\n", output)
        self.assertFalse(self.setup.exists())
        self.assertEqual({path for path in self.changes_since(before)
                          if path.startswith((".config/", ".local/share/pki/"))}, set())

    def test_says_so_if_there_is_nothing_to_remove(self):
        self.assertIn("is not installed", self.run_script("uninstall.sh", expect=1).stderr)


@unittest.skipUnless(shutil.which("makepkg"), "makepkg is not installed")
class PackageTest(Packaging):
    def test_update_as_documented_packs_the_new_source(self):
        """If the version is the same, makepkg is glad to install the package of the last time again."""
        mentions = "".join(file.read_text() for file in (SOURCE / "README.md", PACKAGING / "arch/PKGBUILD"))
        command, = set(re.findall("cd packaging/arch && .+", mentions))
        installed = self.home.path / "installed.pkg.tar"
        self.fake("pacman", f'[ "$1" != -U ] || cp "$2" "{installed}"')
        self.home.env["MAKEPKG_CONF"] = str(self.home.write(self.home.path / "makepkg.conf", """
            CARCH=x86_64 CHOST=x86_64-pc-linux-gnu PKGEXT=.pkg.tar SRCEXT=.src.tar
            BUILDENV=() OPTIONS=() PACMAN_AUTH=(env)"""))
        clone = self.clone("src/module", "data")

        def install():
            result = self.home.run("bash", "-c", f"cd {shlex.quote(str(clone))} && {command}", timeout=300)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

        install()
        changed = clone / "data/vtoken.notifyrc"
        changed.write_text(changed.read_text() + "# new\n")
        # make takes this for up to date.
        (clone / "packaging/arch/src/build/src/module/libvtoken-pkcs11.so").write_text("old")
        install()
        with tarfile.open(installed) as package:
            self.assertEqual(package.extractfile("usr/share/knotifications6/vtoken.notifyrc").read(), changed.read_bytes())
            self.assertNotEqual(package.extractfile("usr/lib/vtoken/libvtoken-pkcs11.so").read(), b"old")


class AppImageTest(Packaging):
    def test_programs_in_it_learn_where_it_is_and_nothing_else(self):
        app_dir = self.home.path / "AppDir"
        program = self.home.write(app_dir / "usr/bin/vtoken", "#!/bin/sh\nenv -0\n", mode=0o755)
        shutil.copy(PACKAGING / "bundle/AppRun", app_dir)

        def environment(command):
            variables = self.home.run(command).stdout.split("\0")
            return dict(variable.split("=", 1) for variable in variables if variable)

        for data_dirs in (None, "/opt/share:/usr/share"):
            with self.subTest(data_dirs=data_dirs):
                if data_dirs:
                    self.home.env["XDG_DATA_DIRS"] = data_dirs
                before, now = environment(program), environment(app_dir / "AppRun")
                self.assertEqual({name: value for name, value in now.items()
                                  if before.get(name) != value and name not in ("_", "SHLVL")},  # the shell's own
                                 {"APPDIR": str(app_dir),
                                  "XDG_DATA_DIRS": f"{app_dir}/usr/share:{data_dirs or '/usr/local/share:/usr/share'}"})


class DesktopFilesTest(Packaging):
    def setUp(self):
        super().setUp()
        self.home.env["VTOKEN_COMPONENTS"] = "data"
        self.run_script("install.sh")

    def install_elsewhere(self, prefix):
        return self.home.run("cmake", "--install", self.build, "--prefix", prefix)

    def commands(self, share):
        """What the app, the signing entry and the service menu start, split as a desktop does it."""
        return [shlex.split(read_desktop_file(share / file)[section]["Exec"]) for file, section in (
            ("applications/vtoken.desktop", "Desktop Entry"),
            ("applications/vtoken-sign.desktop", "Desktop Entry"),
            ("kio/servicemenus/vtoken-sign.desktop", "Desktop Action sign"))]

    def test_name_programs_by_their_path(self):
        app = str(self.prefix / "bin/vtoken")
        self.assertEqual(self.commands(self.prefix / "share"), [[app], [f"{app}-sign", "%f"], [f"{app}-sign", "%f"]])

    def test_name_programs_by_their_name_in_a_package(self):
        self.home.env["DESTDIR"] = str(self.home.path / "package")
        self.assertEqual(self.install_elsewhere("/usr").returncode, 0)
        self.assertEqual(self.commands(self.home.path / "package/usr/share"),
                         [["vtoken"], ["vtoken-sign", "%f"], ["vtoken-sign", "%f"]])

    def test_refuse_a_prefix_they_cannot_express(self):
        result = self.install_elsewhere(self.home.path / "100%")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Choose another prefix", " ".join(result.stderr.split()))

    def test_do_not_open_pdfs(self):
        """GLib's programs would, for lack of another, take ours for the user's PDF viewer."""
        for file in (self.prefix / "share/applications").glob("vtoken*.desktop"):
            self.assertNotIn("MimeType", read_desktop_file(file)["Desktop Entry"])

    def test_service_menu_is_executable(self):
        # Dolphin does not run what it says otherwise.
        self.assertEqual((self.prefix / "share/kio/servicemenus/vtoken-sign.desktop").stat().st_mode & 0o777, 0o755)

    @unittest.skipUnless(shutil.which("desktop-file-validate"), "desktop-file-validate is not installed")
    def test_are_valid(self):
        result = self.home.run("desktop-file-validate", *(self.prefix / "share/applications").glob("*.desktop"))
        self.assertEqual((result.returncode, result.stdout), (0, ""))

    def test_are_translated(self):
        share = self.prefix / "share"
        files = [*share.glob("applications/*.desktop"), *share.glob("kio/servicemenus/*.desktop"),
                 share / "knotifications6/vtoken.notifyrc"]
        self.assertEqual(len(files), 4)
        for file in files:
            self.assertNotRegex(file.read_text(), "[şţŞŢ]", "Romanian has a comma below, not a cedilla")
            for name, section in read_desktop_file(file).items():
                for key in {"Name", "GenericName", "Comment", "Keywords"} & section.keys():
                    if section[key] == "vTOKEN":
                        continue
                    for language in LANGUAGES:
                        with self.subTest(file=file.name, section=name, key=key, language=language):
                            self.assertTrue(section.get(f"{key}[{language}]"))

    def test_notifications_are_the_ones_the_app_sends(self):
        sections = read_desktop_file(self.prefix / "share/knotifications6/vtoken.notifyrc").sections()
        self.assertEqual(sections, ["Global", "Event/ready", "Event/signInNeeded", "Event/problem"])


if __name__ == "__main__":
    unittest.main()
