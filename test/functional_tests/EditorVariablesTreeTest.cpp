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
 * Guards VariableTreeDelegate: the variables tree keeps the six item trees' row
 * grammar, and its kept check box, type mark and value preview behave. Also the
 * two switches over the tree, the one for functions among them.
 *
 * Run with: ctest -R EditorVariablesTreeTest -V
 */

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QIcon>
#include <QImage>
#include <QLabel>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QScopeGuard>
#include <QStyleOptionButton>
#include <QStyleOptionViewItem>
#include <QToolTip>
#include <QTreeWidget>
#include <QXmlStreamReader>
#include <QtTest/QtTest>
#include <algorithm>
#include <memory>

#include "EditorTreeRowMetrics.h"
#include "Host.h"
#include "HostDialogs.h"
#include "LuaInterface.h"
#include "MudletApp.h"
#include "PixelTestHelper.h"
#include "ProfileSessionTestHelper.h"
#include "SearchResultDelegate.h"
#include "TLuaInterpreter.h"
#include "TTreeWidget.h"
#include "TVar.h"
#include "VarUnit.h"
#include "VariableTreeDelegate.h"
#include "XMLexport.h"
#include "XMLimport.h"
#include "dlgSourceEditorArea.h"
#include "dlgSystemMessageArea.h"
#include "dlgTriggerEditor.h"
#include "dlgVarsMainArea.h"
#include "mudlet.h"
#include "uiDesign.h"

#include "GroupedTest.h"

namespace {
// indexFromItem() is protected and an off-screen row has no rect for indexAt();
// the member pointer reaches it without casting the tree to a type it is not
struct TreeIndexPeek : QTreeWidget
{
    static QModelIndex of(const QTreeWidget* pTree, QTreeWidgetItem* pItem)
    {
        QModelIndex (QTreeWidget::*pGetter)(const QTreeWidgetItem*, int) const = &TreeIndexPeek::indexFromItem;
        return (pTree->*pGetter)(pItem, 0);
    }
};
} // namespace

class EditorVariablesTreeTest : public QObject
{
    Q_OBJECT

private:
    TestProfile::Session mSession;
    dlgTriggerEditor* mpEditor = nullptr;
    Host* mpHost = nullptr;
    TTreeWidget* mpVariablesTree = nullptr;
    const QString mProfileName = qsl("EditorVariablesTree-Test-Profile");
    // Written out rather than read from the code under test, so the test fails
    // when that size moves
    static constexpr int scmMarkSize = 16;
    // Antialiasing blends a stroke's edge into the background; only its middle
    // lands on the colour itself
    static constexpr int scmInkTolerance = 24;
    // Per channel: an antialiased edge drawn onto nothing and then laid over the row rounds a step or two
    // away from the same edge drawn straight onto the row
    static constexpr int scmBoxMatchTolerance = 6;
    // Tick, dash and empty box have to differ by far more than that rounding
    static constexpr int scmBoxStatesApart = 40;
    // Between the wrapped lines of an option row on the editor's forms and the stacked check boxes on a settings card;
    // written out for the same reason as the mark's size
    static constexpr int scmStackedChoiceGap = 8;

    uiDesign::VariableTreeDelegate* delegate() const { return mpEditor->mpVariableTreeDelegate; }

    QWidget* viewport() const { return mpVariablesTree->viewport(); }

    VarUnit* varUnit() const { return mpHost->getLuaInterface()->getVarUnit(); }

    QLabel* countLabel() const { return mpEditor->findChild<QLabel*>(qsl("editorHiddenVariablesCount")); }

    QTreeWidgetItem* headingRow() const { return mpVariablesTree->topLevelItem(0); }

    // Rebuilds the tree, so every row pointer a case holds is taken afresh
    void openTheVariablesView()
    {
        mpEditor->slot_showVariables();
        QCoreApplication::processEvents();
        mpVariablesTree->expandAll();
        QCoreApplication::processEvents();
    }

    QTreeWidgetItem* variableRow(const QString& name) const
    {
        QTreeWidgetItem* pBase = headingRow();
        for (int i = 0; pBase && i < pBase->childCount(); ++i) {
            if (pBase->child(i)->text(0) == name) {
                return pBase->child(i);
            }
        }
        return nullptr;
    }

    static QTreeWidgetItem* memberRow(QTreeWidgetItem* pParent, const QString& name)
    {
        for (int i = 0; pParent && i < pParent->childCount(); ++i) {
            if (pParent->child(i)->text(0) == name) {
                return pParent->child(i);
            }
        }
        return nullptr;
    }

    QModelIndex indexOf(QTreeWidgetItem* pItem) const { return TreeIndexPeek::of(mpVariablesTree, pItem); }

    // The row has to be on screen for its marks to have anywhere to be clicked
    QRect keptRectOf(QTreeWidgetItem* pItem) const
    {
        mpVariablesTree->scrollToItem(pItem);
        QCoreApplication::processEvents();
        const QModelIndex index = indexOf(pItem);
        return delegate()->dotHitRect(delegate()->rowOption(index), index);
    }

    // Hovers, then clicks, every point across a table's leading edge: wherever the box's tooltip shows a click
    // has to change what is kept, and nowhere else
    void tooltipAndClickAgreeAcrossTheTablesLeadingEdge(const Qt::LayoutDirection direction)
    {
        openTheVariablesView();
        const bool wasAnimated = mpVariablesTree->isAnimated();
        const auto restore = qScopeGuard([this, wasAnimated] {
            mpVariablesTree->unsetLayoutDirection();
            mpVariablesTree->setAnimated(wasAnimated);
            QToolTip::hideText();
            if (QTreeWidgetItem* pTable = variableRow(qsl("myNested")); pTable && pTable->checkState(0) != Qt::Unchecked) {
                QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pTable).center());
            }
            QCoreApplication::processEvents();
        });
        mpVariablesTree->setAnimated(false);
        mpVariablesTree->setLayoutDirection(direction);
        QCoreApplication::processEvents();

        QTreeWidgetItem* pTable = variableRow(qsl("myNested"));
        QVERIFY(pTable && pTable->isExpanded());
        const QRect box = keptRectOf(pTable);
        const QModelIndex index = indexOf(pTable);
        const QRect chevron = delegate()->chevronHitRect(delegate()->rowOption(index), index);
        QVERIFY2(!chevron.isEmpty() && !box.isEmpty(), "a table with a member should report both a chevron and a box");
        const QRect leadingEdge = chevron.united(box).adjusted(-4, 0, 4, 0);
        const int y = mpVariablesTree->visualItemRect(pTable).center().y();
        const QString placeholder = qsl("placeholder tip");
        const QString rowTip = index.data(Qt::ToolTipRole).toString();

        int changedKept = 0;
        int folded = 0;
        for (int x = leadingEdge.left(); x <= leadingEdge.right(); ++x) {
            const QPoint at(x, y);
            QCOMPARE(mpVariablesTree->indexAt(at), index);

            QToolTip::showText(viewport()->mapToGlobal(at), placeholder, viewport());
            QHelpEvent hover(QEvent::ToolTip, at, viewport()->mapToGlobal(at));
            QCoreApplication::sendEvent(viewport(), &hover);
            const QString tip = QToolTip::text();
            const bool tipOffersBox = tip != placeholder && tip != rowTip;

            const Qt::CheckState keptBefore = pTable->checkState(0);
            const bool wasExpanded = pTable->isExpanded();
            QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, at);
            QCoreApplication::processEvents();
            const bool clickChangedKept = pTable->checkState(0) != keptBefore;
            const bool clickFolded = pTable->isExpanded() != wasExpanded;
            if (clickFolded) {
                ++folded;
                pTable->setExpanded(wasExpanded);
                QCoreApplication::processEvents();
            }
            if (clickChangedKept) {
                ++changedKept;
            }

            QVERIFY2(tipOffersBox == clickChangedKept,
                     qPrintable(qsl("At x %1 (chevron %2-%3, box %4-%5) the box's tooltip %6, but a click %7 what is kept")
                                        .arg(x)
                                        .arg(chevron.left())
                                        .arg(chevron.right())
                                        .arg(box.left())
                                        .arg(box.right())
                                        .arg(tipOffersBox ? qsl("shows") : qsl("does not show"))
                                        .arg(clickChangedKept ? qsl("changed") : qsl("did not change"))));
            if (x >= chevron.left() && x <= box.right()) {
                QVERIFY2(clickFolded != clickChangedKept,
                         qPrintable(qsl("At x %1 (chevron %2-%3, box %4-%5) a click %6, where it should either fold the table or change what is kept")
                                            .arg(x)
                                            .arg(chevron.left())
                                            .arg(chevron.right())
                                            .arg(box.left())
                                            .arg(box.right())
                                            .arg(clickFolded ? qsl("did both") : qsl("did neither"))));
            }
        }
        QVERIFY2(changedKept > 0, "no click across the leading edge changed what is kept, so the sweep proves nothing");
        QVERIFY2(folded > 0, "no click across the leading edge folded the table, so the sweep proves nothing");
    }

    void selectVariable(QTreeWidgetItem* pItem)
    {
        mpVariablesTree->setCurrentItem(pItem);
        mpEditor->slot_variableSelected(pItem);
        QCoreApplication::processEvents();
    }

    QString previewOf(QTreeWidgetItem* pItem) const { return pItem ? pItem->data(0, uiDesign::scmRole_variablePreview).toString() : QString(); }

    QRect switchBoxInWindow(QCheckBox* pSwitch) const
    {
        pSwitch->ensurePolished();
        QStyleOptionButton option;
        option.initFrom(pSwitch);
        const QRect indicator = pSwitch->style()->subElementRect(QStyle::SE_CheckBoxIndicator, &option, pSwitch);
        return QRect(pSwitch->mapTo(mpEditor, indicator.topLeft()), indicator.size());
    }

    static QRect inDevicePixels(const QRect& logical, const QImage& shot)
    {
        const qreal ratio = shot.devicePixelRatio();
        return QRect(QPoint(qRound(logical.left() * ratio), qRound(logical.top() * ratio)), QPoint(qRound((logical.right() + 1) * ratio) - 1, qRound((logical.bottom() + 1) * ratio) - 1))
                .intersected(shot.rect());
    }

    // A real check box on a form, choiceStyleSheet() and all, rendered onto the surface the mark under test sits
    // on and cut down to its indicator
    static QImage formCheckBoxIndicator(const Qt::CheckState state, const QColor& surface, const qreal ratio, const bool onAChosenRow = false)
    {
        QCheckBox box;
        box.setStyleSheet(uiDesign::choiceStyleSheet(uiDesign::themeTokens()));
        box.setTristate(true);
        box.setCheckState(state);
        box.ensurePolished();
        box.resize(box.sizeHint());
        QStyleOptionButton option;
        option.initFrom(&box);
        const QRect indicator = box.style()->subElementRect(QStyle::SE_CheckBoxIndicator, &option, &box);

        QImage rendered(box.size() * ratio, QImage::Format_ARGB32_Premultiplied);
        rendered.setDevicePixelRatio(ratio);
        rendered.fill(onAChosenRow ? QColor(Qt::transparent) : surface);
        box.render(&rendered, QPoint(), QRegion(), QWidget::DrawChildren);
        QImage cut = rendered.copy(inDevicePixels(indicator, rendered));
        cut.setDevicePixelRatio(ratio);
        if (!onAChosenRow) {
            return cut;
        }

        // A row's decoration carries no Selected picture of its own, so a chosen row's every mark is drawn
        // through the tint QIcon has the application style generate for one
        QStyleOption tintOption;
        tintOption.palette = QGuiApplication::palette();
        const QPixmap tinted = QApplication::style()->generatedIconPixmap(QIcon::Selected, QPixmap::fromImage(cut), &tintOption);
        QImage onTheRow(cut.size(), QImage::Format_ARGB32);
        onTheRow.setDevicePixelRatio(ratio);
        onTheRow.fill(surface);
        QPainter painter(&onTheRow);
        painter.drawImage(QPoint(0, 0), tinted.toImage());
        painter.end();
        return onTheRow;
    }

    // The largest difference in any channel at whichever place inside searched, in the grab's pixels, the
    // two agree best: the slack round a mark covers where a half pixel of centring rounds to
    static int worstDifferenceAtTheBestFit(const QImage& shot, const QRect& searched, const QImage& wanted)
    {
        int best = 255;
        for (int top = searched.top(); top + wanted.height() <= searched.bottom() + 1; ++top) {
            for (int left = searched.left(); left + wanted.width() <= searched.right() + 1; ++left) {
                int worst = 0;
                for (int y = 0; y < wanted.height() && worst < best; ++y) {
                    for (int x = 0; x < wanted.width() && worst < best; ++x) {
                        const QColor read = shot.pixelColor(left + x, top + y);
                        const QColor drawn = wanted.pixelColor(x, y);
                        worst = std::max({worst, std::abs(read.red() - drawn.red()), std::abs(read.green() - drawn.green()), std::abs(read.blue() - drawn.blue())});
                    }
                }
                best = std::min(best, worst);
            }
        }
        return best;
    }

    // Guards the comparison itself: a reference the platform drew would match a tree the platform drew
    static QStringList notTheDesignsBox(const QImage& empty, const QImage& ticked, const QColor& surface)
    {
        const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
        QStringList misses;
        const QColor centre = empty.pixelColor(empty.width() / 2, empty.height() / 2);
        if (!TestPixels::readsAs(centre, tokens.field, 2)) {
            misses << qsl("the reference box is filled %1 rather than the field tone %2").arg(centre.name(), tokens.field.name());
        }
        const QColor tickedEdge = ticked.pixelColor(ticked.width() / 2, 0);
        if (!TestPixels::readsAs(tickedEdge, tokens.accent, 8)) {
            misses << qsl("a ticked reference box is outlined %1 rather than in the accent %2").arg(tickedEdge.name(), tokens.accent.name());
        }
        const QColor corner = empty.pixelColor(0, 0);
        const QColor edge = empty.pixelColor(empty.width() / 2, 0);
        if (TestPixels::distance(corner, surface) >= TestPixels::distance(edge, surface)) {
            misses << qsl("the reference box's corner %1 is drawn as fully as its edge %2, so it is not rounded").arg(corner.name(), edge.name());
        }
        return misses;
    }

    // Every row on show under the heading by its dotted path, and the ones standing for a function among them
    static void collectRows(QTreeWidgetItem* pParent, const QString& prefix, QStringList& paths, QStringList& functions)
    {
        for (int i = 0; pParent && i < pParent->childCount(); ++i) {
            QTreeWidgetItem* pRow = pParent->child(i);
            if (pRow->isHidden()) {
                continue;
            }
            const QString path = prefix.isEmpty() ? pRow->text(0) : qsl("%1.%2").arg(prefix, pRow->text(0));
            paths << path;
            if (pRow->data(0, Qt::UserRole).toInt() == LUA_TFUNCTION) {
                functions << path;
            }
            collectRows(pRow, path, paths, functions);
        }
    }

    // The heading of each item the search found, which for a variable is the expression that reaches it
    QStringList searchResultTitles(const QString& term)
    {
        QComboBox* pTerms = mpEditor->comboBox_searchTerms;
        pTerms->clear();
        pTerms->addItem(term);
        mpEditor->slot_searchMudletItems(0);
        QCoreApplication::processEvents();
        return currentSearchResultTitles();
    }

    QStringList currentSearchResultTitles() const
    {
        QStringList titles;
        const QTreeWidget* pResults = mpEditor->treeWidget_searchResults;
        for (int i = 0; i < pResults->topLevelItemCount(); ++i) {
            titles << pResults->topLevelItem(i)->data(0, uiDesign::SearchResultDelegate::TitleRole).toString();
        }
        return titles;
    }

    static QStringList mentioning(const QStringList& titles, const QString& name)
    {
        QStringList found;
        for (const QString& title : titles) {
            if (title.contains(name)) {
                found << title;
            }
        }
        return found;
    }

    // What choosing rows added to what the profile keeps, and took from it
    static QString keptChanges(const QSet<QString>& before, const QSet<QString>& after)
    {
        QStringList added = (after - before).values();
        QStringList dropped = (before - after).values();
        added.sort();
        dropped.sort();
        return qsl("added: %1; dropped: %2").arg(added.isEmpty() ? qsl("nothing") : added.join(qsl(", ")), dropped.isEmpty() ? qsl("nothing") : dropped.join(qsl(", ")));
    }

    // The dotted path of each variable in or under the global that a profile save writes, read back from the file
    QStringList writtenPaths(const QString& global) const
    {
        const QString xmlPath = MudletApp::getMudletPath(enums::profileHomePath, mProfileName) + qsl("/variables-written.xml");
        if (!std::make_shared<XMLexport>(mpHost)->exportPackage(xmlPath, true, false)) {
            return {qsl("<the export failed>")};
        }
        QFile file(xmlPath);
        if (!file.open(QIODevice::ReadOnly)) {
            return {qsl("<the export could not be read>")};
        }
        QXmlStreamReader reader(&file);
        QStringList paths;
        QStringList names;
        bool inPackage = false;
        while (!reader.atEnd()) {
            reader.readNext();
            const QStringView tag = reader.name();
            const bool variableTag = tag == u"VariableGroup" || tag == u"Variable";
            if (reader.isStartElement()) {
                if (tag == u"VariablePackage") {
                    inPackage = true;
                } else if (inPackage && variableTag) {
                    names.append(QString());
                } else if (inPackage && tag == u"name" && !names.isEmpty() && names.constLast().isEmpty()) {
                    names.last() = reader.readElementText();
                    const QString path = names.join(qsl("."));
                    if (names.constFirst() == global) {
                        paths << path;
                    }
                }
            } else if (reader.isEndElement()) {
                if (tag == u"VariablePackage") {
                    inPackage = false;
                } else if (inPackage && variableTag && !names.isEmpty()) {
                    names.removeLast();
                }
            }
        }
        file.close();
        QFile::remove(xmlPath);
        paths.sort();
        return paths;
    }

    // What a profile save writes, cut down to its variables: loading the whole save back into the live profile would
    // add a second copy of every item in it
    QByteArray savedVariables() const
    {
        const QString xmlPath = MudletApp::getMudletPath(enums::profileHomePath, mProfileName) + qsl("/variables-saved.xml");
        if (!std::make_shared<XMLexport>(mpHost)->exportPackage(xmlPath, true, false)) {
            return {};
        }
        QFile file(xmlPath);
        if (!file.open(QIODevice::ReadOnly)) {
            return {};
        }
        const QByteArray xml = file.readAll();
        file.close();
        QFile::remove(xmlPath);
        const QByteArray endTag("</VariablePackage>");
        const qsizetype header = xml.indexOf("<MudletPackage");
        const qsizetype headerEnd = header == -1 ? -1 : xml.indexOf('>', header);
        const qsizetype start = xml.indexOf("<VariablePackage");
        const qsizetype end = xml.indexOf(endTag);
        if (headerEnd == -1 || start == -1 || end == -1) {
            return {};
        }
        return xml.left(headerEnd + 1) + '\n' + xml.mid(start, end + endTag.size() - start) + "\n</MudletPackage>\n";
    }

    // The two steps a profile load takes with its variables: Host::loadProfileSave() reads them into Lua, and
    // Host::startProfileScripts() then hides everything Lua holds but what the profile saves
    bool loadVariables(const QByteArray& xml)
    {
        const QString xmlPath = MudletApp::getMudletPath(enums::profileHomePath, mProfileName) + qsl("/variables-loaded.xml");
        QFile out(xmlPath);
        if (!out.open(QIODevice::WriteOnly) || out.write(xml) != xml.size()) {
            return false;
        }
        out.close();
        QFile file(xmlPath);
        if (!file.open(QIODevice::ReadOnly)) {
            return false;
        }
        XMLimport importer(mpHost);
        const bool imported = importer.importPackage(&file).first;
        file.close();
        QFile::remove(xmlPath);
        if (imported) {
            mpHost->hideMudletsVariables();
        }
        return imported;
    }

    // Each row from pRow down whose box says other than the save does: a box that is not empty - for a table, one
    // with a dash or partly ticked as well - for a variable the save writes, and an empty one for any other
    static void boxesAgainstTheSave(QTreeWidgetItem* pRow, const QString& path, const QStringList& written, QStringList& misses)
    {
        const Qt::CheckState state = pRow->checkState(0);
        const bool shownKept = pRow->childCount() ? state != Qt::Unchecked : state == Qt::Checked;
        if (shownKept != written.contains(path)) {
            misses << qsl("%1 is %2 but the save %3")
                              .arg(path,
                                   state == Qt::Checked     ? qsl("ticked")
                                   : state == Qt::Unchecked ? qsl("clear")
                                                            : qsl("dashed"),
                                   written.contains(path) ? qsl("writes it") : qsl("leaves it out"));
        }
        for (int i = 0; i < pRow->childCount(); ++i) {
            boxesAgainstTheSave(pRow->child(i), qsl("%1.%2").arg(path, pRow->child(i)->text(0)), written, misses);
        }
    }

    QString boxesAgainstTheSave(const QString& global) const
    {
        QTreeWidgetItem* pRow = variableRow(global);
        if (!pRow) {
            return qsl("%1 has no row").arg(global);
        }
        QStringList misses;
        boxesAgainstTheSave(pRow, global, writtenPaths(global), misses);
        return misses.join(qsl("; "));
    }

    // Mirrors updateHiddenVariablesCount(), so a case knows the expected count
    // without reading the label it checks
    int hiddenGlobals() const
    {
        int hiddenCount = 0;
        if (TVar* pBase = varUnit()->getBase()) {
            const QList<TVar*> globals = pBase->getChildren(false);
            for (TVar* pGlobal : globals) {
                if (varUnit()->isHidden(pGlobal)) {
                    ++hiddenCount;
                }
            }
        }
        return hiddenCount;
    }

    // A click on the row's box, or Space with the row chosen
    void pressKeptBox(QTreeWidgetItem* pRow, const bool withSpace)
    {
        if (withSpace) {
            mpVariablesTree->setFocus();
            selectVariable(pRow);
            QTest::keyClick(mpVariablesTree, Qt::Key_Space);
        } else {
            QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pRow).center());
        }
        QCoreApplication::processEvents();
    }

    // A table holding a function reads ticked once everything else in it is kept, so a press unticks it and the
    // press after that keeps all of it again
    void pressTheTickOfATableHoldingAFunction(const bool showFunctions, const bool withSpace)
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaHoldsRun = { cfg = { x = 1 }, label = \"on\", run = function() return 1 end }\n")),
                 "the variables this case reads could not be made");
        QCheckBox* pSwitch = mpEditor->mpCheckBox_showFunctionVariables;
        QVERIFY(pSwitch);
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const auto restore = qScopeGuard([this, pSwitch, keptBefore]() {
            pSwitch->setChecked(true);
            varUnit()->savedVars = keptBefore;
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaHoldsRun = nil\n"));
            openTheVariablesView();
        });
        // No member goes along with a global holding a function, so each one the table keeps has an entry of its own
        const QStringList everything{qsl("qaHoldsRun"), qsl("qaHoldsRun.cfg"), qsl("qaHoldsRun.cfg.x"), qsl("qaHoldsRun.label")};
        varUnit()->savedVars.unite(QSet<QString>(everything.begin(), everything.end()));
        openTheVariablesView();
        pSwitch->setChecked(showFunctions);
        QCoreApplication::processEvents();
        mpVariablesTree->expandAll();
        QCoreApplication::processEvents();

        QTreeWidgetItem* pTable = variableRow(qsl("qaHoldsRun"));
        QVERIFY(pTable);
        QTreeWidgetItem* pRun = memberRow(pTable, qsl("run"));
        QVERIFY2(pRun != nullptr, "the table's function has no row, so its box has nothing to leave out and this case says nothing");
        QCOMPARE(pRun->isHidden(), !showFunctions);
        QCOMPARE(pTable->checkState(0), Qt::Checked);
        QCOMPARE(writtenPaths(qsl("qaHoldsRun")), everything);

        const QList<bool> keptAfterEachPress{false, true, false};
        for (qsizetype press = 0; press < keptAfterEachPress.size(); ++press) {
            const bool keptAfter = keptAfterEachPress.at(press);
            pressKeptBox(variableRow(qsl("qaHoldsRun")), withSpace);
            const QString when = qsl("after press %1 on the table's box").arg(QString::number(press + 1));
            const QStringList wanted = keptAfter ? everything : QStringList();

            QStringList keptNames;
            for (const QString& name : everything + QStringList{qsl("qaHoldsRun.run")}) {
                if (varUnit()->savedVars.contains(name)) {
                    keptNames << name;
                }
            }
            QVERIFY2(keptNames == wanted, qPrintable(qsl("%1 the profile keeps %2").arg(when, keptNames.isEmpty() ? qsl("none of it") : keptNames.join(qsl(", ")))));
            const QStringList written = writtenPaths(qsl("qaHoldsRun"));
            QVERIFY2(written == wanted, qPrintable(qsl("%1 the save writes %2").arg(when, written.isEmpty() ? qsl("none of it") : written.join(qsl(", ")))));
            const Qt::CheckState box = variableRow(qsl("qaHoldsRun"))->checkState(0);
            QVERIFY2(box == (keptAfter ? Qt::Checked : Qt::Unchecked),
                     qPrintable(qsl("%1 the box is %2")
                                        .arg(when,
                                             box == Qt::Checked     ? qsl("ticked")
                                             : box == Qt::Unchecked ? qsl("clear")
                                                                    : qsl("dashed"))));
            const QString misses = boxesAgainstTheSave(qsl("qaHoldsRun"));
            QVERIFY2(misses.isEmpty(), qPrintable(qsl("%1, %2").arg(when, misses)));
        }
    }

private slots:
    void initTestCase()
    {
        if (TestProfile::Session::configCannotBeRedirected()) {
            QSKIP(TestProfile::Session::configCannotBeRedirectedReason());
        }

        QVERIFY2(mSession.start(mProfileName), qPrintable(mSession.why()));
        mpHost = mSession.host();

        mudlet::self()->slot_showTriggerDialog();
        QCoreApplication::processEvents();
        mpEditor = HostDialogs::of(mpHost).mpEditorDialog;
        QVERIFY2(mpEditor != nullptr, "Editor dialog should be created");
        mpEditor->resize(1100, 900);
        if (!QTest::qWaitForWindowExposed(mpEditor, 2000)) {
            qInfo().noquote() << qsl("  the editor window was never exposed; the readings below are off a rendered widget tree alone");
        }
        mpVariablesTree = mpEditor->treeWidget_variables;
        QVERIFY2(mpVariablesTree != nullptr, "the editor has no variables tree");

        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("myString = \"north\"\n"
                                                                     "myNumber = 42\n"
                                                                     "myBoolean = true\n"
                                                                     "myFunction = function() return 1 end\n"
                                                                     "myKeyed = { alpha = 1, beta = 2 }\n"
                                                                     "myList = { 10, 20, 30 }\n"
                                                                     "myEmpty = {}\n"
                                                                     "myNested = { kept = \"yes\" }\n"
                                                                     "myParagraph = \"first line\\nsecond line\"\n"
                                                                     "myLeadingBreak = \"\\nafter a break\\n\"\n")),
                 "the variables these cases read could not be made");

        // So the triggers tree has a row to measure a variable's row against
        mpEditor->slot_showTriggers();
        QCoreApplication::processEvents();
        mpEditor->addTrigger(false);
        QCoreApplication::processEvents();

        openTheVariablesView();
        QStringList missing;
        for (const QString& name : {qsl("myString"), qsl("myNumber"), qsl("myBoolean"), qsl("myFunction"), qsl("myKeyed"), qsl("myList"), qsl("myEmpty"), qsl("myNested")}) {
            if (!variableRow(name)) {
                missing << name;
            }
        }
        QVERIFY2(missing.isEmpty(), qPrintable(qsl("the Variables view is not showing: %1").arg(missing.join(qsl(", ")))));
        QVERIFY2(delegate() != nullptr, "the variables tree is drawn by no delegate of ours");
    }

    void cleanupTestCase()
    {
        mpVariablesTree = nullptr;
        mpEditor = nullptr;
        mpHost = nullptr;
        mSession.stop();
    }

    // First of the cases: a change of appearance restyles both switches, which would cover for one the editor opened
    // without its rules
    void test_theFunctionsSwitchOpensWithTheHiddenSwitchsRules()
    {
        QCheckBox* pHiddenSwitch = mpEditor->checkBox_displayAllVariables;
        QCheckBox* pFunctionsSwitch = mpEditor->mpCheckBox_showFunctionVariables;
        QVERIFY2(pFunctionsSwitch != nullptr, "the Variables view has no switch for functions");
        QVERIFY2(!pHiddenSwitch->styleSheet().isEmpty(), "the switch for hidden variables opens with no rules of its own, so this case says nothing");
        QVERIFY2(pFunctionsSwitch->styleSheet() == pHiddenSwitch->styleSheet(), "the switch for functions opens without the check box rules the switch above it carries");
        QCOMPARE(pFunctionsSwitch->focusPolicy(), pHiddenSwitch->focusPolicy());
    }

    void test_everyRowIsTheHeightAnItemTreesRowIs()
    {
        QVERIFY2(qobject_cast<uiDesign::VariableTreeDelegate*>(mpVariablesTree->itemDelegateForIndex(QModelIndex())) != nullptr,
                 "the variables tree is not drawn by VariableTreeDelegate, so its rows are whatever the platform makes of them");

        mpEditor->slot_showTriggers();
        QCoreApplication::processEvents();
        const int triggerHeading = mpEditor->treeWidget_triggers->visualItemRect(mpEditor->mpTriggerBaseItem).height();
        QVERIFY2(triggerHeading > 0, "the triggers tree was not laid out, so there is nothing to measure against");

        openTheVariablesView();
        QStringList measured;
        QStringList uneven;
        const QList<QPair<QString, QTreeWidgetItem*>> rows{{qsl("heading"), headingRow()},
                                                           {qsl("string"), variableRow(qsl("myString"))},
                                                           {qsl("function"), variableRow(qsl("myFunction"))},
                                                           {qsl("table"), variableRow(qsl("myNested"))},
                                                           {qsl("member"), memberRow(variableRow(qsl("myNested")), qsl("kept"))}};
        for (const auto& row : rows) {
            QVERIFY2(row.second != nullptr, qPrintable(qsl("the %1 row this case measures is not in the tree").arg(row.first)));
            mpVariablesTree->scrollToItem(row.second);
            QCoreApplication::processEvents();
            const int height = mpVariablesTree->visualItemRect(row.second).height();
            measured << qsl("%1 %2").arg(row.first, QString::number(height));
            if (height != triggerHeading) {
                uneven << qsl("the %1 row is %2px where a triggers row is %3px").arg(row.first, QString::number(height), QString::number(triggerHeading));
            }
        }
        qInfo().noquote() << qsl("  a triggers row is %1px; variables rows: %2").arg(QString::number(triggerHeading), measured.join(qsl(", ")));

        QVERIFY2(uneven.isEmpty(), qPrintable(qsl("the variables tree is not on the item trees' row grammar: %1").arg(uneven.join(qsl("; ")))));
    }

    void test_clickingTheKeptBoxKeepsTheVariable()
    {
        openTheVariablesView();
        QTreeWidgetItem* pString = variableRow(qsl("myString"));
        QVERIFY(pString);

        const QRect box = keptRectOf(pString);
        QVERIFY2(!box.isEmpty(), "a variable's row reports no box to click");

        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, box.center());
        QCoreApplication::processEvents();
        QCOMPARE(pString->checkState(0), Qt::Checked);
        QVERIFY2(varUnit()->savedVars.contains(qsl("myString")), "clicking the box did not put the variable among the ones the profile keeps");

        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pString).center());
        QCoreApplication::processEvents();
        QCOMPARE(pString->checkState(0), Qt::Unchecked);
        QVERIFY2(!varUnit()->savedVars.contains(qsl("myString")), "clicking the box a second time did not stop the profile keeping the variable");

        const QRect row = mpVariablesTree->visualItemRect(pString);
        const QPoint onTheName(row.right() - 8, row.center().y());
        QVERIFY2(!keptRectOf(pString).contains(onTheName), "the point this case clicks has to be clear of the box");
        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, onTheName);
        QCoreApplication::processEvents();
        QCOMPARE(mpVariablesTree->currentItem(), pString);
        QCOMPARE(pString->checkState(0), Qt::Unchecked);
    }

    void test_theBoxsTooltipMatchesWhatAClickDoesLeftToRight() { tooltipAndClickAgreeAcrossTheTablesLeadingEdge(Qt::LeftToRight); }

    void test_theBoxsTooltipMatchesWhatAClickDoesRightToLeft() { tooltipAndClickAgreeAcrossTheTablesLeadingEdge(Qt::RightToLeft); }

    // Qt's tristate cascade ticks every member, and each tick is what enrols it
    void test_clickingATablesBoxKeepsItsMembers()
    {
        openTheVariablesView();
        QTreeWidgetItem* pTable = variableRow(qsl("myNested"));
        QVERIFY(pTable);
        QTreeWidgetItem* pMember = memberRow(pTable, qsl("kept"));
        QVERIFY2(pMember != nullptr, "the table this case keeps has no member in the tree");

        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pTable).center());
        QCoreApplication::processEvents();

        QCOMPARE(pTable->checkState(0), Qt::Checked);
        QCOMPARE(pMember->checkState(0), Qt::Checked);
        QVERIFY2(varUnit()->savedVars.contains(qsl("myNested")) && varUnit()->savedVars.contains(qsl("myNested.kept")),
                 qPrintable(qsl("keeping the table did not enrol it and its member; what is kept is: %1").arg(QStringList(varUnit()->savedVars.begin(), varUnit()->savedVars.end()).join(qsl(", ")))));

        // Put back, so the cases after this one start where this one did
        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pTable).center());
        QCoreApplication::processEvents();
        QCOMPARE(pTable->checkState(0), Qt::Unchecked);
    }

    // Ticking a member enrols its table, and the save writes the table's other members along with it, so their boxes
    // read ticked; a click on the table then unticks all of it
    void test_clickingAMembersBoxTicksTheMembersGoingWithIt()
    {
        openTheVariablesView();
        QTreeWidgetItem* pTable = variableRow(qsl("myKeyed"));
        QTreeWidgetItem* pAlpha = memberRow(pTable, qsl("alpha"));
        QTreeWidgetItem* pBeta = memberRow(pTable, qsl("beta"));
        QVERIFY(pTable && pAlpha && pBeta);
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const auto restore = qScopeGuard([this, keptBefore]() {
            varUnit()->savedVars = keptBefore;
            openTheVariablesView();
        });

        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pAlpha).center());
        QCoreApplication::processEvents();
        const QSet<QString> keptWithAlpha = keptBefore + QSet<QString>{qsl("myKeyed"), qsl("myKeyed.alpha")};
        QVERIFY2(varUnit()->savedVars == keptWithAlpha, qPrintable(qsl("ticking alpha did not keep just alpha and its table - %1").arg(keptChanges(keptBefore, varUnit()->savedVars))));
        QCOMPARE(writtenPaths(qsl("myKeyed")), QStringList({qsl("myKeyed"), qsl("myKeyed.alpha"), qsl("myKeyed.beta")}));
        QCOMPARE(pBeta->checkState(0), Qt::Checked);
        QCOMPARE(pTable->checkState(0), Qt::Checked);
        QString misses = boxesAgainstTheSave(qsl("myKeyed"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("once alpha was ticked, %1").arg(misses)));

        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pTable).center());
        QCoreApplication::processEvents();
        QCOMPARE(pTable->checkState(0), Qt::Unchecked);
        QVERIFY2(varUnit()->savedVars == keptBefore, qPrintable(qsl("a click on the ticked table did not stop the profile keeping it - %1").arg(keptChanges(keptBefore, varUnit()->savedVars))));
        QCOMPARE(writtenPaths(qsl("myKeyed")), QStringList());
        misses = boxesAgainstTheSave(qsl("myKeyed"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("once the table was unticked, %1").arg(misses)));
    }

    // Only the member pressed and the tables above it gain entries of their own, and the rest of the global rides
    // along with them at every depth
    void test_clickingADeepMembersBoxTicksEverythingItsGlobalWrites()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaDeepTick = { a = 1, sub = { x = 1, y = 2 } }\n")), "the variables this case reads could not be made");
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const auto restore = qScopeGuard([this, keptBefore]() {
            varUnit()->savedVars = keptBefore;
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaDeepTick = nil\n"));
            openTheVariablesView();
        });
        openTheVariablesView();
        QTreeWidgetItem* pTable = variableRow(qsl("qaDeepTick"));
        QTreeWidgetItem* pSub = memberRow(pTable, qsl("sub"));
        QTreeWidgetItem* pX = memberRow(pSub, qsl("x"));
        QVERIFY(pTable && pSub && pX);

        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pX).center());
        QCoreApplication::processEvents();
        const QSet<QString> keptWithX = keptBefore + QSet<QString>{qsl("qaDeepTick"), qsl("qaDeepTick.sub"), qsl("qaDeepTick.sub.x")};
        QVERIFY2(varUnit()->savedVars == keptWithX, qPrintable(qsl("ticking x did not keep just x and the tables above it - %1").arg(keptChanges(keptBefore, varUnit()->savedVars))));
        QCOMPARE(writtenPaths(qsl("qaDeepTick")), QStringList({qsl("qaDeepTick"), qsl("qaDeepTick.a"), qsl("qaDeepTick.sub"), qsl("qaDeepTick.sub.x"), qsl("qaDeepTick.sub.y")}));
        const QList<QPair<QString, QTreeWidgetItem*>> rows{
                {qsl("qaDeepTick"), pTable}, {qsl("qaDeepTick.a"), memberRow(pTable, qsl("a"))}, {qsl("qaDeepTick.sub"), pSub}, {qsl("qaDeepTick.sub.y"), memberRow(pSub, qsl("y"))}};
        for (const auto& [name, pRow] : rows) {
            QVERIFY2(pRow != nullptr, qPrintable(qsl("%1 has no row").arg(name)));
            QVERIFY2(pRow->checkState(0) == Qt::Checked, qPrintable(qsl("once x was ticked, %1 does not read ticked").arg(name)));
        }
        const QString misses = boxesAgainstTheSave(qsl("qaDeepTick"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("once x was ticked, %1").arg(misses)));
    }

    // The member tables that rode along have no entry of their own, so nothing but the redraw takes their dash away
    void test_untickingAGlobalClearsTheMemberTablesThatRodeAlong()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaDeepUntick = { a = 1, sub = { x = 1, y = 2 } }\n")), "the variables this case reads could not be made");
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const auto restore = qScopeGuard([this, keptBefore]() {
            varUnit()->savedVars = keptBefore;
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaDeepUntick = nil\n"));
            openTheVariablesView();
        });
        openTheVariablesView();
        QTreeWidgetItem* pTable = variableRow(qsl("qaDeepUntick"));
        QTreeWidgetItem* pA = memberRow(pTable, qsl("a"));
        QTreeWidgetItem* pSub = memberRow(pTable, qsl("sub"));
        QVERIFY(pTable && pA && pSub);

        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pA).center());
        QCoreApplication::processEvents();
        QCOMPARE(pSub->checkState(0), Qt::Checked);

        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pTable).center());
        QCoreApplication::processEvents();
        QVERIFY2(varUnit()->savedVars == keptBefore, qPrintable(qsl("a click on the ticked global did not stop the profile keeping it - %1").arg(keptChanges(keptBefore, varUnit()->savedVars))));
        QCOMPARE(pSub->checkState(0), Qt::Unchecked);
        QCOMPARE(pTable->checkState(0), Qt::Unchecked);
        const QString misses = boxesAgainstTheSave(qsl("qaDeepUntick"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("once the global was unticked, %1").arg(misses)));
    }

    // No member goes along with a global holding a function, so ticking one keeps that member and leaves the others
    // out, their boxes clear
    void test_clickingAMembersBoxInAGlobalHoldingAFunctionLeavesTheOthersOut()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaTickFenced = { a = 1, b = 2, sub = { x = 1 }, run = function() return 1 end }\n")),
                 "the variables this case reads could not be made");
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const auto restore = qScopeGuard([this, keptBefore]() {
            varUnit()->savedVars = keptBefore;
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaTickFenced = nil\n"));
            openTheVariablesView();
        });
        openTheVariablesView();
        QTreeWidgetItem* pTable = variableRow(qsl("qaTickFenced"));
        QTreeWidgetItem* pA = memberRow(pTable, qsl("a"));
        QVERIFY(pTable && pA);

        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pA).center());
        QCoreApplication::processEvents();
        const QSet<QString> keptWithA = keptBefore + QSet<QString>{qsl("qaTickFenced"), qsl("qaTickFenced.a")};
        QVERIFY2(varUnit()->savedVars == keptWithA, qPrintable(qsl("ticking a did not keep just a and its table - %1").arg(keptChanges(keptBefore, varUnit()->savedVars))));
        QCOMPARE(writtenPaths(qsl("qaTickFenced")), QStringList({qsl("qaTickFenced"), qsl("qaTickFenced.a")}));
        QTreeWidgetItem* pSub = memberRow(pTable, qsl("sub"));
        const QList<QPair<QString, QTreeWidgetItem*>> rows{{qsl("qaTickFenced.b"), memberRow(pTable, qsl("b"))},
                                                           {qsl("qaTickFenced.sub"), pSub},
                                                           {qsl("qaTickFenced.sub.x"), memberRow(pSub, qsl("x"))},
                                                           {qsl("qaTickFenced.run"), memberRow(pTable, qsl("run"))}};
        for (const auto& [name, pRow] : rows) {
            QVERIFY2(pRow != nullptr, qPrintable(qsl("%1 has no row").arg(name)));
            QVERIFY2(pRow->checkState(0) == Qt::Unchecked, qPrintable(qsl("once a was ticked, %1 does not read clear").arg(name)));
        }
        QCOMPARE(pTable->checkState(0), Qt::PartiallyChecked);
        const QString misses = boxesAgainstTheSave(qsl("qaTickFenced"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("once a was ticked, %1").arg(misses)));
    }

    // Hiding is about the view only, so a hidden member rides along when a sibling's tick has the rest go with their
    // table. One keyed by a table goes into no save without an entry of its own, so its box stays clear; a function
    // would turn ride-along off for the whole global
    void test_clickingAMembersBoxTicksAHiddenSiblingAndLeavesAnUnsaveableOneClear()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaTickSkips = { a = 1, b = 2, h = 3 }\nqaTickSkips[{}] = 4\n")), "the variables this case reads could not be made");
        QCheckBox* pShowHidden = mpEditor->checkBox_displayAllVariables;
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const auto restore = qScopeGuard([this, pShowHidden, keptBefore]() {
            pShowHidden->setChecked(false);
            varUnit()->savedVars = keptBefore;
            varUnit()->removeHidden(qsl("qaTickSkips.h"));
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaTickSkips = nil\n"));
            openTheVariablesView();
        });
        varUnit()->addHidden(qsl("qaTickSkips.h"));
        pShowHidden->setChecked(true);
        QCoreApplication::processEvents();
        openTheVariablesView();
        QTreeWidgetItem* pTable = variableRow(qsl("qaTickSkips"));
        QVERIFY(pTable);
        QTreeWidgetItem* pHidden = memberRow(pTable, qsl("h"));
        QVERIFY2(pHidden && !pHidden->isHidden(), "with hidden variables shown the hidden member is not on show, so this case says nothing");
        QTreeWidgetItem* pTableKeyed = nullptr;
        for (int i = 0; i < pTable->childCount(); ++i) {
            TVar* pVariable = mpVariablesTree->variableForRow(varUnit(), pTable->child(i));
            if (pVariable && pVariable->isReference()) {
                pTableKeyed = pTable->child(i);
            }
        }
        QVERIFY2(pTableKeyed != nullptr, "the member keyed by a table has no row, so this case says nothing");

        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(memberRow(pTable, qsl("a"))).center());
        QCoreApplication::processEvents();
        const QSet<QString> keptWithA = keptBefore + QSet<QString>{qsl("qaTickSkips"), qsl("qaTickSkips.a")};
        QVERIFY2(varUnit()->savedVars == keptWithA, qPrintable(qsl("ticking a did not keep just a and its table - %1").arg(keptChanges(keptBefore, varUnit()->savedVars))));
        QCOMPARE(writtenPaths(qsl("qaTickSkips")), QStringList({qsl("qaTickSkips"), qsl("qaTickSkips.a"), qsl("qaTickSkips.b"), qsl("qaTickSkips.h")}));
        QCOMPARE(memberRow(pTable, qsl("b"))->checkState(0), Qt::Checked);
        QCOMPARE(pHidden->checkState(0), Qt::Checked);
        QCOMPARE(pTableKeyed->checkState(0), Qt::Unchecked);
        const QString misses = boxesAgainstTheSave(qsl("qaTickSkips"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("once a was ticked, %1").arg(misses)));
    }

    void test_clickingTheTickOfATableHoldingAFunctionUnticksIt() { pressTheTickOfATableHoldingAFunction(true, false); }

    void test_clickingTheTickUnticksItWithFunctionsLeftOut() { pressTheTickOfATableHoldingAFunction(false, false); }

    void test_spaceOnTheTickUnticksItAsAClickDoes() { pressTheTickOfATableHoldingAFunction(true, true); }

    // A member left that the profile could keep, directly in the table or a table further down, is what a press on
    // the dash keeps first; only the press after that unticks
    void test_clickingTheDashOfATableHoldingAFunctionKeepsTheRestFirst()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaRunNear = { a = 1, b = 2, run = function() return 1 end }\n"
                                                                     "qaRunDeep = { a = 1, sub = { b = 2 }, run = function() return 1 end }\n")),
                 "the variables this case reads could not be made");
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const auto restore = qScopeGuard([this, keptBefore]() {
            varUnit()->savedVars = keptBefore;
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaRunNear = nil\nqaRunDeep = nil\n"));
            openTheVariablesView();
        });
        struct Table
        {
            QString name;
            QStringList everything;
            QString leftOut;
        };
        const QList<Table> tables{{qsl("qaRunNear"), {qsl("qaRunNear"), qsl("qaRunNear.a"), qsl("qaRunNear.b")}, qsl("qaRunNear.b")},
                                  {qsl("qaRunDeep"), {qsl("qaRunDeep"), qsl("qaRunDeep.a"), qsl("qaRunDeep.sub"), qsl("qaRunDeep.sub.b")}, qsl("qaRunDeep.sub.b")}};
        for (const Table& table : tables) {
            for (const QString& name : table.everything) {
                if (name != table.leftOut) {
                    varUnit()->savedVars.insert(name);
                }
            }
        }
        openTheVariablesView();

        for (const Table& table : tables) {
            QTreeWidgetItem* pTable = variableRow(table.name);
            QVERIFY(pTable);
            QCOMPARE(pTable->checkState(0), Qt::PartiallyChecked);
            QStringList withoutTheOneLeftOut = table.everything;
            withoutTheOneLeftOut.removeAll(table.leftOut);
            QCOMPARE(writtenPaths(table.name), withoutTheOneLeftOut);
            const QSet<QString> kept = varUnit()->savedVars;

            QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pTable).center());
            QCoreApplication::processEvents();
            QVERIFY2(varUnit()->savedVars == kept + QSet<QString>{table.leftOut},
                     qPrintable(qsl("the first click on %1's dash did not keep just the member left out - %2").arg(table.name, keptChanges(kept, varUnit()->savedVars))));
            QCOMPARE(writtenPaths(table.name), table.everything);
            QCOMPARE(pTable->checkState(0), Qt::Checked);
            QString misses = boxesAgainstTheSave(table.name);
            QVERIFY2(misses.isEmpty(), qPrintable(qsl("once %1's dash was clicked, %2").arg(table.name, misses)));

            QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pTable).center());
            QCoreApplication::processEvents();
            QStringList stillKept;
            for (const QString& name : table.everything) {
                if (varUnit()->savedVars.contains(name)) {
                    stillKept << name;
                }
            }
            QVERIFY2(stillKept.isEmpty(), qPrintable(qsl("a click on %1's tick left the profile keeping %2").arg(table.name, stillKept.join(qsl(", ")))));
            QCOMPARE(writtenPaths(table.name), QStringList());
            QCOMPARE(pTable->checkState(0), Qt::Unchecked);
            misses = boxesAgainstTheSave(table.name);
            QVERIFY2(misses.isEmpty(), qPrintable(qsl("once %1's tick was clicked, %2").arg(table.name, misses)));
        }
    }

    // A function has no box, so a table that holds one reads ticked once all it can save is kept, chosen or not, and
    // goes out of the save once its last member that could be saved is unticked
    void test_aTableHoldingAFunctionTicksAndUnticksLikeAnyOther()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaWithRun = { label = \"x\", run = function() return 1 end }\n")), "the variables this case reads could not be made");
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const QSet<QString> leftOutBefore = varUnit()->leftOutVars;
        const auto restore = qScopeGuard([this, keptBefore, leftOutBefore]() {
            varUnit()->savedVars = keptBefore;
            varUnit()->leftOutVars = leftOutBefore;
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaWithRun = nil\n"));
            openTheVariablesView();
        });
        openTheVariablesView();
        const QStringList everything{qsl("qaWithRun"), qsl("qaWithRun.label")};
        const auto keptOfIt = [this]() {
            QStringList kept;
            for (const QString& name : {qsl("qaWithRun"), qsl("qaWithRun.label"), qsl("qaWithRun.run")}) {
                if (varUnit()->savedVars.contains(name)) {
                    kept << name;
                }
            }
            return kept;
        };
        const auto table = [this]() {
            return variableRow(qsl("qaWithRun"));
        };
        QVERIFY(table());
        QVERIFY2(memberRow(table(), qsl("run")) != nullptr, "the table's function has no row, so nothing could keep the table's box from a tick and this case says nothing");

        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(table()).center());
        QCoreApplication::processEvents();
        QCOMPARE(keptOfIt(), everything);
        QCOMPARE(writtenPaths(qsl("qaWithRun")), everything);
        QCOMPARE(mpVariablesTree->currentItem(), table());
        QCOMPARE(table()->checkState(0), Qt::Checked);

        // Pressed while it is the chosen row, the box goes off and on
        for (const bool keptAfter : {false, true, false, true}) {
            QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(table()).center());
            QCoreApplication::processEvents();
            const QStringList wanted = keptAfter ? everything : QStringList();
            QCOMPARE(keptOfIt(), wanted);
            QCOMPARE(writtenPaths(qsl("qaWithRun")), wanted);
            QCOMPARE(table()->checkState(0), keptAfter ? Qt::Checked : Qt::Unchecked);
        }

        openTheVariablesView();
        QCOMPARE(table()->checkState(0), Qt::Checked);
        selectVariable(table());
        QCOMPARE(table()->checkState(0), Qt::Checked);
        QCOMPARE(keptOfIt(), everything);

        QTreeWidgetItem* pLabel = memberRow(table(), qsl("label"));
        QVERIFY(pLabel);
        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pLabel).center());
        QCoreApplication::processEvents();
        QVERIFY2(keptOfIt().isEmpty(), qPrintable(qsl("once its last member was unticked the profile still keeps %1").arg(keptOfIt().join(qsl(", ")))));
        QCOMPARE(writtenPaths(qsl("qaWithRun")), QStringList());
        QCOMPARE(table()->checkState(0), Qt::Unchecked);
        QCOMPARE(pLabel->checkState(0), Qt::Unchecked);
        const QString misses = boxesAgainstTheSave(qsl("qaWithRun"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("once the last member was unticked, %1").arg(misses)));
    }

    // As above for two members unticked one by one, straight after the tick and with the table chosen in between
    void test_untickingEveryMemberOfATableHoldingAFunctionDropsIt()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaTwoAndRun = { a = \"1\", b = \"2\", run = function() end }\n")), "the variables this case reads could not be made");
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const QSet<QString> leftOutBefore = varUnit()->leftOutVars;
        const auto restore = qScopeGuard([this, keptBefore, leftOutBefore]() {
            varUnit()->savedVars = keptBefore;
            varUnit()->leftOutVars = leftOutBefore;
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaTwoAndRun = nil\n"));
            openTheVariablesView();
        });
        openTheVariablesView();
        QTreeWidgetItem* pTable = variableRow(qsl("qaTwoAndRun"));
        QVERIFY(pTable);
        QTreeWidgetItem* pA = memberRow(pTable, qsl("a"));
        QTreeWidgetItem* pB = memberRow(pTable, qsl("b"));
        QVERIFY(pA && pB);

        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pTable).center());
        QCoreApplication::processEvents();
        QCOMPARE(writtenPaths(qsl("qaTwoAndRun")), QStringList({qsl("qaTwoAndRun"), qsl("qaTwoAndRun.a"), qsl("qaTwoAndRun.b")}));
        QCOMPARE(pTable->checkState(0), Qt::Checked);

        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pA).center());
        QCoreApplication::processEvents();
        QCOMPARE(writtenPaths(qsl("qaTwoAndRun")), QStringList({qsl("qaTwoAndRun"), qsl("qaTwoAndRun.b")}));
        QCOMPARE(pTable->checkState(0), Qt::PartiallyChecked);
        selectVariable(pTable);
        QCOMPARE(pTable->checkState(0), Qt::PartiallyChecked);

        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pB).center());
        QCoreApplication::processEvents();
        QCOMPARE(writtenPaths(qsl("qaTwoAndRun")), QStringList());
        for (const QString& name : {qsl("qaTwoAndRun"), qsl("qaTwoAndRun.a"), qsl("qaTwoAndRun.b"), qsl("qaTwoAndRun.run")}) {
            QVERIFY2(!varUnit()->savedVars.contains(name), qPrintable(qsl("once every member was unticked the profile still keeps %1").arg(name)));
        }
        QCOMPARE(pTable->checkState(0), Qt::Unchecked);
        const QString misses = boxesAgainstTheSave(qsl("qaTwoAndRun"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("once every member was unticked, %1").arg(misses)));
    }

    // A table of functions inside another has no member with a box, so its own tick is what its table counts
    void test_aTableOfFunctionsInsideAnotherTicksAndUnticks()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaNestedRun = { a = 1, sub = { run = function() end } }\n")), "the variables this case reads could not be made");
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const QSet<QString> leftOutBefore = varUnit()->leftOutVars;
        const auto restore = qScopeGuard([this, keptBefore, leftOutBefore]() {
            varUnit()->savedVars = keptBefore;
            varUnit()->leftOutVars = leftOutBefore;
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaNestedRun = nil\n"));
            openTheVariablesView();
        });
        openTheVariablesView();
        QTreeWidgetItem* pTable = variableRow(qsl("qaNestedRun"));
        QVERIFY(pTable);
        QTreeWidgetItem* pA = memberRow(pTable, qsl("a"));
        QTreeWidgetItem* pSub = memberRow(pTable, qsl("sub"));
        QVERIFY(pA && pSub);
        QVERIFY2(memberRow(pSub, qsl("run")) != nullptr, "the inner table's function has no row, so this case says nothing");

        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pTable).center());
        QCoreApplication::processEvents();
        QCOMPARE(writtenPaths(qsl("qaNestedRun")), QStringList({qsl("qaNestedRun"), qsl("qaNestedRun.a"), qsl("qaNestedRun.sub")}));
        QCOMPARE(pSub->checkState(0), Qt::Checked);
        QCOMPARE(pTable->checkState(0), Qt::Checked);

        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pA).center());
        QCoreApplication::processEvents();
        QCOMPARE(writtenPaths(qsl("qaNestedRun")), QStringList({qsl("qaNestedRun"), qsl("qaNestedRun.sub")}));
        QCOMPARE(pTable->checkState(0), Qt::PartiallyChecked);

        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pSub).center());
        QCoreApplication::processEvents();
        QCOMPARE(writtenPaths(qsl("qaNestedRun")), QStringList());
        QCOMPARE(pSub->checkState(0), Qt::Unchecked);
        QCOMPARE(pTable->checkState(0), Qt::Unchecked);
        const QString misses = boxesAgainstTheSave(qsl("qaNestedRun"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("once every member was unticked, %1").arg(misses)));
    }

    // The profile cannot save a Lua function
    void test_aFunctionsRowHasNoBoxToClick()
    {
        openTheVariablesView();
        QTreeWidgetItem* pFunction = variableRow(qsl("myFunction"));
        QTreeWidgetItem* pString = variableRow(qsl("myString"));
        QVERIFY(pFunction && pString);

        QVERIFY2(delegate()->dotHitRect(delegate()->rowOption(indexOf(pFunction)), indexOf(pFunction)).isNull(), "a variable the profile cannot keep still reports a box to click");

        const QRect box = keptRectOf(pString);
        mpVariablesTree->scrollToItem(pFunction);
        QCoreApplication::processEvents();
        const QRect row = mpVariablesTree->visualItemRect(pFunction);
        const QPoint whereTheBoxWouldBe(box.center().x(), row.center().y());

        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, whereTheBoxWouldBe);
        QCoreApplication::processEvents();

        QCOMPARE(pFunction->checkState(0), Qt::Unchecked);
        QVERIFY2(!varUnit()->savedVars.contains(qsl("myFunction")), "a click where the box would be enrolled a variable the profile cannot keep");
    }

    // Left out, a member leading back to a table it sits in makes that table read as emptier than it is (#13067)
    void test_aMemberHoldingATableItSitsInIsListedAsThatTable()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaSelfRef = {}\nqaSelfRef.self = qaSelfRef\n"
                                                                     "qaSelfPlus = { a = 1 }\nqaSelfPlus.self = qaSelfPlus\n"
                                                                     "qaLoop = { inner = {} }\nqaLoop.inner.back = qaLoop\n")),
                 "the variables this case reads could not be made");
        const auto restore = qScopeGuard([this]() {
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaSelfRef = nil\nqaSelfPlus = nil\nqaLoop = nil\n"));
            openTheVariablesView();
        });
        openTheVariablesView();

        QTreeWidgetItem* pSelfRef = variableRow(qsl("qaSelfRef"));
        QTreeWidgetItem* pSelfPlus = variableRow(qsl("qaSelfPlus"));
        QTreeWidgetItem* pInner = memberRow(variableRow(qsl("qaLoop")), qsl("inner"));
        QVERIFY(pSelfRef && pSelfPlus && pInner);
        QTreeWidgetItem* pOnlySelf = memberRow(pSelfRef, qsl("self"));
        QTreeWidgetItem* pSelf = memberRow(pSelfPlus, qsl("self"));
        QTreeWidgetItem* pBack = memberRow(pInner, qsl("back"));
        qInfo().noquote() << qsl("  qaSelfRef reads \"%1\", qaSelfPlus \"%2\", qaSelfPlus.self \"%3\", qaLoop.inner.back \"%4\"")
                                     .arg(previewOf(pSelfRef), previewOf(pSelfPlus), previewOf(pSelf), previewOf(pBack));

        QVERIFY2(memberRow(pSelfPlus, qsl("a")), "the member beside the one leading back is missing");
        QVERIFY2(pOnlySelf && pSelf && pBack, "a member leading back to a table it sits in has no row, so its table reads as emptier than it is");
        QCOMPARE(previewOf(pSelfRef), qsl("(1)"));
        QCOMPARE(previewOf(pSelfPlus), qsl("(2)"));
        QCOMPARE(previewOf(pOnlySelf), qsl("same table as qaSelfRef"));
        QCOMPARE(previewOf(pSelf), qsl("same table as qaSelfPlus"));
        QCOMPARE(previewOf(pBack), qsl("same table as qaLoop"));
        QCOMPARE(pSelf->childCount(), 0);
        QVERIFY2(!(pSelf->flags() & Qt::ItemIsUserCheckable), "the row offers a box, though a save leaves the member out");

        // A table shown with no rows is one the type box may turn into a value, which would lose the loop
        selectVariable(pSelf);
        QVERIFY2(!mpEditor->mpVarsMainArea->comboBox_variable_value_type->isEnabled(), "the editor offers to change the member's table into a value");
        // Leaving a row writes it back, which must not swap the loop for a fresh table
        selectVariable(pBack);
        selectVariable(memberRow(pSelfPlus, qsl("a")));
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("assert(qaSelfPlus.self == qaSelfPlus and qaLoop.inner.back == qaLoop)\n")),
                 "choosing and leaving the rows of members leading back changed what they hold");
    }

    // The tooltip on such a row says a save leaves it out, and its table's box has to agree
    void test_keepingATableLeavesOutTheMemberLeadingBack()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaKeptSelf = { a = 1 }\nqaKeptSelf.self = qaKeptSelf\n"
                                                                     "qaKeptLoop = { inner = { x = 1 } }\nqaKeptLoop.inner.back = qaKeptLoop\n")),
                 "the variables this case reads could not be made");
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const auto restore = qScopeGuard([this, keptBefore]() {
            varUnit()->savedVars = keptBefore;
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaKeptSelf = nil\nqaKeptLoop = nil\n"));
            openTheVariablesView();
        });
        const QList<QPair<QString, QStringList>> tables{{qsl("qaKeptSelf"), {qsl("qaKeptSelf"), qsl("qaKeptSelf.a")}},
                                                        {qsl("qaKeptLoop"), {qsl("qaKeptLoop"), qsl("qaKeptLoop.inner"), qsl("qaKeptLoop.inner.x")}}};
        for (const auto& table : tables) {
            openTheVariablesView();
            QTreeWidgetItem* pTable = variableRow(table.first);
            QVERIFY(pTable);
            QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pTable).center());
            QCoreApplication::processEvents();
            const QStringList kept(varUnit()->savedVars.begin(), varUnit()->savedVars.end());
            qInfo().noquote() << qsl("  after a click on %1's box it reads %2 and the profile keeps %3").arg(table.first, QString::number(pTable->checkState(0)), kept.join(qsl(", ")));
            QVERIFY2(!varUnit()->savedVars.contains(qsl("qaKeptSelf.self")) && !varUnit()->savedVars.contains(qsl("qaKeptLoop.inner.back")), "keeping the table enrolled the member leading back");
            QCOMPARE(writtenPaths(table.first), table.second);
            const QString misses = boxesAgainstTheSave(table.first);
            QVERIFY2(misses.isEmpty(), qPrintable(qsl("once %1 was kept, %2").arg(table.first, misses)));
        }
    }

    void test_aTableTooDeepToReadSaysSo()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaDeep = {}\ndo local t = qaDeep for i = 1, 120 do t.next = {} t = t.next end end\n")),
                 "the variables this case reads could not be made");
        const auto restore = qScopeGuard([this]() {
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaDeep = nil\n"));
            openTheVariablesView();
        });
        openTheVariablesView();

        int level = 0;
        QTreeWidgetItem* pRow = variableRow(qsl("qaDeep"));
        while (pRow && pRow->childCount()) {
            pRow = memberRow(pRow, qsl("next"));
            ++level;
        }
        QVERIFY(pRow);
        qInfo().noquote() << qsl("  the last row read, %1 levels down, says \"%2\"").arg(QString::number(level), previewOf(pRow));
        QVERIFY2(level < 120, "the walk read every level, so this case does not reach the depth limit");
        QCOMPARE(previewOf(pRow), qsl("too deep to read"));
        // Shown with no rows, the table would otherwise be offered for turning into a value, losing all it holds
        selectVariable(pRow);
        QVERIFY2(!mpEditor->mpVarsMainArea->comboBox_variable_value_type->isEnabled(), "the editor offers to change a table it did not read into a value");
    }

    // A dot or a square in the running dot's blue read as a switch left behind in a tree that has none
    void test_eachKeptStateIsTheFormsCheckBox()
    {
        // No member goes along with a global holding a function, so ticking one member leaves its table partly kept
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaPartKept = { a = 1, b = 2, run = function() return 1 end }\n")), "the variables this case reads could not be made");
        const auto appearanceBefore = mudlet::self()->mAppearance;
        const QSet<QString> keptBefore = varUnit()->savedVars;
        // Put back, so the cases after this one start where this one did
        const auto restore = qScopeGuard([this, appearanceBefore, keptBefore]() {
            mudlet::self()->setAppearance(appearanceBefore);
            varUnit()->savedVars = keptBefore;
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaPartKept = nil\n"));
            openTheVariablesView();
        });
        openTheVariablesView();
        QTreeWidgetItem* pString = variableRow(qsl("myString"));
        QTreeWidgetItem* pNumber = variableRow(qsl("myNumber"));
        QTreeWidgetItem* pPartKept = variableRow(qsl("qaPartKept"));
        QTreeWidgetItem* pMember = memberRow(pPartKept, qsl("a"));
        QVERIFY(pString && pNumber && pPartKept && pMember);

        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pString).center());
        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pMember).center());
        QCoreApplication::processEvents();
        QCOMPARE(pString->checkState(0), Qt::Checked);
        QCOMPARE(pNumber->checkState(0), Qt::Unchecked);
        QCOMPARE(pPartKept->checkState(0), Qt::PartiallyChecked);

        struct Mark
        {
            QString name;
            QTreeWidgetItem* pRow = nullptr;
            Qt::CheckState state = Qt::Unchecked;
            bool chosen = false;
        };
        // The chosen row last, since choosing it moves the selection's wash onto it
        const QList<Mark> marks{{qsl("kept"), pString, Qt::Checked, false},
                                {qsl("part kept"), pPartKept, Qt::PartiallyChecked, false},
                                {qsl("not kept"), pNumber, Qt::Unchecked, false},
                                {qsl("kept on the chosen row"), pString, Qt::Checked, true}};

        QStringList misses;
        QStringList measured;
        for (const auto& appearance : QList<QPair<QString, enums::Appearance>>{{qsl("dark"), enums::Appearance::dark}, {qsl("light"), enums::Appearance::light}}) {
            TestPixels::setAppearanceAndWait(appearance.second, mpEditor);
            // Otherwise a run that never switched would measure one appearance twice and pass
            QCOMPARE(uiDesign::themeTokens().darkPage, appearance.second == enums::Appearance::dark);
            mpVariablesTree->setCurrentItem(headingRow());
            QCoreApplication::processEvents();

            for (const Mark& mark : marks) {
                if (mark.chosen) {
                    mpVariablesTree->setCurrentItem(mark.pRow);
                    QCoreApplication::processEvents();
                }
                const QRect hit = keptRectOf(mark.pRow);
                QVERIFY2(!hit.isEmpty(), qPrintable(qsl("%1: the %2 row reports no box").arg(appearance.first, mark.name)));
                const QImage shot = TestPixels::shot(viewport());
                // Just past the box is the row's own surface; a table's box stops short of its chevron on the near side
                const QColor surface = TestPixels::sampled(shot, QPoint(hit.right(), hit.center().y()));
                const QImage wanted = formCheckBoxIndicator(mark.state, surface, shot.devicePixelRatio(), mark.chosen);
                const int worst = worstDifferenceAtTheBestFit(shot, inDevicePixels(hit, shot), wanted);
                measured << qsl("%1 %2 on %3: %4 apart at the best fit").arg(appearance.first, mark.name, surface.name(), QString::number(worst));
                if (worst > scmBoxMatchTolerance) {
                    misses << qsl("%1: the %2 row's mark is %3 apart in some channel from a form's %4px check box in that state")
                                      .arg(appearance.first, mark.name, QString::number(worst), QString::number(qRound(wanted.width() / wanted.devicePixelRatio())));
                }
            }

            const QColor pane = uiDesign::themeTokens().pane;
            const QImage empty = formCheckBoxIndicator(Qt::Unchecked, pane, 1.0);
            const QImage dashed = formCheckBoxIndicator(Qt::PartiallyChecked, pane, 1.0);
            const QImage ticked = formCheckBoxIndicator(Qt::Checked, pane, 1.0);
            for (const QString& miss : notTheDesignsBox(empty, ticked, pane)) {
                misses << qsl("%1: %2").arg(appearance.first, miss);
            }
            const int emptyFromDashed = worstDifferenceAtTheBestFit(empty, empty.rect(), dashed);
            const int dashedFromTicked = worstDifferenceAtTheBestFit(dashed, dashed.rect(), ticked);
            const int emptyFromTicked = worstDifferenceAtTheBestFit(empty, empty.rect(), ticked);
            if (std::min({emptyFromDashed, dashedFromTicked, emptyFromTicked}) <= scmBoxStatesApart) {
                misses << qsl("%1: the three states are not told apart: empty and dash %2 apart, dash and tick %3, empty and tick %4")
                                  .arg(appearance.first, QString::number(emptyFromDashed), QString::number(dashedFromTicked), QString::number(emptyFromTicked));
            }
        }
        qInfo().noquote() << qsl("  %1").arg(measured.join(qsl("\n  ")));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("\n  %1").arg(misses.join(qsl("\n  ")))));
    }

    // Platform drawn, the switch's box was square and unlike every other box in the window
    void test_bothSwitchesCarryTheFormsCheckBox()
    {
        openTheVariablesView();
        QCheckBox* pHiddenSwitch = mpEditor->checkBox_displayAllVariables;
        QCheckBox* pFunctionsSwitch = mpEditor->mpCheckBox_showFunctionVariables;
        QCheckBox* pFormBox = mpEditor->mpVarsMainArea->checkBox_variable_hidden;
        QVERIFY2(pHiddenSwitch->isVisible(), "the Variables view is not offering the switch that shows hidden variables");
        QVERIFY2(pFunctionsSwitch && pFunctionsSwitch->isVisible(), "the Variables view is not offering the switch that shows functions");
        const QList<QPair<QString, QCheckBox*>> switches{{qsl("hidden variables"), pHiddenSwitch}, {qsl("functions"), pFunctionsSwitch}};
        QCOMPARE(pFunctionsSwitch->mapTo(mpEditor, QPoint()).x(), pHiddenSwitch->mapTo(mpEditor, QPoint()).x());
        QVERIFY2(pFunctionsSwitch->mapTo(mpEditor, QPoint()).y() > pHiddenSwitch->mapTo(mpEditor, QPoint()).y(), "the switch for functions is not on a row under the one for hidden variables");
        QCOMPARE(pFunctionsSwitch->focusPolicy(), pHiddenSwitch->focusPolicy());
        const auto appearanceBefore = mudlet::self()->mAppearance;
        const auto restore = qScopeGuard([appearanceBefore]() {
            mudlet::self()->setAppearance(appearanceBefore);
            QCoreApplication::processEvents();
        });

        const auto indicatorAndGap = [](QCheckBox* pBox) {
            pBox->ensurePolished();
            QStyleOptionButton option;
            option.initFrom(pBox);
            const QRect indicator = pBox->style()->subElementRect(QStyle::SE_CheckBoxIndicator, &option, pBox);
            const QRect contents = pBox->style()->subElementRect(QStyle::SE_CheckBoxContents, &option, pBox);
            return qMakePair(indicator, contents.left() - indicator.right() - 1);
        };

        QStringList misses;
        QStringList measured;
        for (const auto& appearance : QList<QPair<QString, enums::Appearance>>{{qsl("dark"), enums::Appearance::dark}, {qsl("light"), enums::Appearance::light}}) {
            TestPixels::setAppearanceAndWait(appearance.second, mpEditor);
            QCOMPARE(uiDesign::themeTokens().darkPage, appearance.second == enums::Appearance::dark);

            for (const auto& [name, pSwitch] : switches) {
                const QString which = qsl("%1, the %2 switch").arg(appearance.first, name);
                const auto [indicator, gap] = indicatorAndGap(pSwitch);
                const auto [formIndicator, formGap] = indicatorAndGap(pFormBox);
                const QImage shot = TestPixels::shot(mpEditor);
                const QRect inWindow(pSwitch->mapTo(mpEditor, indicator.topLeft()), indicator.size());
                const QColor surface = TestPixels::sampled(shot, QPoint(inWindow.left() - 2, inWindow.center().y()));
                const QImage wanted = formCheckBoxIndicator(pSwitch->checkState(), surface, shot.devicePixelRatio());
                const int slack = uiDesign::scmTreeMarkHitSlack;
                const int worst = worstDifferenceAtTheBestFit(shot, inDevicePixels(inWindow.adjusted(-slack, -slack, slack, slack), shot), wanted);
                const QColor ink = pSwitch->palette().color(QPalette::Active, pSwitch->foregroundRole());
                const QColor formInk = pFormBox->palette().color(QPalette::Active, pFormBox->foregroundRole());
                measured << qsl("%1: a %2x%3 box on %4, %5 apart from a form's at the best fit, its words %6px after it in %7; a form's %8px after it in %9")
                                    .arg(which, QString::number(indicator.width()), QString::number(indicator.height()), surface.name(), QString::number(worst))
                                    .arg(QString::number(gap), ink.name(), QString::number(formGap), formInk.name());

                if (indicator.size() != formIndicator.size()) {
                    misses << qsl("%1: the switch's box is %2x%3 where a form's is %4x%5")
                                      .arg(which)
                                      .arg(indicator.width())
                                      .arg(indicator.height())
                                      .arg(formIndicator.width())
                                      .arg(formIndicator.height());
                }
                if (worst > scmBoxMatchTolerance) {
                    misses << qsl("%1: the switch's box is %2 apart in some channel from a form's check box").arg(which, QString::number(worst));
                }
                if (gap != formGap) {
                    misses << qsl("%1: the switch's words stand %2px after its box where a form's stand %3px after theirs").arg(which, QString::number(gap), QString::number(formGap));
                }
                if (ink != formInk) {
                    misses << qsl("%1: the switch's words are %2 where a form's check box's are %3").arg(which, ink.name(), formInk.name());
                }
            }
        }
        qInfo().noquote() << qsl("  %1").arg(measured.join(qsl("\n  ")));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("\n  %1").arg(misses.join(qsl("\n  ")))));
    }

    // Touching, the two boxes read as one control; and nearer the search field than the tree, or the other way round,
    // the pair reads as belonging to one of them
    void test_theSwitchesStandApartAsOneBlock()
    {
        openTheVariablesView();
        QCheckBox* pHiddenSwitch = mpEditor->checkBox_displayAllVariables;
        QCheckBox* pFunctionsSwitch = mpEditor->mpCheckBox_showFunctionVariables;
        QVERIFY2(pHiddenSwitch->isVisible() && pFunctionsSwitch && pFunctionsSwitch->isVisible(), "the Variables view is not offering both switches");

        QWidget* pField = mpEditor->comboBox_searchTerms;
        const int fieldBottom = pField->mapTo(mpEditor, QPoint(0, pField->height() - 1)).y();
        const QRect upper = switchBoxInWindow(pHiddenSwitch);
        const QRect lower = switchBoxInWindow(pFunctionsSwitch);
        // The tree draws no frame, so the first thing on show in it is its first row, at the top of the viewport
        const int treeTop = viewport()->mapTo(mpEditor, QPoint()).y();
        const int aboveTheBlock = upper.top() - fieldBottom - 1;
        const int inTheBlock = lower.top() - upper.bottom() - 1;
        const int underTheBlock = treeTop - lower.bottom() - 1;
        qInfo().noquote() << qsl("  search field to the first box %1px, box to box %2px, second box to the tree %3px")
                                     .arg(QString::number(aboveTheBlock), QString::number(inTheBlock), QString::number(underTheBlock));

        QVERIFY2(inTheBlock >= scmStackedChoiceGap,
                 qPrintable(qsl("the two switches' boxes stand %1px apart where stacked check boxes stand at least %2px").arg(QString::number(inTheBlock), QString::number(scmStackedChoiceGap))));
        // A pixel either way: a box is centred in a switch that its words can make taller than the box
        QVERIFY2(std::abs(aboveTheBlock - underTheBlock) <= 1,
                 qPrintable(qsl("the switches stand %1px under the search field but %2px over the tree").arg(QString::number(aboveTheBlock), QString::number(underTheBlock))));
        QVERIFY2(std::min(aboveTheBlock, underTheBlock) > inTheBlock,
                 qPrintable(qsl("the switches stand %1px from each other and no further from what is round them, so they do not read as one block").arg(QString::number(inTheBlock))));

        // The gaps belong to the switches: hidden, they must not push the other views' trees down
        const auto backToVariables = qScopeGuard([this]() {
            openTheVariablesView();
        });
        mpEditor->slot_showTriggers();
        QCoreApplication::processEvents();
        QVERIFY2(!pHiddenSwitch->isVisible() && !pFunctionsSwitch->isVisible(), "the switches are still showing outside the Variables view");
        QVERIFY2(mpEditor->mpLayout_variableSwitches->geometry().height() == 0,
                 qPrintable(qsl("outside the Variables view the hidden switches still take %1px over the tree").arg(QString::number(mpEditor->mpLayout_variableSwitches->geometry().height()))));
    }

    void test_theTrailingEdgeSaysWhatTheValueIs()
    {
        openTheVariablesView();
        const QList<QPair<QString, QString>> expected{{qsl("myString"), qsl("\"north\"")},
                                                      {qsl("myNumber"), qsl("42")},
                                                      {qsl("myBoolean"), qsl("true")},
                                                      {qsl("myKeyed"), qsl("(2)")},
                                                      {qsl("myList"), qsl("(3)")},
                                                      {qsl("myEmpty"), QString()},
                                                      {qsl("myFunction"), qsl("function")},
                                                      {qsl("myParagraph"), qsl("\"first line\u2026\"")},
                                                      {qsl("myLeadingBreak"), qsl("\"after a break\"")}};
        QStringList wrong;
        QStringList measured;
        for (const auto& row : expected) {
            const QString preview = previewOf(variableRow(row.first));
            measured << qsl("%1 %2").arg(row.first, preview.isEmpty() ? qsl("(nothing)") : preview);
            if (preview != row.second) {
                wrong << qsl("%1 reads \"%2\" where it should read \"%3\"").arg(row.first, preview, row.second);
            }
        }
        qInfo().noquote() << qsl("  previews: %1").arg(measured.join(qsl(", ")));
        QVERIFY2(wrong.isEmpty(), qPrintable(qsl("a row does not say what its value is: %1").arg(wrong.join(qsl("; ")))));

        QTreeWidgetItem* pString = variableRow(qsl("myString"));
        selectVariable(pString);
        mpEditor->mpSourceEditorEdbeeDocument->setText(qsl("south"));
        mpEditor->saveVar();
        QCoreApplication::processEvents();
        QCOMPARE(previewOf(pString), qsl("\"south\""));

        // Put back, so the cases after this one read what the fixture wrote
        selectVariable(pString);
        mpEditor->mpSourceEditorEdbeeDocument->setText(qsl("north"));
        mpEditor->saveVar();
        QCoreApplication::processEvents();
        QCOMPARE(previewOf(pString), qsl("\"north\""));

        // The name is short and the preview sits at the trailing edge, so muted
        // ink in the last third of the row can only be the preview
        mpVariablesTree->clearSelection();
        mpVariablesTree->setCurrentItem(headingRow());
        mpVariablesTree->scrollToItem(pString);
        QCoreApplication::processEvents();
        const QRect row = mpVariablesTree->visualItemRect(pString);
        QVERIFY2(row.width() > 150, qPrintable(qsl("the panel is %1px wide, which is too narrow for this reading").arg(QString::number(row.width()))));
        const QImage shot = mpVariablesTree->grab().toImage().convertToFormat(QImage::Format_ARGB32);
        const QColor chrome = uiDesign::themeTokens().mutedText;
        int inked = 0;
        for (int y = row.top(); y <= row.bottom() && y < shot.height(); ++y) {
            for (int x = row.left() + (2 * row.width()) / 3; x <= row.right() && x < shot.width(); ++x) {
                const QColor pixel = shot.pixelColor(x, y);
                if (TestPixels::readsAs(pixel, chrome, scmInkTolerance)) {
                    ++inked;
                }
            }
        }
        qInfo().noquote() << qsl("  %1 pixels of the chrome tone were drawn in the last third of a %2px row").arg(QString::number(inked), QString::number(row.width()));
        QVERIFY2(inked > 0, "nothing is drawn at the trailing edge of the row, so the preview never reaches the panel");
    }

    // The row's own text stays the bare number: the editor reaches the variable by it
    void test_anIndexKeyIsDrawnAsAPlaceInAList()
    {
        openTheVariablesView();
        QTreeWidgetItem* pList = variableRow(qsl("myList"));
        QVERIFY(pList);
        QCOMPARE(pList->childCount(), 3);

        QStringList wrong;
        QStringList measured;
        for (int i = 0; i < pList->childCount(); ++i) {
            QTreeWidgetItem* pMember = pList->child(i);
            const QString drawn = delegate()->displayNameFor(indexOf(pMember));
            const QString wanted = qsl("[%1]").arg(pMember->text(0));
            measured << qsl("%1 as %2").arg(pMember->text(0), drawn);
            if (drawn != wanted) {
                wrong << qsl("member %1 is drawn \"%2\" where it should be drawn \"%3\"").arg(pMember->text(0), drawn, wanted);
            }
            if (!QRegularExpression(qsl("^[0-9]+$")).match(pMember->text(0)).hasMatch()) {
                wrong << qsl("the row's own text is \"%1\" rather than the bare number the editor reaches it by").arg(pMember->text(0));
            }
        }
        QTreeWidgetItem* pKeyed = variableRow(qsl("myKeyed"));
        QVERIFY(pKeyed && pKeyed->childCount() > 0);
        const QString namedMember = delegate()->displayNameFor(indexOf(pKeyed->child(0)));
        if (namedMember != pKeyed->child(0)->text(0)) {
            wrong << qsl("a member reached by name is drawn \"%1\" rather than \"%2\"").arg(namedMember, pKeyed->child(0)->text(0));
        }
        qInfo().noquote() << qsl("  index keys: %1; a named member is drawn %2").arg(measured.join(qsl(", ")), namedMember);

        QVERIFY2(wrong.isEmpty(), qPrintable(qsl("a key is not drawn for what it is: %1").arg(wrong.join(qsl("; ")))));
    }

    void test_eachRowCarriesTheMarkForItsKindOfValue()
    {
        openTheVariablesView();
        const QList<QPair<QString, QString>> expected{{qsl("myString"), qsl(":/icons/editor-type-string.svg")},
                                                      {qsl("myNumber"), qsl(":/icons/editor-type-number.svg")},
                                                      {qsl("myBoolean"), qsl(":/icons/editor-type-boolean.svg")},
                                                      {qsl("myFunction"), qsl(":/icons/editor-type-function.svg")},
                                                      {qsl("myKeyed"), qsl(":/icons/editor-variables.svg")},
                                                      {qsl("myList"), qsl(":/icons/editor-variables.svg")}};
        QStringList wrong;
        QStringList measured;
        for (const auto& row : expected) {
            const QString drawn = delegate()->typeGlyphFile(indexOf(variableRow(row.first)));
            measured << qsl("%1 %2").arg(row.first, drawn.isEmpty() ? qsl("(nothing)") : drawn.section(QChar('/'), -1));
            if (drawn != row.second) {
                wrong << qsl("%1 is marked with %2 where it should be marked with %3").arg(row.first, drawn, row.second);
            }
        }
        // A file left out of the resource list reads back as a null pixmap
        for (const QString& file : {qsl(":/icons/editor-type-string.svg"),
                                    qsl(":/icons/editor-type-number.svg"),
                                    qsl(":/icons/editor-type-boolean.svg"),
                                    qsl(":/icons/editor-type-function.svg"),
                                    qsl(":/icons/editor-type-other.svg"),
                                    qsl(":/icons/editor-hidden.svg")}) {
            if (QPixmap(file).isNull()) {
                wrong << qsl("%1 is not in the resources").arg(file);
            }
        }
        qInfo().noquote() << qsl("  type marks: %1").arg(measured.join(qsl(", ")));
        QVERIFY2(wrong.isEmpty(), qPrintable(qsl("a row is not marked for the kind of value it holds: %1").arg(wrong.join(qsl("; ")))));
    }

    void test_aHiddenVariableIsMarkedAndCounted()
    {
        openTheVariablesView();
        QTreeWidgetItem* pString = variableRow(qsl("myString"));
        QVERIFY(pString);
        const int before = hiddenGlobals();
        QLabel* pCount = countLabel();
        QVERIFY2(pCount != nullptr, "the switch that shows hidden variables carries no reading of how many there are");

        selectVariable(pString);
        QCheckBox* pHide = mpEditor->mpVarsMainArea->checkBox_variable_hidden;
        QVERIFY2(!pHide->isChecked(), "the variable this case hides is hidden already");
        pHide->click();
        QCoreApplication::processEvents();
        QCOMPARE(hiddenGlobals(), before + 1);
        qInfo().noquote() << qsl("  %1 globals were hidden before this case and the switch now reads \"%2\"").arg(QString::number(before), pCount->text());
        QCOMPARE(pCount->text(), qsl("%1 hidden").arg(before + 1));
        QVERIFY2(pCount->isVisible(), "the reading of how many variables are hidden is not being shown");
        QCOMPARE(pCount->palette().color(QPalette::WindowText).name(), uiDesign::themeTokens().mutedText.name());
        QVERIFY2(mpEditor->checkBox_displayAllVariables->accessibleName().contains(QString::number(before + 1)),
                 qPrintable(qsl("the switch is announced as \"%1\", which does not say how many are hidden").arg(mpEditor->checkBox_displayAllVariables->accessibleName())));

        mpEditor->checkBox_displayAllVariables->setChecked(true);
        QCoreApplication::processEvents();
        mpVariablesTree->expandAll();
        QTreeWidgetItem* pShown = variableRow(qsl("myString"));
        QVERIFY2(pShown != nullptr, "a hidden variable is not listed even with the switch on");
        QVERIFY2(delegate()->carriesHiddenMark(indexOf(pShown)), "a hidden variable's row carries no mark saying it is hidden");
        QVERIFY2(!delegate()->carriesHiddenMark(indexOf(variableRow(qsl("myNumber")))), "a variable that is not hidden carries the mark that says it is");

        mpEditor->checkBox_displayAllVariables->setChecked(false);
        QCoreApplication::processEvents();
        mpVariablesTree->expandAll();
        QVERIFY2(variableRow(qsl("myString")) == nullptr, "a hidden variable is still listed with the switch off");

        // Put back, since the cases after this one read the same variable
        varUnit()->removeHidden(qsl("myString"));
        openTheVariablesView();
        QVERIFY2(variableRow(qsl("myString")) != nullptr, "the variable this case hid was not put back");
        QCOMPARE(hiddenGlobals(), before);
        QVERIFY2(pCount->text() == (before > 0 ? qsl("%1 hidden").arg(before) : QString()),
                 qPrintable(qsl("the reading beside the switch says \"%1\" with %2 hidden").arg(pCount->text(), QString::number(before))));
    }

    void test_aVariableThatCannotBeKeptIsDrawnAsUnavailable()
    {
        openTheVariablesView();
        const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
        const QColor functionInk = delegate()->rowInk(indexOf(variableRow(qsl("myFunction"))), false);
        const QColor stringInk = delegate()->rowInk(indexOf(variableRow(qsl("myString"))), false);
        qInfo().noquote() << qsl("  a function's row is inked %1 and a string's %2; the quiet tone is %3 and the unavailable one %4")
                                     .arg(functionInk.name(), stringInk.name(), tokens.mutedText.name(), tokens.disabledText.name());

        QCOMPARE(functionInk.name(), tokens.disabledText.name());
        QCOMPARE(stringInk.name(), tokens.mutedText.name());

        // ReadabilityAuditTest reads widget palettes and cannot see an ink a
        // delegate paints with, so this tone's contrast floor is checked here
        const qreal ratio = uiDesign::contrastRatio(tokens.disabledText, tokens.pane);
        qInfo().noquote() << qsl("  the unavailable tone clears %1:1 on the panel").arg(QString::number(ratio, 'f', 2));
        QVERIFY2(ratio >= uiDesign::scmQuietMinimumRatio,
                 qPrintable(qsl("a variable the profile cannot keep is drawn in %1, which is %2:1 on the panel it is drawn on - under the %3:1 an unavailable word is held to")
                                    .arg(tokens.disabledText.name(), QString::number(ratio, 'f', 2), QString::number(uiDesign::scmQuietMinimumRatio, 'f', 1))));
    }

    // Grayscale icons, as in colour the braces take the old picture's colour rather than the chrome's tone
    void test_theHeadingRowCarriesTheBracesAndNoBox()
    {
        mudlet::self()->setColouredIcons(false);
        const auto restore = qScopeGuard([]() {
            mudlet::self()->setColouredIcons(true);
        });
        openTheVariablesView();
        QTreeWidgetItem* pHeading = headingRow();
        QVERIFY(pHeading);
        QCOMPARE(pHeading->text(0), qsl("Variables"));

        QVERIFY2(delegate()->dotHitRect(delegate()->rowOption(indexOf(pHeading)), indexOf(pHeading)).isNull(), "the tree's own heading row reports a box the profile could keep it by");
        QVERIFY2(delegate()->typeGlyphFile(indexOf(pHeading)).isEmpty(), "the tree's own heading row is marked as though it held a Lua value");

        // Read from initStyleOption() rather than the item: the heading is the
        // one row whose own picture the delegate hands the style
        mpVariablesTree->scrollToItem(pHeading);
        QCoreApplication::processEvents();
        QStyleOptionViewItem option = mpVariablesTree->viewItemOption();
        option.rect = mpVariablesTree->visualItemRect(pHeading);
        delegate()->initStyleOption(&option, indexOf(pHeading));
        QCOMPARE(option.decorationSize, QSize(scmMarkSize, scmMarkSize));

        const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
        const QImage onTheHeading = TestPixels::drawnAt(option.icon, scmMarkSize);
        const QImage wanted = TestPixels::drawnAt(QIcon(uiDesign::tintedGlyph(uiDesign::glyphPixmap(qsl(":/icons/editor-variables.svg")), tokens.mutedText)), scmMarkSize);
        QVERIFY2(!onTheHeading.isNull(), "the tree's heading row carries no picture at all");
        QVERIFY2(onTheHeading == wanted, "the tree's heading row does not carry the braces its sidebar row carries, inked in the tone the editor's chrome is");
    }

    // A function as a global and as a table's member, since a walk of the globals alone would pass a filter that
    // skips only globals
    void test_theFunctionsSwitchLeavesFunctionsOutAtEveryDepth()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaToolbox = { qaToolboxRun = function() return 2 end, qaToolboxLabel = \"tools\" }\n"
                                                                     "qaToolboxCall = function() return 3 end\n")),
                 "the variables this case reads could not be made");
        QCheckBox* pSwitch = mpEditor->mpCheckBox_showFunctionVariables;
        QVERIFY2(pSwitch != nullptr, "the Variables view has no switch for functions");
        const auto restore = qScopeGuard([this, pSwitch]() {
            pSwitch->setChecked(true);
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaToolbox = nil\nqaToolboxCall = nil\n"));
            openTheVariablesView();
        });
        openTheVariablesView();
        QVERIFY2(pSwitch->isVisible(), "the Variables view is not offering the switch for functions");
        QVERIFY2(pSwitch->isChecked(), "functions are left out of the Variables view before anybody asked for that");

        QStringList everyRow;
        QStringList functionRows;
        collectRows(headingRow(), QString(), everyRow, functionRows);
        for (const QString& function : {qsl("myFunction"), qsl("qaToolboxCall"), qsl("qaToolbox.qaToolboxRun")}) {
            QVERIFY2(functionRows.contains(function), qPrintable(qsl("%1 is not listed as a function with the switch on, so this case says nothing about it").arg(function)));
        }
        const QSet<QString> keptBefore = varUnit()->savedVars;

        pSwitch->setChecked(false);
        QCoreApplication::processEvents();
        QStringList rowsWithout;
        QStringList functionsWithout;
        collectRows(headingRow(), QString(), rowsWithout, functionsWithout);
        qInfo().noquote() << qsl("  %1 rows with functions shown, %2 of them functions; %3 rows without")
                                     .arg(QString::number(everyRow.size()), QString::number(functionRows.size()), QString::number(rowsWithout.size()));
        QVERIFY2(functionsWithout.isEmpty(), qPrintable(qsl("with the switch off these functions are still listed: %1").arg(functionsWithout.join(qsl(", ")))));
        QStringList expected = everyRow;
        for (const QString& function : std::as_const(functionRows)) {
            expected.removeAll(function);
        }
        QCOMPARE(rowsWithout, expected);
        QVERIFY2(varUnit()->savedVars == keptBefore, "leaving the functions out changed what the profile keeps");
        QCOMPARE(mpVariablesTree->currentItem(), headingRow());

        pSwitch->setChecked(true);
        QCoreApplication::processEvents();
        QStringList rowsAgain;
        QStringList functionsAgain;
        collectRows(headingRow(), QString(), rowsAgain, functionsAgain);
        QCOMPARE(rowsAgain, everyRow);
        QVERIFY2(varUnit()->savedVars == keptBefore, "listing the functions again changed what the profile keeps");

        mpEditor->slot_showTriggers();
        QCoreApplication::processEvents();
        QVERIFY2(!pSwitch->isVisible(), "the switch for functions is still showing outside the Variables view");
    }

    // The box and what the profile keeps agree whichever way the switch for functions stands
    void test_aTablesBoxReadsTheSameWithFunctionsLeftOut()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaOnlyFunctions = { run = function() return 2 end }\n"
                                                                     "qaMixed = { run = function() return 3 end, label = \"tools\" }\n")),
                 "the variables this case reads could not be made");
        QCheckBox* pSwitch = mpEditor->mpCheckBox_showFunctionVariables;
        QVERIFY(pSwitch);
        const auto restore = qScopeGuard([this, pSwitch]() {
            pSwitch->setChecked(true);
            varUnit()->savedVars.remove(qsl("qaOnlyFunctions"));
            varUnit()->savedVars.remove(qsl("qaMixed"));
            varUnit()->savedVars.remove(qsl("qaMixed.label"));
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaOnlyFunctions = nil\nqaMixed = nil\n"));
            openTheVariablesView();
        });
        openTheVariablesView();
        pSwitch->setChecked(false);
        QCoreApplication::processEvents();
        mpVariablesTree->expandAll();
        QCoreApplication::processEvents();

        QTreeWidgetItem* pOnlyFunctions = variableRow(qsl("qaOnlyFunctions"));
        QTreeWidgetItem* pMixed = variableRow(qsl("qaMixed"));
        QVERIFY(pOnlyFunctions && pMixed);
        QTreeWidgetItem* pRun = memberRow(pOnlyFunctions, qsl("run"));
        QVERIFY2(pRun != nullptr, "with functions left out the table has no row for its function, so its box cannot follow it");
        QVERIFY2(pRun->isHidden(), "the function's row is on show with the switch off");
        QVERIFY2(delegate()->chevronHitRect(delegate()->rowOption(indexOf(pOnlyFunctions)), indexOf(pOnlyFunctions)).isEmpty(), "a table whose members are all hidden still offers to unfold");
        QVERIFY2(!delegate()->chevronHitRect(delegate()->rowOption(indexOf(pMixed)), indexOf(pMixed)).isEmpty(), "a table with a member on show cannot be unfolded");

        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pOnlyFunctions).center());
        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pMixed).center());
        QCoreApplication::processEvents();
        const Qt::CheckState onlyFunctionsBox = pOnlyFunctions->checkState(0);
        const Qt::CheckState mixedBox = pMixed->checkState(0);
        const QSet<QString> kept = varUnit()->savedVars;
        QCOMPARE(onlyFunctionsBox, Qt::Checked);
        QVERIFY2(kept.contains(qsl("qaOnlyFunctions")), "ticking a table of functions with functions left out did not keep it");
        QCOMPARE(mixedBox, Qt::Checked);
        QVERIFY2(kept.contains(qsl("qaMixed")) && kept.contains(qsl("qaMixed.label")), "ticking a table with functions left out did not keep it and its other member");

        pSwitch->setChecked(true);
        QCoreApplication::processEvents();
        pOnlyFunctions = variableRow(qsl("qaOnlyFunctions"));
        pMixed = variableRow(qsl("qaMixed"));
        QVERIFY(pOnlyFunctions && pMixed);
        QCOMPARE(pOnlyFunctions->checkState(0), onlyFunctionsBox);
        QCOMPARE(pMixed->checkState(0), mixedBox);
        QVERIFY2(varUnit()->savedVars == kept, "listing the functions again changed what the profile keeps");
    }

    // A member the user hid has a row, hidden, so the table's box and what the profile keeps agree
    // whichever way the switch stands
    void test_aTablesBoxReadsTheSameWithHiddenMembersLeftOut()
    {
        const QStringList names{qsl("qaAllHidden"), qsl("qaAllHidden.a"), qsl("qaPartHidden"), qsl("qaPartHidden.a"), qsl("qaPartHidden.b")};
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaAllHidden = { a = { x = 1, y = 2 } }\nqaPartHidden = { a = 1, b = 2 }\n")), "the variables this case reads could not be made");
        QCheckBox* pShowHidden = mpEditor->checkBox_displayAllVariables;
        const auto restore = qScopeGuard([this, pShowHidden, names]() {
            pShowHidden->setChecked(false);
            for (const QString& name : names + QStringList{qsl("qaAllHidden.a.x"), qsl("qaAllHidden.a.y")}) {
                varUnit()->savedVars.remove(name);
                varUnit()->removeHidden(name);
            }
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaAllHidden = nil\nqaPartHidden = nil\n"));
            openTheVariablesView();
        });
        openTheVariablesView();
        QVERIFY(!pShowHidden->isChecked());
        for (const QString& table : {qsl("qaAllHidden"), qsl("qaPartHidden")}) {
            QTreeWidgetItem* pTable = variableRow(table);
            QVERIFY(pTable);
            QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pTable).center());
            QCoreApplication::processEvents();
            QTreeWidgetItem* pMember = memberRow(variableRow(table), qsl("a"));
            QVERIFY(pMember);
            varUnit()->addHidden(mpVariablesTree->variableForRow(varUnit(), pMember), 1);
        }
        const QSet<QString> kept = varUnit()->savedVars;
        for (const QString& name : names) {
            QVERIFY2(kept.contains(name), qPrintable(qsl("ticking the table and hiding its member did not leave %1 kept").arg(name)));
        }
        openTheVariablesView();

        QTreeWidgetItem* pAllHidden = variableRow(qsl("qaAllHidden"));
        QTreeWidgetItem* pPartHidden = variableRow(qsl("qaPartHidden"));
        QVERIFY(pAllHidden && pPartHidden);
        QTreeWidgetItem* pHiddenMember = memberRow(pAllHidden, qsl("a"));
        QVERIFY2(pHiddenMember != nullptr, "with hidden variables left out the table has no row for its kept hidden member, so its box cannot follow it");
        QVERIFY2(pHiddenMember->isHidden() && memberRow(pPartHidden, qsl("a"))->isHidden(), "a hidden member's row is on show with the switch off");
        QCOMPARE(pHiddenMember->childCount(), 0);
        QVERIFY2(delegate()->chevronHitRect(delegate()->rowOption(indexOf(pAllHidden)), indexOf(pAllHidden)).isEmpty(), "a table whose members are all hidden still offers to unfold");
        QCOMPARE(pAllHidden->checkState(0), Qt::Checked);
        QCOMPARE(pPartHidden->checkState(0), Qt::Checked);
        for (const QString& table : {qsl("qaAllHidden"), qsl("qaPartHidden")}) {
            const QString misses = boxesAgainstTheSave(table);
            QVERIFY2(misses.isEmpty(), qPrintable(qsl("with hidden variables left out, %1").arg(misses)));
        }

        pShowHidden->setChecked(true);
        QCoreApplication::processEvents();
        pAllHidden = variableRow(qsl("qaAllHidden"));
        pPartHidden = variableRow(qsl("qaPartHidden"));
        QVERIFY(pAllHidden && pPartHidden);
        QCOMPARE(pAllHidden->checkState(0), Qt::Checked);
        QCOMPARE(pPartHidden->checkState(0), Qt::Checked);
        QVERIFY2(varUnit()->savedVars == kept, "listing the hidden variables again changed what the profile keeps");
        for (const QString& table : {qsl("qaAllHidden"), qsl("qaPartHidden")}) {
            const QString misses = boxesAgainstTheSave(table);
            QVERIFY2(misses.isEmpty(), qPrintable(qsl("with hidden variables shown, %1").arg(misses)));
        }
    }

    // A hidden member without an entry of its own goes into the save with its table, so it has a row, hidden, for the
    // table's box to follow; left out, it takes the table's box to a dash
    void test_aHiddenMemberWithoutAnEntryRidesAlongAndHasARow()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaOnlyHidden = { h = 1 }\nqaWithHidden = { h = 1, plain = 2 }\n")), "the variables this case reads could not be made");
        QCheckBox* pHide = mpEditor->mpVarsMainArea->checkBox_variable_hidden;
        const QSet<QString> leftOutBefore = varUnit()->leftOutVars;
        const auto restore = qScopeGuard([this, leftOutBefore]() {
            for (const QString& name : {qsl("qaOnlyHidden"), qsl("qaOnlyHidden.h"), qsl("qaWithHidden"), qsl("qaWithHidden.h"), qsl("qaWithHidden.plain")}) {
                varUnit()->savedVars.remove(name);
                varUnit()->removeHidden(name);
            }
            varUnit()->leftOutVars = leftOutBefore;
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaOnlyHidden = nil\nqaWithHidden = nil\n"));
            openTheVariablesView();
        });
        openTheVariablesView();
        QVERIFY(!mpEditor->checkBox_displayAllVariables->isChecked());
        for (const QString& table : {qsl("qaOnlyHidden"), qsl("qaWithHidden")}) {
            QTreeWidgetItem* pMember = memberRow(variableRow(table), qsl("h"));
            QVERIFY(pMember);
            selectVariable(pMember);
            pHide->click();
            QCoreApplication::processEvents();
        }
        varUnit()->savedVars.unite({qsl("qaOnlyHidden"), qsl("qaWithHidden"), qsl("qaWithHidden.plain")});
        QVERIFY(!varUnit()->savedVars.contains(qsl("qaOnlyHidden.h")) && !varUnit()->savedVars.contains(qsl("qaWithHidden.h")));
        openTheVariablesView();

        QTreeWidgetItem* pOnlyHidden = variableRow(qsl("qaOnlyHidden"));
        QTreeWidgetItem* pWithHidden = variableRow(qsl("qaWithHidden"));
        QVERIFY(pOnlyHidden && pWithHidden);
        for (QTreeWidgetItem* pTable : {pOnlyHidden, pWithHidden}) {
            QTreeWidgetItem* pHidden = memberRow(pTable, qsl("h"));
            QVERIFY2(pHidden && pHidden->isHidden(), qPrintable(qsl("%1's hidden member has no hidden row for the table's box to follow").arg(pTable->text(0))));
            QCOMPARE(pHidden->checkState(0), Qt::Checked);
            QCOMPARE(pTable->checkState(0), Qt::Checked);
        }
        QCOMPARE(writtenPaths(qsl("qaOnlyHidden")), QStringList({qsl("qaOnlyHidden"), qsl("qaOnlyHidden.h")}));
        QCOMPARE(writtenPaths(qsl("qaWithHidden")), QStringList({qsl("qaWithHidden"), qsl("qaWithHidden.h"), qsl("qaWithHidden.plain")}));
        const QSet<QString> kept = varUnit()->savedVars;

        selectVariable(pOnlyHidden);
        selectVariable(pWithHidden);
        selectVariable(pOnlyHidden);
        selectVariable(pWithHidden);
        QVERIFY2(varUnit()->savedVars == kept, qPrintable(qsl("choosing rows changed what the profile keeps - %1").arg(keptChanges(kept, varUnit()->savedVars))));
        for (const QString& table : {qsl("qaOnlyHidden"), qsl("qaWithHidden")}) {
            const QString misses = boxesAgainstTheSave(table);
            QVERIFY2(misses.isEmpty(), qPrintable(qsl("with the hidden members going along, %1").arg(misses)));
        }

        varUnit()->leftOutVars.unite({qsl("qaOnlyHidden.h"), qsl("qaWithHidden.h")});
        openTheVariablesView();
        pOnlyHidden = variableRow(qsl("qaOnlyHidden"));
        pWithHidden = variableRow(qsl("qaWithHidden"));
        QVERIFY(pOnlyHidden && pWithHidden);
        QCOMPARE(writtenPaths(qsl("qaOnlyHidden")), QStringList({qsl("qaOnlyHidden")}));
        QCOMPARE(writtenPaths(qsl("qaWithHidden")), QStringList({qsl("qaWithHidden"), qsl("qaWithHidden.plain")}));
        QCOMPARE(pOnlyHidden->checkState(0), Qt::PartiallyChecked);
        QCOMPARE(pWithHidden->checkState(0), Qt::PartiallyChecked);
        for (const QString& table : {qsl("qaOnlyHidden"), qsl("qaWithHidden")}) {
            const QString misses = boxesAgainstTheSave(table);
            QVERIFY2(misses.isEmpty(), qPrintable(qsl("with the hidden members left out, %1").arg(misses)));
        }
    }

    // A row is ticked along with its table, and a tick on one of Mudlet's own tables writes all of it into the profile
    void test_aHiddenTableOfMudletsOwnGetsNoRowUnderAUsersTable()
    {
        const QSet<QString> hiddenBefore = varUnit()->hidden;
        const QSet<const void*> hiddenTablesBefore = varUnit()->hiddenTables;
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaInternalApi = { field = 1 }\n")), "the variables this case reads could not be made");
        // The hiding half of what Host::hideMudletsVariables() does at profile load
        mpHost->getLuaInterface()->getVars(true);
        // Dropped as a global, so the walk first meets the table under the user's name whatever order it takes
        QVERIFY(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaApiHolder = { plain = 1, api = qaInternalApi }\nqaInternalApi = nil\n")));
        const auto restore = qScopeGuard([this, hiddenBefore, hiddenTablesBefore]() {
            for (const QString& name : {qsl("qaApiHolder"), qsl("qaApiHolder.plain"), qsl("qaApiHolder.api"), qsl("qaApiHolder.api.field")}) {
                varUnit()->savedVars.remove(name);
            }
            varUnit()->hidden = hiddenBefore;
            varUnit()->hiddenTables = hiddenTablesBefore;
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaApiHolder = nil\nqaInternalApi = nil\n"));
            openTheVariablesView();
        });
        openTheVariablesView();
        QVERIFY(!mpEditor->checkBox_displayAllVariables->isChecked());

        QTreeWidgetItem* pHolder = variableRow(qsl("qaApiHolder"));
        QVERIFY2(pHolder != nullptr, "the table this case ticks is not listed");
        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pHolder).center());
        QCoreApplication::processEvents();
        QVERIFY2(varUnit()->savedVars.contains(qsl("qaApiHolder")) && varUnit()->savedVars.contains(qsl("qaApiHolder.plain")), "ticking the table did not keep it and its plain member");

        // Only a kept table's second name for another table is read at all, so the member is first there to give a row to now
        openTheVariablesView();
        pHolder = variableRow(qsl("qaApiHolder"));
        QVERIFY(pHolder);
        bool memberWasRead = false;
        if (TVar* pHolderVariable = mpVariablesTree->variableForRow(varUnit(), pHolder)) {
            for (TVar* pMember : pHolderVariable->getChildren(false)) {
                memberWasRead = memberWasRead || (pMember->getName() == qsl("api") && varUnit()->isHidden(pMember));
            }
        }
        QVERIFY2(memberWasRead, "Mudlet's table was not read as a hidden member of the user's table, so this case says nothing about its row");
        QVERIFY2(memberRow(pHolder, qsl("plain")) != nullptr, "the table's plain member is not listed");
        QVERIFY2(memberRow(pHolder, qsl("api")) == nullptr, "one of Mudlet's own tables has a row under the user's table, where a tick on the table reaches it");

        // Off and on again, which hands the tick to every row under the table
        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pHolder).center());
        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pHolder).center());
        QCoreApplication::processEvents();
        QVERIFY2(varUnit()->savedVars.contains(qsl("qaApiHolder")), "ticking the table again did not keep it");
        QVERIFY2(!varUnit()->savedVars.contains(qsl("qaApiHolder.api")) && !varUnit()->savedVars.contains(qsl("qaApiHolder.api.field")), "ticking the table enrolled one of Mudlet's own tables");
    }

    // With hidden variables shown, a kept table's hidden member without an entry of its own has a row on show. The
    // save writes that member with its table, so its box is ticked, and choosing rows changes nothing the profile keeps
    void test_choosingRowsOfAKeptTableWithAHiddenMemberChangesNothing()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaShownHidden = { h = 1, plain = 2 }\n")), "the variables this case reads could not be made");
        QCheckBox* pShowHidden = mpEditor->checkBox_displayAllVariables;
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const auto restore = qScopeGuard([this, pShowHidden, keptBefore]() {
            pShowHidden->setChecked(false);
            varUnit()->savedVars = keptBefore;
            varUnit()->removeHidden(qsl("qaShownHidden.h"));
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaShownHidden = nil\n"));
            openTheVariablesView();
        });
        openTheVariablesView();
        varUnit()->addHidden(qsl("qaShownHidden.h"));
        varUnit()->savedVars.unite({qsl("qaShownHidden"), qsl("qaShownHidden.plain")});
        pShowHidden->setChecked(true);
        QCoreApplication::processEvents();
        openTheVariablesView();

        QTreeWidgetItem* pTable = variableRow(qsl("qaShownHidden"));
        QVERIFY(pTable);
        QTreeWidgetItem* pHidden = memberRow(pTable, qsl("h"));
        QTreeWidgetItem* pPlain = memberRow(pTable, qsl("plain"));
        QVERIFY2(pHidden && !pHidden->isHidden(), "with hidden variables shown the table's hidden member is not on show, so this case says nothing");
        QVERIFY(pPlain);
        QCOMPARE(pHidden->checkState(0), Qt::Checked);
        QCOMPARE(pPlain->checkState(0), Qt::Checked);
        QCOMPARE(pTable->checkState(0), Qt::Checked);
        const QStringList everything{qsl("qaShownHidden"), qsl("qaShownHidden.h"), qsl("qaShownHidden.plain")};
        QCOMPARE(writtenPaths(qsl("qaShownHidden")), everything);
        const QSet<QString> kept = varUnit()->savedVars;

        selectVariable(pTable);
        QVERIFY2(varUnit()->savedVars.contains(qsl("qaShownHidden")), "choosing a kept table dropped it from what the profile keeps");

        selectVariable(pPlain);
        selectVariable(pHidden);
        selectVariable(pTable);
        QVERIFY2(varUnit()->savedVars == kept, qPrintable(qsl("choosing rows changed what the profile keeps - %1").arg(keptChanges(kept, varUnit()->savedVars))));
        QCOMPARE(writtenPaths(qsl("qaShownHidden")), everything);
        QCOMPARE(pHidden->checkState(0), Qt::Checked);
        QCOMPARE(pPlain->checkState(0), Qt::Checked);
        const QString misses = boxesAgainstTheSave(qsl("qaShownHidden"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("once rows were chosen, %1").arg(misses)));
    }

    // Members of a kept table go into the save with it without entries of their own, so their boxes are ticked
    void test_membersRidingAlongWithAKeptTableAreTicked()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaRideAlong = { a = 1, b = 2 }\n")), "the variables this case reads could not be made");
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const auto restore = qScopeGuard([this, keptBefore]() {
            varUnit()->savedVars = keptBefore;
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaRideAlong = nil\n"));
            openTheVariablesView();
        });
        varUnit()->savedVars.insert(qsl("qaRideAlong"));
        openTheVariablesView();

        QTreeWidgetItem* pTable = variableRow(qsl("qaRideAlong"));
        QVERIFY(pTable);
        QTreeWidgetItem* pA = memberRow(pTable, qsl("a"));
        QTreeWidgetItem* pB = memberRow(pTable, qsl("b"));
        QVERIFY(pA && pB);
        QCOMPARE(pA->checkState(0), Qt::Checked);
        QCOMPARE(pB->checkState(0), Qt::Checked);
        QCOMPARE(pTable->checkState(0), Qt::Checked);
        const QSet<QString> kept = varUnit()->savedVars;

        selectVariable(pTable);
        selectVariable(pA);
        selectVariable(pTable);
        QVERIFY2(varUnit()->savedVars == kept, qPrintable(qsl("choosing rows changed what the profile keeps - %1").arg(keptChanges(kept, varUnit()->savedVars))));
        QCOMPARE(pA->checkState(0), Qt::Checked);
        QCOMPARE(pB->checkState(0), Qt::Checked);
        QCOMPARE(pTable->checkState(0), Qt::Checked);
    }

    // A kept table of functions holds nothing more the save could write, so its box reads ticked rather than
    // the empty box Qt works out from the function rows
    void test_aKeptTableOfFunctionsIsTicked()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaOnlyRun = { run = function() return 1 end }\n")), "the variables this case reads could not be made");
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const auto restore = qScopeGuard([this, keptBefore]() {
            varUnit()->savedVars = keptBefore;
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaOnlyRun = nil\n"));
            openTheVariablesView();
        });
        varUnit()->savedVars.insert(qsl("qaOnlyRun"));
        openTheVariablesView();

        QTreeWidgetItem* pTable = variableRow(qsl("qaOnlyRun"));
        QVERIFY(pTable);
        QTreeWidgetItem* pRun = memberRow(pTable, qsl("run"));
        QVERIFY2(pRun != nullptr, "the table's function has no row, so the table's box has nothing to follow and this case says nothing");
        QCOMPARE(pRun->checkState(0), Qt::Unchecked);
        QCOMPARE(pTable->checkState(0), Qt::Checked);
        const QSet<QString> kept = varUnit()->savedVars;

        selectVariable(pTable);
        selectVariable(pRun);
        selectVariable(pTable);
        QVERIFY2(varUnit()->savedVars == kept, qPrintable(qsl("choosing rows changed what the profile keeps - %1").arg(keptChanges(kept, varUnit()->savedVars))));
        QCOMPARE(pRun->checkState(0), Qt::Unchecked);
        QCOMPARE(pTable->checkState(0), Qt::Checked);
    }

    // A table inside a kept table goes into the save with it, as an empty table when its only member is left out
    void test_aTableRidingAlongWithNothingTickedUnderItShowsADash()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaOuter = { sub = { out = 1 } }\n")), "the variables for this case could not be made");
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const QSet<QString> leftOutBefore = varUnit()->leftOutVars;
        const auto restore = qScopeGuard([this, keptBefore, leftOutBefore]() {
            varUnit()->savedVars = keptBefore;
            varUnit()->leftOutVars = leftOutBefore;
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaOuter = nil\n"));
            openTheVariablesView();
        });
        varUnit()->leftOutVars.insert(qsl("qaOuter.sub.out"));
        varUnit()->savedVars.insert(qsl("qaOuter"));
        openTheVariablesView();

        QTreeWidgetItem* pOuter = variableRow(qsl("qaOuter"));
        QTreeWidgetItem* pSub = memberRow(pOuter, qsl("sub"));
        QVERIFY(pOuter && pSub);
        QTreeWidgetItem* pLeftOut = memberRow(pSub, qsl("out"));
        QVERIFY2(pLeftOut != nullptr, "the inner table's member has no row, so this case has nothing to check");
        QCOMPARE(pLeftOut->checkState(0), Qt::Unchecked);
        QCOMPARE(pSub->checkState(0), Qt::PartiallyChecked);
        QCOMPARE(pOuter->checkState(0), Qt::PartiallyChecked);
        QCOMPARE(writtenPaths(qsl("qaOuter")), QStringList({qsl("qaOuter"), qsl("qaOuter.sub")}));
        const QSet<QString> kept = varUnit()->savedVars;
        const QSet<QString> leftOut = varUnit()->leftOutVars;

        selectVariable(pSub);
        selectVariable(pLeftOut);
        selectVariable(pSub);
        QVERIFY2(varUnit()->savedVars == kept, qPrintable(qsl("choosing rows changed what the profile keeps - %1").arg(keptChanges(kept, varUnit()->savedVars))));
        QVERIFY2(varUnit()->leftOutVars == leftOut, qPrintable(qsl("choosing rows changed what is left out - %1").arg(keptChanges(leftOut, varUnit()->leftOutVars))));
        QCOMPARE(pSub->checkState(0), Qt::PartiallyChecked);
        const QString misses = boxesAgainstTheSave(qsl("qaOuter"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("once rows were chosen, %1").arg(misses)));
    }

    // A global holding a value no save can carry is written with only the members that have entries of
    // their own, so a member without one has a clear box
    void test_noMemberRidesAlongWithAGlobalHoldingAFunction()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaFenced = { f = function() return 1 end, plain = 1 }\n")), "the variables this case reads could not be made");
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const auto restore = qScopeGuard([this, keptBefore]() {
            varUnit()->savedVars = keptBefore;
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaFenced = nil\n"));
            openTheVariablesView();
        });
        varUnit()->savedVars.insert(qsl("qaFenced"));
        openTheVariablesView();

        QTreeWidgetItem* pTable = variableRow(qsl("qaFenced"));
        QVERIFY(pTable);
        QTreeWidgetItem* pPlain = memberRow(pTable, qsl("plain"));
        QTreeWidgetItem* pFunction = memberRow(pTable, qsl("f"));
        QVERIFY(pPlain && pFunction);
        QCOMPARE(pPlain->checkState(0), Qt::Unchecked);
        QCOMPARE(pFunction->checkState(0), Qt::Unchecked);
        QVERIFY2(pTable->checkState(0) != Qt::Unchecked, "a table the profile keeps shows as not kept");
        const QSet<QString> kept = varUnit()->savedVars;

        selectVariable(pTable);
        selectVariable(pPlain);
        selectVariable(pTable);
        QVERIFY2(varUnit()->savedVars == kept, qPrintable(qsl("choosing rows changed what the profile keeps - %1").arg(keptChanges(kept, varUnit()->savedVars))));
        QCOMPARE(pPlain->checkState(0), Qt::Unchecked);
        QVERIFY(pTable->checkState(0) != Qt::Unchecked);
    }

    // Choosing a row is not a click on its box
    void test_choosingAVariableLeavesWhatIsKeptAlone()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaKeptLeaf = \"kept\"\nqaFreeLeaf = 7\n")), "the variables this case reads could not be made");
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const auto restore = qScopeGuard([this, keptBefore]() {
            varUnit()->savedVars = keptBefore;
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaKeptLeaf = nil\nqaFreeLeaf = nil\n"));
            openTheVariablesView();
        });
        varUnit()->savedVars.insert(qsl("qaKeptLeaf"));
        openTheVariablesView();

        QTreeWidgetItem* pKept = variableRow(qsl("qaKeptLeaf"));
        QTreeWidgetItem* pFree = variableRow(qsl("qaFreeLeaf"));
        QVERIFY(pKept && pFree);
        QCOMPARE(pKept->checkState(0), Qt::Checked);
        QCOMPARE(pFree->checkState(0), Qt::Unchecked);
        const QSet<QString> kept = varUnit()->savedVars;

        selectVariable(pKept);
        selectVariable(pFree);
        selectVariable(pKept);
        selectVariable(pFree);
        QVERIFY2(varUnit()->savedVars == kept, qPrintable(qsl("choosing rows changed what the profile keeps - %1").arg(keptChanges(kept, varUnit()->savedVars))));
        QCOMPARE(pKept->checkState(0), Qt::Checked);
        QCOMPARE(pFree->checkState(0), Qt::Unchecked);
    }

    // Hiding is about the view only: a member hidden in a table the save writes stays in the save, as do the rows
    // under it, and its box stays ticked
    void test_hidingAMemberSavedWithItsTableKeepsItInTheSave()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaHideRide = { a = 1, b = 2, c = 3, t = { x = 1 } }\n")), "the variables this case reads could not be made");
        QCheckBox* pHide = mpEditor->mpVarsMainArea->checkBox_variable_hidden;
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const auto restore = qScopeGuard([this, keptBefore]() {
            varUnit()->savedVars = keptBefore;
            varUnit()->removeHidden(qsl("qaHideRide.c"));
            varUnit()->removeHidden(qsl("qaHideRide.t"));
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaHideRide = nil\n"));
            openTheVariablesView();
        });
        varUnit()->savedVars.insert(qsl("qaHideRide"));
        varUnit()->savedVars.insert(qsl("qaHideRide.a"));
        openTheVariablesView();
        const QStringList everything{qsl("qaHideRide"), qsl("qaHideRide.a"), qsl("qaHideRide.b"), qsl("qaHideRide.c"), qsl("qaHideRide.t"), qsl("qaHideRide.t.x")};
        QCOMPARE(writtenPaths(qsl("qaHideRide")), everything);
        const QSet<QString> kept = varUnit()->savedVars;
        const QSet<QString> leftOut = varUnit()->leftOutVars;

        for (const QString& member : {qsl("c"), qsl("t")}) {
            QTreeWidgetItem* pMember = memberRow(variableRow(qsl("qaHideRide")), member);
            QVERIFY(pMember);
            selectVariable(pMember);
            QVERIFY(!pHide->isChecked());
            pHide->click();
            QCoreApplication::processEvents();
            QCOMPARE(pMember->checkState(0), Qt::Checked);
        }
        QVERIFY2(varUnit()->savedVars == kept, qPrintable(qsl("hiding members changed what the profile keeps - %1").arg(keptChanges(kept, varUnit()->savedVars))));
        QVERIFY2(varUnit()->leftOutVars == leftOut, qPrintable(qsl("hiding members changed what is left out - %1").arg(keptChanges(leftOut, varUnit()->leftOutVars))));
        QCOMPARE(writtenPaths(qsl("qaHideRide")), everything);
        QString misses = boxesAgainstTheSave(qsl("qaHideRide"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("with members hidden, %1").arg(misses)));

        QTreeWidgetItem* pTable = variableRow(qsl("qaHideRide"));
        selectVariable(memberRow(pTable, qsl("a")));
        selectVariable(memberRow(pTable, qsl("t")));
        selectVariable(pTable);
        QVERIFY2(varUnit()->savedVars == kept, qPrintable(qsl("choosing rows changed what the profile keeps - %1").arg(keptChanges(kept, varUnit()->savedVars))));
        QCOMPARE(writtenPaths(qsl("qaHideRide")), everything);
        misses = boxesAgainstTheSave(qsl("qaHideRide"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("once rows were chosen, %1").arg(misses)));

        // Rebuilt with hidden variables left out, which gives the hidden members rows of their own, out of sight
        openTheVariablesView();
        QCOMPARE(writtenPaths(qsl("qaHideRide")), everything);
        misses = boxesAgainstTheSave(qsl("qaHideRide"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("once the tree was rebuilt, %1").arg(misses)));

        pTable = variableRow(qsl("qaHideRide"));
        QTreeWidgetItem* pC = memberRow(pTable, qsl("c"));
        QVERIFY(pC);
        selectVariable(pC);
        QVERIFY(pHide->isChecked());
        pHide->click();
        QCoreApplication::processEvents();
        QVERIFY2(varUnit()->savedVars == kept, qPrintable(qsl("showing a member again changed what the profile keeps - %1").arg(keptChanges(kept, varUnit()->savedVars))));
        QCOMPARE(writtenPaths(qsl("qaHideRide")), everything);
        misses = boxesAgainstTheSave(qsl("qaHideRide"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("with a member shown again, %1").arg(misses)));
    }

    // A profile load gives every member an entry of its own. Unticking such a member takes its entry out and puts it on
    // the left-out list, with nothing said; hiding it then changes nothing the save writes, and a tick puts it back
    void test_untickingAMemberWithAnEntryOfItsOwnLeavesItOut()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaHideLoaded = { a = 1, b = 2, t = { x = 1 } }\n")), "the variables this case reads could not be made");
        QCheckBox* pHide = mpEditor->mpVarsMainArea->checkBox_variable_hidden;
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const QSet<QString> leftOutBefore = varUnit()->leftOutVars;
        const auto restore = qScopeGuard([this, keptBefore, leftOutBefore]() {
            varUnit()->savedVars = keptBefore;
            varUnit()->leftOutVars = leftOutBefore;
            varUnit()->removeHidden(qsl("qaHideLoaded.b"));
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaHideLoaded = nil\n"));
            openTheVariablesView();
        });
        const QStringList everything{qsl("qaHideLoaded"), qsl("qaHideLoaded.a"), qsl("qaHideLoaded.b"), qsl("qaHideLoaded.t"), qsl("qaHideLoaded.t.x")};
        for (const QString& name : everything) {
            varUnit()->savedVars.insert(name);
        }
        openTheVariablesView();
        QCOMPARE(writtenPaths(qsl("qaHideLoaded")), everything);
        const QSet<QString> kept = varUnit()->savedVars;
        QSet<QString> withoutB = kept;
        withoutB.remove(qsl("qaHideLoaded.b"));
        const QStringList writtenWithoutB{qsl("qaHideLoaded"), qsl("qaHideLoaded.a"), qsl("qaHideLoaded.t"), qsl("qaHideLoaded.t.x")};

        QTreeWidgetItem* pTable = variableRow(qsl("qaHideLoaded"));
        QTreeWidgetItem* pB = memberRow(pTable, qsl("b"));
        QVERIFY(pB);
        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pB).center());
        QCoreApplication::processEvents();
        QCOMPARE(pB->checkState(0), Qt::Unchecked);
        QCOMPARE(pTable->checkState(0), Qt::PartiallyChecked);
        QVERIFY2(varUnit()->savedVars == withoutB, qPrintable(qsl("unticking b did not take out its entry alone - %1").arg(keptChanges(kept, varUnit()->savedVars))));
        QVERIFY2(varUnit()->leftOutVars == leftOutBefore + QSet<QString>{qsl("qaHideLoaded.b")},
                 qPrintable(qsl("unticking b did not leave out just b - %1").arg(keptChanges(leftOutBefore, varUnit()->leftOutVars))));
        QCOMPARE(writtenPaths(qsl("qaHideLoaded")), writtenWithoutB);
        QString misses = boxesAgainstTheSave(qsl("qaHideLoaded"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("with b unticked, %1").arg(misses)));
        QVERIFY2(mpEditor->mpSystemMessageArea->isHidden() || !mpEditor->systemMessage().contains(qsl("\"b\"")),
                 qPrintable(qsl("the editor showed a message about an untick that did what its box showed: \"%1\"").arg(mpEditor->systemMessage())));

        selectVariable(pB);
        QVERIFY(!pHide->isChecked());
        pHide->click();
        QCoreApplication::processEvents();
        QVERIFY2(varUnit()->savedVars == withoutB, qPrintable(qsl("hiding b changed what the profile keeps - %1").arg(keptChanges(withoutB, varUnit()->savedVars))));
        QVERIFY2(varUnit()->leftOutVars == leftOutBefore + QSet<QString>{qsl("qaHideLoaded.b")},
                 qPrintable(qsl("hiding b changed what is left out - %1").arg(keptChanges(leftOutBefore, varUnit()->leftOutVars))));
        QCOMPARE(writtenPaths(qsl("qaHideLoaded")), writtenWithoutB);
        misses = boxesAgainstTheSave(qsl("qaHideLoaded"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("with b unticked and hidden, %1").arg(misses)));

        selectVariable(pB);
        QVERIFY(pHide->isChecked());
        pHide->click();
        QCoreApplication::processEvents();
        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pB).center());
        QCoreApplication::processEvents();
        QCOMPARE(pB->checkState(0), Qt::Checked);
        QVERIFY2(varUnit()->savedVars == kept, qPrintable(qsl("ticking b again did not put its entry back alone - %1").arg(keptChanges(kept, varUnit()->savedVars))));
        QVERIFY2(varUnit()->leftOutVars == leftOutBefore, qPrintable(qsl("ticking b again did not take it off the left-out list - %1").arg(keptChanges(leftOutBefore, varUnit()->leftOutVars))));
        QCOMPARE(writtenPaths(qsl("qaHideLoaded")), everything);
        misses = boxesAgainstTheSave(qsl("qaHideLoaded"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("with b ticked again, %1").arg(misses)));
    }

    // qaTwins[5] and qaTwins["5"] read the same in a dotted path, as do qaTwins["a.b"] and qaTwins.a.b
    void test_untickingAMemberKeepsTheOneReadingTheSame()
    {
        const QString lua = qsl("qaTwins = { ['5'] = 'text', ['a.b'] = 'dotted', a = { b = 'nested' } } qaTwins[5] = 'number'\n");
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(lua), "the variables this case reads could not be made");
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const QSet<QString> leftOutBefore = varUnit()->leftOutVars;
        const QSet<QString> hiddenByUserBefore = varUnit()->hiddenByUser;
        const QSet<QString> hiddenBefore = varUnit()->hidden;
        const QSet<const void*> hiddenTablesBefore = varUnit()->hiddenTables;
        const auto restore = qScopeGuard([this, keptBefore, leftOutBefore, hiddenByUserBefore, hiddenBefore, hiddenTablesBefore]() {
            varUnit()->savedVars = keptBefore;
            varUnit()->leftOutVars = leftOutBefore;
            varUnit()->hiddenByUser = hiddenByUserBefore;
            varUnit()->hidden = hiddenBefore;
            varUnit()->hiddenTables = hiddenTablesBefore;
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaTwins = nil\n"));
            openTheVariablesView();
        });
        const auto click = [this](QTreeWidgetItem* pRow) {
            QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pRow).center());
            QCoreApplication::processEvents();
        };
        const auto memberKeyed = [this](QTreeWidgetItem* pTable, const int keyType) -> QTreeWidgetItem* {
            for (int i = 0; i < pTable->childCount(); ++i) {
                TVar* pVariable = mpEditor->treeWidget_variables->variableForRow(varUnit(), pTable->child(i));
                if (pVariable->getName() == qsl("5") && pVariable->getKeyType() == keyType) {
                    return pTable->child(i);
                }
            }
            return nullptr;
        };
        openTheVariablesView();
        QTreeWidgetItem* pTable = variableRow(qsl("qaTwins"));
        QVERIFY(pTable);
        click(pTable);
        QCOMPARE(writtenPaths(qsl("qaTwins")).size(), 6);
        QTreeWidgetItem* pNumber = memberKeyed(pTable, LUA_TNUMBER);
        QTreeWidgetItem* pDotted = memberRow(pTable, qsl("a.b"));
        QVERIFY(pNumber && pDotted);
        click(pNumber);
        click(pDotted);

        const QByteArray save = savedVariables();
        QVERIFY(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaTwins = nil\n")));
        varUnit()->savedVars = keptBefore;
        varUnit()->leftOutVars = leftOutBefore;
        QVERIFY2(loadVariables(save), "the saved variables could not be loaded");
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("assert(qaTwins['5'] == 'text' and qaTwins.a.b == 'nested')\n")), "unticking a member lost the one reading the same");
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("assert(qaTwins[5] == nil and qaTwins['a.b'] == nil)\n")), "an unticked member was saved");
        // As the profile's scripts would make them again
        QVERIFY(mpHost->mLuaInterpreter.compileAndExecuteScript(lua));
        openTheVariablesView();
        QCOMPARE(writtenPaths(qsl("qaTwins")), (QStringList{qsl("qaTwins"), qsl("qaTwins.5"), qsl("qaTwins.a"), qsl("qaTwins.a.b")}));
        pTable = variableRow(qsl("qaTwins"));
        QVERIFY(pTable);
        pNumber = memberKeyed(pTable, LUA_TNUMBER);
        QTreeWidgetItem* pText = memberKeyed(pTable, LUA_TSTRING);
        QVERIFY(pNumber && pText);
        QCOMPARE(pNumber->checkState(0), Qt::Unchecked);
        QCOMPARE(pText->checkState(0), Qt::Checked);
    }

    // A profile load hides everything Lua holds and then shows what the profile saves again, and a member the user hid
    // before the load is hidden by the user alone after it, as in the session it was hidden in: unticking it leaves it
    // out, its row is there for its table's box to follow, and the session after that keeps it out too
    void test_untickingAMemberHiddenBeforeAReloadLeavesItOut()
    {
        const auto ours = [](const QString& name) {
            return name == QLatin1String("qaReloadHide") || name.startsWith(QLatin1String("qaReloadHide."));
        };
        // Everything about the table a session holds that the next one only has once the load or a script brings it
        const auto endTheSession = [this, ours]() {
            varUnit()->savedVars.removeIf(ours);
            varUnit()->leftOutVars.removeIf(ours);
            const QSet<QString> hiddenNames = varUnit()->hidden + varUnit()->hiddenByUser;
            for (const QString& name : hiddenNames) {
                if (ours(name)) {
                    varUnit()->removeHidden(name);
                }
            }
            return mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaReloadHide = nil\n"));
        };
        QCheckBox* pHide = mpEditor->mpVarsMainArea->checkBox_variable_hidden;
        QCheckBox* pShowHidden = mpEditor->checkBox_displayAllVariables;
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const QSet<QString> leftOutBefore = varUnit()->leftOutVars;
        const QSet<QString> hiddenByUserBefore = varUnit()->hiddenByUser;
        const QSet<QString> hiddenBefore = varUnit()->hidden;
        const QSet<const void*> hiddenTablesBefore = varUnit()->hiddenTables;
        const auto restore = qScopeGuard([this, pShowHidden, keptBefore, leftOutBefore, hiddenByUserBefore, hiddenBefore, hiddenTablesBefore]() {
            pShowHidden->setChecked(false);
            varUnit()->savedVars = keptBefore;
            varUnit()->leftOutVars = leftOutBefore;
            varUnit()->hiddenByUser = hiddenByUserBefore;
            varUnit()->hidden = hiddenBefore;
            varUnit()->hiddenTables = hiddenTablesBefore;
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaReloadHide = nil\n"));
            openTheVariablesView();
        });
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaReloadHide = { a = 1, h = { x = 1 } }\n")), "the variables this case reads could not be made");
        const QStringList everything{qsl("qaReloadHide"), qsl("qaReloadHide.a"), qsl("qaReloadHide.h"), qsl("qaReloadHide.h.x")};
        for (const QString& name : everything) {
            varUnit()->savedVars.insert(name);
        }
        openTheVariablesView();
        QTreeWidgetItem* pH = memberRow(variableRow(qsl("qaReloadHide")), qsl("h"));
        QVERIFY(pH);
        selectVariable(pH);
        QVERIFY(!pHide->isChecked());
        pHide->click();
        QCoreApplication::processEvents();
        QVERIFY(varUnit()->hiddenByUser.contains(qsl("qaReloadHide.h")));
        const QByteArray firstSave = savedVariables();
        QVERIFY2(!firstSave.isEmpty(), "the profile could not be saved");

        QVERIFY(endTheSession());
        QVERIFY2(loadVariables(firstSave), "the saved variables could not be loaded");
        QVERIFY2(varUnit()->hiddenByUser.contains(qsl("qaReloadHide.h")), "the member the user hid did not come back hidden");
        QCOMPARE(writtenPaths(qsl("qaReloadHide")), everything);
        pShowHidden->setChecked(true);
        QCoreApplication::processEvents();
        openTheVariablesView();
        pH = memberRow(variableRow(qsl("qaReloadHide")), qsl("h"));
        QVERIFY2(pH && !pH->isHidden(), "with hidden variables shown the member is not on show, so this case says nothing");
        QCOMPARE(pH->checkState(0), Qt::Checked);
        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pH).center());
        QCoreApplication::processEvents();
        QVERIFY2(varUnit()->leftOutVars.contains(qsl("qaReloadHide.h")), "unticking a member the user hid before the reload did not leave it out");
        QVERIFY2(!varUnit()->savedVars.contains(qsl("qaReloadHide.h")) && !varUnit()->savedVars.contains(qsl("qaReloadHide.h.x")), "unticking the member left it an entry");
        const QStringList withoutH{qsl("qaReloadHide"), qsl("qaReloadHide.a")};
        QCOMPARE(writtenPaths(qsl("qaReloadHide")), withoutH);
        QString misses = boxesAgainstTheSave(qsl("qaReloadHide"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("with the member unticked, %1").arg(misses)));

        pShowHidden->setChecked(false);
        QCoreApplication::processEvents();
        openTheVariablesView();
        pH = memberRow(variableRow(qsl("qaReloadHide")), qsl("h"));
        QVERIFY2(pH != nullptr && pH->isHidden(), "after a reload the member the user hid has no hidden row for its table's box to follow");
        QCOMPARE(variableRow(qsl("qaReloadHide"))->checkState(0), Qt::PartiallyChecked);
        misses = boxesAgainstTheSave(qsl("qaReloadHide"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("with hidden variables left out, %1").arg(misses)));

        const QByteArray secondSave = savedVariables();
        QVERIFY2(!secondSave.isEmpty(), "the profile could not be saved");
        QVERIFY(endTheSession());
        QVERIFY2(loadVariables(secondSave), "the saved variables could not be loaded");
        QVERIFY2(varUnit()->leftOutVars.contains(qsl("qaReloadHide.h")), "the member left out did not come back on the left-out list");
        // As the profile's scripts would make it again
        QVERIFY(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaReloadHide.h = { x = 1 }\n")));
        openTheVariablesView();
        QCOMPARE(writtenPaths(qsl("qaReloadHide")), withoutH);
        misses = boxesAgainstTheSave(qsl("qaReloadHide"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("the session after that, %1").arg(misses)));
    }

    // Hiding a table changes nothing the save writes, under it or around it
    void test_hidingATableMemberChangesNothingTheSaveWrites()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaHideNest = { n = { k = 1, m = { z = 1 }, h = { y = 1 } }, other = 2 }\n")), "the variables this case reads could not be made");
        QCheckBox* pHide = mpEditor->mpVarsMainArea->checkBox_variable_hidden;
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const auto restore = qScopeGuard([this, keptBefore]() {
            varUnit()->savedVars = keptBefore;
            varUnit()->removeHidden(qsl("qaHideNest.n"));
            varUnit()->removeHidden(qsl("qaHideNest.n.h"));
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaHideNest = nil\n"));
            openTheVariablesView();
        });
        const QStringList everything{
                qsl("qaHideNest"), qsl("qaHideNest.n"), qsl("qaHideNest.n.h"), qsl("qaHideNest.n.h.y"), qsl("qaHideNest.n.k"), qsl("qaHideNest.n.m"), qsl("qaHideNest.n.m.z"), qsl("qaHideNest.other")};
        for (const QString& name : everything) {
            varUnit()->savedVars.insert(name);
        }
        varUnit()->addHidden(qsl("qaHideNest.n.h"));
        openTheVariablesView();
        QCOMPARE(writtenPaths(qsl("qaHideNest")), everything);
        const QSet<QString> kept = varUnit()->savedVars;
        const QSet<QString> leftOut = varUnit()->leftOutVars;

        QTreeWidgetItem* pN = memberRow(variableRow(qsl("qaHideNest")), qsl("n"));
        QVERIFY(pN);
        selectVariable(pN);
        QVERIFY(!pHide->isChecked());
        pHide->click();
        QCoreApplication::processEvents();
        QVERIFY2(varUnit()->savedVars == kept, qPrintable(qsl("hiding n changed what the profile keeps - %1").arg(keptChanges(kept, varUnit()->savedVars))));
        QVERIFY2(varUnit()->leftOutVars == leftOut, qPrintable(qsl("hiding n changed what is left out - %1").arg(keptChanges(leftOut, varUnit()->leftOutVars))));
        QCOMPARE(writtenPaths(qsl("qaHideNest")), everything);
        QString misses = boxesAgainstTheSave(qsl("qaHideNest"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("with n hidden, %1").arg(misses)));

        openTheVariablesView();
        misses = boxesAgainstTheSave(qsl("qaHideNest"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("with n hidden and the tree rebuilt, %1").arg(misses)));
    }

    // Hiding took no entry, so a member hidden and shown again is where it was
    void test_showingAHiddenMemberAgainLeavesItAsItWas()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaShowLoaded = { a = 1, b = 2 }\n")), "the variables this case reads could not be made");
        QCheckBox* pHide = mpEditor->mpVarsMainArea->checkBox_variable_hidden;
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const auto restore = qScopeGuard([this, keptBefore]() {
            varUnit()->savedVars = keptBefore;
            varUnit()->removeHidden(qsl("qaShowLoaded.b"));
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaShowLoaded = nil\n"));
            openTheVariablesView();
        });
        const QStringList everything{qsl("qaShowLoaded"), qsl("qaShowLoaded.a"), qsl("qaShowLoaded.b")};
        for (const QString& name : everything) {
            varUnit()->savedVars.insert(name);
        }
        openTheVariablesView();
        const QSet<QString> kept = varUnit()->savedVars;

        QTreeWidgetItem* pB = memberRow(variableRow(qsl("qaShowLoaded")), qsl("b"));
        QVERIFY(pB);
        selectVariable(pB);
        QVERIFY(!pHide->isChecked());
        pHide->click();
        QCoreApplication::processEvents();
        QVERIFY(pHide->isChecked());
        pHide->click();
        QCoreApplication::processEvents();
        QVERIFY2(varUnit()->savedVars == kept, qPrintable(qsl("once b was hidden and shown again, what the profile keeps changed - %1").arg(keptChanges(kept, varUnit()->savedVars))));
        QCOMPARE(writtenPaths(qsl("qaShowLoaded")), everything);
        QCOMPARE(pB->checkState(0), Qt::Checked);
        const QString misses = boxesAgainstTheSave(qsl("qaShowLoaded"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("with b shown again, %1").arg(misses)));
    }

    // Hiding takes no entry anywhere: not a global's, written by its own tick, nor one of a member of a table the save
    // leaves out
    void test_hidingWhereTheSaveWritesNoTableKeepsEveryEntry()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaHideTop = { a = 1 }\nqaHideOutside = { p = { m = 1 }, q = 2 }\n")), "the variables this case reads could not be made");
        QCheckBox* pHide = mpEditor->mpVarsMainArea->checkBox_variable_hidden;
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const auto restore = qScopeGuard([this, keptBefore]() {
            varUnit()->savedVars = keptBefore;
            for (const QString& name : {qsl("qaHideTop"), qsl("qaHideOutside.q"), qsl("qaHideOutside.p.m")}) {
                varUnit()->removeHidden(name);
            }
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaHideTop = nil\nqaHideOutside = nil\n"));
            openTheVariablesView();
        });
        // The inner table is ticked by an entry of its own, but the save does not reach it
        for (const QString& name : {qsl("qaHideTop"), qsl("qaHideTop.a"), qsl("qaHideOutside.p"), qsl("qaHideOutside.p.m"), qsl("qaHideOutside.q")}) {
            varUnit()->savedVars.insert(name);
        }
        openTheVariablesView();
        QCOMPARE(writtenPaths(qsl("qaHideTop")), QStringList({qsl("qaHideTop"), qsl("qaHideTop.a")}));
        QCOMPARE(writtenPaths(qsl("qaHideOutside")), QStringList());
        const QSet<QString> kept = varUnit()->savedVars;
        const int hiddenBefore = hiddenGlobals();

        QTreeWidgetItem* pOutside = variableRow(qsl("qaHideOutside"));
        QVERIFY(pOutside);
        const QList<QPair<QString, QTreeWidgetItem*>> rows{{qsl("qaHideTop"), variableRow(qsl("qaHideTop"))},
                                                           {qsl("qaHideOutside.q"), memberRow(pOutside, qsl("q"))},
                                                           {qsl("qaHideOutside.p.m"), memberRow(memberRow(pOutside, qsl("p")), qsl("m"))}};
        for (const auto& [name, pRow] : rows) {
            QVERIFY2(pRow != nullptr, qPrintable(qsl("%1 has no row").arg(name)));
            selectVariable(pRow);
            QVERIFY(!pHide->isChecked());
            pHide->click();
            QCoreApplication::processEvents();
            QVERIFY2(varUnit()->savedVars == kept, qPrintable(qsl("hiding %1 changed what the profile keeps - %2").arg(name, keptChanges(kept, varUnit()->savedVars))));
        }
        QCOMPARE(hiddenGlobals(), hiddenBefore + 1);
        QCOMPARE(countLabel()->text(), qsl("%1 hidden").arg(hiddenBefore + 1));
        QCOMPARE(writtenPaths(qsl("qaHideTop")), QStringList({qsl("qaHideTop"), qsl("qaHideTop.a")}));
        QCOMPARE(writtenPaths(qsl("qaHideOutside")), QStringList());
    }

    // A hide that does not come from the form, such as one a profile load brings back, keeps the member's entry as one
    // from the form does: the member is written, and its row is there for its table's box to follow
    void test_aMemberHiddenOutsideTheFormStaysSaved()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaHideKept = { a = 1, b = 2 }\n")), "the variables this case reads could not be made");
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const auto restore = qScopeGuard([this, keptBefore]() {
            varUnit()->savedVars = keptBefore;
            varUnit()->removeHidden(qsl("qaHideKept.a"));
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaHideKept = nil\n"));
            openTheVariablesView();
        });
        const QStringList everything{qsl("qaHideKept"), qsl("qaHideKept.a"), qsl("qaHideKept.b")};
        for (const QString& name : everything) {
            varUnit()->savedVars.insert(name);
        }
        openTheVariablesView();
        QTreeWidgetItem* pA = memberRow(variableRow(qsl("qaHideKept")), qsl("a"));
        TVar* pVariable = mpVariablesTree->variableForRow(varUnit(), pA);
        QVERIFY(pVariable);
        const QSet<QString> kept = varUnit()->savedVars;

        varUnit()->addHidden(pVariable, 1);
        openTheVariablesView();
        QVERIFY2(varUnit()->savedVars == kept, qPrintable(qsl("hiding a outside the form changed what the profile keeps - %1").arg(keptChanges(kept, varUnit()->savedVars))));
        QCOMPARE(writtenPaths(qsl("qaHideKept")), everything);
        QVERIFY(!mpEditor->checkBox_displayAllVariables->isChecked());
        pA = memberRow(variableRow(qsl("qaHideKept")), qsl("a"));
        QVERIFY2(pA != nullptr && pA->isHidden(), "a kept member hidden outside the form has no hidden row for its table's box to follow");
        const QString misses = boxesAgainstTheSave(qsl("qaHideKept"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("with a hidden outside the form, %1").arg(misses)));
    }

    // In a global holding a function only members with entries of their own are written. Hiding a member there keeps
    // its entry, and unticking it takes the entry out with no place on the left-out list, which only a member that
    // would go with its table without an entry needs
    void test_aMemberOfAGlobalHoldingAFunctionKeepsItsEntryWhenHiddenAndLosesItWhenUnticked()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaHideFenced = { f = function() return 1 end, plain = 1, m = 2 }\n")), "the variables this case reads could not be made");
        QCheckBox* pHide = mpEditor->mpVarsMainArea->checkBox_variable_hidden;
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const QSet<QString> leftOutBefore = varUnit()->leftOutVars;
        const auto restore = qScopeGuard([this, keptBefore, leftOutBefore]() {
            varUnit()->savedVars = keptBefore;
            varUnit()->leftOutVars = leftOutBefore;
            varUnit()->removeHidden(qsl("qaHideFenced.m"));
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaHideFenced = nil\n"));
            openTheVariablesView();
        });
        for (const QString& name : {qsl("qaHideFenced"), qsl("qaHideFenced.m"), qsl("qaHideFenced.plain")}) {
            varUnit()->savedVars.insert(name);
        }
        openTheVariablesView();
        const QStringList everything{qsl("qaHideFenced"), qsl("qaHideFenced.m"), qsl("qaHideFenced.plain")};
        QCOMPARE(writtenPaths(qsl("qaHideFenced")), everything);
        const QSet<QString> kept = varUnit()->savedVars;
        QSet<QString> withoutM = kept;
        withoutM.remove(qsl("qaHideFenced.m"));

        QTreeWidgetItem* pM = memberRow(variableRow(qsl("qaHideFenced")), qsl("m"));
        QVERIFY(pM);
        QCOMPARE(pM->checkState(0), Qt::Checked);
        selectVariable(pM);
        QVERIFY(!pHide->isChecked());
        pHide->click();
        QCoreApplication::processEvents();
        QVERIFY2(varUnit()->savedVars == kept, qPrintable(qsl("hiding m changed what the profile keeps - %1").arg(keptChanges(kept, varUnit()->savedVars))));
        QCOMPARE(writtenPaths(qsl("qaHideFenced")), everything);
        QString misses = boxesAgainstTheSave(qsl("qaHideFenced"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("with m hidden, %1").arg(misses)));

        selectVariable(pM);
        QVERIFY(pHide->isChecked());
        pHide->click();
        QCoreApplication::processEvents();
        QVERIFY2(varUnit()->savedVars == kept, qPrintable(qsl("showing m again changed what the profile keeps - %1").arg(keptChanges(kept, varUnit()->savedVars))));

        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pM).center());
        QCoreApplication::processEvents();
        QVERIFY2(varUnit()->savedVars == withoutM, qPrintable(qsl("unticking m did not take out its entry alone - %1").arg(keptChanges(kept, varUnit()->savedVars))));
        QVERIFY2(varUnit()->leftOutVars == leftOutBefore, qPrintable(qsl("unticking m changed what is left out - %1").arg(keptChanges(leftOutBefore, varUnit()->leftOutVars))));
        QCOMPARE(writtenPaths(qsl("qaHideFenced")), QStringList({qsl("qaHideFenced"), qsl("qaHideFenced.plain")}));
        QCOMPARE(pM->checkState(0), Qt::Unchecked);
        misses = boxesAgainstTheSave(qsl("qaHideFenced"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("with m unticked, %1").arg(misses)));
    }

    // A save writes a member of a kept table without an entry of its own, so unticking one, with an entry or without,
    // puts it on the left-out list and nothing is said; a tick takes it off again
    void test_untickingAMemberOfAKeptTableLeavesItOut()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaUntickRide = { a = 1, b = 2, c = 3 }\n")), "the variables this case reads could not be made");
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const QSet<QString> leftOutBefore = varUnit()->leftOutVars;
        const auto restore = qScopeGuard([this, keptBefore, leftOutBefore]() {
            varUnit()->savedVars = keptBefore;
            varUnit()->leftOutVars = leftOutBefore;
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaUntickRide = nil\n"));
            openTheVariablesView();
        });
        varUnit()->savedVars.insert(qsl("qaUntickRide"));
        varUnit()->savedVars.insert(qsl("qaUntickRide.a"));
        openTheVariablesView();
        QCOMPARE(writtenPaths(qsl("qaUntickRide")), QStringList({qsl("qaUntickRide"), qsl("qaUntickRide.a"), qsl("qaUntickRide.b"), qsl("qaUntickRide.c")}));
        QSet<QString> withoutA = varUnit()->savedVars;
        withoutA.remove(qsl("qaUntickRide.a"));

        struct Untick
        {
            QString member;
            QSet<QString> leftOut;
            QStringList written;
        };
        // One with an entry of its own, and one that goes with the table without one
        const QList<Untick> unticks{{qsl("a"), {qsl("qaUntickRide.a")}, {qsl("qaUntickRide"), qsl("qaUntickRide.b"), qsl("qaUntickRide.c")}},
                                    {qsl("c"), {qsl("qaUntickRide.a"), qsl("qaUntickRide.c")}, {qsl("qaUntickRide"), qsl("qaUntickRide.b")}}};
        for (const Untick& untick : unticks) {
            QTreeWidgetItem* pMember = memberRow(variableRow(qsl("qaUntickRide")), untick.member);
            QVERIFY(pMember);
            QCOMPARE(pMember->checkState(0), Qt::Checked);
            QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pMember).center());
            QCoreApplication::processEvents();
            QVERIFY2(varUnit()->savedVars == withoutA,
                     qPrintable(qsl("unticking %1 did not leave the profile keeping the table alone - %2").arg(untick.member, keptChanges(withoutA, varUnit()->savedVars))));
            const QSet<QString> leftOut = leftOutBefore + untick.leftOut;
            QVERIFY2(varUnit()->leftOutVars == leftOut, qPrintable(qsl("unticking %1 did not leave out what it should - %2").arg(untick.member, keptChanges(leftOut, varUnit()->leftOutVars))));
            QCOMPARE(writtenPaths(qsl("qaUntickRide")), untick.written);
            QCOMPARE(pMember->checkState(0), Qt::Unchecked);
            QCOMPARE(variableRow(qsl("qaUntickRide"))->checkState(0), Qt::PartiallyChecked);
            const QString misses = boxesAgainstTheSave(qsl("qaUntickRide"));
            QVERIFY2(misses.isEmpty(), qPrintable(qsl("once %1 was unticked, %2").arg(untick.member, misses)));
            QVERIFY2(mpEditor->mpSystemMessageArea->isHidden() || !mpEditor->systemMessage().contains(qsl("\"%1\"").arg(untick.member)),
                     qPrintable(qsl("the editor showed a message about an untick that did what its box showed: \"%1\"").arg(mpEditor->systemMessage())));
        }

        QTreeWidgetItem* pTable = variableRow(qsl("qaUntickRide"));
        selectVariable(memberRow(pTable, qsl("b")));
        selectVariable(pTable);
        QVERIFY2(varUnit()->savedVars == withoutA, qPrintable(qsl("choosing rows changed what the profile keeps - %1").arg(keptChanges(withoutA, varUnit()->savedVars))));
        QString misses = boxesAgainstTheSave(qsl("qaUntickRide"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("once rows were chosen, %1").arg(misses)));

        QTreeWidgetItem* pC = memberRow(pTable, qsl("c"));
        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pC).center());
        QCoreApplication::processEvents();
        QCOMPARE(pC->checkState(0), Qt::Checked);
        const QSet<QString> leftOutWithA = leftOutBefore + QSet<QString>{qsl("qaUntickRide.a")};
        QVERIFY2(varUnit()->leftOutVars == leftOutWithA, qPrintable(qsl("ticking c again did not take just c off the left-out list - %1").arg(keptChanges(leftOutWithA, varUnit()->leftOutVars))));
        QCOMPARE(writtenPaths(qsl("qaUntickRide")), QStringList({qsl("qaUntickRide"), qsl("qaUntickRide.b"), qsl("qaUntickRide.c")}));
        misses = boxesAgainstTheSave(qsl("qaUntickRide"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("once c was ticked again, %1").arg(misses)));
    }

    // Space on the chosen row's box does what a click on it does
    void test_spaceOnABoxDoesWhatAClickDoes()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaSpaceRide = { a = 1, b = 2, c = 3 }\nqaSpaceTable = { x = 1, y = 2 }\n")), "the variables this case reads could not be made");
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const QSet<QString> leftOutBefore = varUnit()->leftOutVars;
        const auto restore = qScopeGuard([this, keptBefore, leftOutBefore]() {
            varUnit()->savedVars = keptBefore;
            varUnit()->leftOutVars = leftOutBefore;
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaSpaceRide = nil\nqaSpaceTable = nil\n"));
            openTheVariablesView();
        });
        varUnit()->savedVars.insert(qsl("qaSpaceRide"));
        varUnit()->savedVars.insert(qsl("qaSpaceRide.a"));
        openTheVariablesView();
        QCOMPARE(writtenPaths(qsl("qaSpaceRide")), QStringList({qsl("qaSpaceRide"), qsl("qaSpaceRide.a"), qsl("qaSpaceRide.b"), qsl("qaSpaceRide.c")}));
        QSet<QString> withoutA = varUnit()->savedVars;
        withoutA.remove(qsl("qaSpaceRide.a"));

        mpVariablesTree->setFocus();
        // c twice: left out, then written again
        const QList<QPair<QString, QStringList>> presses{{qsl("a"), {qsl("qaSpaceRide"), qsl("qaSpaceRide.b"), qsl("qaSpaceRide.c")}},
                                                         {qsl("c"), {qsl("qaSpaceRide"), qsl("qaSpaceRide.b")}},
                                                         {qsl("c"), {qsl("qaSpaceRide"), qsl("qaSpaceRide.b"), qsl("qaSpaceRide.c")}}};
        for (const auto& [member, written] : presses) {
            QTreeWidgetItem* pMember = memberRow(variableRow(qsl("qaSpaceRide")), member);
            QVERIFY(pMember);
            selectVariable(pMember);
            QTest::keyClick(mpVariablesTree, Qt::Key_Space);
            QCoreApplication::processEvents();
            QVERIFY2(varUnit()->savedVars - QSet<QString>{qsl("qaSpaceRide.c")} == withoutA,
                     qPrintable(qsl("Space on %1 changed what the profile keeps - %2").arg(member, keptChanges(withoutA, varUnit()->savedVars))));
            QCOMPARE(writtenPaths(qsl("qaSpaceRide")), written);
            const QString misses = boxesAgainstTheSave(qsl("qaSpaceRide"));
            QVERIFY2(misses.isEmpty(), qPrintable(qsl("once Space was pressed on %1, %2").arg(member, misses)));
        }
        const QSet<QString> leftOutWithA = leftOutBefore + QSet<QString>{qsl("qaSpaceRide.a")};
        QVERIFY2(varUnit()->leftOutVars == leftOutWithA, qPrintable(qsl("Space left out other than a - %1").arg(keptChanges(leftOutWithA, varUnit()->leftOutVars))));

        // A click on a table's box keeps each of its members, as Space has to
        QTreeWidgetItem* pTable = variableRow(qsl("qaSpaceTable"));
        QVERIFY(pTable);
        selectVariable(pTable);
        QTest::keyClick(mpVariablesTree, Qt::Key_Space);
        QCoreApplication::processEvents();
        for (const QString& name : {qsl("qaSpaceTable"), qsl("qaSpaceTable.x"), qsl("qaSpaceTable.y")}) {
            QVERIFY2(varUnit()->savedVars.contains(name), qPrintable(qsl("Space on the table's box did not keep %1").arg(name)));
        }
        QTest::keyClick(mpVariablesTree, Qt::Key_Space);
        QCoreApplication::processEvents();
        QCOMPARE(writtenPaths(qsl("qaSpaceTable")), QStringList());
        const QString misses = boxesAgainstTheSave(qsl("qaSpaceTable"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("once Space was pressed twice on a table, %1").arg(misses)));
    }

    // Unticking a kept table's last member leaves out that member alone, and the table is written empty with a dash for
    // a box. A member of a global holding a function, which only members with entries go with, goes alone too
    void test_untickingAMemberTakesOutThatMemberAlone()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaUntickLast = { only = 1 }\nqaUntickFenced = { a = 1, b = 2, run = function() return 1 end }\n")),
                 "the variables this case reads could not be made");
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const QSet<QString> leftOutBefore = varUnit()->leftOutVars;
        const auto restore = qScopeGuard([this, keptBefore, leftOutBefore]() {
            varUnit()->savedVars = keptBefore;
            varUnit()->leftOutVars = leftOutBefore;
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaUntickLast = nil\nqaUntickFenced = nil\n"));
            openTheVariablesView();
        });
        for (const QString& name : {qsl("qaUntickLast"), qsl("qaUntickFenced"), qsl("qaUntickFenced.a"), qsl("qaUntickFenced.b")}) {
            varUnit()->savedVars.insert(name);
        }
        openTheVariablesView();
        QCOMPARE(writtenPaths(qsl("qaUntickLast")), QStringList({qsl("qaUntickLast"), qsl("qaUntickLast.only")}));
        QCOMPARE(writtenPaths(qsl("qaUntickFenced")), QStringList({qsl("qaUntickFenced"), qsl("qaUntickFenced.a"), qsl("qaUntickFenced.b")}));

        QTreeWidgetItem* pLast = variableRow(qsl("qaUntickLast"));
        QTreeWidgetItem* pOnly = memberRow(pLast, qsl("only"));
        QVERIFY(pOnly);
        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pOnly).center());
        QCoreApplication::processEvents();
        QVERIFY2(varUnit()->savedVars.contains(qsl("qaUntickLast")), "unticking a table's last member dropped the table");
        QVERIFY2(varUnit()->leftOutVars == leftOutBefore + QSet<QString>{qsl("qaUntickLast.only")},
                 qPrintable(qsl("unticking the last member did not leave out just that member - %1").arg(keptChanges(leftOutBefore, varUnit()->leftOutVars))));
        QCOMPARE(writtenPaths(qsl("qaUntickLast")), QStringList({qsl("qaUntickLast")}));
        QCOMPARE(pOnly->checkState(0), Qt::Unchecked);
        QCOMPARE(pLast->checkState(0), Qt::PartiallyChecked);
        QString misses = boxesAgainstTheSave(qsl("qaUntickLast"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("once the last member was unticked, %1").arg(misses)));

        QTreeWidgetItem* pFencedA = memberRow(variableRow(qsl("qaUntickFenced")), qsl("a"));
        QVERIFY(pFencedA);
        const QSet<QString> leftOut = varUnit()->leftOutVars;
        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pFencedA).center());
        QCoreApplication::processEvents();
        QVERIFY2(!varUnit()->savedVars.contains(qsl("qaUntickFenced.a")), "unticking a member of a global holding a function left it kept");
        QVERIFY2(varUnit()->leftOutVars == leftOut,
                 qPrintable(qsl("unticking a member of a global holding a function changed what is left out - %1").arg(keptChanges(leftOut, varUnit()->leftOutVars))));
        QCOMPARE(writtenPaths(qsl("qaUntickFenced")), QStringList({qsl("qaUntickFenced"), qsl("qaUntickFenced.b")}));
        QCOMPARE(pFencedA->checkState(0), Qt::Unchecked);
        misses = boxesAgainstTheSave(qsl("qaUntickFenced"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("once a member of a global holding a function was unticked, %1").arg(misses)));
    }

    // Only the member unticked leaves the save: the tables above it and every other member at any depth keep the
    // entries a profile load gave them, and a tick puts the member back as it was
    void test_untickingADeepMemberOfAFullySavedTableLeavesOutJustThatMember()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaFull = { a = 1, t = { x = 1, y = 2, u = { z = 1 } } }\n")), "the variables for this case could not be made");
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const QSet<QString> leftOutBefore = varUnit()->leftOutVars;
        const auto restore = qScopeGuard([this, keptBefore, leftOutBefore]() {
            varUnit()->savedVars = keptBefore;
            varUnit()->leftOutVars = leftOutBefore;
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaFull = nil\n"));
            openTheVariablesView();
        });
        const QStringList everything{qsl("qaFull"), qsl("qaFull.a"), qsl("qaFull.t"), qsl("qaFull.t.u"), qsl("qaFull.t.u.z"), qsl("qaFull.t.x"), qsl("qaFull.t.y")};
        varUnit()->savedVars.unite(QSet<QString>(everything.begin(), everything.end()));
        openTheVariablesView();
        QCOMPARE(writtenPaths(qsl("qaFull")), everything);
        const QSet<QString> kept = varUnit()->savedVars;

        QTreeWidgetItem* pGlobal = variableRow(qsl("qaFull"));
        QTreeWidgetItem* pT = memberRow(pGlobal, qsl("t"));
        QTreeWidgetItem* pX = memberRow(pT, qsl("x"));
        QVERIFY(pGlobal && pT && pX);
        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pX).center());
        QCoreApplication::processEvents();
        QSet<QString> withoutX = kept;
        withoutX.remove(qsl("qaFull.t.x"));
        QVERIFY2(varUnit()->savedVars == withoutX, qPrintable(qsl("unticking x did not take out its entry alone - %1").arg(keptChanges(withoutX, varUnit()->savedVars))));
        QVERIFY2(varUnit()->leftOutVars == leftOutBefore + QSet<QString>{qsl("qaFull.t.x")},
                 qPrintable(qsl("unticking x did not leave out just x - %1").arg(keptChanges(leftOutBefore, varUnit()->leftOutVars))));
        QStringList writtenWithoutX = everything;
        writtenWithoutX.removeAll(qsl("qaFull.t.x"));
        QCOMPARE(writtenPaths(qsl("qaFull")), writtenWithoutX);
        QCOMPARE(pX->checkState(0), Qt::Unchecked);
        QCOMPARE(pT->checkState(0), Qt::PartiallyChecked);
        QCOMPARE(pGlobal->checkState(0), Qt::PartiallyChecked);
        QString misses = boxesAgainstTheSave(qsl("qaFull"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("once x was unticked, %1").arg(misses)));

        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pX).center());
        QCoreApplication::processEvents();
        QVERIFY2(varUnit()->savedVars == kept, qPrintable(qsl("ticking x again did not put back just its entry - %1").arg(keptChanges(kept, varUnit()->savedVars))));
        QVERIFY2(varUnit()->leftOutVars == leftOutBefore, qPrintable(qsl("ticking x again did not take it off the left-out list - %1").arg(keptChanges(leftOutBefore, varUnit()->leftOutVars))));
        QCOMPARE(writtenPaths(qsl("qaFull")), everything);
        QCOMPARE(pGlobal->checkState(0), Qt::Checked);
        misses = boxesAgainstTheSave(qsl("qaFull"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("once x was ticked again, %1").arg(misses)));
    }

    // A member table left out takes everything under it out of the save, so a name left out under it has nothing left
    // to keep out; ticking the table writes all of it again. The name sits under a hidden table, whose one row shows no
    // dash for it, as otherwise the press on the table's dash would tick the rest first
    void test_untickingAMemberTableLeavesOutWhatIsUnderIt()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaLeaveSub = { a = 1, sub = { x = 1, deep = { z = 1, w = 2 } } }\n")), "the variables for this case could not be made");
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const QSet<QString> leftOutBefore = varUnit()->leftOutVars;
        const auto restore = qScopeGuard([this, keptBefore, leftOutBefore]() {
            varUnit()->savedVars = keptBefore;
            varUnit()->leftOutVars = leftOutBefore;
            varUnit()->removeHidden(qsl("qaLeaveSub.sub.deep"));
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaLeaveSub = nil\n"));
            openTheVariablesView();
        });
        varUnit()->savedVars.insert(qsl("qaLeaveSub"));
        varUnit()->addHidden(qsl("qaLeaveSub.sub.deep"));
        varUnit()->leftOutVars.insert(qsl("qaLeaveSub.sub.deep.z"));
        openTheVariablesView();
        QVERIFY(!mpEditor->checkBox_displayAllVariables->isChecked());
        QTreeWidgetItem* pGlobal = variableRow(qsl("qaLeaveSub"));
        QTreeWidgetItem* pSub = memberRow(pGlobal, qsl("sub"));
        QVERIFY(pGlobal && pSub);
        QCOMPARE(pSub->checkState(0), Qt::Checked);
        QCOMPARE(writtenPaths(qsl("qaLeaveSub")),
                 QStringList({qsl("qaLeaveSub"), qsl("qaLeaveSub.a"), qsl("qaLeaveSub.sub"), qsl("qaLeaveSub.sub.deep"), qsl("qaLeaveSub.sub.deep.w"), qsl("qaLeaveSub.sub.x")}));

        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pSub).center());
        QCoreApplication::processEvents();
        QVERIFY2(varUnit()->leftOutVars == leftOutBefore + QSet<QString>{qsl("qaLeaveSub.sub")},
                 qPrintable(qsl("unticking sub did not leave out sub alone - %1").arg(keptChanges(leftOutBefore, varUnit()->leftOutVars))));
        QVERIFY2(varUnit()->savedVars == keptBefore + QSet<QString>{qsl("qaLeaveSub")},
                 qPrintable(qsl("unticking sub changed what the profile keeps - %1").arg(keptChanges(keptBefore, varUnit()->savedVars))));
        QCOMPARE(writtenPaths(qsl("qaLeaveSub")), QStringList({qsl("qaLeaveSub"), qsl("qaLeaveSub.a")}));
        QCOMPARE(pSub->checkState(0), Qt::Unchecked);
        QCOMPARE(pGlobal->checkState(0), Qt::PartiallyChecked);
        QString misses = boxesAgainstTheSave(qsl("qaLeaveSub"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("once sub was unticked, %1").arg(misses)));

        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pSub).center());
        QCoreApplication::processEvents();
        QVERIFY2(varUnit()->leftOutVars == leftOutBefore, qPrintable(qsl("ticking sub again left names on the left-out list - %1").arg(keptChanges(leftOutBefore, varUnit()->leftOutVars))));
        const QStringList everything{
                qsl("qaLeaveSub"), qsl("qaLeaveSub.a"), qsl("qaLeaveSub.sub"), qsl("qaLeaveSub.sub.deep"), qsl("qaLeaveSub.sub.deep.w"), qsl("qaLeaveSub.sub.deep.z"), qsl("qaLeaveSub.sub.x")};
        QCOMPARE(writtenPaths(qsl("qaLeaveSub")), everything);
        QCOMPARE(pGlobal->checkState(0), Qt::Checked);
        misses = boxesAgainstTheSave(qsl("qaLeaveSub"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("once sub was ticked again, %1").arg(misses)));

        // A member left out gives the table a dash, and a press on it ticks the rest
        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(memberRow(pSub, qsl("x"))).center());
        QCoreApplication::processEvents();
        QCOMPARE(pSub->checkState(0), Qt::PartiallyChecked);
        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pSub).center());
        QCoreApplication::processEvents();
        QVERIFY2(varUnit()->leftOutVars == leftOutBefore, qPrintable(qsl("a press on sub's dash left names on the left-out list - %1").arg(keptChanges(leftOutBefore, varUnit()->leftOutVars))));
        QCOMPARE(writtenPaths(qsl("qaLeaveSub")), everything);
        QCOMPARE(pSub->checkState(0), Qt::Checked);
        misses = boxesAgainstTheSave(qsl("qaLeaveSub"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("once sub's dash was pressed, %1").arg(misses)));
    }

    // A press on the dash of a table with members left out ticks the rest, which takes every name under it off the
    // left-out list; the press after that unticks it
    void test_tickingTheRestOnADashClearsTheLeftOutNamesUnderIt()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaRest = { a = 1, b = 2, sub = { x = 1 } }\n")), "the variables for this case could not be made");
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const QSet<QString> leftOutBefore = varUnit()->leftOutVars;
        const auto restore = qScopeGuard([this, keptBefore, leftOutBefore]() {
            varUnit()->savedVars = keptBefore;
            varUnit()->leftOutVars = leftOutBefore;
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaRest = nil\n"));
            openTheVariablesView();
        });
        varUnit()->savedVars.insert(qsl("qaRest"));
        varUnit()->leftOutVars.unite({qsl("qaRest.b"), qsl("qaRest.sub.x")});
        openTheVariablesView();
        QTreeWidgetItem* pGlobal = variableRow(qsl("qaRest"));
        QVERIFY(pGlobal);
        QCOMPARE(pGlobal->checkState(0), Qt::PartiallyChecked);
        QCOMPARE(writtenPaths(qsl("qaRest")), QStringList({qsl("qaRest"), qsl("qaRest.a"), qsl("qaRest.sub")}));
        QString misses = boxesAgainstTheSave(qsl("qaRest"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("with b and sub.x left out, %1").arg(misses)));

        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pGlobal).center());
        QCoreApplication::processEvents();
        QVERIFY2(varUnit()->leftOutVars == leftOutBefore, qPrintable(qsl("a press on the dash left names on the left-out list - %1").arg(keptChanges(leftOutBefore, varUnit()->leftOutVars))));
        QCOMPARE(writtenPaths(qsl("qaRest")), QStringList({qsl("qaRest"), qsl("qaRest.a"), qsl("qaRest.b"), qsl("qaRest.sub"), qsl("qaRest.sub.x")}));
        QCOMPARE(pGlobal->checkState(0), Qt::Checked);
        misses = boxesAgainstTheSave(qsl("qaRest"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("once the dash was pressed, %1").arg(misses)));

        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pGlobal).center());
        QCoreApplication::processEvents();
        QCOMPARE(writtenPaths(qsl("qaRest")), QStringList());
        QCOMPARE(pGlobal->checkState(0), Qt::Unchecked);
        misses = boxesAgainstTheSave(qsl("qaRest"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("once the ticked global was pressed, %1").arg(misses)));
    }

    // A global is written by its own entry or not at all, so unticking it drops the names left out under it, and a
    // tick after that writes all of it. The name sits under a hidden table, whose one row shows no dash for it, as
    // otherwise the press on the global's dash would tick the rest first
    void test_untickingAGlobalDropsWhatWasLeftOutUnderIt()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaDropOut = { a = 1, h = { x = 1, y = 2 } }\n")), "the variables for this case could not be made");
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const QSet<QString> leftOutBefore = varUnit()->leftOutVars;
        const auto restore = qScopeGuard([this, keptBefore, leftOutBefore]() {
            varUnit()->savedVars = keptBefore;
            varUnit()->leftOutVars = leftOutBefore;
            varUnit()->removeHidden(qsl("qaDropOut.h"));
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaDropOut = nil\n"));
            openTheVariablesView();
        });
        varUnit()->savedVars.insert(qsl("qaDropOut"));
        varUnit()->addHidden(qsl("qaDropOut.h"));
        varUnit()->leftOutVars.insert(qsl("qaDropOut.h.x"));
        openTheVariablesView();
        QVERIFY(!mpEditor->checkBox_displayAllVariables->isChecked());
        QTreeWidgetItem* pGlobal = variableRow(qsl("qaDropOut"));
        QVERIFY(pGlobal);
        QCOMPARE(pGlobal->checkState(0), Qt::Checked);
        QCOMPARE(writtenPaths(qsl("qaDropOut")), QStringList({qsl("qaDropOut"), qsl("qaDropOut.a"), qsl("qaDropOut.h"), qsl("qaDropOut.h.y")}));

        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pGlobal).center());
        QCoreApplication::processEvents();
        QCOMPARE(pGlobal->checkState(0), Qt::Unchecked);
        QVERIFY2(varUnit()->savedVars == keptBefore, qPrintable(qsl("unticking the global left it kept - %1").arg(keptChanges(keptBefore, varUnit()->savedVars))));
        QVERIFY2(varUnit()->leftOutVars == leftOutBefore, qPrintable(qsl("unticking the global left names on the left-out list - %1").arg(keptChanges(leftOutBefore, varUnit()->leftOutVars))));
        QCOMPARE(writtenPaths(qsl("qaDropOut")), QStringList());
        QString misses = boxesAgainstTheSave(qsl("qaDropOut"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("once the global was unticked, %1").arg(misses)));

        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pGlobal).center());
        QCoreApplication::processEvents();
        QCOMPARE(writtenPaths(qsl("qaDropOut")), QStringList({qsl("qaDropOut"), qsl("qaDropOut.a"), qsl("qaDropOut.h"), qsl("qaDropOut.h.x"), qsl("qaDropOut.h.y")}));
        QCOMPARE(pGlobal->checkState(0), Qt::Checked);
        misses = boxesAgainstTheSave(qsl("qaDropOut"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("once the global was ticked again, %1").arg(misses)));
    }

    // A left-out member is not saved, so after a reload it has no row until a script makes it again, and the table
    // reads fully ticked. Unticking and ticking the table still drops its name, so the member goes with the table
    void test_untickingAGlobalDropsTheMarkOfAMissingMember()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaGoneUntick = { a = 1, sub = { y = 1 } }\n")), "the variables for this case could not be made");
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const QSet<QString> leftOutBefore = varUnit()->leftOutVars;
        const auto restore = qScopeGuard([this, keptBefore, leftOutBefore]() {
            varUnit()->savedVars = keptBefore;
            varUnit()->leftOutVars = leftOutBefore;
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaGoneUntick = nil\n"));
            openTheVariablesView();
        });
        varUnit()->savedVars.insert(qsl("qaGoneUntick"));
        varUnit()->leftOutVars.unite({qsl("qaGoneUntick.gone"), qsl("qaGoneUntick.sub.x")});
        openTheVariablesView();
        QTreeWidgetItem* pGlobal = variableRow(qsl("qaGoneUntick"));
        QVERIFY(pGlobal);
        QVERIFY(!memberRow(pGlobal, qsl("gone")));
        QCOMPARE(pGlobal->checkState(0), Qt::Checked);

        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pGlobal).center());
        QCoreApplication::processEvents();
        QCOMPARE(pGlobal->checkState(0), Qt::Unchecked);
        QVERIFY2(varUnit()->leftOutVars == leftOutBefore, qPrintable(qsl("unticking the global left names on the left-out list - %1").arg(keptChanges(leftOutBefore, varUnit()->leftOutVars))));

        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pGlobal).center());
        QCoreApplication::processEvents();
        QCOMPARE(pGlobal->checkState(0), Qt::Checked);
        QVERIFY(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaGoneUntick.gone = 5\nqaGoneUntick.sub.x = 6\n")));
        openTheVariablesView();
        QCOMPARE(writtenPaths(qsl("qaGoneUntick")),
                 QStringList({qsl("qaGoneUntick"), qsl("qaGoneUntick.a"), qsl("qaGoneUntick.gone"), qsl("qaGoneUntick.sub"), qsl("qaGoneUntick.sub.x"), qsl("qaGoneUntick.sub.y")}));
        const QString misses = boxesAgainstTheSave(qsl("qaGoneUntick"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("once the members were made again, %1").arg(misses)));
    }

    // The same for a tick on a dash, which writes the whole table: a missing member's name goes along with the names
    // of the members the dash shows
    void test_tickingADashDropsTheMarkOfAMissingMember()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaGoneDash = { a = 1, b = 2 }\n")), "the variables for this case could not be made");
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const QSet<QString> leftOutBefore = varUnit()->leftOutVars;
        const auto restore = qScopeGuard([this, keptBefore, leftOutBefore]() {
            varUnit()->savedVars = keptBefore;
            varUnit()->leftOutVars = leftOutBefore;
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaGoneDash = nil\n"));
            openTheVariablesView();
        });
        varUnit()->savedVars.insert(qsl("qaGoneDash"));
        varUnit()->leftOutVars.unite({qsl("qaGoneDash.b"), qsl("qaGoneDash.gone")});
        openTheVariablesView();
        QTreeWidgetItem* pGlobal = variableRow(qsl("qaGoneDash"));
        QVERIFY(pGlobal);
        QCOMPARE(pGlobal->checkState(0), Qt::PartiallyChecked);

        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pGlobal).center());
        QCoreApplication::processEvents();
        QCOMPARE(pGlobal->checkState(0), Qt::Checked);
        QVERIFY2(varUnit()->leftOutVars == leftOutBefore, qPrintable(qsl("a press on the dash left names on the left-out list - %1").arg(keptChanges(leftOutBefore, varUnit()->leftOutVars))));

        QVERIFY(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaGoneDash.gone = 3\n")));
        openTheVariablesView();
        QCOMPARE(writtenPaths(qsl("qaGoneDash")), QStringList({qsl("qaGoneDash"), qsl("qaGoneDash.a"), qsl("qaGoneDash.b"), qsl("qaGoneDash.gone")}));
        const QString misses = boxesAgainstTheSave(qsl("qaGoneDash"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("once gone was made again, %1").arg(misses)));
    }

    // The left-out list names what the user unticked, so a member a script adds afterwards goes with its table while
    // the one unticked stays out
    void test_aMemberAddedAfterAnUntickGoesWithItsTable()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaLater = { a = 1, b = 2 }\n")), "the variables for this case could not be made");
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const QSet<QString> leftOutBefore = varUnit()->leftOutVars;
        const auto restore = qScopeGuard([this, keptBefore, leftOutBefore]() {
            varUnit()->savedVars = keptBefore;
            varUnit()->leftOutVars = leftOutBefore;
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaLater = nil\n"));
            openTheVariablesView();
        });
        varUnit()->savedVars.insert(qsl("qaLater"));
        openTheVariablesView();
        QTreeWidgetItem* pA = memberRow(variableRow(qsl("qaLater")), qsl("a"));
        QVERIFY(pA);
        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pA).center());
        QCoreApplication::processEvents();
        QCOMPARE(writtenPaths(qsl("qaLater")), QStringList({qsl("qaLater"), qsl("qaLater.b")}));

        QVERIFY(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaLater.c = 3\n")));
        openTheVariablesView();
        QTreeWidgetItem* pGlobal = variableRow(qsl("qaLater"));
        QVERIFY(pGlobal);
        QCOMPARE(writtenPaths(qsl("qaLater")), QStringList({qsl("qaLater"), qsl("qaLater.b"), qsl("qaLater.c")}));
        QCOMPARE(memberRow(pGlobal, qsl("a"))->checkState(0), Qt::Unchecked);
        QCOMPARE(memberRow(pGlobal, qsl("c"))->checkState(0), Qt::Checked);
        const QString misses = boxesAgainstTheSave(qsl("qaLater"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("once c was added, %1").arg(misses)));
    }

    // A rename takes a left-out mark along as it takes a saved one, the marks of the members of a renamed table too
    void test_aRenameCarriesTheLeftOutMarks()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaRenameOut = { keep = 1, out = 2, sub = { x = 1, y = 2 } }\n")), "the variables for this case could not be made");
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const QSet<QString> leftOutBefore = varUnit()->leftOutVars;
        const auto restore = qScopeGuard([this, keptBefore, leftOutBefore]() {
            mpEditor->mpCurrentVarItem = nullptr;
            varUnit()->savedVars = keptBefore;
            varUnit()->leftOutVars = leftOutBefore;
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaRenameOut = nil\n"));
            openTheVariablesView();
        });
        varUnit()->savedVars.insert(qsl("qaRenameOut"));
        openTheVariablesView();
        QTreeWidgetItem* pGlobal = variableRow(qsl("qaRenameOut"));
        QTreeWidgetItem* pSub = memberRow(pGlobal, qsl("sub"));
        QVERIFY(pGlobal && pSub);
        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(memberRow(pGlobal, qsl("out"))).center());
        QCoreApplication::processEvents();
        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(memberRow(pSub, qsl("x"))).center());
        QCoreApplication::processEvents();
        QSet<QString> leftOut = leftOutBefore + QSet<QString>{qsl("qaRenameOut.out"), qsl("qaRenameOut.sub.x")};
        QVERIFY2(varUnit()->leftOutVars == leftOut, qPrintable(qsl("the unticks did not leave out out and sub.x - %1").arg(keptChanges(leftOut, varUnit()->leftOutVars))));

        const QList<QPair<QString, QString>> renames{{qsl("out"), qsl("gone")}, {qsl("sub"), qsl("inner")}};
        for (const auto& [from, to] : renames) {
            QTreeWidgetItem* pRow = memberRow(variableRow(qsl("qaRenameOut")), from);
            QVERIFY(pRow);
            selectVariable(pRow);
            mpEditor->mpVarsMainArea->lineEdit_var_name->setText(to);
            mpEditor->saveVar();
            QCoreApplication::processEvents();
        }
        leftOut = leftOutBefore + QSet<QString>{qsl("qaRenameOut.gone"), qsl("qaRenameOut.inner.x")};
        QVERIFY2(varUnit()->leftOutVars == leftOut, qPrintable(qsl("the renames did not take the left-out marks along - %1").arg(keptChanges(leftOut, varUnit()->leftOutVars))));
        QCOMPARE(writtenPaths(qsl("qaRenameOut")), QStringList({qsl("qaRenameOut"), qsl("qaRenameOut.inner"), qsl("qaRenameOut.inner.y"), qsl("qaRenameOut.keep")}));
        openTheVariablesView();
        const QString misses = boxesAgainstTheSave(qsl("qaRenameOut"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("once the tree was rebuilt with the renamed variables, %1").arg(misses)));
    }

    // A left-out member is not saved, so after a reload it has no row until a script makes it again; a rename of a
    // table above it takes its mark along all the same
    void test_aRenameCarriesTheMarkOfAMissingMember()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaGoneRename = { sub = { y = 1 } }\n")), "the variables for this case could not be made");
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const QSet<QString> leftOutBefore = varUnit()->leftOutVars;
        const auto restore = qScopeGuard([this, keptBefore, leftOutBefore]() {
            mpEditor->mpCurrentVarItem = nullptr;
            varUnit()->savedVars = keptBefore;
            varUnit()->leftOutVars = leftOutBefore;
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaGoneRename = nil\nqaGoneRenamed = nil\n"));
            openTheVariablesView();
        });
        varUnit()->savedVars.insert(qsl("qaGoneRename"));
        varUnit()->leftOutVars.insert(qsl("qaGoneRename.sub.x"));
        openTheVariablesView();
        QTreeWidgetItem* pSub = memberRow(variableRow(qsl("qaGoneRename")), qsl("sub"));
        QVERIFY(pSub);
        QVERIFY(!memberRow(pSub, qsl("x")));

        selectVariable(pSub);
        mpEditor->mpVarsMainArea->lineEdit_var_name->setText(qsl("inner"));
        mpEditor->saveVar();
        QCoreApplication::processEvents();
        QSet<QString> leftOut = leftOutBefore + QSet<QString>{qsl("qaGoneRename.inner.x")};
        QVERIFY2(varUnit()->leftOutVars == leftOut, qPrintable(qsl("renaming sub did not take the missing member's mark along - %1").arg(keptChanges(leftOut, varUnit()->leftOutVars))));

        QTreeWidgetItem* pGlobal = variableRow(qsl("qaGoneRename"));
        QVERIFY(pGlobal);
        selectVariable(pGlobal);
        mpEditor->mpVarsMainArea->lineEdit_var_name->setText(qsl("qaGoneRenamed"));
        mpEditor->saveVar();
        QCoreApplication::processEvents();
        leftOut = leftOutBefore + QSet<QString>{qsl("qaGoneRenamed.inner.x")};
        QVERIFY2(varUnit()->leftOutVars == leftOut, qPrintable(qsl("renaming the global did not take the missing member's mark along - %1").arg(keptChanges(leftOut, varUnit()->leftOutVars))));

        QVERIFY(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaGoneRenamed.inner.x = 5\n")));
        openTheVariablesView();
        QCOMPARE(writtenPaths(qsl("qaGoneRenamed")), QStringList({qsl("qaGoneRenamed"), qsl("qaGoneRenamed.inner"), qsl("qaGoneRenamed.inner.y")}));
        const QString misses = boxesAgainstTheSave(qsl("qaGoneRenamed"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("once the member was made under the new names, %1").arg(misses)));
    }

    // Deleting a member in the editor is the user's own act, so one made again under its name is saved with its table
    void test_deletingALeftOutMemberDropsItsMark()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaDeleteOut = { a = 1, b = 2 }\n")), "the variables for this case could not be made");
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const QSet<QString> leftOutBefore = varUnit()->leftOutVars;
        const auto restore = qScopeGuard([this, keptBefore, leftOutBefore]() {
            mpEditor->mpCurrentVarItem = nullptr;
            varUnit()->savedVars = keptBefore;
            varUnit()->leftOutVars = leftOutBefore;
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaDeleteOut = nil\n"));
            openTheVariablesView();
        });
        varUnit()->savedVars.insert(qsl("qaDeleteOut"));
        openTheVariablesView();
        QTreeWidgetItem* pA = memberRow(variableRow(qsl("qaDeleteOut")), qsl("a"));
        QVERIFY(pA);
        QTest::mouseClick(viewport(), Qt::LeftButton, Qt::NoModifier, keptRectOf(pA).center());
        QCoreApplication::processEvents();
        QVERIFY(varUnit()->leftOutVars.contains(qsl("qaDeleteOut.a")));

        pA = memberRow(variableRow(qsl("qaDeleteOut")), qsl("a"));
        QVERIFY(pA);
        selectVariable(pA);
        mpEditor->delete_variable();
        QCoreApplication::processEvents();
        QVERIFY2(memberRow(variableRow(qsl("qaDeleteOut")), qsl("a")) == nullptr, "the member deleted still has a row");
        QVERIFY2(!varUnit()->leftOutVars.contains(qsl("qaDeleteOut.a")), "deleting a left-out member kept its mark");

        QVERIFY(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaDeleteOut.a = 5\n")));
        openTheVariablesView();
        QCOMPARE(writtenPaths(qsl("qaDeleteOut")), QStringList({qsl("qaDeleteOut"), qsl("qaDeleteOut.a"), qsl("qaDeleteOut.b")}));
        const QString misses = boxesAgainstTheSave(qsl("qaDeleteOut"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("once the member was brought back, %1").arg(misses)));
    }

    // Deleting a table takes everything under it off the left-out list, the marks of members that have no row since
    // a reload included
    void test_deletingATableDropsTheMarkOfAMissingMember()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaGoneDelete = { sub = { y = 1 } }\n")), "the variables for this case could not be made");
        const QSet<QString> keptBefore = varUnit()->savedVars;
        const QSet<QString> leftOutBefore = varUnit()->leftOutVars;
        const auto restore = qScopeGuard([this, keptBefore, leftOutBefore]() {
            mpEditor->mpCurrentVarItem = nullptr;
            varUnit()->savedVars = keptBefore;
            varUnit()->leftOutVars = leftOutBefore;
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaGoneDelete = nil\n"));
            openTheVariablesView();
        });
        varUnit()->savedVars.insert(qsl("qaGoneDelete"));
        varUnit()->leftOutVars.insert(qsl("qaGoneDelete.sub.x"));
        openTheVariablesView();
        QTreeWidgetItem* pSub = memberRow(variableRow(qsl("qaGoneDelete")), qsl("sub"));
        QVERIFY(pSub);
        QVERIFY(!memberRow(pSub, qsl("x")));

        selectVariable(pSub);
        mpEditor->delete_variable();
        QCoreApplication::processEvents();
        QVERIFY2(memberRow(variableRow(qsl("qaGoneDelete")), qsl("sub")) == nullptr, "the table deleted still has a row");
        QVERIFY2(varUnit()->leftOutVars == leftOutBefore, qPrintable(qsl("deleting sub left names on the left-out list - %1").arg(keptChanges(leftOutBefore, varUnit()->leftOutVars))));

        QVERIFY(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaGoneDelete.sub = { x = 5 }\n")));
        openTheVariablesView();
        QCOMPARE(writtenPaths(qsl("qaGoneDelete")), QStringList({qsl("qaGoneDelete"), qsl("qaGoneDelete.sub"), qsl("qaGoneDelete.sub.x")}));
        const QString misses = boxesAgainstTheSave(qsl("qaGoneDelete"));
        QVERIFY2(misses.isEmpty(), qPrintable(qsl("once sub was made again, %1").arg(misses)));
    }

    // The rebuild drops the row the form's edit belongs to, so the edit is saved first, as leaving the view saves it
    void test_eitherSwitchSavesTheEditOnShowBeforeItRebuildsTheTree()
    {
        const auto restore = qScopeGuard([this]() {
            mpEditor->mpCheckBox_showFunctionVariables->setChecked(true);
            mpEditor->checkBox_displayAllVariables->setChecked(false);
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("myString = \"north\"\n"));
            openTheVariablesView();
        });
        const QList<QPair<QCheckBox*, QString>> switches{{mpEditor->mpCheckBox_showFunctionVariables.data(), qsl("south")}, {mpEditor->checkBox_displayAllVariables, qsl("west")}};
        for (const auto& [pSwitch, typed] : switches) {
            openTheVariablesView();
            QTreeWidgetItem* pString = variableRow(qsl("myString"));
            QVERIFY(pString);
            selectVariable(pString);
            mpEditor->mpSourceEditorEdbeeDocument->setText(typed);

            pSwitch->click();
            QCoreApplication::processEvents();

            QVERIFY2(previewOf(variableRow(qsl("myString"))).contains(typed),
                     qPrintable(qsl("\"%1\" was typed and \"%2\" turned, and the variable now reads \"%3\"").arg(typed, pSwitch->text(), previewOf(variableRow(qsl("myString"))))));
        }
    }

    // The search walks Lua's tree, not the rows, so it leaves functions out by a test of its own
    void test_theSearchLeavesFunctionsOutWhileTheSwitchIsOff()
    {
        QVERIFY2(mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaToolbox = { qaToolboxRun = function() return 2 end, qaToolboxLabel = \"tools\" }\n"
                                                                     "qaToolboxCall = function() return 3 end\n")),
                 "the variables this case searches for could not be made");
        QCheckBox* pSwitch = mpEditor->mpCheckBox_showFunctionVariables;
        const enums::EditorSearchOptions optionsBefore = mpEditor->mSearchOptions;
        const auto restore = qScopeGuard([this, pSwitch, optionsBefore]() {
            mpEditor->slot_clearSearchResults();
            mpEditor->setSearchOptions(optionsBefore);
            pSwitch->setChecked(true);
            mpHost->mLuaInterpreter.compileAndExecuteScript(qsl("qaToolbox = nil\nqaToolboxCall = nil\n"));
            openTheVariablesView();
        });
        openTheVariablesView();
        // Off, as the Variables view searches variables, and searches them again, whatever the option says
        mpEditor->setSearchOptions(enums::EditorSearchOptionNone);

        const QStringList shown = searchResultTitles(qsl("qaToolbox"));
        qInfo().noquote() << qsl("  with functions shown the search finds: %1").arg(shown.join(qsl(", ")));
        QVERIFY2(!mentioning(shown, qsl("qaToolboxRun")).isEmpty() && !mentioning(shown, qsl("qaToolboxCall")).isEmpty(),
                 "the search does not find the functions even with the switch on, so this case says nothing");

        // Results on show are searched for again, as one for a function would open nothing once its row is gone
        pSwitch->setChecked(false);
        QCoreApplication::processEvents();
        const QStringList leftOnShow = currentSearchResultTitles();
        const QStringList functionsLeftOnShow = mentioning(leftOnShow, qsl("qaToolboxRun")) + mentioning(leftOnShow, qsl("qaToolboxCall"));
        QVERIFY2(functionsLeftOnShow.isEmpty(), qPrintable(qsl("turning the switch off left these results on show: %1").arg(functionsLeftOnShow.join(qsl(", ")))));
        QVERIFY2(!mentioning(leftOnShow, qsl("qaToolboxLabel")).isEmpty(), "turning the switch off lost the result for a member that is not a function");

        mpEditor->slot_clearSearchResults();
        const QStringList hidden = searchResultTitles(qsl("qaToolbox"));
        qInfo().noquote() << qsl("  with functions left out the search finds: %1").arg(hidden.join(qsl(", ")));
        const QStringList functionsFound = mentioning(hidden, qsl("qaToolboxRun")) + mentioning(hidden, qsl("qaToolboxCall"));
        QVERIFY2(functionsFound.isEmpty(), qPrintable(qsl("with the switch off the search still finds: %1").arg(functionsFound.join(qsl(", ")))));
        QVERIFY2(!mentioning(hidden, qsl("qaToolboxLabel")).isEmpty(), "with the switch off the search lost a member that is not a function");
    }
};

#include "EditorVariablesTreeTest.moc"
MUDLET_GROUPED_TEST_MAIN(EditorVariablesTreeTest)
