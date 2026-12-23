// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDialog>

class QLabel;

namespace vtoken {

class LinkButton;

/// Says what this app is and, above all, what it is not: certSIGN's.
class AboutWindow : public QDialog
{
    Q_OBJECT

public:
    explicit AboutWindow(const QString &logFile, QWidget *parent = nullptr);

protected:
    void changeEvent(QEvent *event) override;

private:
    void updateTexts();

    QLabel *m_version;
    QLabel *m_purpose;
    QLabel *m_unofficial;
    QLabel *m_license;
    LinkButton *m_log;
    QPushButton *m_close;
};

} // namespace vtoken
