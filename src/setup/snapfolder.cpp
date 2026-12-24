// SPDX-License-Identifier: GPL-3.0-or-later
#include "snapfolder.h"

#include "files.h"
#include "snaps.h"

#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QUuid>

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace vtoken::setup::snapfolder {
namespace {

/// Far more than there is in any file that we read. The browser could make one that takes
/// all the memory.
constexpr qsizetype maxSize = 16 * 1024 * 1024;

/// Of all files of one browser. The same large one could be in a thousand profiles.
constexpr qsizetype maxTotal = 4 * maxSize;

class Descriptor
{
public:
    explicit Descriptor(int number = -1) : m_number(number) {}
    Descriptor(Descriptor &&other) noexcept : m_number(std::exchange(other.m_number, -1)) {}
    Descriptor &operator=(Descriptor &&other) noexcept
    {
        std::swap(m_number, other.m_number);
        return *this;
    }
    ~Descriptor()
    {
        if (m_number >= 0)
            close(m_number);
    }

    bool isOpen() const { return m_number >= 0; }
    operator int() const { return m_number; }

private:
    int m_number;
};

[[noreturn]] void fail(const char *what, const QString &path)
{
    throw Failure(QStringLiteral("Cannot %1 %2: %3")
                      .arg(QLatin1StringView(what), path, QString::fromLocal8Bit(strerror(errno))));
}

/// The folder that this path is in, or empty.
QString folderOf(const QString &path)
{
    for (const snaps::Snap &snap : snaps::browsers) {
        const QString folder = snaps::folder(snap);
        for (const QString &name : {folder, QFileInfo(folder).canonicalFilePath()}) {
            if (!name.isEmpty() && path.startsWith(name + QLatin1Char('/')))
                return name;
        }
    }
    return {};
}

QString parentOf(const QString &path)
{
    return QFileInfo(path).path();
}

QByteArray nameOf(const QString &path)
{
    return QFile::encodeName(QFileInfo(path).fileName());
}

enum class IfMissing { Fail, Create };

/// Not open, with the reason in errno, if there is no such directory or a link on
/// the way. A null byte would end a name early, and "..\0x" be the directory above.
Descriptor openDirectory(const QString &path, IfMissing ifMissing = IfMissing::Fail)
{
    // A file in the folder itself is of no use to us.
    const QString folder = folderOf(path);
    if (folder.isEmpty() || path.contains(QChar::Null)) {
        errno = EACCES;
        return Descriptor();
    }
    Descriptor directory(open(QFile::encodeName(folder).constData(), O_PATH | O_DIRECTORY | O_CLOEXEC));
    for (const QString &part : path.sliced(folder.size()).split(QLatin1Char('/'), Qt::SkipEmptyParts)) {
        const QByteArray name = QFile::encodeName(part);
        if (!directory.isOpen())
            break;
        if (name == "..") {
            errno = EACCES;
            return Descriptor();
        }
        if (ifMissing == IfMissing::Create && mkdirat(directory, name.constData(), 0700) != 0 && errno != EEXIST)
            return Descriptor();
        directory = Descriptor(openat(directory, name.constData(), O_PATH | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
    }
    return directory;
}

/// False as well for a link.
bool isFile(int directory, const QByteArray &name, struct stat *info)
{
    return fstatat(directory, name.constData(), info, AT_SYMLINK_NOFOLLOW) == 0 && S_ISREG(info->st_mode);
}

bool writeAll(int file, const QByteArray &content)
{
    for (qsizetype done = 0; done < content.size();) {
        const ssize_t count = ::write(file, content.constData() + done, size_t(content.size() - done));
        if (count >= 0)
            done += count;
        else if (errno != EINTR)
            return false;
    }
    return fsync(file) == 0;
}

} // namespace

bool contains(const QString &path)
{
    return !folderOf(path).isEmpty();
}

bool exists(const QString &path)
{
    const Descriptor directory = openDirectory(parentOf(path));
    struct stat info;
    return directory.isOpen() && isFile(directory, nameOf(path), &info);
}

QByteArray read(const QString &path)
{
    const Descriptor directory = openDirectory(parentOf(path));
    if (!directory.isOpen())
        fail("read", path);
    // Without O_NONBLOCK, a pipe in its place would keep us waiting.
    const Descriptor descriptor(
        openat(directory, nameOf(path).constData(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
    struct stat info;
    if (!descriptor.isOpen() || fstat(descriptor, &info) != 0)
        fail("read", path);
    if (!S_ISREG(info.st_mode))
        throw Failure(QStringLiteral("Cannot read %1: it is not a file").arg(path));
    static QHash<QString, qsizetype> totals;
    qsizetype &total = totals[folderOf(path)];
    if (total >= maxTotal)
        throw Failure(QStringLiteral("Cannot read %1: there is too much in the folder of this browser").arg(path));
    QFile file;
    if (!file.open(descriptor, QIODevice::ReadOnly))
        throw Failure(QStringLiteral("Cannot read %1: %2").arg(path, file.errorString()));
    // The file may have grown in the meantime.
    const QByteArray content = info.st_size > maxSize ? QByteArray() : file.read(maxSize + 1);
    total += content.size();
    if (file.error() != QFileDevice::NoError)
        throw Failure(QStringLiteral("Cannot read %1: %2").arg(path, file.errorString()));
    if (info.st_size > maxSize || content.size() > maxSize)
        throw Failure(QStringLiteral("Cannot read %1: it is too large").arg(path));
    return content;
}

void write(const QString &path, const QByteArray &content)
{
    const Descriptor directory = openDirectory(parentOf(path));
    if (!directory.isOpen())
        fail("write", path);
    const QByteArray name = nameOf(path);
    const QByteArray temporary = name + '.' + QUuid::createUuid().toByteArray(QUuid::Id128);
    const Descriptor file(
        openat(directory, temporary.constData(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600));
    if (!file.isOpen())
        fail("write", path);
    struct stat old;
    const bool isWritten = writeAll(file, content)
        && (!isFile(directory, name, &old) || fchmod(file, old.st_mode & 0777) == 0)
        && renameat(directory, temporary.constData(), directory, name.constData()) == 0;
    if (!isWritten) {
        const int reason = errno;
        unlinkat(directory, temporary.constData(), 0);
        errno = reason;
        fail("write", path);
    }
}

void makeDirectory(const QString &path)
{
    if (!openDirectory(path, IfMissing::Create).isOpen())
        fail("create the directory", path);
}

void remove(const QString &path)
{
    const Descriptor directory = openDirectory(parentOf(path));
    if (!directory.isOpen() && errno == ENOENT)
        return;
    if (!directory.isOpen() || (unlinkat(directory, nameOf(path).constData(), 0) != 0 && errno != ENOENT))
        fail("remove", path);
    if (const Descriptor above = openDirectory(parentOf(parentOf(path))); above.isOpen())
        unlinkat(above, nameOf(parentOf(path)).constData(), AT_REMOVEDIR);
}

} // namespace vtoken::setup::snapfolder
