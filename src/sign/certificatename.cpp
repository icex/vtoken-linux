// SPDX-License-Identifier: GPL-3.0-or-later
#include "certificatename.h"

namespace vtoken::sign {

QString withoutEscapes(QString nssName)
{
    for (qsizetype at = 0; (at = nssName.indexOf(QLatin1Char('\\'), at)) >= 0; ++at) {
        const QStringView rest = QStringView(nssName).sliced(at + 1);
        if (rest.startsWith(QLatin1Char('"')) || rest.startsWith(QLatin1Char('\\')))
            nssName.remove(at, 1);
    }
    return nssName;
}

} // namespace vtoken::sign
