// SPDX-License-Identifier: GPL-3.0-or-later
#include "modulecopy.h"

#include "files.h"
#include "paths.h"

#include <QFileInfo>
#include <QStandardPaths>

namespace vtoken::setup::modulecopy {

QString forEverybody()
{
    if (paths::appImage().isEmpty())
        return paths::module();
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
        + QStringLiteral("/vtoken/" VTOKEN_MODULE_FILE);
}

bool isCopy(const QString &path)
{
    return path != paths::module();
}

void provide(const QString &path)
{
    const QByteArray module = readFile(paths::module());
    if (exists(path) && readFile(path) == module)
        return;
    makeDirectory(QFileInfo(path).path());
    writeFile(path, module);
}

void remove(const QString &path)
{
    removeFile(path);
}

} // namespace vtoken::setup::modulecopy
