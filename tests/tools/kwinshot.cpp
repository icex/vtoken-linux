// SPDX-License-Identifier: GPL-3.0-or-later
//
// kwinshot OUT.png: saves what the current KWin session shows. For use inside
// private-session.sh, which turns off KWin's permission check for this.
#include <QDBusInterface>
#include <QDBusReply>
#include <QDBusUnixFileDescriptor>
#include <QFile>
#include <QGuiApplication>
#include <QImage>

#include <cstdio>
#include <fcntl.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    int ends[2];
    if (argc != 2 || pipe2(ends, O_CLOEXEC) != 0) {
        fputs("usage: kwinshot OUT.png\n", stderr);
        return 2;
    }
    QDBusInterface kwin(QStringLiteral("org.kde.KWin"), QStringLiteral("/org/kde/KWin/ScreenShot2"),
                        QStringLiteral("org.kde.KWin.ScreenShot2"));
    const QVariantMap options{{QStringLiteral("include-cursor"), false},
                              {QStringLiteral("hide-caller-windows"), false},
                              {QStringLiteral("native-resolution"), true}};
    const QDBusReply<QVariantMap> reply = kwin.call(QStringLiteral("CaptureWorkspace"), options,
                                                    QVariant::fromValue(QDBusUnixFileDescriptor(ends[1])));
    close(ends[1]);
    if (!reply.isValid()) {
        fprintf(stderr, "kwinshot: %s\n", qPrintable(reply.error().message()));
        return 1;
    }
    QByteArray pixels;
    char buffer[65536];
    for (ssize_t n; (n = read(ends[0], buffer, sizeof buffer)) > 0;)
        pixels.append(buffer, n);
    const QVariantMap info = reply.value();
    const int width = info.value(QStringLiteral("width")).toInt();
    const int height = info.value(QStringLiteral("height")).toInt();
    const int stride = info.value(QStringLiteral("stride")).toInt();
    if (width <= 0 || height <= 0 || pixels.size() < qsizetype(stride) * height) {
        fputs("kwinshot: KWin sent an incomplete image\n", stderr);
        return 1;
    }
    const QImage image(reinterpret_cast<const uchar *>(pixels.constData()), width, height, stride,
                       QImage::Format(info.value(QStringLiteral("format")).toInt()));
    return image.save(QFile::decodeName(argv[1])) ? 0 : 1;
}
