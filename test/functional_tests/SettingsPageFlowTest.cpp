/***************************************************************************
 *   Copyright (C) 2026 by Mudlet Developers - mudlet@mudlet.org           *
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
 * The settings pages that held the window wide - Mapper, General and Privacy -
 * were grids whose columns took the width of their longest member, so one long
 * German label widened every row and held the page past the reading column.
 * Each row now flows: its pieces keep their own widths and the trailing one
 * drops to the next line only when that row runs out of room. Check boxes that
 * sat side by side are columns that stay whole, side by side while both fit and
 * one under the other when they do not. The two colour cards, the Main
 * display's and the map's, are one grid of label-and-row pairs, two to a row
 * with the rows of a column one width, and one to a row where two do not fit;
 * under them the console colours are a table with a preview beside it.
 *
 * Run with: ctest -R SettingsPageFlowTest -V
 */

#include <QDir>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include <QCheckBox>
#include <QComboBox>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScopeGuard>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTranslator>

#include <algorithm>
#include <functional>
#include <limits>
#include <tuple>

#include "ColourValue.h"
#include "FlowLayout.h"
#include "MudletApp.h"
#include "PairGridLayout.h"
#include "PixelTestHelper.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "SettingsTestHelper.h"
#include "Host.h"
#include "MudletInstanceCoordinator.h"
#include "TelnetServerStub.h"
#include "dlgProfilePreferences.h"
#include "uiDesign.h"
#include "mudlet.h"

#include "GroupedTest.h"

class SettingsPageFlowTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    Host* mpHost = nullptr;
    dlgProfilePreferences* mpPreferences = nullptr;
    const QString mProfileName = qsl("SettingsPageFlow-Test");
    QString mPort; // assigned the stub's actual ephemeral port in initTestCase()
    const QString mLocalhost = qsl("localhost");

    // Reports rather than asserting: a QVERIFY here would only return from this
    // helper, leaving the caller reading widgets off a dialog that never opened.
    bool openPreferences(const QString& page = qsl("mapper"))
    {
        mpPreferences = new dlgProfilePreferences(mudlet::self(), mpHost);
        mpPreferences->resize(1060, 760);
        mpPreferences->show();
        if (!QTest::qWaitForWindowExposed(mpPreferences)) {
            return false;
        }
        mpPreferences->setTab(page);
        qApp->processEvents();
        return true;
    }

    // What a card leaves round a row that spans it, so a test can hand the row a
    // width of its choosing by capping the card
    static int cardChrome(const QWidget* pCard, const QWidget* pRow) { return pCard->width() - pRow->width(); }

    // Centred on one line: an odd difference in height leaves a pixel to one side
    static bool levelWith(const QWidget* pOne, const QWidget* pOther) { return qAbs(pOne->geometry().center().y() - pOther->geometry().center().y()) <= 1; }

    // Puts back what a case's own setGeometry() on the layout moved, before the page is read again
    static void relayout(QLayout* pLayout)
    {
        pLayout->invalidate();
        pLayout->activate();
    }

    // The size and family macOS sets its interface in
    static QFont interfaceFontAt13pt()
    {
        QFont font(qsl(".AppleSystemUIFont"));
        font.setPointSize(13);
        return font;
    }

    // A row on its card: every piece on one line at the width the page gives
    // it, and one pixel short of that the last piece under the first, each
    // piece as wide as its contents. The one piece a row may stretch takes the
    // room left at the end of its line instead, so that line reaches the row's
    // edge. The narrow case is the row's own layout given that width, since a
    // card can be held no narrower than its widest row and this one need not
    // be it. A void helper, so the caller checks QTest::currentTestFailed()
    // after it.
    void verifyRowBreaksAfterItsLastFit(QGroupBox* pCard, const QString& rowName, const QList<QWidget*>& pieces, QWidget* pStretching = nullptr)
    {
        auto* pRow = mpPreferences->findChild<QWidget*>(rowName);
        QVERIFY2(pRow, qPrintable(qsl("there is no row '%1'").arg(rowName)));
        auto* pFlow = dynamic_cast<uiDesign::FlowLayout*>(pRow->layout());
        QVERIFY2(pFlow, qPrintable(qsl("the row '%1' is not laid out by a flow").arg(rowName)));
        QCOMPARE(pRow->width(), pCard->contentsRect().width());
        // What the flow wraps by: every piece at its own width
        int oneLine = -pFlow->horizontalSpacing();
        for (QWidget* pPiece : pieces) {
            QVERIFY2(pPiece->parentWidget() == pRow, qPrintable(qsl("'%1' is not on the row '%2'").arg(pPiece->objectName(), rowName)));
            oneLine += pFlow->horizontalSpacing() + pPiece->sizeHint().width();
        }
        // Each piece at its own width, but for the stretching one, which is never narrower than that
        const auto verifyWidths = [&pieces, pStretching]() {
            for (QWidget* pPiece : pieces) {
                if (pPiece == pStretching) {
                    QVERIFY2(pPiece->width() >= pPiece->sizeHint().width(),
                             qPrintable(qsl("'%1' is %2px wide, narrower than the %3px its contents need").arg(pPiece->objectName()).arg(pPiece->width()).arg(pPiece->sizeHint().width())));
                } else {
                    QVERIFY2(pPiece->width() == pPiece->sizeHint().width(),
                             qPrintable(qsl("'%1' is %2px wide rather than the %3px its contents need").arg(pPiece->objectName()).arg(pPiece->width()).arg(pPiece->sizeHint().width())));
                }
            }
        };
        verifyWidths();
        if (QTest::currentTestFailed()) {
            return;
        }
        QVERIFY2(pRow->width() >= oneLine,
                 qPrintable(qsl("the card gives the row '%1' %2px, less than the %3px it needs on one line, so the wide case cannot be shown").arg(rowName).arg(pRow->width()).arg(oneLine)));
        for (int index = 1; index < pieces.size(); ++index) {
            QVERIFY2(levelWith(pieces.at(index), pieces.first()) && pieces.at(index)->geometry().left() > pieces.at(index - 1)->geometry().right(),
                     qPrintable(qsl("'%1' is not on the line of the row '%2' after the piece before it").arg(pieces.at(index)->objectName(), rowName)));
        }
        if (pStretching) {
            QVERIFY2(pieces.last()->geometry().right() == pRow->width() - 1,
                     qPrintable(qsl("'%1' left %2px of its line empty").arg(pStretching->objectName()).arg(pRow->width() - 1 - pieces.last()->geometry().right())));
        }

        const int narrow = oneLine - 1;
        pFlow->setGeometry(QRect(0, 0, narrow, pFlow->heightForWidth(narrow)));
        QWidget* pLast = pieces.last();
        for (int index = 0; index + 1 < pieces.size(); ++index) {
            QVERIFY2(pLast->geometry().top() > pieces.at(index)->geometry().bottom(),
                     qPrintable(qsl("one pixel short of one line, '%1' is still beside '%2'").arg(pLast->objectName(), pieces.at(index)->objectName())));
            if (index > 0) {
                QVERIFY2(levelWith(pieces.at(index), pieces.first()), qPrintable(qsl("'%1' left the first line though it still fits on it").arg(pieces.at(index)->objectName())));
            }
        }
        QCOMPARE(pLast->geometry().left(), pieces.first()->geometry().left());
        verifyWidths();
        if (pStretching && pieces.size() > 2) {
            QCOMPARE(pieces.at(pieces.size() - 2)->geometry().right(), narrow - 1);
        }
        relayout(pFlow);
    }

    // Two columns of check boxes, or two check boxes: side by side at exactly
    // the room both need, the second under the first one pixel short of it,
    // and the same on the page once the card is that narrow
    void verifyColumnsStackWhole(QGroupBox* pCard, const QString& rowName, QWidget* pLeading, QWidget* pTrailing)
    {
        auto* pRow = mpPreferences->findChild<QWidget*>(rowName);
        QVERIFY2(pRow, qPrintable(qsl("there is no row '%1'").arg(rowName)));
        auto* pFlow = dynamic_cast<uiDesign::FlowLayout*>(pRow->layout());
        QVERIFY2(pFlow, qPrintable(qsl("the row '%1' is not laid out by a flow, so its second column cannot move under the first").arg(rowName)));
        QVERIFY2(pLeading->parentWidget() == pRow && pTrailing->parentWidget() == pRow, qPrintable(qsl("the row '%1' does not hold the two columns as two pieces").arg(rowName)));

        const int both = pLeading->sizeHint().width() + pFlow->horizontalSpacing() + pTrailing->sizeHint().width();
        pFlow->setGeometry(QRect(0, 0, both, pFlow->heightForWidth(both)));
        QVERIFY2(pTrailing->geometry().left() > pLeading->geometry().right(), qPrintable(qsl("given the %1px both columns of '%2' need, the second starts inside the first").arg(both).arg(rowName)));
        QCOMPARE(pTrailing->geometry().top(), pLeading->geometry().top());
        pFlow->setGeometry(QRect(0, 0, both - 1, pFlow->heightForWidth(both - 1)));
        QVERIFY2(pTrailing->geometry().top() > pLeading->geometry().bottom(),
                 qPrintable(qsl("one pixel short of the room both columns of '%1' need, the second is still beside the first").arg(rowName)));
        QCOMPARE(pTrailing->geometry().left(), pLeading->geometry().left());
        relayout(pFlow);
        qApp->processEvents();

        QCOMPARE(pRow->width(), pCard->contentsRect().width());
        const int narrow = cardChrome(pCard, pRow) + both - 1;
        QVERIFY2(
                pCard->minimumSizeHint().width() <= narrow,
                qPrintable(
                        qsl("the card holding '%1' cannot be narrowed below %2px, so the columns cannot be shown one pixel short of side by side").arg(rowName).arg(pCard->minimumSizeHint().width())));
        pCard->setMaximumWidth(narrow);
        qApp->processEvents();
        QCOMPARE(pRow->width(), both - 1);
        QVERIFY2(pTrailing->geometry().top() > pLeading->geometry().bottom(), qPrintable(qsl("a card one pixel too narrow for both columns of '%1' keeps them side by side").arg(rowName)));
        QCOMPARE(pTrailing->geometry().left(), pLeading->geometry().left());
        pCard->setMaximumWidth(QWIDGETSIZE_MAX);
        qApp->processEvents();
    }

    // However far the window is narrowed, the page fits beside the sidebar or
    // its rail; walked from the widest the window goes to the narrowest
    void verifyPageNeverScrollsSideways(const QString& page)
    {
        QVERIFY2(openPreferences(page), "the settings dialog never appeared");
        QScrollArea* pPage = TestSettings::pageOf(mpPreferences, page);
        QVERIFY2(pPage && pPage->widget(), qPrintable(qsl("there is no '%1' page").arg(page)));
        mpPreferences->resize(mpPreferences->sidebarWidths().fullyExpanded + 400, 760);
        qApp->processEvents();
        const int widest = mpPreferences->width();
        const int narrowest = mpPreferences->minimumWidth();
        for (int width = widest; width > narrowest - 8; width -= 8) {
            mpPreferences->resize(std::max(width, narrowest), 760);
            qApp->processEvents();
            // Waited on rather than read once: in the one pass in which the sidebar folds, the page has been
            // squeezed and not yet given the room back, and the bar is on show until the next
            QTRY_VERIFY2_WITH_TIMEOUT(!pPage->horizontalScrollBar()->isVisible(), qPrintable(qsl("the '%1' page scrolls sideways in a %2px window").arg(page).arg(mpPreferences->width())), 1000);
            QVERIFY2(pPage->widget()->geometry().right() < pPage->viewport()->width(),
                     qPrintable(qsl("the '%1' page's cards end at %2px in a %3px viewport, in a %4px window")
                                        .arg(page)
                                        .arg(pPage->widget()->geometry().right() + 1)
                                        .arg(pPage->viewport()->width())
                                        .arg(mpPreferences->width())));
        }
    }

    // German at the 13pt macOS reads the interface at: each card, so a failure
    // names the one that is too wide, then the page
    void verifyPageFitsTheReadingColumnInGermanAt13pt(const QString& page)
    {
        auto* pGerman = new QTranslator(qApp);
        QVERIFY2(pGerman->load(qsl("mudlet_de_DE"), qsl(":/lang")), "no German translation in the binary's resources, so nothing here is long enough to measure");
        QVERIFY(qApp->installTranslator(pGerman));
        const QFont priorFont = QApplication::font();
        QApplication::setFont(interfaceFontAt13pt());
        auto restore = qScopeGuard([pGerman, priorFont]() {
            QApplication::setFont(priorFont);
            qApp->removeTranslator(pGerman);
            delete pGerman;
        });
        QVERIFY2(openPreferences(page), "the settings dialog never appeared");

        QWidget* pColumn = TestSettings::pageOf(mpPreferences, page)->widget();
        for (auto* pCard : pColumn->findChildren<QGroupBox*>(QString(), Qt::FindDirectChildrenOnly)) {
            QVERIFY2(pCard->minimumSizeHint().width() <= 640,
                     qPrintable(qsl("the German '%1' card on the '%2' page needs %3px at 13pt, past the 640px reading column").arg(pCard->title(), page).arg(pCard->minimumSizeHint().width())));
        }
        QVERIFY2(pColumn->minimumSizeHint().width() <= 640,
                 qPrintable(qsl("the German '%1' page needs %2px at 13pt, past the 640px reading column").arg(page).arg(pColumn->minimumSizeHint().width())));
    }

    // The field showing a colour of the two colour cards, by the button that chooses it
    uiDesign::ColourValue* fieldOf(const QPushButton* pChoose) const
    {
        return mpPreferences->findChild<uiDesign::ColourValue*>(qsl("settingsColour_%1").arg(pChoose->objectName().remove(qsl("pushButton_"))));
    }

    // Both states of a colour grid: two pairs to a row, the leading rows one
    // width down one edge and the trailing rows one width down another; or one
    // pair to a row, in order, every row one width down the one edge
    void verifyColourGrid(const QList<std::pair<QLabel*, QWidget*>>& pairs, const bool twoPairs)
    {
        for (int index = 0; index < pairs.size(); ++index) {
            const auto& [pLabel, pRow] = pairs.at(index);
            QWidget* pAlignedRow = pairs.at(twoPairs ? index % 2 : 0).second;
            QVERIFY2(pRow->width() == pAlignedRow->width(),
                     qPrintable(qsl("the row '%1' is %2px wide where '%3' is %4px").arg(pRow->objectName()).arg(pRow->width()).arg(pAlignedRow->objectName()).arg(pAlignedRow->width())));
            QVERIFY2(pRow->width() >= pRow->sizeHint().width(),
                     qPrintable(qsl("the row '%1' is %2px wide, narrower than the %3px its contents need").arg(pRow->objectName()).arg(pRow->width()).arg(pRow->sizeHint().width())));
            QVERIFY2(levelWith(pRow, pLabel) && pRow->geometry().left() > pLabel->geometry().right(), qPrintable(qsl("'%1' is not level with the row after it").arg(pLabel->objectName())));
            QVERIFY2(pRow->geometry().left() == pAlignedRow->geometry().left(),
                     qPrintable(qsl("the row '%1' starts at %2px, out of line with '%3' at %4px")
                                        .arg(pRow->objectName())
                                        .arg(pRow->geometry().left())
                                        .arg(pAlignedRow->objectName())
                                        .arg(pAlignedRow->geometry().left())));
            if (index == 0) {
                continue;
            }
            QWidget* pBefore = pairs.at(index - 1).second;
            if (twoPairs && index % 2) {
                QVERIFY2(levelWith(pRow, pBefore) && pLabel->geometry().left() > pBefore->geometry().right(),
                         qPrintable(qsl("two pairs to a row, '%1' is not beside '%2'").arg(pRow->objectName(), pBefore->objectName())));
            } else {
                QVERIFY2(pRow->geometry().top() > pBefore->geometry().bottom(), qPrintable(qsl("'%1' does not start a row under '%2'").arg(pRow->objectName(), pBefore->objectName())));
            }
        }
    }

    // A column of the map's own colours, each label with the row it names, read down
    QList<std::pair<QLabel*, QWidget*>> mapColumn(const bool trailing)
    {
        auto* p = mpPreferences;
        const QList<std::tuple<QLabel*, QPushButton*, bool>> column =
                trailing ? QList<std::tuple<QLabel*, QPushButton*, bool>>{{p->label_4, p->pushButton_roomBorderColor, false},
                                                                          {p->label_pushButton_roomCollisionBorderColor, p->pushButton_roomCollisionBorderColor, false},
                                                                          {p->label_39, p->pushButton_foreground_color_2, false},
                                                                          {p->label_defaultRoomColor, p->pushButton_defaultRoomColor, false}}
                         : QList<std::tuple<QLabel*, QPushButton*, bool>>{{p->label_40, p->pushButton_background_color_2, true},
                                                                          {p->label_mapInfoBg, p->pushButton_mapInfoBg, true},
                                                                          {p->label_upperLevelColor, p->pushButton_upperLevelColor, true},
                                                                          {p->label_lowerLevelColor, p->pushButton_lowerLevelColor, true},
                                                                          {p->label_mapGridColor, p->pushButton_mapGridColor, true}};
        QList<std::pair<QLabel*, QWidget*>> rows;
        for (const auto& [pLabel, pChoose, seeThrough] : column) {
            verifyColourRow(pChoose, seeThrough);
            if (QTest::currentTestFailed()) {
                return {};
            }
            [&]() {
                QCOMPARE(pLabel->buddy(), fieldOf(pChoose));
            }();
            rows.append({pLabel, fieldOf(pChoose)->parentWidget()});
        }
        return rows;
    }

    // By the rows, which share a parent where the fields in them do not
    bool mapSideBySide() const { return levelWith(fieldOf(mpPreferences->pushButton_roomBorderColor)->parentWidget(), fieldOf(mpPreferences->pushButton_background_color_2)->parentWidget()); }

    bool displayTwoPairsToARow() const { return levelWith(fieldOf(mpPreferences->pushButton_background_color)->parentWidget(), fieldOf(mpPreferences->pushButton_foreground_color)->parentWidget()); }

    // Resizes the window until the widget is that wide, the sidebar folding or not as it will on the way
    bool widthTo(QWidget* pWidget, const int width)
    {
        for (int attempt = 0; attempt < 4 && pWidget->width() != width; ++attempt) {
            mpPreferences->resize(mpPreferences->width() + width - pWidget->width(), 760);
            qApp->processEvents();
            qApp->processEvents();
        }
        return pWidget->width() == width;
    }

    // Makes the window taller until the page needs no scroll bar, at the width it has. The page takes a card's new
    // height a layout pass after the card, so the bar's range read once can be short.
    bool heightToFit(const QScrollArea* pPage)
    {
        const QScrollBar* pBar = pPage->verticalScrollBar();
        for (int attempt = 0; attempt < 4 && pBar->isVisible(); ++attempt) {
            mpPreferences->resize(mpPreferences->width(), mpPreferences->height() + pBar->maximum());
            qApp->processEvents();
            qApp->processEvents();
        }
        return !pBar->isVisible();
    }

    // The map's two columns: side by side, each read down and the trailing
    // one's rows level with the leading one's, the leading one the longer; or
    // one under the other, the leading column whole and then the trailing one,
    // never the two taking turns
    void verifyColourColumns(const QList<std::pair<QLabel*, QWidget*>>& leading, const QList<std::pair<QLabel*, QWidget*>>& trailing, const bool sideBySide)
    {
        QVERIFY2(!trailing.isEmpty() && leading.size() >= trailing.size(), "SETUP: the two columns are not there to compare");
        const QList<std::pair<QLabel*, QWidget*>> all = leading + trailing;
        for (const auto& [pLabel, pRow] : all) {
            QVERIFY2(levelWith(pRow, pLabel) && pRow->geometry().left() > pLabel->geometry().right(), qPrintable(qsl("'%1' is not level with the row after it").arg(pLabel->objectName())));
        }
        if (sideBySide) {
            for (int index = 0; index < leading.size(); ++index) {
                const auto& [pLabel, pRow] = leading.at(index);
                QCOMPARE(pRow->geometry().left(), leading.first().second->geometry().left());
                if (index > 0) {
                    QVERIFY2(pRow->geometry().top() > leading.at(index - 1).second->geometry().bottom(),
                             qPrintable(qsl("'%1' is not under '%2'").arg(pRow->objectName(), leading.at(index - 1).second->objectName())));
                }
                if (index >= trailing.size()) {
                    continue;
                }
                const auto& [pTrailingLabel, pTrailingRow] = trailing.at(index);
                QVERIFY2(levelWith(pTrailingRow, pRow) && pTrailingLabel->geometry().left() > pRow->geometry().right(),
                         qPrintable(qsl("side by side, '%1' is not beside '%2'").arg(pTrailingRow->objectName(), pRow->objectName())));
                // The console colours' Light column stands a pair's gap from Normal's, 24px, and the columns above as far
                const int between = pTrailingLabel->geometry().left() - pRow->geometry().right() - 1;
                QVERIFY2(between >= 24, qPrintable(qsl("side by side, '%1' stands %2px from '%3'").arg(pTrailingLabel->objectName()).arg(between).arg(pRow->objectName())));
                QCOMPARE(pTrailingRow->geometry().left(), trailing.first().second->geometry().left());
            }
            return;
        }
        for (int index = 1; index < all.size(); ++index) {
            const QWidget* pRow = all.at(index).second;
            const QWidget* pAbove = all.at(index - 1).second;
            QVERIFY2(pRow->geometry().left() == all.first().second->geometry().left() && pRow->geometry().top() > pAbove->geometry().bottom(),
                     qPrintable(qsl("one under the other, '%1' does not come straight under '%2'").arg(pRow->objectName(), pAbove->objectName())));
        }
    }

    // A colour's row: its field, then its opacity box where it may be
    // see-through, then the button choosing it, level with one another and at a
    // field's height
    void verifyColourRow(QPushButton* pChoose, const bool seeThrough)
    {
        uiDesign::ColourValue* pField = fieldOf(pChoose);
        QVERIFY2(pField, qPrintable(qsl("'%1' has no field beside it").arg(pChoose->objectName())));
        QWidget* pRow = pField->parentWidget();
        QCOMPARE(pChoose->parentWidget(), pRow);
        auto* pOpacity = mpPreferences->findChild<QSpinBox*>(qsl("settingsOpacity_%1").arg(pChoose->objectName().remove(qsl("pushButton_"))));
        QVERIFY2((pOpacity != nullptr) == seeThrough, qPrintable(qsl("'%1' %2 an opacity box").arg(pField->objectName(), seeThrough ? qsl("has no") : qsl("has"))));
        QList<QWidget*> inOrder{pField};
        if (pOpacity) {
            QCOMPARE(pOpacity->parentWidget(), pRow);
            inOrder.append(pOpacity);
        }
        inOrder.append(pChoose);
        for (int index = 0; index < inOrder.size(); ++index) {
            QWidget* pPart = inOrder.at(index);
            QVERIFY2(pPart->height() == uiDesign::scmInputHeight, qPrintable(qsl("'%1' is %2px tall, not a field's %3px").arg(pPart->objectName()).arg(pPart->height()).arg(uiDesign::scmInputHeight)));
            QVERIFY2(levelWith(pPart, pField), qPrintable(qsl("'%1' is not level with '%2'").arg(pPart->objectName(), pField->objectName())));
            if (index > 0) {
                QVERIFY2(pPart->geometry().left() > inOrder.at(index - 1)->geometry().right(),
                         qPrintable(qsl("'%1' does not follow '%2'").arg(pPart->objectName(), inOrder.at(index - 1)->objectName())));
            }
        }
        QCOMPARE(pChoose->width(), pChoose->height());
        QVERIFY2(pChoose->text().isEmpty() && !pChoose->icon().isNull(), qPrintable(qsl("'%1' is not a glyph button").arg(pChoose->objectName())));
    }

    // A line a few pixels past a field's content, which a control held to a field's height would clip
    static constexpr int scmLargerFontLine = uiDesign::scmInputContentHeight + 4;

    // Every single-line control on every settings page, handed to visit while
    // its page is the one shown: a line field, a list, a number box or a
    // colour row. A row scrolled out of the window is still laid out, so it
    // counts. A void helper, so the caller checks QTest::currentTestFailed()
    // after it.
    void walkSingleLineControls(const std::function<void(const QString& page, QWidget* pControl)>& visit)
    {
        QStringList pages;
        for (const auto& category : mpPreferences->categoryDefinitions()) {
            pages << category.key;
        }
        pages << mpPreferences->mSubpageIndexes.keys();
        const auto singleLine = [](const QWidget* pWidget) {
            if (qobject_cast<const QComboBox*>(pWidget) || qobject_cast<const QAbstractSpinBox*>(pWidget)) {
                return true;
            }
            // A list's or a number box's own editor is the inside of that control, not a field beside it
            const QWidget* pParent = pWidget->parentWidget();
            return qobject_cast<const QLineEdit*>(pWidget) && !qobject_cast<const QComboBox*>(pParent) && !qobject_cast<const QAbstractSpinBox*>(pParent);
        };
        QSet<QWidget*> walkedPages;
        int walked = 0;
        for (const QString& page : std::as_const(pages)) {
            mpPreferences->setTab(page);
            qApp->processEvents();
            QWidget* pPage = mpPreferences->mpStackedWidget_categories->currentWidget();
            QVERIFY2(pPage, qPrintable(qsl("the '%1' page is not in the stack").arg(page)));
            walkedPages.insert(pPage);
            for (QWidget* pControl : pPage->findChildren<QWidget*>()) {
                if (!singleLine(pControl) || !pControl->isVisibleTo(pPage)) {
                    continue;
                }
                ++walked;
                visit(page, pControl);
            }
        }
        // All but the search results, which hold only cards borrowed from the pages walked here
        QVERIFY(!walkedPages.contains(mpPreferences->mpScrollArea_searchResults));
        QCOMPARE(walkedPages.size() + 1, mpPreferences->mpStackedWidget_categories->count());
        // A walk that stopped finding controls cannot pass as a clean one
        QVERIFY2(walked >= 100, qPrintable(qsl("only %1 single-line controls were found on %2 pages").arg(walked).arg(pages.size())));
    }

    // For a stylesheet, which names its size in pixels
    static int pixelSizeTallerThanAField()
    {
        QFont font = QApplication::font();
        int pixels = uiDesign::scmInputContentHeight;
        for (; pixels < 96; ++pixels) {
            font.setPixelSize(pixels);
            if (QFontMetrics(font).height() >= scmLargerFontLine) {
                break;
            }
        }
        return pixels;
    }

    // Each single-line control's text fits inside its frame, and every one of
    // them is the one height the settings' font asks for, but the map style
    // list held taller for its pictures
    void verifySingleLineControlsFitTheirText()
    {
        const int frame = uiDesign::scmInputHeight - uiDesign::scmInputContentHeight;
        const int expected = uiDesign::inputHeight(mpPreferences->mpWidget_shell);
        QVERIFY2(expected > uiDesign::scmInputHeight,
                 qPrintable(qsl("the settings' font asks for %1px, no more than a field's %2px, so nothing here is measured").arg(expected).arg(uiDesign::scmInputHeight)));
        QStringList misfits;
        walkSingleLineControls([this, frame, expected, &misfits](const QString& page, QWidget* pControl) {
            const QString name = qsl("%1: %2 '%3'").arg(page, QString::fromLatin1(pControl->metaObject()->className()), pControl->objectName());
            if (pControl->height() - frame < pControl->fontMetrics().height()) {
                misfits << qsl("%1 clips its %2px line at %3px").arg(name).arg(pControl->fontMetrics().height()).arg(pControl->height());
            }
            if (pControl != mpPreferences->comboBox_mapStyle && pControl->height() != expected) {
                misfits << qsl("%1 is %2px, not %3px").arg(name).arg(pControl->height()).arg(expected);
            }
        });
        if (QTest::currentTestFailed()) {
            return;
        }
        // The buttons on the log folder's row, beside its field
        for (const QPushButton* pButton : {mpPreferences->pushButton_whereToLog, mpPreferences->pushButton_resetLogDir}) {
            if (pButton->height() != expected) {
                misfits << qsl("general: the button '%1' is %2px, not %3px").arg(pButton->objectName()).arg(pButton->height()).arg(expected);
            }
        }
        for (const QString& misfit : std::as_const(misfits)) {
            qWarning().noquote() << misfit;
        }
        QVERIFY2(misfits.isEmpty(), qPrintable(qsl("%1 single-line controls clip their text or stand at another height - listed above").arg(misfits.size())));
    }

    // For a sheet that sets a font on the single-line controls and not on the
    // window around them
    void verifyControlsFitAFontOfTheirOwn()
    {
        const int frame = uiDesign::scmInputHeight - uiDesign::scmInputContentHeight;
        QLineEdit* pField = mpPreferences->lineEdit_logFileFolder;
        QTRY_VERIFY2(pField->fontMetrics().height() >= scmLargerFontLine, "SETUP: the stylesheet's font never reached the fields");
        QVERIFY2(mpPreferences->mpWidget_shell->fontMetrics().height() < scmLargerFontLine, "SETUP: the stylesheet's font reached the window as well");
        // The window is styled again queued, once the controls have their font; the walk below says what is left clipped
        QTest::qWaitFor(
                [pField, frame]() {
                    return pField->height() - frame >= pField->fontMetrics().height();
                },
                2000);
        int reached = 0;
        QStringList clipped;
        walkSingleLineControls([frame, &reached, &clipped](const QString& page, QWidget* pControl) {
            const int line = pControl->fontMetrics().height();
            reached += line >= scmLargerFontLine ? 1 : 0;
            if (pControl->height() - frame < line) {
                clipped << qsl("%1: %2 '%3' clips its %4px line at %5px").arg(page, QString::fromLatin1(pControl->metaObject()->className()), pControl->objectName()).arg(line).arg(pControl->height());
            }
        });
        if (QTest::currentTestFailed()) {
            return;
        }
        QVERIFY2(reached >= 100, qPrintable(qsl("SETUP: the stylesheet's font reached only %1 controls").arg(reached)));
        for (const QString& control : std::as_const(clipped)) {
            qWarning().noquote() << control;
        }
        QVERIFY2(clipped.isEmpty(), qPrintable(qsl("%1 single-line controls clip their text - listed above").arg(clipped.size())));
        // The walk ends on a subpage of the first page, which asking for that page again would not leave
        mpPreferences->setTab(qsl("mapper"));
        verifySingleLineControlsFitTheirText();
    }

    // From the control's own leading edge to where its first character is
    // drawn: the cursor's place before it
    static int textStart(QLineEdit* pEdit, const QWidget* pControl)
    {
        pEdit->setCursorPosition(0);
        return pEdit->mapTo(pControl, pEdit->inputMethodQuery(Qt::ImCursorRectangle).toRect().topLeft()).x();
    }

private slots:
    void initTestCase()
    {
        if (portableMarkerPresent()) {
            QSKIP("portable.txt present - it takes precedence over XDG_CONFIG_HOME, so the config dir cannot be redirected");
        }

        // A config root of this process's own - see SettingsMapControlsTest
        QVERIFY(mConfigDir.isValid());
        QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles").arg(mConfigDir.path())));
        mSavedXdg = qgetenv("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", mConfigDir.path().toUtf8());

        mpServer = new TelnetServerStub(qApp);
        mpServer->start(mLocalhost, 0); // ephemeral OS-assigned port avoids collisions across concurrent test runs
        QVERIFY2(mpServer->serverPort() != 0, "the telnet stub did not start listening");
        mPort = QString::number(mpServer->serverPort());
        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>(qsl("MudletInstanceCoordinator")));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        TestSettings::deleteProfileDirectory(mProfileName);

        mpHost = TestProfile::create(mProfileName, mLocalhost, mPort);
        QVERIFY2(mpHost, "No active host after profile creation");
    }

    void cleanupTestCase()
    {
        mpHost = nullptr;
        delete mpServer;
        mpServer = nullptr;
        // Null when initTestCase skipped or failed ahead of mudlet::start()
        if (mudlet::self()) {
            TestSettings::deleteProfileDirectory(mProfileName);
            delete mudlet::self();
        }
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    void cleanup()
    {
        delete mpPreferences;
        mpPreferences = nullptr;
    }

    // Each column is as wide as its own longest words, not as the longest of
    // all seven, and the second moves under the first whole the moment one pixel
    // is missing - never a check box at a time
    void test_theMapViewCheckBoxesAreTwoColumnsThatStackWhole()
    {
        QVERIFY2(openPreferences(), "the settings dialog never appeared");
        auto* pChoices = mpPreferences->findChild<QWidget*>(qsl("settingsMapViewChoices"));
        auto* pLeading = mpPreferences->findChild<QWidget*>(qsl("settingsMapViewLeadingChoices"));
        auto* pTrailing = mpPreferences->findChild<QWidget*>(qsl("settingsMapViewTrailingChoices"));
        QVERIFY2(pChoices && pLeading && pTrailing, "the Map view card has no row holding two columns of check boxes");
        auto* pFlow = dynamic_cast<uiDesign::FlowLayout*>(pChoices->layout());
        QVERIFY2(pFlow, "the two columns are not laid out by a flow, so the second cannot move under the first");

        const QList<QCheckBox*> leadingBoxes{mpPreferences->mMapperUseAntiAlias, mpPreferences->checkBox_drawUpperLowerLevels, mpPreferences->checkBox_invertMapZoom};
        const QList<QCheckBox*> trailingBoxes{
                mpPreferences->checkbox_mMapperShowRoomBorders, mpPreferences->checkBox_showSpecialExitMarkers, mpPreferences->checkBox_largeAreaExitArrows, mpPreferences->checkBox_showDefaultArea};
        for (const auto& [pGroup, boxes] : {std::pair{pLeading, leadingBoxes}, std::pair{pTrailing, trailingBoxes}}) {
            int widest = 0;
            for (auto* pBox : boxes) {
                QVERIFY2(pBox->parentWidget() == pGroup, qPrintable(qsl("'%1' is not in the '%2' column").arg(pBox->objectName(), pGroup->objectName())));
                if (pBox->isVisibleTo(pGroup)) {
                    widest = std::max(widest, pBox->sizeHint().width());
                }
            }
            QVERIFY2(qAbs(pGroup->width() - widest) <= 2,
                     qPrintable(qsl("the '%1' column is %2px wide for check boxes whose widest is %3px").arg(pGroup->objectName()).arg(pGroup->width()).arg(widest)));
        }

        // Exactly the room both need, and then one pixel less
        const int both = pLeading->sizeHint().width() + pFlow->horizontalSpacing() + pTrailing->sizeHint().width();
        pFlow->setGeometry(QRect(0, 0, both, pFlow->heightForWidth(both)));
        QVERIFY2(pTrailing->geometry().left() > pLeading->geometry().right(),
                 qPrintable(qsl("given the %1px both columns need, the second starts at %2px, inside the first, which ends at %3px")
                                    .arg(both)
                                    .arg(pTrailing->geometry().left())
                                    .arg(pLeading->geometry().right())));
        QCOMPARE(pTrailing->geometry().top(), pLeading->geometry().top());
        pFlow->setGeometry(QRect(0, 0, both - 1, pFlow->heightForWidth(both - 1)));
        QVERIFY2(pTrailing->geometry().top() > pLeading->geometry().bottom(),
                 qPrintable(qsl("one pixel short of the room both columns need, the second starts at %1px, beside the first rather than under it").arg(pTrailing->geometry().top())));
        QCOMPARE(pTrailing->geometry().left(), pLeading->geometry().left());

        // ...and the card gives the row its whole width, so the page decides by
        // the same rule
        relayout(pFlow);
        qApp->processEvents();
        QGroupBox* pCard = mpPreferences->groupBox_mapViewOptions;
        QCOMPARE(pChoices->width(), pCard->contentsRect().width());
        pCard->setMaximumWidth(cardChrome(pCard, pChoices) + both - 1);
        qApp->processEvents();
        QCOMPARE(pChoices->width(), both - 1);
        QVERIFY2(pTrailing->geometry().top() > pLeading->geometry().bottom(), "a card one pixel too narrow for both columns keeps them side by side");
        QCOMPARE(pTrailing->geometry().left(), pLeading->geometry().left());
    }

    // A row keeps every piece at the width its contents need and breaks after
    // the last piece that still fits, rather than squeezing or stretching any
    void test_aMapFileRowBreaksAfterTheLastControlThatFits()
    {
        QVERIFY2(openPreferences(), "the settings dialog never appeared");
        auto* pRow = mpPreferences->findChild<QWidget*>(qsl("settingsMapperRow_loadHistoricMap"));
        QVERIFY2(pRow, "the Map files card has no row for loading an older map");
        auto* pFlow = dynamic_cast<uiDesign::FlowLayout*>(pRow->layout());
        QVERIFY2(pFlow, "the older-map row is not laid out by a flow");
        QLabel* pLabel = mpPreferences->label_loadHistoricMap;
        QComboBox* pCombo = mpPreferences->comboBox_mapHistory;
        QPushButton* pButton = mpPreferences->pushButton_loadHistoricMap;
        for (QWidget* pPiece : std::initializer_list<QWidget*>{pLabel, pCombo, pButton}) {
            QVERIFY2(pPiece->parentWidget() == pRow, qPrintable(qsl("'%1' is not on the older-map row").arg(pPiece->objectName())));
        }

        const int gap = pFlow->horizontalSpacing();
        const int oneLine = pLabel->width() + gap + pCombo->width() + gap + pButton->width();
        QVERIFY2(pRow->width() >= oneLine, qPrintable(qsl("the card gives the row %1px, less than the %2px it needs on one line, so the wide case cannot be shown").arg(pRow->width()).arg(oneLine)));
        QVERIFY2(levelWith(pCombo, pLabel) && levelWith(pButton, pLabel), "the older-map row's label, list and button are not level on one line");
        QVERIFY(pCombo->geometry().left() > pLabel->geometry().right());
        QVERIFY(pButton->geometry().left() > pCombo->geometry().right());
        const int comboWidth = pCombo->width();
        QCOMPARE(comboWidth, pCombo->sizeHint().width());
        QCOMPARE(mpPreferences->comboBox_mapFileSaveFormatVersion->width(), mpPreferences->comboBox_mapFileSaveFormatVersion->sizeHint().width());

        QGroupBox* pCard = mpPreferences->groupBox_mapFiles;
        const int narrow = cardChrome(pCard, pRow) + oneLine - 1;
        QVERIFY2(pCard->minimumSizeHint().width() <= narrow,
                 qPrintable(qsl("the Map files card cannot be narrowed below %1px, so the row cannot be shown one pixel short of one line").arg(pCard->minimumSizeHint().width())));
        pCard->setMaximumWidth(narrow);
        qApp->processEvents();
        QCOMPARE(pRow->width(), oneLine - 1);
        QVERIFY2(levelWith(pCombo, pLabel), "the list left the line of the label it belongs to");
        QVERIFY2(pButton->geometry().top() > pCombo->geometry().bottom(),
                 qPrintable(qsl("one pixel short of one line, the load button is at %1px, beside the list rather than under it").arg(pButton->geometry().top())));
        QCOMPARE(pButton->geometry().left(), pLabel->geometry().left());
        QCOMPARE(pCombo->width(), comboWidth);
    }

    // The player room marker's style is a row like the Map files rows: its
    // list beside its label while both fit, and under it once they do not
    void test_thePlayerRoomStyleListDropsUnderItsLabel()
    {
        QVERIFY2(openPreferences(), "the settings dialog never appeared");
        auto* pRow = mpPreferences->findChild<QWidget*>(qsl("settingsMapperRow_playerRoomStyle"));
        QVERIFY2(pRow, "the Player room marker card has no row for the marker style");
        auto* pFlow = dynamic_cast<uiDesign::FlowLayout*>(pRow->layout());
        QVERIFY2(pFlow, "the marker style row is not laid out by a flow");
        QLabel* pLabel = mpPreferences->label_playerRoomStyle;
        QComboBox* pCombo = mpPreferences->comboBox_playerRoomStyle;
        QVERIFY2(pLabel->parentWidget() == pRow && pCombo->parentWidget() == pRow, "the marker style's label and list are not two pieces of the one row");

        const int oneLine = pLabel->width() + pFlow->horizontalSpacing() + pCombo->width();
        QVERIFY2(pRow->width() >= oneLine, qPrintable(qsl("the card gives the row %1px, less than the %2px it needs on one line, so the wide case cannot be shown").arg(pRow->width()).arg(oneLine)));
        QVERIFY2(levelWith(pCombo, pLabel), "the marker style's list is not level with its label");
        QVERIFY(pCombo->geometry().left() > pLabel->geometry().right());
        const int comboWidth = pCombo->width();

        QGroupBox* pCard = mpPreferences->groupBox_playerRoomStyle;
        const int narrow = cardChrome(pCard, pRow) + oneLine - 1;
        QVERIFY2(pCard->minimumSizeHint().width() <= narrow,
                 qPrintable(qsl("the Player room marker card cannot be narrowed below %1px, so the row cannot be shown one pixel short of one line").arg(pCard->minimumSizeHint().width())));
        pCard->setMaximumWidth(narrow);
        qApp->processEvents();
        QCOMPARE(pRow->width(), oneLine - 1);
        QVERIFY2(pCombo->geometry().top() > pLabel->geometry().bottom(),
                 qPrintable(qsl("one pixel short of one line, the marker style list is at %1px, beside its label rather than under it").arg(pCombo->geometry().top())));
        QCOMPARE(pCombo->geometry().left(), pLabel->geometry().left());
        QCOMPARE(pCombo->width(), comboWidth);
    }

    // Each size is read with its own stepper, so the two stay on one line and a
    // pair moves on whole; as many pairs as fit share a line
    void test_eachFeatureSizeStaysWithItsStepper()
    {
        QVERIFY2(openPreferences(), "the settings dialog never appeared");
        auto* pSizes = mpPreferences->findChild<QWidget*>(qsl("settingsMapperFeatureSizes"));
        QVERIFY2(pSizes, "the Feature sizes group has no row of sizes");
        auto* pFlow = dynamic_cast<uiDesign::FlowLayout*>(pSizes->layout());
        QVERIFY2(pFlow && pFlow->count() == 4, "the four feature sizes are not four pieces of one flow");

        const QList<std::pair<QWidget*, QWidget*>> pairs{{mpPreferences->label_roomSize, mpPreferences->spinBox_roomSize},
                                                         {mpPreferences->label_exitSize, mpPreferences->spinBox_exitSize},
                                                         {mpPreferences->label_borderSize, mpPreferences->spinBox_borderSize},
                                                         {mpPreferences->label_gridSize, mpPreferences->doubleSpinBox_gridSize}};
        QList<QWidget*> pieces;
        for (const auto& [pLabel, pStepper] : pairs) {
            QWidget* pPiece = pLabel->parentWidget();
            QVERIFY2(pStepper->parentWidget() == pPiece && pPiece->parentWidget() == pSizes,
                     qPrintable(qsl("'%1' and '%2' are not one piece of the sizes row").arg(pLabel->objectName(), pStepper->objectName())));
            pieces.append(pPiece);
        }

        // Room for the first two pairs and not the third
        const int two = pieces.at(0)->sizeHint().width() + pFlow->horizontalSpacing() + pieces.at(1)->sizeHint().width();
        pFlow->setGeometry(QRect(0, 0, two, pFlow->heightForWidth(two)));
        QCOMPARE(pieces.at(1)->geometry().top(), pieces.at(0)->geometry().top());
        QVERIFY2(pieces.at(2)->geometry().top() > pieces.at(0)->geometry().bottom(), "a third pair shares a line that only has room for two");
        QCOMPARE(pieces.at(2)->geometry().left(), pieces.at(0)->geometry().left());
        for (const auto& [pLabel, pStepper] : pairs) {
            QVERIFY2(levelWith(pStepper, pLabel), qPrintable(qsl("'%1' is not level with its stepper").arg(pLabel->objectName())));
            QVERIFY(pStepper->geometry().left() > pLabel->geometry().right());
        }
    }

    // The Main display's colours and the map's are one recipe: each of a
    // card's own colours a label and a row. The Main display's are pairs that
    // belong on a row together, two to a row where they fit and one to a row
    // in the same order where they do not. The map's are two columns read down,
    // the five that may be see-through all in the leading one, so their
    // opacity boxes stand one over the other: side by side where they fit, and
    // where they do not, the trailing column under the leading one whole.
    void test_theColourCardsAreOneGridThatDropsToOnePairARow()
    {
        QVERIFY2(openPreferences(), "the settings dialog never appeared");
        auto* pMapColours = mpPreferences->findChild<QWidget*>(qsl("settingsMapColours"));
        auto* pDisplayColours = mpPreferences->findChild<QWidget*>(qsl("settingsDisplayColours"));
        QVERIFY2(pMapColours && pDisplayColours, "a colour card has no grid of colours");
        auto* pGrid = dynamic_cast<uiDesign::PairGridLayout*>(pMapColours->layout());
        QVERIFY2(pGrid && dynamic_cast<uiDesign::PairGridLayout*>(pDisplayColours->layout()), "the two colour cards are not laid out by the one grid");

        auto* p = mpPreferences;
        const QList<std::pair<QLabel*, QWidget*>> leading = mapColumn(false);
        const QList<std::pair<QLabel*, QWidget*>> trailing = mapColumn(true);
        if (QTest::currentTestFailed()) {
            return;
        }

        const int twoPairs = pGrid->sizeHint().width();
        QVERIFY2(pMapColours->width() >= twoPairs,
                 qPrintable(qsl("the card gives the colours %1px, less than the %2px the two columns side by side need, so the wide case cannot be shown").arg(pMapColours->width()).arg(twoPairs)));
        for (const bool wide : {true, false}) {
            verifyColourColumns(leading, trailing, wide);
            if (QTest::currentTestFailed()) {
                return;
            }
            // ...the see-through ones in the leading column, their opacity boxes one above the other
            const int opacityX = p->findChild<QSpinBox*>(qsl("settingsOpacity_background_color_2"))->mapTo(pMapColours, QPoint(0, 0)).x();
            for (const QString& stem : {qsl("mapInfoBg"), qsl("upperLevelColor"), qsl("lowerLevelColor"), qsl("mapGridColor")}) {
                QCOMPARE(p->findChild<QSpinBox*>(qsl("settingsOpacity_%1").arg(stem))->mapTo(pMapColours, QPoint(0, 0)).x(), opacityX);
            }
            // Reset ends the trailing column side by side, across it from its
            // labels to its rows; one under the other it ends the card on its
            // trailing edge at its own width
            QPushButton* pReset = p->reset_colors_button_2;
            const auto trailingEnd = [&trailing]() {
                int end = 0;
                for (const auto& [pLabel, pRow] : trailing) {
                    end = std::max(end, pRow->geometry().right());
                }
                return end;
            };
            if (wide) {
                QCOMPARE(pReset->geometry().left(), p->label_4->geometry().left());
                QCOMPARE(pReset->geometry().right(), trailingEnd());
                // The colours keep their widths: what the columns do not need stays empty at the trailing edge
                QVERIFY2(pMapColours->width() > twoPairs, "SETUP: the card has no pixel to spare above the two columns side by side");
                QCOMPARE(trailingEnd(), twoPairs - 1);
                // A pixel narrower, so both parities of what the card has to spare are seen
                QGroupBox* pCard = p->groupBox_mapperColors;
                pCard->setMaximumWidth(cardChrome(pCard, pMapColours) + pMapColours->width() - 1);
                qApp->processEvents();
                QCOMPARE(pReset->geometry().right(), trailingEnd());
                QCOMPARE(pReset->geometry().left(), p->label_4->geometry().left());
            } else {
                QCOMPARE(pReset->geometry().right(), pMapColours->width() - 1);
                QCOMPARE(pReset->width(), pReset->sizeHint().width());
                break;
            }
            QGroupBox* pCard = p->groupBox_mapperColors;
            const int narrow = cardChrome(pCard, pMapColours) + twoPairs - 1;
            QVERIFY2(pCard->minimumSizeHint().width() <= narrow, "the map colours card cannot be narrowed below the two columns side by side");
            pCard->setMaximumWidth(narrow);
            qApp->processEvents();
            QCOMPARE(pMapColours->width(), twoPairs - 1);
        }
        p->groupBox_mapperColors->setMaximumWidth(QWIDGETSIZE_MAX);

        p->setTab(qsl("mainDisplay"));
        qApp->processEvents();
        const QList<std::tuple<QLabel*, QPushButton*, bool>> displayColours{{p->label_foreground_color, p->pushButton_foreground_color, false},
                                                                            {p->label_background_color, p->pushButton_background_color, true},
                                                                            {p->label_command_line_foreground_color, p->pushButton_command_line_foreground_color, false},
                                                                            {p->label_command_line_background_color, p->pushButton_command_line_background_color, false},
                                                                            {p->label_command_foreground_color, p->pushButton_command_foreground_color, false},
                                                                            {p->label_command_background_color, p->pushButton_command_background_color, false}};
        QList<std::pair<QLabel*, QWidget*>> displayRows;
        for (const auto& [pLabel, pChoose, seeThrough] : displayColours) {
            verifyColourRow(pChoose, seeThrough);
            if (QTest::currentTestFailed()) {
                return;
            }
            displayRows.append({pLabel, fieldOf(pChoose)->parentWidget()});
        }
        auto* pDisplayGrid = dynamic_cast<uiDesign::PairGridLayout*>(pDisplayColours->layout());
        const int displayTwoPairs = pDisplayGrid->sizeHint().width();
        // Two pairs to a row take what each column's own pairs need: Background's opacity box is the trailing column's
        // alone, and the leading column keeps no room for one
        int leadingLabel = 0;
        int leadingRow = 0;
        int trailingLabel = 0;
        int trailingRow = 0;
        for (qsizetype index = 0; index < displayRows.size(); ++index) {
            const auto& [pLabel, pRow] = displayRows.at(index);
            int& label = index % 2 ? trailingLabel : leadingLabel;
            int& row = index % 2 ? trailingRow : leadingRow;
            label = std::max(label, pLabel->sizeHint().width());
            row = std::max(row, pRow->sizeHint().width());
        }
        QVERIFY2(leadingRow < trailingRow, qPrintable(qsl("SETUP: the leading rows need %1px, no less than the trailing ones' %2px with the opacity box").arg(leadingRow).arg(trailingRow)));
        const QMargins displayMargins = pDisplayGrid->contentsMargins();
        const int gapAcross = pDisplayGrid->horizontalSpacing();
        QCOMPARE(displayTwoPairs, displayMargins.left() + leadingLabel + gapAcross + leadingRow + pDisplayGrid->pairSpacing() + trailingLabel + gapAcross + trailingRow + displayMargins.right());
        // Exactly the room two pairs need, as how much of the window that is follows the platform's font
        const int displayRoom = displayTwoPairs + dlgProfilePreferences::scmColourArrangementHysteresis;
        QVERIFY2(widthTo(pDisplayColours, displayRoom),
                 qPrintable(qsl("the display colours could not be given the %1px two pairs to a row need, and have %2px").arg(displayRoom).arg(pDisplayColours->width())));
        verifyColourGrid(displayRows, true);
        QGroupBox* pDisplayCard = p->groupBox_displayColors;
        pDisplayCard->setMaximumWidth(cardChrome(pDisplayCard, pDisplayColours) + displayTwoPairs - 1);
        qApp->processEvents();
        verifyColourGrid(displayRows, false);
        pDisplayCard->setMaximumWidth(QWIDGETSIZE_MAX);
    }

    // Tab goes down the map's leading column and then the trailing one, as they are read
    void test_tabGoesDownTheMapsLeadingColumnFirst()
    {
        QVERIFY2(openPreferences(), "the settings dialog never appeared");
        QList<QWidget*> fields;
        QStringList expected;
        for (const bool trailing : {false, true}) {
            for (const auto& [pLabel, pRow] : mapColumn(trailing)) {
                fields.append(pLabel->buddy());
                expected.append(pLabel->buddy()->objectName());
            }
        }
        if (QTest::currentTestFailed()) {
            return;
        }
        QStringList reached;
        QWidget* pStop = fields.first();
        for (int step = 0; step < 1000 && reached.size() < fields.size(); ++step, pStop = pStop->nextInFocusChain()) {
            if (fields.contains(pStop)) {
                reached.append(pStop->objectName());
            }
        }
        QCOMPARE(reached, expected);
    }

    // However narrow the window is taken, the map's colours never need more
    // than the card has: walked from the widest the window goes to the
    // narrowest, there they stand one under the other whole where the
    // interface's type leaves the two columns too little room side by side, and
    // side by side where it does not. The numbers go to the log, for when the
    // words change.
    void test_atTheNarrowestTheMapColoursStandAsTheirRoomAllows()
    {
        QVERIFY2(openPreferences(), "the settings dialog never appeared");
        auto* pMapColours = mpPreferences->findChild<QWidget*>(qsl("settingsMapColours"));
        auto* pGrid = dynamic_cast<uiDesign::PairGridLayout*>(pMapColours->layout());
        mpPreferences->resize(mpPreferences->sidebarWidths().fullyExpanded + 400, 760);
        qApp->processEvents();
        int narrowestColours = pMapColours->width();
        int narrowestWindow = mpPreferences->width();
        for (int width = mpPreferences->width(); width > mpPreferences->minimumWidth() - 8; width -= 8) {
            mpPreferences->resize(std::max(width, mpPreferences->minimumWidth()), 760);
            qApp->processEvents();
            qApp->processEvents();
            QVERIFY2(pMapColours->width() >= pGrid->minimumSize().width(),
                     qPrintable(qsl("in a %1px window the map's colours have %2px, less than the %3px one column needs")
                                        .arg(mpPreferences->width())
                                        .arg(pMapColours->width())
                                        .arg(pGrid->minimumSize().width())));
            if (pMapColours->width() < narrowestColours) {
                narrowestColours = pMapColours->width();
                narrowestWindow = mpPreferences->width();
            }
        }
        mpPreferences->resize(narrowestWindow, 760);
        qApp->processEvents();
        qApp->processEvents();
        QCOMPARE(pMapColours->width(), narrowestColours);
        const int sideBySide = pGrid->sizeHint().width();
        qInfo().noquote() << qsl("the two columns side by side need %1px and at the narrowest the card leaves them %2px").arg(sideBySide).arg(narrowestColours);
        verifyColourColumns(mapColumn(false), mapColumn(true), narrowestColours >= sideBySide);
    }

    // What the colour cards look like follows the width the window gives the
    // page and nothing else: not the page's scroll bar, which a card that wraps
    // can bring up and which then takes width that would keep it wrapped, nor
    // what the window was before. Each case sits nearer a breakpoint than the
    // scroll bar is wide.
    void test_theColourCardsLookTheSameWhateverTheScrollBarDoes_data()
    {
        QTest::addColumn<int>("which");
        QTest::newRow("map columns") << 0;
        QTest::newRow("display pairs") << 1;
        QTest::newRow("map preview") << 2;
    }

    void test_theColourCardsLookTheSameWhateverTheScrollBarDoes()
    {
        QFETCH(const int, which);
        QVERIFY2(openPreferences(), "the settings dialog never appeared");
        auto* p = mpPreferences;
        struct Breakpoint
        {
            QString page;
            QWidget* pWidget;
            std::function<int()> needed;
            std::function<bool()> arrangement;
            // Every one of these fits at the narrowest the window goes, the map's columns because the names fold
            // first, so a label of theirs is given more words, as a translation might, until the breakpoint is within
            // reach, though no more, or the window would be held wider than the breakpoint
            QLabel* pLengthened;
            QString moreWords;
        };
        auto* pMapColours = p->findChild<QWidget*>(qsl("settingsMapColours"));
        auto* pDisplayColours = p->findChild<QWidget*>(qsl("settingsDisplayColours"));
        auto* pMapTable = p->findChild<QWidget*>(qsl("settingsMapConsoleColours"));
        const QList<Breakpoint> breakpoints{{qsl("mapper"),
                                             pMapColours,
                                             [pMapColours]() {
                                                 return pMapColours->layout()->sizeHint().width();
                                             },
                                             [this]() {
                                                 return mapSideBySide();
                                             },
                                             p->label_mapInfoBg,
                                             qsl(" and more")},
                                            {qsl("mainDisplay"),
                                             pDisplayColours,
                                             [pDisplayColours]() {
                                                 return pDisplayColours->layout()->sizeHint().width();
                                             },
                                             [this]() {
                                                 return displayTwoPairsToARow();
                                             },
                                             p->label_command_line_background_color,
                                             qsl(" and more")},
                                            {qsl("mapper"),
                                             pMapTable,
                                             [p, pMapTable]() {
                                                 return p->findChild<QWidget*>(qsl("settingsMapConsoleColoursTable"))->sizeHint().width() + pMapTable->layout()->spacing() + 200;
                                             },
                                             [p]() {
                                                 return !p->findChild<QWidget*>(qsl("settingsMapColoursPreview"))->isHidden();
                                             },
                                             p->label_17,
                                             qsl(" and more and more")}};
        const Breakpoint& breakpoint = breakpoints.at(which);
        const int hysteresis = dlgProfilePreferences::scmColourArrangementHysteresis;
        // With the bar showing, a few pixels short of the breakpoint and a few past it with the hysteresis, each reached
        // from 20px on the other side, so what the card had before is not what it is to show
        const QList<int> fromBreakpoints{-6, hysteresis + 2};
        const auto otherSide = [](const int width, const int fromBreakpoint) {
            return fromBreakpoint < 0 ? width + 20 : width - 20;
        };
        const auto narrowestAskedFor = [&breakpoint, &fromBreakpoints, &otherSide]() {
            int narrowest = std::numeric_limits<int>::max();
            for (const int fromBreakpoint : fromBreakpoints) {
                const int width = breakpoint.needed() + fromBreakpoint;
                narrowest = std::min({narrowest, width, otherSide(width, fromBreakpoint)});
            }
            return narrowest;
        };

        p->setTab(breakpoint.page);
        qApp->processEvents();
        const QString priorWords = breakpoint.pLengthened->text();
        const auto restoreWords = qScopeGuard([&breakpoint, priorWords]() {
            breakpoint.pLengthened->setText(priorWords);
        });
        // Narrower type leaves the breakpoint further below what the narrowest window gives, and so takes more words
        int lengthenings = 0;
        bool withinReach = false;
        do {
            breakpoint.pLengthened->setText(breakpoint.pLengthened->text() + breakpoint.moreWords);
            qApp->processEvents();
            ++lengthenings;
            withinReach = widthTo(breakpoint.pWidget, narrowestAskedFor());
        } while (!withinReach && lengthenings < 12);
        if (!withinReach) {
            QSKIP(qPrintable(qsl("'%1' could not be taken to %2px, short of its breakpoint, however many words '%3' was given; it is %4px in a %5px window")
                                     .arg(breakpoint.pWidget->objectName())
                                     .arg(narrowestAskedFor())
                                     .arg(breakpoint.pLengthened->objectName())
                                     .arg(breakpoint.pWidget->width())
                                     .arg(p->width())));
        }

        QScrollArea* pPage = TestSettings::pageOf(p, breakpoint.page);
        for (const int fromBreakpoint : fromBreakpoints) {
            const int width = breakpoint.needed() + fromBreakpoint;
            QVERIFY2(widthTo(breakpoint.pWidget, otherSide(width, fromBreakpoint)),
                     qPrintable(qsl("SETUP: '%1' could not be taken to %2px on the other side of the breakpoint; it is %3px in a %4px window")
                                        .arg(breakpoint.pWidget->objectName())
                                        .arg(otherSide(width, fromBreakpoint))
                                        .arg(breakpoint.pWidget->width())
                                        .arg(p->width())));
            QVERIFY2(widthTo(breakpoint.pWidget, width), qPrintable(qsl("SETUP: '%1' could not be given %2px").arg(breakpoint.pWidget->objectName()).arg(width)));
            QVERIFY2(pPage->verticalScrollBar()->isVisible(), qPrintable(qsl("SETUP: the '%1' page is not scrolling").arg(breakpoint.page)));
            const bool expected = fromBreakpoint > 0;
            const QString where = qsl("'%1' at %2px from its breakpoint").arg(breakpoint.pWidget->objectName()).arg(fromBreakpoint);
            QVERIFY2(breakpoint.arrangement() == expected, qPrintable(qsl("%1 with the scroll bar showing").arg(where)));

            // The same window, the page taller than its contents or not
            const int scrolling = p->height();
            QVERIFY2(heightToFit(pPage), qPrintable(qsl("SETUP: the '%1' page still scrolls in a window %2px tall").arg(breakpoint.page).arg(p->height())));
            QCOMPARE(breakpoint.pWidget->width(), width);
            QVERIFY2(breakpoint.arrangement() == expected, qPrintable(qsl("%1 changed when the scroll bar went").arg(where)));
            p->resize(p->width(), scrolling);
            qApp->processEvents();
            qApp->processEvents();
            QVERIFY2(breakpoint.arrangement() == expected, qPrintable(qsl("%1 changed when the scroll bar came back").arg(where)));
            breakpoint.pWidget->parentWidget()->layout()->invalidate();
            qApp->processEvents();
            QVERIFY2(breakpoint.arrangement() == expected, qPrintable(qsl("%1 changed when it was laid out again").arg(where)));

            // ...and narrowed as far as the window goes and widened back to it
            const int window = p->width();
            p->resize(p->minimumWidth(), 760);
            qApp->processEvents();
            p->resize(window, 760);
            qApp->processEvents();
            qApp->processEvents();
            QCOMPARE(breakpoint.pWidget->width(), width);
            QVERIFY2(breakpoint.arrangement() == expected, qPrintable(qsl("%1 changed after the window was narrowed and widened back").arg(where)));
        }
    }

    // At the width a window with no size remembered opens at, both colour
    // cards are two pairs to a row beside their previews, and a preview given a
    // few pixels past its room shows, whether or not the page scrolls: the page
    // keeps the scroll bar's room either way. Each is taken up from one pair to
    // a row and no preview, as a card shown for the first time takes them.
    void test_theColourCardsTakeTheSameRoomWhetherOrNotThePageScrolls()
    {
        MudletApp::getQSettings()->setValue(qsl("settingsSidebarLabelsShown"), true);
        QVERIFY2(openPreferences(), "the settings dialog never appeared");
        auto* p = mpPreferences;
        const int opening = p->sidebarWidths().opening;
        const int hysteresis = dlgProfilePreferences::scmColourArrangementHysteresis;
        const QList<std::tuple<QString, QString, QGroupBox*>> cards{{qsl("mainDisplay"), qsl("settingsDisplay"), p->groupBox_displayColors},
                                                                    {qsl("mapper"), qsl("settingsMap"), p->groupBox_mapperColors}};
        for (const auto& [page, prefix, pCard] : cards) {
            p->setTab(page);
            p->resize(opening, 760);
            qApp->processEvents();
            qApp->processEvents();
            QVERIFY2(!TestSettings::sidebar(p)->property(uiDesign::scmProp_rail).toBool(), qPrintable(qsl("SETUP: the sidebar's names are folded in a %1px window").arg(p->width())));
            auto* pColours = p->findChild<QWidget*>(qsl("%1Colours").arg(prefix));
            auto* pTable = p->findChild<QWidget*>(qsl("%1ConsoleColoursTable").arg(prefix));
            auto* pPreview = p->findChild<QWidget*>(qsl("%1ColoursPreview").arg(prefix));
            QVERIFY2(pColours && pTable && pPreview, qPrintable(qsl("the '%1' page has no colour card with a preview").arg(page)));
            const QScrollArea* pPage = TestSettings::pageOf(p, page);
            const QScrollBar* pBar = pPage->verticalScrollBar();
            const auto twoPairs = [this, page]() {
                return page == qsl("mapper") ? mapSideBySide() : displayTwoPairsToARow();
            };
            const int opened = pColours->width();
            const int chrome = cardChrome(pCard, pColours);
            const int pairsNeed = pColours->layout()->sizeHint().width();
            const int previewNeeds = pTable->sizeHint().width() + pTable->parentWidget()->layout()->spacing() + 200;
            const int neither = std::min(pairsNeed, previewNeeds) - 1;
            const auto takeUpAt = [pCard, chrome, neither](const int cardMaximum) {
                pCard->setMaximumWidth(chrome + neither);
                qApp->processEvents();
                qApp->processEvents();
                pCard->setMaximumWidth(cardMaximum);
                qApp->processEvents();
                qApp->processEvents();
            };
            pCard->setMaximumWidth(chrome + neither);
            qApp->processEvents();
            qApp->processEvents();
            // One pair to a row is the card at its tallest, so a window that fits the page then fits it throughout
            QVERIFY2(heightToFit(pPage), qPrintable(qsl("SETUP: the '%1' page still scrolls in a window %2px tall").arg(page).arg(p->height())));
            const int fitting = p->height();
            qInfo().noquote() << qsl("'%1': %2px of colours in a %3px window, two pairs need %4px and the preview %5px, %6px for the scroll bar")
                                         .arg(page)
                                         .arg(opened)
                                         .arg(opening)
                                         .arg(pairsNeed + hysteresis)
                                         .arg(previewNeeds + hysteresis)
                                         .arg(pBar->sizeHint().width());

            for (const int height : {fitting, 760, fitting}) {
                p->resize(opening, height);
                qApp->processEvents();
                qApp->processEvents();
                const bool scrolls = height != fitting;
                const QString where = qsl("the '%1' page in a %2x%3px window, %4").arg(page).arg(opening).arg(height).arg(scrolls ? qsl("scrolling") : qsl("not scrolling"));

                takeUpAt(QWIDGETSIZE_MAX);
                QVERIFY2(pBar->isVisible() == scrolls, qPrintable(qsl("SETUP: %1 shows %2 scroll bar").arg(where, pBar->isVisible() ? qsl("a") : qsl("no"))));
                QCOMPARE(pColours->width(), opened);
                QVERIFY2(twoPairs(), qPrintable(qsl("%1: its %2px of colours are one pair to a row").arg(where).arg(opened)));
                QVERIFY2(!pPreview->isHidden(), qPrintable(qsl("%1: the preview is hidden beside %2px of colours").arg(where).arg(opened)));

                takeUpAt(chrome + previewNeeds + hysteresis);
                QVERIFY2(pBar->isVisible() == scrolls, qPrintable(qsl("SETUP: %1 shows %2 scroll bar").arg(where, pBar->isVisible() ? qsl("a") : qsl("no"))));
                QCOMPARE(pColours->width(), previewNeeds + hysteresis);
                QVERIFY2(!pPreview->isHidden(), qPrintable(qsl("%1: the preview is hidden beside %2px of colours, %3px past its room").arg(where).arg(pColours->width()).arg(hysteresis)));
            }
            pCard->setMaximumWidth(QWIDGETSIZE_MAX);
            qApp->processEvents();
        }
    }

    // The width a window with no size remembered opens at: what the names beside both colour cards two pairs to a row
    // need, past the usual 1060px where a wide font asks for it, though no wider than the screen
    void test_theOpeningWidthFollowsTheColourCardsUpToTheScreen()
    {
        QCOMPARE(dlgProfilePreferences::openingWidth(904, 1920), 904);
        QCOMPARE(dlgProfilePreferences::openingWidth(1140, 1920), 1140);
        QCOMPARE(dlgProfilePreferences::openingWidth(2400, 1920), 1920);
        // A screen narrower than the usual width, or none known, leaves the usual width as the most
        QCOMPARE(dlgProfilePreferences::openingWidth(1140, 800), 1060);
        QCOMPARE(dlgProfilePreferences::openingWidth(1140, 0), 1060);
        QCOMPARE(dlgProfilePreferences::openingWidth(0, 1920), 1060);
    }

    // A window with no size remembered opens wide enough for both cards' colours
    // to stand two pairs to a row beside the sidebar's names, and no wider than
    // that needs; one with a size remembered opens at that size, and the columns
    // follow it
    void test_theWindowOpensWithTheMapColoursSideBySide()
    {
        QSettings* pSettings = MudletApp::getQSettings();
        const QVariant priorGeometry = pSettings->value(qsl("profilePreferencesGeometry"));
        const auto restoreGeometry = qScopeGuard([pSettings, priorGeometry]() {
            if (priorGeometry.isValid()) {
                pSettings->setValue(qsl("profilePreferencesGeometry"), priorGeometry);
            } else {
                pSettings->remove(qsl("profilePreferencesGeometry"));
            }
        });
        const auto open = [this]() {
            mpPreferences = new dlgProfilePreferences(mudlet::self(), mpHost);
            mpPreferences->show();
            QVERIFY(QTest::qWaitForWindowExposed(mpPreferences));
            mpPreferences->setTab(qsl("mapper"));
            qApp->processEvents();
            qApp->processEvents();
        };

        pSettings->remove(qsl("profilePreferencesGeometry"));
        open();
        const int opened = mpPreferences->width();
        const int wanted = mpPreferences->sidebarWidths().opening;
        QVERIFY2(opened <= wanted, qPrintable(qsl("the window opened %1px wide, past the %2px the names and the colour cards need").arg(opened).arg(wanted)));
        QVERIFY2(!TestSettings::sidebar(mpPreferences)->property(uiDesign::scmProp_rail).toBool(), qPrintable(qsl("the window opened %1px wide with the sidebar's names folded").arg(opened)));
        QVERIFY2(mapSideBySide(), qPrintable(qsl("the window opened %1px wide with the map's colours one column under the other").arg(opened)));
        verifyColourColumns(mapColumn(false), mapColumn(true), true);
        if (QTest::currentTestFailed()) {
            return;
        }
        if (opened == wanted) {
            mpPreferences->setTab(qsl("mainDisplay"));
            qApp->processEvents();
            qApp->processEvents();
            QVERIFY2(displayTwoPairsToARow(), qPrintable(qsl("the window opened %1px wide with the display colours one pair a row").arg(opened)));
            mpPreferences->setTab(qsl("mapper"));
            qApp->processEvents();
        }

        // Remembered at the narrowest the window goes, which fits on the small screen an offscreen test has: the
        // window keeps it, and the columns are what that width gives them
        const int remembered = mpPreferences->minimumWidth();
        mpPreferences->resize(remembered, 760);
        qApp->processEvents();
        pSettings->setValue(qsl("profilePreferencesGeometry"), mpPreferences->saveGeometry());
        delete mpPreferences;
        mpPreferences = nullptr;
        open();
        QCOMPARE(mpPreferences->width(), remembered);
        auto* pMapColours = mpPreferences->findChild<QWidget*>(qsl("settingsMapColours"));
        const bool sideBySide = pMapColours->width() >= pMapColours->layout()->sizeHint().width() + dlgProfilePreferences::scmColourArrangementHysteresis;
        verifyColourColumns(mapColumn(false), mapColumn(true), sideBySide);
    }

    // Narrowed a few pixels at a time and widened again, the sidebar's names fold at the one width whichever page is
    // on show, so a click in the sidebar never folds them, and before a colour card drops to one pair a row: the other
    // way round, the card would stack beside the names and spread out again as they went
    void test_theNamesFoldAtOneWidthOnEveryPage()
    {
        MudletApp::getQSettings()->setValue(qsl("settingsSidebarLabelsShown"), true);
        int foldsBelow = 0;
        for (const QString& page : {qsl("general"), qsl("mapper"), qsl("mainDisplay")}) {
            QVERIFY2(openPreferences(page), "the settings dialog never appeared");
            const auto namesShown = [this]() {
                return !TestSettings::sidebar(mpPreferences)->property(uiDesign::scmProp_rail).toBool();
            };
            const bool mapper = page == qsl("mapper");
            const bool colourCard = mapper || page == qsl("mainDisplay");
            const auto twoPairs = [this, mapper]() {
                return mapper ? mapSideBySide() : displayTwoPairsToARow();
            };
            const int collapseBelow = mpPreferences->sidebarWidths().collapseBelow;
            if (!foldsBelow) {
                foldsBelow = collapseBelow;
            }
            QVERIFY2(collapseBelow == foldsBelow, qPrintable(qsl("the names fold below %1px on the %2 page and below %3px on the general page").arg(collapseBelow).arg(page).arg(foldsBelow)));

            // Down to the narrowest and back up, through the last width with the names and the first without
            QList<int> widths;
            for (int width = collapseBelow + 240; width >= mpPreferences->minimumWidth(); width -= 3) {
                widths.append(width);
                if (width == collapseBelow && width - 1 >= mpPreferences->minimumWidth()) {
                    widths.append(width - 1);
                }
            }
            const qsizetype narrowingSteps = widths.size();
            for (qsizetype index = narrowingSteps - 2; index >= 0; --index) {
                widths.append(widths.at(index));
            }
            bool hadTwo = true;
            int changedAt = 0;
            for (qsizetype index = 0; index < widths.size(); ++index) {
                const int width = widths.at(index);
                mpPreferences->resize(width, 760);
                qApp->processEvents();
                qApp->processEvents();
                QVERIFY2(namesShown() == (width >= foldsBelow),
                         qPrintable(qsl("at %1px the %2 page %3 the names, which fold below %4px").arg(width).arg(page, namesShown() ? qsl("shows") : qsl("folds")).arg(foldsBelow)));
                const auto* pShown = qobject_cast<QScrollArea*>(mpPreferences->mpStackedWidget_categories->currentWidget());
                QVERIFY2(pShown && pShown->horizontalScrollBar()->maximum() == 0, qPrintable(qsl("at %1px the %2 page scrolls sideways").arg(width).arg(page)));
                if (!colourCard) {
                    continue;
                }
                const bool two = twoPairs();
                if (index == 0) {
                    QVERIFY2(two, qPrintable(qsl("SETUP: at %1px the %2 page's colours are already one pair a row").arg(width).arg(page)));
                }
                QVERIFY2(!namesShown() || two, qPrintable(qsl("at %1px the %2 page shows the names beside its colours one pair a row").arg(width).arg(page)));
                // Each way, the colours change their arrangement once at most
                if (index == narrowingSteps) {
                    changedAt = 0;
                }
                if (two != hadTwo) {
                    QVERIFY2(!changedAt,
                             qPrintable(qsl("%1 to %2px, the %3 page's colours went back to %4 a row, after changing at %5px")
                                                .arg(index < narrowingSteps ? qsl("narrowed") : qsl("widened"))
                                                .arg(width)
                                                .arg(page, two ? qsl("two pairs") : qsl("one pair"))
                                                .arg(changedAt)));
                    changedAt = width;
                }
                hadTwo = two;
            }
            delete mpPreferences;
            mpPreferences = nullptr;
        }
    }

    // A width at the breakpoint keeps what it had: two columns side by side
    // are taken up a few pixels past the width they need and given up only
    // below it, so a window held right there cannot flip between them
    void test_aWidthAtTheBreakpointKeepsTheArrangementItHad()
    {
        QVERIFY2(openPreferences(), "the settings dialog never appeared");
        auto* pMapColours = mpPreferences->findChild<QWidget*>(qsl("settingsMapColours"));
        QGroupBox* pCard = mpPreferences->groupBox_mapperColors;
        const int needed = pMapColours->layout()->sizeHint().width();
        const int hysteresis = dlgProfilePreferences::scmColourArrangementHysteresis;
        const int chrome = cardChrome(pCard, pMapColours);
        for (const auto& [width, sideBySide] : {std::pair{needed - 1, false},
                                                std::pair{needed, false},
                                                std::pair{needed + hysteresis - 1, false},
                                                std::pair{needed + hysteresis, true},
                                                std::pair{needed, true},
                                                std::pair{needed - 1, false}}) {
            pCard->setMaximumWidth(chrome + width);
            qApp->processEvents();
            qApp->processEvents();
            QCOMPARE(pMapColours->width(), width);
            QVERIFY2(mapSideBySide() == sideBySide,
                     qPrintable(qsl("at %1px against the %2px needed the map's columns are %3").arg(width).arg(needed).arg(mapSideBySide() ? qsl("side by side") : qsl("one under the other"))));
        }
        pCard->setMaximumWidth(QWIDGETSIZE_MAX);
    }

    // The sixteen console colours under the divider of both cards: a heading
    // over each column, then a row for each of the eight names, its normal
    // colour under Normal and its light twin under Light. The light twin's own
    // label is gone from the card, and its field and button carry its name.
    void test_theConsoleColoursAreATableOfNormalAndLight()
    {
        QVERIFY2(openPreferences(qsl("mainDisplay")), "the settings dialog never appeared");
        auto* p = mpPreferences;
        struct Table
        {
            QString page;
            QString prefix;
            QList<std::tuple<QLabel*, QPushButton*, QLabel*, QPushButton*>> rows;
        };
        const QList<Table> tables{{qsl("mainDisplay"),
                                   qsl("settingsDisplay"),
                                   {{p->label_black, p->pushButton_black, p->label_lBlack, p->pushButton_lBlack},
                                    {p->label_red, p->pushButton_red, p->label_lRed, p->pushButton_lRed},
                                    {p->label_green, p->pushButton_green, p->label_lGreen, p->pushButton_lGreen},
                                    {p->label_yellow, p->pushButton_yellow, p->label_lYellow, p->pushButton_lYellow},
                                    {p->label_blue, p->pushButton_blue, p->label_lBlue, p->pushButton_lBlue},
                                    {p->label_magenta, p->pushButton_magenta, p->label_lMagenta, p->pushButton_lMagenta},
                                    {p->label_cyan, p->pushButton_cyan, p->label_lCyan, p->pushButton_lCyan},
                                    {p->label_white, p->pushButton_white, p->label_lWhite, p->pushButton_lWhite}}},
                                  {qsl("mapper"),
                                   qsl("settingsMap"),
                                   {{p->label_17, p->pushButton_black_2, p->label_49, p->pushButton_Lblack_2},
                                    {p->label_42, p->pushButton_red_2, p->label_50, p->pushButton_Lred_2},
                                    {p->label_43, p->pushButton_green_2, p->label_51, p->pushButton_Lgreen_2},
                                    {p->label_48, p->pushButton_yellow_2, p->label_52, p->pushButton_Lyellow_2},
                                    {p->label_44, p->pushButton_blue_2, p->label_53, p->pushButton_Lblue_2},
                                    {p->label_45, p->pushButton_magenta_2, p->label_54, p->pushButton_Lmagenta_2},
                                    {p->label_46, p->pushButton_cyan_2, p->label_55, p->pushButton_Lcyan_2},
                                    {p->label_47, p->pushButton_white_2, p->label_56, p->pushButton_Lwhite_2}}}};
        const QStringList names{qsl("Black"), qsl("Red"), qsl("Green"), qsl("Yellow"), qsl("Blue"), qsl("Magenta"), qsl("Cyan"), qsl("White")};
        for (const Table& table : tables) {
            p->setTab(table.page);
            qApp->processEvents();
            auto* pTable = p->findChild<QWidget*>(qsl("%1ConsoleColoursTable").arg(table.prefix));
            auto* pNormal = p->findChild<QLabel*>(qsl("%1ColoursNormal").arg(table.prefix));
            auto* pLight = p->findChild<QLabel*>(qsl("%1ColoursLight").arg(table.prefix));
            QVERIFY2(pTable && pNormal && pLight, qPrintable(qsl("the '%1' page has no table of console colours with its two headings").arg(table.page)));
            QCOMPARE(pNormal->text(), qsl("Normal"));
            QCOMPARE(pLight->text(), qsl("Light"));
            QVERIFY(pNormal->isVisible() && pLight->isVisible());
            const auto at = [pTable](const QWidget* pWidget) {
                return QRect(pWidget->mapTo(pTable, QPoint(0, 0)), pWidget->size());
            };
            QWidget* pRowAbove = pNormal;
            for (int row = 0; row < table.rows.size(); ++row) {
                const auto& [pName, pChoose, pLightName, pLightChoose] = table.rows.at(row);
                uiDesign::ColourValue* pField = fieldOf(pChoose);
                uiDesign::ColourValue* pLightField = fieldOf(pLightChoose);
                QVERIFY2(pField && pLightField, qPrintable(qsl("'%1' or '%2' has no field").arg(pChoose->objectName(), pLightChoose->objectName())));
                const QString where = qsl("%1, row %2").arg(table.page).arg(row);
                QVERIFY2(pName->isVisible() && pName->text().startsWith(names.at(row)), qPrintable(qsl("%1 is not named '%2' once: '%3'").arg(where, names.at(row), pName->text())));
                QVERIFY2(pLightName->isHidden(), qPrintable(qsl("%1: the light twin's own label '%2' is still on the card").arg(where, pLightName->text())));
                QCOMPARE(pName->buddy(), pField);
                for (QWidget* pPart : {static_cast<QWidget*>(pField), static_cast<QWidget*>(pChoose), static_cast<QWidget*>(pLightField), static_cast<QWidget*>(pLightChoose)}) {
                    QVERIFY2(pPart->isVisible() && qAbs(at(pPart).center().y() - at(pName).center().y()) <= 1,
                             qPrintable(qsl("%1: '%2' is not on the row of its name").arg(where, pPart->objectName())));
                    QCOMPARE(pPart->height(), uiDesign::scmInputHeight);
                }
                QVERIFY2(at(pName).top() > at(pRowAbove).bottom(), qPrintable(qsl("%1 is not under the row before it").arg(where)));
                pRowAbove = pName;
                QVERIFY2(at(pField).left() > at(pName).right() && at(pChoose).left() > at(pField).right(), qPrintable(qsl("%1: the name, the field and its button are out of order").arg(where)));
                QCOMPARE(at(pField).left(), at(pNormal).left());
                QCOMPARE(at(pLightField).left(), at(pLight).left());
                QVERIFY2(at(pLightField).left() > at(pChoose).right(), qPrintable(qsl("%1: the light colour does not stand after the normal one").arg(where)));
                // Named in full where the column heading cannot be heard
                const QString lightName = qsl("Light %1").arg(names.at(row).toLower());
                QCOMPARE(pLightField->accessibleName(), lightName);
                QCOMPARE(pLightChoose->accessibleName(), lightName);
                QCOMPARE(pLightChoose->toolTip(), qsl("Choose %1…").arg(lightName));
                QCOMPARE(pField->accessibleName(), names.at(row));
            }
        }
    }

    // The preview takes the room the table leaves, as tall as the table and
    // never taller, so the card is no taller for it; where too little is left
    // to show anything by, it goes rather than dropping under the table
    void test_theColourPreviewStandsBesideTheTableOrNotAtAll()
    {
        QVERIFY2(openPreferences(qsl("mainDisplay")), "the settings dialog never appeared");
        const QList<std::tuple<QString, QString, QGroupBox*>> cards{{qsl("mainDisplay"), qsl("settingsDisplay"), mpPreferences->groupBox_displayColors},
                                                                    {qsl("mapper"), qsl("settingsMap"), mpPreferences->groupBox_mapperColors}};
        for (const auto& [page, prefix, pCard] : cards) {
            mpPreferences->setTab(page);
            qApp->processEvents();
            auto* pBeside = mpPreferences->findChild<QWidget*>(qsl("%1ConsoleColours").arg(prefix));
            auto* pTable = mpPreferences->findChild<QWidget*>(qsl("%1ConsoleColoursTable").arg(prefix));
            auto* pPreview = mpPreferences->findChild<QWidget*>(qsl("%1ColoursPreview").arg(prefix));
            QVERIFY2(pBeside && pTable && pPreview, qPrintable(qsl("the '%1' page has no preview beside its console colours").arg(page)));
            QVERIFY2(pPreview->isVisible(), qPrintable(qsl("the '%1' preview is hidden in a %2px card").arg(page).arg(pCard->width())));
            QVERIFY2(!pPreview->accessibleName().isEmpty(), "the preview has no name for a screen reader");
            QCOMPARE(pPreview->geometry().top(), pTable->geometry().top());
            QVERIFY2(pPreview->height() <= pTable->height(), qPrintable(qsl("the '%1' preview is %2px tall beside a %3px table").arg(page).arg(pPreview->height()).arg(pTable->height())));
            QCOMPARE(pPreview->height(), pTable->height());
            QVERIFY(pPreview->geometry().left() > pTable->geometry().right());
            QCOMPARE(pPreview->geometry().right(), pBeside->width() - 1);
            QCOMPARE(pBeside->height(), pTable->height());

            // Narrowed to exactly the room a useful preview needs and then a pixel under it, and widened back: it
            // comes back a few pixels past that room, so a width right at it keeps what it had
            const int gap = pPreview->geometry().left() - pTable->geometry().right() - 1;
            const int room = pTable->sizeHint().width() + gap + 200;
            const int chrome = pCard->width() - pBeside->width();
            const int hysteresis = dlgProfilePreferences::scmColourArrangementHysteresis;
            for (const auto& [width, shown] :
                 {std::pair{room, true}, std::pair{room - 1, false}, std::pair{room, false}, std::pair{room + hysteresis - 1, false}, std::pair{room + hysteresis, true}}) {
                pCard->setMaximumWidth(chrome + width);
                qApp->processEvents();
                qApp->processEvents();
                QCOMPARE(pBeside->width(), width);
                QVERIFY2(pPreview->isVisible() == shown,
                         qPrintable(qsl("with %1px beside a %2px table the '%3' preview is %4")
                                            .arg(width - pTable->width() - gap)
                                            .arg(pTable->width())
                                            .arg(page, pPreview->isVisible() ? qsl("shown") : qsl("hidden"))));
                QCOMPARE(pBeside->height(), pTable->height());
            }
            pCard->setMaximumWidth(QWIDGETSIZE_MAX);
            qApp->processEvents();
        }
    }

    // A line field, a list, a number box and a colour row standing on one row
    // are one height, whichever page and card they are on. A row scrolled out of
    // the window is still laid out, so it counts.
    void test_everySingleLineControlIsAFieldsHeight()
    {
        QVERIFY2(openPreferences(), "the settings dialog never appeared");
        QStringList offHeight;
        walkSingleLineControls([this, &offHeight](const QString& page, const QWidget* pControl) {
            // The one held taller on purpose: it shows each map style as a picture taller than a field
            if (pControl == mpPreferences->comboBox_mapStyle) {
                if (pControl->height() <= uiDesign::scmInputHeight + mpPreferences->comboBox_mapStyle->iconSize().height() / 2) {
                    offHeight << qsl("the map style list is %1px tall, too short for its %2px pictures").arg(pControl->height()).arg(mpPreferences->comboBox_mapStyle->iconSize().height());
                }
                return;
            }
            if (pControl->height() != uiDesign::scmInputHeight) {
                offHeight << qsl("%1: %2 '%3' is %4px").arg(page, QString::fromLatin1(pControl->metaObject()->className()), pControl->objectName()).arg(pControl->height());
            }
        });
        if (QTest::currentTestFailed()) {
            return;
        }
        // One line each: a failure message is cut short long before a list this long ends
        for (const QString& control : std::as_const(offHeight)) {
            qWarning().noquote() << control;
        }
        QVERIFY2(offHeight.isEmpty(), qPrintable(qsl("%1 single-line controls are not a field's %2px - listed above").arg(offHeight.size()).arg(uiDesign::scmInputHeight)));
    }

    // A font whose line is taller than a field's takes every single-line
    // control up with it, so none clips its text and they still meet on a row
    void test_aLargerApplicationFontGrowsEverySingleLineControl()
    {
        const QFont priorFont = QApplication::font();
        QApplication::setFont(TestPixels::fontWithLineOfAtLeast(priorFont, scmLargerFontLine));
        auto restore = qScopeGuard([priorFont]() {
            QApplication::setFont(priorFont);
        });
        QVERIFY2(openPreferences(), "the settings dialog never appeared");
        verifySingleLineControlsFitTheirText();
    }

    // The same through a script's application stylesheet, whose font reaches a
    // widget only once it is polished, after the window first wrote its sheets
    void test_aStyleSheetFontGrowsEverySingleLineControl()
    {
        const QString priorSheet = qApp->styleSheet();
        mudlet::self()->setAppStyleSheet(qsl("QWidget { font-size: %1px; }").arg(pixelSizeTallerThanAField()));
        auto restore = qScopeGuard([priorSheet]() {
            mudlet::self()->setAppStyleSheet(priorSheet);
        });
        QVERIFY2(openPreferences(), "the settings dialog never appeared");
        verifySingleLineControlsFitTheirText();
    }

    // A profile's stylesheet is set on the dialog each time it is shown, so
    // its font arrives with the window already styled
    void test_aProfileStyleSheetFontGrowsEverySingleLineControlOfAnOpenWindow()
    {
        QVERIFY2(openPreferences(), "the settings dialog never appeared");
        mpPreferences->setStyleSheet(qsl("QWidget { font-size: %1px; }").arg(pixelSizeTallerThanAField()));
        QTRY_VERIFY2(uiDesign::inputHeight(mpPreferences->mpWidget_shell) > uiDesign::scmInputHeight && mpPreferences->lineEdit_logFileFolder->height() > uiDesign::scmInputHeight,
                     "the fields did not grow with the stylesheet's font");
        verifySingleLineControlsFitTheirText();
    }

    // A sheet aimed at the controls themselves leaves the window's font as it
    // was, so only the controls' own font can tell how tall they must be
    void test_aStyleSheetFontOnTheControlsAloneGrowsThemAll()
    {
        const QString priorSheet = qApp->styleSheet();
        mudlet::self()->setAppStyleSheet(qsl("QLineEdit, QComboBox, QAbstractSpinBox { font-size: %1px; }").arg(pixelSizeTallerThanAField()));
        auto restore = qScopeGuard([priorSheet]() {
            mudlet::self()->setAppStyleSheet(priorSheet);
        });
        QVERIFY2(openPreferences(), "the settings dialog never appeared");
        verifyControlsFitAFontOfTheirOwn();
    }

    void test_aProfileStyleSheetFontOnTheControlsAloneGrowsThemAllInAnOpenWindow()
    {
        QVERIFY2(openPreferences(), "the settings dialog never appeared");
        mpPreferences->setStyleSheet(qsl("QLineEdit, QComboBox, QAbstractSpinBox { font-size: %1px; }").arg(pixelSizeTallerThanAField()));
        verifyControlsFitAFontOfTheirOwn();
    }

    // A spin box's value starts as far into the box as a field's text does
    // into the field, where Qt's stylesheet style lays the box's editor over
    // the frame and the padding on the leading side. A box fitNumberBoxes()
    // looks after places its value itself and gets no leading inset.
    void test_aNumberBoxValueStartsWhereAFieldsTextDoes()
    {
        QVERIFY2(openPreferences(), "the settings dialog never appeared");
        QList<int> fieldStarts;
        QList<std::tuple<QString, QString, int>> boxStarts;
        QStringList misplaced;
        int fittedBoxes = 0;
        walkSingleLineControls([&fieldStarts, &boxStarts, &misplaced, &fittedBoxes](const QString& page, QWidget* pControl) {
            auto* pField = qobject_cast<QLineEdit*>(pControl);
            if (auto* pBox = qobject_cast<QSpinBox*>(pControl)) {
                QLineEdit* pEdit = pBox->findChild<QLineEdit*>(QString(), Qt::FindDirectChildrenOnly);
                if (!pEdit) {
                    return;
                }
                if (pBox->property("uiFittedNumberBox").toBool()) {
                    ++fittedBoxes;
                    if (pEdit->textMargins().left() != 0 || pEdit->textMargins().right() <= 0) {
                        misplaced << qsl("%1: the fitted '%2' has text margins of %3px and %4px, not its own trailing inset alone")
                                             .arg(page, pBox->objectName())
                                             .arg(pEdit->textMargins().left())
                                             .arg(pEdit->textMargins().right());
                    }
                } else if ((pBox->alignment() & Qt::AlignHorizontal_Mask) == Qt::AlignLeft) {
                    boxStarts.append({page, pBox->objectName(), textStart(pEdit, pBox)});
                }
            } else if (pField && !qobject_cast<uiDesign::ColourValue*>(pField) && pField->textMargins().isNull() && pField->actions().isEmpty()
                       && (pField->alignment() & Qt::AlignHorizontal_Mask) == Qt::AlignLeft) {
                fieldStarts << textStart(pField, pField);
            }
        });
        if (QTest::currentTestFailed()) {
            return;
        }
        QVERIFY2(!fieldStarts.isEmpty()
                         && std::all_of(fieldStarts.cbegin(),
                                        fieldStarts.cend(),
                                        [&fieldStarts](const int start) {
                                            return start == fieldStarts.constFirst();
                                        }),
                 "the plain fields do not all start their text at one place");
        QVERIFY2(boxStarts.size() >= 5, qPrintable(qsl("only %1 number boxes with a leading value were found").arg(boxStarts.size())));
        QVERIFY2(fittedBoxes >= 2, qPrintable(qsl("only %1 fitted number boxes were found").arg(fittedBoxes)));
        for (const auto& [page, box, start] : std::as_const(boxStarts)) {
            if (start != fieldStarts.constFirst()) {
                misplaced << qsl("%1: '%2' starts its value %3px in, where a field starts its text %4px in").arg(page, box).arg(start).arg(fieldStarts.constFirst());
            }
        }
        for (const QString& box : std::as_const(misplaced)) {
            qWarning().noquote() << box;
        }
        QVERIFY2(misplaced.isEmpty(), qPrintable(qsl("%1 number boxes do not place their value as a field places its text - listed above").arg(misplaced.size())));
    }

    // However far the window is narrowed, the page fits beside the sidebar or
    // its rail; walked from the widest the window goes to the narrowest
    void test_theMapperPageNeverScrollsSideways() { verifyPageNeverScrollsSideways(qsl("mapper")); }

    // The case the flow was made for: German at the 13pt macOS reads the
    // interface at, where the page was 1001px wide
    void test_theMapperPageFitsTheReadingColumnInGermanAt13pt()
    {
#if !defined(Q_OS_MACOS)
        QSKIP("the 13pt interface font this case measures is macOS's own; elsewhere the family falls back to one whose widths say nothing about it");
#endif
        verifyPageFitsTheReadingColumnInGermanAt13pt(qsl("mapper"));
    }

    // The log folder's row: its label, the path field and the two buttons on
    // one line while they fit, the last button under the label when not
    void test_aGeneralRowBreaksAfterTheLastControlThatFits()
    {
        QVERIFY2(openPreferences(qsl("general")), "the settings dialog never appeared");
        verifyRowBreaksAfterItsLastFit(mpPreferences->groupBox_logOptions,
                                       qsl("settingsGeneralRow_logFolder"),
                                       {mpPreferences->label_whereToLog, mpPreferences->lineEdit_logFileFolder, mpPreferences->pushButton_whereToLog, mpPreferences->pushButton_resetLogDir},
                                       mpPreferences->lineEdit_logFileFolder);
    }

    // The menu icons dropdown beside its label while both fit, under it once they do not, neither held to a width
    void test_theShowIconsOnMenusRowBreaksAfterTheLastControlThatFits()
    {
        QVERIFY2(openPreferences(qsl("general")), "the settings dialog never appeared");
        auto* pCard = mpPreferences->findChild<QGroupBox*>(qsl("card_systemIntegration"));
        QVERIFY2(pCard, "the General page has no System integration card");
        verifyRowBreaksAfterItsLastFit(pCard, qsl("settingsGeneralRow_showIconsOnMenus"), {mpPreferences->label_showIconsOnMenus, mpPreferences->comboBox_showIconsOnMenus});
    }

    void test_theSavingCheckBoxesStackWhole()
    {
        QVERIFY2(openPreferences(qsl("general")), "the settings dialog never appeared");
        verifyColumnsStackWhole(mpPreferences->groupBox_miscellaneous, qsl("settingsSavingChoices"), mpPreferences->mFORCE_SAVE_ON_EXIT, mpPreferences->mAlertOnNewData);
    }

    void test_theGeneralPageNeverScrollsSideways() { verifyPageNeverScrollsSideways(qsl("general")); }

    // 860px before its rows flowed
    void test_theGeneralPageFitsTheReadingColumnInGermanAt13pt()
    {
#if !defined(Q_OS_MACOS)
        QSKIP("the 13pt interface font this case measures is macOS's own; elsewhere the family falls back to one whose widths say nothing about it");
#endif
        verifyPageFitsTheReadingColumnInGermanAt13pt(qsl("general"));
    }

    // Where passwords are kept: the list beside its label while both fit, and
    // under it once they do not
    void test_aPrivacyRowBreaksAfterTheLastControlThatFits()
    {
        QVERIFY2(openPreferences(qsl("privacy")), "the settings dialog never appeared");
        auto* pCard = mpPreferences->findChild<QGroupBox*>(qsl("card_passwords"));
        QVERIFY2(pCard, "the Privacy page has no Passwords card");
        verifyRowBreaksAfterItsLastFit(pCard, qsl("settingsPrivacyRow_storePasswordsIn"), {mpPreferences->label_store_passwords_in, mpPreferences->comboBox_store_passwords_in});
    }

    // The certificate check boxes: a column of two and a column of one
    void test_theCertificateCheckBoxesAreColumnsThatStackWhole()
    {
        QVERIFY2(openPreferences(qsl("privacy")), "the settings dialog never appeared");
        auto* pLeading = mpPreferences->findChild<QWidget*>(qsl("settingsSslLeadingChoices"));
        auto* pTrailing = mpPreferences->findChild<QWidget*>(qsl("settingsSslTrailingChoices"));
        QVERIFY2(pLeading && pTrailing, "the secure connection card has no two columns of check boxes");
        QVERIFY2(mpPreferences->checkBox_self_signed->parentWidget() == pLeading && mpPreferences->checkBox_ignore_all->parentWidget() == pLeading
                         && mpPreferences->checkBox_expired->parentWidget() == pTrailing,
                 "the certificate check boxes are not in the columns they were in");
        verifyColumnsStackWhole(mpPreferences->groupBox_ssl, qsl("settingsSslChoices"), pLeading, pTrailing);
    }

    void test_thePrivacyPageNeverScrollsSideways() { verifyPageNeverScrollsSideways(qsl("privacy")); }

    // 798px before its rows flowed
    void test_thePrivacyPageFitsTheReadingColumnInGermanAt13pt()
    {
#if !defined(Q_OS_MACOS)
        QSKIP("the 13pt interface font this case measures is macOS's own; elsewhere the family falls back to one whose widths say nothing about it");
#endif
        verifyPageFitsTheReadingColumnInGermanAt13pt(qsl("privacy"));
    }

    // A box for a four-digit number used to run the width of the card on a wide
    // window. Every field on the Main display stays beside its label, in the
    // leading half of its card, and the fields stacked in one column share it;
    // right to left, all of that mirrored.
    void test_theMainDisplayFieldsStayBesideTheirLabelsOnAWideWindow()
    {
        for (const Qt::LayoutDirection direction : {Qt::LeftToRight, Qt::RightToLeft}) {
            QVERIFY2(openPreferences(qsl("mainDisplay")), "the settings dialog never appeared");
            mpPreferences->setLayoutDirection(direction);
            mpPreferences->resize(1900, 1000);
            qApp->processEvents();
            const bool rightToLeft = direction == Qt::RightToLeft;
            const auto onCard = [](const QWidget* pWidget) {
                const QWidget* pCard = pWidget;
                while (pCard && !qobject_cast<const QGroupBox*>(pCard)) {
                    pCard = pCard->parentWidget();
                }
                return std::pair{pCard, QRect(pWidget->mapTo(pCard, QPoint(0, 0)), pWidget->size())};
            };
            const QList<std::pair<QWidget*, QWidget*>> pairs{{mpPreferences->label_displayFont, mpPreferences->fontComboBox_displayFont},
                                                             {mpPreferences->label_displayFontSize, mpPreferences->spinBox_displayFontSize},
                                                             {mpPreferences->label_26, mpPreferences->topBorderHeight},
                                                             {mpPreferences->label_27, mpPreferences->bottomBorderHeight},
                                                             {mpPreferences->label_29, mpPreferences->leftBorderWidth},
                                                             {mpPreferences->label_28, mpPreferences->rightBorderWidth},
                                                             {mpPreferences->label_wrap_at_spinBox, mpPreferences->wrap_at_spinBox},
                                                             {mpPreferences->checkBox_undoServerWrap, mpPreferences->undo_server_wrap_width_spinBox},
                                                             {mpPreferences->label_console_buffer_size_spinBox, mpPreferences->console_buffer_size_spinBox},
                                                             {mpPreferences->label_controlCharacterHandling, mpPreferences->comboBox_controlCharacterHandling},
                                                             {mpPreferences->doubleclick_ignore_label, mpPreferences->doubleclick_ignore_lineedit}};
            for (const auto& [pLabel, pField] : pairs) {
                const auto [pCard, field] = onCard(pField);
                const QRect label = onCard(pLabel).second;
                QVERIFY2(pCard && pCard->width() > 1200, qPrintable(qsl("SETUP: '%1' is not on a wide card").arg(pField->objectName())));
                const bool leadingHalf = rightToLeft ? field.left() > pCard->width() / 2 : field.right() < pCard->width() / 2;
                QVERIFY2(leadingHalf,
                         qPrintable(qsl("'%1' reaches %2px across a %3px card").arg(pField->objectName()).arg(rightToLeft ? pCard->width() - field.left() : field.right()).arg(pCard->width())));
                const bool afterItsLabel = rightToLeft ? field.right() < label.left() : field.left() > label.right();
                QVERIFY2(afterItsLabel, qPrintable(qsl("'%1' is not on the trailing side of its label").arg(pField->objectName())));
                QVERIFY2(qAbs(field.center().y() - label.center().y()) <= 1, qPrintable(qsl("'%1' is not level with its label").arg(pField->objectName())));
            }
            // A column each: the wrapping boxes, the two border boxes stacked under each other, the display options' two fields
            for (const QList<QWidget*>& column : QList<QList<QWidget*>>{
                         {mpPreferences->wrap_at_spinBox, mpPreferences->indent_wrapped_spinBox, mpPreferences->hanging_indent_wrapped_spinBox, mpPreferences->undo_server_wrap_width_spinBox},
                         {mpPreferences->topBorderHeight, mpPreferences->leftBorderWidth},
                         {mpPreferences->bottomBorderHeight, mpPreferences->rightBorderWidth},
                         {mpPreferences->comboBox_controlCharacterHandling, mpPreferences->doubleclick_ignore_lineedit}}) {
                for (QWidget* pField : column) {
                    QCOMPARE(onCard(pField).second.left(), onCard(column.constFirst()).second.left());
                    QCOMPARE(pField->width(), column.constFirst()->width());
                }
            }
            delete mpPreferences;
            mpPreferences = nullptr;
        }
    }

    // 715px with the border boxes two pairs to a row however narrow the column
    void test_theMainDisplayPageFitsTheReadingColumnInGermanAt13pt()
    {
#if !defined(Q_OS_MACOS)
        QSKIP("the 13pt interface font this case measures is macOS's own; elsewhere the family falls back to one whose widths say nothing about it");
#endif
        verifyPageFitsTheReadingColumnInGermanAt13pt(qsl("mainDisplay"));
    }
};

#include "SettingsPageFlowTest.moc"
MUDLET_GROUPED_TEST_MAIN(SettingsPageFlowTest)
