// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QCoreApplication>
#include <QString>
#include <QTemporaryDir>
#include <QTest>

#include <functional>

namespace vtoken {

/// Gives a test program directories of its own, so that it can neither see nor
/// change anything of the user's. To be made before the QCoreApplication.
class Sandbox
{
public:
    Sandbox();

    static QString config(); ///< the base directories, as in XDG_CONFIG_HOME
    static QString data();
    static QString state();
    static QString cache();
    static QString runtime();

    /// As if the user had never started the app.
    static void clear();
    static void writeSettings(const QString &rootUrl, const QString &caFile, const QString &clientId = {});
    static void write(const QString &path, const QByteArray &content);
    static QByteArray read(const QString &path);

    /// What vtoken-setup does for the app when it connects or disconnects this browser.
    static void connectSnap(const QString &name);
    static void disconnectSnap(const QString &name);

private:
    QTemporaryDir m_dir;
};

/// QTest::qWaitFor() without its naps. They are only 10 ms, but there is one
/// between any two events, and a sign-in has dozens.
bool waitFor(const std::function<bool()> &condition);

/// main() of a test program that needs no other arguments.
template<typename Test>
int runTest(int argc, char *argv[])
{
    const Sandbox sandbox;
    const QCoreApplication app(argc, argv);
    Test test;
    return QTest::qExec(&test, argc, argv);
}

} // namespace vtoken
