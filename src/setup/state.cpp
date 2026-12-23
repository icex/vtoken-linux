// SPDX-License-Identifier: GPL-3.0-or-later
#include "state.h"

#include <QFileInfo>

namespace vtoken::setup {

State compare(const QString &registered, const QString &ours)
{
    const QString canonical = QFileInfo(registered).canonicalFilePath(); // empty if there is no such file
    if (registered == ours || (!canonical.isEmpty() && canonical == QFileInfo(ours).canonicalFilePath()))
        return State::Connected;
    return canonical.isEmpty() ? State::Outdated : State::OtherInstallation;
}

} // namespace vtoken::setup
