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
 * field's trailing edge in place of the old options menu. A script's sheet that names their
 * classes takes them over, the latency readout keeps one width whatever it shows, and the field
 * narrows before the window's least width grows.
 *
 * Run with: ctest -R ConsoleFootDesignTest -V
 */

#include <QtTest/QtTest>

#include "Host.h"
#include "HostManager.h"
#include "PixelTestHelper.h"
#include "ProfileSessionTestHelper.h"
#include "TAppFrontend.h"
#include "TCommandLine.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "dlgProfilePreferences.h"
#include "mudlet.h"
#include "uiDesign.h"

#include "GroupedTest.h"

#include <QComboBox>
#include <QFontDatabase>
#include <QLineEdit>
#include <QSignalSpy>
#include <QSplitter>
#include <QStyle>
#include <QStyleOptionFrame>
#include <QToolButton>
#include <QTranslator>

#include <functional>
#include <utility>

namespace {
// QLineEdit keeps this much between its words and its padding on either side (QLineEditPrivate::horizontalMargin)
constexpr int scmLineEditTextMargin = 2;
// What QLineEdit gives each side widget: its glyph, six pixels and a quarter glyph of margin
constexpr int scmSideWidget = uiDesign::scmIconButtonGlyphSize + 6 + uiDesign::scmIconButtonGlyphSize / 4;

// A language whose word for no connection is longer than the timings the readout otherwise shows
class LongerWordForNoConnection : public QTranslator
{
public:
    static inline const QString scmWord = qsl("Not connected to the game server");

    QString translate(const char* context, const char* sourceText, const char* disambiguation = nullptr, int n = -1) const override
    {
        Q_UNUSED(disambiguation)
        Q_UNUSED(n)
        return qstrcmp(context, "TConsole") == 0 && qstrcmp(sourceText, "Disconnected") == 0 ? scmWord : QString();
    }

    // Holds no .qm file, and QCoreApplication sends no LanguageChange for an empty translator
    bool isEmpty() const override { return false; }
};

// What a main console's latency readout shows, and how wide it may be, as the console joins the window: before any
// event queued while it was built has run
class ReadoutAsItJoins : public QObject
{
public:
    QString mText;
    int mWidth = -1;

protected:
    bool eventFilter(QObject* pWatched, QEvent* pEvent) override
    {
        if (pEvent->type() == QEvent::ChildAdded) {
            if (auto* pConsole = qobject_cast<TMainConsole*>(static_cast<QChildEvent*>(pEvent)->child())) {
                if (const auto* pReadout = pConsole->findChild<QLineEdit*>(qsl("consoleLatency"))) {
                    mText = pReadout->text();
                    mWidth = pReadout->maximumWidth();
                }
            }
        }
        return QObject::eventFilter(pWatched, pEvent);
    }
};

// How often the watched widget was restyled, giving up once that is too many
class RestyleCounter : public QObject
{
public:
    RestyleCounter(const int limit, std::function<void()> giveUp)
    : mLimit(limit)
    , mGiveUp(std::move(giveUp))
    {
    }

    int count() const { return mCount; }

protected:
    bool eventFilter(QObject* pWatched, QEvent* pEvent) override
    {
        if (pEvent->type() == QEvent::StyleChange && ++mCount == mLimit) {
            // Queued, as the widget is in the middle of being restyled
            QMetaObject::invokeMethod(this, mGiveUp, Qt::QueuedConnection);
        }
        return QObject::eventFilter(pWatched, pEvent);
    }

private:
    int mCount = 0;
    int mLimit = 0;
    std::function<void()> mGiveUp;
};
} // namespace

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

    // How far the readout keeps its words from its left and its right edge: the room the style lays out inside its
    // sheet's padding, and any text margins on top
    static QPair<int, int> wordsInsetOf(QLineEdit* pReadout)
    {
        QStyleOptionFrame option;
        option.initFrom(pReadout);
        option.rect = pReadout->rect();
        const QRect words = pReadout->style()->subElementRect(QStyle::SE_LineEditContents, &option, pReadout).marginsRemoved(pReadout->textMargins());
        return {words.left(), pReadout->width() - 1 - words.right()};
    }

    QLineEdit* readout() const { return console()->findChild<QLineEdit*>(qsl("consoleLatency")); }

    // Where QLineEdit lays out a line edit's words: inside its border, its padding and its own margin, less the room the
    // side widgets on show take
    static int roomForWords(QLineEdit* pEdit, const int sideWidgetsShown = 0)
    {
        const auto [left, right] = wordsInsetOf(pEdit);
        return pEdit->width() - left - right - 2 * scmLineEditTextMargin - sideWidgetsShown * scmSideWidget;
    }

    // QLineEdit scrolls its words aside once they and the cursor's pixel no longer fit
    static bool wordsFit(QLineEdit* pEdit, const QString& words) { return pEdit->fontMetrics().horizontalAdvance(words) + 1 <= roomForWords(pEdit); }

    // Everything the readout shows, in English: the two forms of timings and the word for no connection
    static QStringList readings() { return {qsl("N:0.000 S:0.000"), qsl("<no GA> S:0.000"), qsl("Disconnected")}; }

    static bool everyReadingFits(QLineEdit* pReadout)
    {
        const QStringList all = readings();
        return std::all_of(all.cbegin(), all.cend(), [pReadout](const QString& reading) {
            return wordsFit(pReadout, reading);
        });
    }

    // The widget QLineEdit made for an action at one of its edges
    static QWidget* sideWidgetOf(QAction* pAction, QLineEdit* pField)
    {
        for (QObject* pObject : pAction->associatedObjects()) {
            if (auto* pWidget = qobject_cast<QWidget*>(pObject); pWidget && pWidget != pField) {
                return pWidget;
            }
        }
        return nullptr;
    }

    // The room QLineEdit keeps beside its words for the side widgets it counts (QLineEditPrivate::effectiveTextMargins),
    // read back from its size hint, the one public place that adds it: the hint is the style's size for seventeen x
    // widths, the margins and that room
    static int sideWidgetRoomOf(QLineEdit* pEdit)
    {
        QStyleOptionFrame option;
        option.initFrom(pEdit);
        option.lineWidth = pEdit->hasFrame() ? pEdit->style()->pixelMetric(QStyle::PM_DefaultFrameWidth, &option, pEdit) : 0;
        option.midLineWidth = 0;
        option.state |= QStyle::State_Sunken;
        const QSize hint = pEdit->sizeHint();
        const int bare = 17 * pEdit->fontMetrics().horizontalAdvance(QLatin1Char('x')) + 2 * scmLineEditTextMargin + pEdit->contentsMargins().left() + pEdit->contentsMargins().right();
        return hint.width() - pEdit->style()->sizeFromContents(QStyle::CT_LineEdit, &option, QSize(bare, hint.height()), pEdit).width();
    }

    // The width QLineEdit gives its words and its placeholder: inside its border, its padding and its own margin, less
    // the room it keeps for side widgets
    static int wordsRoomOf(QLineEdit* pEdit) { return roomForWords(pEdit) - sideWidgetRoomOf(pEdit); }

    static QAction* clearActionOf(QLineEdit* pField) { return pField->findChild<QAction*>(qsl("_q_qlineeditclearaction"), Qt::FindDirectChildrenOnly); }

    // The widths the main console's search field goes by, worked out here from what QLineEdit measures
    struct SearchWidths
    {
        // Four typed characters and the cursor after them
        int typedWords = 0;
        int placeholder = 0;
        // From the field's edges to its words, both sides
        int chrome = 0;
        // The words and the Aa switch
        int floor = 0;
        // The cross shows with text from here: the Aa switch, the cross and the typed characters
        int clearCross = 0;
        // The glyph shows from here: beside those three, and beside the Aa switch and the whole placeholder
        int glyph = 0;
    };

    static SearchWidths searchWidthsOf(QLineEdit* pField)
    {
        SearchWidths widths;
        const auto [left, right] = wordsInsetOf(pField);
        widths.chrome = left + right + 2 * scmLineEditTextMargin;
        widths.typedWords = pField->fontMetrics().horizontalAdvance(qsl("xxxx")) + 1;
        widths.placeholder = pField->fontMetrics().horizontalAdvance(pField->placeholderText());
        widths.floor = std::max(widths.placeholder, widths.typedWords) + scmSideWidget + widths.chrome;
        widths.clearCross = widths.typedWords + 2 * scmSideWidget + widths.chrome;
        widths.glyph = std::max(widths.typedWords + 3 * scmSideWidget, widths.placeholder + 2 * scmSideWidget) + widths.chrome;
        return widths;
    }

    // Through the splitter, as its handle would: the field takes what the row leaves it. Returns the sizes asked for
    QList<int> setFieldWidth(const int width) const
    {
        QSplitter* pSplitter = console()->commandSplitter;
        const QList<int> sizes = pSplitter->sizes();
        const int besideField = sizes.at(1) - console()->mpBufferSearchBox->width();
        const QList<int> wanted{sizes.at(0) + sizes.at(1) - width - besideField, width + besideField};
        pSplitter->setSizes(wanted);
        TestPixels::settle();
        return wanted;
    }

    // Characters a search has marked in the main console, which the clear cross unmarks
    int foundCharacters() const
    {
        int found = 0;
        for (const TLineFormat& line : console()->buffer.buffer) {
            found += static_cast<int>(std::count_if(line.cbegin(), line.cend(), [](const TChar& character) {
                return character.isFound();
            }));
        }
        return found;
    }


    void runLua(const QString& script) { QVERIFY2(mpHost->getLuaInterpreter()->compileAndExecuteScript(script), qPrintable(script)); }

    // A script's rule for a class, in colours nothing in the design mixes
    QString scriptRule(const QString& className) const { return qsl("%1 { background-color: %2; border: 2px solid %3; }").arg(className, mScriptFill.name(), mScriptBorder.name()); }

    // Whether that rule draws pControl: its border along the top edge, and its fill inside the border above anything it holds
    bool drawnByScriptRule(QWidget* pGrabbed, QWidget* pControl) const
    {
        const QImage part = grabUnder(pGrabbed, pControl);
        return pixelOf(part, QPoint(pControl->width() / 2, 0)) == mScriptBorder.rgb() && pixelOf(part, QPoint(pControl->width() / 2, 3)) == mScriptFill.rgb();
    }

    // The design draws a button at rest with no face, so the input line shows above its glyph
    bool drawnByDesignAtRest(QToolButton* pButton) const
    {
        pButton->setAttribute(Qt::WA_UnderMouse, false);
        return pixelOf(grabUnder(console(), pButton), QPoint(pButton->width() / 2, 3)) == mpHost->mCommandLineBgColor.rgb();
    }

    const QColor mScriptFill = QColor(18, 52, 86);
    const QColor mScriptBorder = QColor(101, 67, 33);

    // Through Lua, as a script sets it
    void setScriptSheet(const QString& setter, const QString& sheet)
    {
        runLua(qsl("%1([[%2]])").arg(setter, sheet));
        TestPixels::settle();
    }

    // Where the readout and the stop button stand, and how narrow the console can get
    struct FootLayout
    {
        QString reading;
        int readoutWidth = 0;
        int stopAt = 0;
        int leastWidth = 0;
    };

    // Restyled in whatever state the connection is, and laid out without running anything else queued, such as the
    // connection's next step
    FootLayout restyledFoot() const
    {
        console()->applyFootStyle();
        for (int pass = 0; pass < 8; ++pass) {
            QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
        }
        return {readout()->text(), readout()->width(), buttonNamed(qsl("consoleEmergencyStop"))->mapTo(console(), QPoint()).x(), console()->minimumSizeHint().width()};
    }

    // Through the settings dialog's control, the path that restyles every open window
    static void setAppearance(dlgProfilePreferences* pPreferences, const enums::Appearance appearance)
    {
        if (pPreferences->comboBox_appearance->currentIndex() == appearance) {
            pPreferences->comboBox_appearance->setCurrentIndex(appearance == enums::Appearance::dark ? enums::Appearance::light : enums::Appearance::dark);
            QCoreApplication::processEvents();
        }
        // The dialog applies on a debounce
        QSignalSpy applied(pPreferences, &dlgProfilePreferences::signal_preferencesSaved);
        pPreferences->comboBox_appearance->setCurrentIndex(appearance);
        QTRY_VERIFY(!applied.isEmpty());
        TestPixels::settle();
    }

private slots:
    void initTestCase()
    {
        if (TestProfile::Session::configCannotBeRedirected()) {
            QSKIP(TestProfile::Session::configCannotBeRedirectedReason());
        }

#ifdef INCLUDE_FONTS
        // A test binary never copies the bundled fonts out of the resources as main.cpp does, and the widths measured
        // here are the default input line font's
        for (const QString& file : {qsl(":/fonts/ttf-bitstream-vera-1.10/VeraMono.ttf"), qsl(":/fonts/ttf-bitstream-vera-1.10/VeraMoBd.ttf")}) {
            QVERIFY2(QFontDatabase::addApplicationFont(file) != -1, qPrintable(qsl("could not register the bundled font %1").arg(file)));
        }
#endif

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

    // First, before any test types into the field: Qt shows a never-typed field's clear cross from the start at no
    // opacity and keeps its room. With the cross gone the empty field at its floor has the whole placeholder, at the
    // default font
    void test_aFieldNeverTypedIntoHasRoomForItsPlaceholderAtItsFloor()
    {
        TMainConsole* pConsole = console();
        QLineEdit* pField = pConsole->mpBufferSearchBox;
        QVERIFY2(pField->text().isEmpty(), "a test before this one typed into the field");
        QAction* pClear = clearActionOf(pField);
        QVERIFY2(pClear, "the search field has no clear cross");
        QWidget* pCross = sideWidgetOf(pClear, pField);
        QVERIFY(pCross);
        const QFont before = pConsole->font();
        const QList<int> sizesBefore = pConsole->commandSplitter->sizes();
        QCOMPARE(sizesBefore.size(), 2);
        const auto restore = qScopeGuard([pConsole, before, sizesBefore]() {
            pConsole->setFont(before, true);
            pConsole->commandSplitter->setSizes(sizesBefore);
            TestPixels::settle();
        });
        pConsole->setFont(QFont(Host::scmDefaultFontFamily, 14), true);
        pConsole->commandSplitter->setSizes({sizesBefore.at(0) + sizesBefore.at(1), 0});
        TestPixels::settle();
        QCOMPARE(pField->width(), pField->minimumWidth());

        QVERIFY2(!pCross->isVisibleTo(pField), "a field never typed into has its clear cross on show");
        QVERIFY2(sideWidgetRoomOf(pField) == scmSideWidget,
                 qPrintable(qsl("at its floor a field never typed into keeps %1 pixels for side widgets, the Aa switch alone takes %2").arg(sideWidgetRoomOf(pField)).arg(scmSideWidget)));
        const int placeholder = pField->fontMetrics().horizontalAdvance(pField->placeholderText());
        QVERIFY2(placeholder <= wordsRoomOf(pField),
                 qPrintable(qsl("at its floor of %1 pixels the empty field gives its words %2, the placeholder takes %3").arg(pField->width()).arg(wordsRoomOf(pField)).arg(placeholder)));
        qInfo().noquote() << qsl("At 14pt the field's floor is %1 pixels; empty, it gives its words %2 and the placeholder takes %3").arg(pField->width()).arg(wordsRoomOf(pField)).arg(placeholder);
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

    // The find bar's field is built as the main window's is, so its cross takes room only while there is text too. No
    // test before this one types into it
    void test_theDebugFindBarsClearCrossTakesItsSlotOnlyWhileThereIsText()
    {
        mudlet::self()->attachDebugArea(mpHost->getName());
        TConsole* pDebug = mudlet::smpDebugConsole.data();
        QVERIFY2(pDebug, "no Central Debug Console");
        QLineEdit* pField = pDebug->mpBufferSearchBox;
        QAction* pClear = clearActionOf(pField);
        QVERIFY2(pClear, "the find bar's field has no clear cross");
        QWidget* pCross = sideWidgetOf(pClear, pField);
        QVERIFY(pCross);
        const auto restore = qScopeGuard([pField]() {
            pField->clear();
        });
        QVERIFY2(pField->text().isEmpty(), "a test before this one typed into the find bar");

        QVERIFY2(!pCross->isVisibleTo(pField), "a find bar never typed into has its clear cross on show");
        // The glyph and the Aa switch
        QCOMPARE(sideWidgetRoomOf(pField), 2 * scmSideWidget);
        pField->setText(qsl("a"));
        QVERIFY2(pCross->isVisibleTo(pField), "the first character did not bring the find bar's clear cross");
        QCOMPARE(sideWidgetRoomOf(pField), 3 * scmSideWidget);
        pField->clear();
        QVERIFY2(!pCross->isVisibleTo(pField), "emptying the find bar's field left its clear cross on show");
        QCOMPARE(sideWidgetRoomOf(pField), 2 * scmSideWidget);
    }

    // The main window's foot mixes its accent from the application's palette, the debug console's find bar all of its tones
    void test_theFootAndTheDebugFindBarFollowTheAppearance()
    {
        mudlet::self()->attachDebugArea(mpHost->getName());
        TConsole* pDebug = mudlet::smpDebugConsole.data();
        QVERIFY2(pDebug, "no Central Debug Console");
        pDebug->showSearchBar();
        QWidget* pBar = pDebug->mpFindBar.data();
        QVERIFY(pBar);
        QToolButton* pTimeStamps = buttonNamed(qsl("consoleTimeStamps"));
        QVERIFY(pTimeStamps);
        auto* pPreferences = new dlgProfilePreferences(mudlet::self(), mpHost);
        const enums::Appearance appearanceBefore = mudlet::self()->mAppearance;
        const auto restore = qScopeGuard([pPreferences, pDebug, appearanceBefore]() {
            delete pPreferences;
            mudlet::self()->setAppearance(appearanceBefore);
            QMetaObject::invokeMethod(pDebug, "hideSearchBar");
            TestPixels::settle();
        });
        pPreferences->show();
        QVERIFY(QTest::qWaitForWindowExposed(pPreferences));

        QList<QString> cards;
        QList<QSet<QRgb>> switchedOnInks;
        for (const enums::Appearance appearance : {enums::Appearance::dark, enums::Appearance::light}) {
            setAppearance(pPreferences, appearance);
            if (QTest::currentTestFailed()) {
                return;
            }
            const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
            QCOMPARE(tokens.darkPage, appearance == enums::Appearance::dark);
            // The card is see-through over the text, and a grab of the bar on its own has nothing under it to read
            const QString cardRule = uiDesign::rgba(tokens.card, TConsole::scmFindBarCardOpacity);
            QVERIFY2(pBar->styleSheet().contains(cardRule), qPrintable(qsl("the find bar's sheet does not fill it with this appearance's card, %1").arg(cardRule)));
            cards << cardRule;
            switchedOnInks << solidInks(glyphOf(pTimeStamps, QIcon::Normal, QIcon::On));
        }
        QVERIFY2(cards.first() != cards.last(), "both appearances have the one card tone, so the find bar cannot be seen to follow");
        QVERIFY2(switchedOnInks.first() != switchedOnInks.last(), "a switched-on button's glyph kept its ink from one appearance to the other");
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

        // Room for a few typed characters, whatever the size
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

    void test_aSheetHoldingTheFieldToAnotherFontDoesNotRestyleTheFootForever_data()
    {
        QTest::addColumn<QString>("appSheet");
        QTest::addColumn<QString>("profileSheet");
        QTest::addColumn<QString>("inputLineSheet");
        const QString inputLine = qsl("QPlainTextEdit { font-size: 20px; }");
        const QString field = qsl("QLineEdit { font-size: 18px; }");
        QTest::newRow("application sheet") << inputLine + field << QString() << QString();
        QTest::newRow("profile sheet") << QString() << inputLine + field << QString();
        QTest::newRow("input line and profile sheets") << QString() << field << inputLine;
        QTest::newRow("input line and application sheets") << qsl("QWidget { font: 18pt Serif; }") << QString() << qsl("QPlainTextEdit { font-weight: bold; }");
    }

    void test_aSheetHoldingTheFieldToAnotherFontDoesNotRestyleTheFootForever()
    {
        QFETCH(QString, appSheet);
        QFETCH(QString, profileSheet);
        QFETCH(QString, inputLineSheet);
        TMainConsole* pConsole = console();
        auto* pFoot = pConsole->findChild<QSplitter*>(qsl("consoleFootSplitter"));
        QVERIFY(pFoot);
        const auto clearSheets = [this, pConsole]() {
            mudlet::self()->setAppStyleSheet(QString());
            mpHost->setProfileStyleSheet(QString());
            pConsole->setCmdLineStyleSheet(qsl("main"), QString());
        };
        const auto restore = qScopeGuard([&clearSheets]() {
            clearSheets();
            TestPixels::settle();
        });

        // The restyles queue one another, so an endless run of them never gives the test the thread back
        constexpr int tooMany = 50;
        RestyleCounter counter(tooMany, clearSheets);
        pFoot->installEventFilter(&counter);
        pConsole->setCmdLineStyleSheet(qsl("main"), inputLineSheet);
        mpHost->setProfileStyleSheet(profileSheet);
        mudlet::self()->setAppStyleSheet(appSheet);
        TestPixels::settle();
        QTest::qWait(200);
        QVERIFY2(counter.count() < tooMany, "the foot was restyled over and over");
        QVERIFY(pConsole->mpBufferSearchBox->font() != pConsole->mpCommandLine->font());
        const int settled = counter.count();
        QTest::qWait(200);
        QCOMPARE(counter.count(), settled);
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

    // Each gap is part of the window's least width, so the foot keeps a narrower one than the find bars do
    void test_theFootsControlsStandTwoPixelsApart()
    {
        TMainConsole* pConsole = console();
        QWidget* pFoot = pConsole->findChild<QWidget*>(qsl("consoleFoot"));
        QVERIFY(pFoot);
        QCOMPARE(uiDesign::scmConsoleFootSpacing, 2);
        QList<QWidget*> row{pConsole->mpBufferSearchBox};
        for (const QString& name : {qsl("consoleSearchEarlier"), qsl("consoleSearchLater")}) {
            row << buttonNamed(name);
        }
        row << pFoot->findChild<QWidget*>(qsl("consoleFootHairline"));
        for (const QString& name : {qsl("consoleTimeStamps"), qsl("consoleReplay"), qsl("consoleLog"), qsl("consoleEmergencyStop")}) {
            row << buttonNamed(name);
        }
        row << pConsole->mpLineEdit_networkLatency;
        for (qsizetype i = 1; i < row.size(); ++i) {
            QVERIFY(row.at(i - 1));
            QVERIFY(row.at(i));
            const int gap = row.at(i)->mapTo(pFoot, QPoint()).x() - (row.at(i - 1)->mapTo(pFoot, QPoint()).x() + row.at(i - 1)->width());
            QVERIFY2(gap == uiDesign::scmConsoleFootSpacing, qPrintable(qsl("%1 stands %2 pixels after %3").arg(row.at(i)->objectName()).arg(gap).arg(row.at(i - 1)->objectName())));
        }
    }

    // Right to left the stop button stands on the readout's right, and the gap its words keep from it goes along
    void test_rightToLeftTheReadoutsWordsKeepTheirGapFromTheStopButton()
    {
        TMainConsole* pConsole = console();
        QLineEdit* pLatency = pConsole->findChild<QLineEdit*>(qsl("consoleLatency"));
        QToolButton* pStop = buttonNamed(qsl("consoleEmergencyStop"));
        QVERIFY(pLatency);
        QVERIFY(pStop);
        const auto restore = qScopeGuard([pConsole]() {
            pConsole->unsetLayoutDirection();
            TestPixels::settle();
        });
        QCOMPARE(pConsole->layoutDirection(), Qt::LeftToRight);
        QVERIFY(pStop->mapTo(pConsole, QPoint()).x() < pLatency->mapTo(pConsole, QPoint()).x());
        const auto [besideStop, awayFromStop] = wordsInsetOf(pLatency);
        QVERIFY2(besideStop != awayFromStop, "the readout keeps its words as far from either edge, so the sides cannot be told apart");

        pConsole->setLayoutDirection(Qt::RightToLeft);
        // As any later restyle would, so the sheet the readout is measured under was written for this direction
        pConsole->applyFootStyle();
        TestPixels::settle();
        QVERIFY2(pStop->mapTo(pConsole, QPoint()).x() > pLatency->mapTo(pConsole, QPoint()).x(), "right to left the stop button is not on the readout's right");
        const auto [left, right] = wordsInsetOf(pLatency);
        QVERIFY2(
                right == besideStop && left == awayFromStop,
                qPrintable(qsl("right to left the words keep %1 pixels from the readout's left and %2 from its right, where left to right they keep %3 from the stop button and %4 from the other edge")
                                   .arg(left)
                                   .arg(right)
                                   .arg(besideStop)
                                   .arg(awayFromStop)));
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

    // The leading glyph does nothing, so it shows only from a width where it fits beside the Aa switch, the clear cross and
    // the floor's typed characters, and where an empty field's whole placeholder fits beside it and the Aa switch. By
    // width alone, so typing never moves the words aside. At the default font the typed characters set that width, at a
    // large one the placeholder does
    void test_theSearchGlyphShowsOnlyWhereItAndTheWordsFit()
    {
        TMainConsole* pConsole = console();
        QLineEdit* pField = pConsole->mpBufferSearchBox;
        auto* pGlyph = pField->findChild<QAction*>(qsl("consoleSearchGlyph"));
        QVERIFY2(pGlyph, "the search field has no leading glyph");
        QWidget* pGlyphButton = sideWidgetOf(pGlyph, pField);
        QVERIFY2(pGlyphButton, "the search field shows its leading glyph in no widget");
        const QFont before = pConsole->font();
        const QList<int> sizesBefore = pConsole->commandSplitter->sizes();
        QCOMPARE(sizesBefore.size(), 2);
        const auto restore = qScopeGuard([pConsole, pField, before, sizesBefore]() {
            pField->clear();
            pConsole->setFont(before, true);
            pConsole->commandSplitter->setSizes(sizesBefore);
            TestPixels::settle();
        });
        const auto glyphShown = [pGlyph, pGlyphButton, pField]() {
            return pGlyph->isVisible() && pGlyphButton->isVisibleTo(pField);
        };
        const QString typed = qsl("xxxx");
        QStringList bindingTerms;
        for (const int pointSize : {14, 26}) {
            pConsole->setFont(QFont(Host::scmDefaultFontFamily, pointSize), true);
            pConsole->commandSplitter->setSizes(sizesBefore);
            pField->clear();
            TestPixels::settle();
            const QFontMetrics metrics = pField->fontMetrics();
            const SearchWidths widths = searchWidthsOf(pField);
            const int besideTypedWords = widths.typedWords + 3 * scmSideWidget + widths.chrome;
            const int besidePlaceholder = widths.placeholder + 2 * scmSideWidget + widths.chrome;
            const int threshold = widths.glyph;
            QCOMPARE(threshold, std::max(besideTypedWords, besidePlaceholder));
            bindingTerms << (besideTypedWords > besidePlaceholder ? qsl("typed") : qsl("placeholder"));
            qInfo().noquote() << qsl("At %1pt the glyph shows from %2 pixels: %3 beside four typed characters, %4 beside the placeholder")
                                         .arg(pointSize)
                                         .arg(threshold)
                                         .arg(besideTypedWords)
                                         .arg(besidePlaceholder);

            // As the splitter's handle or the window narrows it, with nothing restyled
            for (const QString& text : {QString(), typed}) {
                pField->setText(text);
                const QString holding = text.isEmpty() ? qsl("empty") : qsl("holding \"%1\"").arg(text);
                pField->resize(threshold - 1, pField->height());
                QVERIFY2(!glyphShown(), qPrintable(qsl("at %1pt, %2 and a pixel short of %3, the field kept its glyph").arg(pointSize).arg(holding).arg(threshold)));
                pField->resize(threshold, pField->height());
                QVERIFY2(glyphShown(), qPrintable(qsl("at %1pt, %2 and %3 pixels wide, the field did not get its glyph back").arg(pointSize).arg(holding).arg(threshold)));
                const int words = text.isEmpty() ? metrics.horizontalAdvance(pField->placeholderText()) : metrics.horizontalAdvance(text) + 1;
                QVERIFY2(words <= wordsRoomOf(pField),
                         qPrintable(qsl("at %1pt, %2 and with its glyph, the field gives its words %3 pixels where they take %4").arg(pointSize).arg(holding).arg(wordsRoomOf(pField)).arg(words)));
            }
            // The first character typed and the last one deleted leave the glyph as it was
            for (const int width : {threshold - 1, threshold}) {
                pField->clear();
                pField->resize(width, pField->height());
                const bool emptyShows = glyphShown();
                QTest::keyClicks(pField, qsl("x"));
                QVERIFY2(glyphShown() == emptyShows, qPrintable(qsl("at %1pt and %2 pixels the first character typed changed whether the glyph shows").arg(pointSize).arg(width)));
                QTest::keyClick(pField, Qt::Key_Backspace);
                QVERIFY2(glyphShown() == emptyShows, qPrintable(qsl("at %1pt and %2 pixels emptying the field changed whether the glyph shows").arg(pointSize).arg(width)));
            }

            pField->clear();
            const int total = sizesBefore.at(0) + sizesBefore.at(1);
            pConsole->commandSplitter->setSizes({total, 0});
            TestPixels::settle();
            QCOMPARE(pField->width(), pField->minimumWidth());
            QVERIFY2(!glyphShown(), "at its narrowest the field kept its glyph");
            // Four typed characters and the cursor after them, clear of the Aa switch and any clear cross
            pField->setText(typed);
            QVERIFY2(metrics.horizontalAdvance(typed) + 1 <= wordsRoomOf(pField),
                     qPrintable(
                             qsl("at its narrowest the field gives typed words %1 pixels, four characters and the cursor take %2").arg(wordsRoomOf(pField)).arg(metrics.horizontalAdvance(typed) + 1)));

            pField->clear();
            pConsole->commandSplitter->setSizes({0, total});
            TestPixels::settle();
            QVERIFY2(pField->width() >= threshold, "the field did not get wide enough for its glyph, so the glyph coming back proves nothing");
            QVERIFY2(glyphShown(), "widened again the field did not get its glyph back");
        }
        // Else one of the two widths is never tried
        QCOMPARE(bindingTerms, QStringList({qsl("typed"), qsl("placeholder")}));
    }

    // The cross and the placeholder never show together: the first character brings the cross into its slot at the
    // trailing side, and emptying the field, by the cross, by deleting or from code, gives the slot back
    void test_theClearCrossTakesItsSlotOnlyWhileThereIsText()
    {
        TMainConsole* pConsole = console();
        QLineEdit* pField = pConsole->mpBufferSearchBox;
        QAction* pClear = clearActionOf(pField);
        QVERIFY2(pClear, "the search field has no clear cross");
        auto* pCross = qobject_cast<QToolButton*>(sideWidgetOf(pClear, pField));
        QVERIFY(pCross);
        QToolButton* pMatchCase = buttonNamed(qsl("consoleSearchMatchCase"));
        QVERIFY(pMatchCase);
        const auto restore = qScopeGuard([pField]() {
            pField->clear();
            TestPixels::settle();
        });
        pField->clear();
        TestPixels::settle();
        const int emptyRoom = sideWidgetRoomOf(pField);
        QVERIFY2(!pCross->isVisibleTo(pField), "the empty field has its clear cross on show");
        const auto crossInItsSlot = [&](const QString& after) {
            QVERIFY2(pCross->isVisibleTo(pField), qPrintable(qsl("%1 the clear cross is not on show").arg(after)));
            QVERIFY2(sideWidgetRoomOf(pField) == emptyRoom + scmSideWidget,
                     qPrintable(qsl("%1 the field keeps %2 pixels for side widgets, empty it kept %3").arg(after).arg(sideWidgetRoomOf(pField)).arg(emptyRoom)));
            QVERIFY2(pCross->geometry().left() > pField->width() / 2 && !pCross->geometry().intersects(pMatchCase->geometry()),
                     qPrintable(qsl("%1 the clear cross is not in a slot of its own at the trailing side").arg(after)));
            // Faded in, not left on show at no opacity
            QTRY_COMPARE(pCross->property("opacity").toReal(), 1.0);
        };
        const auto slotGivenBack = [&](const QString& after) {
            QVERIFY2(!pCross->isVisibleTo(pField), qPrintable(qsl("%1 the clear cross is still on show").arg(after)));
            QVERIFY2(sideWidgetRoomOf(pField) == emptyRoom, qPrintable(qsl("%1 the field keeps %2 pixels for side widgets, empty it kept %3").arg(after).arg(sideWidgetRoomOf(pField)).arg(emptyRoom)));
        };

        QTest::keyClicks(pField, qsl("a"));
        crossInItsSlot(qsl("after the first character"));
        if (QTest::currentTestFailed()) {
            return;
        }
        QCOMPARE(pCross->icon().cacheKey(), pClear->icon().cacheKey());
        QTest::keyClick(pField, Qt::Key_Backspace);
        slotGivenBack(qsl("after deleting the last character"));

        const QString searched = qsl("crossclearsthisfind");
        pConsole->print(qsl("%1\n").arg(searched));
        pField->setText(searched);
        crossInItsSlot(qsl("after text from code"));
        if (QTest::currentTestFailed()) {
            return;
        }
        QTest::keyClick(pField, Qt::Key_Return);
        QVERIFY2(foundCharacters() > 0, "the search marked nothing, so its marks going proves nothing");
        QTest::mouseClick(pCross, Qt::LeftButton);
        QVERIFY2(pField->text().isEmpty(), "clicking the clear cross left the text");
        QTRY_VERIFY2(foundCharacters() == 0, "clicking the clear cross left the search's marks");
        slotGivenBack(qsl("after clicking the clear cross"));

        QTest::keyClicks(pField, qsl("abc"));
        crossInItsSlot(qsl("after typing again"));
        pField->clear();
        slotGivenBack(qsl("after clearing from code"));
    }

    // The console gets as narrow as the input line, the handle and the row with the field at its floor allow: room for
    // the Aa switch and the longer of the placeholder and four typed characters, nothing more. At the default font, at a
    // large one, and for a language whose word for Search is shorter than four characters
    void test_theLeastWidthTakesTheSearchFieldAtItsFloor()
    {
        TMainConsole* pConsole = console();
        QLineEdit* pField = pConsole->mpBufferSearchBox;
        QWidget* pRow = pConsole->mpButtonMainLayer;
        auto* pGlyph = pField->findChild<QAction*>(qsl("consoleSearchGlyph"));
        QVERIFY(pGlyph);
        const QFont before = pConsole->font();
        const QString placeholderBefore = pField->placeholderText();
        const QList<int> sizesBefore = pConsole->commandSplitter->sizes();
        QCOMPARE(sizesBefore.size(), 2);
        const auto restore = qScopeGuard([pConsole, pField, before, placeholderBefore, sizesBefore]() {
            pField->clear();
            pField->setPlaceholderText(placeholderBefore);
            pConsole->setFont(before, true);
            pConsole->applyFootStyle();
            pConsole->commandSplitter->setSizes(sizesBefore);
            TestPixels::settle();
        });
        pField->clear();
        for (const int pointSize : {14, 26}) {
            pConsole->setFont(QFont(Host::scmDefaultFontFamily, pointSize), true);
            pConsole->commandSplitter->setSizes(sizesBefore);
            TestPixels::settle();

            const SearchWidths widths = searchWidthsOf(pField);
            QCOMPARE(pField->minimumWidth(), widths.floor);
            const int least = pConsole->minimumSizeHint().width();
            QCOMPARE(least, pConsole->layerCommandLine->minimumWidth() + pConsole->commandSplitter->handleWidth() + pRow->minimumSizeHint().width());

            pConsole->commandSplitter->setSizes({sizesBefore.at(0) + sizesBefore.at(1), 0});
            TestPixels::settle();
            QCOMPARE(pRow->width(), pRow->minimumSizeHint().width());
            QCOMPARE(pField->width(), pField->minimumWidth());
            QVERIFY2(!pGlyph->isVisible(), "at the console's least width the field kept its glyph");
            qInfo().noquote() << qsl("At %1 %2pt the console's least width is %3 pixels: the row's %4 with the field at %5, the readout at %6, the buttons at %7. The empty "
                                     "field gives its words %8, the placeholder takes %9; the cross shows from %10, the glyph from %11")
                                         .arg(QFontInfo(pField->font()).family())
                                         .arg(pointSize)
                                         .arg(least)
                                         .arg(pRow->minimumSizeHint().width())
                                         .arg(pField->minimumWidth())
                                         .arg(readout()->width())
                                         .arg(pField->height())
                                         .arg(wordsRoomOf(pField))
                                         .arg(widths.placeholder)
                                         .arg(widths.clearCross)
                                         .arg(widths.glyph);
            // The whole placeholder, and no slot kept for a cross
            QVERIFY2(widths.placeholder <= wordsRoomOf(pField) && wordsRoomOf(pField) < widths.placeholder + scmSideWidget,
                     qPrintable(qsl("at %1pt the empty field at its floor gives its words %2 pixels, the placeholder takes %3").arg(pointSize).arg(wordsRoomOf(pField)).arg(widths.placeholder)));
        }

        // A word for Search shorter than four typed characters: the characters set the floor
        pField->setPlaceholderText(qsl("Su"));
        pConsole->setFont(QFont(Host::scmDefaultFontFamily, 14), true);
        pConsole->applyFootStyle();
        pConsole->commandSplitter->setSizes(sizesBefore);
        TestPixels::settle();
        const SearchWidths shortWord = searchWidthsOf(pField);
        QVERIFY2(shortWord.typedWords > shortWord.placeholder, "the short placeholder is no shorter than four typed characters");
        QCOMPARE(pField->minimumWidth(), shortWord.floor);
        pConsole->commandSplitter->setSizes({sizesBefore.at(0) + sizesBefore.at(1), 0});
        TestPixels::settle();
        QCOMPARE(pField->width(), shortWord.floor);
        pField->setText(qsl("xxxx"));
        QVERIFY2(
                shortWord.typedWords <= wordsRoomOf(pField),
                qPrintable(
                        qsl("with a short placeholder the field at its floor gives typed words %1 pixels, four characters and the cursor take %2").arg(wordsRoomOf(pField)).arg(shortWord.typedWords)));
    }

    // With text the cross shows only from a width where the Aa switch, the cross and four typed characters fit; below it a
    // field holding text shows none, and Backspace still empties it. Neither the cross nor the glyph moves anything as it
    // comes and goes: the field's width comes from the row, not from its side widgets
    void test_theClearCrossShowsOnlyWhereTheTypedWordsFitBesideIt()
    {
        TMainConsole* pConsole = console();
        QLineEdit* pField = pConsole->mpBufferSearchBox;
        QWidget* pRow = pConsole->mpButtonMainLayer;
        QAction* pClear = clearActionOf(pField);
        QVERIFY2(pClear, "the search field has no clear cross");
        auto* pCross = qobject_cast<QToolButton*>(sideWidgetOf(pClear, pField));
        QVERIFY(pCross);
        auto* pGlyph = pField->findChild<QAction*>(qsl("consoleSearchGlyph"));
        QVERIFY(pGlyph);
        QWidget* pGlyphButton = sideWidgetOf(pGlyph, pField);
        QVERIFY(pGlyphButton);
        const QFont before = pConsole->font();
        const QList<int> sizesBefore = pConsole->commandSplitter->sizes();
        QCOMPARE(sizesBefore.size(), 2);
        const auto restore = qScopeGuard([pConsole, pField, before, sizesBefore]() {
            pField->clear();
            pConsole->setFont(before, true);
            pConsole->commandSplitter->setSizes(sizesBefore);
            TestPixels::settle();
        });
        const QString typed = qsl("xxxx");
        bool probedBelowTheCrossesWidth = false;
        for (const int pointSize : {14, 26}) {
            pConsole->setFont(QFont(Host::scmDefaultFontFamily, pointSize), true);
            pConsole->commandSplitter->setSizes(sizesBefore);
            pField->clear();
            TestPixels::settle();
            const SearchWidths widths = searchWidthsOf(pField);

            // At the floor, holding text: the cross only where the floor is as wide as the cross needs
            pConsole->commandSplitter->setSizes({sizesBefore.at(0) + sizesBefore.at(1), 0});
            TestPixels::settle();
            QCOMPARE(pField->width(), widths.floor);
            QTest::keyClicks(pField, typed);
            const bool crossAtTheFloor = widths.floor >= widths.clearCross;
            QVERIFY2(pCross->isVisibleTo(pField) == crossAtTheFloor,
                     qPrintable(qsl("at %1pt the field at its floor of %2 pixels holding text %3 its cross, which needs %4")
                                        .arg(pointSize)
                                        .arg(widths.floor)
                                        .arg(pCross->isVisibleTo(pField) ? qsl("shows") : qsl("hides"))
                                        .arg(widths.clearCross)));
            QVERIFY2(widths.typedWords <= wordsRoomOf(pField),
                     qPrintable(
                             qsl("at %1pt the field at its floor gives typed words %2 pixels, four characters and the cursor take %3").arg(pointSize).arg(wordsRoomOf(pField)).arg(widths.typedWords)));
            for (int character = 0; character < typed.size(); ++character) {
                QTest::keyClick(pField, Qt::Key_Backspace);
            }
            QVERIFY2(pField->text().isEmpty(), "Backspace did not empty the field at its floor");
            QVERIFY(!pCross->isVisibleTo(pField));

            // Each side widget comes and goes at its width with text in the field, moving neither the splitter, nor the
            // field, nor the least widths
            pField->setText(typed);
            const QList<QPair<QString, QPair<int, QWidget*>>> sideWidgets{{qsl("clear cross"), {widths.clearCross, pCross}}, {qsl("glyph"), {widths.glyph, pGlyphButton}}};
            for (const auto& [name, threshold] : sideWidgets) {
                const auto [width, pSideWidget] = threshold;
                if (width - 1 < widths.floor) {
                    continue;
                }
                if (pSideWidget == pCross) {
                    probedBelowTheCrossesWidth = true;
                }
                const QList<int> narrowSizes = setFieldWidth(width - 1);
                QCOMPARE(pField->width(), width - 1);
                QVERIFY2(!pSideWidget->isVisibleTo(pField), qPrintable(qsl("at %1pt and a pixel short of %2 the field holding text shows its %3").arg(pointSize).arg(width).arg(name)));
                const int rowLeast = pRow->minimumSizeHint().width();
                const int consoleLeast = pConsole->minimumSizeHint().width();
                const QList<int> wideSizes = setFieldWidth(width);
                QVERIFY2(pSideWidget->isVisibleTo(pField), qPrintable(qsl("at %1pt and %2 pixels the field holding text shows no %3").arg(pointSize).arg(width).arg(name)));
                QCOMPARE(pField->width(), width);
                QCOMPARE(pConsole->commandSplitter->sizes(), wideSizes);
                QCOMPARE(pRow->minimumSizeHint().width(), rowLeast);
                QCOMPARE(pConsole->minimumSizeHint().width(), consoleLeast);
                QVERIFY2(widths.typedWords <= wordsRoomOf(pField),
                         qPrintable(qsl("at %1pt with its %2 the field gives typed words %3 pixels, four characters and the cursor take %4")
                                            .arg(pointSize)
                                            .arg(name)
                                            .arg(wordsRoomOf(pField))
                                            .arg(widths.typedWords)));
                setFieldWidth(width - 1);
                QVERIFY(!pSideWidget->isVisibleTo(pField));
                QCOMPARE(pField->width(), width - 1);
                QCOMPARE(pConsole->commandSplitter->sizes(), narrowSizes);
                QCOMPARE(pRow->minimumSizeHint().width(), rowLeast);
            }

            // At its width the cross clears the field when clicked, and goes when the field is emptied from code too
            setFieldWidth(std::max(widths.clearCross, widths.floor));
            QVERIFY(pCross->isVisibleTo(pField));
            QTest::mouseClick(pCross, Qt::LeftButton);
            QVERIFY2(pField->text().isEmpty(), qPrintable(qsl("at %1pt clicking the clear cross at its width left the text").arg(pointSize)));
            QVERIFY(!pCross->isVisibleTo(pField));
            pField->setText(typed);
            QVERIFY(pCross->isVisibleTo(pField));
            pField->clear();
            QVERIFY(!pCross->isVisibleTo(pField));
        }
        QVERIFY2(probedBelowTheCrossesWidth, "at no font size could the field be narrower than the cross's width, so its going was never tried");
    }

    // A script's application sheet that names a class takes those controls from the design, whose rules set on a widget
    // would otherwise outrank it whatever their selectors. Cleared, it gives them back
    void test_anApplicationSheetTakesTheFootsButtonsAndFields()
    {
        TMainConsole* pConsole = console();
        QLineEdit* pField = pConsole->mpBufferSearchBox;
        QLineEdit* pLatency = readout();
        QToolButton* pStop = buttonNamed(qsl("consoleEmergencyStop"));
        QToolButton* pEarlier = buttonNamed(qsl("consoleSearchEarlier"));
        QToolButton* pTimeStamps = buttonNamed(qsl("consoleTimeStamps"));
        QToolButton* pMatchCase = buttonNamed(qsl("consoleSearchMatchCase"));
        QVERIFY(pLatency && pStop && pEarlier && pTimeStamps && pMatchCase);
        mudlet::self()->attachDebugArea(mpHost->getName());
        TConsole* pDebug = mudlet::smpDebugConsole.data();
        QVERIFY2(pDebug, "no Central Debug Console");
        pDebug->showSearchBar();
        QWidget* pBar = pDebug->mpFindBar.data();
        QVERIFY(pBar);
        auto* pClose = pBar->findChild<QToolButton*>(qsl("debugFindBarClose"));
        QVERIFY(pClose);
        const auto restore = qScopeGuard([pDebug]() {
            mudlet::self()->setAppStyleSheet(QString());
            QMetaObject::invokeMethod(pDebug, "hideSearchBar");
            TestPixels::settle();
        });
        pField->clear();
        TestPixels::settle();
        const QColor designFill = fieldFill();
        QVERIFY2(drawnByDesignAtRest(pStop), "the stop button is not drawn by the design to begin with");
        QVERIFY(!drawnByScriptRule(pConsole, pLatency));

        setScriptSheet(qsl("setAppStyleSheet"), scriptRule(qsl("QToolButton")));
        for (QToolButton* pButton : {pEarlier, pTimeStamps, pStop}) {
            QVERIFY2(drawnByScriptRule(pConsole, pButton), qPrintable(qsl("the application's sheet does not draw %1").arg(pButton->objectName())));
        }
        const QRgb matchCaseEdge = pixelOf(grabUnder(pConsole, pMatchCase), QPoint(pMatchCase->width() / 2, 0));
        QVERIFY2(matchCaseEdge == mScriptBorder.rgb(), qPrintable(qsl("the Match case switch's top edge is %1, not the application sheet's border").arg(describe(matchCaseEdge))));
        QVERIFY2(drawnByScriptRule(pBar, pClose), "the application's sheet does not draw the debug console's close button");
        QCOMPARE(fieldFill(), designFill);
        QCOMPARE(pStop->size(), QSize(pField->height(), pField->height()));

        setScriptSheet(qsl("setAppStyleSheet"), scriptRule(qsl("QLineEdit")));
        QVERIFY2(drawnByScriptRule(pConsole, pField), "the application's sheet does not draw the search field");
        QVERIFY2(drawnByScriptRule(pConsole, pLatency), "the application's sheet does not draw the latency readout");
        QVERIFY2(drawnByScriptRule(pBar, pDebug->mpBufferSearchBox), "the application's sheet does not draw the debug console's search field");
        QVERIFY2(everyReadingFits(pLatency), "inside the application sheet's border the readout has no room for its words");
        QVERIFY2(drawnByDesignAtRest(pStop), "a sheet for fields took the buttons from the design");
        QCOMPARE(pField->height(), pStop->height());
        QCOMPARE(pDebug->mpBufferSearchBox->height(), pClose->height());

        setScriptSheet(qsl("setAppStyleSheet"), QString());
        QCOMPARE(fieldFill(), designFill);
        QVERIFY2(!drawnByScriptRule(pConsole, pLatency), "the readout kept the application sheet's look after it was cleared");
        QVERIFY2(drawnByDesignAtRest(pStop), "the buttons did not go back to the design");
        QVERIFY(everyReadingFits(pLatency));
    }

    // The same for the profile's sheet, which Mudlet sets on the main console the foot stands in
    void test_aProfileSheetTakesTheFootsButtonsAndFields()
    {
        TMainConsole* pConsole = console();
        QLineEdit* pField = pConsole->mpBufferSearchBox;
        QLineEdit* pLatency = readout();
        QToolButton* pStop = buttonNamed(qsl("consoleEmergencyStop"));
        QToolButton* pLog = buttonNamed(qsl("consoleLog"));
        QVERIFY(pLatency && pStop && pLog);
        const auto restore = qScopeGuard([this]() {
            mpHost->setProfileStyleSheet(QString());
            TestPixels::settle();
        });
        pField->clear();
        TestPixels::settle();
        const QColor designFill = fieldFill();

        setScriptSheet(qsl("setProfileStyleSheet"), scriptRule(qsl("QToolButton")) + scriptRule(qsl("QLineEdit")));
        for (QWidget* pControl : QList<QWidget*>{pLog, pStop, pField, pLatency}) {
            QVERIFY2(drawnByScriptRule(pConsole, pControl), qPrintable(qsl("the profile's sheet does not draw %1").arg(pControl->objectName())));
        }
        QVERIFY2(everyReadingFits(pLatency), "inside the profile sheet's border the readout has no room for its words");
        QCOMPARE(pField->height(), pStop->height());

        setScriptSheet(qsl("setProfileStyleSheet"), QString());
        QCOMPARE(fieldFill(), designFill);
        QVERIFY2(drawnByDesignAtRest(pStop), "the buttons did not go back to the design");
        QVERIFY2(!drawnByScriptRule(pConsole, pLatency), "the readout kept the profile sheet's look after it was cleared");
    }

    // The readout keeps one width whatever it shows, so neither the stop button nor the console's least width moves with
    // the connection, whichever state a restyle comes in. Leaves the session connected again, for the test after it
    void test_theReadoutAndTheLeastWidthHoldThroughADropAndAReconnect()
    {
        TMainConsole* pConsole = console();
        QLineEdit* pLatency = readout();
        QVERIFY(pLatency);
        const QString disconnected = qsl("Disconnected");
        QCOMPARE(mpHost->mTelnet.getConnectionState(), QAbstractSocket::ConnectedState);
        pConsole->finishIncomingText(false);
        QTRY_VERIFY(!pLatency->text().isEmpty() && pLatency->text() != disconnected);
        const FootLayout timed = restyledFoot();

        QSignalSpy dropped(&mpHost->mTelnet, &cTelnet::signal_disconnected);
        mpHost->mTelnet.disconnectIt();
        QVERIFY(!dropped.isEmpty() || dropped.wait(5000));
        QCOMPARE(pLatency->text(), disconnected);
        const FootLayout noConnection = restyledFoot();

        // The console empties the readout as the connection is made, until the game's first text is timed; this runs
        // after it
        FootLayout noReadingYet;
        const QMetaObject::Connection restyleOnConnect = connect(&mpHost->mTelnet, &cTelnet::signal_connected, this, [this, &noReadingYet]() {
            noReadingYet = restyledFoot();
        });
        const auto stopRestyling = qScopeGuard([restyleOnConnect]() {
            QObject::disconnect(restyleOnConnect);
        });
        QSignalSpy connected(&mpHost->mTelnet, &cTelnet::signal_connected);
        mpHost->mTelnet.connectIt(mSession.address(), mSession.port().toInt());
        QVERIFY2(mpHost->mTelnet.getConnectionState() != QAbstractSocket::ConnectedState, "the connection was made before the readout could be measured while it was being made");
        const FootLayout connecting = restyledFoot();
        QVERIFY2(!connected.isEmpty() || connected.wait(8000), "the session did not connect to the stub server again");
        QVERIFY2(noReadingYet.reading.isEmpty(), qPrintable(qsl("the readout showed \"%1\" as the connection was made, not nothing").arg(noReadingYet.reading)));
        QCOMPARE(connecting.reading, disconnected);

        const QList<QPair<QString, FootLayout>> states{{qsl("with no connection"), noConnection}, {qsl("while connecting"), connecting}, {qsl("connected with no reading yet"), noReadingYet}};
        for (const auto& [state, foot] : states) {
            QVERIFY2(foot.readoutWidth == timed.readoutWidth, qPrintable(qsl("%1 the readout is %2 pixels wide, with a reading %3").arg(state).arg(foot.readoutWidth).arg(timed.readoutWidth)));
            QVERIFY2(foot.stopAt == timed.stopAt, qPrintable(qsl("%1 the stop button stands at %2, with a reading at %3").arg(state).arg(foot.stopAt).arg(timed.stopAt)));
            QVERIFY2(foot.leastWidth == timed.leastWidth, qPrintable(qsl("%1 the console's least width is %2 pixels, with a reading %3").arg(state).arg(foot.leastWidth).arg(timed.leastWidth)));
        }
        TestPixels::settle();
        QVERIFY(everyReadingFits(pLatency));
    }

    // It drops the session's connection
    void test_theReadoutSaysDisconnectedWithNoConnection()
    {
        TMainConsole* pConsole = console();
        QLineEdit* pLatency = readout();
        QToolButton* pStop = buttonNamed(qsl("consoleEmergencyStop"));
        QVERIFY(pLatency);
        QVERIFY(pStop);
        const QString disconnected = qsl("Disconnected");
        QCOMPARE(mpHost->mTelnet.getConnectionState(), QAbstractSocket::ConnectedState);
        pConsole->finishIncomingText(false);
        QTRY_VERIFY(!pLatency->text().isEmpty() && pLatency->text() != disconnected);
        TestPixels::settle();
        const int timedWidth = pLatency->width();
        const int timedStop = pStop->mapTo(pConsole, QPoint()).x();

        QSignalSpy disconnectedSpy(&mpHost->mTelnet, &cTelnet::signal_disconnected);
        mpHost->mTelnet.disconnectIt();
        // Read before anything posted runs where the socket closes at once: the messages the disconnection prints
        // pass through the pacer as well, and would cover for a readout that is not told the connection ended
        QVERIFY(!disconnectedSpy.isEmpty() || disconnectedSpy.wait(5000));
        QCOMPARE(pLatency->text(), disconnected);
        // The word has the timings' room, so the buttons stay where they stood
        TestPixels::settle();
        QCOMPARE(pLatency->width(), timedWidth);
        QCOMPARE(pStop->mapTo(pConsole, QPoint()).x(), timedStop);
        QVERIFY2(wordsFit(pLatency, disconnected), "the word does not fit the readout");

        // A message or an echo printed with no connection passes through here too, and has nothing to time
        pConsole->finishIncomingText(false);
        QTest::qWait(100);
        QCOMPARE(pLatency->text(), disconnected);
    }

    // As reported on the pull request: a restyle after the connection is made, before the game's first text is timed,
    // measured the readout for no words at all, and a drop then left the word cut off. Leaves the session disconnected
    void test_aDropAfterARestyleWithNoReadingYetShowsTheWholeWord()
    {
        QLineEdit* pLatency = readout();
        QVERIFY(pLatency);
        QVERIFY(mpHost->mTelnet.getConnectionState() != QAbstractSocket::ConnectedState);
        QString readingAtRestyle = qsl("not restyled");
        const QMetaObject::Connection restyleOnConnect = connect(&mpHost->mTelnet, &cTelnet::signal_connected, this, [this, pLatency, &readingAtRestyle]() {
            readingAtRestyle = pLatency->text();
            console()->applyFootStyle();
        });
        const auto stopRestyling = qScopeGuard([restyleOnConnect]() {
            QObject::disconnect(restyleOnConnect);
        });
        QSignalSpy connected(&mpHost->mTelnet, &cTelnet::signal_connected);
        mpHost->mTelnet.connectIt(mSession.address(), mSession.port().toInt());
        QVERIFY2(!connected.isEmpty() || connected.wait(8000), "the session did not connect to the stub server again");
        QSignalSpy dropped(&mpHost->mTelnet, &cTelnet::signal_disconnected);
        mpHost->mTelnet.disconnectIt();
        QVERIFY(!dropped.isEmpty() || dropped.wait(5000));
        QVERIFY2(readingAtRestyle.isEmpty(), qPrintable(qsl("the readout showed \"%1\" at the restyle, not nothing").arg(readingAtRestyle)));

        QCOMPARE(pLatency->text(), qsl("Disconnected"));
        TestPixels::settle();
        QVERIFY2(wordsFit(pLatency, pLatency->text()),
                 qPrintable(qsl("the readout has %1 pixels for its words, \"%2\" takes %3")
                                    .arg(roomForWords(pLatency))
                                    .arg(pLatency->text())
                                    .arg(pLatency->fontMetrics().horizontalAdvance(pLatency->text()))));
    }

    // A language whose word for no connection is longer than the timings gets a readout wide enough for it. With no
    // connection, as the test before leaves the session
    void test_theReadoutKeepsRoomForALongerWordForNoConnection()
    {
        TMainConsole* pConsole = console();
        QLineEdit* pLatency = readout();
        QVERIFY(pLatency);
        QVERIFY(mpHost->mTelnet.getConnectionState() != QAbstractSocket::ConnectedState);
        const int englishWidth = pLatency->width();
        LongerWordForNoConnection language;
        QVERIFY(QCoreApplication::installTranslator(&language));
        const auto restore = qScopeGuard([pConsole, &language]() {
            QCoreApplication::removeTranslator(&language);
            pConsole->applyFootStyle();
            QMetaObject::invokeMethod(pConsole, "slot_refreshLatencyBox");
            TestPixels::settle();
        });

        pConsole->applyFootStyle();
        // A message printed with no connection shows the word again, through the pacer
        pConsole->finishIncomingText(false);
        QTRY_COMPARE(pLatency->text(), LongerWordForNoConnection::scmWord);
        TestPixels::settle();
        QVERIFY2(pLatency->width() > englishWidth, "the readout kept the width the English words take");
        QVERIFY2(wordsFit(pLatency, pLatency->text()),
                 qPrintable(qsl("the readout has %1 pixels for its words, \"%2\" takes %3")
                                    .arg(roomForWords(pLatency))
                                    .arg(pLatency->text())
                                    .arg(pLatency->fontMetrics().horizontalAdvance(pLatency->text()))));
    }

    // Last: the profile it opens stays open until the session ends
    void test_aProfileOpenedWithNoConnectionHasRoomForTheWordFromTheStart()
    {
        const QString offline = qsl("ConsoleFootDesign-Offline");
        MudletApp::getQSettings()->setValue(qsl("uiTourShown"), true);
        QVERIFY(QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, offline)));
        // The splitter every profile's console joins
        QWidget* pProfiles = console()->parentWidget();
        QVERIFY(pProfiles);
        ReadoutAsItJoins asItJoins;
        pProfiles->installEventFilter(&asItJoins);
        const bool opened = TAppFrontend::instance()->openProfile(offline, false);
        pProfiles->removeEventFilter(&asItJoins);
        QVERIFY2(opened, "no profile could be opened with no connection");
        Host* pOffline = HostManager::self()->getHost(offline);
        QVERIFY2(pOffline && pOffline->mainConsoleView(), "the profile opened with no main console");
        const auto backToTheTestProfile = qScopeGuard([this]() {
            mudlet::self()->activateProfile(mpHost);
            TestPixels::settle();
        });
        QLineEdit* pLatency = pOffline->mainConsoleView()->findChild<QLineEdit*>(qsl("consoleLatency"));
        QVERIFY(pLatency);
        QCOMPARE(pLatency->text(), qsl("Disconnected"));
        // The restyles queued while the console was built, after a font change or a polish, would cover for a
        // readout not given its width as it was built
        QCOMPARE(asItJoins.mText, pLatency->text());
        TestPixels::settle();
        QVERIFY2(asItJoins.mWidth == pLatency->maximumWidth(),
                 qPrintable(qsl("as the console joined the window its readout was held to %1 pixels, later to %2").arg(asItJoins.mWidth).arg(pLatency->maximumWidth())));
        QVERIFY(everyReadingFits(pLatency));
    }
};

#include "ConsoleFootDesignTest.moc"
MUDLET_GROUPED_TEST_MAIN(ConsoleFootDesignTest)
