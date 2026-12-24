// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QTemporaryDir>
#include <QtTypes>

/// An installation prefix that contains only a stand-in for vtoken-setup, and
/// is where the code under test looks for programs while this object exists.
class FakeInstallation
{
public:
    FakeInstallation();
    ~FakeInstallation();

    /// What "vtoken-setup status --json" says from now on.
    void setStatus(const QByteArray &json);
    /// Makes all other commands fail with this message.
    void setComplaint(const QByteArray &message);
    /// The command lines since the last call.
    QStringList takeCalls();

    /// Adds or replaces a program with a shell script.
    void addProgram(const QString &name, const QByteArray &script);

private:
    QString path(const QString &name) const { return m_prefix.filePath(name); }

    QTemporaryDir m_prefix;
};

/// Answers of vtoken-setup: two browsers.
QByteArray nothingConnected();
QByteArray someConnected();
QByteArray partlyConnected();
