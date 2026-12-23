# SPDX-License-Identifier: GPL-3.0-or-later
"""Where things are, inside the container."""

import os
import pathlib
import re

SOURCE = pathlib.Path(__file__).resolve().parents[3]
BUILD = pathlib.Path(os.environ["VTOKEN_E2E_BUILD"])
OUT = pathlib.Path(os.environ["VTOKEN_E2E_OUT"])
STAGE = pathlib.Path("/tmp/stage")  # what cmake --install produced

_config = (BUILD / "generated/vtoken_config.h").read_text()
MODULE = STAGE / re.search('VTOKEN_REL_LIBDIR "(.+)"', _config)[1] / "libvtoken-pkcs11.so"
