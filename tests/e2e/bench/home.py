# SPDX-License-Identifier: GPL-3.0-or-later
"""A throwaway home and the programs that run in it."""

import json
import os
import pathlib
import signal
import subprocess
import time

from .places import STAGE

# Seconds that a step may take, also on a slow computer that runs several tests at once.
PATIENCE = 60


def wait_for(condition, what, timeout=PATIENCE):
    """Returns the first true value of condition()."""
    deadline = time.monotonic() + timeout
    while not (value := condition()):
        if time.monotonic() > deadline:
            raise TimeoutError(f"{what}: nothing after {timeout} seconds")
        time.sleep(0.02)
    return value


class Events:
    """What a program reports in a file, one JSON object on each line."""

    def __init__(self, path):
        self.path = path
        path.touch()

    def __call__(self, kind, **fields):
        """The events of this kind so far, only those with these values."""
        wanted = {"event": kind, **fields}.items()
        return [event for event in map(json.loads, self.path.read_text().splitlines()) if wanted <= event.items()]

    def wait_for(self, kind, timeout=PATIENCE, **fields):
        return wait_for(lambda: self(kind, **fields), f"{kind} {fields or ''} in {self.path.name}", timeout)


class Program:
    """A running program. Its output goes to a log file."""

    def __init__(self, arguments, *, env, log, stdout=None, pass_fds=()):
        with open(log, "ab") as output:
            self.popen = subprocess.Popen(arguments, env=env, cwd="/", stdin=subprocess.DEVNULL, pass_fds=pass_fds,
                                          stdout=stdout or output, stderr=output, start_new_session=True)
        self.log = pathlib.Path(log)
        self.pid = self.popen.pid

    def is_running(self):
        return self.popen.poll() is None

    def ending(self):
        return f"{self.popen.args[0]} ended with status {self.popen.returncode}, see {self.log}"

    def wait_for_file(self, path, timeout=PATIENCE):
        """Waits until the program has written a file that says it is ready."""
        def written():
            if not self.is_running():
                raise RuntimeError(self.ending())
            return path.exists() and path.read_text()
        return wait_for(written, f"{path.name} from {self.popen.args[0]}", timeout)

    def stop(self):
        """Asks the program to end, then sweeps up what is left of its process group."""
        if self.is_running():
            self.popen.terminate()
            try:
                self.popen.wait(5)
            except subprocess.TimeoutExpired:
                pass
        self.kill()

    def kill(self):
        try:
            os.killpg(self.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass
        self.popen.wait()


class Home:
    """HOME, the XDG directories and a runtime directory.

    The layout is that of tests/tools/private-session.sh, so that a desktop can
    be started in it. All programs started here share it and are stopped by
    close(), the last one first.
    """

    def __init__(self, directory, logs):
        self.directory = pathlib.Path(directory)
        self.logs = pathlib.Path(logs)
        self.path = self.directory / "home"
        self.runtime = self.directory / "run"
        self.programs = []
        self.env = {
            "PATH": os.environ["PATH"], "LANG": os.environ["LANG"], "USER": "test", "HOME": str(self.path),
            "XDG_CONFIG_HOME": str(self.path / ".config"), "XDG_DATA_HOME": str(self.path / ".local/share"),
            "XDG_STATE_HOME": str(self.path / ".local/state"), "XDG_CACHE_HOME": str(self.path / ".cache"),
            "XDG_RUNTIME_DIR": str(self.runtime),
            "XDG_DATA_DIRS": f"{STAGE}/share:/usr/local/share:/usr/share",
        }
        for variable in ("XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME"):
            pathlib.Path(self.env[variable]).mkdir(parents=True)
        self.runtime.mkdir(mode=0o700)
        # This is where the app keeps its log, so that the test's logs have it too.
        (self.path / ".local/state").symlink_to(self.logs)

    def start(self, name, *arguments, env=None, **options):
        """Starts a program that logs to NAME.log."""
        program = Program([str(argument) for argument in arguments], env=self.env | (env or {}),
                          log=self.logs / f"{name}.log", **options)
        self.programs.append(program)
        return program

    def close(self):
        """Stops all programs. It is an error if one of them has crashed, since
        the test may not have noticed."""
        crashed = []
        while self.programs:
            program = self.programs.pop()
            program.stop()
            # KWin on X11 ends with the number of the signal as its status.
            if program.popen.returncode not in (0, signal.SIGTERM, -signal.SIGTERM, -signal.SIGKILL):
                crashed.append(program.ending())
        if crashed:
            raise RuntimeError("\n".join(crashed))
