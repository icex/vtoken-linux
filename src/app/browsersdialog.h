// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "setuptool.h"

#include <QDialog>

class QLabel;
class QPushButton;
class QVBoxLayout;

namespace vtoken {

class SignalLabel;
class Tile;

/// Lists the browsers that vtoken-setup knows and connects or disconnects them
/// one at a time. Nothing is changed without a click.
class BrowsersDialog : public QDialog
{
    Q_OBJECT

public:
    explicit BrowsersDialog(SetupTool &setup, QWidget *parent = nullptr);

protected:
    void changeEvent(QEvent *event) override;

private:
    class Row;

    void updateEverything();
    void updateRows();
    void change(const SetupTool::Target &target, bool connected);
    void showProblem(const QString &message);

    SetupTool &m_setup;
    QList<Row *> m_rows;

    QLabel *m_introduction;
    SignalLabel *m_searching;
    QVBoxLayout *m_rowLayout;
    QLabel *m_sandboxed; ///< browsers that cannot be connected
    Tile *m_problem;
    QLabel *m_problemText;
    SignalLabel *m_note;
    QPushButton *m_close;
};

} // namespace vtoken
