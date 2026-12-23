// SPDX-License-Identifier: GPL-3.0-or-later
#include "log.h"

#include "displaytext.h"

#include <QRegularExpression>

namespace vtoken {

Q_LOGGING_CATEGORY(lcCore, "vtoken.core", QtInfoMsg)

QString masked(const QString &text)
{
    // Hex, base64, GUIDs and user codes are runs of these characters that
    // contain digits. Without a digit a run is most likely an identifier or a
    // path, unless it is long.
    static const QRegularExpression suspicious(QStringLiteral("[\\w.%+-]+@[\\w.-]+"
                                                              "|(?=[a-zA-Z0-9+/_=-]*[0-9])[a-zA-Z0-9+/_=-]{12,}"
                                                              "|[a-zA-Z0-9+/_=-]{32,}"
                                                              "|[0-9]{4,}"));
    QString result;
    qsizetype copied = 0;
    for (const QRegularExpressionMatch &match : suspicious.globalMatch(text)) {
        result += QStringView(text).sliced(copied, match.capturedStart() - copied);
        result += QStringLiteral("<%1 characters>").arg(match.capturedLength());
        copied = match.capturedEnd();
    }
    return result + QStringView(text).sliced(copied);
}

QString loggable(const QByteArray &serverText)
{
    QString text = QString::fromUtf8(serverText.first(qMin(serverText.size(), 8192)));
    // Of an HTML error page only the title is worth a line.
    static const QRegularExpression title(QStringLiteral("<title[^>]*>([^<]+)"),
                                          QRegularExpression::CaseInsensitiveOption);
    if (const QRegularExpressionMatch match = title.match(text); match.hasMatch())
        text = match.captured(1);
    // Masked first: a secret cut in half would no longer look like one.
    return displayText(masked(text), 300);
}

QString loggableAddress(const QUrl &address)
{
    static const QRegularExpression id(QStringLiteral("[0-9a-fA-F-]{16,}"));
    const QByteArray encoded = address.toEncoded(QUrl::RemoveUserInfo | QUrl::RemoveQuery | QUrl::RemoveFragment);
    return displayText(QString::fromLatin1(encoded).replace(id, QStringLiteral("…")), 300);
}

} // namespace vtoken
