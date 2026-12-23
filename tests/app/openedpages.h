// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDesktopServices>
#include <QObject>
#include <QStringList>
#include <QUrl>

#include <utility>

/// Writes down the pages that would be opened, so that no test starts a browser.
class OpenedPages : public QObject
{
    Q_OBJECT

public:
    OpenedPages()
    {
        for (const QString &scheme : {QStringLiteral("https"), QStringLiteral("http"), QStringLiteral("file")})
            QDesktopServices::setUrlHandler(scheme, this, "open");
    }

    QStringList take() { return std::exchange(m_pages, {}); }

public Q_SLOTS:
    void open(const QUrl &url) { m_pages << url.toString(); }

private:
    QStringList m_pages;
};
