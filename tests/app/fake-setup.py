#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Stands in for vtoken-setup. FakeInstallation (fakeinstallation.h) puts it
into the bin directory of a temporary prefix, next to the files it works with:

    status.json   the answer to "status --json"; connect, disconnect and
                  autostart change it
    complaint     if this exists, every change fails with this text
    calls         every command line so far
"""
import json
import pathlib
import sys

prefix = pathlib.Path(sys.argv[0]).parent.parent
arguments = sys.argv[1:]
with open(prefix / "calls", "a") as calls:
    print(*arguments, file=calls)

status_file = prefix / "status.json"
if arguments == ["status", "--json"]:
    sys.stdout.write(status_file.read_text())
    sys.exit()

complaint = prefix / "complaint"
if complaint.exists():
    sys.exit(complaint.read_text())

status = json.loads(status_file.read_text())
command, value = arguments
if command == "autostart":
    status["autostart"] = value == "on"
for target in status["targets"]:
    if target["id"] == value:
        target["connected"] = command == "connect"
        target["outdated"] = target["incomplete"] = False
status_file.write_text(json.dumps(status))
