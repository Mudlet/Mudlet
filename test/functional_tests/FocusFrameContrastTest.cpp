/***************************************************************************
 *   Copyright (C) 2026 by Morquin - morquin@morquin.dk                    *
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
 * Keyboard focus is a frame scmFocusBorderWidth wide in the focus colour: the accent walked until it reads at
 * scmQuietMinimumRatio on the page, the pane, a card and a field, since the platform's accent can be a pastel that
 * reads as no line at all. Guards the walk on its own, and the frame as the script editor's controls and a push
 * button draw it, in both appearances: its width, what it reads against, and that it moves nothing.
 *
 * Run with: ctest -R FocusFrameContrastTest -V
 */

#include <QAbstractButton>
#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QHash>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPalette>
#include <QPushButton>
#include <QRadioButton>
#include <QStyleOptionButton>
#include <QTreeWidget>
#include <QtTest/QtTest>
#include <functional>
#include <limits>
#include <memory>

#include "ChipRow.h"
#include "DarkTheme.h"
#include "Host.h"
#include "HostDialogs.h"
#include "PixelTestHelper.h"
#include "ProfileSessionTestHelper.h"
#include "ScriptUnit.h"
#include "TScript.h"
#include "dlgSourceEditorFindArea.h"
#include "dlgTriggerEditor.h"
#include "dlgTriggerPatternEdit.h"
#include "dlgTriggersMainArea.h"
#include "mudlet.h"
#include "uiDesign.h"

#include "GroupedTest.h"

class FocusFrameContrastTest : public QObject
{
    Q_OBJECT

private:
    // Along the middle of the frame's top edge, clear of its rounded corners
    struct Edge
    {
        QColor frame;
        QColor outside;
        QColor inside;
        int thickness = 0;
    };

    struct Look
    {
        QImage image;
        qreal ratio = 1.0;
        // In the window's logical coordinates
        QRect frame;
        QRect control;
        QRect neighbour;
    };

    // Summed over the three channels, as TestPixels::distance() measures; a frame's straight edge is drawn flat
    static constexpr int scmSameInk = 24;
    // A rounded frame's corner arc reaches further in than its straight edges
    static constexpr int scmCornerSkip = 6;
    // A row is cut to the panel's radius, whose frame's inner arc reaches further in than either cap on the default
    static constexpr int scmRowCornerSkip = uiDesign::scmRadiusPanel - uiDesign::scmFocusBorderWidth + 1;
    // A caret is a device pixel or two wide
    static constexpr int scmCaretWidth = 3;

    TestProfile::Session mSession;
    dlgTriggerEditor* mpEditor = nullptr;
    QTreeWidgetItem* mpTriggerItem = nullptr;
    QTreeWidgetItem* mpScriptItem = nullptr;
    std::unique_ptr<QWidget> mpButtonHost;
    QPushButton* mpButton = nullptr;
    QPalette mPaletteBefore;
    const QString mProfileName = qsl("FocusFrameContrast-Test-Profile");

    // macOS's light appearance answers white for both surfaces, with a pale accent
    static QPalette paleOnWhite(QPalette palette, const QColor& highlight)
    {
        palette.setColor(QPalette::Window, QColor(0xff, 0xff, 0xff));
        palette.setColor(QPalette::Base, QColor(0xff, 0xff, 0xff));
        palette.setColor(QPalette::WindowText, QColor(0x00, 0x00, 0x00));
        palette.setColor(QPalette::Highlight, highlight);
        return palette;
    }

    static QColor macLightAccent() { return QColor(0xa5, 0xcd, 0xff); }

    static QPalette darkPalette()
    {
        QPalette palette;
        DarkTheme theme;
        theme.polish(palette);
        return palette;
    }

    static QRect inWindow(const QWidget* pWidget, const QRect& local) { return QRect(pWidget->mapTo(pWidget->window(), local.topLeft()), local.size()); }

    static QRect inWindow(const QWidget* pWidget) { return inWindow(pWidget, pWidget->rect()); }

    static QRect toDevice(const QRect& logical, const qreal ratio)
    {
        return QRect(qRound(logical.x() * ratio), qRound(logical.y() * ratio), qRound(logical.width() * ratio), qRound(logical.height() * ratio));
    }

    static QString ratioText(const qreal ratio) { return QString::number(ratio, 'f', 2); }

    static QColor commonestOnRow(const QImage& image, const int y, const int left, const int right)
    {
        if (y < 0 || y >= image.height()) {
            return QColor();
        }
        QHash<QRgb, int> histogram;
        for (int x = std::max(0, left); x <= std::min(image.width() - 1, right); ++x) {
            ++histogram[image.pixel(x, y)];
        }
        QRgb commonest = 0;
        int seen = 0;
        for (auto entry = histogram.cbegin(); entry != histogram.cend(); ++entry) {
            if (entry.value() > seen) {
                seen = entry.value();
                commonest = entry.key();
            }
        }
        return seen ? QColor(commonest) : QColor();
    }

    static Edge edgeOf(const Look& look)
    {
        Edge edge;
        const QRect device = toDevice(look.frame, look.ratio);
        const int span = std::max(3, device.width() / 5);
        const int left = device.center().x() - span / 2;
        const int right = left + span - 1;
        edge.frame = commonestOnRow(look.image, device.top(), left, right);
        int rows = 0;
        for (int y = device.top(); y <= device.bottom() && TestPixels::distance(commonestOnRow(look.image, y, left, right), edge.frame) <= scmSameInk; ++y) {
            ++rows;
        }
        edge.thickness = qRound(rows / look.ratio);
        edge.outside = commonestOnRow(look.image, device.top() - 1, left, right);
        edge.inside = commonestOnRow(look.image, device.top() + rows, left, right);
        return edge;
    }

    // The pixels inside the frame that differ, by count and the box round them
    static QRect changedInside(const Look& rest, const Look& focused, int& count, const int cornerSkip)
    {
        count = 0;
        QRect changed;
        if (rest.image.size() != focused.image.size()) {
            count = -1;
            return changed;
        }
        const int inset = uiDesign::scmFocusBorderWidth;
        const QRect device = toDevice(focused.frame.adjusted(inset, inset, -inset, -inset), focused.ratio).intersected(focused.image.rect());
        const int corner = qRound((cornerSkip > 0 ? cornerSkip : std::min(scmCornerSkip, focused.frame.height() / 4)) * focused.ratio);
        for (int y = device.top(); y <= device.bottom(); ++y) {
            for (int x = device.left(); x <= device.right(); ++x) {
                const bool nearSide = x < device.left() + corner || x > device.right() - corner;
                const bool nearEnd = y < device.top() + corner || y > device.bottom() - corner;
                if (!(nearSide && nearEnd) && rest.image.pixel(x, y) != focused.image.pixel(x, y)) {
                    ++count;
                    changed |= QRect(x, y, 1, 1);
                }
            }
        }
        return changed;
    }

    // The box round what inside the frame is not the fill: where a glyph stands, whatever ink it is drawn in
    static QRect inkInside(const Look& look, const QColor& fill)
    {
        QRect ink;
        const int inset = uiDesign::scmFocusBorderWidth;
        const QRect device = toDevice(look.frame.adjusted(inset, inset, -inset, -inset), look.ratio).intersected(look.image.rect());
        const int corner = qRound(std::min(scmCornerSkip, look.frame.height() / 4) * look.ratio);
        for (int y = device.top(); y <= device.bottom(); ++y) {
            for (int x = device.left(); x <= device.right(); ++x) {
                const bool nearSide = x < device.left() + corner || x > device.right() - corner;
                const bool nearEnd = y < device.top() + corner || y > device.bottom() - corner;
                if (!(nearSide && nearEnd) && look.image.pixelColor(x, y) != fill) {
                    ink |= QRect(x, y, 1, 1);
                }
            }
        }
        return ink;
    }

    static bool focusedOn(const QWidget* pWidget)
    {
        const QWidget* pFocus = QApplication::focusWidget();
        return pFocus && (pFocus == pWidget || pWidget->hasFocus());
    }

    static bool aControl(const QWidget* pWidget)
    {
        return qobject_cast<const QAbstractButton*>(pWidget) || qobject_cast<const QLineEdit*>(pWidget) || qobject_cast<const QComboBox*>(pWidget) || qobject_cast<const QLabel*>(pWidget)
               || pWidget->objectName() == qsl("editorChip");
    }

    // The nearest control to the right on the same row, else the nearest below: the one a wider box would push
    static QWidget* neighbourOf(QWidget* pWidget)
    {
        QWidget* pWindow = pWidget->window();
        const QRect at = inWindow(pWidget);
        QWidget* pRight = nullptr;
        QWidget* pBelow = nullptr;
        int rightGap = std::numeric_limits<int>::max();
        int belowGap = std::numeric_limits<int>::max();
        for (QWidget* pOther : pWindow->findChildren<QWidget*>()) {
            if (pOther == pWidget || !pOther->isVisible() || pWidget->isAncestorOf(pOther) || pOther->isAncestorOf(pWidget) || !aControl(pOther) || qobject_cast<QComboBox*>(pOther->parentWidget())) {
                continue;
            }
            const QRect other = inWindow(pOther);
            if (other.isEmpty()) {
                continue;
            }
            if (other.left() > at.right() && other.top() < at.bottom() && other.bottom() > at.top() && other.left() - at.right() < rightGap) {
                rightGap = other.left() - at.right();
                pRight = pOther;
            }
            if (other.top() > at.bottom() && other.left() < at.right() && other.right() > at.left() && other.top() - at.bottom() < belowGap) {
                belowGap = other.top() - at.bottom();
                pBelow = pOther;
            }
        }
        return pRight ? pRight : pBelow;
    }

    static QRect indicatorOf(QCheckBox* pBox)
    {
        QStyleOptionButton option;
        option.initFrom(pBox);
        option.state |= pBox->isChecked() ? QStyle::State_On : QStyle::State_Off;
        return inWindow(pBox, pBox->style()->subElementRect(QStyle::SE_CheckBoxIndicator, &option, pBox));
    }

    static std::function<QRect()> wholeOf(QWidget* pWidget)
    {
        return [pWidget]() {
            return inWindow(pWidget);
        };
    }

    static std::function<QRect()> rowOf(QTreeWidget* pTree, QTreeWidgetItem* pItem)
    {
        return [pTree, pItem]() {
            return inWindow(pTree->viewport(), pTree->visualItemRect(pItem));
        };
    }

    // Along the middle of the row's top edge, where the frame's top stands
    static QColor topEdgeOf(QTreeWidget* pTree, QTreeWidgetItem* pItem)
    {
        TestPixels::settle();
        const QRect row = pTree->visualItemRect(pItem);
        return TestPixels::sampled(pTree->viewport()->grab().toImage(), QPoint(row.center().x(), row.top()));
    }

    void searchFor(const QString& term)
    {
        mpEditor->comboBox_searchTerms->clear();
        mpEditor->comboBox_searchTerms->addItem(term);
        mpEditor->slot_searchMudletItems(0);
        TestPixels::settle();
    }

    void clearSearch()
    {
        mpEditor->comboBox_searchTerms->clear();
        mpEditor->setSearchResultsShown(false);
        TestPixels::settle();
    }

    static Look lookAt(QWidget* pControl, const std::function<QRect()>& frameOf, const QWidget* pNeighbour)
    {
        TestPixels::settle();
        Look look;
        const QPixmap pixmap = pControl->window()->grab();
        look.ratio = pixmap.devicePixelRatio();
        look.image = pixmap.toImage().convertToFormat(QImage::Format_ARGB32);
        look.frame = frameOf();
        look.control = inWindow(pControl);
        look.neighbour = pNeighbour ? inWindow(pNeighbour) : QRect();
        return look;
    }

    // Sent while the control holds the focus, so a focused box that differs from the resting one is measured into
    // the layout rather than hidden behind a size hint cached at rest
    static void restyleInPlace(QWidget* pControl)
    {
        QEvent styleChange(QEvent::StyleChange);
        QCoreApplication::sendEvent(pControl, &styleChange);
        pControl->updateGeometry();
        TestPixels::settle();
    }

    static void moveFocusAway()
    {
        if (QWidget* pFocus = QApplication::focusWidget()) {
            pFocus->clearFocus();
        }
        TestPixels::settle();
    }

    // What one control draws for the focus, measured against its resting look; inside is what the frame's inner edge
    // reads against. Every failure is added to failures, so a run shows them all at once.
    Edge checkFrame(QStringList& failures,
                    const QString& name,
                    QWidget* pControl,
                    const std::function<QRect()>& frameOf,
                    const uiDesign::ThemeTokens& tokens,
                    const bool readInside = true,
                    const int cornerSkip = 0)
    {
        if (!pControl || !pControl->isVisible()) {
            failures << qsl("SETUP: %1 is not on show").arg(name);
            return {};
        }
        QWidget* pWindow = pControl->window();
        pWindow->activateWindow();
        if (!QTest::qWaitForWindowActive(pWindow)) {
            failures << qsl("SETUP: the window holding %1 could not be made active, so nothing in it takes the focus").arg(name);
            return {};
        }
        const QWidget* pNeighbour = neighbourOf(pControl);
        moveFocusAway();
        const Look rest = lookAt(pControl, frameOf, pNeighbour);
        pControl->setFocus(Qt::TabFocusReason);
        if (!QTest::qWaitFor(
                    [pControl]() {
                        return focusedOn(pControl);
                    },
                    2000)) {
            failures << qsl("SETUP: %1 did not take the focus").arg(name);
            return {};
        }
        // Tab selects a field's words, which would hide whether they moved
        if (auto* pLine = qobject_cast<QLineEdit*>(pControl)) {
            pLine->deselect();
        }
        restyleInPlace(pControl);
        const Look focused = lookAt(pControl, frameOf, pNeighbour);
        moveFocusAway();

        const Edge edge = edgeOf(focused);
        const qreal outside = uiDesign::contrastRatio(edge.frame, edge.outside);
        const qreal inside = uiDesign::contrastRatio(edge.frame, edge.inside);
        qInfo().noquote() << qsl("  %1: frame %2, %3px, %4:1 on %5 outside and %6:1 on %7 inside")
                                     .arg(name, edge.frame.name(), QString::number(edge.thickness), ratioText(outside), edge.outside.name(), ratioText(inside), edge.inside.name());
        if (TestPixels::distance(edge.frame, tokens.focus) > scmSameInk) {
            failures << qsl("%1's focused frame is %2, not the focus colour %3").arg(name, edge.frame.name(), tokens.focus.name());
        }
        // Wider than the hairline it takes the place of: an unticked mark's outline stands within a few levels of the
        // focus colour, so it is the width that sets a focused mark apart
        if (edge.thickness != uiDesign::scmFocusBorderWidth || edge.thickness <= uiDesign::scmInputBorderWidth) {
            failures << qsl("%1's focused frame is %2px thick: the focus frame is %3px, and has to be wider than the %4px hairline")
                                .arg(name, QString::number(edge.thickness), QString::number(uiDesign::scmFocusBorderWidth), QString::number(uiDesign::scmInputBorderWidth));
        }
        if (outside < uiDesign::scmQuietMinimumRatio) {
            failures << qsl("%1's focused frame %2 reads at %3:1 on %4 round it").arg(name, edge.frame.name(), ratioText(outside), edge.outside.name());
        }
        if (readInside && inside < uiDesign::scmQuietMinimumRatio) {
            failures << qsl("%1's focused frame %2 reads at %3:1 on %4 inside it").arg(name, edge.frame.name(), ratioText(inside), edge.inside.name());
        }
        if (focused.control != rest.control) {
            failures << qsl("%1 moved from %2 to %3 with the focus").arg(name, TestPixels::describe(rest.control), TestPixels::describe(focused.control));
        }
        if (focused.frame != rest.frame) {
            failures << qsl("%1's frame moved from %2 to %3 with the focus").arg(name, TestPixels::describe(rest.frame), TestPixels::describe(focused.frame));
        }
        if (focused.neighbour != rest.neighbour) {
            failures << qsl("the control beside %1 moved from %2 to %3 with the focus").arg(name, TestPixels::describe(rest.neighbour), TestPixels::describe(focused.neighbour));
        }
        int changed = 0;
        const QRect where = changedInside(rest, focused, changed, cornerSkip);
        // A field shows its caret inside the frame, and nothing else may change there
        const bool caretOnly = qobject_cast<QLineEdit*>(pControl) && where.width() <= qRound(scmCaretWidth * focused.ratio);
        // A glyph button draws its glyph in accentText with the focus, as a toolbar does, but may not move it
        const auto* pButton = qobject_cast<QPushButton*>(pControl);
        const bool glyphReinkedInPlace = pButton && pButton->text().isEmpty() && !pButton->icon().isNull() && inkInside(rest, edge.inside) == inkInside(focused, edge.inside);
        if (changed != 0 && !caretOnly && !glyphReinkedInPlace) {
            failures << qsl("%1 changed %2 pixel(s) inside its frame with the focus, in %3").arg(name, QString::number(changed), TestPixels::describe(where));
        }
        return edge;
    }

    void showTheTrigger()
    {
        mpEditor->slot_showTriggers();
        mpEditor->treeWidget_triggers->setCurrentItem(mpTriggerItem);
        mpEditor->slot_triggerSelected(mpTriggerItem);
        mpEditor->setTriggerOptionsShown(true);
        TestPixels::settle();
    }

    void showTheScript()
    {
        mpEditor->slot_showScripts();
        mpEditor->treeWidget_scripts->setCurrentItem(mpScriptItem);
        mpEditor->slot_scriptsSelected(mpScriptItem);
        TestPixels::settle();
    }

    void restyleTheButtonHost()
    {
        const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
        mpButtonHost->setStyleSheet(qsl("#focusFrameHost { background-color: %1; }").arg(tokens.page.name()) + uiDesign::buttonStyleSheet(tokens, uiDesign::scmInputContentHeight));
        TestPixels::settle();
    }

private slots:
    void initTestCase()
    {
        if (TestProfile::Session::configCannotBeRedirected()) {
            QSKIP(TestProfile::Session::configCannotBeRedirectedReason());
        }
        mPaletteBefore = QApplication::palette();
        // A steady caret, so a focused field differs from its resting grab the same way every run
        QApplication::setCursorFlashTime(0);
        QVERIFY2(mSession.start(mProfileName), qPrintable(mSession.why()));
        Host* pHost = mSession.host();

        mudlet::self()->slot_showTriggerDialog();
        QCoreApplication::processEvents();
        mpEditor = HostDialogs::of(pHost).mpEditorDialog;
        QVERIFY2(mpEditor, "the editor was not created");
        mpEditor->resize(1100, 800);

        mpEditor->slot_showScripts();
        mpEditor->addScript(false);
        QCoreApplication::processEvents();
        mpScriptItem = mpEditor->mpCurrentScriptItem;
        QVERIFY2(mpScriptItem, "addScript() left no current script");
        TScript* pScript = pHost->getScriptUnit()->getScript(mpScriptItem->data(0, Qt::UserRole).toInt());
        QVERIFY2(pScript, "the new script is not in the script unit");
        pScript->setEventHandlerList({qsl("MyEvent"), qsl("sysConnectionEvent")});
        mpEditor->slot_scriptsSelected(mpScriptItem);

        mpEditor->slot_showTriggers();
        mpEditor->addTrigger(false);
        QCoreApplication::processEvents();
        mpTriggerItem = mpEditor->mpCurrentTriggerItem;
        QVERIFY2(mpTriggerItem, "addTrigger() left no current trigger");
        mpEditor->mpTriggersMainArea->lineEdit_trigger_name->setText(qsl("focus frame"));
        mpEditor->showPatternItems(2);
        mpEditor->mTriggerPatternEdit.at(0)->singleLineTextEdit_pattern->setPlainText(qsl("You see"));
        mpEditor->mTriggerPatternEdit.at(1)->singleLineTextEdit_pattern->setPlainText(qsl("You hear"));
        mpEditor->slot_saveEdits();
        mpEditor->show();
        QVERIFY(QTest::qWaitForWindowExposed(mpEditor));
        showTheTrigger();

        mpButtonHost = std::make_unique<QWidget>();
        mpButtonHost->setObjectName(qsl("focusFrameHost"));
        mpButtonHost->setAttribute(Qt::WA_StyledBackground, true);
        auto* pLayout = new QHBoxLayout(mpButtonHost.get());
        pLayout->setContentsMargins(24, 24, 24, 24);
        mpButton = new QPushButton(qsl("Cancel"), mpButtonHost.get());
        pLayout->addWidget(mpButton);
        pLayout->addWidget(new QPushButton(qsl("Apply"), mpButtonHost.get()));
        restyleTheButtonHost();
        mpButtonHost->show();
        QVERIFY(QTest::qWaitForWindowExposed(mpButtonHost.get()));
    }

    void cleanupTestCase()
    {
        mpButtonHost.reset();
        QApplication::setPalette(mPaletteBefore);
        if (mudlet::self()) {
            mudlet::self()->setAppearance(enums::Appearance::systemSetting);
        }
        mpEditor = nullptr;
        mSession.stop();
    }

    void test_theFocusColourReadsOnEverySurface_data()
    {
        QTest::addColumn<QPalette>("palette");
        QTest::newRow("macOS light, pale blue") << paleOnWhite(QPalette(), macLightAccent());
        QTest::newRow("pale yellow") << paleOnWhite(QPalette(), QColor(0xff, 0xf3, 0xa0));
        QTest::newRow("pale pink") << paleOnWhite(QPalette(), QColor(0xff, 0xc8, 0xdc));
        QTest::newRow("dark") << darkPalette();
    }

    void test_theFocusColourReadsOnEverySurface()
    {
        QFETCH(QPalette, palette);
        const uiDesign::ThemeTokens tokens = uiDesign::themeTokens(palette);
        const QList<std::pair<QString, QColor>> surfaces{{qsl("page"), tokens.page}, {qsl("pane"), tokens.pane}, {qsl("card"), tokens.card}, {qsl("field"), tokens.field}};
        QStringList read;
        QStringList failures;
        bool theAccentFallsShort = false;
        for (const auto& [name, surface] : surfaces) {
            const qreal focus = uiDesign::contrastRatio(tokens.focus, surface);
            const qreal accent = uiDesign::contrastRatio(tokens.accent, surface);
            theAccentFallsShort = theAccentFallsShort || accent < uiDesign::scmQuietMinimumRatio;
            read << qsl("%1 %2 %3:1 (accent %4:1)").arg(name, surface.name(), ratioText(focus), ratioText(accent));
            if (focus < uiDesign::scmQuietMinimumRatio) {
                failures << qsl("the focus colour %1 reads at %2:1 on the %3 %4").arg(tokens.focus.name(), ratioText(focus), name, surface.name());
            }
        }
        qInfo().noquote() << qsl("  accent %1, focus %2: %3").arg(tokens.accent.name(), tokens.focus.name(), read.join(qsl(", ")));
        QVERIFY2(theAccentFallsShort, qPrintable(qsl("SETUP: the accent %1 already reads on every surface, so nothing here needs the walk").arg(tokens.accent.name())));
        QVERIFY2(failures.isEmpty(), qPrintable(failures.join(qsl("; "))));
    }

    void test_aFocusedControlShowsAFrameThatReads_data()
    {
        QTest::addColumn<bool>("dark");
        // Dark first: the pale palette is set on the application, and later appearance switches read that one
        QTest::newRow("dark") << true;
        QTest::newRow("light, pale accent") << false;
    }

    void test_aFocusedControlShowsAFrameThatReads()
    {
        QFETCH(bool, dark);
        if (dark) {
            TestPixels::setAppearanceAndWait(enums::Appearance::dark, mpEditor);
        } else {
            TestPixels::setAppearanceAndWait(enums::Appearance::light, mpEditor);
            // Offscreen the light palette's own accent is already deep; macOS's pale one is the one that needs the walk
            QApplication::setPalette(paleOnWhite(QApplication::palette(), macLightAccent()));
            TestPixels::settle();
        }
        const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
        QCOMPARE(tokens.darkPage, dark);
        QVERIFY2(uiDesign::contrastRatio(tokens.accent, tokens.card) < uiDesign::scmQuietMinimumRatio,
                 qPrintable(qsl("SETUP: the accent %1 already reads on a card, so a frame in it would pass too").arg(tokens.accent.name())));
        restyleTheButtonHost();
        showTheTrigger();

        QStringList failures;
        dlgTriggersMainArea* pForm = mpEditor->mpTriggersMainArea;
        checkFrame(failures, qsl("the trigger's name field"), pForm->lineEdit_trigger_name, wholeOf(pForm->lineEdit_trigger_name), tokens);
        QComboBox* pType = mpEditor->mTriggerPatternEdit.at(0)->comboBox_patternType;
        checkFrame(failures, qsl("a pattern's type list"), pType, wholeOf(pType), tokens);

        QCheckBox* pBox = pForm->checkBox_perlSlashGOption;
        const bool wasChecked = pBox->isChecked();
        const auto indicator = [pBox]() {
            return indicatorOf(pBox);
        };
        pBox->setChecked(false);
        checkFrame(failures, qsl("an unticked check box"), pBox, indicator, tokens);
        pBox->setChecked(true);
        checkFrame(failures, qsl("a ticked check box"), pBox, indicator, tokens);
        pBox->setChecked(wasChecked);

        QRadioButton* pChosen = mpEditor->mpRadioButton_matchAny->isChecked() ? mpEditor->mpRadioButton_matchAny : mpEditor->mpRadioButton_matchAll;
        QRadioButton* pOther = pChosen == mpEditor->mpRadioButton_matchAny ? mpEditor->mpRadioButton_matchAll : mpEditor->mpRadioButton_matchAny;
        QVERIFY2(pChosen->isEnabled(), "SETUP: the matching mode's segments are switched off, so neither takes the focus");
        checkFrame(failures, qsl("the chosen matching mode segment"), pChosen, wholeOf(pChosen), tokens);
        checkFrame(failures, qsl("the other matching mode segment"), pOther, wholeOf(pOther), tokens);

        // The face inside a button is none of the four surfaces the focus colour is walked against
        checkFrame(failures, qsl("a push button"), mpButton, wholeOf(mpButton), tokens, false);
        // Nor is a chosen row's wash
        checkFrame(failures, qsl("the trigger tree's chosen row"), mpEditor->treeWidget_triggers, rowOf(mpEditor->treeWidget_triggers, mpTriggerItem), tokens, false, scmRowCornerSkip);

        showTheScript();
        QWidget* pChip = mpEditor->mpChipRow_scriptEvents && mpEditor->mpChipRow_scriptEvents->count() > 0 ? mpEditor->mpChipRow_scriptEvents->chipAt(0) : nullptr;
        checkFrame(failures, qsl("an event chip"), pChip, pChip ? wholeOf(pChip) : std::function<QRect()>(), tokens);
        mpEditor->slot_openSourceFind();
        TestPixels::settle();
        dlgSourceEditorFindArea* pFindBar = mpEditor->mpSourceEditorFindArea;
        checkFrame(failures, qsl("the find bar's field"), pFindBar->lineEdit_findText, wholeOf(pFindBar->lineEdit_findText), tokens);
        checkFrame(failures, qsl("a find bar button"), pFindBar->pushButton_findNext, wholeOf(pFindBar->pushButton_findNext), tokens);
        mpEditor->slot_closeSourceFind();
        showTheTrigger();

        searchFor(qsl("focus frame"));
        QTreeWidget* pResults = mpEditor->treeWidget_searchResults;
        if (QTreeWidgetItem* pHeading = pResults->topLevelItem(0)) {
            // Current but not chosen, so what is inside the frame is the pane
            pResults->selectionModel()->setCurrentIndex(pResults->model()->index(0, 0), QItemSelectionModel::NoUpdate);
            checkFrame(failures, qsl("a search result's row"), pResults, rowOf(pResults, pHeading), tokens, true, scmRowCornerSkip);
        } else {
            failures << qsl("SETUP: searching for the trigger's name found nothing");
        }
        clearSearch();
        showTheTrigger();

        for (const QString& failure : std::as_const(failures)) {
            qWarning().noquote() << failure;
        }
        QVERIFY2(failures.isEmpty(), qPrintable(qsl("%1 thing(s) wrong with a focused control's frame - listed above").arg(QString::number(failures.size()))));

        if (!dark) {
            QApplication::setPalette(mPaletteBefore);
            TestPixels::settle();
        }
    }

    // A click gives the tree the keyboard too, but leaves no frame behind; a key pressed in it brings the frame back
    void test_aClickedRowShowsNoFrameUntilAKeyIsPressed()
    {
        TestPixels::setAppearanceAndWait(enums::Appearance::dark, mpEditor);
        const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
        showTheTrigger();
        QTreeWidget* pTree = mpEditor->treeWidget_triggers;
        mpEditor->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(mpEditor));
        // Showing the view hands the tree the keyboard, and a widget already holding it is sent no FocusIn
        moveFocusAway();
        const QColor inkBefore = pTree->palette().color(QPalette::Text);
        const QColor chosenInkBefore = pTree->palette().color(QPalette::HighlightedText);

        pTree->setFocus(Qt::TabFocusReason);
        QVERIFY(QTest::qWaitFor(
                [pTree]() {
                    return pTree->hasFocus();
                },
                2000));
        const QColor tabbed = topEdgeOf(pTree, mpTriggerItem);
        moveFocusAway();
        // As the editor's own code hands a tree the keyboard after a click on the sidebar
        pTree->setFocus(Qt::OtherFocusReason);
        QVERIFY2(pTree->hasFocus(), "SETUP: the trigger tree did not take the keyboard handed to it from code");
        const QColor handed = topEdgeOf(pTree, mpTriggerItem);
        // The frame back on before the click, or the click would have nothing to take away
        moveFocusAway();
        pTree->setFocus(Qt::TabFocusReason);
        moveFocusAway();

        QTest::mouseClick(pTree->viewport(), Qt::LeftButton, Qt::NoModifier, pTree->visualItemRect(mpTriggerItem).center());
        QVERIFY2(QTest::qWaitFor(
                         [pTree]() {
                             return pTree->hasFocus();
                         },
                         2000),
                 "SETUP: a click on the trigger's row did not give the tree the focus");
        QCOMPARE(pTree->currentItem(), mpTriggerItem);
        const QColor clicked = topEdgeOf(pTree, mpTriggerItem);

        QTest::keyClick(pTree, Qt::Key_End);
        QTreeWidgetItem* pCurrent = pTree->currentItem();
        QVERIFY2(pCurrent, "SETUP: End left the trigger tree with no current row");
        const QColor keyed = topEdgeOf(pTree, pCurrent);
        // The usual way back to the mouse: the tree keeps the keyboard, so no focus change says so
        QTest::mouseClick(pTree->viewport(), Qt::LeftButton, Qt::NoModifier, pTree->visualItemRect(pCurrent).center());
        const QColor clickedAfterKeys = topEdgeOf(pTree, pCurrent);
        const QColor inkAfter = pTree->palette().color(QPalette::Text);
        const QColor chosenInkAfter = pTree->palette().color(QPalette::HighlightedText);
        // Not the keyboard taking over from a click: on X11 and Wayland the Windows key is a key of its own
        QTest::keyClick(pTree, Qt::Key_Super_L);
        const QColor afterSuper = topEdgeOf(pTree, pCurrent);
        // Taken as a shortcut before any key press reaches the tree, handing it the keyboard it already has
        QTest::keyClick(pTree, Qt::Key_1, Qt::ControlModifier);
        const QColor sameViewShortcut = topEdgeOf(pTree, pTree->currentItem());

        // The editor's own ways into a tree from the keyboard: the next section from the code (Ctrl+Tab, Control+Tab on
        // macOS), and a view's Ctrl+number
        QTest::mouseClick(pTree->viewport(), Qt::LeftButton, Qt::NoModifier, pTree->visualItemRect(pTree->currentItem()).center());
        mpEditor->mpSourceEditorEdbee->setFocus();
        TestPixels::settle();
        // slot_nextSection() reads the focus widget's class without asking whether there is one
        QVERIFY2(QApplication::focusWidget(), "SETUP: the code took no keyboard to move on from");
        mpEditor->slot_nextSection();
        const bool sectionReachedTheTree = pTree->hasFocus();
        const QColor sectioned = topEdgeOf(pTree, pTree->currentItem());
        QTest::mouseClick(pTree->viewport(), Qt::LeftButton, Qt::NoModifier, pTree->visualItemRect(pTree->currentItem()).center());
        mpEditor->slot_showScripts();
        mpEditor->mpSourceEditorEdbee->setFocus();
        TestPixels::settle();
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_1, Qt::ControlModifier);
        const bool viewShortcutReachedTheTree = pTree->hasFocus();
        const QColor viewed = topEdgeOf(pTree, pTree->currentItem());
        // A click on the sidebar hands the tree the keyboard from code, which takes the frame away as a click on it does
        QListWidget* pSidebar = mpEditor->mpListWidget_editorSidebar;
        for (const QString& name : {dlgTriggerEditor::tr("Aliases"), dlgTriggerEditor::tr("Triggers")}) {
            const QList<QListWidgetItem*> rows = pSidebar->findItems(name, Qt::MatchExactly);
            QVERIFY2(!rows.isEmpty(), qPrintable(qsl("SETUP: the sidebar has no %1 row").arg(name)));
            QTest::mouseClick(pSidebar->viewport(), Qt::LeftButton, Qt::NoModifier, pSidebar->visualItemRect(rows.first()).center());
            TestPixels::settle();
        }
        const bool sidebarReachedTheTree = pTree->hasFocus();
        const QColor sidebarChosen = topEdgeOf(pTree, pTree->currentItem());
        moveFocusAway();
        showTheTrigger();

        qInfo().noquote()
                << qsl("  the row's top edge reads %1 tabbed into, %2 handed the keyboard from code, %3 clicked, %4 after End, %5 clicked again, %6 after the Windows key, "
                       "%7 after Ctrl+1 on its own view, %8 after the next section, %9 after Ctrl+1 from another view")
                           .arg(tabbed.name(), handed.name(), clicked.name(), keyed.name(), clickedAfterKeys.name(), afterSuper.name(), sameViewShortcut.name(), sectioned.name(), viewed.name())
                << qsl("and %1 chosen on the sidebar, against a focus colour of %2").arg(sidebarChosen.name(), tokens.focus.name());
        QVERIFY2(TestPixels::distance(tabbed, tokens.focus) <= scmSameInk,
                 qPrintable(qsl("tabbed into, the current row's top edge reads %1 rather than the focus colour %2").arg(tabbed.name(), tokens.focus.name())));
        QVERIFY2(TestPixels::distance(handed, tokens.focus) > scmSameInk, qPrintable(qsl("handed the keyboard from code, the row shows the focus frame %1").arg(handed.name())));
        QVERIFY2(TestPixels::distance(clicked, tokens.focus) > scmSameInk, qPrintable(qsl("a click left the focus frame %1 on the row it chose").arg(clicked.name())));
        QVERIFY2(TestPixels::distance(keyed, tokens.focus) <= scmSameInk,
                 qPrintable(qsl("after End the current row's top edge reads %1 rather than the focus colour %2").arg(keyed.name(), tokens.focus.name())));
        QVERIFY2(TestPixels::distance(clickedAfterKeys, tokens.focus) > scmSameInk,
                 qPrintable(qsl("a click on the row the keyboard was on left the focus frame %1 on it").arg(clickedAfterKeys.name())));
        // The frame's style pass may not take the inks the editor gave the tree after its sheet
        QVERIFY2(inkAfter == inkBefore && chosenInkAfter == chosenInkBefore,
                 qPrintable(
                         qsl("the tree's row inks went from %1 and %2 to %3 and %4 as the frame came and went").arg(inkBefore.name(), chosenInkBefore.name(), inkAfter.name(), chosenInkAfter.name())));
        QVERIFY2(TestPixels::distance(afterSuper, tokens.focus) > scmSameInk, qPrintable(qsl("the Windows key put the focus frame %1 on the clicked row").arg(afterSuper.name())));
        QVERIFY2(TestPixels::distance(sameViewShortcut, tokens.focus) <= scmSameInk,
                 qPrintable(
                         qsl("after Ctrl+1 with the tree holding the keyboard the current row's top edge reads %1 rather than the focus colour %2").arg(sameViewShortcut.name(), tokens.focus.name())));
        QVERIFY2(sectionReachedTheTree, "SETUP: the next section from the code is not the trigger tree");
        QVERIFY2(TestPixels::distance(sectioned, tokens.focus) <= scmSameInk,
                 qPrintable(qsl("after the next section from the code the current row's top edge reads %1 rather than the focus colour %2").arg(sectioned.name(), tokens.focus.name())));
        QVERIFY2(viewShortcutReachedTheTree, "SETUP: Ctrl+1 from the scripts' code did not reach the trigger tree");
        QVERIFY2(TestPixels::distance(viewed, tokens.focus) <= scmSameInk,
                 qPrintable(qsl("after Ctrl+1 the current row's top edge reads %1 rather than the focus colour %2").arg(viewed.name(), tokens.focus.name())));
        QVERIFY2(sidebarReachedTheTree, "SETUP: a click on the sidebar's Triggers row did not give the trigger tree the keyboard");
        QVERIFY2(TestPixels::distance(sidebarChosen, tokens.focus) > scmSameInk, qPrintable(qsl("a click on the sidebar put the focus frame %1 on the tree it opened").arg(sidebarChosen.name())));
    }

    // A paste opens the view of what was pasted, and the keyboard's frame goes along only if the keyboard did
    void test_aPasteOpensItsViewWithTheFrameItWasPastedWith()
    {
        TestPixels::setAppearanceAndWait(enums::Appearance::dark, mpEditor);
        const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
        mpEditor->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(mpEditor));
        QTreeWidget* pTriggers = mpEditor->treeWidget_triggers;
        QTreeWidget* pAliases = mpEditor->treeWidget_aliases;
        // A paste fills the trees again, taking the trigger's row with them
        const int triggerId = mpTriggerItem->data(0, Qt::UserRole).toInt();
        const auto findTheTriggerAgain = [this, pTriggers, triggerId]() {
            mpTriggerItem = TestPixels::rowFor(pTriggers->invisibleRootItem(), triggerId);
            return mpTriggerItem != nullptr;
        };
        mpEditor->slot_showAliases();
        mpEditor->addAlias(false);
        QCoreApplication::processEvents();
        mpEditor->slot_saveEdits();
        TestPixels::settle();
        moveFocusAway();
        pAliases->setFocus(Qt::TabFocusReason);
        QTest::keyClick(pAliases, Qt::Key_C, Qt::ControlModifier);

        showTheTrigger();
        moveFocusAway();
        pTriggers->setFocus(Qt::TabFocusReason);
        QTest::keyClick(pTriggers, Qt::Key_V, Qt::ControlModifier);
        const bool keyedPasteOpenedTheAliases = pAliases->hasFocus();
        const QColor keyedPaste = topEdgeOf(pAliases, pAliases->currentItem());
        QVERIFY2(findTheTriggerAgain(), "SETUP: the trigger is gone from its tree after the paste");

        showTheTrigger();
        moveFocusAway();
        QTest::mouseClick(pTriggers->viewport(), Qt::LeftButton, Qt::NoModifier, pTriggers->visualItemRect(mpTriggerItem).center());
        // As the trees' right-click Paste does; Ctrl+V would itself be the keyboard driving the tree
        mpEditor->slot_pasteXml();
        TestPixels::settle();
        const bool clickedPasteOpenedTheAliases = pAliases->hasFocus();
        const QColor clickedPaste = topEdgeOf(pAliases, pAliases->currentItem());
        QVERIFY2(findTheTriggerAgain(), "SETUP: the trigger is gone from its tree after the second paste");
        moveFocusAway();
        showTheTrigger();

        qInfo().noquote() << qsl("  the pasted alias's row reads %1 pasted with Ctrl+V and %2 pasted by mouse into a tree just clicked, against a focus colour of %3")
                                     .arg(keyedPaste.name(), clickedPaste.name(), tokens.focus.name());
        QVERIFY2(keyedPasteOpenedTheAliases && clickedPasteOpenedTheAliases, "SETUP: pasting an alias from the trigger tree did not hand the aliases the keyboard");
        QVERIFY2(TestPixels::distance(keyedPaste, tokens.focus) <= scmSameInk,
                 qPrintable(qsl("pasted from the keyboard, the alias's row reads %1 rather than the focus colour %2").arg(keyedPaste.name(), tokens.focus.name())));
        QVERIFY2(TestPixels::distance(clickedPaste, tokens.focus) > scmSameInk, qPrintable(qsl("pasted into a tree just clicked, the alias's row shows the focus frame %1").arg(clickedPaste.name())));
    }
};

#include "FocusFrameContrastTest.moc"
MUDLET_GROUPED_TEST_MAIN(FocusFrameContrastTest)
