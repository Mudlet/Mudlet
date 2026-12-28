/***************************************************************************
 *   Copyright (C) 2026 by Vadim Peretokin - vadim.peretokin@mudlet.org    *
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
 * TStyle paints the profile strip with no stylesheet - the word, its underline, the hairline, the
 * cross, the indicator and their geometry - so only a grab shows them, and in both appearances,
 * since an ink can read in one and vanish in the other. The marks a profile's new output puts on
 * its tab are read off the grab too, as that is the one place a player sees them.
 *
 * Run with: ctest -R ProfileTabBarStyleTest -V
 */

#include <QAbstractButton>
#include <QApplication>
#include <QFontDatabase>
#include <QFontInfo>
#include <QFontMetrics>
#include <QHash>
#include <QHoverEvent>
#include <QImage>
#include <QPainter>
#include <QPalette>
#include <QProxyStyle>
#include <QResizeEvent>
#include <QMouseEvent>
#include <QScopeGuard>
#include <QSet>
#include <QStyleFactory>
#include <QStyleOptionTab>
#include <QToolBar>
#include <QToolButton>
#include <QtTest/QtTest>

#include "DarkTheme.h"
#include "PixelTestHelper.h"
#include "TTabBar.h"
#include "uiDesign.h"

#include <limits>

#include "GroupedTest.h"

// initStyleOption() is protected, and the option it fills is the only source of the text's rectangle
class ExposedTabBar : public TTabBar
{
public:
    using QTabBar::initStyleOption;
    using TTabBar::TTabBar;
};

// Stands in for the native style TStyle's proxy base would build on demand, which on Windows 10
// paints from the OS theme rather than from Mudlet's palette (#8999)
class NativeBaseTrap : public QProxyStyle
{
public:
    NativeBaseTrap()
    : QProxyStyle(QStyleFactory::create(qsl("Fusion")))
    {
    }

    mutable QStringList mPainted;

    void drawControl(ControlElement element, const QStyleOption* option, QPainter* painter, const QWidget* widget) const override
    {
        mPainted << qsl("control %1").arg(QString::number(element));
        QProxyStyle::drawControl(element, option, painter, widget);
    }
    void drawPrimitive(PrimitiveElement element, const QStyleOption* option, QPainter* painter, const QWidget* widget) const override
    {
        mPainted << qsl("primitive %1").arg(QString::number(element));
        QProxyStyle::drawPrimitive(element, option, painter, widget);
    }
    void drawComplexControl(ComplexControl control, const QStyleOptionComplex* option, QPainter* painter, const QWidget* widget) const override
    {
        mPainted << qsl("complex control %1").arg(QString::number(control));
        QProxyStyle::drawComplexControl(control, option, painter, widget);
    }
};

class ProfileTabBarStyleTest : public QObject
{
    Q_OBJECT

private:
    ExposedTabBar* mpTabBar = nullptr;
    QPalette mSavedPalette;

    // A flat fill is written rather than blended, so it agrees with the token to a level or two
    static constexpr int scmInkTolerance = 2;
    // Wider than three short names need, so every tab is given a share of the spare width
    static constexpr int scmBarWidth = 600;

    static QString saidAs(const QColor& colour) { return colour.name(QColor::HexArgb); }

    // A never-shown widget keeps its resize pending until rendered, and QTabBar lays out its tabs
    // on that event, so the tabs would be measured for a top-level's default width
    static void layOutAtItsOwnSize(QTabBar* pTabBar)
    {
        QResizeEvent resized(pTabBar->size(), QSize());
        QApplication::sendEvent(pTabBar, &resized);
        QCoreApplication::processEvents();
    }

    static QColor commonestColour(const QImage& image)
    {
        QHash<QRgb, int> counts;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                ++counts[image.pixel(x, y)];
            }
        }
        QRgb commonest = 0;
        int most = -1;
        for (auto it = counts.cbegin(); it != counts.cend(); ++it) {
            if (it.value() > most) {
                most = it.value();
                commonest = it.key();
            }
        }
        return QColor(commonest);
    }

    static QRect scannedIn(const QImage& strip, const QRect& box)
    {
        const qreal ratio = strip.devicePixelRatio();
        return QRect(qRound(box.left() * ratio), qRound(box.top() * ratio), qRound(box.width() * ratio), qRound(box.height() * ratio)) & strip.rect();
    }

    // Thresholded against the word's own ink: a fixed distance would count a stronger ink as more word
    static int inkCoverage(const QImage& strip, const QRect& box, const QColor& ink)
    {
        const QRect scanned = scannedIn(strip, box);
        const QColor behind = commonestColour(strip.copy(scanned));
        const int reach = TestPixels::distance(behind, ink);
        int touched = 0;
        for (int y = scanned.top(); y <= scanned.bottom(); ++y) {
            for (int x = scanned.left(); x <= scanned.right(); ++x) {
                if (2 * TestPixels::distance(QColor(strip.pixel(x, y)), behind) >= reach) {
                    ++touched;
                }
            }
        }
        return touched;
    }

    static int inkedWidth(const QImage& strip, const QRect& box, const QColor& ink)
    {
        const qreal ratio = strip.devicePixelRatio();
        const QRect scanned = scannedIn(strip, box);
        const QColor behind = commonestColour(strip.copy(scanned));
        const int reach = TestPixels::distance(behind, ink);
        int left = -1;
        int right = -1;
        for (int x = scanned.left(); x <= scanned.right(); ++x) {
            for (int y = scanned.top(); y <= scanned.bottom(); ++y) {
                if (2 * TestPixels::distance(QColor(strip.pixel(x, y)), behind) >= reach) {
                    left = left < 0 ? x : left;
                    right = x;
                    break;
                }
            }
        }
        return left < 0 ? 0 : qRound((right - left + 1) / ratio);
    }

    // The pixel of a word furthest from what it is written on carries its ink: antialiasing leaves
    // only the stems at full coverage
    static QColor strongestInk(const QImage& strip, const QRect& box)
    {
        const QRect scanned = scannedIn(strip, box);
        const QColor behind = commonestColour(strip.copy(scanned));
        QColor strongest = behind;
        for (int y = scanned.top(); y <= scanned.bottom(); ++y) {
            for (int x = scanned.left(); x <= scanned.right(); ++x) {
                const QColor pixel(strip.pixel(x, y));
                if (TestPixels::distance(pixel, behind) > TestPixels::distance(strongest, behind)) {
                    strongest = pixel;
                }
            }
        }
        return strongest;
    }

    // A word's pixels at least halfway from the surface to its ink, from the corner of the box they fill, so the same
    // word drawn at two places lines up
    static QSet<QPoint> inkShape(const QImage& image, const QRect& scanned, const QColor& behind, const QColor& ink)
    {
        const int reach = TestPixels::distance(behind, ink);
        QList<QPoint> inked;
        QPoint corner = scanned.bottomRight();
        for (int y = scanned.top(); y <= scanned.bottom(); ++y) {
            for (int x = scanned.left(); x <= scanned.right(); ++x) {
                if (2 * TestPixels::distance(QColor(image.pixel(x, y)), behind) >= reach) {
                    inked.append(QPoint(x, y));
                    corner = QPoint(std::min(corner.x(), x), std::min(corner.y(), y));
                }
            }
        }
        QSet<QPoint> shape;
        for (const QPoint& point : inked) {
            shape.insert(point - corner);
        }
        return shape;
    }

    static QSet<QPoint> drawnShape(const QFont& font, const QString& text, const QColor& ink, const QColor& behind, const qreal ratio, const qreal shift)
    {
        const QFontMetrics metrics(font);
        QImage drawn(QSize(metrics.horizontalAdvance(text) + 8, metrics.height() + 4) * ratio, QImage::Format_ARGB32);
        drawn.setDevicePixelRatio(ratio);
        drawn.fill(behind);
        QPainter painter(&drawn);
        painter.setFont(font);
        painter.setPen(ink);
        painter.drawText(QPointF(4 + shift, 2 + metrics.ascent()), text);
        painter.end();
        return inkShape(drawn, drawn.rect(), behind, ink);
    }

    // How many pixels the word is off the same word drawn in the font, starting it at each quarter of a device pixel
    // since the tab can start it anywhere within one
    static qsizetype offTheDrawing(const QSet<QPoint>& word, const QFont& font, const QString& text, const QColor& ink, const QColor& behind, const qreal ratio)
    {
        qsizetype nearest = std::numeric_limits<qsizetype>::max();
        for (int quarter = 0; quarter < 4; ++quarter) {
            const QSet<QPoint> drawn = drawnShape(font, text, ink, behind, ratio, quarter / (4 * ratio));
            nearest = std::min(nearest, (word - drawn).size() + (drawn - word).size());
        }
        return nearest;
    }

    static QRect wordBoxOf(ExposedTabBar& bar, const int index)
    {
        QStyleOptionTab option;
        bar.initStyleOption(&option, index);
        return bar.style()->subElementRect(QStyle::SE_TabBarTabText, &option, &bar);
    }

    // Mirrors TStyle::layoutTab(): each tab leads with scmTabStripInset of the gap and trails the rest, or the cross's
    // square in its place
    static QRect contentOf(const QTabBar& bar, const int index)
    {
        const bool crossed = bar.tabButton(index, QTabBar::RightSide);
        return bar.tabRect(index).adjusted(uiDesign::scmTabStripInset, 0, crossed ? 0 : uiDesign::scmTabStripInset - uiDesign::scmTabGap, 0);
    }
    QRect contentOf(const int index) const { return contentOf(*mpTabBar, index); }

    static QRect lineOf(const QTabBar& bar, const int index)
    {
        const QRect tab = bar.tabRect(index);
        return QRect(tab.left(), tab.top() + uiDesign::scmTabPaddingTop, tab.width(), tab.height() - uiDesign::scmTabPaddingTop - uiDesign::scmTabPaddingBottom);
    }

    // Near the tab's trailing end, on the word's line, past the cross's glyph in its square: where nothing but the
    // surface is drawn
    QPoint gapSpot(const int index) const
    {
        const QRect tab = mpTabBar->tabRect(index);
        return QPoint(tab.right() - (uiDesign::scmTabGap - uiDesign::scmTabStripInset) / 2, lineOf(*mpTabBar, index).center().y());
    }

    // The indicator leads the word, wherever in its tab the word is centred
    QRect indicatorOf(const int index) const
    {
        const QRect line = lineOf(*mpTabBar, index);
        return QRect(wordBoxOf(*mpTabBar, index).left() - TStyle::sIndicatorReservedWidth,
                     line.top() + (line.height() - TStyle::sIndicatorDiameter) / 2,
                     TStyle::sIndicatorDiameter,
                     TStyle::sIndicatorDiameter);
    }

    QAbstractButton* crossOf(const int index) const { return qobject_cast<QAbstractButton*>(mpTabBar->tabButton(index, QTabBar::RightSide)); }

    // QTest::mouseMove does not always reach a window nothing is compositing, so the hover event
    // is sent as well
    void hoverOver(const int index)
    {
        const QPoint over = mpTabBar->tabRect(index).center();
        QTest::mouseMove(mpTabBar, over);
        QCoreApplication::processEvents();
        QHoverEvent hover(QEvent::HoverMove, QPointF(over), QPointF(over), QPointF(-1, -1));
        QApplication::sendEvent(mpTabBar, &hover);
        QCoreApplication::processEvents();
    }

    // The accent on the bottom rows under a tab's content, the hairline under the rest
    static bool standsOnTheUnderline(const QImage& strip, const QTabBar& bar, const int index, const uiDesign::ThemeTokens& tokens, QString* pWhy)
    {
        const QRect content = contentOf(bar, index);
        const int bottom = bar.tabRect(index).bottom();
        for (int row = bottom - uiDesign::scmTabUnderlineWidth + 1; row <= bottom; ++row) {
            for (int x = content.left(); x <= content.right(); ++x) {
                const QColor read = TestPixels::sampled(strip, QPoint(x, row));
                if (!TestPixels::readsAs(read, tokens.accent, scmInkTolerance)) {
                    *pWhy = qsl("at %1,%2 under tab %3 it reads %4 rather than the accent %5")
                                    .arg(QString::number(x), QString::number(row), QString::number(index), saidAs(read), saidAs(tokens.accent));
                    return false;
                }
            }
        }
        return true;
    }

    static bool carriesNoAccent(const QImage& strip, const QTabBar& bar, const int index, const uiDesign::ThemeTokens& tokens, QString* pWhy)
    {
        const QRect tab = bar.tabRect(index);
        for (int row = tab.bottom() - uiDesign::scmTabFocusUnderlineWidth + 1; row <= tab.bottom(); ++row) {
            for (int x = tab.left(); x <= tab.right(); ++x) {
                const QColor read = TestPixels::sampled(strip, QPoint(x, row));
                if (TestPixels::readsAs(read, tokens.accent, scmInkTolerance)) {
                    *pWhy = qsl("tab %1 carries the accent at %2,%3").arg(QString::number(index), QString::number(x), QString::number(row));
                    return false;
                }
            }
        }
        return true;
    }

    void theChosenTabStandsOnTheUnderline()
    {
        const QImage strip = TestPixels::shot(mpTabBar);
        const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
        const QColor surface = commonestColour(strip);

        for (const int index : {0, 2}) {
            const QColor beside = TestPixels::sampled(strip, gapSpot(index));
            QVERIFY2(TestPixels::readsAs(beside, surface, 0),
                     qPrintable(qsl("tab %1 is drawn on %2 rather than on the strip's own surface %3 - a tab is still filled").arg(QString::number(index), saidAs(beside), saidAs(surface))));
        }

        QString why;
        QVERIFY2(standsOnTheUnderline(strip, *mpTabBar, 0, tokens, &why), qPrintable(qsl("the tab on show stands on no accent underline: %1").arg(why)));
        const QColor overTheUnderline = TestPixels::sampled(strip, QPoint(contentOf(0).center().x(), mpTabBar->tabRect(0).bottom() - uiDesign::scmTabUnderlineWidth));
        QVERIFY2(!TestPixels::readsAs(overTheUnderline, tokens.accent, scmInkTolerance), "the underline is thicker than the design's two pixels, though the bar takes no keyboard focus");
        QVERIFY2(carriesNoAccent(strip, *mpTabBar, 2, tokens, &why), qPrintable(qsl("a tab that is not on show reads as chosen: %1").arg(why)));

        const QColor underTheRest = TestPixels::sampled(strip, QPoint(contentOf(2).center().x(), mpTabBar->tabRect(2).bottom()));
        QVERIFY2(TestPixels::readsAs(underTheRest, tokens.border, scmInkTolerance),
                 qPrintable(qsl("the tab that is not on show stands on %1 rather than the hairline %2").arg(saidAs(underTheRest), saidAs(tokens.border))));
        // Under a tab that is not on show, at the bar's far end
        QVERIFY2(contentOf(mpTabBar->currentIndex()).right() < mpTabBar->width() - 1, "SETUP: the chosen tab's underline reaches the bar's far end, so the hairline there cannot be read");
        const QColor farEnd = TestPixels::sampled(strip, QPoint(mpTabBar->width() - 1, mpTabBar->height() - 1));
        QVERIFY2(TestPixels::readsAs(farEnd, tokens.border, scmInkTolerance),
                 qPrintable(qsl("at the bar's far end, past every tab's content, its bottom row reads %1 rather than the hairline %2").arg(saidAs(farEnd), saidAs(tokens.border))));
    }

    // Nearer the accent's ink than the chrome tone or the full text ink
    void theChosenWordIsTheAccentInk()
    {
        const QImage strip = TestPixels::shot(mpTabBar);
        const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
        const QColor wanted = uiDesign::readableOn(tokens.page, tokens.accentText, tokens.text, uiDesign::scmTextMinimumRatio);
        const QColor ink = strongestInk(strip, wordBoxOf(*mpTabBar, 0));
        QVERIFY2(TestPixels::distance(ink, wanted) < TestPixels::distance(ink, tokens.mutedText) && TestPixels::distance(ink, wanted) < TestPixels::distance(ink, tokens.text),
                 qPrintable(qsl("the word on the tab on show is written in %1, nearer the chrome tone %2 or the text ink %3 than the accent's ink %4")
                                    .arg(saidAs(ink), saidAs(tokens.mutedText), saidAs(tokens.text), saidAs(wanted))));
    }

    void theIndicatorIsAStateColour()
    {
        const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();

        for (const int index : {0, 2}) {
            mpTabBar->setTabConnectionIndicator(index, TabConnectionIndicator::Connected);
            QImage strip = TestPixels::shot(mpTabBar);
            const QColor dot = TestPixels::sampled(strip, indicatorOf(index).center());
            const QColor wantedDot = uiDesign::readableOn(tokens.page, uiDesign::stateColor(uiDesign::scmStateHue_ok, tokens.darkPage), tokens.text, uiDesign::scmQuietMinimumRatio);
            QVERIFY2(TestPixels::readsAs(dot, wantedDot, scmInkTolerance),
                     qPrintable(
                             qsl("a connected profile's dot on tab %1 is not the state colour for something working: %2 rather than %3").arg(QString::number(index), saidAs(dot), saidAs(wantedDot))));
            mpTabBar->setTabConnectionIndicator(index, TabConnectionIndicator::None);
        }

        // The ring is in the ink of the word beside it
        mpTabBar->setTabConnectionIndicator(2, TabConnectionIndicator::Disconnected);
        const QImage strip = TestPixels::shot(mpTabBar);
        const QRect box = indicatorOf(2);
        const QColor ring = TestPixels::sampled(strip, QPoint(box.left(), box.center().y()));
        QVERIFY2(TestPixels::readsAs(ring, tokens.mutedText, scmInkTolerance),
                 qPrintable(qsl("a disconnected profile's ring is not drawn in the chrome tone of its word: %1 rather than %2").arg(saidAs(ring), saidAs(tokens.mutedText))));
        mpTabBar->setTabConnectionIndicator(2, TabConnectionIndicator::None);
        QCoreApplication::processEvents();
    }

    // Read off the two grabs, not worked out: the cross's wash and a flat toolbar button's fill come out as the same
    // pixels, under the pointer and held down, as the strip paints the same page behind itself as the bar does
    void crossWashMatchesTheToolbarsFill(const QString& appearance)
    {
        const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
        QToolBar bar;
        bar.setObjectName(qsl("washedBar"));
        bar.setStyleSheet(uiDesign::toolBarStyleSheet(qsl("QToolBar#washedBar"), uiDesign::ToolBarSeam::Bottom, tokens));
        QToolButton* pButton = qobject_cast<QToolButton*>(bar.widgetForAction(bar.addAction(qsl("Wash"))));
        QVERIFY(pButton);
        bar.show();
        QVERIFY(QTest::qWaitForWindowExposed(&bar));

        QAbstractButton* pCross = crossOf(2);
        QVERIFY(pCross);

        // Past the button's rounded corner and above its word; in the cross's wash above its glyph
        const QPoint buttonSpot(pButton->geometry().left() + uiDesign::scmToolBarButtonRadius + 2, pButton->geometry().top() + 2);
        const QPoint crossSpot(pCross->geometry().center().x(), pCross->geometry().top() + uiDesign::scmTabCloseWashInset + 1);
        const QColor barSurface = TestPixels::sampled(TestPixels::shot(&bar), buttonSpot);
        const QColor stripSurface = TestPixels::sampled(TestPixels::shot(mpTabBar), crossSpot);
        QVERIFY2(TestPixels::readsAs(barSurface, stripSurface, 0), qPrintable(qsl("%1: SETUP: the bar stands on %2 and the strip on %3").arg(appearance, saidAs(barSurface), saidAs(stripSurface))));

        // As QApplication marks the widget the pointer enters, with the events a button lit by its sheet reacts to
        const auto pointAt = [](QWidget* pWidget, const bool over) {
            const QPointF at(pWidget->rect().center());
            pWidget->setAttribute(Qt::WA_UnderMouse, over);
            if (over) {
                QEnterEvent entered(at, at, QPointF(pWidget->mapToGlobal(at.toPoint())));
                QApplication::sendEvent(pWidget, &entered);
                QHoverEvent hovered(QEvent::HoverEnter, at, at, QPointF(-1, -1));
                QApplication::sendEvent(pWidget, &hovered);
            } else {
                QEvent left(QEvent::Leave);
                QApplication::sendEvent(pWidget, &left);
                QHoverEvent unhovered(QEvent::HoverLeave, QPointF(-1, -1), QPointF(-1, -1), at);
                QApplication::sendEvent(pWidget, &unhovered);
            }
            pWidget->update();
            QCoreApplication::processEvents();
        };

        pointAt(pButton, true);
        pointAt(pCross, true);
        const QColor buttonHover = TestPixels::sampled(TestPixels::shot(&bar), buttonSpot);
        const QColor crossHover = TestPixels::sampled(TestPixels::shot(mpTabBar), crossSpot);
        pButton->setDown(true);
        pCross->setDown(true);
        const QColor buttonPressed = TestPixels::sampled(TestPixels::shot(&bar), buttonSpot);
        const QColor crossPressed = TestPixels::sampled(TestPixels::shot(mpTabBar), crossSpot);
        pButton->setDown(false);
        pCross->setDown(false);
        pointAt(pButton, false);
        pointAt(pCross, false);
        qInfo().noquote() << qsl("  %1: on %2 a toolbar button reads %3 under the pointer and %4 held down; the cross %5 and %6")
                                     .arg(appearance, saidAs(barSurface), saidAs(buttonHover), saidAs(buttonPressed), saidAs(crossHover), saidAs(crossPressed));

        QVERIFY2(!TestPixels::readsAs(buttonHover, barSurface, 0), qPrintable(qsl("%1: SETUP: the toolbar button under the pointer is not washed at all").arg(appearance)));
        QVERIFY2(TestPixels::readsAs(crossHover, buttonHover, 1),
                 qPrintable(qsl("%1: under the pointer the cross's wash reads %2 and a toolbar button's fill %3 on the same surface %4")
                                    .arg(appearance, saidAs(crossHover), saidAs(buttonHover), saidAs(barSurface))));
        QVERIFY2(TestPixels::readsAs(crossPressed, buttonPressed, 1),
                 qPrintable(qsl("%1: held down the cross's wash reads %2 and a toolbar button's fill %3 on the same surface %4")
                                    .arg(appearance, saidAs(crossPressed), saidAs(buttonPressed), saidAs(barSurface))));
    }

private slots:
    void init()
    {
        mSavedPalette = QApplication::palette();
        mpTabBar = new ExposedTabBar(nullptr);
        // In mudlet.cpp's order: the crosses have to exist before the tabs, or QTabBar silently makes its own
        mpTabBar->setMovable(true);
        mpTabBar->setTabsClosable(true);
        for (const QString& profileName : {qsl("Alpha"), qsl("Bravo"), qsl("Delta")}) {
            mpTabBar->setTabData(mpTabBar->addTab(profileName), profileName);
        }
        mpTabBar->resize(scmBarWidth, mpTabBar->sizeHint().height());
        layOutAtItsOwnSize(mpTabBar);
    }

    void cleanup()
    {
        delete mpTabBar;
        mpTabBar = nullptr;
        QApplication::setPalette(mSavedPalette);
    }

    // A square as tall as the tab at its trailing end, so what lights under the pointer is what can be pressed
    void test_theCrossTrailsTheWordAndIsTheDesignsSize()
    {
        for (int i = 0; i < mpTabBar->count(); ++i) {
            QAbstractButton* pCross = crossOf(i);
            QVERIFY2(pCross, qPrintable(qsl("tab %1 carries no cross on its trailing edge").arg(QString::number(i))));
            QVERIFY2(!mpTabBar->tabButton(i, QTabBar::LeftSide), qPrintable(qsl("tab %1 carries a cross in front of its word, where the platform puts it").arg(QString::number(i))));
            const QRect tab = mpTabBar->tabRect(i);
            const QRect square = pCross->geometry();
            QVERIFY2(square.size() == QSize(tab.height(), tab.height()),
                     qPrintable(qsl("the cross on tab %1 is %2x%3 rather than a square as tall as the %4px tab")
                                        .arg(QString::number(i), QString::number(square.width()), QString::number(square.height()), QString::number(tab.height()))));
            QVERIFY2(
                    square.top() == tab.top() && square.right() == tab.right(),
                    qPrintable(
                            qsl("the cross on tab %1 stands at %2 rather than at the trailing end of the tab at %3").arg(QString::number(i), TestPixels::describe(square), TestPixels::describe(tab))));
        }

        QVERIFY2(mpTabBar->drawBase(), "the strip draws no base, so there is no hairline for its tabs to stand on");
        QVERIFY2(!mpTabBar->expanding(), "the designed strip handed the sharing of its width to Qt's expanding, which cannot give each tab the width of its console in multi-view");
        QVERIFY2(mpTabBar->testAttribute(Qt::WA_Hover), "the bar asks for no hover events, so no word can ever light under the pointer");
    }

    void test_theWordStandsOnItsLineClearOfTheCross()
    {
        for (int i = 0; i < mpTabBar->count(); ++i) {
            const int lineCentre = lineOf(*mpTabBar, i).center().y();
            QAbstractButton* pCross = crossOf(i);
            QVERIFY(pCross);
            const QRect text = wordBoxOf(*mpTabBar, i);
            QVERIFY2(std::abs(text.center().y() - lineCentre) <= 1,
                     qPrintable(qsl("the word on tab %1 sits %2px off its line").arg(QString::number(i), QString::number(std::abs(text.center().y() - lineCentre)))));
            const int clear = pCross->geometry().left() - text.right() - 1;
            QVERIFY2(clear >= uiDesign::scmTabCloseGap,
                     qPrintable(qsl("the word on tab %1 stops %2px short of the cross's square rather than at least %3")
                                        .arg(QString::number(i), QString::number(clear), QString::number(uiDesign::scmTabCloseGap))));
        }
    }

    // At the width the tabs were measured at, where no tab is given a share of spare width
    void test_theTabIsTheRecipesSize()
    {
        const int wantedHeight = std::max(mpTabBar->fontMetrics().height(), uiDesign::scmTabCloseBoxSize) + uiDesign::scmTabPaddingTop + uiDesign::scmTabPaddingBottom;
        QCOMPARE(mpTabBar->tabSizeHint(0).height(), wantedHeight);
        // The cross is as tall as the tab, and a tab with none is as tall as one with
        ExposedTabBar crossless(nullptr);
        crossless.setTabData(crossless.addTab(qsl("Alpha")), qsl("Alpha"));
        QCOMPARE(crossless.tabSizeHint(0).height(), wantedHeight);

        mpTabBar->resize(mpTabBar->sizeHint().width(), mpTabBar->height());
        layOutAtItsOwnSize(mpTabBar);
        QCOMPARE(mpTabBar->tabRect(0).height(), wantedHeight);
        QCOMPARE(mpTabBar->tabRect(0).left(), 0);
        QVERIFY2(wordBoxOf(*mpTabBar, 0).left() == uiDesign::scmTabStripInset,
                 qPrintable(qsl("the first name starts at %1 rather than at the strip's inset, %2").arg(QString::number(wordBoxOf(*mpTabBar, 0).left()), QString::number(uiDesign::scmTabStripInset))));
        for (int i = 1; i < mpTabBar->count(); ++i) {
            QVERIFY2(mpTabBar->tabRect(i).left() == mpTabBar->tabRect(i - 1).right() + 1,
                     qPrintable(qsl("tab %1 starts at %2 rather than where the one before it ends, %3 - the gap between them is inside a tab's own rectangle")
                                        .arg(QString::number(i), QString::number(mpTabBar->tabRect(i).left()), QString::number(mpTabBar->tabRect(i - 1).right() + 1))));
            // The cross's square stands where the tab before would trail the rest of the gap
            const int gap = wordBoxOf(*mpTabBar, i).left() - (contentOf(i - 1).right() + 1);
            QVERIFY2(gap == uiDesign::scmTabStripInset,
                     qPrintable(qsl("tab %1's word starts %2px after the cross's square of the tab before it, rather than the strip's inset of %3")
                                        .arg(QString::number(i), QString::number(gap), QString::number(uiDesign::scmTabStripInset))));
        }

        // A tab is its inset, its word, the gap before the cross and the cross's square; the 14px box with the trailing
        // gap after it made it scmTabGap + scmTabCloseBoxSize + scmTabCloseGap past its word
        const int square = wantedHeight;
        const QRect word = wordBoxOf(*mpTabBar, 0);
        const int natural = mpTabBar->naturalTabSizeHint(0).width();
        QCOMPARE(natural, uiDesign::scmTabStripInset + word.width() + uiDesign::scmTabCloseGap + square);
        const int before = word.width() + uiDesign::scmTabGap + uiDesign::scmTabCloseBoxSize + uiDesign::scmTabCloseGap;
        const int glyphBefore = word.right() + 1 + uiDesign::scmTabCloseGap + (uiDesign::scmTabCloseBoxSize - uiDesign::scmTabCloseGlyphSize) / 2;
        QCOMPARE(crossOf(0)->geometry().left(), word.right() + 1 + uiDesign::scmTabCloseGap);
        // Read off the cross's own drawing: the glyph stands in the middle of the wash, which the line over the bar and
        // the hairline under it set half a pixel above the square's middle
        const QImage drawn = crossOf(0)->grab().toImage().convertToFormat(QImage::Format_ARGB32);
        const QColor behind = commonestColour(drawn);
        int inkedFrom = -1;
        for (int x = 0; x < drawn.width() && inkedFrom < 0; ++x) {
            for (int y = 0; y < drawn.height(); ++y) {
                if (TestPixels::distance(QColor(drawn.pixel(x, y)), behind) > 3 * scmInkTolerance) {
                    inkedFrom = x;
                    break;
                }
            }
        }
        QVERIFY2(inkedFrom >= 0, "the cross drew no glyph");
        const int glyphOffset = qRound(inkedFrom / drawn.devicePixelRatio());
        QVERIFY2(std::abs(glyphOffset - (square - uiDesign::scmTabCloseGlyphSize) / 2) <= 1,
                 qPrintable(qsl("the cross's glyph starts %1px into its %2px square, off its middle").arg(QString::number(glyphOffset), QString::number(square))));
        const int glyphAfter = crossOf(0)->geometry().left() + glyphOffset;
        qInfo().noquote() << qsl("  a %1px tall tab with a %2px word is %3px wide where it was %4px; its cross's %5px glyph starts at x %6 where it started at %7")
                                     .arg(QString::number(square),
                                          QString::number(word.width()),
                                          QString::number(natural),
                                          QString::number(before),
                                          QString::number(uiDesign::scmTabCloseGlyphSize),
                                          QString::number(glyphAfter),
                                          QString::number(glyphBefore));
    }

    void test_theChosenWordIsSemiboldAndTheStripDoesNotShiftForIt()
    {
        // The same word on both tabs, so only the choice can differ between the two readings
        ExposedTabBar bar(nullptr);
        bar.setTabData(bar.addTab(qsl("Same")), qsl("Same-A"));
        bar.setTabData(bar.addTab(qsl("Same")), qsl("Same-B"));
        bar.resize(scmBarWidth, bar.sizeHint().height());
        layOutAtItsOwnSize(&bar);
        bar.setCurrentIndex(0);
        QCoreApplication::processEvents();

        const QImage strip = bar.grab().toImage().convertToFormat(QImage::Format_ARGB32);
        const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();

        QFont semibold = bar.font();
        semibold.setWeight(uiDesign::scmTabChosenWeight);
        if (QFontInfo(semibold).weight() > QFontInfo(bar.font()).weight()) {
            // Each word's own ink, or the reading counts the whole box as word
            const int chosenInk = inkCoverage(strip, wordBoxOf(bar, 0), tokens.accentText);
            const int restingInk = inkCoverage(strip, wordBoxOf(bar, 1), tokens.mutedText);
            QVERIFY2(restingInk > 0, "the resting tab's word marks nothing at all, so there is no reading to compare the chosen one against");
            QVERIFY2(100 * chosenInk >= 105 * restingInk,
                     qPrintable(qsl("the word on the chosen tab marks %1 pixels of its box against the %2 the same word marks on the resting tab beside it, so it is not drawn any heavier")
                                        .arg(QString::number(chosenInk), QString::number(restingInk))));
        } else {
            qInfo("  this machine's font has no face heavier than its regular one at the chosen weight, so the weight is not read off the grab");
        }

        // A pixel of slack: Qt measures a tab's text with QFontMetrics::size(), this with horizontalAdvance()
        QFont bold = bar.font();
        bold.setBold(true);
        for (int i = 0; i < bar.count(); ++i) {
            const int boldAdvance = QFontMetrics(bold).horizontalAdvance(bar.tabText(i));
            QVERIFY2(boldAdvance > bar.fontMetrics().horizontalAdvance(bar.tabText(i)), "bold and regular measure this word the same here, so nothing below could be told apart");
            QVERIFY2(wordBoxOf(bar, i).width() + 1 >= boldAdvance,
                     qPrintable(qsl("tab %1 leaves its word %2px, less than the %3px that word takes in bold - so a tab marked with new output is measured narrower than it is drawn")
                                        .arg(QString::number(i), QString::number(wordBoxOf(bar, i).width()), QString::number(boldAdvance))));
        }

        QList<QRect> before;
        for (int i = 0; i < bar.count(); ++i) {
            before << bar.tabRect(i);
        }
        bar.setCurrentIndex(1);
        QCoreApplication::processEvents();
        for (int i = 0; i < bar.count(); ++i) {
            QVERIFY2(bar.tabRect(i) == before.at(i),
                     qPrintable(qsl("tab %1 stood at %2 and moved to %3 when the choice moved to the tab beside it, so the whole strip steps sideways on every switch")
                                        .arg(QString::number(i), TestPixels::describe(before.at(i)), TestPixels::describe(bar.tabRect(i)))));
        }
    }

    // tabText() is not always the profile's name: #2056 found a '&' accelerator in it on FreeBSD,
    // and applyPrefixToDisplayedText() prefixes it
    void test_anActivityMarkKeyedOnTheProfileNameReachesThePainting()
    {
        ExposedTabBar bar(nullptr);
        bar.setTabData(bar.addTab(qsl("Chosen")), qsl("Chosen"));
        // The same displayed word on both resting tabs, so only the mark can tell them apart; set
        // through QTabBar because TTabBar's own setters escape the '&' the platform would have added
        bar.setTabData(bar.QTabBar::addTab(qsl("&Gorbash")), qsl("Gorbash"));
        bar.setTabData(bar.QTabBar::addTab(qsl("&Gorbash")), qsl("Gorbash-Twin"));
        QCOMPARE(bar.tabText(1), qsl("&Gorbash"));
        bar.resize(scmBarWidth, bar.sizeHint().height());
        layOutAtItsOwnSize(&bar);
        bar.setCurrentIndex(0);

        bar.markActivity(qsl("Gorbash"), false);
        QCoreApplication::processEvents();

        const QImage strip = bar.grab().toImage().convertToFormat(QImage::Format_ARGB32);
        const QColor ink = uiDesign::themeTokens().mutedText;
        const int markedInk = inkCoverage(strip, wordBoxOf(bar, 1), ink);
        const int unmarkedInk = inkCoverage(strip, wordBoxOf(bar, 2), ink);
        QVERIFY2(unmarkedInk > 0, "the unmarked tab's word marks nothing at all, so there is no reading to compare the marked one against");
        QVERIFY2(100 * markedInk >= 115 * unmarkedInk,
                 qPrintable(qsl("the word on the tab with new output marks %1 pixels of its box against the %2 the same word marks on the tab beside it, so the mark never reached the "
                                "painting")
                                    .arg(QString::number(markedInk), QString::number(unmarkedInk))));
    }

    // QTabBar measures a tab once and keeps the answer, so a mark that only repainted would clip the
    // bold name. At the width the tabs were measured at, as a share of a wide bar leaves room whatever was measured.
    void test_aTabTurnedBoldByItsMarkIsNotClippedAndDoesNotMove()
    {
#ifndef INCLUDE_FONTS
        QSKIP("Built with WITH_FONTS=NO, so there is no font here that is known to be wider in bold");
#else
        // The machine's default font may be no wider in bold, which would leave nothing to see
        for (const QString& file : {qsl(":/fonts/ttf-bitstream-vera-1.10/Vera.ttf"), qsl(":/fonts/ttf-bitstream-vera-1.10/VeraBd.ttf")}) {
            QVERIFY2(QFontDatabase::addApplicationFont(file) != -1, qPrintable(qsl("Could not register the bundled font %1").arg(file)));
        }
        const QFont plain(qsl("Bitstream Vera Sans"), 10);
        QCOMPARE(QFontInfo(plain).family(), qsl("Bitstream Vera Sans"));

        const QString profileName = qsl("Zugg the Unyielding");
        ExposedTabBar bar(nullptr);
        bar.setFont(plain);
        bar.setExpanding(false);
        bar.setTabData(bar.addTab(qsl("Gorbash")), qsl("Gorbash"));
        const int index = bar.addTab(profileName);
        bar.setTabData(index, profileName);
        // The debug tag's prefix, so the mark has to reach the painting by the name in the tab's data
        bar.applyPrefixToDisplayedText(profileName, qsl("[1] "));
        bar.resize(bar.sizeHint().width(), bar.sizeHint().height());
        layOutAtItsOwnSize(&bar);
        bar.setCurrentIndex(0);
        QCoreApplication::processEvents();

        // Room for a glyph's bearings either side of the ink
        constexpr int bearingSlack = 3;
        QFont bold(plain);
        bold.setBold(true);
        const int plainAdvance = QFontMetrics(plain).horizontalAdvance(bar.tabText(index));
        const int boldAdvance = QFontMetrics(bold).horizontalAdvance(bar.tabText(index));
        QVERIFY2(boldAdvance - plainAdvance > 2 * bearingSlack, "the name is barely wider in bold, so a plain or clipped word could not be told from a bold one");

        const QRect before = bar.tabRect(index);
        bar.markActivity(profileName, false);
        QCoreApplication::processEvents();
        QVERIFY2(bar.tabRect(index) == before,
                 qPrintable(qsl("the tab stood at %1 and moved to %2 when its mark went on, so the strip steps sideways whenever output arrives")
                                    .arg(TestPixels::describe(before), TestPixels::describe(bar.tabRect(index)))));

        // The word's line, not the whole tab, whose bottom row is the hairline running under every tab
        const QImage strip = bar.grab().toImage().convertToFormat(QImage::Format_ARGB32);
        const int inked = inkedWidth(strip, lineOf(bar, index), uiDesign::themeTokens().mutedText);
        QVERIFY2(inked + bearingSlack >= boldAdvance,
                 qPrintable(qsl("the marked name inks %1px of the %2px it takes in bold (%3px in plain), so it is clipped or drawn without the mark")
                                    .arg(QString::number(inked), QString::number(boldAdvance), QString::number(plainAdvance))));
#endif
    }

    // The mark is what tells a player a profile behind another tab has text waiting, so it has to
    // stand out from a quiet tab, stay apart from the chosen one and go once the tab is chosen
    void test_newOutputMarksAnUnchosenTabInTheFullInk()
    {
        ExposedTabBar bar(nullptr);
        bar.setTabsClosable(true);
        bar.setTabData(bar.addTab(qsl("Gorbash")), qsl("Gorbash"));
        bar.setTabData(bar.addTab(qsl("Zugg")), qsl("Zugg"));
        bar.setTabData(bar.addTab(qsl("Kaldor")), qsl("Kaldor"));
        bar.resize(scmBarWidth, bar.sizeHint().height());
        layOutAtItsOwnSize(&bar);
        bar.setCurrentIndex(0);
        QCoreApplication::processEvents();
        const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();

        const QImage quiet = bar.grab().toImage().convertToFormat(QImage::Format_ARGB32);
        const QRect zuggBefore = bar.tabRect(1);
        bar.markActivity(qsl("Zugg"), false);
        bar.markActivity(qsl("Kaldor"), true);
        QCoreApplication::processEvents();
        QVERIFY(bar.tabBold(qsl("Zugg")) && bar.tabItalic(qsl("Kaldor")));
        QVERIFY2(bar.tabRect(1) == zuggBefore, qPrintable(qsl("the marked tab stood at %1 and moved to %2").arg(TestPixels::describe(zuggBefore), TestPixels::describe(bar.tabRect(1)))));
        const QImage marked = bar.grab().toImage().convertToFormat(QImage::Format_ARGB32);

        const QRect zuggWord = wordBoxOf(bar, 1);
        const QRect scanned = scannedIn(marked, zuggWord);
        int differing = 0;
        for (int y = scanned.top(); y <= scanned.bottom(); ++y) {
            for (int x = scanned.left(); x <= scanned.right(); ++x) {
                differing += quiet.pixel(x, y) != marked.pixel(x, y) ? 1 : 0;
            }
        }
        qInfo().noquote() << qsl("  %1 of the marked word's pixels changed with the mark").arg(QString::number(differing));
        QVERIFY2(differing > 0, "the tab marked with new output is drawn exactly as it was before the mark");

        for (const int index : {1, 2}) {
            const QColor ink = strongestInk(marked, wordBoxOf(bar, index));
            QVERIFY2(TestPixels::distance(ink, tokens.text) < TestPixels::distance(ink, tokens.mutedText),
                     qPrintable(qsl("the marked word on tab %1 is written in %2, nearer the quiet chrome tone %3 than the full text ink %4, so the mark barely shows")
                                        .arg(QString::number(index), saidAs(ink), saidAs(tokens.mutedText), saidAs(tokens.text))));
        }
        const QColor quietInk = strongestInk(quiet, zuggWord);
        QVERIFY2(TestPixels::distance(quietInk, tokens.mutedText) < TestPixels::distance(quietInk, tokens.text),
                 qPrintable(qsl("a quiet tab is already written in %1, nearer the text ink %2 than the chrome tone %3, so the mark adds nothing")
                                    .arg(saidAs(quietInk), saidAs(tokens.text), saidAs(tokens.mutedText))));

        QString why;
        QVERIFY2(standsOnTheUnderline(marked, bar, 0, tokens, &why), qPrintable(qsl("the tab on show lost its underline when another was marked: %1").arg(why)));
        for (const int index : {1, 2}) {
            QVERIFY2(carriesNoAccent(marked, bar, index, tokens, &why), qPrintable(qsl("a marked tab reads as chosen: %1").arg(why)));
        }

        QFont bold = bar.font();
        bold.setBold(true);
        const int boldAdvance = QFontMetrics(bold).horizontalAdvance(bar.tabText(1));
        const int inked = inkedWidth(marked, zuggWord, tokens.text);
        QVERIFY2(inked + 3 >= boldAdvance, qPrintable(qsl("the marked name inks %1px of the %2px it takes in bold, so it is clipped").arg(QString::number(inked), QString::number(boldAdvance))));

        // As mudlet's tab switch does: choose, then clear
        bar.setCurrentIndex(1);
        bar.clearActivity(1);
        QCoreApplication::processEvents();
        QVERIFY2(!bar.tabBold(qsl("Zugg")), "the tab the player chose still carries the mark for text they have now seen");
        QVERIFY2(bar.tabItalic(qsl("Kaldor")), "choosing one tab took the mark off another");
        const QImage chosen = bar.grab().toImage().convertToFormat(QImage::Format_ARGB32);
        QVERIFY2(standsOnTheUnderline(chosen, bar, 1, tokens, &why), qPrintable(qsl("the newly chosen tab stands on no underline: %1").arg(why)));
        const QColor chosenInk = strongestInk(chosen, wordBoxOf(bar, 1));
        const QColor accentInk = uiDesign::readableOn(tokens.page, tokens.accentText, tokens.text, uiDesign::scmTextMinimumRatio);
        QVERIFY2(TestPixels::distance(chosenInk, accentInk) < TestPixels::distance(chosenInk, tokens.text),
                 qPrintable(qsl("the chosen tab's word is written in %1, nearer the mark's text ink %2 than the accent's %3").arg(saidAs(chosenInk), saidAs(tokens.text), saidAs(accentInk))));
    }

    // The italic of a local change and the underline mark change the word's shape, not only its ink, so the grab is
    // read for the shape: the italic against the word drawn both ways, the underline against an unmarked twin tab
    void test_theItalicAndUnderlineMarksArePainted()
    {
        ExposedTabBar bar(nullptr);
        bar.setTabData(bar.addTab(qsl("Chosen")), qsl("Chosen"));
        // No descenders, so nothing of the word stands where the underline is drawn
        bar.setTabData(bar.addTab(qsl("Gorbash")), qsl("Gorbash"));
        bar.setTabData(bar.addTab(qsl("Gorbash")), qsl("Gorbash-Twin"));
        bar.resize(scmBarWidth, bar.sizeHint().height());
        layOutAtItsOwnSize(&bar);
        bar.setCurrentIndex(0);
        bar.markActivity(qsl("Gorbash"), true);
        QCoreApplication::processEvents();
        QVERIFY2(bar.tabItalic(1) && !bar.tabItalic(2), "SETUP: the local change did not mark the one tab it was for");

        QImage strip = bar.grab().toImage().convertToFormat(QImage::Format_ARGB32);
        const qreal ratio = strip.devicePixelRatio();
        const QRect marked = scannedIn(strip, wordBoxOf(bar, 1));
        const QRect twin = scannedIn(strip, wordBoxOf(bar, 2));
        const QColor behind = commonestColour(strip.copy(twin));
        const QColor markedInk = strongestInk(strip, wordBoxOf(bar, 1));
        const QColor twinInk = strongestInk(strip, wordBoxOf(bar, 2));

        QFont italic = bar.font();
        italic.setItalic(true);
        // Held against both drawings, since a bold or underlined word differs from the upright one as much as an italic does
        const QSet<QPoint> markedWord = inkShape(strip, marked, behind, markedInk);
        const qsizetype offItalic = offTheDrawing(markedWord, italic, bar.tabText(1), markedInk, behind, ratio);
        const qsizetype offUpright = offTheDrawing(markedWord, bar.font(), bar.tabText(1), markedInk, behind, ratio);
        qInfo().noquote() << qsl("  the marked word is %1 pixels off the word drawn in italic and %2 off it drawn upright").arg(QString::number(offItalic), QString::number(offUpright));
        QVERIFY2(offItalic != offUpright, "SETUP: this machine's font draws the word in italic exactly as it draws it upright, so the italic mark cannot be read off the grab");
        QVERIFY2(2 * offItalic < offUpright,
                 qPrintable(qsl("the tab marked for a local change is %1 pixels off the word drawn in italic and %2 off it drawn upright, so it was not painted in italic")
                                    .arg(QString::number(offItalic), QString::number(offUpright))));
        const QSet<QPoint> twinWord = inkShape(strip, twin, behind, twinInk);
        const qsizetype twinOffItalic = offTheDrawing(twinWord, italic, bar.tabText(2), twinInk, behind, ratio);
        const qsizetype twinOffUpright = offTheDrawing(twinWord, bar.font(), bar.tabText(2), twinInk, behind, ratio);
        QVERIFY2(twinOffUpright < twinOffItalic,
                 qPrintable(qsl("the unmarked twin is %1 pixels off the word drawn upright and %2 off it drawn in italic, so the italic reached a tab with no local change")
                                    .arg(QString::number(twinOffUpright), QString::number(twinOffItalic))));

        bar.clearActivity(1);
        bar.setTabUnderline(1, true);
        QCoreApplication::processEvents();
        strip = bar.grab().toImage().convertToFormat(QImage::Format_ARGB32);

        // The word's box and the air under it, clear of the hairline; measured again, as the tab is no longer sized
        // for the italic
        const auto underTheWord = [&bar, &strip](const int index) {
            const QRect box = wordBoxOf(bar, index);
            return scannedIn(strip, QRect(box.left(), box.top(), box.width(), bar.tabRect(index).bottom() - uiDesign::scmTabUnderlineWidth - box.top() + 1));
        };
        const QRect underlined = underTheWord(1);
        const QRect twinBox = underTheWord(2);
        const int markedReach = TestPixels::distance(behind, strongestInk(strip, wordBoxOf(bar, 1)));
        const int twinReach = TestPixels::distance(behind, twinInk);
        int twinLeft = -1;
        int twinRight = -1;
        for (int x = twinBox.left(); x <= twinBox.right(); ++x) {
            for (int y = twinBox.top(); y <= twinBox.bottom(); ++y) {
                if (2 * TestPixels::distance(QColor(strip.pixel(x, y)), behind) >= twinReach) {
                    twinLeft = twinLeft < 0 ? x - twinBox.left() : twinLeft;
                    twinRight = x - twinBox.left();
                    break;
                }
            }
        }
        QVERIFY2(twinLeft >= 0, "SETUP: the twin's word marks nothing, so there is no width to read the underline against");

        // Each pixel as its share of the way from the surface to its own word's ink, so the marked word's full ink and
        // its twin's quiet one compare: the letters cancel, and what is left is what the mark adds. A line that falls
        // between two rows of pixels is split across them, so two rows are read together
        const auto share = [&strip, &behind](const QRect& box, const int column, const int row, const int reach) {
            return std::min(1.0, static_cast<double>(TestPixels::distance(QColor(strip.pixel(box.left() + column, box.top() + row)), behind)) / reach);
        };
        const int span = twinRight - twinLeft + 1;
        double addedAbove = 0.0;
        double mostAdded = 0.0;
        int mostAddedRow = -1;
        for (int row = 0; row < std::min(underlined.height(), twinBox.height()); ++row) {
            double added = 0.0;
            for (int column = twinLeft; column <= twinRight; ++column) {
                added += std::max(0.0, share(underlined, column, row, markedReach) - share(twinBox, column, row, twinReach));
            }
            if (added + addedAbove > mostAdded) {
                mostAdded = added + addedAbove;
                mostAddedRow = row;
            }
            addedAbove = added;
        }
        qInfo().noquote() << qsl("  the underlined word adds %1 pixels' worth of ink to its twin's across its %2 device pixel width, on rows %3 and %4 of its box")
                                     .arg(QString::number(mostAdded, 'f', 1), QString::number(span), QString::number(mostAddedRow - 1), QString::number(mostAddedRow));
        // A font's underline can be thinner than a pixel, so half a pixel's worth per column is what is asked of it
        QVERIFY2(2 * mostAdded >= span,
                 qPrintable(qsl("no two rows of the underlined tab's word carry more ink than its twin's across its width (at best %1 of %2 device pixels' worth), so the underline never reached the "
                                "painting")
                                    .arg(QString::number(mostAdded, 'f', 1), QString::number(span))));
    }

    // From the keyboard the chosen underline thickens up into the air under the word
    void test_theKeyboardThickensTheChosenUnderline()
    {
        QVERIFY2(mpTabBar->focusPolicy() & Qt::TabFocus, "SETUP: this bar takes no keyboard focus, so there is no focused strip to read");
        mpTabBar->setCurrentIndex(0);
        mpTabBar->show();
        mpTabBar->activateWindow();
        if (!QTest::qWaitForWindowActive(mpTabBar)) {
            QSKIP("the bar cannot be made the active window here, so it cannot hold the focus");
        }
        mpTabBar->setFocus(Qt::TabFocusReason);
        QCoreApplication::processEvents();
        QVERIFY2(mpTabBar->hasFocus(), "SETUP: the bar did not take the focus it was given");

        const QImage strip = TestPixels::shot(mpTabBar);
        const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
        const int bottom = mpTabBar->tabRect(0).bottom();
        const int x = contentOf(0).center().x();
        for (int row = bottom - uiDesign::scmTabFocusUnderlineWidth + 1; row <= bottom; ++row) {
            const QColor read = TestPixels::sampled(strip, QPoint(x, row));
            QVERIFY2(TestPixels::readsAs(read, tokens.focus, scmInkTolerance),
                     qPrintable(qsl("from the keyboard the chosen underline is not %1px deep: row %2 reads %3 rather than the focus colour %4")
                                        .arg(QString::number(uiDesign::scmTabFocusUnderlineWidth), QString::number(row), saidAs(read), saidAs(tokens.focus))));
        }
        const QColor overIt = TestPixels::sampled(strip, QPoint(x, bottom - uiDesign::scmTabFocusUnderlineWidth));
        QVERIFY2(!TestPixels::readsAs(overIt, tokens.focus, scmInkTolerance), "from the keyboard the underline grows deeper than the design's four pixels");
        QString why;
        QVERIFY2(carriesNoAccent(strip, *mpTabBar, 1, tokens, &why), qPrintable(qsl("with the focus on the bar a tab that is not chosen reads as chosen: %1").arg(why)));

        // The chosen tab's cross under the pointer keeps its wash where it always is: the thickened underline grows up to
        // its last row, H - 5, and does not reach over it
        QAbstractButton* pCross = crossOf(0);
        QVERIFY(pCross);
        const int crossX = pCross->geometry().center().x();
        const int lastWashRow = bottom - uiDesign::scmTabFocusUnderlineWidth;
        const QColor behindTheLastRow = TestPixels::sampled(strip, QPoint(crossX, lastWashRow));
        pCross->setAttribute(Qt::WA_UnderMouse, true);
        const QImage hovered = TestPixels::shot(mpTabBar);
        pCross->setAttribute(Qt::WA_UnderMouse, false);
        for (int row = bottom - uiDesign::scmTabFocusUnderlineWidth + 1; row <= bottom; ++row) {
            const QColor read = TestPixels::sampled(hovered, QPoint(crossX, row));
            QVERIFY2(TestPixels::readsAs(read, tokens.focus, scmInkTolerance),
                     qPrintable(
                             qsl("under the hovered cross row %1 of the thickened underline reads %2 rather than the focus colour %3").arg(QString::number(row), saidAs(read), saidAs(tokens.focus))));
        }
        const QColor lastRow = TestPixels::sampled(hovered, QPoint(crossX, lastWashRow));
        const QColor wantedLastRow = TestPixels::composited(tokens.hoverWash, behindTheLastRow);
        QVERIFY2(TestPixels::readsAs(lastRow, wantedLastRow, scmInkTolerance),
                 qPrintable(qsl("the hovered cross's wash does not end on row %1, just above the thickened underline: it reads %2 rather than %3")
                                    .arg(QString::number(lastWashRow - mpTabBar->tabRect(0).top()), saidAs(lastRow), saidAs(wantedLastRow))));
        mpTabBar->clearFocus();
        mpTabBar->hide();
    }

    // The marks are kept by the profile's name, so a tab dragged to another place keeps its own
    void test_aMarkStaysWithItsTabWhenTheTabIsMoved()
    {
        mpTabBar->setCurrentIndex(0);
        mpTabBar->markActivity(qsl("Delta"), false);
        QCoreApplication::processEvents();
        mpTabBar->moveTab(2, 1);
        QCoreApplication::processEvents();
        QCOMPARE(mpTabBar->tabIndex(qsl("Delta")), 1);
        QVERIFY2(mpTabBar->tabBold(1), "the moved tab left its mark behind at its old place");
        QVERIFY2(!mpTabBar->tabBold(2), "the tab now at the marked tab's old place took its mark");

        const QImage strip = TestPixels::shot(mpTabBar);
        const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
        const QColor ink = strongestInk(strip, wordBoxOf(*mpTabBar, 1));
        QVERIFY2(TestPixels::distance(ink, tokens.text) < TestPixels::distance(ink, tokens.mutedText),
                 qPrintable(qsl("the moved tab's word is written in %1 rather than the mark's text ink %2").arg(saidAs(ink), saidAs(tokens.text))));
    }

    // The strip paints the page behind itself, under its tabs and wherever none stands, and keeps doing so as the
    // appearance changes
    void test_theStripStandsOnThePage()
    {
        // theme-fixed: a window colour no appearance has, so only the strip's own paint can make the page
        QPalette unlike = mpTabBar->palette();
        unlike.setColor(QPalette::Window, Qt::magenta);
        mpTabBar->setPalette(unlike);
        for (const bool dark : {false, true}) {
            if (dark) {
                DarkTheme theme;
                QPalette darkPalette = QApplication::palette();
                theme.polish(darkPalette);
                QApplication::setPalette(darkPalette);
                QCoreApplication::processEvents();
            }
            const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
            const QImage strip = TestPixels::shot(mpTabBar);
            for (const QPoint& at : {QPoint(0, 0), gapSpot(1), QPoint(mpTabBar->width() - 1, 0)}) {
                const QColor read = TestPixels::sampled(strip, at);
                QVERIFY2(TestPixels::readsAs(read, tokens.page, 0) && read.alpha() == 255,
                         qPrintable(qsl("%1: at %2,%3 the strip stands on %4 rather than the page %5")
                                            .arg(dark ? qsl("dark") : qsl("light"), QString::number(at.x()), QString::number(at.y()), saidAs(read), saidAs(tokens.page))));
            }
        }
    }

    // Qt draws a dragged tab as a see-through pixmap on a widget of its own, over the strip, and leaves its place empty
    void test_aDraggedTabAndThePlaceItLeftStandOnThePage()
    {
        const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
        // theme-fixed: a window colour no appearance has, so only the strip's own paint can make the page
        QPalette unlike = mpTabBar->palette();
        unlike.setColor(QPalette::Window, Qt::magenta);
        mpTabBar->setPalette(unlike);
        mpTabBar->setCurrentIndex(0);
        const QRect before = mpTabBar->tabRect(0);
        const QPoint press(before.left() + before.width() / 4, before.center().y());
        const auto send = [this](const QEvent::Type type, const Qt::MouseButton button, const Qt::MouseButtons buttons, const QPoint& at) {
            QMouseEvent event(type, QPointF(at), QPointF(mpTabBar->mapToGlobal(at)), button, buttons, Qt::NoModifier);
            QApplication::sendEvent(mpTabBar, &event);
        };
        const int along = 2 * QApplication::startDragDistance() + 20;
        send(QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton, press);
        send(QEvent::MouseMove, Qt::NoButton, Qt::LeftButton, press + QPoint(along / 2, 0));
        send(QEvent::MouseMove, Qt::NoButton, Qt::LeftButton, press + QPoint(along, 0));
        const auto release = qScopeGuard([&send, &press, along]() {
            send(QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton, press + QPoint(along, 0));
            QCoreApplication::processEvents();
        });

        // The widget Qt draws the dragged tab on is the bar's one child that is neither a cross nor a scroll button
        QWidget* pMoving = nullptr;
        for (QWidget* pChild : mpTabBar->findChildren<QWidget*>(Qt::FindDirectChildrenOnly)) {
            if (!qobject_cast<QAbstractButton*>(pChild) && !pChild->isHidden()) {
                pMoving = pChild;
            }
        }
        if (!pMoving) {
            QSKIP("Qt started no drag of the tab here, so there is no dragged tab to read");
        }
        // Qt places the dragged tab's widget while it paints the bar, so the first grab moves it and the second reads it
        TestPixels::shot(mpTabBar);
        const QRect moving = pMoving->geometry();
        const QImage strip = TestPixels::shot(mpTabBar);
        // In the dragged tab's own leading inset, clear of its word, and in the stretch of its old place it has left
        const QPoint onTheDraggedTab(moving.left() + 1, lineOf(*mpTabBar, 0).center().y());
        const QPoint inThePlaceLeft(before.left() + 1, lineOf(*mpTabBar, 0).center().y());
        qInfo().noquote() << qsl("  the tab dragged from %1 is drawn at %2; it reads %3 and the place it left %4 on the page %5")
                                     .arg(TestPixels::describe(before),
                                          TestPixels::describe(moving),
                                          saidAs(TestPixels::sampled(strip, onTheDraggedTab)),
                                          saidAs(TestPixels::sampled(strip, inThePlaceLeft)),
                                          saidAs(tokens.page));
        QVERIFY2(moving.left() > before.left(), "SETUP: the dragged tab did not move off its place");
        for (const QPoint& at : {onTheDraggedTab, inThePlaceLeft}) {
            const QColor read = TestPixels::sampled(strip, at);
            QVERIFY2(TestPixels::readsAs(read, tokens.page, 0) && read.alpha() == 255,
                     qPrintable(qsl("during the drag the strip reads %1 at %2,%3 rather than the page %4").arg(saidAs(read), QString::number(at.x()), QString::number(at.y()), saidAs(tokens.page))));
        }
    }

    // Scripts set their sheet after the tabs exist; a cross the design made then has the 14px box it had before the
    // cross became a square as tall as the tab, which under a sheet would make the sheet's tabs taller
    void test_aCrossMadeBeforeAScriptSheetGoesBackToItsBox()
    {
        const int square = mpTabBar->tabRect(0).height();
        for (int i = 0; i < mpTabBar->count(); ++i) {
            QCOMPARE(crossOf(i)->size(), QSize(square, square));
        }
        const auto restoreSheet = qScopeGuard([this]() {
            mpTabBar->setStyleSheet(QString());
        });
        mpTabBar->setStyleSheet(qsl("QTabBar::tab { padding: 2px; }"));
        QTRY_VERIFY(mpTabBar->expanding());
        for (int i = 0; i < mpTabBar->count(); ++i) {
            QVERIFY2(crossOf(i)->size() == QSize(uiDesign::scmTabCloseBoxSize, uiDesign::scmTabCloseBoxSize),
                     qPrintable(qsl("under a script's sheet the cross on tab %1 is %2 rather than the %3px box it had before the design's square")
                                        .arg(QString::number(i), TestPixels::describe(crossOf(i)->size()), QString::number(uiDesign::scmTabCloseBoxSize))));
        }

        mpTabBar->setStyleSheet(QString());
        QTRY_VERIFY(!mpTabBar->expanding());
        const int squareAgain = mpTabBar->tabRect(0).height();
        for (int i = 0; i < mpTabBar->count(); ++i) {
            QVERIFY2(crossOf(i)->size() == QSize(squareAgain, squareAgain),
                     qPrintable(qsl("with the sheet gone the cross on tab %1 is %2, not a square as tall as the %3px tab")
                                        .arg(QString::number(i), TestPixels::describe(crossOf(i)->size()), QString::number(squareAgain))));
        }
    }

    // A tab bar whose script sheet draws the tabs still shows which profile has text waiting
    void test_aScriptSheetStillCarriesTheMarks()
    {
        const auto restoreSheet = qScopeGuard([this]() {
            mpTabBar->setStyleSheet(QString());
        });
        mpTabBar->setStyleSheet(qsl("QTabBar::tab { background: rgb(250, 250, 250); color: black; }"));
        QTRY_VERIFY2(mpTabBar->expanding(), "a script's sheet took the tabs, yet they no longer share the bar's width as they did before the design");
        mpTabBar->setTabData(mpTabBar->addTab(qsl("Bravo")), qsl("Bravo-Twin"));
        mpTabBar->setCurrentIndex(0);
        mpTabBar->markActivity(qsl("Bravo"), false);
        QCoreApplication::processEvents();

        const QImage strip = TestPixels::shot(mpTabBar);
        // theme-fixed: the sheet above writes black, so black is what the words are read against
        const QColor sheetInk(Qt::black);
        const int markedInk = inkCoverage(strip, wordBoxOf(*mpTabBar, 1), sheetInk);
        const int unmarkedInk = inkCoverage(strip, wordBoxOf(*mpTabBar, 3), sheetInk);
        QVERIFY2(unmarkedInk > 0, "the unmarked tab's word marks nothing under the script's sheet");
        QVERIFY2(100 * markedInk >= 115 * unmarkedInk,
                 qPrintable(qsl("under a script's sheet the marked word marks %1 pixels against the %2 of the same word unmarked, so the mark is lost")
                                    .arg(QString::number(markedInk), QString::number(unmarkedInk))));

        mpTabBar->setStyleSheet(QString());
        QTRY_VERIFY2(!mpTabBar->expanding(), "the tabs still share the bar's width after the script's sheet went");
    }

    void test_anApplicationSheetNamingTheTabBarTakesTheTabs()
    {
        const auto restoreSheet = qScopeGuard([this]() {
            qApp->setStyleSheet(QString());
            mpTabBar->refreshAfterApplicationStyleChange();
        });
        mpTabBar->setCurrentIndex(0);
        const int tabWidth = mpTabBar->tabSizeHint(0).width();
        constexpr int sheetWidth = 500;
        QVERIFY2(tabWidth < sheetWidth, "the tab is already as wide as the sheet below asks for, so nothing could be told from its width");

        qApp->setStyleSheet(qsl("QPushButton { min-width: %1px; }").arg(QString::number(sheetWidth)));
        mpTabBar->refreshAfterApplicationStyleChange();
        QVERIFY2(mpTabBar->tabSizeHint(0).width() == tabWidth,
                 qPrintable(qsl("a sheet about push buttons changed the tab's width from %1 to %2px").arg(QString::number(tabWidth), QString::number(mpTabBar->tabSizeHint(0).width()))));
        theChosenTabStandsOnTheUnderline();
        if (QTest::currentTestFailed()) {
            return;
        }

        qApp->setStyleSheet(qsl("QTabBar::tab { min-width: %1px; }").arg(QString::number(sheetWidth)));
        mpTabBar->refreshAfterApplicationStyleChange();
        QVERIFY2(mpTabBar->tabSizeHint(0).width() >= sheetWidth,
                 qPrintable(qsl("the tab is %1px wide under a sheet asking for at least %2px, so the design kept the tabs from it")
                                    .arg(QString::number(mpTabBar->tabSizeHint(0).width()), QString::number(sheetWidth))));
        QVERIFY2(mpTabBar->expanding(), "under a script's sheet the tabs no longer share the bar's width as they did before the design");
    }

    // setProfileStyleSheet() puts the profile's sheet on the bar itself
    void test_aProfileSheetNamingTheTabBarTakesTheTabs()
    {
        const auto restoreSheet = qScopeGuard([this]() {
            mpTabBar->setStyleSheet(QString());
        });
        mpTabBar->setCurrentIndex(0);
        constexpr int sheetTypePixels = 30;
        mpTabBar->setStyleSheet(qsl("QTabBar::tab { background: rgb(250, 250, 250); color: black; font-size: %1px; }").arg(QString::number(sheetTypePixels)));
        QTRY_VERIFY2(mpTabBar->tabSizeHint(0).height() > sheetTypePixels,
                     qPrintable(qsl("the tab is %1px tall under a sheet setting its name in %2px type").arg(QString::number(mpTabBar->tabSizeHint(0).height()), QString::number(sheetTypePixels))));

        const QImage picture = mpTabBar->grab().toImage().convertToFormat(QImage::Format_ARGB32);
        const QRect tab = mpTabBar->tabRect(0).intersected(picture.rect());
        int dark = 0;
        int inkTop = tab.bottom();
        int inkBottom = tab.top();
        for (int y = tab.top(); y <= tab.bottom(); ++y) {
            for (int x = tab.left(); x <= tab.right(); ++x) {
                if (qGray(picture.pixel(x, y)) < 64) {
                    ++dark;
                    inkTop = std::min(inkTop, y);
                    inkBottom = std::max(inkBottom, y);
                }
            }
        }
        QVERIFY2(dark > 20, qPrintable(qsl("the chosen tab holds %1 dark pixels, so its name is not in the sheet's black").arg(QString::number(dark))));
        // A capital in 30px type stands about 21px tall; in the bar's own font about half that
        QVERIFY2(inkBottom - inkTop + 1 > sheetTypePixels / 2,
                 qPrintable(qsl("the name is drawn %1px tall, so not in the sheet's %2px type").arg(QString::number(inkBottom - inkTop + 1), QString::number(sheetTypePixels))));
    }

    // TStyle's proxy base is never given a style, and a QProxyStyle without one builds a fresh
    // native style rather than falling back on the application's
    void test_nothingIsPaintedByABareNativeStyle()
    {
        auto* pTabStyle = qobject_cast<QProxyStyle*>(mpTabBar->style());
        QVERIFY2(pTabStyle && pTabStyle != qApp->style(), "the tab bar wears no proxy style of its own, so there is no base for anything to reach");
        auto* pTrap = new NativeBaseTrap;
        // Owned by the tab bar's style from here, and deleted with it
        pTabStyle->setBaseStyle(pTrap);

        mpTabBar->setCurrentIndex(0);
        mpTabBar->setTabConnectionIndicator(1, TabConnectionIndicator::Connected);
        hoverOver(2);
        TestPixels::shot(mpTabBar);
        mpTabBar->setTabConnectionIndicator(1, TabConnectionIndicator::None);
        QVERIFY2(pTrap->mPainted.isEmpty(), qPrintable(qsl("drawing the strip painted through the bare native style: %1").arg(pTrap->mPainted.join(qsl(", ")))));

        QImage canvas(QSize(40, 20), QImage::Format_ARGB32);
        canvas.fill(Qt::transparent);
        QPainter painter(&canvas);
        QStyleOption option;
        option.initFrom(mpTabBar);
        option.rect = canvas.rect();
        pTabStyle->drawControl(QStyle::CE_FocusFrame, &option, &painter, mpTabBar);
        painter.end();
        QVERIFY2(pTrap->mPainted.isEmpty(), qPrintable(qsl("a control the tab style does not draw itself went to the bare native style: %1").arg(pTrap->mPainted.join(qsl(", ")))));
    }

    void test_theChosenTabStandsOnTheUnderline() { theChosenTabStandsOnTheUnderline(); }

    void test_theChosenWordIsTheAccentInk() { theChosenWordIsTheAccentInk(); }

    void test_theIndicatorIsAStateColour() { theIndicatorIsAStateColour(); }

    // Read as distance from the surface, not a colour match: a 1.5px stroke at 8px leaves no pixel
    // at full coverage, and a cross in the palette's text colour overshoots the chrome tone
    void test_theCrossIsDrawnInChromeInk()
    {
        const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
        QAbstractButton* pCross = crossOf(2);
        QVERIFY(pCross);
        const QImage drawn = pCross->grab().toImage().convertToFormat(QImage::Format_ARGB32);
        const QColor surface = commonestColour(drawn);

        const int chromeReach = TestPixels::distance(surface, tokens.mutedText);
        QVERIFY2(chromeReach > 0, "the chrome tone is the surface itself here, so nothing could be told from a drawn mark");

        int furthest = 0;
        QColor furthestInk;
        QRect markedBox;
        const qreal ratio = drawn.devicePixelRatio();
        for (int y = 0; y < drawn.height(); ++y) {
            for (int x = 0; x < drawn.width(); ++x) {
                const QColor pixel(drawn.pixel(x, y));
                if (TestPixels::distance(surface, pixel) > furthest) {
                    furthest = TestPixels::distance(surface, pixel);
                    furthestInk = pixel;
                }
                if (TestPixels::distance(surface, pixel) > 3 * scmInkTolerance) {
                    markedBox |= QRect(x, y, 1, 1);
                }
            }
        }

        // A platform's own x fills nearly all of the box; the recipe's is scmTabCloseGlyphSize across
        const QSize markSize(qRound(markedBox.width() / ratio), qRound(markedBox.height() / ratio));
        QVERIFY2(std::abs(markSize.width() - uiDesign::scmTabCloseGlyphSize) <= 2 && std::abs(markSize.height() - uiDesign::scmTabCloseGlyphSize) <= 2,
                 qPrintable(qsl("the mark inside the cross's box measures %1x%2 rather than the %3x%3 the recipe draws it at, so it is not this design's x")
                                    .arg(QString::number(markSize.width()), QString::number(markSize.height()), QString::number(uiDesign::scmTabCloseGlyphSize))));

        QVERIFY2(furthest * 2 >= chromeReach,
                 qPrintable(qsl("the cross barely marks its box: the furthest pixel from the surface %1 is %2, only %3 of the %4 the chrome tone %5 would reach")
                                    .arg(saidAs(surface), saidAs(furthestInk), QString::number(furthest), QString::number(chromeReach), saidAs(tokens.mutedText))));
        QVERIFY2(furthest <= chromeReach + 3 * scmInkTolerance,
                 qPrintable(qsl("the cross is inked past the chrome tone %1 - its furthest pixel %2 is %3 from the surface %4, where the chrome tone is %5, so it is drawn in "
                                "something stronger such as the palette's own %6")
                                    .arg(saidAs(tokens.mutedText),
                                         saidAs(furthestInk),
                                         QString::number(furthest),
                                         saidAs(surface),
                                         QString::number(chromeReach),
                                         saidAs(QApplication::palette().color(QPalette::WindowText)))));
    }

    // Washed as a flat toolbar button is under the pointer, in a square centred in the surface between the line over the
    // bar and the hairline, rows scmTabCloseWashInset to H - 5; what can be pressed is the whole square as tall as the tab
    void test_aHoveredCrossStandsOnTheToolbarsWash()
    {
        const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
        const int inset = uiDesign::scmTabCloseWashInset;
        mpTabBar->setCurrentIndex(0);
        for (const int index : {2, 0}) {
            QAbstractButton* pCross = crossOf(index);
            QVERIFY(pCross);
            const QRect square = pCross->geometry();
            const int side = square.height();
            QVERIFY2(side == mpTabBar->tabRect(index).height() && square.width() == side,
                     qPrintable(qsl("SETUP: the cross on tab %1 is %2, not a square as tall as its tab").arg(QString::number(index), TestPixels::describe(square))));
            const int left = square.left();
            const int top = square.top();
            const int x = square.center().x();
            const int firstRow = top + inset;
            const int lastRow = top + side - 2 - inset;
            // Inside the wash's rounded corners, on its first and last rows and its first and last whole columns
            const QList<QPoint> washed{QPoint(left + inset + 3, firstRow + 3),
                                       QPoint(left + side - inset - 5, firstRow + 3),
                                       QPoint(left + inset + 3, lastRow - 3),
                                       QPoint(left + side - inset - 5, lastRow - 3),
                                       QPoint(x, firstRow),
                                       QPoint(x, lastRow),
                                       QPoint(left + inset + 1, square.center().y()),
                                       QPoint(left + side - inset - 2, square.center().y())};
            // Just outside the wash, inside the square, and outside the square
            const QList<QPoint> unwashed{QPoint(x, firstRow - 1),
                                         QPoint(x, lastRow + 1),
                                         QPoint(left + inset - 1, square.center().y()),
                                         QPoint(left + side - inset, square.center().y()),
                                         QPoint(left - 1, square.center().y()),
                                         QPoint(left + side, square.center().y())};

            // The hit area is the whole square
            for (const QPoint& point : {square.topLeft(), square.topRight(), square.bottomLeft(), square.bottomRight(), square.center()}) {
                QVERIFY2(mpTabBar->childAt(point) == pCross,
                         qPrintable(qsl("a press at %1,%2 inside the cross's square on tab %3 misses the cross").arg(QString::number(point.x()), QString::number(point.y()), QString::number(index))));
            }
            for (const QPoint& point : {QPoint(left - 1, square.center().y()), QPoint(left + side, square.center().y())}) {
                QVERIFY2(mpTabBar->childAt(point) != pCross,
                         qPrintable(
                                 qsl("a press at %1,%2 outside the cross's square on tab %3 lands on the cross").arg(QString::number(point.x()), QString::number(point.y()), QString::number(index))));
            }

            const QImage resting = TestPixels::shot(mpTabBar);
            const QColor surface = commonestColour(resting);
            // As QApplication marks the widget the pointer enters; a synthetic move does not reach a window nothing composites
            pCross->setAttribute(Qt::WA_UnderMouse, true);
            const QImage hovered = TestPixels::shot(mpTabBar);
            pCross->setDown(true);
            const QImage pressed = TestPixels::shot(mpTabBar);
            pCross->setDown(false);
            pCross->setAttribute(Qt::WA_UnderMouse, false);
            const QImage released = TestPixels::shot(mpTabBar);

            for (const QPoint& point : washed) {
                const QColor behind = TestPixels::sampled(resting, point);
                const QColor wantedHover = TestPixels::composited(tokens.hoverWash, behind);
                const QColor readHover = TestPixels::sampled(hovered, point);
                QVERIFY2(TestPixels::readsAs(readHover, wantedHover, scmInkTolerance),
                         qPrintable(qsl("at %1,%2 in the wash of the cross under the pointer on tab %3 the strip reads %4 rather than the hover wash over %5, %6")
                                            .arg(QString::number(point.x()), QString::number(point.y()), QString::number(index), saidAs(readHover), saidAs(behind), saidAs(wantedHover))));
                const QColor wantedPress = TestPixels::composited(tokens.accentWash, behind);
                const QColor readPress = TestPixels::sampled(pressed, point);
                QVERIFY2(TestPixels::readsAs(readPress, wantedPress, scmInkTolerance),
                         qPrintable(qsl("at %1,%2 in the wash of the cross held down on tab %3 the strip reads %4 rather than the pressed wash over %5, %6")
                                            .arg(QString::number(point.x()), QString::number(point.y()), QString::number(index), saidAs(readPress), saidAs(behind), saidAs(wantedPress))));
                QVERIFY2(TestPixels::readsAs(TestPixels::sampled(released, point), behind, 0),
                         qPrintable(qsl("the cross the pointer left on tab %1 keeps a wash at %2,%3").arg(QString::number(index), QString::number(point.x()), QString::number(point.y()))));
            }
            for (const QPoint& point : unwashed) {
                for (const QImage* pLit : {&hovered, &pressed}) {
                    QVERIFY2(TestPixels::sampled(*pLit, point) == TestPixels::sampled(resting, point),
                             qPrintable(qsl("the wash of the cross on tab %1 reaches %2,%3, outside rows %4 to %5")
                                                .arg(QString::number(index), QString::number(point.x()), QString::number(point.y()), QString::number(firstRow), QString::number(lastRow))));
                }
            }

            // Above the wash, plain surface up to the bar's top; below it, plain surface down to the hairline, which the
            // chosen tab's underline covers and grows up from
            const int lineRows = index == 0 ? uiDesign::scmTabUnderlineWidth : 1;
            const QColor line = index == 0 ? tokens.accent : tokens.border;
            for (const QImage* pLit : {&resting, &hovered, &pressed}) {
                for (int row = top; row <= top + side - 1; ++row) {
                    if (row >= firstRow && row <= lastRow) {
                        continue;
                    }
                    const QColor read = TestPixels::sampled(*pLit, QPoint(x, row));
                    const bool onTheLine = row > top + side - 1 - lineRows;
                    QVERIFY2(TestPixels::readsAs(read, onTheLine ? line : surface, onTheLine ? scmInkTolerance : 0),
                             qPrintable(qsl("in the cross's square on tab %1 row %2 reads %3 rather than %4")
                                                .arg(QString::number(index), QString::number(row), saidAs(read), saidAs(onTheLine ? line : surface))));
                }
            }
            qInfo().noquote() << qsl("  tab %1: a %2px square washed on rows %3 to %4, %5px of air over the wash and %6px under it before the %7px line")
                                         .arg(QString::number(index),
                                              QString::number(side),
                                              QString::number(firstRow - top),
                                              QString::number(lastRow - top),
                                              QString::number(firstRow - top),
                                              QString::number(top + side - 1 - lineRows - lastRow),
                                              QString::number(lineRows));
        }
    }

    // At a ratio of 2 an odd half pixel is a whole device pixel, so the glyph can stand in the middle of the wash
    void test_theCrossGlyphIsCentredInItsWash_data()
    {
        QTest::addColumn<int>("side");
        QTest::addColumn<qreal>("ratio");
        for (const int side : {28, 29}) {
            for (const qreal ratio : {1.0, 2.0}) {
                QTest::newRow(qPrintable(qsl("%1px at ratio %2").arg(QString::number(side), QString::number(ratio)))) << side << ratio;
            }
        }
    }

    void test_theCrossGlyphIsCentredInItsWash()
    {
        QFETCH(int, side);
        QFETCH(qreal, ratio);
        QImage canvas(QSize(side, side) * ratio, QImage::Format_ARGB32_Premultiplied);
        canvas.setDevicePixelRatio(ratio);
        canvas.fill(Qt::transparent);
        QPainter painter(&canvas);
        QStyleOption option;
        option.initFrom(mpTabBar);
        option.state = QStyle::State_Enabled | QStyle::State_Raised;
        option.rect = QRect(0, 0, side, side);
        mpTabBar->style()->drawPrimitive(QStyle::PE_IndicatorTabClose, &option, &painter, nullptr);
        painter.end();

        // The wash's whole pixels along the square's middle row and column, where nothing but the glyph stands inside it
        const int washAlpha = uiDesign::themeTokens().hoverWash.alpha();
        QVERIFY2(washAlpha > 0, "SETUP: the hover wash is see-through, so it cannot be told from the surface");
        const int middle = canvas.width() / 2;
        int washLeft = -1;
        int washRight = -1;
        int washTop = -1;
        int washBottom = -1;
        for (int i = 0; i < canvas.width(); ++i) {
            if (qAlpha(canvas.pixel(i, middle)) >= washAlpha) {
                washLeft = washLeft < 0 ? i : washLeft;
                washRight = i;
            }
            if (qAlpha(canvas.pixel(middle, i)) >= washAlpha) {
                washTop = washTop < 0 ? i : washTop;
                washBottom = i;
            }
        }
        // The glyph's pixels half or more covered, so its antialiased fringe does not count against one side alone
        QRect glyph;
        for (int y = 0; y < canvas.height(); ++y) {
            for (int x = 0; x < canvas.width(); ++x) {
                if (qAlpha(canvas.pixel(x, y)) >= (255 + washAlpha) / 2) {
                    glyph |= QRect(x, y, 1, 1);
                }
            }
        }
        QVERIFY2(washLeft >= 0 && washTop >= 0 && !glyph.isEmpty(), "the cross drew no wash or no glyph");
        const int before = glyph.left() - washLeft;
        const int after = washRight - glyph.right();
        const int above = glyph.top() - washTop;
        const int below = washBottom - glyph.bottom();
        qInfo().noquote() << qsl("  a %1px square at ratio %2 is device pixels 0-%3; the wash is columns %4-%5 and rows %6-%7; the glyph columns %8-%9 and rows %10-%11: %12 before, %13 after, %14 "
                                 "above and %15 below")
                                     .arg(QString::number(side), QString::number(ratio), QString::number(canvas.width() - 1))
                                     .arg(QString::number(washLeft), QString::number(washRight), QString::number(washTop), QString::number(washBottom))
                                     .arg(QString::number(glyph.left()), QString::number(glyph.right()), QString::number(glyph.top()), QString::number(glyph.bottom()))
                                     .arg(QString::number(before), QString::number(after), QString::number(above), QString::number(below));
        const int inset = qRound(uiDesign::scmTabCloseWashInset * ratio);
        QCOMPARE(washTop, inset);
        QCOMPARE(washBottom, qRound((side - 1 - uiDesign::scmTabCloseWashInset) * ratio) - 1);
        QCOMPARE(washRight - washLeft, washBottom - washTop);
        QVERIFY2(std::abs((washLeft) - (canvas.width() - 1 - washRight)) <= 1,
                 qPrintable(qsl("the wash stands %1 device pixels from the square's leading side and %2 from its trailing one")
                                    .arg(QString::number(washLeft), QString::number(canvas.width() - 1 - washRight))));
        QVERIFY2(std::abs(before - after) <= 1 && std::abs(above - below) <= 1,
                 qPrintable(qsl("in a %1px square at ratio %2 the glyph stands %3 and %4 device pixels from the wash's sides and %5 and %6 from its top and bottom, off its middle")
                                    .arg(QString::number(side), QString::number(ratio), QString::number(before), QString::number(after), QString::number(above), QString::number(below))));
    }

    void test_theCrossWashMatchesTheToolbarsFill()
    {
        crossWashMatchesTheToolbarsFill(qsl("light"));
        if (QTest::currentTestFailed()) {
            return;
        }
        DarkTheme theme;
        QPalette dark = QApplication::palette();
        theme.polish(dark);
        QApplication::setPalette(dark);
        QCoreApplication::processEvents();
        QVERIFY2(uiDesign::themeTokens().darkPage, "the dark palette did not take, so the second pass would repeat the first");
        crossWashMatchesTheToolbarsFill(qsl("dark"));
    }

    void test_aHoveredTabChangesOnlyItsWordsInk()
    {
        mpTabBar->setCurrentIndex(0);
        hoverOver(1);
        const QImage strip = TestPixels::shot(mpTabBar);
        const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
        const QColor surface = commonestColour(strip);

        const QColor beside = TestPixels::sampled(strip, gapSpot(1));
        QVERIFY2(TestPixels::readsAs(beside, surface, 0), qPrintable(qsl("the tab under the pointer is washed: %1 where the strip is %2").arg(saidAs(beside), saidAs(surface))));
        QString why;
        QVERIFY2(carriesNoAccent(strip, *mpTabBar, 1, tokens, &why), qPrintable(qsl("the tab under the pointer reads as chosen: %1").arg(why)));
        const QColor ink = strongestInk(strip, wordBoxOf(*mpTabBar, 1));
        QVERIFY2(TestPixels::distance(ink, tokens.accentText) < TestPixels::distance(ink, tokens.mutedText),
                 qPrintable(qsl("the word under the pointer is written in %1, nearer the quiet %2 than the accent's ink %3").arg(saidAs(ink), saidAs(tokens.mutedText), saidAs(tokens.accentText))));
    }

    void test_bothAppearances()
    {
        theChosenTabStandsOnTheUnderline();
        theChosenWordIsTheAccentInk();
        theIndicatorIsAStateColour();

        DarkTheme theme;
        QPalette dark = QApplication::palette();
        theme.polish(dark);
        QApplication::setPalette(dark);
        QCoreApplication::processEvents();
        QVERIFY2(uiDesign::themeTokens().darkPage, "the dark palette did not take, so the second pass would repeat the first");

        theChosenTabStandsOnTheUnderline();
        theChosenWordIsTheAccentInk();
        theIndicatorIsAStateColour();
    }
};

#include "ProfileTabBarStyleTest.moc"
MUDLET_GROUPED_TEST_MAIN(ProfileTabBarStyleTest)
