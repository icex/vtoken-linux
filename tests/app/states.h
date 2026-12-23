// SPDX-License-Identifier: GPL-3.0-or-later
//
// Every window in every state, to look at (uidemo) and to check (test_layout).
#pragma once

#include "fakeagent.h"
#include "setuptool.h"

#include <QWidget>

#include <functional>
#include <memory>

struct UiState {
    QString name;           ///< such as "code-wrong"
    QByteArray setupStatus; ///< what vtoken-setup says about the browsers
    std::function<std::shared_ptr<QWidget>(FakeAgent &, vtoken::SetupTool &)> create;
};

const QList<UiState> &uiStates();
