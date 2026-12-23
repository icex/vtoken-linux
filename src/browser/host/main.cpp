// SPDX-License-Identifier: GPL-3.0-or-later
//
// vtoken-browser-host takes a PDF from the browser extension and opens the
// signing page with it. The browser starts it and talks to it on stdin and
// stdout ("native messaging"): each message is JSON behind its length, a
// 32-bit number in native byte order.
//
// Only our own extension can connect, but what it passes on was chosen by a
// web site, so nothing in a message is trusted.
#include "conversation.h"
#include "extension_id.h"

#include <QJsonDocument>

#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <unistd.h>

namespace {

/// Enough for 512 KiB of PDF in base64, the most that comes in one message.
constexpr quint32 kMaxMessageSize = 1024 * 1024;

/// False if the browser hangs up before that.
bool readFully(void *buffer, size_t size)
{
    auto *next = static_cast<char *>(buffer);
    while (size > 0) {
        const ssize_t count = read(STDIN_FILENO, next, size);
        if (count < 0 && errno == EINTR)
            continue;
        if (count <= 0)
            return false;
        next += count;
        size -= size_t(count);
    }
    return true;
}

bool send(const QJsonObject &message)
{
    const QByteArray json = QJsonDocument(message).toJson(QJsonDocument::Compact);
    const quint32 length = quint32(json.size());
    const QByteArray frame = QByteArray(reinterpret_cast<const char *>(&length), sizeof length) + json;
    for (qsizetype sent = 0; sent < frame.size();) {
        const ssize_t count = write(STDOUT_FILENO, frame.constData() + sent, size_t(frame.size() - sent));
        if (count < 0 && errno == EINTR)
            continue;
        if (count < 0)
            return false;
        sent += count;
    }
    return true;
}

} // namespace

int main(int argc, char **argv)
{
    if (argc < 2 || strcmp(argv[1], VTOKEN_EXTENSION_ORIGIN) != 0) {
        fputs("vtoken-browser-host is started by the browser, for the vTOKEN extension only.\n", stderr);
        return 2;
    }
    // The browser may be gone when we answer. That must not kill us while there
    // is a temporary file to delete.
    signal(SIGPIPE, SIG_IGN);

    Conversation conversation;
    for (quint32 length; readFully(&length, sizeof length);) {
        QByteArray message;
        if (length > kMaxMessageSize) {
            send({{QStringLiteral("type"), QStringLiteral("error")},
                  {QStringLiteral("error"), QStringLiteral("bad-message")}});
            return 1;
        }
        message.resize(length);
        if (!readFully(message.data(), length))
            break;
        const std::optional<QJsonObject> answer = conversation.handle(message);
        if (answer && !send(*answer))
            break;
    }
    return 0;
}
