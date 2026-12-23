# SPDX-License-Identifier: GPL-3.0-or-later
"""The container in which all tests run.

Browsers find profiles, certificate stores, buses and displays in many ways, and
forgetting one of them would let a test loose on the desktop of whoever runs it.
So nothing of that exists in here: the system is read-only; the user's home,
/tmp and /run are empty; the network ends in the container. When the container
ends, by whatever cause, everything that ran in it is gone.
"""

import os
import pathlib
import resource
import shutil
import subprocess
import sys

# Browsers behave differently when they believe that there is no network: Brave,
# for one, does not load a failed page again by itself. So there is an interface,
# but what is sent to it vanishes. This takes a namespace in which we have the
# rights of an administrator; they are given up again before the command runs.
WITH_DEAD_END = ["unshare", "--user", "--map-current-user", "--keep-caps", "--net", "sh", "-ec", """
    ip link set lo up
    ip link add net0 type dummy
    ip address add 192.0.2.2/24 dev net0
    ip link set net0 up
    ip route add default via 192.0.2.1
    exec setpriv --inh-caps=-all --ambient-caps=-all "$@"
""", "sh"]


def run(command, *, source, build, out, start_in):
    """Runs a command inside and returns its exit status. Only `out` is writable."""
    if not shutil.which("bwrap"):
        print("skipped: the end-to-end tests need bubblewrap (bwrap)", file=sys.stderr)
        return 77
    arguments = [
        "bwrap", "--die-with-parent", "--unshare-user", "--unshare-pid", "--unshare-net", "--unshare-ipc",
        "--ro-bind", "/", "/",
        "--dev", "/dev", "--dev-bind-try", "/dev/dri", "/dev/dri",  # KWin does not start without
        "--proc", "/proc",
        "--tmpfs", "/tmp", "--tmpfs", "/run", "--tmpfs", pathlib.Path.home().resolve(),
        # Python may live in the home that was just hidden, for example with pyenv.
        "--ro-bind", sys.base_prefix, sys.base_prefix, "--ro-bind", sys.prefix, sys.prefix,
        "--ro-bind", source, source,
        # cmake --install leaves a manifest in the build directory, and Brave
        # reads its policies from /etc. Changes to both stay in the container.
        "--overlay-src", build, "--tmp-overlay", build,
        "--overlay-src", "/etc", "--tmp-overlay", "/etc",
        "--bind", out, out,
        "--clearenv",
        "--setenv", "PATH", "/usr/local/bin:/usr/bin:/bin",
        "--setenv", "LANG", "C.UTF-8",
        "--setenv", "TERM", os.environ.get("TERM", "dumb"),
        "--setenv", "VTOKEN_E2E_BUILD", build,
        "--setenv", "VTOKEN_E2E_OUT", out,
        "--chdir", start_in,
    ]
    # The kernel hands every crash to the crash handler of the real system, from
    # containers as well. It does not if the limit is exactly one byte.
    resource.setrlimit(resource.RLIMIT_CORE, (1, 1))
    return subprocess.run([*arguments, "--", *WITH_DEAD_END, *command]).returncode
