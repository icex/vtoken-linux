// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "moduleclient.h"
#include "paths.h"

#include <QFile>
#include <QProcess>
#include <QTemporaryDir>

namespace vtoken {

/// Another process, under a name of its own, that asks for something, and then
/// perhaps for more.
class Program
{
public:
    Program(const QString &name, const QByteArray &request)
    {
        const QString file = m_dir.filePath(name);
        if (!QFile::copy(QStringLiteral(TEST_FAKE_PROGRAM), file))
            qFatal("%s cannot be created", qPrintable(file));
        m_process.start(file, {paths::socketPath()});
        ask(request);
    }
    ~Program()
    {
        m_process.kill();
        m_process.waitForFinished();
    }

    /// Not before the answer to the last request.
    void ask(const QByteArray &request)
    {
        m_answer.clear();
        m_process.write(request);
    }

    /// Of the answer to the last request, or -1 while there is none.
    int status()
    {
        m_answer += m_process.readAllStandardOutput();
        PayloadReader reader(m_answer.mid(8));
        const quint32 status = reader.number();
        reader.blob(); // the payload, after its length
        return reader.atEnd() ? int(status) : -1;
    }

private:
    QTemporaryDir m_dir;
    QProcess m_process;
    QByteArray m_answer;
};

} // namespace vtoken
