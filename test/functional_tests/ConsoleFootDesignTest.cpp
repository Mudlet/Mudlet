/***************************************************************************
 *   Copyright (C) 2026 by the Mudlet development team                     *
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 *   This program is distributed in the hope that it will be useful,       *
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of        *
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the         *
 *   GNU General Public License for more details.                          *
 *                                                                         *
 *   You should have received a copy of the GNU General Public License     *
 *   along with this program; if not, write to the                         *
 *   Free Software Foundation, Inc.,                                       *
 *   59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.             *
 ***************************************************************************/

/*
 * The search field and buttons at the foot of the main window stand on the input line in its
 * colours: design glyphs in one ink, flat until switched on, and a Match case switch at the
 * field's trailing edge in place of the old options menu.
 *
 * Run with: ctest -R ConsoleFootDesignTest -V
 */

#include <QtTest/QtTest>

#include "Host.h"
#include "PixelTestHelper.h"
#include "ProfileSessionTestHelper.h"
#include "TCommandLine.h"
#include "TMainConsole.h"
#include "mudlet.h"
#include "uiDesign.h"

#include "GroupedTest.h"

#include <QLineEdit>
#include <QToolButton>

class ConsoleFootDesignTest : public QObject
{
    Q_OBJECT

private:
    TestProfile::Session mSession;
    Host* mpHost = nullptr;
    const QString mHostname = qsl("ConsoleFootDesign-Test-Host");
    QSize mWindowSize;

    TMainConsole* console() const { return mpHost->mainConsoleView(); }

    QToolButton* buttonNamed(const QString& name) const { return console()->findChild<QToolButton*>(name); }

    static QImage glyphOf(QToolButton* pButton, const QIcon::Mode mode = QIcon::Normal, const QIcon::State state = QIcon::Off)
    {
        return pButton->icon().pixmap(QSize(16, 16), 2.0, mode, state).toImage().convertToFormat(QImage::Format_ARGB32);
    }

    static QImage bitmapOf(const QString& file) { return QIcon(file).pixmap(QSize(16, 16), 2.0).toImage().convertToFormat(QImage::Format_ARGB32); }

    // A glyph tinted in one ink keeps that ink wherever it is solid; a picture has many
    static QSet<QRgb> solidInks(const QImage& image)
    {
        QSet<QRgb> inks;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                const QRgb pixel = image.pixel(x, y);
                if (qAlpha(pixel) == 255) {
                    inks.insert(pixel);
                }
            }
        }
        return inks;
    }

    // The part of a console grab under pWidget, so a widget that paints nothing shows what is behind it
    static QImage grabUnder(QWidget* pGrabbed, QWidget* pWidget)
    {
        const QImage shot = pGrabbed->grab().toImage();
        const qreal ratio = shot.devicePixelRatio();
        QImage part = shot.copy(QRect(pWidget->mapTo(pGrabbed, QPoint()) * ratio, pWidget->size() * ratio));
        part.setDevicePixelRatio(ratio);
        return part;
    }

    static QRgb pixelOf(const QImage& part, const QPoint& local) { return part.pixel(local * part.devicePixelRatio()); }

    static QString describe(const QRgb colour) { return QColor::fromRgba(colour).name(QColor::HexArgb); }

    // What the field's sheet paints at its top edge, between its border and its words
    QColor fieldFill() const
    {
        QLineEdit* pField = console()->mpBufferSearchBox;
        return QColor::fromRgb(pixelOf(grabUnder(console(), pField), QPoint(pField->width() / 2, 3)));
    }

    void setInputLineColours(const QColor& background, const QColor& text)
    {
        mpHost->mCommandLineBgColor = background;
        mpHost->mCommandLineFgColor = text;
        mpHost->applyMainConsoleColors();
        TestPixels::settle();
    }

private slots:
    void initTestCase()
    {
        if (TestProfile::Session::configCannotBeRedirected()) {
            QSKIP(TestProfile::Session::configCannotBeRedirectedReason());
        }

        QVERIFY2(mSession.start(mHostname), qPrintable(mSession.why()));
        mpHost = mSession.host();

        // Nothing is laid out, let alone painted, until the window is up
        mWindowSize = mudlet::self()->size();
        mudlet::self()->resize(1200, 800);
        mudlet::self()->show();
        QVERIFY2(QTest::qWaitForWindowExposed(mudlet::self()), "the main window never came up");
        TestPixels::settle();
        QVERIFY2(console()->mpButtonMainLayer->isVisible(), "the search field and buttons are not on show");
    }

    void cleanupTestCase()
    {
        mpHost = nullptr;
        if (mudlet::self()) {
            mudlet::self()->hide();
            mudlet::self()->resize(mWindowSize);
        }
        mSession.stop();
    }

    void test_theButtonsDrawDesignGlyphsNotTheOldBitmaps()
    {
        const QList<QPair<QString, QString>> replaced{{qsl("consoleSearchEarlier"), qsl(":/icons/export.png")},
                                                      {qsl("consoleSearchLater"), qsl(":/icons/import.png")},
                                                      {qsl("consoleTimeStamps"), qsl(":/icons/dialog-information.png")},
                                                      {qsl("consoleReplay"), qsl(":/icons/media-tape.png")},
                                                      {qsl("consoleLog"), qsl(":/icons/folder-downloads.png")},
                                                      {qsl("consoleEmergencyStop"), qsl(":/icons/edit-bomb.png")}};
        for (const auto& [name, bitmap] : replaced) {
            QToolButton* pButton = buttonNamed(name);
            QVERIFY2(pButton, qPrintable(qsl("no button named %1").arg(name)));
            QVERIFY2(!pButton->icon().isNull(), qPrintable(qsl("%1 has no icon").arg(name)));
            QCOMPARE(pButton->iconSize(), QSize(uiDesign::scmIconButtonGlyphSize, uiDesign::scmIconButtonGlyphSize));
            const QImage glyph = glyphOf(pButton);
            QVERIFY2(glyph != bitmapOf(bitmap), qPrintable(qsl("%1 still draws %2").arg(name, bitmap)));
            const QSet<QRgb> inks = solidInks(glyph);
            QVERIFY2(inks.size() == 1, qPrintable(qsl("%1 is drawn in %2 solid colours, not one ink").arg(name).arg(inks.size())));
        }

        // The stop sign is grey at rest like its neighbours, and takes its red, as it has in the menu, while it is on
        QToolButton* pStop = buttonNamed(qsl("consoleEmergencyStop"));
        QCOMPARE(solidInks(glyphOf(pStop)), solidInks(glyphOf(buttonNamed(qsl("consoleLog")))));
        QVERIFY(mudlet::self()->colouredIcons());
        const QSet<QRgb> stoppedInks = solidInks(glyphOf(pStop, QIcon::Normal, QIcon::On));
        QVERIFY2(!stoppedInks.isEmpty(), "the stop sign has no solid ink while it is on");
        const bool red = std::any_of(stoppedInks.cbegin(), stoppedInks.cend(), [](const QRgb ink) {
            const QColor colour = QColor::fromRgb(ink);
            return colour.hsvSaturationF() > 0.4 && (colour.hsvHueF() < 0.05 || colour.hsvHueF() > 0.95);
        });
        QVERIFY2(red, "the stop sign is not red while it is on");

        QToolButton* pMatchCase = buttonNamed(qsl("consoleSearchMatchCase"));
        QVERIFY2(pMatchCase, "the search field has no Match case switch");
        QCOMPARE(solidInks(glyphOf(pMatchCase)).size(), 1);
    }

    // With grey glyphs asked for, the stop sign has no red, so while on it lights in the accent like the other switches
    void test_withGreyGlyphsTheStopLightsLikeTheOtherSwitches()
    {
        QToolButton* pStop = buttonNamed(qsl("consoleEmergencyStop"));
        QToolButton* pTimeStamps = buttonNamed(qsl("consoleTimeStamps"));
        QVERIFY(pStop);
        QVERIFY(pTimeStamps);
        const bool wasColoured = mudlet::self()->colouredIcons();
        const auto restore = qScopeGuard([wasColoured]() {
            mudlet::self()->setColouredIcons(wasColoured);
            TestPixels::settle();
        });
        const auto red = [](const QSet<QRgb>& inks) {
            return std::any_of(inks.cbegin(), inks.cend(), [](const QRgb ink) {
                const QColor colour = QColor::fromRgb(ink);
                return colour.hsvSaturationF() > 0.4 && (colour.hsvHueF() < 0.05 || colour.hsvHueF() > 0.95);
            });
        };

        mudlet::self()->setColouredIcons(false);
        TestPixels::settle();
        const QSet<QRgb> stoppedInks = solidInks(glyphOf(pStop, QIcon::Normal, QIcon::On));
        QVERIFY2(!red(stoppedInks), "with grey glyphs the stop sign is still red while it is on");
        QCOMPARE(stoppedInks, solidInks(glyphOf(pTimeStamps, QIcon::Normal, QIcon::On)));
        QCOMPARE(solidInks(glyphOf(pStop)), solidInks(glyphOf(pTimeStamps)));

        mudlet::self()->setColouredIcons(true);
        TestPixels::settle();
        QVERIFY2(red(solidInks(glyphOf(pStop, QIcon::Normal, QIcon::On))), "with coloured glyphs back on the stop sign is not red while it is on");
    }

    // The Central Debug Console keeps its search in a find bar of its own, on the card tone in the application's tokens
    void test_theDebugConsolesFindBarTakesTheSameRecipes()
    {
        mudlet::self()->attachDebugArea(mpHost->getName());
        TConsole* pDebug = mudlet::smpDebugConsole.data();
        QVERIFY2(pDebug, "no Central Debug Console");
        pDebug->showSearchBar();
        const auto restore = qScopeGuard([pDebug]() {
            QMetaObject::invokeMethod(pDebug, "hideSearchBar");
        });
        QWidget* pBar = pDebug->mpFindBar.data();
        QVERIFY2(pBar, "the Central Debug Console was built without a find bar");
        QCOMPARE(pBar->objectName(), qsl("debugFindBar"));
        QVERIFY2(pBar->testAttribute(Qt::WA_StyledBackground), "the find bar cannot paint the card its sheet gives it");

        const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
        // The card is see-through and the console's window is never shown in a test, so its sheet is checked, not a grab
        const QString cardRule = uiDesign::rgba(tokens.card, TConsole::scmFindBarCardOpacity);
        QVERIFY2(pBar->styleSheet().contains(qsl("background-color: %1;").arg(cardRule)), qPrintable(qsl("the find bar's sheet does not have the card %1: %2").arg(cardRule, pBar->styleSheet())));

        auto* pClose = pBar->findChild<QToolButton*>(qsl("debugFindBarClose"));
        QVERIFY2(pClose, "the find bar has no close button");
        auto* pMatchCase = pBar->findChild<QToolButton*>(qsl("consoleSearchMatchCase"));
        QVERIFY2(pMatchCase, "the find bar has no Match case switch");
        QVERIFY(pMatchCase->isCheckable());
        const QSize glyphSize(uiDesign::scmIconButtonGlyphSize, uiDesign::scmIconButtonGlyphSize);
        for (QToolButton* pButton : {pDebug->mpBufferSearchUp, pDebug->mpBufferSearchDown, pClose, pMatchCase}) {
            QVERIFY2(!pButton->icon().isNull(), qPrintable(qsl("%1 has no icon").arg(pButton->objectName())));
            QCOMPARE(pButton->iconSize(), glyphSize);
            QVERIFY2(solidInks(glyphOf(pButton)).size() == 1, qPrintable(qsl("%1 is not drawn in one ink").arg(pButton->objectName())));
        }
        QCOMPARE(pClose->size(), pDebug->mpBufferSearchUp->size());
        QCOMPARE(pClose->width(), pClose->height());
    }

    void test_aSwitchedOnButtonStandsApartFromOneAtRest()
    {
        QToolButton* pButton = buttonNamed(qsl("consoleTimeStamps"));
        QVERIFY(pButton);
        QVERIFY(pButton->isCheckable());
        const bool wasOn = pButton->isChecked();
        const auto restore = qScopeGuard([pButton, wasOn]() {
            pButton->setChecked(wasOn);
        });
        // The pointer rests wherever it was when the window came up, and a button under it is washed too
        pButton->setAttribute(Qt::WA_UnderMouse, false);
        // Above the glyph, inside the rounded corners
        const QPoint washSpot(pButton->width() / 2, 3);
        const QRgb background = mpHost->mCommandLineBgColor.rgb();

        pButton->setChecked(false);
        TestPixels::settle();
        const QImage atRest = grabUnder(console(), pButton);
        QVERIFY2(pixelOf(atRest, washSpot) == background,
                 qPrintable(qsl("a button at rest is painted %1 above its glyph, not the input line's %2").arg(describe(pixelOf(atRest, washSpot)), describe(background))));

        pButton->setChecked(true);
        TestPixels::settle();
        const QImage switchedOn = grabUnder(console(), pButton);
        QVERIFY2(pixelOf(switchedOn, washSpot) != background, "a switched-on button has no wash behind its glyph");
        QVERIFY2(glyphOf(pButton, QIcon::Normal, QIcon::On) != glyphOf(pButton, QIcon::Normal, QIcon::Off), "a switched-on button's glyph is in the same ink as at rest");
    }

    // No script can set these colours; import and the settings dialog write the two members and restyle the main console
    void test_theFootFollowsTheProfilesInputLineColours()
    {
        TMainConsole* pConsole = console();
        QLineEdit* pField = pConsole->mpBufferSearchBox;
        QLineEdit* pLatency = pConsole->findChild<QLineEdit*>(qsl("consoleLatency"));
        QVERIFY(pLatency);
        QToolButton* pTimeStamps = buttonNamed(qsl("consoleTimeStamps"));
        QVERIFY(pTimeStamps);
        pField->clear();
        const QColor priorBackground = mpHost->mCommandLineBgColor;
        const QColor priorText = mpHost->mCommandLineFgColor;
        const auto restore = qScopeGuard([this, priorBackground, priorText]() {
            setInputLineColours(priorBackground, priorText);
        });
        const QImage glyphBefore = glyphOf(pTimeStamps);
        const QColor fieldBefore = fieldFill();
        const QColor wordsBefore = pField->palette().color(QPalette::Text);

        setInputLineColours(QColor(250, 240, 220), QColor(20, 40, 120));
        const QColor background = mpHost->mCommandLineBgColor;

        // The readout has no fill of its own, so the band behind it shows through
        const QRgb band = pixelOf(grabUnder(pConsole, pLatency), QPoint(1, 1));
        QVERIFY2(band == background.rgb(), qPrintable(qsl("the band behind the buttons is %1, not the input line's %2").arg(describe(band), describe(background.rgb()))));

        const QColor field = fieldFill();
        QVERIFY2(field != fieldBefore, qPrintable(qsl("the search field kept its fill %1").arg(field.name())));
        const QColor words = pField->palette().color(QPalette::Text);
        QVERIFY2(words != wordsBefore, qPrintable(qsl("the search field kept its words' colour %1").arg(words.name())));
        QVERIFY2(uiDesign::contrastRatio(words, field) >= uiDesign::scmTextMinimumRatio,
                 qPrintable(qsl("the search field's words %1 on its fill %2 read at %3:1").arg(words.name(), field.name()).arg(uiDesign::contrastRatio(words, field))));
        const QColor readout = pLatency->palette().color(QPalette::Text);
        QVERIFY2(uiDesign::contrastRatio(readout, background) >= uiDesign::scmTextMinimumRatio,
                 qPrintable(qsl("the latency readout %1 on %2 reads at %3:1").arg(readout.name(), background.name()).arg(uiDesign::contrastRatio(readout, background))));

        const QImage glyphAfter = glyphOf(pTimeStamps);
        QVERIFY2(glyphAfter != glyphBefore, "the buttons' glyphs kept their ink");
        const QSet<QRgb> inks = solidInks(glyphAfter);
        QCOMPARE(inks.size(), 1);
        const QColor ink = QColor::fromRgb(*inks.cbegin());
        QVERIFY2(uiDesign::contrastRatio(ink, background) >= uiDesign::scmTextMinimumRatio,
                 qPrintable(qsl("the glyphs' ink %1 on %2 reads at %3:1").arg(ink.name(), background.name()).arg(uiDesign::contrastRatio(ink, background))));
    }

    void test_theMatchCaseSwitchAndTheCaseSettingMoveTogether()
    {
        TMainConsole* pConsole = console();
        QToolButton* pMatchCase = buttonNamed(qsl("consoleSearchMatchCase"));
        QVERIFY2(pMatchCase, "the search field has no Match case switch");
        QAction* pAction = pConsole->mpAction_searchCaseSensitive;
        QVERIFY(pAction);
        QCOMPARE(pAction->objectName(), qsl("mpAction_searchCaseSensitive"));
        QVERIFY(pMatchCase->isCheckable());
        QCOMPARE(pMatchCase->accessibleName(), qsl("Match case"));
        QCOMPARE(pMatchCase->focusPolicy(), Qt::NoFocus);
        const enums::BufferSearchOptions priorOptions = mpHost->mBufferSearchOptions;
        const auto restore = qScopeGuard([this, pConsole, priorOptions]() {
            pConsole->setSearchOptions(priorOptions);
            mpHost->mBufferSearchOptions = priorOptions;
        });
        pConsole->setSearchOptions(enums::BufferSearchOptionNone);
        mpHost->mBufferSearchOptions = enums::BufferSearchOptionNone;
        QVERIFY(!pMatchCase->isChecked());

        QTest::mouseClick(pMatchCase, Qt::LeftButton);
        QVERIFY2(pAction->isChecked(), "clicking the switch did not turn case matching on");
        QVERIFY2(mpHost->mBufferSearchOptions & enums::BufferSearchOptionCaseSensitive, "clicking the switch did not reach the profile's search options");
        QVERIFY(pMatchCase->isChecked());

        pAction->trigger();
        QVERIFY2(!pMatchCase->isChecked(), "turning case matching off elsewhere left the switch on");
        QVERIFY(!(mpHost->mBufferSearchOptions & enums::BufferSearchOptionCaseSensitive));

        pConsole->setSearchOptions(enums::BufferSearchOptionCaseSensitive);
        QVERIFY2(pMatchCase->isChecked(), "options read from the profile did not turn the switch on");
    }

    void test_theSearchFieldIsSetInTheInputLinesFont()
    {
        TMainConsole* pConsole = console();
        const QFont before = pConsole->font();
        QCOMPARE(pConsole->mpBufferSearchBox->font().family(), pConsole->mpCommandLine->font().family());
        QCOMPARE(pConsole->mpBufferSearchBox->font().pointSize(), pConsole->mpCommandLine->font().pointSize());

        const int narrowest = pConsole->mpBufferSearchBox->minimumWidth();
        QFont larger = before;
        larger.setFamily(qsl("Courier New"));
        larger.setPointSize(before.pointSize() + 5);
        pConsole->setFont(larger, true);
        TestPixels::settle();
        QCOMPARE(pConsole->mpCommandLine->font().pointSize(), before.pointSize() + 5);
        QCOMPARE(pConsole->mpBufferSearchBox->font().family(), pConsole->mpCommandLine->font().family());
        QCOMPARE(pConsole->mpBufferSearchBox->font().pointSize(), pConsole->mpCommandLine->font().pointSize());

        // Room for the placeholder and a few typed characters, whatever the size
        QVERIFY(pConsole->mpBufferSearchBox->minimumWidth() > narrowest);
        QVERIFY(pConsole->mpBufferSearchBox->width() >= pConsole->mpBufferSearchBox->minimumWidth());

        pConsole->setFont(before, true);
        TestPixels::settle();
        QCOMPARE(pConsole->mpBufferSearchBox->font().pointSize(), before.pointSize());

        // A script's sheet gives the input line a font with no setFont() call to follow
        QVERIFY(pConsole->setCmdLineStyleSheet(qsl("main"), qsl("QPlainTextEdit { font-size: %1pt; }").arg(before.pointSize() + 7)).first);
        TestPixels::settle();
        QCOMPARE(pConsole->mpCommandLine->font().pointSize(), before.pointSize() + 7);
        QCOMPARE(pConsole->mpBufferSearchBox->font().pointSize(), before.pointSize() + 7);
        QVERIFY(pConsole->setCmdLineStyleSheet(qsl("main"), QString()).first);
        TestPixels::settle();
        QCOMPARE(pConsole->mpBufferSearchBox->font().pointSize(), before.pointSize());
    }

    void test_theRowGrowsWithALargeInputLineFont()
    {
        TMainConsole* pConsole = console();
        const QFont before = pConsole->font();
        QWidget* pRow = pConsole->findChild<QWidget*>(qsl("buttonLayer"));
        QVERIFY(pRow);

        QFont large = before;
        large.setPointSize(before.pointSize() + 16);
        pConsole->setFont(large, true);
        TestPixels::settle();
        for (QWidget* pControl : QList<QWidget*>{pConsole->mpBufferSearchBox, pConsole->emergencyStop}) {
            QVERIFY2(pControl->height() > 31, "the font is not large enough to outgrow the row's old height");
            const QRect inRow(pControl->mapTo(pRow, QPoint()), pControl->size());
            QVERIFY2(pRow->rect().contains(inRow), qPrintable(qsl("%1 is %2 pixels tall in a row of %3").arg(pControl->objectName()).arg(pControl->height()).arg(pRow->height())));
        }

        pConsole->setFont(before, true);
        TestPixels::settle();
    }

    void test_theFieldAndButtonsStandLevelWithTheInputLine()
    {
        TMainConsole* pConsole = console();
        QWidget* pFoot = pConsole->findChild<QWidget*>(qsl("consoleFoot"));
        QVERIFY(pFoot);
        const auto middleOf = [pFoot](QWidget* pWidget) {
            return pWidget->mapTo(pFoot, QPoint()).y() * 2 + pWidget->height();
        };
        // Doubled, so a widget an odd number of pixels shorter than the input line can be half a pixel off
        const int inputMiddle = middleOf(pConsole->mpCommandLine);
        QList<QWidget*> widgets{pConsole->mpBufferSearchBox};
        for (const QString& name : {qsl("consoleSearchEarlier"), qsl("consoleSearchLater"), qsl("consoleTimeStamps"), qsl("consoleReplay"), qsl("consoleLog"), qsl("consoleEmergencyStop")}) {
            QToolButton* pButton = buttonNamed(name);
            QVERIFY(pButton);
            QCOMPARE(pButton->size(), QSize(pConsole->mpBufferSearchBox->height(), pConsole->mpBufferSearchBox->height()));
            widgets << pButton;
        }
        for (QWidget* pWidget : std::as_const(widgets)) {
            QVERIFY2(std::abs(middleOf(pWidget) - inputMiddle) <= 1,
                     qPrintable(qsl("%1 is centred at %2, the input line at %3 (half pixels)").arg(pWidget->objectName()).arg(middleOf(pWidget)).arg(inputMiddle)));
        }
    }

    void test_theCompactInputLineStillHidesTheGroup()
    {
        TMainConsole* pConsole = console();
        const bool wasCompact = mpHost->getCompactInputLine();
        const auto restore = qScopeGuard([this, wasCompact]() {
            mpHost->setCompactInputLine(wasCompact);
        });
        mpHost->setCompactInputLine(false);
        QVERIFY(pConsole->mpButtonMainLayer->isVisible());

        mpHost->setCompactInputLine(true);
        QVERIFY2(!pConsole->mpButtonMainLayer->isVisible(), "the compact input line left the search field and buttons on show");
        QVERIFY(!pConsole->mpBufferSearchBox->isVisible());

        mpHost->setCompactInputLine(false);
        QVERIFY(pConsole->mpButtonMainLayer->isVisible());
    }

    // Last: it drops the session's connection
    void test_theReadoutSaysDisconnectedWithNoConnection()
    {
        TMainConsole* pConsole = console();
        QLineEdit* pLatency = pConsole->findChild<QLineEdit*>(qsl("consoleLatency"));
        QVERIFY(pLatency);
        const QString disconnected = qsl("Disconnected");
        QCOMPARE(mpHost->mTelnet.getConnectionState(), QAbstractSocket::ConnectedState);
        pConsole->finishIncomingText(false);
        QTRY_VERIFY(!pLatency->text().isEmpty() && pLatency->text() != disconnected);
        // The readout's new width lands with the next layout pass
        TestPixels::settle();
        const int timedWidth = pLatency->width();
        QToolButton* pStop = buttonNamed(qsl("consoleEmergencyStop"));
        QVERIFY(pStop);
        const int timedStop = pStop->mapTo(pConsole, QPoint()).x();

        mpHost->mTelnet.disconnectIt();
        QTRY_COMPARE(pLatency->text(), disconnected);
        // The shorter word takes less room, and the buttons move over to it
        TestPixels::settle();
        QVERIFY(pLatency->width() < timedWidth);
        QVERIFY(pStop->mapTo(pConsole, QPoint()).x() > timedStop);
        QVERIFY2(pLatency->fontMetrics().horizontalAdvance(disconnected) < pLatency->width(), "the word does not fit the readout");

        // A message or an echo printed with no connection passes through here too, and has nothing to time
        pConsole->finishIncomingText(false);
        QTest::qWait(100);
        QCOMPARE(pLatency->text(), disconnected);
    }
};

#include "ConsoleFootDesignTest.moc"
MUDLET_GROUPED_TEST_MAIN(ConsoleFootDesignTest)
