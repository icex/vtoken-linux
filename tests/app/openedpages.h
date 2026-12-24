// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QString>
#include <QTemporaryDir>

/// Takes the place of xdg-open and writes down the page that it should open, so that
/// no test starts a browser.
class OpenedPages
{
public:
    OpenedPages();
    ~OpenedPages();

    /// Waits for the next page.
    QString next();

private:
    QTemporaryDir m_directory;
    QByteArray m_path = qgetenv("PATH");
};
