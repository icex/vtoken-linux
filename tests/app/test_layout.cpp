// SPDX-License-Identifier: GPL-3.0-or-later
//
// Looks at every window in every state (states.cpp) for texts that do not fit,
// in every language, and also when they are much longer.
#include "fakeagent.h"
#include "fakeinstallation.h"
#include "language.h"
#include "sandbox.h"
#include "setuptool.h"
#include "states.h"

#include <KLocalizedString>

#include <QAccessible>
#include <QAbstractButton>
#include <QLabel>
#include <QLineEdit>
#include <QTest>

#include <clocale>

using namespace vtoken;

class TestLayout : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void showsEverything_data();
    void showsEverything();
};

void TestLayout::initTestCase()
{
    KLocalizedString::setApplicationDomain("vtoken");
    KLocalizedString::addDomainLocaleDir("vtoken", QStringLiteral(TRANSLATIONS_DIR));
}

void TestLayout::showsEverything_data()
{
    QTest::addColumn<QString>("code");
    QTest::addColumn<int>("textWidth"); // in percent
    QTest::addColumn<int>("state");
    for (int state = 0; state < uiStates().size(); ++state) {
        const QByteArray name = uiStates().at(state).name.toUtf8();
        for (const language::Language &language : language::available())
            QTest::addRow("%s, %s", name.constData(), qPrintable(language.code)) << language.code << 100 << state;
        QTest::addRow("%s, long texts", name.constData()) << QStringLiteral("en") << 145 << state;
    }
}

void TestLayout::showsEverything()
{
    QFETCH(QString, code);
    QFETCH(int, textWidth);
    QFETCH(int, state);

    if (code != QLatin1StringView("en") && !setlocale(LC_MESSAGES, "en_US.UTF-8"))
        QSKIP("gettext does not translate in the C locale, and the locale en_US.UTF-8 is not installed");
    language::choose(code);
    QCOMPARE(i18nc("@action:button", "Cancel") == QStringLiteral("Cancel"), code == QStringLiteral("en"));

    // Wider letters need as much room as more letters.
    const QFont usualFont = QApplication::font();
    QFont font = usualFont;
    font.setLetterSpacing(QFont::PercentageSpacing, textWidth);
    QApplication::setFont(font);
    const auto restoreFont = qScopeGuard([&] { QApplication::setFont(usualFont); });

    FakeInstallation installation;
    installation.setStatus(uiStates().at(state).setupStatus);
    FakeAgent agent;
    SetupTool setup;
    setup.refresh();
    QTRY_VERIFY(!setup.isBusy());
    const std::shared_ptr<QWidget> window = uiStates().at(state).create(agent, setup);
    window->show();
    QTRY_VERIFY(!setup.isBusy());
    QTest::qWait(1);

    const QList<QWidget *> widgets = window->findChildren<QWidget *>();
    int texts = 0;
    for (const QWidget *widget : widgets) {
        if (!widget->isVisible() || widget->visibleRegion().isEmpty())
            continue;
        QVERIFY2(widget->parentWidget()->rect().contains(widget->geometry()), qPrintable(widget->objectName()));

        if (const auto *label = qobject_cast<const QLabel *>(widget)) {
            ++texts;
            const int needed = label->wordWrap() ? label->heightForWidth(label->width()) : label->sizeHint().height();
            QVERIFY2(label->height() >= needed, qPrintable(label->text()));
            if (!label->wordWrap())
                QVERIFY2(label->width() >= label->sizeHint().width(), qPrintable(label->text()));
        } else if (const auto *button = qobject_cast<const QAbstractButton *>(widget)) {
            QVERIFY2(button->width() >= button->minimumSizeHint().width(), qPrintable(button->text()));
        }
        if (widget->focusPolicy() != Qt::NoFocus && widget->isEnabled()) {
            const QAccessibleInterface *forScreenReaders = QAccessible::queryAccessibleInterface(
                const_cast<QWidget *>(widget));
            QVERIFY2(!forScreenReaders->text(QAccessible::Name).isEmpty(), widget->metaObject()->className());
        }
    }
    QVERIFY(texts >= 3);
}

SANDBOXED_TEST_MAIN(TestLayout)
#include "test_layout.moc"
