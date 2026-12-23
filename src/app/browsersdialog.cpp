// SPDX-License-Identifier: GPL-3.0-or-later
#include "browsersdialog.h"

#include "contentsize.h"
#include "widgets.h"

#include <KLocalizedString>

#include <QClipboard>
#include <QEvent>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QVBoxLayout>

#include <algorithm>

namespace vtoken {

namespace {

/// Whether the target uses this copy of vTOKEN. Then it can be disconnected,
/// otherwise it can be connected.
bool isInUse(const SetupTool::Target &target)
{
    return target.connected && !target.outdated;
}

QIcon targetIcon(const SetupTool::Target &target)
{
    QStringList names;
    if (target.isExtension)
        names = {QStringLiteral("application-pdf")};
    else if (target.id == QLatin1StringView("firefox"))
        names = {QStringLiteral("firefox"), QStringLiteral("firefox-esr")};
    else
        names = {QStringLiteral("brave-desktop"), QStringLiteral("brave-browser"), QStringLiteral("chromium"),
                 QStringLiteral("google-chrome")};
    for (const QString &name : std::as_const(names)) {
        if (QIcon::hasThemeIcon(name))
            return QIcon::fromTheme(name);
    }
    return QIcon::fromTheme(QStringLiteral("internet-web-browser"));
}

} // namespace

/// One browser, or the button for signing PDFs, which needs one more step in
/// the browser itself.
class BrowsersDialog::Row : public QWidget
{
public:
    Row();

    void show(const SetupTool::Target &target, bool canChange);

    const SetupTool::Target &target() const { return m_target; }
    /// Connects or disconnects, see isInUse().
    QPushButton *button() const { return m_button; }

private:
    SetupTool::Target m_target;
    IconView *m_icon;
    QLabel *m_name;
    SignalLabel *m_state;
    QPushButton *m_button;
    QWidget *m_nextStep;
    QLabel *m_nextStepText;
    QLabel *m_folder;
    LinkButton *m_copyFolder;
};

BrowsersDialog::Row::Row()
    : m_icon(new IconView(32))
    , m_name(new QLabel)
    , m_state(new SignalLabel(KColorScheme::InactiveText))
    , m_button(new QPushButton)
    , m_nextStep(new QWidget)
    , m_nextStepText(new QLabel)
    , m_folder(new QLabel)
    , m_copyFolder(new LinkButton(13))
{
    setTextSize(m_name, 15, QFont::Medium);
    m_name->setTextFormat(Qt::PlainText);
    m_name->setWordWrap(true);
    setTextSize(m_state, 13);
    m_state->setWordWrap(true);
    m_button->setAutoDefault(true);

    setTextSize(m_nextStepText, 13);
    m_nextStepText->setWordWrap(true);
    setTextSize(m_folder, 13);
    m_folder->setTextFormat(Qt::PlainText);
    m_folder->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_folder->setWordWrap(true);
    connect(m_copyFolder, &QPushButton::clicked, this,
            [this] { QGuiApplication::clipboard()->setText(m_target.folder); });
    auto *nextStep = new QVBoxLayout(m_nextStep);
    nextStep->setContentsMargins(0, 8, 0, 0);
    nextStep->setSpacing(4);
    nextStep->addWidget(m_nextStepText);
    nextStep->addWidget(m_folder);
    nextStep->addWidget(m_copyFolder);

    auto *texts = new QVBoxLayout;
    texts->setSpacing(2);
    texts->addWidget(m_name);
    texts->addWidget(m_state);
    texts->addWidget(m_nextStep);

    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins({});
    layout->setSpacing(12);
    layout->addWidget(m_icon, 0, Qt::AlignTop);
    layout->addLayout(texts, 1);
    layout->addWidget(m_button, 0, Qt::AlignTop);
}

void BrowsersDialog::Row::show(const SetupTool::Target &target, bool canChange)
{
    m_target = target;
    const bool isConnected = isInUse(target);

    m_icon->setIcon(targetIcon(target));
    m_name->setText(target.isExtension
                        ? i18nc("@label %1 is one or more browsers", "PDF signing button in %1", target.name)
                        : target.name);
    m_state->setRole(isConnected ? KColorScheme::PositiveText
                     : target.outdated ? KColorScheme::NeutralText
                                       : KColorScheme::InactiveText);
    m_state->setText(isConnected ? i18nc("@info:status of a browser", "Connected")
                     : target.outdated ? i18nc("@info:status of a browser", "Connected to another copy of vTOKEN")
                                       : i18nc("@info:status of a browser", "Not connected"));
    // Tests and screen readers find the button by what it does.
    m_button->setObjectName((isConnected ? QStringLiteral("disconnect:") : QStringLiteral("connect:")) + target.id);
    m_button->setText(isConnected ? i18nc("@action:button", "Disconnect") : i18nc("@action:button", "Connect"));
    m_button->setAccessibleDescription(m_name->text());
    m_button->setEnabled(canChange);

    m_nextStepText->setText(i18nc("@info the quoted words are from Chromium's extensions page",
                                  "One more step, in the browser: open the page “Extensions”, switch on “Developer "
                                  "mode” and leave it on, press “Load unpacked” and choose this folder:"));
    m_folder->setText(target.folder);
    m_copyFolder->setText(i18nc("@action:button", "Copy the folder's path"));
    m_nextStep->setVisible(target.isExtension && isConnected && !target.folder.isEmpty());
}

BrowsersDialog::BrowsersDialog(SetupTool &setup, QWidget *parent)
    : QDialog(parent)
    , m_setup(setup)
    , m_introduction(new QLabel)
    , m_searching(new SignalLabel(KColorScheme::InactiveText))
    , m_rowLayout(new QVBoxLayout)
    , m_sandboxed(new QLabel)
    , m_problem(new Tile(Tile::Shape::Box, KColorScheme::NegativeBackground))
    , m_problemText(new QLabel)
    , m_note(new SignalLabel(KColorScheme::InactiveText))
    , m_close(new QPushButton)
{
    setObjectName(QStringLiteral("browsersDialog"));

    for (QLabel *label : {m_introduction, static_cast<QLabel *>(m_searching), m_sandboxed, m_problemText,
                          static_cast<QLabel *>(m_note)}) {
        setTextSize(label, 14);
        label->setWordWrap(true);
    }
    m_sandboxed->setObjectName(QStringLiteral("sandboxedText"));
    m_sandboxed->setTextFormat(Qt::PlainText);
    m_sandboxed->hide();
    m_problemText->setObjectName(QStringLiteral("browsersProblem"));
    m_problemText->setTextFormat(Qt::PlainText);
    m_problemText->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto *problem = new QVBoxLayout(m_problem);
    problem->setContentsMargins(12, 12, 12, 12);
    problem->addWidget(m_problemText);
    m_problem->hide();
    m_rowLayout->setSpacing(16);
    m_close->setObjectName(QStringLiteral("closeButton"));
    m_close->setDefault(true);
    connect(m_close, &QPushButton::clicked, this, &QDialog::accept);

    auto *content = new QWidget;
    content->setFixedWidth(460);
    auto *column = new QVBoxLayout(content);
    column->setContentsMargins({});
    column->setSpacing(20);
    column->addWidget(m_introduction);
    column->addWidget(m_searching);
    column->addLayout(m_rowLayout);
    column->addWidget(m_sandboxed);
    column->addWidget(m_problem);
    column->addWidget(m_note);
    column->addWidget(m_close, 0, Qt::AlignRight);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 24, 24, 24);
    layout->addWidget(content);
    fitToContent(this);

    connect(&m_setup, &SetupTool::changed, this, &BrowsersDialog::updateEverything);
    connect(&m_setup, &SetupTool::failed, this, [this](SetupTool::Command command, const QString &message) {
        if (command != SetupTool::Command::Autostart) // that belongs to the tray menu
            showProblem(message);
    });
    updateEverything();
    m_setup.refresh();
}

void BrowsersDialog::showProblem(const QString &message)
{
    m_problemText->setText(message);
    m_problem->show();
}

void BrowsersDialog::updateEverything()
{
    setWindowTitle(i18nc("@title:window", "Connect browsers"));
    m_introduction->setText(i18nc("@info", "A connected browser can use your certificate, for example to log in to "
                                           "ANAF. You confirm each use with a code."));
    m_searching->setText(i18nc("@info:status", "Looking for browsers…"));
    m_searching->setVisible(!m_setup.status() && m_setup.isBusy());
    m_note->setText(i18nc("@info", "Restart a browser after you have connected or disconnected it."));
    m_close->setText(i18nc("@action:button", "Close"));
    updateRows();
}

void BrowsersDialog::updateRows()
{
    if (!m_setup.status())
        return;
    const SetupTool::Status &status = *m_setup.status();
    if (!status.moduleExists)
        showProblem(i18nc("@info", "A part of vTOKEN that browsers need is missing. Please install vTOKEN again."));

    QStringList sandboxed;
    for (const SetupTool::SandboxedBrowser &browser : status.sandboxed) {
        sandboxed.append(i18nc("@info %1 is a browser, %2 is Flatpak or Snap",
                               "%1 from %2 cannot be connected. Please install it from your distribution's packages "
                               "instead.", browser.name, browser.system));
    }
    m_sandboxed->setText(sandboxed.join(QLatin1Char('\n')));
    m_sandboxed->setVisible(!sandboxed.isEmpty());

    while (m_rows.size() > status.targets.size())
        delete m_rows.takeLast();
    while (m_rows.size() < status.targets.size()) {
        auto *row = new Row;
        connect(row->button(), &QPushButton::clicked, this, [this, row] { change(row->target()); });
        m_rowLayout->addWidget(row);
        m_rows.append(row);
    }
    for (qsizetype i = 0; i < m_rows.size(); ++i)
        m_rows.at(i)->show(status.targets.at(i), status.moduleExists && !m_setup.isBusy());
}

void BrowsersDialog::change(const SetupTool::Target &target)
{
    m_problem->hide(); // it was about an earlier try
    if (isInUse(target))
        m_setup.disconnectTarget(target.id);
    else
        m_setup.connectTarget(target.id);
}

void BrowsersDialog::changeEvent(QEvent *event)
{
    QDialog::changeEvent(event);
    if (event->type() == QEvent::LanguageChange)
        updateEverything();
}

} // namespace vtoken
