// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QProcessEnvironment>
#include <QStringList>

namespace vtoken::sign {

/// Starts a program that lives on without us. It gets none of our input and
/// output, because whoever started us may be waiting for the end of that.
bool launch(const QString &program, const QStringList &arguments, const QProcessEnvironment &environment);

} // namespace vtoken::sign
