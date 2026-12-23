// SPDX-License-Identifier: GPL-3.0-or-later
//
// Stands for whatever the user is working with when the popup appears: a
// maximised window that wants the keyboard.
#include <QApplication>
#include <QPlainTextEdit>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QPlainTextEdit window;
    window.setWindowTitle(QStringLiteral("Other program"));
    window.showMaximized();
    return QApplication::exec();
}
