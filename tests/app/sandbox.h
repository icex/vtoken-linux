// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

/// Cuts a test off from the person who runs it: a home of its own, no D-Bus, no
/// display and no sounds. Create it before the QApplication.
class Sandbox
{
public:
    Sandbox()
    {
        const auto redirect = [this](const char *variable, const QString &directory) {
            QDir(m_root.path()).mkpath(directory);
            qputenv(variable, QFile::encodeName(m_root.filePath(directory)));
        };
        redirect("HOME", QStringLiteral("home"));
        redirect("XDG_CONFIG_HOME", QStringLiteral("home/.config"));
        redirect("XDG_DATA_HOME", QStringLiteral("home/.local/share"));
        redirect("XDG_STATE_HOME", QStringLiteral("home/.local/state"));
        redirect("XDG_CACHE_HOME", QStringLiteral("home/.cache"));
        redirect("XDG_RUNTIME_DIR", QStringLiteral("run"));
        qputenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent");
        qputenv("QT_QPA_PLATFORM", "offscreen");
        qputenv("LC_ALL", "en_US.UTF-8");
        for (const char *variable : {"DISPLAY", "WAYLAND_DISPLAY", "LANGUAGE", "QT_QPA_PLATFORMTHEME",
                                     "XDG_CURRENT_DESKTOP", "KDE_FULL_SESSION", "VTOKEN_PREFIX"})
            qunsetenv(variable);

        // KDE's message boxes have sounds.
        QFile events(m_root.filePath(QStringLiteral("home/.config/plasma_workspace.notifyrc")));
        if (!events.open(QFile::WriteOnly)
            || events.write("[Event/messageCritical]\nAction=None\n[Event/messageQuestion]\nAction=None\n") < 0)
            qFatal("Cannot write to %s", qPrintable(m_root.path()));
    }

private:
    QTemporaryDir m_root;
};

#define SANDBOXED_TEST_MAIN(TestClass)                                                                                 \
    int main(int argc, char *argv[])                                                                                   \
    {                                                                                                                  \
        const Sandbox sandbox;                                                                                         \
        QApplication app(argc, argv);                                                                                  \
        QCoreApplication::setApplicationName(QStringLiteral("vtoken"));                                                \
        TestClass test;                                                                                                \
        return QTest::qExec(&test, argc, argv);                                                                        \
    }
