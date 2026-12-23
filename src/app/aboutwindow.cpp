// SPDX-License-Identifier: GPL-3.0-or-later
#include "aboutwindow.h"

#include "contentsize.h"
#include "dialogs.h"
#include "links.h"
#include "vtoken_config.h"
#include "widgets.h"

#include <KLocalizedString>

#include <QEvent>
#include <QHBoxLayout>
#include <QVBoxLayout>

namespace vtoken {

AboutWindow::AboutWindow(const QString &logFile, QWidget *parent)
    : QDialog(parent)
{
    setObjectName(QStringLiteral("aboutWindow"));

    auto *icon = new IconView(96);
    icon->setIcon(appIcon());
    auto *name = new QLabel(QStringLiteral("vTOKEN for Linux"));
    setTextSize(name, 20, QFont::Medium);
    m_version = new QLabel;
    m_purpose = new QLabel;
    m_unofficial = new QLabel;
    m_unofficial->setObjectName(QStringLiteral("unofficialText"));
    m_license = new SignalLabel(KColorScheme::InactiveText);
    for (QLabel *label : {m_version, m_purpose, m_license})
        setTextSize(label, 14);
    setTextSize(m_unofficial, 14, QFont::DemiBold);

    auto *webSign = new LinkButton(14);
    webSign->setText(links::webSign().toString());
    connect(webSign, &QPushButton::clicked, this, [] { openPage(links::webSign()); });
    m_log = new LinkButton(14);
    m_log->setObjectName(QStringLiteral("logLink"));
    connect(m_log, &QPushButton::clicked, this, [logFile] { openPage(QUrl::fromLocalFile(logFile)); });
    auto *linkRow = new QHBoxLayout;
    linkRow->setSpacing(16);
    linkRow->addWidget(webSign);
    linkRow->addWidget(m_log);
    linkRow->addStretch();

    m_close = new PrimaryButton({100, 40}, 16);
    m_close->setDefault(true);
    connect(m_close, &QPushButton::clicked, this, &QDialog::accept);

    auto *texts = new QVBoxLayout;
    texts->setSpacing(12);
    texts->addWidget(name);
    for (QLabel *label : {m_version, m_purpose, m_unofficial, m_license}) {
        label->setWordWrap(true);
        label->setFixedWidth(340);
        texts->addWidget(label);
    }
    texts->addLayout(linkRow);
    texts->addSpacing(4);
    texts->addWidget(m_close, 0, Qt::AlignRight);

    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(24, 24, 24, 24);
    layout->setSpacing(24);
    layout->addWidget(icon, 0, Qt::AlignTop);
    layout->addLayout(texts);
    fitToContent(this);
    updateTexts();
}

void AboutWindow::updateTexts()
{
    setWindowTitle(i18nc("@title:window", "About vTOKEN"));
    m_version->setText(i18nc("@info", "Version %1", QStringLiteral(VTOKEN_VERSION)));
    m_purpose->setText(i18nc("@info", "Lets you use a certSIGN Paperless vToken certificate on Linux, to log in to "
                                      "websites and to sign PDF files."));
    m_unofficial->setText(i18nc("@info", "This is an unofficial app. It is not made or endorsed by certSIGN."));
    m_license->setText(i18nc("@info", "Free software under the GNU General Public License, version 3 or later."));
    m_log->setText(i18nc("@action:button opens a file", "Log file"));
    m_close->setText(i18nc("@action:button", "Close"));
}

void AboutWindow::changeEvent(QEvent *event)
{
    QDialog::changeEvent(event);
    if (event->type() == QEvent::LanguageChange)
        updateTexts();
}

} // namespace vtoken
