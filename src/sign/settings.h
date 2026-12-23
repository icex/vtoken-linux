// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QJsonObject>
#include <QString>

namespace vtoken::sign {

/// The language of the app: "en", "ro", "fr" or "sq".
QString language();

/// What the signing page wants to remember. Empty if there is nothing usable.
QJsonObject loadPrefs();
/// Throws errors::writeFailed.
void savePrefs(const QJsonObject &prefs);

} // namespace vtoken::sign
