// SPDX-License-Identifier: GPL-3.0-or-later
#include "conversation.h"

#include "paths.h"
#include "signing_page.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>

#include <cstdio>

using namespace Qt::StringLiterals;

namespace {

constexpr qint64 kMaxPdfSize = 200LL * 1024 * 1024;

constexpr auto kTooLarge = "too-large"_L1;
constexpr auto kNotAPdf = "not-a-pdf"_L1;
constexpr auto kUnreadable = "unreadable"_L1;
constexpr auto kCannotStart = "cannot-start"_L1;
constexpr auto kBadMessage = "bad-message"_L1;

QJsonObject error(QLatin1StringView code)
{
    return {{"type"_L1, "error"_L1}, {"error"_L1, code}};
}

QJsonObject openPage(const QStringList &arguments)
{
    const QString url = startSigningPage(arguments);
    if (url.isEmpty())
        return error(kCannotStart);
    return {{"type"_L1, "page"_L1}, {"url"_L1, url}};
}

/// Like PDF readers, accepts a header anywhere in the first 1024 bytes.
bool isPdf(QFile &file)
{
    return file.seek(0) && file.read(1024).contains("%PDF-");
}

/// The name comes from a web server, and vtoken-sign shows it and saves under
/// it: keep the last part of a path, without invisible characters, not like an
/// option, and short enough for a file system even with something appended.
QString safeName(QString name)
{
    constexpr qsizetype maxBytes = 200;

    name.replace(u'\\', u'/');
    QString safe;
    for (const char32_t c : name.sliced(name.lastIndexOf(u'/') + 1).toUcs4()) {
        if (QChar::isSpace(c))
            safe += u' ';
        else if (QChar::isPrint(c))
            safe += QChar::fromUcs4(c);
    }
    safe = safe.simplified();
    while (safe.startsWith(u'-') || safe.startsWith(u' '))
        safe.removeFirst();
    if (safe.toUtf8().size() > maxBytes) {
        const QString suffix = safe.endsWith(".pdf"_L1, Qt::CaseInsensitive) ? safe.last(4) : QString();
        while (safe.toUtf8().size() + suffix.size() > maxBytes)
            safe.chop(safe.back().isLowSurrogate() ? 2 : 1);
        safe += suffix;
    }
    if (safe.isEmpty() || safe == "."_L1 || safe == ".."_L1)
        return u"document.pdf"_s;
    return safe;
}

QJsonObject openFile(const QString &path)
{
    if (!path.startsWith(u'/') || path.contains(QChar::Null))
        return error(kBadMessage);
    const QFileInfo info(path);
    if (info.exists() && !info.isFile())
        return error(kNotAPdf);
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return error(kUnreadable);
    if (file.size() > kMaxPdfSize)
        return error(kTooLarge);
    if (!isPdf(file))
        return error(kNotAPdf);
    return openPage({path});
}

} // namespace

std::optional<QJsonObject> Conversation::handle(const QByteArray &message)
{
    const QJsonObject object = QJsonDocument::fromJson(message).object();
    const QString type = object["type"_L1].toString();

    const bool partOfTransfer = type == "data"_L1 || type == "end"_L1;
    if (partOfTransfer != bool(transfer_)) {
        transfer_.reset();
        return error(kBadMessage);
    }
    if (type == "open"_L1)
        return openPage({});
    if (type == "file"_L1)
        return openFile(object["path"_L1].toString());
    if (type == "begin"_L1)
        return begin(object);
    if (type == "data"_L1)
        return append(object);
    if (type == "end"_L1)
        return finish();
    return error(kBadMessage);
}

std::optional<QJsonObject> Conversation::begin(const QJsonObject &message)
{
    const qint64 size = message["size"_L1].toInteger(-1);
    if (size < 0 || !message["name"_L1].isString())
        return error(kBadMessage);

    transfer_ = std::make_unique<Transfer>();
    transfer_->name = safeName(message["name"_L1].toString());
    transfer_->size = size;
    transfer_->isRefetched = message["refetched"_L1].toBool();
    if (size > kMaxPdfSize) {
        transfer_->problem = kTooLarge;
        return {};
    }
    const QString dir = vtoken::paths::runtimeDir();
    transfer_->file.setFileTemplate(dir + "/browser-XXXXXX.pdf"_L1);
    if (dir.isEmpty() || !transfer_->file.open()) {
        fprintf(stderr, "vtoken-browser-host: no temporary file: %s\n", qPrintable(transfer_->file.errorString()));
        transfer_->problem = kCannotStart;
    }
    return {};
}

std::optional<QJsonObject> Conversation::append(const QJsonObject &message)
{
    // After a problem the rest is read and dropped: if we stopped reading, the
    // browser would notice that before it noticed our answer.
    if (!transfer_->problem.isEmpty())
        return {};
    const auto [data, status] = QByteArray::fromBase64Encoding(message["base64"_L1].toString().toLatin1(),
                                                               QByteArray::AbortOnBase64DecodingErrors);
    if (status != QByteArray::Base64DecodingStatus::Ok
        || transfer_->file.pos() + data.size() > transfer_->size) {
        transfer_.reset();
        return error(kBadMessage);
    }
    if (transfer_->file.write(data) != data.size()) {
        fprintf(stderr, "vtoken-browser-host: temporary file: %s\n", qPrintable(transfer_->file.errorString()));
        transfer_->problem = kCannotStart;
    }
    return {};
}

QJsonObject Conversation::finish()
{
    const std::unique_ptr<Transfer> transfer = std::move(transfer_);
    QTemporaryFile &file = transfer->file;
    if (!transfer->problem.isEmpty())
        return error(transfer->problem);
    if (file.pos() != transfer->size)
        return error(kBadMessage);
    if (!file.flush()) {
        fprintf(stderr, "vtoken-browser-host: temporary file: %s\n", qPrintable(file.errorString()));
        return error(kCannotStart);
    }
    if (!isPdf(file))
        return error(kNotAPdf);

    QStringList arguments{u"--take"_s, u"--name"_s, transfer->name, file.fileName()};
    if (transfer->isRefetched)
        arguments.prepend(u"--refetched"_s);
    const QJsonObject answer = openPage(arguments);
    if (answer["type"_L1] == "page"_L1)
        file.setAutoRemove(false);
    return answer;
}
