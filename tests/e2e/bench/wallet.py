# SPDX-License-Identifier: GPL-3.0-or-later
"""KWallet, where the app keeps the session. It is opened as it is when somebody
logs in to Plasma, or its windows would ask for a password."""

import os
import socket
import subprocess
import sys


def open_wallet(home):
    """In the desktop of this home."""
    (home.path / ".config/kwalletrc").write_text("[Wallet]\nFirst Use=false\n")
    home.start("ksecretd", sys.executable, __file__)
    # Otherwise D-Bus would start another one as soon as somebody asks for it.
    subprocess.run(["gdbus", "wait", "--session", "--timeout", "20", "org.kde.secretservicecompat"],
                   env=home.env, check=True)


def main():
    """What the PAM module does: it hands over the key of the wallet in a pipe, and
    the environment in a socket."""
    path = f"{os.environ['XDG_RUNTIME_DIR']}/wallet.socket"
    key, end = os.pipe()
    os.write(end, bytes(range(1, 57)))
    os.close(end)
    listener = socket.create_server(path, family=socket.AF_UNIX)
    socket.socket(socket.AF_UNIX).connect(path)  # and hangs up: the environment is there already
    for descriptor in (key, listener.fileno()):
        os.set_inheritable(descriptor, True)
    os.environ["PAM_KWALLET5_LOGIN"] = path
    os.execvp("ksecretd", ["ksecretd", "--pam-login", str(key), str(listener.fileno())])


if __name__ == "__main__":
    main()
