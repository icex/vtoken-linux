# SPDX-License-Identifier: GPL-3.0-or-later
"""A home directory for one test, so that none of them sees the real one."""

import hashlib
import os
import pathlib
import subprocess
import tempfile


class ThrowawayHome:
    def __init__(self):
        self._tmp = tempfile.TemporaryDirectory(prefix="vtoken-")
        # Everything has to cope with a path like this.
        self.path = pathlib.Path(self._tmp.name) / "casă nouă"
        self.config = self.path / ".config"
        self.data = self.path / ".local/share"
        self.env = {
            "PATH": os.environ["PATH"],
            "LANG": "C.UTF-8",
            "HOME": str(self.path),
            "XDG_CONFIG_HOME": str(self.config),
            "XDG_DATA_HOME": str(self.data),
            "XDG_STATE_HOME": str(self.path / ".local/state"),
            "XDG_CACHE_HOME": str(self.path / ".cache"),
            "XDG_RUNTIME_DIR": str(self.path / "run"),
        }
        for directory in (self.config, self.data):
            directory.mkdir(parents=True)
        (self.path / "run").mkdir(mode=0o700)

    def cleanup(self):
        # Tests take away permissions, and some fail before they give them back.
        for directory, _, _ in os.walk(self.path):
            os.chmod(directory, 0o700)
        self._tmp.cleanup()

    def run(self, *command, **options):
        return subprocess.run([str(part) for part in command], env=self.env, cwd=self.path, stdin=subprocess.DEVNULL,
                              capture_output=True, text=True, timeout=options.pop("timeout", 60), **options)

    def write(self, path, text, mode=0o644):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)
        path.chmod(mode)
        return path

    def snapshot(self):
        """Every file with its mode and a digest of its content or its link target."""
        result = {}
        for path in self.path.rglob("*"):
            content = b""
            if path.is_symlink():
                content = os.fsencode(os.readlink(path))
            elif path.is_file():
                content = path.read_bytes()
            result[path] = (path.lstat().st_mode, hashlib.sha256(content).hexdigest())
        return result

    def changes_since(self, snapshot):
        """Files that were added, removed or changed."""
        now = self.snapshot()
        return {path for path in now.keys() | snapshot.keys() if now.get(path) != snapshot.get(path)}
