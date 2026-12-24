# SPDX-License-Identifier: GPL-3.0-or-later
"""Where things are, inside the container. tests/package has neither a container nor
a build directory, only what is installed."""

import os
import pathlib
import re

SOURCE = pathlib.Path(__file__).resolve().parents[3]
STAGE = pathlib.Path("/tmp/stage")  # what cmake --install produced

if "VTOKEN_E2E_BUILD" in os.environ:
    BUILD = pathlib.Path(os.environ["VTOKEN_E2E_BUILD"])
    OUT = pathlib.Path(os.environ["VTOKEN_E2E_OUT"])
    _config = (BUILD / "generated/vtoken_config.h").read_text()
    MODULE = STAGE / re.search('VTOKEN_REL_LIBDIR "(.+)"', _config)[1] / "libvtoken-pkcs11.so"
else:
    BUILD = OUT = MODULE = None
