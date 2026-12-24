// SPDX-License-Identifier: GPL-3.0-or-later
#include "browsersdialog.h"

#include "contentsize.h"
#include "widgets.h"

#include <KLocalizedString>

#include <QEvent>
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
    if (target.id == QLatin1StringView("chromium"))
        names = {QStringLiteral("brave-desktop"), QStringLiteral("brave-browser"), QStringLiteral("chromium"),
                 QStringLiteral("google-chrome")};
    else
        names = {target.id.section(u'-', 0, 0)}; // "firefox" or "firefox-snap"
    for (const QString &name : std::as_const(names)) {
        if (QIcon::hasThemeIcon(name))
            return QIcon::fromTheme(name);
    }
    return QIcon::fromTheme(QStringLiteral("internet-web-browser"));
}

} // namespace

/// One browser, or several that share their certificates.
class BrowsersDialog::Row : public QWidget
{
public:
    Row();

    void show(const SetupTool::Target &target, bool canChange);

    const SetupTool::Target &target() const { return m_target; }
    /// Connects or disconnects, see isInUse().
    QPushButton *button() const { return m_button; }
    /// Besides the other one, if something is missing: the user can add it or disconnect the rest.
    QPushButton *disconnectButton() const { return m_disconnect; }

private:
    SetupTool::Target m_target;
    IconView *m_icon;
    QLabel *m_name;
    SignalLabel *m_state;
    QPushButton *m_button;
    QPushButton *m_disconnect;
};

BrowsersDialog::Row::Row()
    : m_icon(new IconView(32))
    , m_name(new QLabel)
    , m_state(new SignalLabel(KColorScheme::InactiveText))
    , m_button(new QPushButton)
    , m_disconnect(new QPushButton)
{
    setTextSize(m_name, 15, QFont::Medium);
    m_name->setTextFormat(Qt::PlainText);
    m_name->setWordWrap(true);
    setTextSize(m_state, 13);
    m_state->setWordWrap(true);
    m_button->setAutoDefault(true);
    m_disconnect->setAutoDefault(true);
    m_disconnect->hide();

    auto *texts = new QVBoxLayout;
    texts->setSpacing(2);
    texts->addWidget(m_name);
    texts->addWidget(m_state);
    texts->addStretch();

    auto *buttons = new QVBoxLayout;
    buttons->addWidget(m_button);
    buttons->addWidget(m_disconnect);
    buttons->addStretch();

    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins({});
    layout->setSpacing(12);
    layout->addWidget(m_icon, 0, Qt::AlignTop);
    layout->addLayout(texts, 1);
    layout->addLayout(buttons);
}

void BrowsersDialog::Row::show(const SetupTool::Target &target, bool canChange)
{
    m_target = target;
    const bool isConnected = isInUse(target);

    m_icon->setIcon(targetIcon(target));
    m_name->setText(target.name);
    m_state->setRole(isConnected ? KColorScheme::PositiveText
                     : target.outdated || target.incomplete ? KColorScheme::NeutralText
                                                            : KColorScheme::InactiveText);
    m_state->setText(isConnected ? i18nc("@info:status of a browser", "Connected")
                     : target.outdated ? i18nc("@info:status of a browser", "Connected to another copy of vTOKEN")
                     : target.incomplete ? i18nc("@info:status of a browser", "Partly connected")
                                       : i18nc("@info:status of a browser", "Not connected"));
    // Tests and screen readers find the button by what it does.
    m_button->setObjectName((isConnected ? QStringLiteral("disconnect:") : QStringLiteral("connect:")) + target.id);
    m_button->setText(isConnected ? i18nc("@action:button", "Disconnect") : i18nc("@action:button", "Connect"));
    m_button->setAccessibleDescription(m_name->text());
    m_button->setEnabled(canChange);

    m_disconnect->setObjectName(target.incomplete ? QStringLiteral("disconnect:") + target.id : QString());
    m_disconnect->setText(i18nc("@action:button", "Disconnect"));
    m_disconnect->setAccessibleDescription(m_name->text());
    m_disconnect->setEnabled(canChange);
    m_disconnect->setVisible(target.incomplete);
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
        if (command == SetupTool::Command::Autostart || command == SetupTool::Command::Update)
            return; // the first belongs to the tray menu, and the second was not asked for by the user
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
        sandboxed.append(i18nc("@info %1 is a browser, %2 is Flatpak",
                               "%1 from %2 cannot be connected. Please install it from your distribution's packages "
                               "instead.", browser.name, browser.system));
    }
    m_sandboxed->setText(sandboxed.join(QLatin1Char('\n')));
    m_sandboxed->setVisible(!sandboxed.isEmpty());

    while (m_rows.size() > status.targets.size())
        delete m_rows.takeLast();
    while (m_rows.size() < status.targets.size()) {
        auto *row = new Row;
        connect(row->button(), &QPushButton::clicked, this, [this, row] {
            change(row->target(), !isInUse(row->target()));
        });
        connect(row->disconnectButton(), &QPushButton::clicked, this, [this, row] { change(row->target(), false); });
        m_rowLayout->addWidget(row);
        m_rows.append(row);
    }
    for (qsizetype i = 0; i < m_rows.size(); ++i)
        m_rows.at(i)->show(status.targets.at(i), status.moduleExists && !m_setup.isBusy());
}

void BrowsersDialog::change(const SetupTool::Target &target, bool connected)
{
    m_problem->hide(); // it was about an earlier try
    if (connected)
        m_setup.connectTarget(target.id);
    else
        m_setup.disconnectTarget(target.id);
}

void BrowsersDialog::changeEvent(QEvent *event)
{
    QDialog::changeEvent(event);
    if (event->type() == QEvent::LanguageChange)
        updateEverything();
}

} // namespace vtoken
