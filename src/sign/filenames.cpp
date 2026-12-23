// SPDX-License-Identifier: GPL-3.0-or-later
#include "filenames.h"

#include "http.h"
#include "logging.h"

#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QUrl>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace vtoken::sign {

namespace {

/// What file systems accept, less some room for a number.
constexpr qsizetype LongestName = 255 - 10;

QString shortened(const QString &text, qsizetype bytes)
{
    QByteArray utf8 = text.toUtf8();
    if (utf8.size() <= bytes)
        return text;
    // Not in the middle of a character.
    while (bytes > 0 && (utf8.at(bytes) & 0xC0) == 0x80)
        --bytes;
    return QString::fromUtf8(utf8.first(bytes));
}

QString withoutPdfSuffix(const QString &name)
{
    const auto suffix = QLatin1StringView(".pdf");
    return name.endsWith(suffix, Qt::CaseInsensitive) ? name.chopped(suffix.size()) : name;
}

/// Returns 0 or an errno.
int writeAndClose(int file, const QByteArray &content)
{
    int problem = 0;
    for (qsizetype written = 0; written < content.size() && problem == 0;) {
        const ssize_t count = write(file, content.constData() + written, size_t(content.size() - written));
        if (count >= 0)
            written += count;
        else if (errno != EINTR)
            problem = errno;
    }
    if (problem == 0 && fsync(file) != 0)
        problem = errno;
    if (close(file) != 0 && problem == 0)
        problem = errno;
    return problem;
}

} // namespace

QString safeFileName(const QString &name)
{
    QString path = name;
    path.replace(QLatin1Char('\\'), QLatin1Char('/'));
    QString result;
    for (const char32_t character : path.sliced(path.lastIndexOf(QLatin1Char('/')) + 1).toUcs4()) {
        if (QChar::isPrint(character))
            result += QChar::fromUcs4(character);
    }
    result = shortened(result.trimmed(), LongestName);
    return result.isEmpty() ? QStringLiteral("document.pdf") : result;
}

QString signedFileName(const QString &name, const QString &language)
{
    static const QHash<QString, QString> endings{
        {QStringLiteral("fr"), QStringLiteral("-signé.pdf")},
        {QStringLiteral("ro"), QStringLiteral("-semnat.pdf")},
        {QStringLiteral("sq"), QStringLiteral("-nënshkruar.pdf")},
    };
    const QString ending = endings.value(language, QStringLiteral("-signed.pdf"));
    return shortened(withoutPdfSuffix(name), LongestName - ending.toUtf8().size()) + ending;
}

QByteArray attachment(const QString &fileName)
{
    // The plain form is for programs that do not know the encoded one.
    QByteArray plain;
    for (const QChar character : fileName) {
        const char latin = character.toLatin1();
        plain += latin >= ' ' && latin <= '~' && !std::strchr("\"\\%", latin) ? latin : '_';
    }
    return "attachment; filename=\"" + plain + "\"; filename*=UTF-8''" + QUrl::toPercentEncoding(fileName);
}

QString saveNextTo(const QString &original, const QString &fileName, const QByteArray &content)
{
    // A copy of a private document must not be less private.
    struct stat info;
    const bool known = stat(QFile::encodeName(original).constData(), &info) == 0;
    const mode_t mode = known ? (info.st_mode & 0666) | 0600 : 0600;

    const QString base = QFileInfo(original).absolutePath() + QLatin1Char('/') + withoutPdfSuffix(fileName);
    for (int number = 0;; ++number) {
        const QString path =
            base + (number > 0 ? QStringLiteral(" (%1)").arg(number) : QString()) + QStringLiteral(".pdf");
        const QByteArray native = QFile::encodeName(path);
        const int file = open(native.constData(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, mode);
        if (file < 0 && errno == EEXIST)
            continue;
        const int problem = file < 0 ? errno : writeAndClose(file, content);
        if (problem == 0)
            return path;
        qCWarning(signLog, "Cannot save the signed document: %s", std::strerror(problem));
        if (file >= 0)
            unlink(native.constData());
        throw errors::writeFailed;
    }
}

} // namespace vtoken::sign
