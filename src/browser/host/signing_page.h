// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>
#include <QStringList>

/// Runs vtoken-sign with these arguments and returns the address of its page.
/// Empty if there is none, for whatever reason.
QString startSigningPage(const QStringList &arguments);
