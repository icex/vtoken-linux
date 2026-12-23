// SPDX-License-Identifier: GPL-3.0-or-later
//
// How the browser extension and vtoken-browser-host name each other. For the
// host and for vtoken-setup, which writes the native messaging manifests.
#pragma once

/// Follows from "key" in src/browser/extension/manifest.json, so it is the same
/// wherever the extension is loaded from. tests/browser compares the two.
#define VTOKEN_EXTENSION_ID "lmkckeapgjbhggolkmhbdhgipiglpbge"

/// What browsers pass to the host as its first argument, and what belongs into
/// "allowed_origins" of the native messaging manifest.
#define VTOKEN_EXTENSION_ORIGIN "chrome-extension://" VTOKEN_EXTENSION_ID "/"

/// "name" in the native messaging manifest, and the manifest's file name
/// without ".json".
#define VTOKEN_NATIVE_HOST_NAME "local.vtoken.sign"
