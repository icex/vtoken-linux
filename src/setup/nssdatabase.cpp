// SPDX-License-Identifier: GPL-3.0-or-later
#include "nssdatabase.h"

#include "environment.h"
#include "files.h"
#include "paths.h"
#include "snapfolder.h"

#include <QByteArrayList>
#include <QByteArrayView>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <utility>

namespace vtoken::setup::nssdatabase {
namespace {

constexpr char moduleName[] = "Paperless vToken (Linux)";
constexpr QByteArrayView nameKey = "name=";
constexpr QByteArrayView libraryKey = "library=";

/// The text file in which NSS keeps the modules of a database. Every module
/// has a block of "key=value" lines, and a blank line ends the block.
QString moduleListFile(const QString &directory)
{
    return directory + QStringLiteral("/pkcs11.txt");
}

struct ModuleList {
    QByteArray ours;    ///< our block; empty if we are not registered
    QByteArray others;  ///< all the rest, byte for byte
    QByteArray ignored; ///< the last block, if it is not ours and NSS ignores it
};

/// The one that begins there, with its end.
QByteArray lineAt(const QByteArray &text, qsizetype start)
{
    const qsizetype newline = text.indexOf('\n', start);
    return text.sliced(start, (newline < 0 ? text.size() : newline + 1) - start);
}

ModuleList split(const QByteArray &text)
{
    ModuleList list;
    QByteArray block;
    QByteArrayList names;
    // Two names mean that somebody forgot the blank line between two blocks.
    // Better leave ours in there than take the other one along.
    const auto isOurs = [&] { return names == QByteArrayList{moduleName}; };
    const auto finishBlock = [&] {
        (isOurs() ? list.ours : list.others) += std::exchange(block, {});
        names.clear();
    };
    for (qsizetype start = 0; start < text.size();) {
        const QByteArray line = lineAt(text, start);
        start += line.size();
        block += line;
        if (line == "\n" || line == "\r\n") // some editors write the second, and NSS accepts it
            finishBlock();
        else if (line.startsWith(nameKey))
            names += line.sliced(nameKey.size()).trimmed();
    }
    // NSS drops a block when the file ends in the middle of a line.
    if (block.endsWith('\n'))
        finishBlock();
    else if (!isOurs())
        list.ignored = block;
    return list;
}

QString libraryOf(const QByteArray &block)
{
    for (qsizetype start = 0; start < block.size();) {
        const QByteArray line = lineAt(block, start);
        start += line.size();
        if (line.startsWith(libraryKey))
            return QFile::decodeName(line.sliced(libraryKey.size()).trimmed());
    }
    return {};
}

/// The system's or, if it has none, the one that an AppImage brings along.
QString findModutil()
{
    const QString name = QStringLiteral("modutil");
    const QString installed = QStandardPaths::findExecutable(name);
    return installed.isEmpty() ? QStandardPaths::findExecutable(paths::program(name)) : installed;
}

void runModutil(const QString &directory, const QStringList &arguments)
{
    const QString modutil = findModutil();
    if (modutil.isEmpty()) {
        throw Failure(QStringLiteral("The program modutil is needed but not installed. It is in the package "
                                     "nss (Arch), libnss3-tools (Debian, Ubuntu), nss-tools (Fedora) or "
                                     "mozilla-nss-tools (openSUSE)."));
    }
    QProcess process;
    process.setProcessEnvironment(environmentForOthers());
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.setStandardInputFile(QProcess::nullDevice());
    process.start(modutil,
                  QStringList{QStringLiteral("-force"), QStringLiteral("-dbdir"), QStringLiteral("sql:") + directory}
                      + arguments);
    constexpr int timeoutMs = 30'000;
    if (!process.waitForFinished(timeoutMs)) {
        const QString reason = process.errorString();
        process.kill();
        process.waitForFinished();
        throw Failure(QStringLiteral("modutil did not do its work: %1").arg(reason));
    }
    if (process.exitStatus() != QProcess::NormalExit)
        throw Failure(QStringLiteral("modutil crashed."));
    if (process.exitCode() != 0)
        throw Failure(QString::fromLocal8Bit(process.readAll()).trimmed());
}

class ScratchDir : public QTemporaryDir
{
public:
    ScratchDir()
    {
        if (!isValid())
            throw Failure(QStringLiteral("Cannot create a temporary directory: %1").arg(errorString()));
    }
};

/// Lets modutil write our block, which also proves that NSS can load the
/// module: the installed one. A copy may be where a browser can change it, and
/// modutil is not confined like that browser.
///
/// modutil gets an empty database for that, never the browser's. Its "-add"
/// deletes blocks of other modules: those whose library or name begins like
/// ours, and a last one that somebody wrote by hand without a blank line after
/// it. In between, the file is missing. And it can report success although
/// nothing was written. All seen with NSS 3.135.
QByteArray makeBlock(const QString &module)
{
    const ScratchDir scratch;
    runModutil(scratch.path(), {QStringLiteral("-nocertdb"), QStringLiteral("-add"), QString::fromLatin1(moduleName),
                                QStringLiteral("-libfile"), paths::module()});
    const QByteArray block = split(readFile(moduleListFile(scratch.path()))).ours;
    if (block.isEmpty())
        throw Failure(QStringLiteral("modutil could not write to %1. Is the disk full?").arg(scratch.path()));
    QByteArrayList lines = block.split('\n');
    for (QByteArray &line : lines) {
        if (line.startsWith(libraryKey))
            line = libraryKey + QFile::encodeName(module);
    }
    return lines.join('\n');
}

/// Makes the files that a database without them lacks.
void create(const QString &directory)
{
    makeDirectory(directory);
    if (!snapfolder::contains(directory))
        return runModutil(directory, {QStringLiteral("-create")});
    // There, modutil would follow links.
    const ScratchDir scratch;
    runModutil(scratch.path(), {QStringLiteral("-create")});
    for (const QString &file : {QStringLiteral("/cert9.db"), QStringLiteral("/key4.db"), QStringLiteral("/pkcs11.txt")}) {
        if (!exists(directory + file))
            writeFile(directory + file, readFile(scratch.path() + file));
    }
}

} // namespace

State state(const QString &directory, const QString &module)
{
    const QString file = moduleListFile(directory);
    if (!exists(file))
        return State::NotConnected;
    const QByteArray ours = split(readFile(file)).ours;
    if (ours.isEmpty())
        return State::NotConnected;
    return compare(libraryOf(ours), module);
}

void connect(const QString &directory, const QString &module)
{
    // First of all, and even if we are registered already: when NSS cannot load
    // the module, the user should hear about it and keep the database as it is.
    const QByteArray block = makeBlock(module);
    if (state(directory, module) == State::Connected)
        return;

    const QString file = moduleListFile(directory);
    if (!exists(file))
        create(directory);
    if (!QFileInfo(file).isWritable()) // found out now, it does not leave a backup behind
        throw Failure(QStringLiteral("%1 is write-protected.").arg(file));
    const QByteArray before = readFile(file);
    const QString backup = file + QStringLiteral(".before-vtoken");
    if (!exists(backup))
        writeFile(backup, before);

    ModuleList list = split(before);
    if (!list.others.isEmpty() && !list.others.endsWith("\n\n") && !list.others.endsWith("\n\r\n"))
        list.others += '\n';
    // What NSS ignores stays at the end, or it would be active from now on.
    writeFile(file, list.others + block + list.ignored);
}

void disconnect(const QString &directory)
{
    const QString file = moduleListFile(directory);
    if (!exists(file))
        return;
    const QByteArray before = readFile(file);
    const ModuleList list = split(before);
    // This also takes away a block of ours that NSS ignores.
    if (const QByteArray after = list.others + list.ignored; after != before)
        writeFile(file, after);
}

} // namespace vtoken::setup::nssdatabase
