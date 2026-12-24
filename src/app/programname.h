// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <KLocalizedString>

#include <QRegularExpression>
#include <QString>

namespace vtoken {

/// What our texts call a program. If we know only the name of its file, that gets
/// quotation marks: anybody can choose one, and it could read like a sentence of ours.
inline QString programName(const QString &name, bool isFileName)
{
    if (!isFileName)
        return name;
    // Nor may it end the quotation by itself.
    static const QRegularExpression quotationMarks(QStringLiteral("[\"„‚\\p{Pi}\\p{Pf}]"));
    return i18nc("@info %1 is the file name of a program", "“%1”",
                 QString(name).replace(quotationMarks, QStringLiteral("'")));
}

} // namespace vtoken
