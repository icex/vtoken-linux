// SPDX-License-Identifier: GPL-3.0-or-later
#include "openedpages.h"

#include <QFile>
#include <QTest>

OpenedPages::OpenedPages()
{
    QFile program(m_directory.filePath(QStringLiteral("xdg-open")));
    const QByteArray script = "#!/bin/sh\nprintf %s \"$1\" >\"$0.new\" && mv \"$0.new\" \"$0.page\"\n";
    if (!program.open(QFile::WriteOnly) || program.write(script) != script.size()
        || !program.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner))
        qFatal("Cannot write %s", qPrintable(program.fileName()));
    qputenv("PATH", QFile::encodeName(m_directory.path()) + ':' + m_path);
}

OpenedPages::~OpenedPages()
{
    qputenv("PATH", m_path);
}

QString OpenedPages::next()
{
    QFile page(m_directory.filePath(QStringLiteral("xdg-open.page")));
    if (!QTest::qWaitFor([&] { return page.exists(); }) || !page.open(QFile::ReadOnly))
        return {};
    const QString address = QString::fromUtf8(page.readAll());
    page.remove();
    return address;
}
