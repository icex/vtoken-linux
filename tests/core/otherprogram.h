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
        : m_file(m_dir.filePath(name))
    {
        if (!QFile::copy(QStringLiteral(TEST_FAKE_PROGRAM), m_file))
            qFatal("%s cannot be created", qPrintable(m_file));
        start(request);
    }
    /// One more process of the same program.
    Program(const Program &other, const QByteArray &request)
        : m_file(other.m_file)
    {
        start(request);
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

    void hangUp() { m_process.kill(); }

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
    void start(const QByteArray &request)
    {
        m_process.start(m_file, {paths::socketPath()});
        ask(request);
    }

    const QTemporaryDir m_dir;
    const QString m_file;
    QProcess m_process;
    QByteArray m_answer;
};

} // namespace vtoken
