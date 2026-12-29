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
 * Everything the mapper does with the mouse: which room a point on the widget
 * is over, and the handlers a press, a drag, a release, a wheel notch and a
 * double-click are dispatched to.
 *
 * None of it has a Lua route - the hit test and the selection are private to
 * the widget, and no scripting call makes a selection or pans the view - so
 * this cannot be a busted spec.
 *
 * The point of a room is worked out from mRoomWidth, the pixels one map unit
 * is drawn at, which paintEvent() sets. So every test renders a frame first,
 * and mShiftMode keeps that paint from re-centring the view on the player.
 *
 * Run with: ctest -R MapMouseInteractionTest -V
 */

#include <QAction>
#include <QCursor>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QFile>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolTip>
#include <QTreeWidgetItem>
#include <QWheelEvent>
#include <QtTest/QtTest>

#include <cmath>
#include <functional>

#include "AccessibleNameTestHelper.h"
#include "Host.h"
#include "MudletInstanceCoordinator.h"
#include "MudletApp.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "MiddleMousePanHandler.h"
#include "T2DMap.h"
#include "TArea.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "TMap.h"
#include "TMapLabel.h"
#include "TMapView.h"
#include "TMapViewManager.h"
#include "TRoom.h"
#include "TRoomDB.h"
#include "TelnetServerStub.h"
#include "dlgMapLabel.h"
#include "dlgMapper.h"
#include "mudlet.h"

#include "GroupedTest.h"

using namespace std::chrono_literals;

class MapMouseInteractionTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    Host* mpHost = nullptr;
    T2DMap* mp2dMap = nullptr;
    QTimer* mpModalAnswerTimer = nullptr;
    bool mModalDialogAnswered = false;
    int mModalAnswerAttemptsLeft = 0;
    int mAreaId = 0;
    int mOtherAreaId = 0;
    bool mNamePromptSeen = false;
    QString mLastWarningText;
    bool mDeletePromptSeen = false;
    const QString mProfileName = qsl("MapMouseInteraction-Test");
    const QString mLocalhost = qsl("localhost");
    QString mPort;

    // Wider than it is tall, so the two axes cannot be confused for each other.
    static constexpr int kWidgetWidth = 600;
    static constexpr int kWidgetHeight = 400;
    // Map units across the shorter dimension. With this widget that puts one
    // map unit at 20 pixels in both directions, so a room and its neighbour are
    // 20 pixels apart.
    static constexpr double kZoom = 20.0;
    static constexpr double kPixelsPerMapUnit = 20.0;
    // A room is drawn at half the size of its cell, so it reaches 5 pixels
    // either side of its centre and the 10 pixels to its neighbour are empty.
    static constexpr double kRoomSize = 0.5;

    // The 3x3 block buildMap() lays out, a unit apart, with the player in the
    // middle of it.
    static constexpr int kNorthRoomId = 2;
    static constexpr int kNorthWestRoomId = 1;
    static constexpr int kNorthEastRoomId = 3;
    static constexpr int kWestRoomId = 4;
    static constexpr int kPlayerRoomId = 5;
    static constexpr int kEastRoomId = 6;

    static inline const QVector3D kLabelPosition{2, 0, 0};
    static inline const QSizeF kLabelClickSize{40, 20};
    static inline const QVector3D kMapImagePosition{-2, 2, 0};
    static constexpr int kSouthRoomId = 8;
    static constexpr int kOtherAreaRoomId = 20;

    void deleteProfileDirectory() const
    {
        QDir dir(MudletApp::getMudletPath(enums::profileHomePath, mProfileName));
        if (dir.exists()) {
            dir.removeRecursively();
        }
    }

    TMap* map() const { return mpHost->mpMap.data(); }

    TArea* area() const { return map()->mpRoomDB->getArea(mAreaId); }

    bool addRoomAt(const int id, const int x, const int y, const int z) const { return map()->addRoom(id) && map()->setRoomArea(id, mAreaId) && map()->setRoomCoordinates(id, x, y, z); }

    // A 3x3 block of rooms one unit apart, numbered from the north-west corner
    // along each row, which puts the player in the middle at the origin.
    void buildMap(const bool gridMode = false)
    {
        TMap* pMap = map();
        pMap->mapClear();
        mAreaId = pMap->mpRoomDB->addArea(qsl("Mouse Area"));
        QVERIFY(mAreaId > 0);

        int nextId = 1;
        for (int y = 1; y >= -1; --y) {
            for (int x = -1; x <= 1; ++x) {
                QVERIFY(addRoomAt(nextId++, x, y, 0));
            }
        }
        QVERIFY(area());
        area()->gridMode = gridMode;

        pMap->mRoomIdHash[pMap->mProfileName] = kPlayerRoomId;
        pMap->mNewMove = false;
        pMap->setDefaultAreaShown(false);
    }

    // Points the mapper at the map buildMap() made and draws it once, which is
    // what fills in the pixels-per-map-unit the hit test works from.
    void showMapper(const bool viewOnly)
    {
        mpHost->mMapViewOnly = viewOnly;
        mpHost->mRoomSize = kRoomSize;
        if (!map()->mapper()) {
            mpHost->showHideOrCreateMapper(false);
        }
        QVERIFY(map()->mapper());
        mp2dMap = map()->mapper()->mp2dMap;
        QVERIFY(mp2dMap);
        mp2dMap->init();
        mp2dMap->resize(kWidgetWidth, kWidgetHeight);
        mp2dMap->mRoomID = kPlayerRoomId;
        mp2dMap->mAreaID = mAreaId;
        // paintEvent() re-centres on the player and draws somewhere else unless
        // the player's room, mRoomID and mShiftMode all agree.
        mp2dMap->mShiftMode = true;
        mp2dMap->mPick = false;
        mp2dMap->mMapCenterX = 0;
        mp2dMap->mMapCenterY = 0;
        mp2dMap->mMapCenterZ = 0;
        mp2dMap->mMultiSelectionSet.clear();
        // The mapper is made once and reused, so anything a test picked up has
        // to be put back down before the next one runs.
        mp2dMap->mLabelHighlighted = false;
        mp2dMap->mMoveLabel = false;
        mp2dMap->mSizeLabel = false;
        mp2dMap->mMultiSelection = false;
        area()->set2DMapZoom(kZoom);
        renderFrame();
        QCOMPARE(mp2dMap->mMapViewOnly, viewOnly);
        QCOMPARE(static_cast<double>(mp2dMap->mRoomWidth), kPixelsPerMapUnit);
        QCOMPARE(static_cast<double>(mp2dMap->mRoomHeight), kPixelsPerMapUnit);
    }

    void renderFrame() const
    {
        QPixmap target(kWidgetWidth, kWidgetHeight);
        target.fill(Qt::black);
        mp2dMap->render(&target, QPoint(), QRegion(), QWidget::DrawWindowBackground);
    }

    QPoint viewCentre() const { return QPoint(kWidgetWidth / 2, kWidgetHeight / 2); }

    // Where a room that many units east and north of the middle of the view is
    // drawn, if the mapper puts north up and east right.
    QPoint pointUnitsFromCentre(const double east, const double north) const { return viewCentre() + QPoint(qRound(east * kPixelsPerMapUnit), qRound(-north * kPixelsPerMapUnit)); }

    // Labels are drawn from their map position down and to the right, so this
    // is the point that lands in the middle of one.
    QPoint pointOnLabel(const QVector3D& position, const QSizeF& clickSize) const
    {
        return QPoint(qRound(position.x() * kPixelsPerMapUnit + mp2dMap->mRX + clickSize.width() / 2), qRound(position.y() * -1 * kPixelsPerMapUnit + mp2dMap->mRY + clickSize.height() / 2));
    }

    int addLabel(const QVector3D& position, const QSizeF& clickSize) const
    {
        TMapLabel label;
        label.pos = position;
        label.size = clickSize;
        label.clickSize = clickSize;
        label.text = qsl("a label");
        const int id = area()->mMapLabels.isEmpty() ? 0 : area()->mMapLabels.lastKey() + 1;
        area()->mMapLabels.insert(id, label);
        return id;
    }

    // Covers the whole block of rooms and some empty map besides, as createMapImageLabel() would.
    int addMapImage(const bool onTop) const
    {
        TMapLabel label;
        label.pos = kMapImagePosition;
        label.size = QSizeF(5, 5);
        label.clickSize = label.size * kPixelsPerMapUnit;
        label.pix = QPixmap(10, 10);
        label.pix.fill(Qt::darkGreen);
        label.showOnTop = onTop;
        const int id = area()->mMapLabels.isEmpty() ? 0 : area()->mMapLabels.lastKey() + 1;
        area()->mMapLabels.insert(id, label);
        renderFrame();
        return id;
    }

    // Lies exactly over the block of rooms, edge to edge with their grid cells.
    int addMapImageOverTheRooms() const
    {
        TMapLabel label;
        label.pos = QVector3D(-1.5, 1.5, 0);
        label.size = QSizeF(3, 3);
        label.clickSize = label.size * kPixelsPerMapUnit;
        label.pix = QPixmap(10, 10);
        label.pix.fill(Qt::darkGreen);
        const int id = area()->mMapLabels.isEmpty() ? 0 : area()->mMapLabels.lastKey() + 1;
        area()->mMapLabels.insert(id, label);
        renderFrame();
        return id;
    }

    // Inside the picture but clear of every room.
    QPoint pointOnMapImageAwayFromRooms() const { return pointUnitsFromCentre(2.5, -2.5); }

    // Leaves the image picked up with the mouse inside both it and the east room.
    void carryMapImageOverEastRoom(const int labelId) const
    {
        pressAt(pointOnMapImageAwayFromRooms());
        QVERIFY(area()->mMapLabels.value(labelId).highlight);
        const QPoint overEastRoom = pointUnitsFromCentre(1, 0) - QPoint(2, 2);
        moveTo(overEastRoom);
        releaseAt(overEastRoom);
        QVERIFY2(area()->mMapLabels.value(labelId).pos != kMapImagePosition, "the picked up image did not follow the mouse");
    }

    // A label clear of the rooms on the level being shown.
    int addTestLabel() const { return addLabel(kLabelPosition, kLabelClickSize); }
    QPoint pointOnTestLabel() const { return pointOnLabel(kLabelPosition, kLabelClickSize); }

    // Picks Create label from the menu and drags out a box three units wide
    // and two high with its top left corner at (-5, 5).
    void dragOutALabelBox() const
    {
        rightClickAt(pointUnitsFromCentre(-2, -2));
        QVERIFY(pickContextMenuItem(qsl("Create label...")));
        QVERIFY(mp2dMap->mSizeLabel);
        dragFromTo(pointUnitsFromCentre(-2, 5), pointUnitsFromCentre(-5, 3));
    }

    void sendMouse(const QEvent::Type type, const QPoint& position, const Qt::MouseButton button, const Qt::MouseButtons buttons, const Qt::KeyboardModifiers modifiers) const
    {
        QMouseEvent event(type, QPointF(position), mp2dMap->mapToGlobal(QPointF(position)), button, buttons, modifiers);
        QApplication::sendEvent(mp2dMap, &event);
    }

    void pressAt(const QPoint& position, const Qt::KeyboardModifiers modifiers = Qt::NoModifier) const { sendMouse(QEvent::MouseButtonPress, position, Qt::LeftButton, Qt::LeftButton, modifiers); }

    void moveTo(const QPoint& position, const Qt::KeyboardModifiers modifiers = Qt::NoModifier) const { sendMouse(QEvent::MouseMove, position, Qt::NoButton, Qt::LeftButton, modifiers); }

    // A press does not itself start a drag: the handlers take the point the
    // drag runs from off the first move that follows it, so a drag is a press,
    // a move that does not go anywhere, and then the move that does.
    void dragFromTo(const QPoint& from, const QPoint& to, const Qt::KeyboardModifiers modifiers = Qt::NoModifier) const
    {
        pressAt(from, modifiers);
        moveTo(from, modifiers);
        moveTo(to, modifiers);
        releaseAt(to, modifiers);
    }

    void releaseAt(const QPoint& position, const Qt::KeyboardModifiers modifiers = Qt::NoModifier) const { sendMouse(QEvent::MouseButtonRelease, position, Qt::LeftButton, Qt::NoButton, modifiers); }

    void clickAt(const QPoint& position, const Qt::KeyboardModifiers modifiers = Qt::NoModifier) const
    {
        pressAt(position, modifiers);
        releaseAt(position, modifiers);
    }

    // The middle button pans on its own timer: the map keeps drifting away from
    // where the button went down for as long as the mouse is held off it.
    void middlePressAt(const QPoint& position) const { sendMouse(QEvent::MouseButtonPress, position, Qt::MiddleButton, Qt::MiddleButton, Qt::NoModifier); }

    void middleMoveTo(const QPoint& position) const { sendMouse(QEvent::MouseMove, position, Qt::NoButton, Qt::MiddleButton, Qt::NoModifier); }

    void middleReleaseAt(const QPoint& position) const { sendMouse(QEvent::MouseButtonRelease, position, Qt::MiddleButton, Qt::NoButton, Qt::NoModifier); }

    // The pan hides the pointer while it runs and puts it back when it stops,
    // which is the one thing about it a user can see without the map moving.
    bool panning() const { return mp2dMap->testAttribute(Qt::WA_SetCursor) && mp2dMap->cursor().shape() == Qt::BlankCursor; }

    // Long enough for the pan's 16ms timer to tick a good few times.
    void letThePanRun() const { QTest::qWait(150ms); }

    // How far east the view moves per tick of the pan's timer. The event loop
    // does not get round to the same number of ticks in every window, so the
    // distance over a window is only comparable between two of them per tick.
    qreal eastwardPanPerTick() const
    {
        QSignalSpy ticks(&mp2dMap->mMiddleMousePanHandler->mTimer, &QTimer::timeout);
        mp2dMap->mMapCenterX = 0.0;
        letThePanRun();
        return ticks.isEmpty() ? 0.0 : mp2dMap->mMapCenterX / ticks.count();
    }

    // A pan that is still running would follow the pointer parked east of the
    // middle, so a view that stays put is one whose pan has really stopped -
    // the pointer coming back on its own only says the cursor was reset.
    void verifyNothingPansAnyMore() const
    {
        QVERIFY2(!mp2dMap->mMiddleMousePanHandler->isActive(), "the pan is still running");
        mp2dMap->mMapCenterX = 0.0;
        const QPoint east = mp2dMap->mapToGlobal(viewCentre() + QPoint(60, 0));
        QCursor::setPos(east);
        // Where the pointer cannot be parked there is nothing for a leftover
        // pan to follow, and the handler's word above has to do.
        if (QCursor::pos() != east) {
            return;
        }
        letThePanRun();
        QVERIFY2(qFuzzyIsNull(mp2dMap->mMapCenterX), "the map is still panning");
    }

    // Longer than the hold that makes a release end the pan rather than leave it running.
    void holdTheButton() const { QTest::qWait(400ms); }

    // A custom line north out of the east room, to the two points the tests
    // click on and drag. Its first segment runs from the room itself up
    // through the north-east room to the first point, and the second between
    // the two points, clear of every room.
    static constexpr int kLineRoomId = kEastRoomId;
    inline static const QString kLineExit = qsl("n");
    static QList<QPointF> lineAsDrawn() { return {QPointF(1.0, 3.0), QPointF(1.0, 4.0)}; }

    TRoom* addLineToTheEastRoom() const
    {
        TRoom* pRoom = map()->mpRoomDB->getRoom(kLineRoomId);
        if (!pRoom) {
            return nullptr;
        }
        pRoom->customLines[kLineExit] = lineAsDrawn();
        pRoom->customLinesColor[kLineExit] = QColor(0, 255, 128);
        pRoom->customLinesStyle[kLineExit] = Qt::SolidLine;
        pRoom->customLinesArrow[kLineExit] = false;
        pRoom->calcRoomDimensions();
        return pRoom;
    }

    QList<QPointF> linePoints() const { return map()->mpRoomDB->getRoom(kLineRoomId)->customLines.value(kLineExit); }

    // What the custom line dialog leaves behind once an exit has been picked
    // for a new line: an empty line to click points into.
    TRoom* startDrawingALine(const int fromRoomId, const QString& exit) const
    {
        TRoom* pRoom = map()->mpRoomDB->getRoom(fromRoomId);
        if (!pRoom) {
            return nullptr;
        }
        pRoom->customLines[exit] = QList<QPointF>();
        pRoom->customLinesColor[exit] = QColor(255, 0, 0);
        pRoom->customLinesStyle[exit] = Qt::SolidLine;
        pRoom->customLinesArrow[exit] = true;
        pRoom->indexCustomLines();
        mp2dMap->mCustomLinesRoomFrom = fromRoomId;
        mp2dMap->mCustomLinesRoomExit = exit;
        return pRoom;
    }

    // Picks the exit's button in the custom line dialog for that room, which
    // hides the dialog for the rest of the drawing.
    bool startDrawingALineFromTheDialog(const int fromRoomId, const QString& exit) const
    {
        mp2dMap->mMultiSelectionSet = QSet<int>{fromRoomId};
        mp2dMap->mMultiSelectionHighlightRoomId = fromRoomId;
        mp2dMap->slot_setCustomLine();
        if (!mp2dMap->mpCustomLinesDialog) {
            return false;
        }
        auto* pButton = mp2dMap->mpCustomLinesDialog->findChild<QPushButton*>(exit);
        if (!pButton || !pButton->isEnabled()) {
            return false;
        }
        pButton->click();
        return mp2dMap->mCustomLinesRoomFrom == fromRoomId && mp2dMap->mCustomLinesRoomExit == exit;
    }

    void rightClickAt(const QPoint& position) const
    {
        sendMouse(QEvent::MouseButtonPress, position, Qt::RightButton, Qt::RightButton, Qt::NoModifier);
        sendMouse(QEvent::MouseButtonRelease, position, Qt::RightButton, Qt::NoButton, Qt::NoModifier);
    }

    // The context menu item with this text, from the menu the last right click
    // put up - or nothing, if there is no menu or no such item.
    QAction* contextMenuItem(const QString& text) const
    {
        if (!mp2dMap->mActiveContextMenu) {
            return nullptr;
        }
        for (QAction* pAction : mp2dMap->mActiveContextMenu->actions()) {
            if (pAction->text() == text) {
                return pAction;
            }
        }
        return nullptr;
    }

    // An item in the submenu with this title on the menu the last right click put up.
    QAction* contextSubmenuItem(const QString& title, const QString& text) const
    {
        QAction* pSubmenuAction = contextMenuItem(title);
        if (!pSubmenuAction || !pSubmenuAction->menu()) {
            return nullptr;
        }
        for (QAction* pAction : pSubmenuAction->menu()->actions()) {
            if (pAction->text() == text) {
                return pAction;
            }
        }
        return nullptr;
    }

    void closeContextMenu() const
    {
        if (mp2dMap->mActiveContextMenu) {
            mp2dMap->mActiveContextMenu->close();
        }
    }

    // Picks the item the way a user does: the action fires and the menu goes
    // away. While a menu is up the map closes it over any click and re-posts
    // the click, so a case that clicks again after triggering an action on
    // its own would never see that click land.
    bool pickContextMenuItem(const QString& text) const
    {
        QAction* pAction = contextMenuItem(text);
        if (!pAction || !pAction->isEnabled()) {
            return false;
        }
        pAction->trigger();
        closeContextMenu();
        return true;
    }

    // Spread, Shrink and Move to position block in a modal dialog until it is
    // answered, so the answer has to come from a timer armed before the item
    // is picked. The timer keeps trying until answer() reports that it was
    // given the dialog it wanted. A dialog it keeps turning down is closed
    // instead, as is anything the item puts up after that, so the case fails
    // rather than sitting in a dialog's event loop until ctest gives up.
    void answerNextModalDialog(const std::function<bool(QWidget*)>& answer)
    {
        stopAnsweringModalDialogs();
        mModalDialogAnswered = false;
        mModalAnswerAttemptsLeft = 100;
        mpModalAnswerTimer = new QTimer(this);
        mpModalAnswerTimer->setInterval(20ms);
        connect(mpModalAnswerTimer, &QTimer::timeout, this, [this, answer]() {
            QWidget* pDialog = QApplication::activeModalWidget();
            if (!pDialog) {
                return;
            }
            if (mModalAnswerAttemptsLeft <= 0) {
                pDialog->close();
                return;
            }
            if (answer(pDialog)) {
                mModalDialogAnswered = true;
                stopAnsweringModalDialogs();
                return;
            }
            --mModalAnswerAttemptsLeft;
        });
        mpModalAnswerTimer->start();
    }

    void stopAnsweringModalDialogs()
    {
        if (!mpModalAnswerTimer) {
            return;
        }
        mpModalAnswerTimer->stop();
        mpModalAnswerTimer->deleteLater();
        mpModalAnswerTimer = nullptr;
    }

    // Answers the factor dialog that Spread and Shrink put up; a factor of 0
    // cancels it instead. A script given here runs while the dialog is up,
    // just before it is answered.
    bool pickFactorItem(const QString& text, const int factor, const QString& scriptWhileUp = QString())
    {
        answerNextModalDialog([this, factor, scriptWhileUp](QWidget* pDialog) {
            auto* pInput = qobject_cast<QInputDialog*>(pDialog);
            if (!pInput) {
                return false;
            }
            if (!scriptWhileUp.isEmpty()) {
                runLua(scriptWhileUp);
            }
            if (factor) {
                pInput->setIntValue(factor);
                pInput->accept();
            } else {
                pInput->reject();
            }
            return true;
        });
        return pickContextMenuItem(text) && mModalDialogAnswered;
    }

    // Answers the coordinates dialog Move to position puts up. Its three
    // fields are the only line edits on it and are made in x, y, z order.
    bool pickMoveToPosition(const int x, const int y, const int z, const QString& scriptWhileUp = QString())
    {
        answerNextModalDialog([this, x, y, z, scriptWhileUp](QWidget* pDialog) {
            auto* pMoveDialog = qobject_cast<QDialog*>(pDialog);
            const QList<QLineEdit*> fields = pDialog->findChildren<QLineEdit*>();
            if (!pMoveDialog || fields.size() != 3) {
                return false;
            }
            if (!scriptWhileUp.isEmpty()) {
                runLua(scriptWhileUp);
            }
            fields[0]->setText(QString::number(x));
            fields[1]->setText(QString::number(y));
            fields[2]->setText(QString::number(z));
            pMoveDialog->accept();
            return true;
        });
        return pickContextMenuItem(qsl("Move to position...")) && mModalDialogAnswered;
    }

    // The dialog Move to area puts up; it is not modal, so the case drives it
    // directly.
    QDialog* moveToAreaDialog() const { return mp2dMap->arealist_combobox ? qobject_cast<QDialog*>(mp2dMap->arealist_combobox->window()) : nullptr; }

    // The dialog Configure areas puts up. It is not modal either, and closing
    // it deletes it, so it is looked up afresh each time. Defaults to the
    // primary mapper's T2DMap; pass a secondary view's to reach its own
    // dialog instead.
    QDialog* configureAreasDialog(T2DMap* p2dMap = nullptr) const
    {
        for (QDialog* pDialog : (p2dMap ? p2dMap : mp2dMap)->findChildren<QDialog*>()) {
            if (pDialog->isVisible() && pDialog->windowTitle() == qsl("Configure Areas")) {
                return pDialog;
            }
        }
        return nullptr;
    }

    bool openConfigureAreas()
    {
        rightClickAt(pointUnitsFromCentre(0, 0));
        return pickContextMenuItem(qsl("Configure areas...")) && configureAreasDialog();
    }

    // Opens a secondary view's own Configure Areas dialog. There's no mouse
    // fixture for a secondary view's widget, so this calls the slot the
    // context menu action would trigger directly instead.
    bool openConfigureAreasOn(T2DMap* p2dMap)
    {
        p2dMap->slot_configureAreas();
        return configureAreasDialog(p2dMap);
    }

    QListWidget* configuredAreaList(T2DMap* p2dMap = nullptr) const
    {
        QDialog* pDialog = configureAreasDialog(p2dMap);
        return pDialog ? pDialog->findChild<QListWidget*>() : nullptr;
    }

    QStringList configuredAreas(T2DMap* p2dMap = nullptr) const
    {
        QStringList rows;
        if (QListWidget* pList = configuredAreaList(p2dMap)) {
            for (int row = 0; row < pList->count(); ++row) {
                rows << pList->item(row)->text();
            }
        }
        return rows;
    }

    QString configuredAreaSelected(T2DMap* p2dMap = nullptr) const
    {
        QListWidget* pList = configuredAreaList(p2dMap);
        return pList && pList->currentItem() ? pList->currentItem()->text() : QString();
    }

    bool selectConfiguredArea(const QString& rowText, T2DMap* p2dMap = nullptr) const
    {
        QListWidget* pList = configuredAreaList(p2dMap);
        if (!pList) {
            return false;
        }
        for (int row = 0; row < pList->count(); ++row) {
            if (pList->item(row)->text() == rowText) {
                pList->setCurrentRow(row);
                return true;
            }
        }
        return false;
    }

    QPushButton* configureAreasButton(const QString& text, T2DMap* p2dMap = nullptr) const
    {
        QDialog* pDialog = configureAreasDialog(p2dMap);
        if (!pDialog) {
            return nullptr;
        }
        for (QPushButton* pButton : pDialog->findChildren<QPushButton*>()) {
            if (pButton->text() == text) {
                return pButton;
            }
        }
        return nullptr;
    }

    bool configureAreasButtonEnabled(const QString& text, T2DMap* p2dMap = nullptr) const
    {
        QPushButton* pButton = configureAreasButton(text, p2dMap);
        return pButton && pButton->isEnabled();
    }

    bool pressConfigureAreasButton(const QString& text, T2DMap* p2dMap = nullptr) const
    {
        QPushButton* pButton = configureAreasButton(text, p2dMap);
        if (!pButton || !pButton->isEnabled()) {
            return false;
        }
        pButton->click();
        return true;
    }

    // Presses Delete and answers the confirmation that deleting an area with
    // rooms puts up. A script given here runs
    // while it is up, just before it is answered. A box that follows is
    // dismissed with its text kept in mLastWarningText. Reports whether there
    // was a confirmation to answer.
    bool pressDeleteAndAnswer(const QMessageBox::StandardButton answer, T2DMap* p2dMap = nullptr, const QString& scriptWhileUp = QString())
    {
        QPushButton* pButton = configureAreasButton(qsl("Delete"), p2dMap);
        if (!pButton || !pButton->isEnabled()) {
            return false;
        }
        mDeletePromptSeen = false;
        mLastWarningText.clear();
        answerNextModalDialog([this, answer, scriptWhileUp](QWidget* pDialog) {
            auto* pBox = qobject_cast<QMessageBox*>(pDialog);
            if (!pBox) {
                return false;
            }
            if (!mDeletePromptSeen && pBox->button(QMessageBox::Yes) && pBox->button(QMessageBox::Cancel)) {
                mDeletePromptSeen = true;
                if (!scriptWhileUp.isEmpty()) {
                    runLua(scriptWhileUp);
                }
                pBox->button(answer)->click();
                return false;
            }
            mLastWarningText = pBox->text();
            pBox->accept();
            return true;
        });
        pButton->click();
        // A notice that follows is opened without blocking, so it is answered after the click returns
        if (mDeletePromptSeen && answer == QMessageBox::Yes) {
            QTest::qWaitFor(
                    [this]() {
                        return mModalDialogAnswered;
                    },
                    300);
        }
        stopAnsweringModalDialogs();
        return mDeletePromptSeen;
    }

    // Presses Rename or Create and types the name into the prompt it puts up;
    // an empty name cancels the prompt instead. A name the map turns down is
    // followed by a warning box, which is dismissed with its text kept in
    // mLastWarningText. Reports whether the prompt came up at all.
    bool pressAndName(const QString& buttonText, const QString& name, T2DMap* p2dMap = nullptr)
    {
        QPushButton* pButton = configureAreasButton(buttonText, p2dMap);
        if (!pButton || !pButton->isEnabled()) {
            return false;
        }
        mNamePromptSeen = false;
        mLastWarningText.clear();
        answerNextModalDialog([this, name](QWidget* pDialog) {
            if (auto* pPrompt = qobject_cast<QInputDialog*>(pDialog)) {
                mNamePromptSeen = true;
                if (name.isEmpty()) {
                    pPrompt->reject();
                } else {
                    pPrompt->setTextValue(name);
                    pPrompt->accept();
                }
                return false;
            }
            if (auto* pWarning = qobject_cast<QMessageBox*>(pDialog)) {
                // macOS gives a message box no window title, so its text is the
                // only part that identifies the warning on every platform
                mLastWarningText = pWarning->text();
                pWarning->accept();
                return true;
            }
            return false;
        });
        pButton->click();
        stopAnsweringModalDialogs();
        return mNamePromptSeen;
    }

    QString mouseAreaRow() const { return qsl("Mouse Area (%1)").arg(mAreaId); }
    QString otherAreaRow() const { return qsl("Other (%1)").arg(mOtherAreaId); }

    // The map with a second area of one room, shown with the dropdown on the
    // player's area and the default area in the dropdown too, so that it and
    // the list in Configure areas hold the same rows.
    void showMapWithAnotherArea()
    {
        buildMap();
        mOtherAreaId = map()->mpRoomDB->addArea(qsl("Other"));
        QVERIFY(mOtherAreaId > 0);
        QVERIFY(map()->addRoom(kOtherAreaRoomId) && map()->setRoomArea(kOtherAreaRoomId, mOtherAreaId) && map()->setRoomCoordinates(kOtherAreaRoomId, 10, 10, 0));
        map()->setDefaultAreaShown(true);
        showMapper(false);
        map()->mapper()->updateAreaComboBox();
        map()->mapper()->resetAreaComboBoxToPlayerRoomArea();
        QCOMPARE(map()->mapper()->comboBox_showArea->currentText(), qsl("Mouse Area"));
    }

    QSet<int> roomsInArea(const int areaId) const
    {
        const TArea* pArea = map()->mpRoomDB->getArea(areaId);
        return pArea ? pArea->rooms : QSet<int>{};
    }

    QVector3D roomPosition(const int roomId) const
    {
        const TRoom* pRoom = map()->mpRoomDB->getRoom(roomId);
        return pRoom ? QVector3D(pRoom->x(), pRoom->y(), pRoom->z()) : QVector3D(-999, -999, -999);
    }

    // An item on one of the menus a script added to the map's context menu.
    QAction* userMenuItem(const QString& menuText, const QString& itemText) const
    {
        QAction* pMenu = contextMenuItem(menuText);
        if (!pMenu || !pMenu->menu()) {
            return nullptr;
        }
        for (QAction* pAction : pMenu->menu()->actions()) {
            if (pAction->text() == itemText) {
                return pAction;
            }
        }
        return nullptr;
    }

    static QStringList itemTextsStartingWith(const QMenu* pMenu, const QString& prefix)
    {
        QStringList texts;
        if (!pMenu) {
            return texts;
        }
        for (const QAction* pAction : pMenu->actions()) {
            if (pAction->text().startsWith(prefix)) {
                texts << pAction->text();
            }
        }
        return texts;
    }

    QStringList userSubmenuTexts(const QString& menuText) const
    {
        QAction* pMenu = contextMenuItem(menuText);
        return pMenu ? itemTextsStartingWith(pMenu->menu(), qsl("Order ")) : QStringList();
    }

    // Five menus, then thirty events, each by unique name, with the given ones moved to the ends
    static QStringList bigMenuTexts(const QStringList& first, const QStringList& last = {})
    {
        QStringList texts = first;
        for (int i = 1; i <= 5; ++i) {
            texts << qsl("Order big menu %1").arg(i);
        }
        for (int i = 0; i < 30; ++i) {
            texts << qsl("Order big %1").arg(i, 2, 10, QLatin1Char('0'));
        }
        for (const QString& text : first + last) {
            texts.removeAll(text);
        }
        return first + texts + last;
    }

    // Script entries are the tail of the menu, straight after the mode switch
    bool scriptEntriesFollowTheModeSwitch() const
    {
        if (!mp2dMap->mActiveContextMenu) {
            return false;
        }
        QStringList texts;
        for (const QAction* pAction : mp2dMap->mActiveContextMenu->actions()) {
            texts << pAction->text();
        }
        qsizetype first = 0;
        while (first < texts.size() && !texts.at(first).startsWith(qsl("Order "))) {
            ++first;
        }
        return first > 0 && first < texts.size() && texts.at(first - 1).startsWith(qsl("Switch to ")) && texts.mid(first) == itemTextsStartingWith(mp2dMap->mActiveContextMenu, qsl("Order "));
    }

    bool runLua(const QString& code) const { return mpHost->getLuaInterpreter()->compileAndExecuteScript(code); }

    // The pointer moving over the map with no button down, which is all the
    // map sees of a move started from the context menu.
    void hoverTo(const QPoint& position) const { sendMouse(QEvent::MouseMove, position, Qt::NoButton, Qt::NoButton, Qt::NoModifier); }

    void doubleClickAt(const QPoint& position) const { sendMouse(QEvent::MouseButtonDblClick, position, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier); }

    // Rolls the wheel that many notches forward (away from the user), or back
    // for a negative count.
    bool rollWheelAt(const QPoint& position, const int notches, const Qt::KeyboardModifiers modifiers = Qt::NoModifier, T2DMap* pTarget = nullptr) const
    {
        T2DMap* pMap = pTarget ? pTarget : mp2dMap;
        QWheelEvent event(QPointF(position), pMap->mapToGlobal(QPointF(position)), QPoint(), QPoint(0, notches * 120), Qt::NoButton, modifiers, Qt::NoScrollPhase, false);
        QApplication::sendEvent(pMap, &event);
        return event.isAccepted();
    }

    // How many pixels across a map unit is drawn at, for a zoom of that many
    // map units across the shorter side of the view. The map keeps the size
    // as a float, so it is compared at that precision.
    float pixelsPerMapUnitAtZoom(const double zoom) const { return static_cast<float>(kPixelsPerMapUnit * kZoom / zoom); }

    // The wheel stores the zoom on the area, where the next frame reads it from.
    double zoom() const { return area()->get2DMapZoom(); }

    QString consoleText() const { return mpHost->mainConsoleView()->buffer.lineBuffer.join(QChar::LineFeed); }

    QList<QTreeWidgetItem*> listedRooms() const
    {
        QList<QTreeWidgetItem*> items;
        for (int row = 0; row < mp2dMap->mMultiSelectionListWidget.topLevelItemCount(); ++row) {
            items.append(mp2dMap->mMultiSelectionListWidget.topLevelItem(row));
        }
        return items;
    }

    QSet<int> listedRoomIds() const
    {
        QSet<int> ids;
        for (const QTreeWidgetItem* item : listedRooms()) {
            ids.insert(item->text(0).toInt());
        }
        return ids;
    }

    QString listedRoomName(const int roomId) const
    {
        for (const QTreeWidgetItem* item : listedRooms()) {
            if (item->text(0).toInt() == roomId) {
                return item->text(1);
            }
        }
        return QString();
    }

    // A label clear of the rooms whose left half is drawn and right half is not
    int addHalfDrawnLabel(const bool onTop = true)
    {
        TMapLabel label;
        label.pos = kLabelPosition;
        label.size = kLabelClickSize / kPixelsPerMapUnit;
        label.pix = QPixmap(kLabelClickSize.toSize());
        label.pix.fill(Qt::transparent);
        QPainter painter(&label.pix);
        painter.fillRect(QRect(0, 0, label.pix.width() / 2, label.pix.height()), Qt::red);
        painter.end();
        label.showOnTop = onTop;
        const int id = area()->mMapLabels.isEmpty() ? 0 : area()->mMapLabels.lastKey() + 1;
        area()->mMapLabels.insert(id, label);
        renderFrame();
        return id;
    }

    // The label's callbacks write what they were called with to labelLog
    bool logLabelCallbacks(const int labelId)
    {
        return runLua(qsl("labelLog = '' "
                          "setMapLabelClickCallback(%1, %2, function(event) labelLog = labelLog .. event.button .. ' ' end) "
                          "setMapLabelDoubleClickCallback(%1, %2, function(event) labelLog = labelLog .. 'double ' end) "
                          "setMapLabelOnEnter(%1, %2, function() labelLog = labelLog .. 'enter ' end) "
                          "setMapLabelOnLeave(%1, %2, function() labelLog = labelLog .. 'leave ' end)")
                              .arg(mAreaId)
                              .arg(labelId));
    }

    QString labelLog() const { return mpHost->getLuaInterpreter()->getLuaString(qsl("labelLog")).trimmed(); }

    QPoint pointOnHalfDrawnLabel(const bool drawnHalf) const { return pointOnLabel(kLabelPosition, kLabelClickSize) + QPoint(drawnHalf ? -10 : 10, 0); }

    void hoverOver(const QPoint& position) const
    {
        QHoverEvent event(QEvent::HoverMove, QPointF(position), mp2dMap->mapToGlobal(QPointF(position)), QPointF(position));
        QApplication::sendEvent(mp2dMap, &event);
    }

private slots:
    void initTestCase()
    {
        if (portableMarkerPresent()) {
            QSKIP("portable.txt present - it takes precedence over XDG_CONFIG_HOME, so the config dir cannot be redirected");
        }

        // A config root of this process's own, so this never reads or writes
        // the developer's ~/.config/mudlet. Since #9712 the opt-in that makes
        // setupConfig() adopt a directory is $XDG_CONFIG_HOME/mudlet/profiles,
        // not the mudlet directory alone.
        QVERIFY(mConfigDir.isValid());
        QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles").arg(mConfigDir.path())));
        mSavedXdg = qgetenv("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", mConfigDir.path().toUtf8());

        mpServer = new TelnetServerStub(qApp);
        mpServer->start(mLocalhost, 0);
        mPort = QString::number(mpServer->serverPort());

        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        // The context menu items are found by their text.
        mudlet::self()->setInterfaceLanguage(qsl("en_US"));
        mudlet::self()->setStorePasswordsSecurely(false);
        mudlet::self()->mSkipDefaultPackageInstall = true;
        deleteProfileDirectory();

        mpHost = TestProfile::create(mProfileName, mLocalhost, mPort);
        QVERIFY(mpHost);
        QVERIFY2(TestProfile::waitForConnection(mpHost), "could not connect to the telnet stub");
    }

    void cleanupTestCase()
    {
        mp2dMap = nullptr;
        mpHost = nullptr;
        delete mpServer;
        mpServer = nullptr;
        if (mudlet::self()) {
            deleteProfileDirectory();
            delete mudlet::self();
        }
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    // A case that fails partway through a middle-button pan leaves it running
    // on its timer, and it would carry on into the next case.
    void cleanup()
    {
        stopAnsweringModalDialogs();
        if (!mp2dMap) {
            return;
        }
        mp2dMap->mMiddleMousePanHandler->cancel();
        if (QDialog* pMoveToArea = moveToAreaDialog()) {
            pMoveToArea->close();
            mp2dMap->arealist_combobox.clear();
        }
        if (QDialog* pConfigureAreas = configureAreasDialog()) {
            pConfigureAreas->close();
        }
        closeContextMenu();
        // A click sent while a menu was up is re-posted by the map, and would
        // land in whichever later case first spins the event loop.
        QCoreApplication::removePostedEvents(mp2dMap, QEvent::MouseButtonPress);
        QCoreApplication::removePostedEvents(mp2dMap, QEvent::MouseButtonRelease);
        mp2dMap->slot_setSnapCustomLinePointsToGrid(false);
        map()->mUserMenus.clear();
        map()->mUserActions.clear();
        map()->mUserMenuPriorities.clear();
        map()->mHiddenMenuItems.clear();
        map()->setMmpMapLocation(QString());
        mudlet::self()->setInvertMapZoom(false);
        mp2dMap->mRoomBeingMoved = false;
        mp2dMap->mRoomMoveViaContextMenu = false;
        mp2dMap->mNewMoveAction = false;
        mp2dMap->mHasRoomMoveLastMapPoint = false;
        mp2dMap->mHelpMsg.clear();
        mp2dMap->setMouseTracking(false);
        mp2dMap->mPick = false;
        mp2dMap->mStartSpeedWalk = false;
        // A label dialog left open by one case would still be up for the next,
        // which may be checking that none came up.
        if (mp2dMap->mpDlgMapLabel) {
            mp2dMap->mpDlgMapLabel->close();
        }
        runLua(qsl("mudlet.custom_speedwalk = nil\ndoSpeedWalk = nil"));
        mpHost->mainConsoleView()->discardAll();
        if (mp2dMap->mpCustomLinesDialog) {
            mp2dMap->mpCustomLinesDialog->reject();
        }
        mp2dMap->mCustomLinesRoomFrom = 0;
        mp2dMap->mCustomLinesRoomTo = 0;
        mp2dMap->mCustomLinesRoomExit.clear();
        mp2dMap->mCustomLineSelectedRoom = 0;
        mp2dMap->mCustomLineSelectedExit.clear();
        mp2dMap->mCustomLineSelectedPoint = -1;
    }

    // The view is centred on where the player is, so the middle of the widget
    // is over the room they are standing in.
    void test_theRoomYouAreInIsUnderTheMiddleOfTheView()
    {
        buildMap();
        showMapper(true);

        QCOMPARE(mp2dMap->roomIdAtWidgetPosition(viewCentre(), area()), std::optional<int>(kPlayerRoomId));
    }

    // North is up and east is right: get either axis or its sign wrong and a
    // click lands on the room opposite the one under the cursor.
    void test_theRoomsAroundYouAreDrawnInTheDirectionsTheyLieIn()
    {
        buildMap();
        showMapper(true);

        QCOMPARE(mp2dMap->roomIdAtWidgetPosition(pointUnitsFromCentre(0, 1), area()), std::optional<int>(kNorthRoomId));
        QCOMPARE(mp2dMap->roomIdAtWidgetPosition(pointUnitsFromCentre(0, -1), area()), std::optional<int>(kSouthRoomId));
        QCOMPARE(mp2dMap->roomIdAtWidgetPosition(pointUnitsFromCentre(1, 0), area()), std::optional<int>(kEastRoomId));
        QCOMPARE(mp2dMap->roomIdAtWidgetPosition(pointUnitsFromCentre(-1, 0), area()), std::optional<int>(kWestRoomId));
    }

    // A room is drawn smaller than the cell it sits in, so there is a gap
    // between it and the next one that belongs to neither.
    void test_thePointBetweenTwoRoomsIsOverNeitherOfThem()
    {
        buildMap();
        showMapper(true);

        QVERIFY2(!mp2dMap->roomIdAtWidgetPosition(pointUnitsFromCentre(0.5, 0), area()).has_value(), "the gap between two rooms was reported as a room");
        QVERIFY2(!mp2dMap->roomIdAtWidgetPosition(pointUnitsFromCentre(0, 0.5), area()).has_value(), "the gap above a room was reported as a room");
        // A room is drawn half a unit across, so three tenths of a unit out
        // from its middle is already past its edge.
        QVERIFY2(!mp2dMap->roomIdAtWidgetPosition(pointUnitsFromCentre(0.3, 0), area()).has_value(), "a point past the edge of a room was reported as being on it");
    }

    // In grid mode a room fills its cell, so there is no gap to fall into.
    void test_inGridModeThereIsNoGapBetweenTwoRooms()
    {
        buildMap(true);
        showMapper(true);

        const auto roomId = mp2dMap->roomIdAtWidgetPosition(pointUnitsFromCentre(0.4, 0), area());
        QVERIFY2(roomId.has_value(), "no room was found in what is a filled cell in grid mode");
        QCOMPARE(roomId, std::optional<int>(kPlayerRoomId));
    }

    // Only the level being shown is clickable, or a room drawn faintly on the
    // level above would take clicks meant for the one under the cursor.
    void test_aRoomOnAnotherLevelIsNotUnderTheCursor()
    {
        buildMap();
        const int roomAboveId = 20;
        QVERIFY(addRoomAt(roomAboveId, 3, 0, 1));
        showMapper(true);

        const QPoint pointOverTheRoomAbove = pointUnitsFromCentre(3, 0);
        QVERIFY2(!mp2dMap->roomIdAtWidgetPosition(pointOverTheRoomAbove, area()).has_value(), "a room a level up was picked out of the level being shown");

        mp2dMap->mMapCenterZ = 1;
        QCOMPARE(mp2dMap->roomIdAtWidgetPosition(pointOverTheRoomAbove, area()), std::optional<int>(roomAboveId));
    }

    // Two rooms can share a coordinate, and the mapper offers a choice between
    // them rather than picking one - so the hit test has to report both.
    void test_everyRoomStackedOnTheSameSpotIsReported()
    {
        buildMap();
        const int stackedRoomId = 21;
        QVERIFY(addRoomAt(stackedRoomId, 0, 0, 0));
        showMapper(true);

        const QSet<int> expected{kPlayerRoomId, stackedRoomId};
        QCOMPARE(mp2dMap->roomIdsAtWidgetPosition(viewCentre(), area()), expected);
        QVERIFY2(expected.contains(mp2dMap->roomIdAtWidgetPosition(viewCentre(), area()).value_or(0)), "the single-room hit test named a room that is not on the spot");
    }

    // Viewing mode is for reading the map, so a plain drag moves the map under
    // the cursor instead of selecting anything.
    void test_draggingWhileViewingPansTheMap()
    {
        buildMap();
        showMapper(true);

        dragFromTo(viewCentre(), viewCentre() + QPoint(qRound(kPixelsPerMapUnit), 0));

        // Dragging the map a unit to the right brings the room a unit west of
        // the middle into it.
        QCOMPARE(mp2dMap->mMapCenterX, -1.0);
        QCOMPARE(mp2dMap->mMapCenterY, 0.0);
        renderFrame();
        QCOMPARE(mp2dMap->roomIdAtWidgetPosition(viewCentre(), area()), std::optional<int>(kWestRoomId));
    }

    // Editing mode gives the drag to the selection rectangle, so panning there
    // is what Alt is for - as the message the mapper puts up says.
    void test_holdingAltAndDraggingPansTheMapWhileEditing()
    {
        buildMap();
        showMapper(false);

        dragFromTo(viewCentre(), viewCentre() + QPoint(0, qRound(kPixelsPerMapUnit)), Qt::AltModifier);

        QCOMPARE(mp2dMap->mMapCenterY, -1.0);
        renderFrame();
        QCOMPARE(mp2dMap->roomIdAtWidgetPosition(viewCentre(), area()), std::optional<int>(kNorthRoomId));
    }

    void test_clickingARoomWhileEditingSelectsIt()
    {
        buildMap();
        showMapper(false);

        clickAt(pointUnitsFromCentre(1, 0));

        QCOMPARE(mp2dMap->mMultiSelectionSet, QSet<int>{kEastRoomId});
    }

    void test_draggingABoxOverSeveralRoomsSelectsThemAll()
    {
        buildMap();
        showMapper(false);

        // From above and left of the north-west room down to below and right of
        // the middle one, which takes in the four rooms of that quarter.
        dragFromTo(pointUnitsFromCentre(-1.5, 1.5), pointUnitsFromCentre(0.5, -0.5));

        const QSet<int> expected{1, kNorthRoomId, kWestRoomId, kPlayerRoomId};
        QCOMPARE(mp2dMap->mMultiSelectionSet, expected);
    }

    // Whatever is done to the selection afterwards must not reach a room that is gone.
    void test_deletingASelectedRoomDropsItFromTheSelection()
    {
        buildMap();
        showMapper(false);
        dragFromTo(pointUnitsFromCentre(-1.5, 1.5), pointUnitsFromCentre(0.5, -0.5));
        QCOMPARE(mp2dMap->mMultiSelectionSet, (QSet<int>{1, kNorthRoomId, kWestRoomId, kPlayerRoomId}));
        const int centre = mp2dMap->getCenterSelectedRoomId();
        QVERIFY(mp2dMap->mMultiSelectionSet.contains(centre));

        QVERIFY(runLua(qsl("deleteRoom(%1)").arg(centre)));

        QSet<int> remaining{1, kNorthRoomId, kWestRoomId, kPlayerRoomId};
        remaining.remove(centre);
        QCOMPARE(mp2dMap->mMultiSelectionSet, remaining);
        QVERIFY2(remaining.contains(mp2dMap->getCenterSelectedRoomId()), "the selection's centre is still the deleted room");
    }

    // A shift- or ctrl-drag rebuilds the selection on each move from the rooms
    // selected at its press, so a room a script deletes mid-drag must leave
    // those too or the next move brings it back.
    void test_aRoomDeletedMidDragIsNotBroughtBackByTheDrag()
    {
        buildMap();
        showMapper(false);
        dragFromTo(pointUnitsFromCentre(-1.5, 1.5), pointUnitsFromCentre(0.5, -0.5));

        const QPoint south = pointUnitsFromCentre(0, -1);
        pressAt(south, Qt::ShiftModifier);
        moveTo(south, Qt::ShiftModifier);
        QVERIFY(runLua(qsl("deleteRoom(%1)").arg(kNorthWestRoomId)));
        moveTo(south + QPoint(1, 1), Qt::ShiftModifier);
        const QSet<int> afterShiftDrag{kNorthRoomId, kWestRoomId, kPlayerRoomId, kSouthRoomId};
        QCOMPARE(mp2dMap->mMultiSelectionSet, afterShiftDrag);
        releaseAt(south + QPoint(1, 1), Qt::ShiftModifier);

        const QPoint emptySpot = pointUnitsFromCentre(3.5, 3.5);
        pressAt(emptySpot, Qt::ControlModifier);
        moveTo(emptySpot, Qt::ControlModifier);
        QVERIFY(runLua(qsl("deleteRoom(%1)").arg(kNorthRoomId)));
        moveTo(emptySpot + QPoint(1, 1), Qt::ControlModifier);
        const QSet<int> afterCtrlDrag{kWestRoomId, kPlayerRoomId, kSouthRoomId};
        QCOMPARE(mp2dMap->mMultiSelectionSet, afterCtrlDrag);
        releaseAt(emptySpot + QPoint(1, 1), Qt::ControlModifier);
        QCOMPARE(mp2dMap->mMultiSelectionSet, afterCtrlDrag);
    }

    void test_deletingASelectedRoomKeepsTheRestInTheList()
    {
        buildMap();
        showMapper(false);
        dragFromTo(pointUnitsFromCentre(-1.5, 1.5), pointUnitsFromCentre(0.5, -0.5));
        const int centre = mp2dMap->getCenterSelectedRoomId();
        QSet<int> remaining{kNorthWestRoomId, kNorthRoomId, kWestRoomId, kPlayerRoomId};
        const int deleted = centre == kNorthWestRoomId ? kNorthRoomId : kNorthWestRoomId;
        remaining.remove(deleted);

        QVERIFY(runLua(qsl("deleteRoom(%1)").arg(deleted)));
        QCoreApplication::processEvents();

        QCOMPARE(mp2dMap->mMultiSelectionSet, remaining);
        QCOMPARE(mp2dMap->getCenterSelectedRoomId(), centre);
        QVERIFY2(!mp2dMap->mMultiSelectionListWidget.isHidden(), "the list went away with rooms still selected");
        QCOMPARE(listedRoomIds(), remaining);
    }

    // Picking a room from the list leaves the others listed but not selected,
    // and picking a deleted one again would put it back in the selection.
    void test_deletingAListedButUnselectedRoomDropsItsRow()
    {
        buildMap();
        showMapper(false);
        dragFromTo(pointUnitsFromCentre(-1.5, 1.5), pointUnitsFromCentre(0.5, -0.5));
        for (QTreeWidgetItem* item : listedRooms()) {
            item->setSelected(item->text(0).toInt() == kPlayerRoomId);
        }
        QCOMPARE(mp2dMap->mMultiSelectionSet, QSet<int>{kPlayerRoomId});

        QVERIFY(runLua(qsl("deleteRoom(%1)").arg(kNorthWestRoomId)));
        QCoreApplication::processEvents();

        const QSet<int> stillListed{kNorthRoomId, kWestRoomId, kPlayerRoomId};
        QCOMPARE(listedRoomIds(), stillListed);
        QCOMPARE(mp2dMap->mMultiSelectionSet, QSet<int>{kPlayerRoomId});
        for (QTreeWidgetItem* item : listedRooms()) {
            item->setSelected(true);
        }
        QCOMPARE(mp2dMap->mMultiSelectionSet, stillListed);
    }

    void test_deletingOneOfTwoSelectedRoomsLeavesTheOtherHighlighted()
    {
        buildMap();
        showMapper(false);
        dragFromTo(pointUnitsFromCentre(-1.5, 1.5), pointUnitsFromCentre(0.5, 0.5));
        QCOMPARE(mp2dMap->mMultiSelectionSet, (QSet<int>{kNorthWestRoomId, kNorthRoomId}));
        const int deleted = mp2dMap->getCenterSelectedRoomId();
        const int other = deleted == kNorthRoomId ? kNorthWestRoomId : kNorthRoomId;

        QVERIFY(runLua(qsl("deleteRoom(%1)").arg(deleted)));
        QCoreApplication::processEvents();

        QCOMPARE(mp2dMap->mMultiSelectionSet, QSet<int>{other});
        QCOMPARE(mp2dMap->mMultiSelectionHighlightRoomId, other);
        QVERIFY2(mp2dMap->mMultiSelectionListWidget.isHidden(), "the list stayed up for a single room");
    }

    void test_aSecondaryViewDropsADeletedRoomFromItsSelection()
    {
        buildMap();
        showMapper(false);
        const auto [viewId, error] = mpHost->createMapView(mAreaId);
        QVERIFY2(viewId > 0, qPrintable(error));
        const int openedViewId = viewId;
        const auto closeTheView = qScopeGuard([this, openedViewId] {
            mpHost->closeMapView(openedViewId);
        });
        T2DMap* pViewMap = map()->getViewManager()->getView(viewId)->get2DMap();
        pViewMap->mMultiSelectionSet = QSet<int>{kNorthWestRoomId, kNorthRoomId, kWestRoomId, kPlayerRoomId};
        pViewMap->mMultiSelectionHighlightRoomId = kWestRoomId;

        QVERIFY(runLua(qsl("deleteRoom(%1)").arg(kWestRoomId)));

        const QSet<int> remaining{kNorthWestRoomId, kNorthRoomId, kPlayerRoomId};
        QCOMPARE(pViewMap->mMultiSelectionSet, remaining);
        QVERIFY2(remaining.contains(pViewMap->mMultiSelectionHighlightRoomId), "the view's highlight is still the deleted room");
    }

    // A view opened on an area has no mRoomID until a script centres it on a
    // room; editing in it must still work off the area it shows.
    void test_aSecondaryViewSelectsAndMovesRooms_data()
    {
        QTest::addColumn<QString>("action");
        QTest::newRow("select") << qsl("select");
        QTest::newRow("shift-click") << qsl("shift-click");
        QTest::newRow("move") << qsl("move");
    }

    void test_aSecondaryViewSelectsAndMovesRooms()
    {
        QFETCH(QString, action);
        buildMap();
        showMapper(false);
        const auto [viewId, error] = mpHost->createMapView(mAreaId);
        QVERIFY2(viewId > 0, qPrintable(error));
        T2DMap* const pMainMap = mp2dMap;
        const int openedViewId = viewId;
        const auto restore = qScopeGuard([this, pMainMap, openedViewId] {
            mp2dMap = pMainMap;
            mpHost->closeMapView(openedViewId);
        });
        mp2dMap = map()->getViewManager()->getView(viewId)->get2DMap();
        mp2dMap->resize(kWidgetWidth, kWidgetHeight);
        mp2dMap->mMapCenterX = 0;
        mp2dMap->mMapCenterY = 0;
        mp2dMap->mMapCenterZ = 0;
        renderFrame();
        QVERIFY(!map()->mpRoomDB->getRoom(mp2dMap->mRoomID));

        if (action == qsl("select")) {
            dragFromTo(pointUnitsFromCentre(-1.5, 1.5), pointUnitsFromCentre(0.5, -0.5));
            const QSet<int> expected{kNorthWestRoomId, kNorthRoomId, kWestRoomId, kPlayerRoomId};
            QCOMPARE(mp2dMap->mMultiSelectionSet, expected);
            return;
        }

        if (action == qsl("shift-click")) {
            clickAt(pointUnitsFromCentre(-1, 0));
            clickAt(pointUnitsFromCentre(1, 0), Qt::ShiftModifier);
            const QSet<int> expected{kWestRoomId, kEastRoomId};
            QCOMPARE(mp2dMap->mMultiSelectionSet, expected);
            return;
        }

        TRoom* pEastRoom = map()->mpRoomDB->getRoom(kEastRoomId);
        QVERIFY(pEastRoom);
        dragFromTo(pointUnitsFromCentre(1, 0), pointUnitsFromCentre(1, 2));
        QCOMPARE(pEastRoom->x(), 1);
        QCOMPARE(pEastRoom->y(), 2);
    }

    // Room ids are reused, so a line left in progress would go on in another room.
    void test_deletingTheRoomALineIsDrawnFromEndsTheDrawing()
    {
        buildMap();
        showMapper(false);
        QVERIFY(runLua(qsl("setExit(%1, %2, 'n')").arg(kEastRoomId).arg(kNorthEastRoomId)));
        QVERIFY(startDrawingALineFromTheDialog(kEastRoomId, qsl("n")));

        QVERIFY(runLua(qsl("deleteRoom(%1)").arg(kEastRoomId)));
        QCOMPARE(mp2dMap->mCustomLinesRoomFrom, 0);
        QVERIFY2(!mp2dMap->mpCustomLinesDialog, "the custom line dialog outlived the drawing");

        QVERIFY(addRoomAt(kEastRoomId, 1, 0, 0));
        clickAt(pointUnitsFromCentre(1.5, 2.5));
        QVERIFY2(map()->mpRoomDB->getRoom(kEastRoomId)->customLines.isEmpty(), "the click drew a line in the new room");
    }

    // Deleting the room a line leads to takes the exit and the line with it
    void test_deletingTheRoomALineIsDrawnToEndsTheDrawing()
    {
        buildMap();
        showMapper(false);
        QVERIFY(runLua(qsl("setExit(%1, %2, 'n')").arg(kPlayerRoomId).arg(kNorthRoomId)));
        QVERIFY(startDrawingALineFromTheDialog(kPlayerRoomId, qsl("n")));
        QCOMPARE(mp2dMap->mCustomLinesRoomTo, kNorthRoomId);

        QVERIFY(runLua(qsl("deleteRoom(%1)").arg(kNorthRoomId)));
        QCOMPARE(mp2dMap->mCustomLinesRoomFrom, 0);
        QCOMPARE(mp2dMap->mCustomLinesRoomTo, 0);

        clickAt(pointUnitsFromCentre(0.5, 1.5));
        QVERIFY2(!map()->mpRoomDB->getRoom(kPlayerRoomId)->customLines.contains(qsl("n")), "the click drew a line for an exit that is gone");
    }

    void test_deletingARoomDropsItsSelectedCustomLine()
    {
        buildMap();
        QVERIFY(addLineToTheEastRoom());
        showMapper(false);
        clickAt(pointUnitsFromCentre(1, 2));
        QCOMPARE(mp2dMap->mCustomLineSelectedRoom, kLineRoomId);

        QVERIFY(runLua(qsl("deleteRoom(%1)").arg(kLineRoomId)));
        QCOMPARE(mp2dMap->mCustomLineSelectedRoom, 0);

        QVERIFY(addRoomAt(kLineRoomId, 1, 0, 0));
        TRoom* pNewRoom = addLineToTheEastRoom();
        QVERIFY(pNewRoom);
        rightClickAt(pointUnitsFromCentre(-3, -3));
        QVERIFY2(!contextMenuItem(qsl("Delete line")), "the menu offers to delete a line in the room that took the deleted one's id");
    }

    // Room ids are reused, so a room a script makes after deleting a listed one
    // may get its id, and must not get its row as well.
    void test_aRoomGivenADeletedListedRoomsIdIsNotListed()
    {
        buildMap();
        showMapper(false);
        dragFromTo(pointUnitsFromCentre(-1.5, 1.5), pointUnitsFromCentre(0.5, -0.5));

        QVERIFY(runLua(qsl("deleteRoom(%1); addRoom(%1); setRoomArea(%1, %2); setRoomCoordinates(%1, 5, 5, 0)").arg(kNorthWestRoomId).arg(mAreaId)));
        QCoreApplication::processEvents();

        const QSet<int> remaining{kNorthRoomId, kWestRoomId, kPlayerRoomId};
        QCOMPARE(listedRoomIds(), remaining);
        for (QTreeWidgetItem* item : listedRooms()) {
            item->setSelected(item->text(0).toInt() == kPlayerRoomId);
        }
        for (QTreeWidgetItem* item : listedRooms()) {
            item->setSelected(true);
        }
        QCOMPARE(mp2dMap->mMultiSelectionSet, remaining);
    }

    void test_theListFitsTheRoomsLeftAfterADeletion()
    {
        buildMap();
        showMapper(false);
        dragFromTo(pointUnitsFromCentre(-1.5, 1.5), pointUnitsFromCentre(1.5, 0.5));
        const int threeRowsHigh = mp2dMap->mMultiSelectionListWidget.height();
        QVERIFY(runLua(qsl("setRoomName(%1, 'a'); setRoomName(%2, 'b')").arg(kNorthWestRoomId).arg(kNorthRoomId)));
        dragFromTo(pointUnitsFromCentre(-1.5, 1.5), pointUnitsFromCentre(1.5, -1.5));
        QVERIFY(mp2dMap->mMultiSelectionListWidget.height() > threeRowsHigh);
        QVERIFY(!mp2dMap->mMultiSelectionListWidget.isColumnHidden(1));

        QVERIFY(runLua(qsl("for _, id in ipairs({1, 2, 3, 4, 6, 7}) do deleteRoom(id) end")));
        QCoreApplication::processEvents();

        QCOMPARE(listedRoomIds(), (QSet<int>{kPlayerRoomId, kSouthRoomId, 9}));
        QCOMPARE(mp2dMap->mMultiSelectionListWidget.height(), threeRowsHigh);
        QVERIFY2(mp2dMap->mMultiSelectionListWidget.isColumnHidden(1), "the name column is still shown with no named room left");
    }

    // A hidden list is rebuilt before it is shown again, so it is not worth walking
    void test_deletingARoomLeavesAHiddenListAlone()
    {
        buildMap();
        showMapper(false);
        dragFromTo(pointUnitsFromCentre(-1.5, 1.5), pointUnitsFromCentre(0.5, -0.5));
        dragFromTo(pointUnitsFromCentre(0.6, -0.6), pointUnitsFromCentre(1.4, -1.4));
        QVERIFY(mp2dMap->mMultiSelectionListWidget.isHidden());
        QVERIFY(mp2dMap->mMultiSelectionListWidget.topLevelItemCount() > 0);

        QVERIFY(runLua(qsl("deleteRoom(%1)").arg(kNorthEastRoomId)));

        QVERIFY2(mp2dMap->mRoomsToDropFromSelectionWidget.isEmpty(), "a walk of the hidden list was queued");
    }

    // The list of selected rooms is rebuilt when the box takes in different
    // rooms, not on every move of the mouse, which on a big selection costs
    // more than the time between two moves.
    void test_theListOfSelectedRoomsIsOnlyRebuiltWhenTheSelectionChanges()
    {
        buildMap();
        showMapper(false);

        const QPoint from = pointUnitsFromCentre(-1.5, 1.5);
        pressAt(from);
        moveTo(from);
        moveTo(pointUnitsFromCentre(0.5, -0.5));
        const QSet<int> quarter{kNorthWestRoomId, kNorthRoomId, kWestRoomId, kPlayerRoomId};
        QCOMPARE(listedRoomIds(), quarter);

        QSignalSpy rowsInserted(mp2dMap->mMultiSelectionListWidget.model(), &QAbstractItemModel::rowsInserted);
        // Still short of the rooms to the east and south.
        moveTo(pointUnitsFromCentre(0.6, -0.6));
        QCOMPARE(mp2dMap->mMultiSelectionSet, quarter);
        QCOMPARE(rowsInserted.count(), 0);
        QCOMPARE(listedRoomIds(), quarter);

        moveTo(pointUnitsFromCentre(1.5, -0.5));
        const QSet<int> withTheEastColumn{kNorthWestRoomId, kNorthRoomId, kNorthEastRoomId, kWestRoomId, kPlayerRoomId, kEastRoomId};
        QCOMPARE(listedRoomIds(), withTheEastColumn);
        releaseAt(pointUnitsFromCentre(1.5, -0.5));
        QCOMPARE(mp2dMap->mMultiSelectionSet, withTheEastColumn);
    }

    // A shift-press on a room adds it to the selection before the drag's first
    // move, which does not change the selection again, so the list has to have
    // taken the room in at the press.
    void test_aShiftDragListsTheRoomItsPressAdded()
    {
        buildMap();
        showMapper(false);
        dragFromTo(pointUnitsFromCentre(-1.5, 1.5), pointUnitsFromCentre(0.5, -0.5));

        const QPoint south = pointUnitsFromCentre(0, -1);
        pressAt(south, Qt::ShiftModifier);
        moveTo(south, Qt::ShiftModifier);
        moveTo(south + QPoint(1, 1), Qt::ShiftModifier);

        const QSet<int> expected{kNorthWestRoomId, kNorthRoomId, kWestRoomId, kPlayerRoomId, kSouthRoomId};
        QCOMPARE(mp2dMap->mMultiSelectionSet, expected);
        QCOMPARE(listedRoomIds(), expected);
        releaseAt(south + QPoint(1, 1), Qt::ShiftModifier);
    }

    // With Ctrl the box toggles the rooms it covers in what was selected before.
    void test_aCtrlDragTogglesTheRoomsTheBoxCovers()
    {
        buildMap();
        showMapper(false);
        dragFromTo(pointUnitsFromCentre(-1.5, 1.5), pointUnitsFromCentre(0.5, -0.5));

        dragFromTo(pointUnitsFromCentre(-0.5, 0.5), pointUnitsFromCentre(1.5, -0.5), Qt::ControlModifier);

        const QSet<int> expected{kNorthWestRoomId, kNorthRoomId, kWestRoomId, kEastRoomId};
        QCOMPARE(mp2dMap->mMultiSelectionSet, expected);
    }

    // The same drag while viewing pans instead of drawing a box, which is what
    // the map being locked for viewing means.
    void test_draggingWhileViewingDrawsNoSelectionBox()
    {
        buildMap();
        showMapper(true);

        dragFromTo(pointUnitsFromCentre(-1.5, 1.5), pointUnitsFromCentre(0.5, -0.5));

        QVERIFY2(mp2dMap->mMultiSelectionSet.isEmpty(), "a drag while the map was locked for viewing selected rooms");
        QVERIFY2(mp2dMap->mMapCenterX != 0.0, "the drag did not pan the map either");
    }

    // Without shift a new selection replaces the old one, with it the two add
    // up - which is the only way to select rooms that are not next to each other.
    void test_holdingShiftAddsToTheSelectionInsteadOfReplacingIt()
    {
        buildMap();
        showMapper(false);

        clickAt(pointUnitsFromCentre(-1, 0));
        QCOMPARE(mp2dMap->mMultiSelectionSet, QSet<int>{kWestRoomId});

        clickAt(pointUnitsFromCentre(1, 0), Qt::ShiftModifier);

        const QSet<int> expected{kWestRoomId, kEastRoomId};
        QCOMPARE(mp2dMap->mMultiSelectionSet, expected);
    }

    // Dragging a room moves it on the map, in whole units, and takes the points
    // of its custom lines along with it.
    void test_draggingARoomMovesItAndItsCustomLines()
    {
        buildMap();
        TRoom* pEastRoom = map()->mpRoomDB->getRoom(kEastRoomId);
        QVERIFY(pEastRoom);
        pEastRoom->customLines[qsl("n")] = QList<QPointF>{QPointF(1.0, 3.0), QPointF(1.0, 4.0)};
        pEastRoom->customLinesColor[qsl("n")] = QColor(0, 255, 128);
        pEastRoom->customLinesStyle[qsl("n")] = Qt::SolidLine;
        pEastRoom->customLinesArrow[qsl("n")] = false;
        pEastRoom->calcRoomDimensions();
        showMapper(false);
        map()->resetUnsaved();

        // A custom line's first segment runs out of the middle of the room it
        // belongs to, so press just short of the middle: on it, the handler that
        // edits a line's points would take the press instead.
        dragFromTo(pointUnitsFromCentre(1, -0.2), pointUnitsFromCentre(1, 1.8));

        QVERIFY2(map()->isUnsaved(), "moving a room did not mark the map as changed");

        QCOMPARE(pEastRoom->x(), 1);
        QCOMPARE(pEastRoom->y(), 2);
        const QList<QPointF> movedLine = pEastRoom->customLines.value(qsl("n"));
        QCOMPARE(movedLine.size(), 2);
        QCOMPARE(movedLine.constFirst(), QPointF(1.0, 5.0));
        QCOMPARE(movedLine.constLast(), QPointF(1.0, 6.0));
    }

    void test_draggingARoomIsAnnouncedToTheOtherMapViewsOnceItIsDropped()
    {
        buildMap();
        showMapper(false);
        QCoreApplication::sendPostedEvents(map(), QEvent::MetaCall);
        QSignalSpy announced(map(), &TMap::signal_areaChanged);

        clickAt(pointUnitsFromCentre(1, 0));
        QCoreApplication::sendPostedEvents(map(), QEvent::MetaCall);
        QVERIFY2(announced.isEmpty(), "clicking a room without moving it was announced as a change");

        // Flushed after each step, as updateArea() merges every call made before its announcement goes out
        pressAt(pointUnitsFromCentre(1, 0));
        moveTo(pointUnitsFromCentre(1, 0));
        for (const double y : {1.0, 2.0}) {
            moveTo(pointUnitsFromCentre(1, y));
            QCOMPARE(roomPosition(kEastRoomId), QVector3D(1, static_cast<float>(y), 0));
            QCoreApplication::sendPostedEvents(map(), QEvent::MetaCall);
            QVERIFY2(announced.isEmpty(), "a step of the drag was announced, so the 3D view rebuilds its caches as the mouse moves");
        }
        releaseAt(pointUnitsFromCentre(1, 2));
        QCoreApplication::sendPostedEvents(map(), QEvent::MetaCall);
        QCOMPARE(announced.size(), 1);
        QCOMPARE(announced.first().first().toInt(), mAreaId);
    }

    void test_draggingRoomsOfTwoAreasIsAnnouncedForEveryArea()
    {
        buildMap();
        const int otherAreaId = map()->mpRoomDB->addArea(qsl("Next Door"));
        showMapper(false);
        dragFromTo(pointUnitsFromCentre(-1.5, 0.5), pointUnitsFromCentre(1.5, -0.5));
        QVERIFY(mp2dMap->mMultiSelectionSet.contains(kWestRoomId));
        QVERIFY(map()->setRoomArea(kWestRoomId, otherAreaId));
        QCoreApplication::sendPostedEvents(map(), QEvent::MetaCall);
        QSignalSpy announced(map(), &TMap::signal_areaChanged);

        dragFromTo(pointUnitsFromCentre(1, 0), pointUnitsFromCentre(1, 1));

        QCOMPARE(roomPosition(kWestRoomId), QVector3D(-1, 1, 0));
        QCoreApplication::sendPostedEvents(map(), QEvent::MetaCall);
        QCOMPARE(announced.size(), 1);
        QVERIFY2(announced.constFirst().constFirst().toInt() == -1, "only the shown area was announced, so a view of the other area goes on drawing its moved room where it was");
    }

    // The area files its rooms by position, by how far it reaches and by how
    // long their exits are; a dragged room has to be refiled in all of them
    // without the area rebuilding them from scratch.
    void test_aDraggedRoomIsFiledWhereItLanded()
    {
        buildMap();
        QVERIFY(map()->setExit(kPlayerRoomId, kEastRoomId, DIR_EAST));
        QVERIFY(map()->setExit(kEastRoomId, kPlayerRoomId, DIR_WEST));
        showMapper(false);
        QVERIFY(!area()->lodVisibleExitRooms(0, 1).contains(kPlayerRoomId));
        const quint32 lodRebuilds = area()->lodExitIndexRebuildCount();

        dragFromTo(pointUnitsFromCentre(1, -0.2), pointUnitsFromCentre(1, 1.8));

        QCOMPARE(area()->getRoomsByPosition(1, 2, 0), QList<int>{kEastRoomId});
        QVERIFY(area()->getRoomsByPosition(1, 0, 0).isEmpty());
        // The area's y extremes run the other way to the rooms' y:
        QCOMPARE(area()->min_y, -2);
        QCOMPARE(area()->yminForZ.value(0), -2);
        // The exit between the two rooms now spans two units, at both ends:
        const QList<int> lodRooms = area()->lodVisibleExitRooms(0, 1);
        QVERIFY(lodRooms.contains(kPlayerRoomId));
        QVERIFY(lodRooms.contains(kEastRoomId));
        QCOMPARE(area()->lodExitIndexRebuildCount(), lodRebuilds);
    }

    // Which of the rooms in a drag moves first is down to how a QSet orders
    // them, so one can briefly land on another that has yet to move away.
    void test_roomsDraggedTogetherCanLandWhereEachOtherWere()
    {
        buildMap();
        showMapper(false);
        dragFromTo(pointUnitsFromCentre(-1.5, 0.5), pointUnitsFromCentre(1.5, -0.5));
        QCOMPARE(mp2dMap->mMultiSelectionSet, (QSet<int>{kWestRoomId, kPlayerRoomId, kEastRoomId}));

        dragFromTo(pointUnitsFromCentre(0, -0.2), pointUnitsFromCentre(1, -0.2));

        QVERIFY(area()->getRoomsByPosition(-1, 0, 0).isEmpty());
        QCOMPARE(area()->getRoomsByPosition(0, 0, 0), QList<int>{kWestRoomId});
        QCOMPARE(area()->getRoomsByPosition(1, 0, 0), QList<int>{kPlayerRoomId});
        QCOMPARE(area()->getRoomsByPosition(2, 0, 0), QList<int>{kEastRoomId});
        QCOMPARE(area()->max_x, 2);
        QCOMPARE(area()->xmaxForZ.value(0), 2);
    }

    void test_draggingEveryRoomInTheAreaRefilesThemAll()
    {
        buildMap();
        showMapper(false);
        dragFromTo(pointUnitsFromCentre(-1.5, 1.5), pointUnitsFromCentre(1.5, -1.5));
        QCOMPARE(mp2dMap->mMultiSelectionSet, area()->getAreaRooms());

        dragFromTo(pointUnitsFromCentre(0, -0.2), pointUnitsFromCentre(1, -0.2));

        QVERIFY(area()->getRoomsByPosition(-1, 0, 0).isEmpty());
        QCOMPARE(area()->getRoomsByPosition(0, 0, 0), QList<int>{kWestRoomId});
        QCOMPARE(area()->getRoomsByPosition(2, 0, 0), QList<int>{kEastRoomId});
        QCOMPARE(area()->min_x, 0);
        QCOMPARE(area()->max_x, 2);
    }

    // Clicking a map label picks it up, and clicking it again puts it down.
    void test_clickingALabelPicksItUpAndClickingItAgainPutsItDown()
    {
        buildMap();
        showMapper(false);
        const int labelId = addTestLabel();

        clickAt(pointOnTestLabel());
        QVERIFY2(mp2dMap->mLabelHighlighted, "clicking a label did not pick it up");
        QVERIFY(area()->mMapLabels.value(labelId).highlight);

        clickAt(pointOnTestLabel());
        QVERIFY2(!mp2dMap->mLabelHighlighted, "clicking a picked up label did not put it down");
        QVERIFY(!area()->mMapLabels.value(labelId).highlight);
    }

    // Clicking anywhere else drops whatever label was held.
    void test_clickingAwayFromALabelPutsItDown()
    {
        buildMap();
        showMapper(false);
        addTestLabel();

        clickAt(pointOnTestLabel());
        QVERIFY(mp2dMap->mLabelHighlighted);

        clickAt(pointUnitsFromCentre(-3, -3));
        QVERIFY2(!mp2dMap->mLabelHighlighted, "a click away from the label left it picked up");
    }

    // A label on a level other than the one being shown is not there to click.
    void test_aLabelOnAnotherLevelCannotBePickedUp()
    {
        buildMap();
        showMapper(false);
        const int labelId = addLabel(QVector3D(kLabelPosition.x(), kLabelPosition.y(), 1), kLabelClickSize);

        clickAt(pointOnTestLabel());

        QVERIFY2(!mp2dMap->mLabelHighlighted, "a label a level up was picked up");
        QVERIFY(!area()->mMapLabels.value(labelId).highlight);
    }

    // With the map locked for viewing a label stays where it is.
    void test_aLabelCannotBePickedUpWhileViewing()
    {
        buildMap();
        showMapper(true);
        const int labelId = addTestLabel();

        clickAt(pointOnTestLabel());

        QVERIFY2(!mp2dMap->mLabelHighlighted, "a label was picked up while the map was locked for viewing");
        QVERIFY(!area()->mMapLabels.value(labelId).highlight);
    }

    // A label that has been picked up follows the mouse until it is put down, by the point it was picked up by.
    void test_aPickedUpLabelFollowsTheMouse()
    {
        buildMap();
        showMapper(false);
        const QVector3D where(2, 0, 0);
        const QSizeF clickSize(40, 20);
        const int labelId = addLabel(where, clickSize);

        pressAt(pointOnLabel(where, clickSize));
        QVERIFY(mp2dMap->mLabelHighlighted);
        moveTo(pointUnitsFromCentre(3, 1));

        // Picked up by its middle, a unit east and half a unit south of its corner
        const QVector3D moved = area()->mMapLabels.value(labelId).pos;
        QCOMPARE(static_cast<double>(moved.x()), 2.0);
        QCOMPARE(static_cast<double>(moved.y()), 1.5);
    }

    // A picture drawn behind the rooms is their backdrop, so a click on a room
    // over it must not pick the picture up and drag it out of place.
    void test_clickingARoomOverABackgroundImageSelectsTheRoomNotTheImage()
    {
        buildMap();
        showMapper(false);
        const int labelId = addMapImage(false);
        const QPoint onEastRoom = pointUnitsFromCentre(1, 0);

        for (const Qt::KeyboardModifiers modifiers : {Qt::KeyboardModifiers(), Qt::KeyboardModifiers(Qt::ShiftModifier), Qt::KeyboardModifiers(Qt::ControlModifier)}) {
            mp2dMap->mMultiSelectionSet.clear();
            pressAt(onEastRoom, modifiers);
            QVERIFY2(!area()->mMapLabels.value(labelId).highlight, qPrintable(qsl("a click on a room over a background image picked the image up (modifiers %1)").arg(modifiers.toInt())));
            QVERIFY(!mp2dMap->mLabelHighlighted);
            QVERIFY2(mp2dMap->mMultiSelectionSet.contains(kEastRoomId), qPrintable(qsl("a click on a room over a background image did not select it (modifiers %1)").arg(modifiers.toInt())));
            // Without a modifier the press picks the room up to move it instead
            if (modifiers != Qt::NoModifier) {
                moveTo(onEastRoom, modifiers);
                moveTo(pointUnitsFromCentre(1, 2), modifiers);
            }
            releaseAt(onEastRoom, modifiers);
            QCOMPARE(area()->mMapLabels.value(labelId).pos, kMapImagePosition);
        }
    }

    void test_rightClickingARoomOverABackgroundImageOffersTheRoomMenu()
    {
        buildMap();
        showMapper(false);
        const int labelId = addMapImage(false);

        rightClickAt(pointUnitsFromCentre(1, 0));

        QVERIFY2(contextMenuItem(qsl("Set exits...")), "a right click on a room over a background image did not offer the room menu");
        QVERIFY(!area()->mMapLabels.value(labelId).highlight);
        QCOMPARE(mp2dMap->mMultiSelectionSet, QSet<int>{kEastRoomId});
    }

    // Where no room is in the way a background image can still be picked up and moved.
    void test_aBackgroundImageClickedAwayFromTheRoomsCanBeMoved()
    {
        buildMap();
        showMapper(false);
        const int labelId = addMapImage(false);

        pressAt(pointOnMapImageAwayFromRooms());
        QVERIFY2(area()->mMapLabels.value(labelId).highlight, "a background image clicked where there is no room was not picked up");
        moveTo(pointOnMapImageAwayFromRooms() + QPoint(qRound(kPixelsPerMapUnit), qRound(2 * kPixelsPerMapUnit)));

        QCOMPARE(area()->mMapLabels.value(labelId).pos, kMapImagePosition + QVector3D(1, -2, 0));
    }

    // A picked-up image the next click lands on is put down, even where a room
    // is under the click too, or it would be left marked as picked up.
    void test_aCarriedBackgroundImageIsPutDownByAClickOverARoom()
    {
        buildMap();
        showMapper(false);
        const int labelId = addMapImage(false);
        const QPoint onEastRoom = pointUnitsFromCentre(1, 0);
        carryMapImageOverEastRoom(labelId);
        const QVector3D carriedTo = area()->mMapLabels.value(labelId).pos;

        pressAt(onEastRoom, Qt::ShiftModifier);

        QVERIFY2(!area()->mMapLabels.value(labelId).highlight, "a click over a room did not put down the image being carried");
        QVERIFY(!mp2dMap->mLabelHighlighted);
        releaseAt(onEastRoom, Qt::ShiftModifier);
        QCOMPARE(area()->mMapLabels.value(labelId).pos, carriedTo);
    }

    // An image meant to lie under the rooms is likely to be over one when the click that ends Move comes.
    void test_aBackgroundImageMovedFromItsMenuCanBePutDownOverARoom()
    {
        buildMap();
        showMapper(false);
        const int labelId = addMapImage(false);
        const QPoint onEastRoom = pointUnitsFromCentre(1, 0);

        rightClickAt(pointOnMapImageAwayFromRooms());
        QVERIFY(pickContextMenuItem(qsl("Move")));
        QVERIFY(mp2dMap->mMoveLabel);
        hoverTo(onEastRoom - QPoint(2, 2));
        const QVector3D putDownAt = area()->mMapLabels.value(labelId).pos;
        QVERIFY2(putDownAt != kMapImagePosition, "the image being moved did not follow the mouse");
        pressAt(onEastRoom);

        QVERIFY2(!mp2dMap->mMoveLabel, "a click over a room did not finish moving the image");
        QVERIFY2(!mp2dMap->mRoomBeingMoved, "the click that finished moving the image picked up the room under it");
        const QPoint dragTo = pointUnitsFromCentre(1, 2);
        moveTo(onEastRoom);
        moveTo(dragTo);
        releaseAt(dragTo);
        QVERIFY(!area()->mMapLabels.value(labelId).highlight);
        QCOMPARE(area()->mMapLabels.value(labelId).pos, putDownAt);
        TRoom* pEastRoom = map()->mpRoomDB->getRoom(kEastRoomId);
        QVERIFY(pEastRoom);
        QCOMPARE(pEastRoom->x(), 1);
        QCOMPARE(pEastRoom->y(), 0);
    }

    void test_rightClickingABackgroundImageBeingMovedOverARoomOffersTheLabelMenu()
    {
        buildMap();
        showMapper(false);
        const int labelId = addMapImage(false);
        const QPoint onEastRoom = pointUnitsFromCentre(1, 0);

        rightClickAt(pointOnMapImageAwayFromRooms());
        QVERIFY(pickContextMenuItem(qsl("Move")));
        hoverTo(onEastRoom - QPoint(2, 2));
        QVERIFY2(area()->mMapLabels.value(labelId).pos != kMapImagePosition, "the image being moved did not follow the mouse");
        rightClickAt(onEastRoom);

        QVERIFY2(!contextMenuItem(qsl("Set exits...")), "a right click on an image being moved offered the room menu instead of its own");
        QVERIFY(area()->mMapLabels.value(labelId).highlight);
    }

    // Closing a label's menu leaves the label marked as picked up, which must not stop a room drag.
    void test_aRoomCanBeDraggedAfterALabelMenuIsClosed()
    {
        buildMap();
        showMapper(false);
        addTestLabel();

        rightClickAt(pointOnTestLabel());
        QVERIFY(contextMenuItem(qsl("Move")));
        closeContextMenu();
        dragFromTo(pointUnitsFromCentre(1, 0), pointUnitsFromCentre(1, 2));

        TRoom* pEastRoom = map()->mpRoomDB->getRoom(kEastRoomId);
        QVERIFY(pEastRoom);
        QCOMPARE(pEastRoom->y(), 2);
    }

    void test_rightClickingARoomOverABackgroundImageAfterItsMenuIsClosedOffersTheRoomMenu()
    {
        buildMap();
        showMapper(false);
        addMapImage(false);

        rightClickAt(pointOnMapImageAwayFromRooms());
        QVERIFY(contextMenuItem(qsl("Move")));
        closeContextMenu();
        rightClickAt(pointUnitsFromCentre(1, 0));

        QVERIFY2(contextMenuItem(qsl("Set exits...")), "a right click on a room over a background image whose menu was just closed did not offer the room menu");
    }

    // Over a room on a background image, Alt and a drag moves the map, not the image.
    void test_holdingAltAndDraggingOverABackgroundImagePansTheMap()
    {
        buildMap();
        showMapper(false);
        const int labelId = addMapImage(false);

        dragFromTo(pointUnitsFromCentre(1, 0), pointUnitsFromCentre(1, -1), Qt::AltModifier);

        QCOMPARE(mp2dMap->mMapCenterY, -1.0);
        QVERIFY(!area()->mMapLabels.value(labelId).highlight);
        QCOMPARE(area()->mMapLabels.value(labelId).pos, kMapImagePosition);
    }

    // Alt and a press on a label pans the map; it does not pick the label up
    void test_holdingAltAndPressingOnALabelAwayFromTheRoomsPicksNothingUp()
    {
        buildMap();
        showMapper(false);
        const int labelId = addHalfDrawnLabel();

        dragFromTo(pointOnHalfDrawnLabel(true), pointOnHalfDrawnLabel(true) + QPoint(0, qRound(kPixelsPerMapUnit)), Qt::AltModifier);

        QVERIFY(!area()->mMapLabels.value(labelId).highlight);
        QCOMPARE(area()->mMapLabels.value(labelId).pos, kLabelPosition);
        QCOMPARE(mp2dMap->mMapCenterY, -1.0);
    }

    // Every label still picked up follows the mouse, so a click on the empty map puts all of them down and picking one
    // up puts down any other
    void test_onlyOneLabelIsEverPickedUp()
    {
        buildMap();
        showMapper(false);
        const int first = addHalfDrawnLabel();
        const int second = addHalfDrawnLabel();
        area()->mMapLabels[second].pos += QVector3D(0, -2, 0);
        renderFrame();
        const QPoint onSecond = pointOnHalfDrawnLabel(true) + QPoint(0, qRound(2 * kPixelsPerMapUnit));

        clickAt(pointOnHalfDrawnLabel(true));
        QVERIFY(area()->mMapLabels.value(first).highlight);
        clickAt(pointUnitsFromCentre(-4, -4));
        QVERIFY2(!area()->mMapLabels.value(first).highlight, "a click on the empty map left a label picked up");

        area()->mMapLabels[first].highlight = true;
        clickAt(onSecond);
        QVERIFY(area()->mMapLabels.value(second).highlight);
        QVERIFY2(!area()->mMapLabels.value(first).highlight, "picking up a label left another picked up");
    }

    // A custom line is drawn over a background image, so a click on it is the line's as it would be without the image
    void test_aCustomLineOverABackgroundImageTakesTheClick()
    {
        buildMap();
        QVERIFY(addLineToTheEastRoom());
        showMapper(false);
        const int labelId = addMapImage(false);
        area()->mMapLabels[labelId].pos = QVector3D(-2, 5, 0);
        renderFrame();
        const QPoint onLine = pointUnitsFromCentre(1, 3.5);

        // With a room selected the first click only deselects it
        clickAt(pointUnitsFromCentre(-1, 0));
        QVERIFY(!mp2dMap->mMultiSelectionSet.isEmpty());
        clickAt(onLine);
        QVERIFY(mp2dMap->mMultiSelectionSet.isEmpty());
        QVERIFY2(!area()->mMapLabels.value(labelId).highlight, "a click on a line over a background image picked the image up");
        clickAt(onLine);
        QCOMPARE(mp2dMap->mCustomLineSelectedRoom, kLineRoomId);

        rightClickAt(onLine);
        QVERIFY2(contextMenuItem(qsl("Add point")) && !contextMenuItem(qsl("Move")), "a right click on a selected line over a background image did not offer the line menu");
        QVERIFY(!area()->mMapLabels.value(labelId).highlight);
    }

    // A click anywhere else puts a picked-up label down, also where a line or a room takes that click
    void test_aClickOnALineOrARoomPutsDownALabelElsewhere()
    {
        buildMap();
        QVERIFY(addLineToTheEastRoom());
        showMapper(false);
        const int labelId = addHalfDrawnLabel();

        clickAt(pointOnHalfDrawnLabel(true));
        QVERIFY(area()->mMapLabels.value(labelId).highlight);
        clickAt(pointUnitsFromCentre(1, 3.5));
        QCOMPARE(mp2dMap->mCustomLineSelectedRoom, kLineRoomId);
        QVERIFY2(!area()->mMapLabels.value(labelId).highlight && !mp2dMap->mLabelHighlighted, "a click on a line left a label picked up");

        clickAt(pointOnHalfDrawnLabel(true));
        QVERIFY(area()->mMapLabels.value(labelId).highlight);
        clickAt(pointUnitsFromCentre(-1, 0));
        QVERIFY2(!area()->mMapLabels.value(labelId).highlight && !mp2dMap->mLabelHighlighted, "a click on a room left a label picked up");
        QCOMPARE(area()->mMapLabels.value(labelId).pos, kLabelPosition);
    }

    void test_rightClickingABackgroundImageAwayFromTheRoomsOffersTheLabelMenu()
    {
        buildMap();
        showMapper(false);
        const int labelId = addMapImage(false);

        rightClickAt(pointOnMapImageAwayFromRooms());

        QVERIFY2(contextMenuItem(qsl("Move")) && !contextMenuItem(qsl("Set exits...")), "a right click on a background image where there is no room did not offer the label menu");
        QVERIFY(area()->mMapLabels.value(labelId).highlight);
    }

    // In grid mode every cell of a block of rooms takes the click, so an image lined up with the block has no spot of its own.
    void test_aBackgroundImageWhollyUnderRoomsCanBeMovedFromTheRoomMenu()
    {
        buildMap(true);
        showMapper(false);
        const int labelId = addMapImageOverTheRooms();

        rightClickAt(pointUnitsFromCentre(1, 0));
        QVERIFY2(contextMenuItem(qsl("Set exits...")), "a right click on a room over a background image did not offer the room menu");
        QVERIFY2(pickContextMenuItem(qsl("Move label")), "the room menu did not offer to move the image under the room");
        QVERIFY(mp2dMap->mMoveLabel);
        QVERIFY(area()->mMapLabels.value(labelId).highlight);
        hoverTo(pointUnitsFromCentre(2, 2));
        pressAt(pointUnitsFromCentre(2, 2));
        releaseAt(pointUnitsFromCentre(2, 2));

        QVERIFY(!mp2dMap->mMoveLabel);
        QVERIFY(!area()->mMapLabels.value(labelId).highlight);
        QCOMPARE(area()->mMapLabels.value(labelId).pos, QVector3D(2, 2, 0));
    }

    void test_aBackgroundImageWhollyUnderRoomsCanBeDeletedFromTheRoomMenu()
    {
        buildMap(true);
        showMapper(false);
        const int labelId = addMapImageOverTheRooms();
        const int otherLabelId = addTestLabel();

        rightClickAt(pointUnitsFromCentre(-1, 1));
        QVERIFY2(pickContextMenuItem(qsl("Delete label")), "the room menu did not offer to delete the image under the room");

        QVERIFY2(!area()->mMapLabels.contains(labelId), "the image under the room was not deleted");
        QVERIFY2(area()->mMapLabels.contains(otherLabelId), "deleting the image under the room deleted another label too");
        QVERIFY(!mp2dMap->mLabelHighlighted);
    }

    // A small label laid on a room over a background image is drawn on top of the image, and must not be shadowed by it.
    void test_eachLabelUnderARoomCanBeReachedFromTheRoomMenu()
    {
        buildMap();
        showMapper(false);
        const int imageId = addMapImage(false);
        const int iconId = addLabel(QVector3D(0.9F, 0.1F, 0), QSizeF(4, 4));

        rightClickAt(pointUnitsFromCentre(1, 0));
        QVERIFY(contextMenuItem(qsl("Set exits...")));
        QVERIFY2(!contextMenuItem(qsl("Delete label")), "the room menu offered to delete just one of the two labels under the room");
        QVERIFY2(contextSubmenuItem(qsl("Image label %1").arg(imageId), qsl("Delete")), "the room menu did not offer the background image under the room");
        QAction* pDeleteIcon = contextSubmenuItem(qsl("Label: a label"), qsl("Delete"));
        QVERIFY2(pDeleteIcon, "the room menu did not offer the small label lying on the room");
        pDeleteIcon->trigger();
        closeContextMenu();

        QVERIFY2(!area()->mMapLabels.contains(iconId), "the small label under the room was not deleted");
        QVERIFY2(area()->mMapLabels.contains(imageId), "deleting the small label deleted the background image too");
    }

    void test_theRoomMenuOffersNoLabelActionsWithoutALabelUnderTheRoom()
    {
        buildMap();
        showMapper(false);
        addTestLabel();

        rightClickAt(pointUnitsFromCentre(1, 0));

        QVERIFY(contextMenuItem(qsl("Set exits...")));
        QVERIFY2(!contextMenuItem(qsl("Move label")) && !contextMenuItem(qsl("Delete label")), "the room menu offered label actions with no label under the room");
    }

    // A picture drawn over the rooms hides them, so it is what a click there lands on.
    void test_clickingARoomUnderAnImageOnTopPicksTheImageUp()
    {
        buildMap();
        showMapper(false);
        const int labelId = addMapImage(true);

        pressAt(pointUnitsFromCentre(1, 0), Qt::ShiftModifier);

        QVERIFY2(area()->mMapLabels.value(labelId).highlight, "a click on an image drawn over the rooms did not pick it up");
    }

    // A room the map is locked for viewing cannot be dragged out of place by a
    // stray click.
    void test_aRoomCannotBeDraggedWhileViewing()
    {
        buildMap();
        showMapper(true);

        dragFromTo(pointUnitsFromCentre(1, 0), pointUnitsFromCentre(1, 2));

        TRoom* pEastRoom = map()->mpRoomDB->getRoom(kEastRoomId);
        QVERIFY(pEastRoom);
        QCOMPARE(pEastRoom->x(), 1);
        QCOMPARE(pEastRoom->y(), 0);
    }

    // ---------------------------------------------------------------------
    // The middle button pans the map on a timer, away from where it went down.
    // ---------------------------------------------------------------------

    void test_holdingTheMiddleButtonOffToOneSidePansTheMapThatWay()
    {
        buildMap();
        showMapper(true);

        middlePressAt(viewCentre());
        QVERIFY2(panning(), "the pointer should be hidden while the pan runs");
        middleMoveTo(viewCentre() + QPoint(60, 0));
        letThePanRun();

        QVERIFY2(mp2dMap->mMapCenterX > 0.0, "holding the mouse east of the press should carry the view east");
        QCOMPARE(mp2dMap->mMapCenterY, 0.0);

        const qreal afterOneWindow = mp2dMap->mMapCenterX;
        letThePanRun();
        QVERIFY2(mp2dMap->mMapCenterX > afterOneWindow, "the view should keep moving for as long as the mouse is held off the spot");

        holdTheButton();
        middleReleaseAt(viewCentre() + QPoint(60, 0));
        QVERIFY2(!panning(), "releasing after a hold should end the pan and put the pointer back");
        verifyNothingPansAnyMore();
    }

    void test_theMiddleButtonPansVerticallyToo()
    {
        buildMap();
        showMapper(true);

        middlePressAt(viewCentre());
        middleMoveTo(viewCentre() + QPoint(0, 60));
        letThePanRun();

        QCOMPARE(mp2dMap->mMapCenterX, 0.0);
        // The Alt-drag case above pins down that a negative centre Y is the view
        // over the north room, so south of the press is a positive one.
        QVERIFY2(mp2dMap->mMapCenterY > 0.0, "holding the mouse south of the press should carry the view south");

        holdTheButton();
        middleReleaseAt(viewCentre() + QPoint(0, 60));
    }

    // A hand is never perfectly still, so the pan does not start until the
    // mouse is clearly off the spot it went down on.
    void test_theMiddleButtonDoesNotPanForAWobble()
    {
        buildMap();
        showMapper(true);

        middlePressAt(viewCentre());
        QVERIFY2(panning(), "the pan should be armed from the press, even before the mouse moves");
        middleMoveTo(viewCentre() + QPoint(5, 5));
        letThePanRun();

        QCOMPARE(mp2dMap->mMapCenterX, 0.0);
        QCOMPARE(mp2dMap->mMapCenterY, 0.0);

        holdTheButton();
        middleReleaseAt(viewCentre() + QPoint(5, 5));
    }

    void test_theFurtherTheMouseIsHeldTheFasterTheMapPans()
    {
        buildMap();
        showMapper(true);

        middlePressAt(viewCentre());
        middleMoveTo(viewCentre() + QPoint(30, 0));
        const qreal nearby = eastwardPanPerTick();

        middleMoveTo(viewCentre() + QPoint(150, 0));
        const qreal farAway = eastwardPanPerTick();

        QVERIFY(nearby > 0.0);
        QVERIFY2(farAway > nearby * 2, qPrintable(qsl("30px off moved the view %1 a tick, 150px off moved it %2").arg(nearby).arg(farAway)));

        holdTheButton();
        middleReleaseAt(viewCentre() + QPoint(150, 0));
    }

    // The speed tops out well inside the widget, so flinging the mouse to the
    // far edge does not send the map flying.
    void test_thePanStopsGettingFasterOnceTheMouseIsFarEnoughAway()
    {
        buildMap();
        showMapper(true);

        middlePressAt(viewCentre());
        middleMoveTo(viewCentre() + QPoint(500, 0));
        const qreal atFiveHundred = eastwardPanPerTick();

        middleMoveTo(viewCentre() + QPoint(1500, 0));
        const qreal atFifteenHundred = eastwardPanPerTick();

        QVERIFY(atFiveHundred > 0.0);
        QCOMPARE(atFifteenHundred, atFiveHundred);

        holdTheButton();
        middleReleaseAt(viewCentre() + QPoint(1500, 0));
    }

    // A click, as opposed to a hold, leaves the pan running hands-free until
    // another button press stops it.
    void test_aQuickMiddleClickLeavesThePanRunningUntilAnyButtonIsPressed()
    {
        buildMap();
        showMapper(true);

        middlePressAt(viewCentre());
        middleReleaseAt(viewCentre());
        QVERIFY2(panning(), "a quick click should leave the pan running");

        // With no button down there are no move events to follow, so the pan
        // reads the pointer's position for itself.
        const QPoint east = mp2dMap->mapToGlobal(viewCentre() + QPoint(60, 0));
        QCursor::setPos(east);
        if (QCursor::pos() != east) {
            QSKIP("this platform does not let a test move the pointer, so there is nothing for a hands-free pan to follow");
        }
        letThePanRun();
        QVERIFY2(mp2dMap->mMapCenterX > 0.0, "a hands-free pan should follow the pointer east of where the click was");

        clickAt(viewCentre());
        verifyNothingPansAnyMore();
    }

    void test_aSecondMiddlePressEndsAHandsFreePan()
    {
        buildMap();
        showMapper(true);

        middlePressAt(viewCentre());
        middleReleaseAt(viewCentre());
        QVERIFY(panning());

        middlePressAt(viewCentre());
        QVERIFY2(!panning(), "the middle button should stop the pan it started");
        middleReleaseAt(viewCentre());
        QVERIFY2(!panning(), "letting go of the button that stopped the pan should not start it again");
        verifyNothingPansAnyMore();
    }

    // The press that ends a hands-free pan is not swallowed: it still does
    // whatever it would have done on a map that was standing still.
    void test_aDragThatEndsAHandsFreePanStillPansByTheDrag()
    {
        buildMap();
        showMapper(true);

        middlePressAt(viewCentre());
        middleReleaseAt(viewCentre());
        QVERIFY(panning());

        dragFromTo(viewCentre(), viewCentre() + QPoint(qRound(kPixelsPerMapUnit), 0));
        QCOMPARE(mp2dMap->mMapCenterX, -1.0);
        verifyNothingPansAnyMore();
    }

    // Clicking a room while editing selects it, and that press has to end a
    // hands-free pan like any other rather than being used up by the selection.
    void test_clickingARoomWhileEditingEndsAHandsFreePan()
    {
        buildMap();
        showMapper(false);

        middlePressAt(viewCentre());
        middleReleaseAt(viewCentre());
        QVERIFY(panning());

        clickAt(pointUnitsFromCentre(1, 0));
        QVERIFY2(mp2dMap->mMultiSelectionSet.contains(kEastRoomId), "the click that ends the pan should still select the room");
        verifyNothingPansAnyMore();
    }

    // Editing does not need the middle button for anything else, so it pans
    // there too.
    void test_theMiddleButtonPansWhileEditingToo()
    {
        buildMap();
        showMapper(false);

        middlePressAt(viewCentre());
        middleMoveTo(viewCentre() + QPoint(60, 0));
        letThePanRun();

        QVERIFY(mp2dMap->mMapCenterX > 0.0);

        holdTheButton();
        middleReleaseAt(viewCentre() + QPoint(60, 0));
        QVERIFY(!panning());
    }


    // ---------------------------------------------------------------------
    // Custom exit lines: clicking points into a new one, and picking up and
    // reshaping one that is already drawn.
    // ---------------------------------------------------------------------

    void test_clickingWhileDrawingACustomLineAddsAPointThere()
    {
        buildMap();
        showMapper(false);
        TRoom* pRoom = startDrawingALine(kPlayerRoomId, qsl("e"));
        QVERIFY(pRoom);

        // Each point is a change to the map, which views keeping what they drew from it go by
        quint64 revision = mpHost->mpMap->revision();
        clickAt(pointUnitsFromCentre(0.5, 0.5));
        QVERIFY(mpHost->mpMap->revision() > revision);
        revision = mpHost->mpMap->revision();
        clickAt(pointUnitsFromCentre(1.5, 0.5));
        QVERIFY(mpHost->mpMap->revision() > revision);

        const QList<QPointF> expected{QPointF(0.5, 0.5), QPointF(1.5, 0.5)};
        QCOMPARE(pRoom->customLines.value(qsl("e")), expected);
    }

    // The line is being drawn, so a click that lands on a room is a point on
    // the line and not a room being picked.
    void test_aClickOnARoomWhileDrawingAddsAPointRatherThanSelectingIt()
    {
        buildMap();
        showMapper(false);
        TRoom* pRoom = startDrawingALine(kPlayerRoomId, qsl("e"));
        QVERIFY(pRoom);

        clickAt(pointUnitsFromCentre(1, 0));

        QCOMPARE(pRoom->customLines.value(qsl("e")), QList<QPointF>{QPointF(1.0, 0.0)});
        QVERIFY2(mp2dMap->mMultiSelectionSet.isEmpty(), "the room under the click was selected instead of taking a point");
    }

    void test_pointsLandOnTheHalfGridWhileSnappingIsOn()
    {
        buildMap();
        showMapper(false);
        TRoom* pRoom = startDrawingALine(kPlayerRoomId, qsl("e"));
        QVERIFY(pRoom);
        mp2dMap->slot_setSnapCustomLinePointsToGrid(true);

        // 7 pixels east and 3 north is 0.35 by 0.15 of a unit: nearer the half
        // line on one axis and the whole one on the other.
        clickAt(viewCentre() + QPoint(7, -3));

        QCOMPARE(pRoom->customLines.value(qsl("e")), QList<QPointF>{QPointF(0.5, 0.0)});
    }

    void test_aRightClickWhileDrawingOffersToUndoTheLastPoint()
    {
        buildMap();
        showMapper(false);
        TRoom* pRoom = startDrawingALine(kPlayerRoomId, qsl("e"));
        QVERIFY(pRoom);
        clickAt(pointUnitsFromCentre(0.5, 0.5));
        clickAt(pointUnitsFromCentre(1.5, 0.5));

        rightClickAt(pointUnitsFromCentre(2, 0.5));
        QVERIFY2(pickContextMenuItem(qsl("Undo")), "a right click while drawing did not put up a menu with Undo on it");

        QCOMPARE(pRoom->customLines.value(qsl("e")), QList<QPointF>{QPointF(0.5, 0.5)});
        QVERIFY2(mp2dMap->mCustomLinesRoomFrom == kPlayerRoomId, "undoing a point ended the drawing");
    }

    void test_finishingFromTheMenuEndsTheDrawingAndKeepsTheLine()
    {
        buildMap();
        showMapper(false);
        TRoom* pRoom = startDrawingALine(kPlayerRoomId, qsl("e"));
        QVERIFY(pRoom);
        clickAt(pointUnitsFromCentre(0.5, 0.5));

        rightClickAt(pointUnitsFromCentre(2, 0.5));
        QVERIFY2(pickContextMenuItem(qsl("Finish")), "a right click while drawing did not put up a menu with Finish on it");

        QCOMPARE(mp2dMap->mCustomLinesRoomFrom, 0);
        QCOMPARE(pRoom->customLines.value(qsl("e")), QList<QPointF>{QPointF(0.5, 0.5)});
        // and a click is a click again, not another point
        clickAt(pointUnitsFromCentre(1.5, 0.5));
        QCOMPARE(pRoom->customLines.value(qsl("e")).size(), 1);
    }

    // Turning snapping on pulls the points already drawn onto the grid, and
    // turning it off again puts them back where they were clicked.
    void test_snappingFromTheMenuMovesThePointsAlreadyDrawnAndUnsnappingRestoresThem()
    {
        buildMap();
        showMapper(false);
        TRoom* pRoom = startDrawingALine(kPlayerRoomId, qsl("e"));
        QVERIFY(pRoom);
        clickAt(viewCentre() + QPoint(7, -3));
        const QList<QPointF> asClicked = pRoom->customLines.value(qsl("e"));
        QCOMPARE(asClicked.size(), 1);
        QVERIFY2((asClicked.first() - QPointF(0.35, 0.15)).manhattanLength() < 0.001, "the point should be where the click landed, off the grid");

        rightClickAt(pointUnitsFromCentre(2, 0.5));
        QAction* pSnap = contextMenuItem(qsl("Snap points to grid"));
        QVERIFY2(pSnap, "a right click while drawing did not put up a menu with snapping on it");
        pSnap->setChecked(true);
        QCOMPARE(pRoom->customLines.value(qsl("e")), QList<QPointF>{QPointF(0.5, 0.0)});

        pSnap->setChecked(false);
        QCOMPARE(pRoom->customLines.value(qsl("e")), asClicked);
        closeContextMenu();
    }

    // Snapping remembers where the points were so that turning it off can put
    // them back, but a point clicked in while it was on has no earlier place
    // to go back to and stays where it is.
    void test_turningSnappingOffKeepsThePointsAddedWhileItWasOn()
    {
        buildMap();
        showMapper(false);
        TRoom* pRoom = startDrawingALine(kPlayerRoomId, qsl("e"));
        QVERIFY(pRoom);
        clickAt(viewCentre() + QPoint(7, -3));
        const QList<QPointF> asClicked = pRoom->customLines.value(qsl("e"));
        QCOMPARE(asClicked.size(), 1);

        mp2dMap->slot_setSnapCustomLinePointsToGrid(true);
        clickAt(pointUnitsFromCentre(1.5, 0.5));
        const QList<QPointF> whileSnapping{QPointF(0.5, 0.0), QPointF(1.5, 0.5)};
        QCOMPARE(pRoom->customLines.value(qsl("e")), whileSnapping);

        mp2dMap->slot_setSnapCustomLinePointsToGrid(false);
        const QList<QPointF> expected{asClicked.first(), QPointF(1.5, 0.5)};
        QCOMPARE(pRoom->customLines.value(qsl("e")), expected);
    }

    // A point that was dragged somewhere else while snapping was on has been
    // put where the user wanted it, so it stays there too.
    void test_turningSnappingOffLeavesAPointThatWasDraggedWhileItWasOn()
    {
        buildMap();
        QVERIFY(addLineToTheEastRoom());
        TRoom* pRoom = map()->mpRoomDB->getRoom(kLineRoomId);
        pRoom->customLines[kLineExit] = {QPointF(1.2, 3.1), QPointF(1.0, 4.0)};
        showMapper(false);
        // halfway along the first segment, which the off-grid point tilts
        clickAt(pointUnitsFromCentre(1.1, 1.55));
        QCOMPARE(mp2dMap->mCustomLineSelectedRoom, kLineRoomId);
        mp2dMap->slot_setSnapCustomLinePointsToGrid(true);
        QCOMPARE(linePoints(), lineAsDrawn());

        dragFromTo(pointUnitsFromCentre(1, 3), pointUnitsFromCentre(2, 3));
        mp2dMap->slot_setSnapCustomLinePointsToGrid(false);

        const QList<QPointF> expected{QPointF(2.0, 3.0), QPointF(1.0, 4.0)};
        QCOMPARE(linePoints(), expected);
    }

    void test_turningSnappingOffRestoresAPointThatHadAnotherAddedInFrontOfIt()
    {
        buildMap();
        QVERIFY(addLineToTheEastRoom());
        TRoom* pRoom = map()->mpRoomDB->getRoom(kLineRoomId);
        pRoom->customLines[kLineExit] = {QPointF(1.2, 3.1), QPointF(1.0, 4.0)};
        showMapper(false);
        clickAt(pointUnitsFromCentre(1.1, 1.55));
        QCOMPARE(mp2dMap->mCustomLineSelectedRoom, kLineRoomId);
        mp2dMap->slot_setSnapCustomLinePointsToGrid(true);
        QCOMPARE(linePoints(), lineAsDrawn());

        clickAt(pointUnitsFromCentre(1, 3));
        QCOMPARE(mp2dMap->mCustomLineSelectedPoint, 0);
        rightClickAt(pointUnitsFromCentre(1, 3));
        QVERIFY(pickContextMenuItem(qsl("Add point")));
        mp2dMap->slot_setSnapCustomLinePointsToGrid(false);

        const QList<QPointF> expected{QPointF(1.0, 2.0), QPointF(1.2, 3.1), QPointF(1.0, 4.0)};
        QCOMPARE(linePoints(), expected);
    }

    void test_turningSnappingOffRestoresAPointThatHadTheOneBeforeItRemoved()
    {
        buildMap();
        QVERIFY(addLineToTheEastRoom());
        TRoom* pRoom = map()->mpRoomDB->getRoom(kLineRoomId);
        pRoom->customLines[kLineExit] = {QPointF(1.2, 3.1), QPointF(1.0, 4.0), QPointF(1.2, 5.1)};
        showMapper(false);
        clickAt(pointUnitsFromCentre(1.1, 1.55));
        QCOMPARE(mp2dMap->mCustomLineSelectedRoom, kLineRoomId);
        mp2dMap->slot_setSnapCustomLinePointsToGrid(true);
        const QList<QPointF> snapped{QPointF(1.0, 3.0), QPointF(1.0, 4.0), QPointF(1.0, 5.0)};
        QCOMPARE(linePoints(), snapped);

        clickAt(pointUnitsFromCentre(1, 3));
        QCOMPARE(mp2dMap->mCustomLineSelectedPoint, 0);
        rightClickAt(pointUnitsFromCentre(1, 3));
        QVERIFY(pickContextMenuItem(qsl("Remove point")));
        mp2dMap->slot_setSnapCustomLinePointsToGrid(false);

        const QList<QPointF> expected{QPointF(1.0, 4.0), QPointF(1.2, 5.1)};
        QCOMPARE(linePoints(), expected);
    }

    void test_unsnappingLeavesAPointAloneAfterTheOneSnappedOntoItWasDraggedAway()
    {
        buildMap();
        QVERIFY(addLineToTheEastRoom());
        TRoom* pRoom = map()->mpRoomDB->getRoom(kLineRoomId);
        pRoom->customLines[kLineExit] = {QPointF(1.2, 3.1), QPointF(1.0, 3.0)};
        showMapper(false);
        // halfway along the first segment, which the off-grid point tilts
        clickAt(pointUnitsFromCentre(1.1, 1.55));
        QCOMPARE(mp2dMap->mCustomLineSelectedRoom, kLineRoomId);
        mp2dMap->slot_setSnapCustomLinePointsToGrid(true);
        const QList<QPointF> snapped{QPointF(1.0, 3.0), QPointF(1.0, 3.0)};
        QCOMPARE(linePoints(), snapped);

        dragFromTo(pointUnitsFromCentre(1, 3), pointUnitsFromCentre(2, 3));
        QCOMPARE(mp2dMap->mCustomLineSelectedPoint, 0);
        mp2dMap->slot_setSnapCustomLinePointsToGrid(false);

        const QList<QPointF> expected{QPointF(2.0, 3.0), QPointF(1.0, 3.0)};
        QCOMPARE(linePoints(), expected);
    }

    void test_clickingOnACustomLineSelectsIt()
    {
        buildMap();
        QVERIFY(addLineToTheEastRoom());
        showMapper(false);

        clickAt(pointUnitsFromCentre(1, 2));

        QCOMPARE(mp2dMap->mCustomLineSelectedRoom, kLineRoomId);
        QCOMPARE(mp2dMap->mCustomLineSelectedExit, kLineExit);
        QCOMPARE(mp2dMap->mCustomLineSelectedPoint, -1);
    }

    // A click that misses every line by more than a whisker drops whatever
    // line was selected.
    void test_clickingClearOfEveryCustomLineDropsTheSelectedOne()
    {
        buildMap();
        QVERIFY(addLineToTheEastRoom());
        showMapper(false);
        clickAt(pointUnitsFromCentre(1, 2));
        QCOMPARE(mp2dMap->mCustomLineSelectedRoom, kLineRoomId);

        clickAt(pointUnitsFromCentre(1.5, 2));

        QCOMPARE(mp2dMap->mCustomLineSelectedRoom, 0);
        QVERIFY(mp2dMap->mCustomLineSelectedExit.isEmpty());
    }

    void test_aCustomLineCannotBeSelectedWhileViewing()
    {
        buildMap();
        QVERIFY(addLineToTheEastRoom());
        showMapper(true);

        clickAt(pointUnitsFromCentre(1, 2));

        QCOMPARE(mp2dMap->mCustomLineSelectedRoom, 0);
    }

    // While any rooms are selected the clicks are theirs, so a line cannot be
    // picked up until they are dropped.
    void test_aCustomLineIsLeftAloneWhileRoomsAreSelected()
    {
        buildMap();
        QVERIFY(addLineToTheEastRoom());
        showMapper(false);
        clickAt(pointUnitsFromCentre(-1, 0));
        QCOMPARE(mp2dMap->mMultiSelectionSet, QSet<int>{kWestRoomId});

        clickAt(pointUnitsFromCentre(1, 2));

        QCOMPARE(mp2dMap->mCustomLineSelectedRoom, 0);
    }

    // Once the line is selected its points can be picked up and dragged, which
    // is how a line is reshaped after it was drawn.
    void test_draggingAPointOfTheSelectedLineMovesIt()
    {
        buildMap();
        QVERIFY(addLineToTheEastRoom());
        showMapper(false);
        clickAt(pointUnitsFromCentre(1, 2));
        map()->resetUnsaved();

        dragFromTo(pointUnitsFromCentre(1, 3), pointUnitsFromCentre(2, 3));

        const QList<QPointF> expected{QPointF(2.0, 3.0), QPointF(1.0, 4.0)};
        QCOMPARE(linePoints(), expected);
        QVERIFY2(map()->isUnsaved(), "moving a point did not mark the map as needing a save");
    }

    // With one line selected, a press on a point of another line takes hold
    // of that point, on that line - not the same-numbered point of the line
    // that was selected before.
    void test_grabbingAPointOfAnotherLineTakesHoldOfThatLine()
    {
        buildMap();
        QVERIFY(addLineToTheEastRoom());
        TRoom* pWest = map()->mpRoomDB->getRoom(kWestRoomId);
        QVERIFY(pWest);
        pWest->customLines[qsl("n")] = {QPointF(-1.0, 3.0), QPointF(-1.0, 4.0)};
        pWest->customLinesColor[qsl("n")] = QColor(0, 0, 255);
        pWest->customLinesStyle[qsl("n")] = Qt::SolidLine;
        pWest->customLinesArrow[qsl("n")] = false;
        pWest->calcRoomDimensions();
        showMapper(false);
        clickAt(pointUnitsFromCentre(1, 2));
        QCOMPARE(mp2dMap->mCustomLineSelectedRoom, kLineRoomId);

        dragFromTo(pointUnitsFromCentre(-1, 4), pointUnitsFromCentre(-2, 4));

        QCOMPARE(mp2dMap->mCustomLineSelectedRoom, kWestRoomId);
        QCOMPARE(mp2dMap->mCustomLineSelectedPoint, 1);
        const QList<QPointF> westExpected{QPointF(-1.0, 3.0), QPointF(-2.0, 4.0)};
        QCOMPARE(pWest->customLines.value(qsl("n")), westExpected);
        QCOMPARE(linePoints(), lineAsDrawn());
    }

    void test_draggingAPointWithSnappingOnLandsItOnTheHalfGrid()
    {
        buildMap();
        QVERIFY(addLineToTheEastRoom());
        showMapper(false);
        clickAt(pointUnitsFromCentre(1, 2));
        mp2dMap->slot_setSnapCustomLinePointsToGrid(true);

        // 27 pixels east and 63 north is 1.35 by 3.15 of a unit
        dragFromTo(pointUnitsFromCentre(1, 3), viewCentre() + QPoint(27, -63));

        const QList<QPointF> expected{QPointF(1.5, 3.0), QPointF(1.0, 4.0)};
        QCOMPARE(linePoints(), expected);
    }

    // The first press on a line only selects it, so a drag that starts on a
    // point of a line that was not selected yet leaves the point alone.
    void test_aPointCannotBeDraggedUntilItsLineIsSelected()
    {
        buildMap();
        QVERIFY(addLineToTheEastRoom());
        showMapper(false);

        dragFromTo(pointUnitsFromCentre(1, 4), pointUnitsFromCentre(2, 4));

        QCOMPARE(mp2dMap->mCustomLineSelectedRoom, kLineRoomId);
        QCOMPARE(linePoints(), lineAsDrawn());
    }

    // A point stays selected once the left button is released, so that the
    // context menu can act on it. Every later move over the map therefore has
    // to be told apart from a drag of that point by which button is held down
    // (#8397).
    void test_aSelectedPointIsOnlyDraggedByTheLeftButton()
    {
        buildMap();
        QVERIFY(addLineToTheEastRoom());
        showMapper(false);
        clickAt(pointUnitsFromCentre(1, 2));
        clickAt(pointUnitsFromCentre(1, 4));
        QCOMPARE(mp2dMap->mCustomLineSelectedPoint, 1);

        // the right button held down on the way to the point's context menu
        sendMouse(QEvent::MouseMove, pointUnitsFromCentre(2, 4), Qt::NoButton, Qt::RightButton, Qt::NoModifier);

        QCOMPARE(linePoints(), lineAsDrawn());
    }

    void test_theMenuOnASelectedLineCanDeleteIt()
    {
        buildMap();
        TRoom* pRoom = addLineToTheEastRoom();
        QVERIFY(pRoom);
        showMapper(false);
        clickAt(pointUnitsFromCentre(1, 2));

        rightClickAt(pointUnitsFromCentre(1, 2));
        QVERIFY2(pickContextMenuItem(qsl("Delete line")), "a right click on the selected line did not put up a menu with Delete line on it");

        QVERIFY2(!pRoom->customLines.contains(kLineExit), "the line is still there");
        QVERIFY2(!pRoom->customLinesColor.contains(kLineExit), "the line's colour outlived it");
        QCOMPARE(mp2dMap->mCustomLineSelectedRoom, 0);
    }

    void test_theMenuOnASelectedPointCanRemoveIt()
    {
        buildMap();
        QVERIFY(addLineToTheEastRoom());
        showMapper(false);
        clickAt(pointUnitsFromCentre(1, 2));
        clickAt(pointUnitsFromCentre(1, 4));
        QCOMPARE(mp2dMap->mCustomLineSelectedPoint, 1);

        rightClickAt(pointUnitsFromCentre(1, 4));
        QVERIFY2(pickContextMenuItem(qsl("Remove point")), "a right click on the selected point did not put up a menu with Remove point on it");

        QCOMPARE(linePoints(), QList<QPointF>{QPointF(1.0, 3.0)});
        QCOMPARE(mp2dMap->mCustomLineSelectedPoint, 0);
    }

    // Adding a point splits the segment that leads to the selected point, so
    // that stretch of the line can then be bent.
    void test_theMenuOnASelectedPointCanAddOneHalfwayBackAlongTheLine()
    {
        buildMap();
        QVERIFY(addLineToTheEastRoom());
        showMapper(false);
        clickAt(pointUnitsFromCentre(1, 2));
        clickAt(pointUnitsFromCentre(1, 4));
        QCOMPARE(mp2dMap->mCustomLineSelectedPoint, 1);

        rightClickAt(pointUnitsFromCentre(1, 4));
        QVERIFY2(pickContextMenuItem(qsl("Add point")), "a right click on the selected point did not put up a menu with Add point on it");

        const QList<QPointF> expected{QPointF(1.0, 3.0), QPointF(1.0, 3.5), QPointF(1.0, 4.0)};
        QCOMPARE(linePoints(), expected);
        QCOMPARE(mp2dMap->mCustomLineSelectedPoint, 2);
    }

    // The line starts from the edge of the room on the side its exit leaves
    // by, so a point added before the first one goes halfway back to there.
    void test_addingAPointBeforeTheFirstOneGoesHalfwayBackToTheRoomsEdge()
    {
        buildMap();
        QVERIFY(addLineToTheEastRoom());
        showMapper(false);
        clickAt(pointUnitsFromCentre(1, 2));
        clickAt(pointUnitsFromCentre(1, 3));
        QCOMPARE(mp2dMap->mCustomLineSelectedPoint, 0);

        rightClickAt(pointUnitsFromCentre(1, 3));
        QVERIFY(pickContextMenuItem(qsl("Add point")));

        const QList<QPointF> expected{QPointF(1.0, 1.75), QPointF(1.0, 3.0), QPointF(1.0, 4.0)};
        QCOMPARE(linePoints(), expected);
        QCOMPARE(mp2dMap->mCustomLineSelectedPoint, 1);
    }

    // A line's last point is meant to end on the room its exit leads to, and
    // the menu can put it there without the user having to aim.
    void test_theMenuCanMoveTheLastPointOntoTheRoomTheExitLeadsTo()
    {
        buildMap();
        TRoom* pRoom = addLineToTheEastRoom();
        QVERIFY(pRoom);
        QVERIFY(pRoom->setExit(kNorthEastRoomId, DIR_NORTH));
        showMapper(false);
        clickAt(pointUnitsFromCentre(1, 2));

        rightClickAt(pointUnitsFromCentre(1, 2));
        QAction* pMove = contextMenuItem(qsl("Move last point to target room"));
        QVERIFY2(pMove, "a right click on the selected line did not put up a menu with the move on it");
        QVERIFY2(pMove->isEnabled(), "the move is greyed out for a line whose exit leads somewhere");
        QVERIFY(pickContextMenuItem(qsl("Move last point to target room")));

        const QList<QPointF> expected{QPointF(1.0, 3.0), QPointF(1.0, 1.0)};
        QCOMPARE(linePoints(), expected);
    }

    // The same item is on the menu while a line is still being drawn.
    void test_theMenuWhileDrawingCanMoveTheLastPointOntoTheRoomTheExitLeadsTo()
    {
        buildMap();
        showMapper(false);
        TRoom* pRoom = startDrawingALine(kPlayerRoomId, qsl("e"));
        QVERIFY(pRoom);
        QVERIFY(pRoom->setExit(kEastRoomId, DIR_EAST));
        clickAt(pointUnitsFromCentre(0.5, 0.5));

        rightClickAt(pointUnitsFromCentre(2, 0.5));
        QVERIFY2(pickContextMenuItem(qsl("Move last point to target room")), "the move is missing or greyed out while drawing a line whose exit leads somewhere");

        QCOMPARE(pRoom->customLines.value(qsl("e")), QList<QPointF>{QPointF(1.0, 0.0)});
        QCOMPARE(mp2dMap->mCustomLinesRoomFrom, kPlayerRoomId);
    }

    void test_theLastPointCannotBeMovedOntoARoomTheExitDoesNotLeadTo()
    {
        buildMap();
        QVERIFY(addLineToTheEastRoom());
        showMapper(false);
        clickAt(pointUnitsFromCentre(1, 2));

        rightClickAt(pointUnitsFromCentre(1, 2));
        QAction* pMove = contextMenuItem(qsl("Move last point to target room"));
        QVERIFY(pMove);
        QVERIFY2(!pMove->isEnabled(), "the move is offered for a line whose exit leads nowhere");
    }

    void test_rightClickingARoomWhileEditingSelectsItAndOffersTheRoomItems()
    {
        buildMap();
        showMapper(false);
        rightClickAt(pointUnitsFromCentre(1, 0));

        QCOMPARE(mp2dMap->mMultiSelectionSet, QSet<int>{kEastRoomId});
        QCOMPARE(mp2dMap->mMultiSelectionHighlightRoomId, kEastRoomId);
        QVERIFY(contextMenuItem(qsl("Set exits...")));
        QAction* pExitLine = contextMenuItem(qsl("Create exit line..."));
        QVERIFY(pExitLine);
        QVERIFY(pExitLine->isEnabled());
        QVERIFY(contextMenuItem(qsl("Delete")));
        QVERIFY(contextMenuItem(qsl("Set player location")));
        QVERIFY(contextMenuItem(qsl("Switch to viewing mode")));
        QVERIFY(!contextMenuItem(qsl("Create new room here")));
        QVERIFY(!contextMenuItem(qsl("Spread...")));
    }

    // Mappers select a room and then right click on empty space to work on
    // it, since hitting the room itself is hard when zoomed out (#9915).
    void test_rightClickingEmptySpaceKeepsTheSelectedRoomAndItsItems()
    {
        buildMap();
        showMapper(false);
        clickAt(pointUnitsFromCentre(1, 0));
        QCOMPARE(mp2dMap->mMultiSelectionSet, QSet<int>{kEastRoomId});

        rightClickAt(pointUnitsFromCentre(2, 0.5));
        QCOMPARE(mp2dMap->mMultiSelectionSet, QSet<int>{kEastRoomId});
        QVERIFY(contextMenuItem(qsl("Set exits...")));
        QVERIFY(!contextMenuItem(qsl("Create new room here")));
    }

    void test_rightClickingEmptySpaceWithNothingSelectedOffersToCreateARoomThere()
    {
        buildMap();
        showMapper(false);
        const QPoint here = pointUnitsFromCentre(3, 2);
        // The new room goes where the pointer is rather than where the click
        // was, and the two are only the same when the pointer can be parked.
        QCursor::setPos(mp2dMap->mapToGlobal(here));
        if (QCursor::pos() != mp2dMap->mapToGlobal(here)) {
            QSKIP("this platform does not let a test park the pointer");
        }
        rightClickAt(here);
        QVERIFY(mp2dMap->mMultiSelectionSet.isEmpty());
        QVERIFY(!contextMenuItem(qsl("Delete")));
        QVERIFY(pickContextMenuItem(qsl("Create new room here")));

        QCOMPARE(map()->mpRoomDB->size(), 10);
        TRoom* pRoom = map()->mpRoomDB->getRoom(10);
        QVERIFY(pRoom);
        QCOMPARE(pRoom->x(), 3);
        QCOMPARE(pRoom->y(), 2);
        QCOMPARE(pRoom->getArea(), mAreaId);
    }

    void test_rightClickingARoomWhileViewingOffersOnlyTheViewingItems()
    {
        buildMap();
        showMapper(true);
        rightClickAt(pointUnitsFromCentre(1, 0));

        QCOMPARE(mp2dMap->mMultiSelectionSet, QSet<int>{kEastRoomId});
        QVERIFY(contextMenuItem(qsl("Set player location")));
        QVERIFY(contextMenuItem(qsl("Switch to editing mode")));
        QVERIFY(!contextMenuItem(qsl("Delete")));
        QVERIFY(!contextMenuItem(qsl("Set exits...")));
        QVERIFY(!contextMenuItem(qsl("Create label...")));
    }

    void test_settingThePlayerLocationFromTheMenuMovesThePlayerThere()
    {
        buildMap();
        showMapper(true);
        QVERIFY(runLua(qsl("locationEvents = {}\n"
                           "for _, name in ipairs({'sysManualLocationSetEvent', 'sysMapLocationSet'}) do\n"
                           "  registerAnonymousEventHandler(name, function(event, roomId) locationEvents[#locationEvents + 1] = event .. ':' .. roomId end)\n"
                           "end")));
        rightClickAt(pointUnitsFromCentre(1, 0));
        QVERIFY(pickContextMenuItem(qsl("Set player location")));

        QCOMPARE(map()->mRoomIdHash.value(map()->mProfileName), kEastRoomId);
        QVERIFY2(runLua(qsl("assert(table.concat(locationEvents, ',') == 'sysManualLocationSetEvent:%1,sysMapLocationSet:%1')").arg(kEastRoomId)),
                 "Set player location did not raise the old and then the new name once each, with the room");
    }

    void test_aPressOnTheMapRaisesBothNamesOfTheMousePressEvent()
    {
        buildMap();
        showMapper(false);
        QVERIFY(runLua(qsl("pressEvents = {}\n"
                           "for _, name in ipairs({'sysMapWindowMousePressEvent', 'sysMapWindowMousePressed'}) do\n"
                           "  registerAnonymousEventHandler(name, function(event) pressEvents[#pressEvents + 1] = event end)\n"
                           "end")));

        clickAt(pointUnitsFromCentre(1, 0));

        QVERIFY2(runLua(qsl("assert(table.concat(pressEvents, ',') == 'sysMapWindowMousePressEvent,sysMapWindowMousePressed')")),
                 "a click on the map did not raise the old and then the new name of the press once each");
    }

    void test_theMenuSwitchesBetweenViewingAndEditing()
    {
        buildMap();
        showMapper(true);
        QVERIFY(runLua(qsl("modeEvents = {}\n"
                           "for _, name in ipairs({'mapModeChangeEvent', 'sysMapModeChanged'}) do\n"
                           "  registerAnonymousEventHandler(name, function(event, mode) modeEvents[#modeEvents + 1] = event .. ':' .. mode end)\n"
                           "end")));
        rightClickAt(pointUnitsFromCentre(1, 0));
        QVERIFY(pickContextMenuItem(qsl("Switch to editing mode")));
        QVERIFY(!mp2dMap->mMapViewOnly);
        QVERIFY(!mpHost->mMapViewOnly);
        QVERIFY2(runLua(qsl("assert(table.concat(modeEvents, ',') == 'mapModeChangeEvent:editing,sysMapModeChanged:editing')")),
                 "switching to editing did not raise the old and then the new name once each, with the mode");

        rightClickAt(pointUnitsFromCentre(1, 0));
        QVERIFY(pickContextMenuItem(qsl("Switch to viewing mode")));
        QVERIFY(mp2dMap->mMapViewOnly);
        QVERIFY(mpHost->mMapViewOnly);
        QVERIFY2(runLua(qsl("assert(table.concat(modeEvents, ',') == "
                            "'mapModeChangeEvent:editing,sysMapModeChanged:editing,mapModeChangeEvent:viewing,sysMapModeChanged:viewing')")),
                 "switching to viewing did not raise the old and then the new name once each, with the mode");
    }

    void test_rightClickingOneOfSeveralSelectedRoomsOffersTheGroupItems()
    {
        buildMap();
        showMapper(false);
        clickAt(pointUnitsFromCentre(1, 0));
        clickAt(pointUnitsFromCentre(-1, 0), Qt::ShiftModifier);
        const QSet<int> both{kWestRoomId, kEastRoomId};
        QCOMPARE(mp2dMap->mMultiSelectionSet, both);

        rightClickAt(pointUnitsFromCentre(1, 0));
        QCOMPARE(mp2dMap->mMultiSelectionSet, both);
        QVERIFY(contextMenuItem(qsl("Spread...")));
        QVERIFY(contextMenuItem(qsl("Shrink...")));
        QVERIFY(contextMenuItem(qsl("Delete")));
        QVERIFY(!contextMenuItem(qsl("Set exits...")));
        QVERIFY(!contextMenuItem(qsl("Set player location")));
    }

    void test_rightClickingARoomOutsideTheSelectionSelectsThatRoomInstead()
    {
        buildMap();
        showMapper(false);
        clickAt(pointUnitsFromCentre(1, 0));
        clickAt(pointUnitsFromCentre(-1, 0), Qt::ShiftModifier);

        rightClickAt(pointUnitsFromCentre(0, 1));
        QCOMPARE(mp2dMap->mMultiSelectionSet, QSet<int>{kNorthRoomId});
        QCOMPARE(mp2dMap->mMultiSelectionHighlightRoomId, kNorthRoomId);
        QVERIFY(contextMenuItem(qsl("Set exits...")));
    }

    void test_theExitLineItemIsGreyedOutInGridMode()
    {
        buildMap(true);
        showMapper(false);
        rightClickAt(pointUnitsFromCentre(1, 0));

        QAction* pItem = contextMenuItem(qsl("Create exit line..."));
        QVERIFY(pItem);
        QVERIFY(!pItem->isEnabled());
    }

    void test_deletingFromTheMenuRemovesEverySelectedRoom()
    {
        buildMap();
        showMapper(false);
        clickAt(pointUnitsFromCentre(1, 0));
        clickAt(pointUnitsFromCentre(-1, 0), Qt::ShiftModifier);
        map()->resetUnsaved();
        rightClickAt(pointUnitsFromCentre(1, 0));
        QVERIFY(pickContextMenuItem(qsl("Delete")));

        QVERIFY(!map()->mpRoomDB->getRoom(kEastRoomId));
        QVERIFY(!map()->mpRoomDB->getRoom(kWestRoomId));
        QCOMPARE(map()->mpRoomDB->size(), 7);
        QVERIFY(mp2dMap->mMultiSelectionSet.isEmpty());
        QVERIFY(map()->isUnsaved());
    }

    void test_aMenuAndEventAddedFromLuaFireWithTheSelectedRooms()
    {
        buildMap();
        showMapper(false);
        QVERIFY(runLua(qsl("addMapMenu('mouseTestMenu', '', 'Mouse tests')\n"
                           "addMapEvent('mouseTestAction', 'mouseTestEvent', 'mouseTestMenu', 'Do the thing')\n"
                           "mouseTestRooms = nil\n"
                           "registerAnonymousEventHandler('mouseTestEvent', function(_, uniqueName, ...) mouseTestName = uniqueName mouseTestRooms = {...} end)")));
        clickAt(pointUnitsFromCentre(1, 0));
        clickAt(pointUnitsFromCentre(-1, 0), Qt::ShiftModifier);
        rightClickAt(pointUnitsFromCentre(1, 0));

        QAction* pAction = userMenuItem(qsl("Mouse tests"), qsl("Do the thing"));
        QVERIFY2(pAction, "the script's menu and item are not on the context menu");
        pAction->trigger();
        closeContextMenu();
        QVERIFY(runLua(qsl("assert(mouseTestRooms, 'the event never fired')\n"
                           "assert(mouseTestName == 'mouseTestAction', mouseTestName)\n"
                           "table.sort(mouseTestRooms)\n"
                           "assert(#mouseTestRooms == 2 and mouseTestRooms[1] == %1 and mouseTestRooms[2] == %2, table.concat(mouseTestRooms, ','))")
                               .arg(kWestRoomId)
                               .arg(kEastRoomId)));
    }

    void test_scriptEntriesListMenusThenEventsEachByUniqueName()
    {
        buildMap();
        showMapper(false);
        QVERIFY(runLua(qsl("addMapEvent('orderTopWhiskey', 'orderEvent', '', 'Order Whiskey')\n"
                           "addMapMenu('orderZulu', '', 'Order Zulu')\n"
                           "addMapEvent('orderTopDelta', 'orderEvent', '', 'Order Delta')\n"
                           "addMapMenu('orderAlpha', '', 'Order Alpha')\n"
                           "addMapEvent('orderZuluEventX', 'orderEvent', 'orderZulu', 'Order X-ray')\n"
                           "addMapMenu('orderZuluSubYankee', 'orderZulu', 'Order Yankee')\n"
                           "addMapEvent('orderZuluEventC', 'orderEvent', 'orderZulu', 'Order Charlie')\n"
                           "addMapMenu('orderZuluSubBravo', 'orderZulu', 'Order Bravo')")));
        rightClickAt(pointUnitsFromCentre(1, 0));

        QCOMPARE(itemTextsStartingWith(mp2dMap->mActiveContextMenu, qsl("Order ")), QStringList({qsl("Order Alpha"), qsl("Order Zulu"), qsl("Order Delta"), qsl("Order Whiskey")}));
        QCOMPARE(userSubmenuTexts(qsl("Order Zulu")), QStringList({qsl("Order Bravo"), qsl("Order Yankee"), qsl("Order Charlie"), qsl("Order X-ray")}));
    }

    void test_negativeAndPositivePrioritiesMoveScriptEntries()
    {
        buildMap();
        showMapper(false);
        QVERIFY(runLua(qsl("addMapEvent('orderTopWhiskey', 'orderEvent', '', 'Order Whiskey')\n"
                           "addMapMenu('orderZulu', '', 'Order Zulu')\n"
                           "addMapEvent('orderTopDelta', 'orderEvent', '', 'Order Delta')\n"
                           "addMapMenu('orderAlpha', '', 'Order Alpha')\n"
                           "addMapEvent('orderZuluEventX', 'orderEvent', 'orderZulu', 'Order X-ray')\n"
                           "addMapMenu('orderZuluSubYankee', 'orderZulu', 'Order Yankee')\n"
                           "addMapEvent('orderZuluEventC', 'orderEvent', 'orderZulu', 'Order Charlie')\n"
                           "addMapMenu('orderZuluSubBravo', 'orderZulu', 'Order Bravo')\n"
                           "assert(setMapMenuPriority('orderTopWhiskey', -1))\n"
                           "assert(setMapMenuPriority('orderAlpha', 1))\n"
                           "assert(setMapMenuPriority('orderZuluEventX', -10))\n"
                           "assert(setMapMenuPriority('orderZuluSubBravo', 5))")));
        rightClickAt(pointUnitsFromCentre(1, 0));

        QCOMPARE(itemTextsStartingWith(mp2dMap->mActiveContextMenu, qsl("Order ")), QStringList({qsl("Order Whiskey"), qsl("Order Zulu"), qsl("Order Delta"), qsl("Order Alpha")}));
        QCOMPARE(userSubmenuTexts(qsl("Order Zulu")), QStringList({qsl("Order X-ray"), qsl("Order Yankee"), qsl("Order Charlie"), qsl("Order Bravo")}));
    }

    void test_menusAndEventsInterleaveByPriority()
    {
        buildMap();
        showMapper(false);
        QVERIFY(runLua(qsl("addMapMenu('orderMenuA', '', 'Order menu A')\n"
                           "addMapMenu('orderMenuB', '', 'Order menu B')\n"
                           "addMapEvent('orderEventC', 'orderEvent', '', 'Order event C')\n"
                           "addMapEvent('orderEventD', 'orderEvent', '', 'Order event D')\n"
                           "addMapEvent('orderEventE', 'orderEvent', '', 'Order event E')\n"
                           "setMapMenuPriority('orderEventC', 1)\n"
                           "setMapMenuPriority('orderMenuA', 2)\n"
                           "setMapMenuPriority('orderEventD', 3)\n"
                           "setMapMenuPriority('orderMenuB', 4)\n"
                           "setMapMenuPriority('orderEventE', 5)")));
        rightClickAt(pointUnitsFromCentre(1, 0));

        QCOMPARE(itemTextsStartingWith(mp2dMap->mActiveContextMenu, qsl("Order ")),
                 QStringList({qsl("Order event C"), qsl("Order menu A"), qsl("Order event D"), qsl("Order menu B"), qsl("Order event E")}));
    }

    void test_aMenuAndAnEventSharingAUniqueNameShareOnePriority()
    {
        buildMap();
        showMapper(false);
        QVERIFY(runLua(qsl("addMapMenu('orderSame', '', 'Order same menu')\n"
                           "addMapEvent('orderSame', 'orderEvent', '', 'Order same event')\n"
                           "addMapEvent('orderA', 'orderEvent', '', 'Order A')\n"
                           "assert(setMapMenuPriority('orderSame', 1))")));
        rightClickAt(pointUnitsFromCentre(1, 0));

        QCOMPARE(itemTextsStartingWith(mp2dMap->mActiveContextMenu, qsl("Order ")), QStringList({qsl("Order A"), qsl("Order same menu"), qsl("Order same event")}));
    }

    void test_tiedPrioritiesKeepTheDefaultOrder()
    {
        buildMap();
        showMapper(false);
        QVERIFY(runLua(qsl("addMapEvent('orderTopWhiskey', 'orderEvent', '', 'Order Whiskey')\n"
                           "addMapMenu('orderZulu', '', 'Order Zulu')\n"
                           "addMapEvent('orderTopDelta', 'orderEvent', '', 'Order Delta')\n"
                           "addMapMenu('orderAlpha', '', 'Order Alpha')\n"
                           "addMapEvent('orderTopEcho', 'orderEvent', '', 'Order Echo')\n"
                           "for _, name in ipairs({'orderTopWhiskey', 'orderZulu', 'orderTopDelta', 'orderAlpha'}) do assert(setMapMenuPriority(name, 7)) end")));
        rightClickAt(pointUnitsFromCentre(1, 0));

        QCOMPARE(itemTextsStartingWith(mp2dMap->mActiveContextMenu, qsl("Order ")), QStringList({qsl("Order Echo"), qsl("Order Alpha"), qsl("Order Zulu"), qsl("Order Delta"), qsl("Order Whiskey")}));
    }

    void test_settingAPriorityBackToZeroPutsTheDefaultBack()
    {
        buildMap();
        showMapper(false);
        QVERIFY(runLua(qsl("addMapEvent('orderTopB', 'orderEvent', '', 'Order B')\n"
                           "addMapEvent('orderTopA', 'orderEvent', '', 'Order A')\n"
                           "assert(setMapMenuPriority('orderTopB', -1))")));
        rightClickAt(pointUnitsFromCentre(1, 0));
        QCOMPARE(itemTextsStartingWith(mp2dMap->mActiveContextMenu, qsl("Order ")), QStringList({qsl("Order B"), qsl("Order A")}));
        closeContextMenu();

        QVERIFY(runLua(qsl("assert(setMapMenuPriority('orderTopB', 0))")));
        rightClickAt(pointUnitsFromCentre(1, 0));
        QCOMPARE(itemTextsStartingWith(mp2dMap->mActiveContextMenu, qsl("Order ")), QStringList({qsl("Order A"), qsl("Order B")}));
    }

    void test_aPriorityOutlivesRemovingAndReAddingItsEntry()
    {
        buildMap();
        showMapper(false);
        QVERIFY(runLua(qsl("addMapEvent('orderAaa', 'orderEvent', '', 'Order Aaa')\n"
                           "addMapEvent('orderWalkPause', 'orderEvent', '', 'Order Pause walking')\n"
                           "addMapMenu('orderP', '', 'Order P')\n"
                           "addMapMenu('orderC', 'orderP', 'Order C')\n"
                           "addMapEvent('orderPa', 'orderEvent', 'orderP', 'Order Pa')\n"
                           "assert(setMapMenuPriority('orderWalkPause', -1))\n"
                           "assert(setMapMenuPriority('orderP', 2))\n"
                           "assert(setMapMenuPriority('orderC', 1))\n"
                           "removeMapEvent('orderWalkPause')\n"
                           "removeMapMenu('orderP')\n"
                           "addMapEvent('orderWalkPause', 'orderEvent', '', 'Order Resume walking')\n"
                           "addMapMenu('orderP', '', 'Order P')\n"
                           "addMapMenu('orderC', 'orderP', 'Order C')\n"
                           "addMapEvent('orderPa', 'orderEvent', 'orderP', 'Order Pa')")));
        rightClickAt(pointUnitsFromCentre(1, 0));

        QCOMPARE(itemTextsStartingWith(mp2dMap->mActiveContextMenu, qsl("Order ")), QStringList({qsl("Order Resume walking"), qsl("Order Aaa"), qsl("Order P")}));
        QCOMPARE(userSubmenuTexts(qsl("Order P")), QStringList({qsl("Order Pa"), qsl("Order C")}));
    }

    void test_aPrioritisedMenuToggledBetweenRightClicksKeepsItsPlace()
    {
        buildMap();
        showMapper(false);
        const QString addWalking = qsl("addMapMenu('orderM', '', 'Order M')\n"
                                       "addMapEvent('orderMa', 'orderEvent', 'orderM', 'Order Ma')\n"
                                       "addMapEvent('orderMz', 'orderEvent', 'orderM', 'Order Mz')\n"
                                       "addMapEvent('orderE', 'orderEvent', '', 'Order E')\n");
        QVERIFY(runLua(qsl("addMapEvent('orderA', 'orderEvent', '', 'Order A')\n") + addWalking
                       + qsl("assert(setMapMenuPriority('orderE', -2))\n"
                             "assert(setMapMenuPriority('orderM', -1))\n"
                             "assert(setMapMenuPriority('orderMz', -1))\n")));
        const QStringList expectedTop{qsl("Order E"), qsl("Order M"), qsl("Order A")};
        const QStringList expectedM{qsl("Order Mz"), qsl("Order Ma")};
        rightClickAt(pointUnitsFromCentre(1, 0));
        QCOMPARE(itemTextsStartingWith(mp2dMap->mActiveContextMenu, qsl("Order ")), expectedTop);
        QCOMPARE(userSubmenuTexts(qsl("Order M")), expectedM);
        closeContextMenu();

        QVERIFY(runLua(qsl("removeMapMenu('orderM')\nremoveMapEvent('orderE')")));
        rightClickAt(pointUnitsFromCentre(1, 0));
        QCOMPARE(itemTextsStartingWith(mp2dMap->mActiveContextMenu, qsl("Order ")), QStringList({qsl("Order A")}));
        closeContextMenu();

        QVERIFY(runLua(addWalking));
        rightClickAt(pointUnitsFromCentre(1, 0));
        QCOMPARE(itemTextsStartingWith(mp2dMap->mActiveContextMenu, qsl("Order ")), expectedTop);
        QCOMPARE(userSubmenuTexts(qsl("Order M")), expectedM);
    }

    void test_manyScriptEntriesKeepTheDefaultOrder()
    {
        buildMap();
        showMapper(false);
        QVERIFY(runLua(qsl("for i = 29, 0, -1 do addMapEvent(string.format('orderBig%02d', i), 'orderEvent', '', string.format('Order big %02d', i)) end\n"
                           "for i = 5, 1, -1 do addMapMenu('orderBigMenu' .. i, '', 'Order big menu ' .. i) end")));
        rightClickAt(pointUnitsFromCentre(1, 0));

        QCOMPARE(itemTextsStartingWith(mp2dMap->mActiveContextMenu, qsl("Order ")), bigMenuTexts({}));
    }

    void test_manyScriptEntriesKeepTheDefaultOrderAroundPrioritisedOnes()
    {
        buildMap();
        showMapper(false);
        QVERIFY(runLua(qsl("for i = 29, 0, -1 do addMapEvent(string.format('orderBig%02d', i), 'orderEvent', '', string.format('Order big %02d', i)) end\n"
                           "for i = 5, 1, -1 do addMapMenu('orderBigMenu' .. i, '', 'Order big menu ' .. i) end\n"
                           "assert(setMapMenuPriority('orderBig17', -1))\n"
                           "assert(setMapMenuPriority('orderBig05', 1))\n"
                           "assert(setMapMenuPriority('orderBigMenu3', 1))")));
        rightClickAt(pointUnitsFromCentre(1, 0));

        QCOMPARE(itemTextsStartingWith(mp2dMap->mActiveContextMenu, qsl("Order ")), bigMenuTexts({qsl("Order big 17")}, {qsl("Order big menu 3"), qsl("Order big 05")}));
    }

    void test_scriptEntriesFollowTheBuiltInItems()
    {
        buildMap();
        showMapper(false);
        QVERIFY(runLua(qsl("addMapEvent('orderB', 'orderEvent', '', 'Order B')\n"
                           "addMapMenu('orderA', '', 'Order A')")));
        rightClickAt(pointUnitsFromCentre(1, 0));

        QCOMPARE(itemTextsStartingWith(mp2dMap->mActiveContextMenu, qsl("Order ")), QStringList({qsl("Order A"), qsl("Order B")}));
        QVERIFY(scriptEntriesFollowTheModeSwitch());
    }

    void test_prioritisedScriptEntriesStillFollowTheBuiltInItems()
    {
        buildMap();
        showMapper(false);
        QVERIFY(runLua(qsl("addMapEvent('orderB', 'orderEvent', '', 'Order B')\n"
                           "addMapMenu('orderA', '', 'Order A')\n"
                           "assert(setMapMenuPriority('orderB', -100))")));
        rightClickAt(pointUnitsFromCentre(1, 0));
        QCOMPARE(itemTextsStartingWith(mp2dMap->mActiveContextMenu, qsl("Order ")), QStringList({qsl("Order B"), qsl("Order A")}));
        QVERIFY(scriptEntriesFollowTheModeSwitch());
    }

    void test_tiesFollowUniqueNamesNotDisplayTexts()
    {
        buildMap();
        showMapper(false);
        QVERIFY(runLua(qsl("addMapEvent('order1', 'orderEvent', '', 'Order Zebra')\n"
                           "addMapEvent('order2', 'orderEvent', '', 'Order Apple')\n"
                           "addMapMenu('order3', '', 'Order Yak')\n"
                           "addMapMenu('order4', '', 'Order Bee')")));
        const QStringList expected{qsl("Order Yak"), qsl("Order Bee"), qsl("Order Zebra"), qsl("Order Apple")};
        rightClickAt(pointUnitsFromCentre(1, 0));
        QCOMPARE(itemTextsStartingWith(mp2dMap->mActiveContextMenu, qsl("Order ")), expected);
        closeContextMenu();

        QVERIFY(runLua(qsl("for i = 1, 4 do assert(setMapMenuPriority('order' .. i, 3)) end")));
        rightClickAt(pointUnitsFromCentre(1, 0));
        QCOMPARE(itemTextsStartingWith(mp2dMap->mActiveContextMenu, qsl("Order ")), expected);
    }

    void test_eachMovedScriptEntryFiresItsOwnEvent()
    {
        buildMap();
        showMapper(false);
        QVERIFY(runLua(qsl("addMapEvent('orderA', 'orderEvent', '', 'Order A')\n"
                           "addMapEvent('orderB', 'orderEvent', '', 'Order B')\n"
                           "addMapMenu('orderSub', '', 'Order Sub')\n"
                           "addMapMenu('orderSubMenu', 'orderSub', 'Order Sub menu')\n"
                           "addMapEvent('orderSubX', 'orderEvent', 'orderSub', 'Order Sub X')\n"
                           "addMapEvent('orderSubY', 'orderEvent', 'orderSub', 'Order Sub Y')\n"
                           "assert(setMapMenuPriority('orderB', -1))\n"
                           "assert(setMapMenuPriority('orderSubY', -1))\n"
                           "registerAnonymousEventHandler('orderEvent', function(_, uniqueName) orderFired = uniqueName end)")));
        rightClickAt(pointUnitsFromCentre(1, 0));
        QCOMPARE(itemTextsStartingWith(mp2dMap->mActiveContextMenu, qsl("Order ")), QStringList({qsl("Order B"), qsl("Order Sub"), qsl("Order A")}));
        QCOMPARE(userSubmenuTexts(qsl("Order Sub")), QStringList({qsl("Order Sub Y"), qsl("Order Sub menu"), qsl("Order Sub X")}));

        const QList<std::pair<QAction*, QString>> picks{{contextMenuItem(qsl("Order B")), qsl("orderB")},
                                                        {contextMenuItem(qsl("Order A")), qsl("orderA")},
                                                        {userMenuItem(qsl("Order Sub"), qsl("Order Sub Y")), qsl("orderSubY")},
                                                        {userMenuItem(qsl("Order Sub"), qsl("Order Sub X")), qsl("orderSubX")}};
        for (const auto& [pAction, uniqueName] : picks) {
            QVERIFY(pAction);
            QVERIFY(runLua(qsl("orderFired = nil")));
            pAction->trigger();
            QVERIFY2(runLua(qsl("assert(orderFired == '%1', tostring(orderFired))").arg(uniqueName)), qPrintable(uniqueName));
        }
    }

    void test_scriptEntriesWhoseParentMenuIsMissingStayHidden()
    {
        buildMap();
        showMapper(false);
        QVERIFY(runLua(qsl("addMapEvent('orderOrphanEvent', 'orderEvent', 'orderNeverAdded', 'Order orphan event')\n"
                           "addMapMenu('orderOrphanMenu', 'orderNeverAdded', 'Order orphan menu')\n"
                           "addMapEvent('orderKept', 'orderEvent', '', 'Order kept')")));
        rightClickAt(pointUnitsFromCentre(1, 0));
        QCOMPARE(itemTextsStartingWith(mp2dMap->mActiveContextMenu, qsl("Order ")), QStringList({qsl("Order kept")}));
        closeContextMenu();

        QVERIFY(runLua(qsl("assert(setMapMenuPriority('orderOrphanEvent', -5))\n"
                           "assert(setMapMenuPriority('orderOrphanMenu', -5))")));
        rightClickAt(pointUnitsFromCentre(1, 0));
        QCOMPARE(itemTextsStartingWith(mp2dMap->mActiveContextMenu, qsl("Order ")), QStringList({qsl("Order kept")}));
    }

    void test_aScriptCanHideTheViewingItemsAndKeepItsOwn()
    {
        buildMap();
        showMapper(true);
        QVERIFY(runLua(qsl("hideMapMenuItem('setPlayerLocation')\n"
                           "hideMapMenuItem('switchMapMode')\n"
                           "addMapEvent('mouseTestAction', 'mouseTestEvent', '', 'Do the thing')")));
        rightClickAt(pointUnitsFromCentre(1, 0));

        QVERIFY(!contextMenuItem(qsl("Set player location")));
        QVERIFY(!contextMenuItem(qsl("Switch to editing mode")));
        QVERIFY(contextMenuItem(qsl("Do the thing")));
    }

    void test_aMenuWithEveryItemHiddenDoesNotPopUp()
    {
        buildMap();
        showMapper(true);
        QVERIFY(runLua(qsl("hideMapMenuItem('setPlayerLocation')\n"
                           "hideMapMenuItem('switchMapMode')")));
        rightClickAt(pointUnitsFromCentre(1, 0));

        QVERIFY2(!mp2dMap->mActiveContextMenu, "an empty context menu was put up");
    }

    void test_hidingAnEditingItemLeavesTheOthersOnTheMenu()
    {
        buildMap();
        showMapper(false);
        QVERIFY(runLua(qsl("hideMapMenuItem('deleteRoom')")));
        rightClickAt(pointUnitsFromCentre(1, 0));

        QVERIFY(!contextMenuItem(qsl("Delete")));
        QVERIFY(contextMenuItem(qsl("Set exits...")));
        QVERIFY(contextMenuItem(qsl("Create label...")));
        QVERIFY(contextMenuItem(qsl("Switch to viewing mode")));
    }

    void test_showingAHiddenItemPutsItBackOnTheMenu()
    {
        buildMap();
        showMapper(true);
        QVERIFY(runLua(qsl("hideMapMenuItem('setPlayerLocation')\n"
                           "showMapMenuItem('setPlayerLocation')")));
        rightClickAt(pointUnitsFromCentre(1, 0));

        QVERIFY(contextMenuItem(qsl("Set player location")));
    }

    void test_theMenuOnAnEmptyMapLeavesOutHiddenItems()
    {
        buildMap();
        showMapper(true);
        map()->mapClear();
        QVERIFY(runLua(qsl("hideMapMenuItem('loadMap')")));
        rightClickAt(viewCentre());

        QVERIFY(!contextMenuItem(qsl("Load map...")));
        QVERIFY(contextMenuItem(qsl("Create new map")));
    }

    void test_theMenuOnAnEmptyMapOffersToLoadOrCreateOne()
    {
        buildMap();
        showMapper(true);
        map()->mapClear();
        rightClickAt(viewCentre());

        QVERIFY(contextMenuItem(qsl("Load map...")));
        QVERIFY(contextMenuItem(qsl("Create new map")));
        QVERIFY(!contextMenuItem(qsl("Download from game")));
        QVERIFY(!contextMenuItem(qsl("Set player location")));
    }

    void test_theMenuOnAnEmptyMapOffersTheGamesMapWhenItHasOne()
    {
        buildMap();
        showMapper(true);
        map()->mapClear();
        map()->setMmpMapLocation(qsl("https://example.com/map.xml"));
        rightClickAt(viewCentre());

        QVERIFY(contextMenuItem(qsl("Download from game")));
    }

    void test_creatingAMapFromTheMenuMakesARoomToStandInAndOpensItForEditing()
    {
        buildMap();
        showMapper(true);
        map()->mapClear();
        rightClickAt(viewCentre());
        QVERIFY(pickContextMenuItem(qsl("Create new map")));

        QCOMPARE(map()->mpRoomDB->size(), 1);
        const int roomId = map()->mRoomIdHash.value(map()->mProfileName);
        TRoom* pRoom = map()->mpRoomDB->getRoom(roomId);
        QVERIFY(pRoom);
        QCOMPARE(pRoom->x(), 0);
        QCOMPARE(pRoom->y(), 0);
        QVERIFY2(!mp2dMap->mMapViewOnly, "a brand new map should open ready to edit");
    }

    // Rolling the wheel forward zooms in, 7% a notch: fewer map units fit
    // across the view, so each room is drawn bigger.
    void test_rollingTheWheelForwardZoomsIn()
    {
        buildMap();
        showMapper(true);

        rollWheelAt(viewCentre(), 1);

        const double expectedZoom = kZoom / 1.07;
        QCOMPARE(zoom(), expectedZoom);
        renderFrame();
        QCOMPARE(mp2dMap->mRoomWidth, pixelsPerMapUnitAtZoom(expectedZoom));
        QCOMPARE(mp2dMap->mRoomHeight, pixelsPerMapUnitAtZoom(expectedZoom));
    }

    void test_rollingTheWheelBackZoomsOut()
    {
        buildMap();
        showMapper(true);

        rollWheelAt(viewCentre(), -1);

        const double expectedZoom = kZoom * 1.07;
        QCOMPARE(zoom(), expectedZoom);
        renderFrame();
        QCOMPARE(mp2dMap->mRoomWidth, pixelsPerMapUnitAtZoom(expectedZoom));
    }

    // A secondary view never centred on a room has no room id but must still zoom.
    void test_rollingTheWheelOverASecondaryViewZoomsIt()
    {
        buildMap();
        showMapper(true);
        const auto [viewId, error] = mpHost->createMapView(mAreaId);
        QVERIFY2(viewId > 0, qPrintable(error));
        TMapView* pView = map()->getViewManager()->getView(viewId);
        QVERIFY(pView);
        T2DMap* pViewMap = pView->get2DMap();
        const double before = zoom();

        const bool accepted = rollWheelAt(QPoint(pViewMap->width() / 2, pViewMap->height() / 2), 1, Qt::NoModifier, pViewMap);

        mpHost->closeMapView(viewId);
        QVERIFY(accepted);
        QCOMPARE(zoom(), before / 1.07);
    }

    void test_rollingTheWheelOverAnUnknownAreaIsIgnored()
    {
        buildMap();
        showMapper(true);
        const double before = zoom();
        mp2dMap->mAreaID = 12345;

        QVERIFY(!rollWheelAt(viewCentre(), 1));

        mp2dMap->mAreaID = mAreaId;
        QCOMPARE(zoom(), before);
    }

    // The preference for the older way round: forward zooms out.
    void test_invertedZoomRollsTheOtherWay()
    {
        buildMap();
        showMapper(true);
        mudlet::self()->setInvertMapZoom(true);

        rollWheelAt(viewCentre(), 1);

        QCOMPARE(zoom(), kZoom * 1.07);
    }

    // Holding Control makes each notch count for five, for getting across a
    // big area's worth of zoom without wearing the wheel out.
    void test_holdingControlZoomsFiveNotchesAtATime()
    {
        buildMap();
        showMapper(true);

        rollWheelAt(viewCentre(), 1, Qt::ControlModifier);

        QCOMPARE(zoom(), kZoom / std::pow(1.07, 5));
    }

    // Zooming with the pointer off-centre shifts the view so that whatever
    // was under the pointer stays under it, which is what lets a user zoom in
    // on a corner of an area without then having to pan back to it.
    void test_theRoomUnderThePointerStaysThereWhileZooming()
    {
        buildMap();
        showMapper(true);
        const QPoint northEast = pointUnitsFromCentre(1, 1);
        QCOMPARE(mp2dMap->roomIdAtWidgetPosition(northEast, area()), std::optional<int>(kNorthEastRoomId));

        // Far enough out that a room drawn from a view that had not shifted
        // would be well clear of where it was.
        rollWheelAt(northEast, -10);
        renderFrame();

        QCOMPARE(mp2dMap->roomIdAtWidgetPosition(northEast, area()), std::optional<int>(kNorthEastRoomId));
        QVERIFY2(mp2dMap->roomIdAtWidgetPosition(viewCentre(), area()) != std::optional<int>(kPlayerRoomId), "the view did not shift, so the room under the pointer only stayed put by luck");
    }

    // There is a limit to how far in the map goes, so a runaway wheel cannot
    // leave a single room filling the view many times over.
    void test_zoomingInStopsAtTheClosestTheMapGoes()
    {
        buildMap();
        showMapper(true);

        rollWheelAt(viewCentre(), 100);

        QCOMPARE(zoom(), TMap::scmMinXYZoom);
        rollWheelAt(viewCentre(), 1);
        QCOMPARE(zoom(), TMap::scmMinXYZoom);
    }

    // "Move" from the context menu picks the selected rooms up without a
    // button held: they follow how far the pointer moves from there, in whole
    // units, taking their custom lines along, until a click puts them down.
    void test_moveFromTheMenuCarriesTheRoomsWithThePointerUntilAClick()
    {
        buildMap();
        TRoom* pEastRoom = addLineToTheEastRoom();
        QVERIFY(pEastRoom);
        showMapper(false);
        // Just short of the middle, where the custom line's first segment would
        // take the click instead.
        rightClickAt(pointUnitsFromCentre(1, -0.2));
        QVERIFY(pickContextMenuItem(qsl("Move")));
        QVERIFY2(!mp2dMap->mHelpMsg.isEmpty(), "the map does not say how to finish the move");

        // The first hover only says where the pointer is starting from.
        hoverTo(pointUnitsFromCentre(3, -1));
        QCOMPARE(pEastRoom->x(), 1);
        QCOMPARE(pEastRoom->y(), 0);

        hoverTo(pointUnitsFromCentre(5, -2));
        QCOMPARE(pEastRoom->x(), 3);
        QCOMPARE(pEastRoom->y(), -1);
        QCOMPARE(linePoints(), (QList<QPointF>{QPointF(3.0, 2.0), QPointF(3.0, 3.0)}));

        QCoreApplication::sendPostedEvents(map(), QEvent::MetaCall);
        QSignalSpy announced(map(), &TMap::signal_areaChanged);
        clickAt(pointUnitsFromCentre(3, -1));
        QVERIFY2(!mp2dMap->mRoomBeingMoved, "a click did not put the rooms down");
        QCoreApplication::sendPostedEvents(map(), QEvent::MetaCall);
        QCOMPARE(announced.size(), 1);
        QCOMPARE(announced.constFirst().constFirst().toInt(), mAreaId);
        QVERIFY(mp2dMap->mHelpMsg.isEmpty());
        hoverTo(pointUnitsFromCentre(7, -2));
        QCOMPARE(pEastRoom->x(), 3);
        QCOMPARE(pEastRoom->y(), -1);
    }

    // The click that puts the rooms down selects whatever room it lands on
    void test_aMoveFromTheMenuIsAnnouncedForTheAreasOfTheRoomsItMoved()
    {
        buildMap();
        const int otherAreaId = map()->mpRoomDB->addArea(qsl("Next Door"));
        showMapper(false);
        dragFromTo(pointUnitsFromCentre(-1.5, 0.5), pointUnitsFromCentre(1.5, -0.5));
        QVERIFY(!mp2dMap->mMultiSelectionSet.contains(kNorthRoomId));
        QVERIFY(map()->setRoomArea(kWestRoomId, otherAreaId));
        QVERIFY(mp2dMap->mMultiSelectionSet.contains(kWestRoomId));
        rightClickAt(pointUnitsFromCentre(1, 0));
        QVERIFY(pickContextMenuItem(qsl("Move")));
        hoverTo(pointUnitsFromCentre(3, -1));
        hoverTo(pointUnitsFromCentre(3, -3));
        QCOMPARE(roomPosition(kWestRoomId), QVector3D(-1, -2, 0));
        QCoreApplication::sendPostedEvents(map(), QEvent::MetaCall);
        QSignalSpy announced(map(), &TMap::signal_areaChanged);

        clickAt(pointUnitsFromCentre(0, 1));

        QVERIFY2(!mp2dMap->mRoomBeingMoved, "a click did not put the rooms down");
        QCoreApplication::sendPostedEvents(map(), QEvent::MetaCall);
        QCOMPARE(announced.size(), 1);
        QVERIFY2(announced.constFirst().constFirst().toInt() == -1, "only the clicked room's area was announced, so a view of the other area goes on drawing its moved room where it was");
    }

    // Double-clicking a room walks the player to it along the exits the map
    // knows about, by handing the directions to the profile's doSpeedWalk.
    void test_doubleClickingARoomWalksThereAlongTheKnownExits()
    {
        buildMap();
        QVERIFY(map()->setExit(kPlayerRoomId, kEastRoomId, DIR_EAST));
        showMapper(true);
        QVERIFY(runLua(qsl("walkedDirs = nil\n"
                           "function doSpeedWalk() walkedDirs = table.concat(speedWalkDir, ',') walkedPath = table.concat(speedWalkPath, ',') end")));

        doubleClickAt(pointUnitsFromCentre(1, 0));
        // The room under a double-click is looked up as the next frame is drawn.
        renderFrame();

        QVERIFY(runLua(qsl("assert(walkedDirs, 'doSpeedWalk was never called')\n"
                           "assert(walkedDirs == 'e', walkedDirs)\n"
                           "assert(walkedPath == '%1', walkedPath)")
                               .arg(kEastRoomId)));
        QCOMPARE(mp2dMap->mTargetRoomId, kEastRoomId);
    }

    void test_doubleClickingARoomWithNoWayToItSaysSo()
    {
        buildMap();
        showMapper(true);
        QVERIFY(runLua(qsl("walked = false\nfunction doSpeedWalk() walked = true end")));

        doubleClickAt(pointUnitsFromCentre(1, 0));
        renderFrame();

        QVERIFY(consoleText().contains(qsl("Mapper: Cannot find a path from %1 to %2 using known exits.").arg(QString::number(kPlayerRoomId), QString::number(kEastRoomId))));
        QVERIFY(runLua(qsl("assert(not walked, 'doSpeedWalk was called with no path to walk')")));
    }

    // A profile that finds its own way, by setting mudlet.custom_speedwalk,
    // gets the two ends of the walk instead of a path the map worked out.
    void test_aProfileThatWalksItsOwnWayGetsTheEndsOfTheWalk()
    {
        buildMap();
        showMapper(true);
        QVERIFY(runLua(qsl("mudlet.custom_speedwalk = true\n"
                           "walkFrom, walkTo = nil, nil\n"
                           "function doSpeedWalk() walkFrom, walkTo = speedWalkFrom, speedWalkTo end")));

        doubleClickAt(pointUnitsFromCentre(1, 0));
        renderFrame();

        QVERIFY(runLua(qsl("assert(walkFrom == %1 and walkTo == %2, tostring(walkFrom) .. ' to ' .. tostring(walkTo))").arg(kPlayerRoomId).arg(kEastRoomId)));
        QVERIFY(!consoleText().contains(qsl("Cannot find a path")));
    }

    void test_doubleClickingEmptySpaceStartsNoWalk()
    {
        buildMap();
        QVERIFY(map()->setExit(kPlayerRoomId, kEastRoomId, DIR_EAST));
        showMapper(true);
        QVERIFY(runLua(qsl("walked = false\nfunction doSpeedWalk() walked = true end")));

        doubleClickAt(pointUnitsFromCentre(2, 0.5));
        renderFrame();

        QVERIFY(runLua(qsl("assert(not walked, 'doSpeedWalk was called for a double-click on nothing')")));
        QVERIFY(!consoleText().contains(qsl("Cannot find a path")));
    }

    // The double-click is spent with the frame that shows no rooms, or the first frame that has them would walk to
    // whichever is then under it
    void test_doubleClickingAMapWithNoRoomsStartsNoLaterWalk()
    {
        buildMap();
        showMapper(true);
        const QList<int> roomIds = map()->mpRoomDB->getRoomIDList();
        for (const int roomId : roomIds) {
            QVERIFY(map()->mpRoomDB->removeRoom(roomId));
        }
        QVERIFY(runLua(qsl("walked = false\nfunction doSpeedWalk() walked = true end")));

        doubleClickAt(pointUnitsFromCentre(1, 0));
        renderFrame();
        QVERIFY(!mp2dMap->mPick);
        QVERIFY(!mp2dMap->mStartSpeedWalk);

        QVERIFY(addRoomAt(kPlayerRoomId, 0, 0, 0));
        QVERIFY(addRoomAt(kEastRoomId, 1, 0, 0));
        QVERIFY(map()->setExit(kPlayerRoomId, kEastRoomId, DIR_EAST));
        renderFrame();
        QVERIFY(runLua(qsl("assert(not walked, 'doSpeedWalk was called for a double-click on a map with no rooms')")));
    }

    void test_creatingAMapFromTheMenuWhileAlreadyEditingStaysInEditing()
    {
        buildMap();
        showMapper(false);
        map()->mapClear();
        rightClickAt(viewCentre());
        QVERIFY(pickContextMenuItem(qsl("Create new map")));

        QCOMPARE(map()->mpRoomDB->size(), 1);
        QVERIFY2(!mp2dMap->mMapViewOnly, "creating a map flipped the mapper into viewing mode");
    }

    // A right click on a label is about the label, not the rooms: it drops
    // whatever rooms were selected and offers the label's own items.
    void test_rightClickingALabelDropsTheRoomSelectionAndOffersTheLabelItems()
    {
        buildMap();
        showMapper(false);
        const int labelId = addTestLabel();
        clickAt(pointUnitsFromCentre(-1, 0));
        QCOMPARE(mp2dMap->mMultiSelectionSet, QSet<int>{kWestRoomId});

        rightClickAt(pointOnTestLabel());

        QVERIFY(mp2dMap->mLabelHighlighted);
        QVERIFY(area()->mMapLabels.value(labelId).highlight);
        QVERIFY(mp2dMap->mMultiSelectionSet.isEmpty());
        QVERIFY(contextMenuItem(qsl("Move")));
        QVERIFY(contextMenuItem(qsl("Delete")));
        QVERIFY2(!contextMenuItem(qsl("Configure areas...")), "the room menu came up over the label");
    }

    void test_deleteFromTheLabelMenuRemovesIt()
    {
        buildMap();
        showMapper(false);
        const int labelId = addTestLabel();
        map()->resetUnsaved();
        rightClickAt(pointOnTestLabel());

        QVERIFY(pickContextMenuItem(qsl("Delete")));

        QVERIFY(!area()->mMapLabels.contains(labelId));
        QVERIFY(map()->isUnsaved());
    }

    // Move from the label's menu works like Move for rooms: the label follows
    // the pointer with no button held until a click puts it down, and since a
    // label is part of the map, moving one leaves the map needing a save.
    void test_moveFromTheLabelMenuCarriesItWithThePointerUntilAClick()
    {
        buildMap();
        showMapper(false);
        const int labelId = addTestLabel();
        rightClickAt(pointOnTestLabel());
        QVERIFY(pickContextMenuItem(qsl("Move")));
        QVERIFY(mp2dMap->mMoveLabel);
        QVERIFY2(!mp2dMap->mHelpMsg.isEmpty(), "the map does not say how to finish the move");
        map()->resetUnsaved();

        hoverTo(pointUnitsFromCentre(-2, 1));
        QCOMPARE(area()->mMapLabels.value(labelId).pos, QVector3D(-2, 1, 0));
        QVERIFY2(map()->isUnsaved(), "moving a label did not leave the map needing a save");

        clickAt(pointUnitsFromCentre(-2, 1));
        QVERIFY2(!mp2dMap->mMoveLabel, "a click did not put the label down");
        QVERIFY(!mp2dMap->mLabelHighlighted);
        QVERIFY(!area()->mMapLabels.value(labelId).highlight);
        QVERIFY(mp2dMap->mHelpMsg.isEmpty());
        hoverTo(pointUnitsFromCentre(3, 3));
        QCOMPARE(area()->mMapLabels.value(labelId).pos, QVector3D(-2, 1, 0));
    }

    // A temporary label, the kind a script puts up and never saves, moves the
    // same way but is not worth a save.
    void test_movingATemporaryLabelLeavesTheMapSaved()
    {
        buildMap();
        showMapper(false);
        const int labelId = addTestLabel();
        area()->mMapLabels[labelId].temporary = true;
        rightClickAt(pointOnTestLabel());
        QVERIFY(pickContextMenuItem(qsl("Move")));
        map()->resetUnsaved();

        hoverTo(pointUnitsFromCentre(-2, 1));

        QCOMPARE(area()->mMapLabels.value(labelId).pos, QVector3D(-2, 1, 0));
        QVERIFY(!map()->isUnsaved());
    }

    // A right click away from a picked-up label puts it down, and the click
    // then goes on to do what it does on empty space: put up the room menu.
    void test_rightClickingAwayFromALabelPutsItDownAndOffersTheRoomMenu()
    {
        buildMap();
        showMapper(false);
        const int labelId = addTestLabel();
        clickAt(pointOnTestLabel());
        QVERIFY(mp2dMap->mLabelHighlighted);

        rightClickAt(pointUnitsFromCentre(-2, -2));

        QVERIFY(!mp2dMap->mLabelHighlighted);
        QVERIFY(!area()->mMapLabels.value(labelId).highlight);
        QVERIFY(contextMenuItem(qsl("Create new room here")));
        QVERIFY2(!contextMenuItem(qsl("Delete")), "the label menu came up instead of the room menu");
    }

    // The box dragged out after picking Create label is where the label goes,
    // and the dialog that comes up for its text is showing a label in that
    // box before anything has been typed. Cancelling the dialog takes the
    // label away again.
    void test_createLabelFromTheMenuPutsTheLabelInTheBoxDraggedOut()
    {
        buildMap();
        showMapper(false);

        dragOutALabelBox();

        QVERIFY(!mp2dMap->mSizeLabel);
        QCOMPARE(area()->mMapLabels.size(), 1);
        QCOMPARE(area()->mMapLabels.first().pos, QVector3D(-5, 5, 0));
        QCOMPARE(area()->mMapLabels.first().size, QSizeF(3, 2));
        QVERIFY2(mp2dMap->mpDlgMapLabel, "no dialog came up to fill the label in");

        mp2dMap->mpDlgMapLabel->close();
        QVERIFY2(area()->mMapLabels.isEmpty(), "cancelling the dialog left the label on the map");
    }

    // Dragging the box out is what puts the label on the map and marks it
    // unsaved; saving the dialog just has to leave both as they are.
    void test_savingTheLabelDialogKeepsTheLabel()
    {
        buildMap();
        showMapper(false);
        map()->resetUnsaved();
        dragOutALabelBox();
        QVERIFY(mp2dMap->mpDlgMapLabel);

        mp2dMap->mpDlgMapLabel->accept();

        QCOMPARE(area()->mMapLabels.size(), 1);
        QVERIFY(map()->isUnsaved());
    }

    // The dialog opens ready to type the label's text; Enter in the text box
    // starts a new line, and Enter in the font field saves the label.
    void test_theLabelDialogTypesIntoTheTextAndEnterSaves()
    {
        buildMap();
        showMapper(false);
        dragOutALabelBox();
        QPointer<dlgMapLabel> dialog = mp2dMap->mpDlgMapLabel.data();
        QVERIFY(dialog);
        QVERIFY(QTest::qWaitForWindowActive(dialog));
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(dialog->plainTextEdit_labelText));

        QTest::keyClicks(dialog->plainTextEdit_labelText, qsl("Market"));
        QTest::keyClick(dialog->plainTextEdit_labelText, Qt::Key_Return);
        QTest::keyClicks(dialog->plainTextEdit_labelText, qsl("Square"));
        QVERIFY2(dialog && dialog->isVisible(), "Enter in the text box saved the label instead of starting a new line");
        dialog->lineEdit_font->setFocus();
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(dialog->lineEdit_font));
        QTest::keyClick(dialog->lineEdit_font, Qt::Key_Return);

        QTRY_VERIFY2(dialog.isNull() || dialog->isHidden(), "Enter did not save the label");
        QCOMPARE(area()->mMapLabels.size(), 1);
        QCOMPARE(area()->mMapLabels.first().text, qsl("Market\nSquare"));
    }

    void test_enterDoesNotSaveAnImageLabelWithNoImage()
    {
        buildMap();
        showMapper(false);
        dragOutALabelBox();
        QPointer<dlgMapLabel> dialog = mp2dMap->mpDlgMapLabel;
        QVERIFY(dialog);
        QVERIFY(QTest::qWaitForWindowActive(dialog));

        dialog->comboBox_type->setCurrentIndex(1);
        QVERIFY(!dialog->pushButton_save->isEnabled());
        dialog->comboBox_type->setFocus();
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(dialog->comboBox_type));
        QTest::keyClick(dialog->comboBox_type, Qt::Key_Return);
        QTest::qWait(100);
        QVERIFY2(dialog && dialog->isVisible(), "Enter saved an image label that has no image");
        dialog->comboBox_type->setCurrentIndex(0);
        QVERIFY2(dialog->pushButton_save->isEnabled(), "Save stayed disabled after switching back to a text label");
        dialog->comboBox_type->setCurrentIndex(1);

        const QString image = mConfigDir.filePath(qsl("label.png"));
        QPixmap pixmap(8, 8);
        pixmap.fill(Qt::red);
        QVERIFY(pixmap.save(image));
        auto answerFilePicker = [this](const QString& path) {
            answerNextModalDialog([path](QWidget* pDialog) {
                auto* picker = qobject_cast<QFileDialog*>(pDialog);
                if (!picker) {
                    return false;
                }
                if (!path.isEmpty()) {
                    // Left unanswered, so the fixture closes the picker and the case fails
                    auto* name = picker->findChild<QLineEdit*>(qsl("fileNameEdit"));
                    if (!name) {
                        return false;
                    }
                    picker->setDirectory(QFileInfo(path).absolutePath());
                    name->setText(QFileInfo(path).fileName());
                }
                QMetaObject::invokeMethod(static_cast<QDialog*>(picker), path.isEmpty() ? &QDialog::reject : &QDialog::accept, Qt::QueuedConnection);
                return true;
            });
        };
        // A native picker has no file name field to type into
        const bool priorNative = QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
        QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, true);
        const auto restoreNative = qScopeGuard([priorNative]() {
            QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, priorNative);
        });
        answerFilePicker(image);
        QTest::mouseClick(dialog->toolButton_imagePick, Qt::LeftButton);
        QTRY_COMPARE(dialog->getImagePath(), image);
        QVERIFY(dialog->pushButton_save->isEnabled());

        answerFilePicker(QString());
        QTest::mouseClick(dialog->toolButton_imagePick, Qt::LeftButton);
        QVERIFY2(mModalDialogAnswered, "The file picker did not open a second time");
        QVERIFY2(dialog->getImagePath() == image, "Cancelling the file picker dropped the chosen image");
        QVERIFY(dialog->pushButton_save->isEnabled());

        // The same key on the same box saves once there is an image, so the refusal above was Save's
        dialog->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(dialog));
        dialog->comboBox_type->setFocus();
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget*>(dialog->comboBox_type));
        QTest::keyClick(dialog->comboBox_type, Qt::Key_Return);
        QTRY_VERIFY2(dialog.isNull() || dialog->isHidden(), "Enter did not save the image label");
        QCOMPARE(area()->mMapLabels.size(), 1);
        QVERIFY(area()->mMapLabels.first().text.isEmpty());
        const QPixmap& pix = area()->mMapLabels.first().pix;
        QCOMPARE(pix.toImage().pixelColor(pix.rect().center()), QColor(Qt::red));
    }

    // A box is a box whichever corner it was dragged out from: the label goes
    // in it exactly, at the size it was drawn.
    void test_theLabelBoxLandsWhereItWasDrawnFromAnyCorner()
    {
        buildMap();
        showMapper(false);
        const QPoint topLeft = pointUnitsFromCentre(-5, 5);
        const QPoint bottomRight = pointUnitsFromCentre(-2, 3);
        const QPoint topRight(bottomRight.x(), topLeft.y());
        const QPoint bottomLeft(topLeft.x(), bottomRight.y());
        const struct
        {
            QString direction;
            QPoint from;
            QPoint to;
        } drags[] = {
                {qsl("down and right"), topLeft, bottomRight},
                {qsl("up and left"), bottomRight, topLeft},
                {qsl("down and left"), topRight, bottomLeft},
                {qsl("up and right"), bottomLeft, topRight},
        };

        for (const auto& drag : drags) {
            rightClickAt(pointUnitsFromCentre(-2, -2));
            QVERIFY(pickContextMenuItem(qsl("Create label...")));
            dragFromTo(drag.from, drag.to);

            QCOMPARE(area()->mMapLabels.size(), 1);
            const TMapLabel label = area()->mMapLabels.first();
            QVERIFY2(label.pos == QVector3D(-5, 5, 0), qPrintable(qsl("dragged out %1 the label landed at %2, %3").arg(drag.direction).arg(label.pos.x()).arg(label.pos.y())));
            QVERIFY2(label.size == QSizeF(3, 2), qPrintable(qsl("dragged out %1 the label came out %2 by %3").arg(drag.direction).arg(label.size.width()).arg(label.size.height())));

            QVERIFY(mp2dMap->mpDlgMapLabel);
            mp2dMap->mpDlgMapLabel->close();
            QVERIFY(area()->mMapLabels.isEmpty());
        }
    }

    // The dialog stays open while the map is zoomed, panned or moved to another
    // level, and every edit in it redraws the label: that must keep it where it was drawn.
    void test_editingANewLabelAfterPanningKeepsItWhereItWasDrawn()
    {
        buildMap();
        showMapper(false);
        dragOutALabelBox();
        QVERIFY(mp2dMap->mpDlgMapLabel);

        const float roomWidthBeforeZoom = mp2dMap->mRoomWidth;
        rollWheelAt(viewCentre(), 3);
        renderFrame();
        QVERIFY2(!qFuzzyCompare(mp2dMap->mRoomWidth, roomWidthBeforeZoom), "the wheel did not zoom the map");
        mp2dMap->mMapCenterX = 3;
        mp2dMap->mMapCenterY = -2;
        mp2dMap->mMapCenterZ = 1;
        emit mp2dMap->mpDlgMapLabel->updated();

        QCOMPARE(area()->mMapLabels.size(), 1);
        QCOMPARE(area()->mMapLabels.first().pos, QVector3D(-5, 5, 0));
        QCOMPARE(area()->mMapLabels.first().size, QSizeF(3, 2));
        mp2dMap->mpDlgMapLabel->close();
    }

    // A click with no drag has no box to put a label in, so nothing is made
    // and no dialog comes up.
    void test_clickingWithoutDraggingOutABoxMakesNoLabel()
    {
        buildMap();
        showMapper(false);
        rightClickAt(pointUnitsFromCentre(-2, -2));
        QVERIFY(pickContextMenuItem(qsl("Create label...")));

        clickAt(pointUnitsFromCentre(-5, 5));

        QVERIFY(!mp2dMap->mSizeLabel);
        QVERIFY2(area()->mMapLabels.isEmpty(), "a label with no box was made");
        QVERIFY2(!mp2dMap->mpDlgMapLabel, "a dialog came up for a label with no box");
    }

    // A script can clear the map, or load another one, while the dialog is
    // open. Cancelling it then has no area to take the label back out of and
    // must not reach for the one that was deleted, which only AddressSanitizer
    // can see: the assertion is just that the dialog still closes.
    void test_cancellingTheLabelDialogAfterTheMapWasClearedClosesIt()
    {
        buildMap();
        showMapper(false);
        dragOutALabelBox();
        QVERIFY(mp2dMap->mpDlgMapLabel);
        map()->mapClear();
        QVERIFY(!area());

        mp2dMap->mpDlgMapLabel->close();

        QTRY_VERIFY2(!mp2dMap->mpDlgMapLabel, "cancelling the dialog did not close it");
    }

    // Typing into the dialog redraws the label in its area, which is gone once
    // the map has been cleared, so nothing left on the cleared map may get the
    // label.
    void test_editingTheLabelDialogAfterTheMapWasClearedMakesNoLabel()
    {
        buildMap();
        showMapper(false);
        dragOutALabelBox();
        QVERIFY(mp2dMap->mpDlgMapLabel);
        map()->mapClear();
        QVERIFY(!area());
        map()->resetUnsaved();

        mp2dMap->mpDlgMapLabel->plainTextEdit_labelText->setPlainText(qsl("typed after the map went"));

        QVERIFY2(!map()->isUnsaved(), "the label was written back into the cleared map");
    }

    // The dialog is not modal, so the mapper can be switched to another area
    // while it is open. The label belongs to the area its box was dragged out
    // in: typing keeps it there and announces a change to that area, and cancelling
    // takes it back out of there.
    void test_theLabelDialogStaysWithTheAreaItsBoxWasDraggedOutIn()
    {
        buildMap();
        showMapper(false);
        dragOutALabelBox();
        QVERIFY(mp2dMap->mpDlgMapLabel);
        const int otherAreaId = map()->mpRoomDB->addArea(qsl("Next Door"));
        QVERIFY(otherAreaId > 0);
        const int nextDoorRoomId = 20;
        QVERIFY(map()->addRoom(nextDoorRoomId) && map()->setRoomArea(nextDoorRoomId, otherAreaId) && map()->setRoomCoordinates(nextDoorRoomId, 0, 0, 0));
        mp2dMap->switchArea(otherAreaId);
        QCOMPARE(mp2dMap->mAreaID, otherAreaId);
        // Announcements are merged until the next event loop pass, so let the one from the label's first draw go out
        QCoreApplication::processEvents();
        QSignalSpy areaChanged(map(), &TMap::signal_areaChanged);

        mp2dMap->mpDlgMapLabel->plainTextEdit_labelText->setPlainText(qsl("typed in another area"));

        QTRY_COMPARE(areaChanged.size(), 1);
        QCOMPARE(areaChanged.first().first().toInt(), mAreaId);
        QCOMPARE(area()->mMapLabels.size(), 1);
        QVERIFY2(map()->mpRoomDB->getArea(otherAreaId)->mMapLabels.isEmpty(), "the label landed in the area the mapper was switched to");

        mp2dMap->mpDlgMapLabel->close();

        QTRY_VERIFY(!mp2dMap->mpDlgMapLabel);
        QVERIFY2(area()->mMapLabels.isEmpty(), "cancelling the dialog left the label in the area it was made in");
    }

    // A map loaded in place of the cleared one hands the same ids straight back
    // out - areas from the lowest free one, labels from zero in each area - so
    // the pair the dialog is holding names a label of the new map that it has
    // nothing to do with. Cancelling it must leave that one where it is.
    void test_cancellingTheLabelDialogAfterTheMapWasReplacedLeavesTheNewLabelAlone()
    {
        buildMap();
        showMapper(false);
        dragOutALabelBox();
        QVERIFY(mp2dMap->mpDlgMapLabel);
        const int replacedAreaId = mAreaId;
        QCOMPARE(area()->mMapLabels.size(), 1);
        QVERIFY2(area()->mMapLabels.contains(0), "the dialog's own label did not take id 0");

        buildMap();
        QCOMPARE(mAreaId, replacedAreaId);
        const int labelId = addTestLabel();
        QCOMPARE(labelId, 0);

        mp2dMap->mpDlgMapLabel->close();

        QTRY_VERIFY(!mp2dMap->mpDlgMapLabel);
        QVERIFY2(area()->mMapLabels.contains(labelId), "cancelling the dialog took the replacement map's label out");
    }

    // Same reused ids, the other handler: typing into the dialog redraws the
    // label it made, which is not the one the replacement map put at those ids.
    void test_editingTheLabelDialogAfterTheMapWasReplacedLeavesTheNewLabelAlone()
    {
        buildMap();
        showMapper(false);
        dragOutALabelBox();
        QVERIFY(mp2dMap->mpDlgMapLabel);
        const int replacedAreaId = mAreaId;

        buildMap();
        QCOMPARE(mAreaId, replacedAreaId);
        const int labelId = addTestLabel();
        const TMapLabel newMapsLabel = area()->mMapLabels.value(labelId);

        mp2dMap->mpDlgMapLabel->plainTextEdit_labelText->setPlainText(qsl("typed after the map was replaced"));

        QCOMPARE(area()->mMapLabels.size(), 1);
        QCOMPARE(area()->mMapLabels.value(labelId).text, newMapsLabel.text);
        QCOMPARE(area()->mMapLabels.value(labelId).pos, newMapsLabel.pos);
    }

    // Boxing several rooms puts a list of them up in the corner of the map, so
    // rooms that are drawn on top of one another can still be told apart.
    void test_boxingSeveralRoomsListsThemInTheCornerOfTheMap()
    {
        buildMap();
        showMapper(false);

        dragFromTo(pointUnitsFromCentre(-1.5, 0.5), pointUnitsFromCentre(1.5, -0.5));

        QVERIFY2(!mp2dMap->mMultiSelectionListWidget.isHidden(), "no list came up for the boxed rooms");
        QCOMPARE(listedRoomIds(), (QSet<int>{kWestRoomId, kPlayerRoomId, kEastRoomId}));
        QVERIFY2(mp2dMap->mMultiSelectionListWidget.isColumnHidden(1), "a names column came up for rooms with no names");

        clickAt(pointUnitsFromCentre(0, 1));
        QCOMPARE(mp2dMap->mMultiSelectionSet, QSet<int>{kNorthRoomId});
        QVERIFY2(mp2dMap->mMultiSelectionListWidget.isHidden(), "the list stayed up for a single room");
    }

    void test_roomsWithNamesGetANamesColumnInTheList()
    {
        buildMap();
        map()->mpRoomDB->getRoom(kWestRoomId)->name = qsl("West");
        map()->mpRoomDB->getRoom(kEastRoomId)->name = qsl("East");
        showMapper(false);

        dragFromTo(pointUnitsFromCentre(-1.5, 0.5), pointUnitsFromCentre(1.5, -0.5));

        QVERIFY2(!mp2dMap->mMultiSelectionListWidget.isColumnHidden(1), "the names column is hidden");
        QCOMPARE(listedRoomIds(), (QSet<int>{kWestRoomId, kPlayerRoomId, kEastRoomId}));
        QCOMPARE(listedRoomName(kWestRoomId), qsl("West"));
        QCOMPARE(listedRoomName(kEastRoomId), qsl("East"));
        QVERIFY(listedRoomName(kPlayerRoomId).isEmpty());
    }

    // Picking rooms in the list is what narrows a selection down to the ones
    // the box could not separate.
    void test_pickingRoomsInTheListNarrowsTheSelectionToThem()
    {
        buildMap();
        showMapper(false);
        dragFromTo(pointUnitsFromCentre(-1.5, 0.5), pointUnitsFromCentre(1.5, -0.5));

        for (QTreeWidgetItem* item : listedRooms()) {
            item->setSelected(item->text(0).toInt() == kEastRoomId);
        }

        QCOMPARE(mp2dMap->mMultiSelectionSet, QSet<int>{kEastRoomId});
        QCOMPARE(mp2dMap->mMultiSelectionHighlightRoomId, kEastRoomId);

        mp2dMap->mMultiSelectionListWidget.clearSelection();
        QVERIFY2(mp2dMap->mMultiSelectionSet.isEmpty(), "clearing the list left rooms selected");
        QCOMPARE(mp2dMap->mMultiSelectionHighlightRoomId, 0);
    }

    // The list scrolls with the wheel, so a wheel over it must not zoom the map
    // behind it as well.
    void test_rollingTheWheelOverTheListDoesNotZoomTheMap()
    {
        buildMap();
        showMapper(false);
        dragFromTo(pointUnitsFromCentre(-1.5, 0.5), pointUnitsFromCentre(1.5, -0.5));
        QVERIFY(!mp2dMap->mMultiSelectionListWidget.isHidden());

        rollWheelAt(mp2dMap->mMultiSelectionListWidget.geometry().center(), 1);

        QCOMPARE(zoom(), kZoom);
    }

    void test_holdingControlTogglesARoomInAndOutOfTheSelection()
    {
        buildMap();
        showMapper(false);
        clickAt(pointUnitsFromCentre(-1, 0));

        clickAt(pointUnitsFromCentre(1, 0), Qt::ControlModifier);
        QCOMPARE(mp2dMap->mMultiSelectionSet, (QSet<int>{kWestRoomId, kEastRoomId}));

        clickAt(pointUnitsFromCentre(1, 0), Qt::ControlModifier);
        QCOMPARE(mp2dMap->mMultiSelectionSet, QSet<int>{kWestRoomId});
    }

    // An exit into another area is drawn as a stub with an arrow head one unit
    // out from its room. Double-clicking that stub walks to the room it leads
    // to, the same as double-clicking a room in this area.
    void test_doubleClickingTheStubOfAnExitToAnotherAreaWalksThere()
    {
        buildMap();
        const int otherAreaId = map()->mpRoomDB->addArea(qsl("Next Door"));
        QVERIFY(otherAreaId > 0);
        const int nextDoorRoomId = 20;
        QVERIFY(map()->addRoom(nextDoorRoomId) && map()->setRoomArea(nextDoorRoomId, otherAreaId) && map()->setRoomCoordinates(nextDoorRoomId, 0, 0, 0));
        QVERIFY(map()->setExit(kPlayerRoomId, kEastRoomId, DIR_EAST));
        QVERIFY(map()->setExit(kEastRoomId, nextDoorRoomId, DIR_EAST));
        showMapper(true);
        QVERIFY(runLua(qsl("walkedDirs = nil\n"
                           "function doSpeedWalk() walkedDirs = table.concat(speedWalkDir, ',') walkedPath = table.concat(speedWalkPath, ',') end")));

        doubleClickAt(pointUnitsFromCentre(2, 0));
        renderFrame();

        QVERIFY(runLua(qsl("assert(walkedDirs, 'doSpeedWalk was never called')\n"
                           "assert(walkedDirs == 'e,e', walkedDirs)\n"
                           "assert(walkedPath == '%1,%2', walkedPath)")
                               .arg(kEastRoomId)
                               .arg(nextDoorRoomId)));
        QCOMPARE(mp2dMap->mTargetRoomId, nextDoorRoomId);
    }

    void test_spreadFromTheMenuMovesTheSelectedRoomsOutFromTheHighlightedOne()
    {
        buildMap();
        showMapper(false);
        dragFromTo(pointUnitsFromCentre(-1.5, 0.5), pointUnitsFromCentre(1.5, -0.5));
        QCOMPARE(mp2dMap->mMultiSelectionHighlightRoomId, kPlayerRoomId);
        map()->resetUnsaved();
        rightClickAt(pointUnitsFromCentre(1, 0));

        QVERIFY(pickFactorItem(qsl("Spread..."), 3));

        QCOMPARE(roomPosition(kWestRoomId), QVector3D(-3, 0, 0));
        QCOMPARE(roomPosition(kPlayerRoomId), QVector3D(0, 0, 0));
        QCOMPARE(roomPosition(kEastRoomId), QVector3D(3, 0, 0));
        QCOMPARE(roomPosition(kNorthRoomId), QVector3D(0, 1, 0));
        QVERIFY(map()->isUnsaved());
    }

    // A custom exit line is scaled about the highlighted room the same way
    // its rooms are, so it still runs between them afterwards. The rooms sit
    // off the diagonal so that scaling y about the wrong axis shows up.
    void test_spreadingRoomsCarriesTheirCustomLinesWithThem()
    {
        buildMap();
        for (int roomId = 1; roomId <= 9; ++roomId) {
            const TRoom* pRoom = map()->mpRoomDB->getRoom(roomId);
            QVERIFY(map()->setRoomCoordinates(roomId, pRoom->x() + 3, pRoom->y(), 0));
        }
        QVERIFY(map()->setExit(kPlayerRoomId, kEastRoomId, DIR_EAST));
        map()->mpRoomDB->getRoom(kPlayerRoomId)->customLines[qsl("e")] = QList<QPointF>{QPointF(3.5, 1.0), QPointF(4.0, 0.5)};
        showMapper(false);
        dragFromTo(pointUnitsFromCentre(1.5, 0.5), pointUnitsFromCentre(4.5, -0.5));
        QCOMPARE(mp2dMap->mMultiSelectionHighlightRoomId, kPlayerRoomId);
        rightClickAt(pointUnitsFromCentre(4, 0));

        QVERIFY(pickFactorItem(qsl("Spread..."), 2));

        QCOMPARE(roomPosition(kPlayerRoomId), QVector3D(3, 0, 0));
        QCOMPARE(roomPosition(kEastRoomId), QVector3D(5, 0, 0));
        QCOMPARE(map()->mpRoomDB->getRoom(kPlayerRoomId)->customLines.value(qsl("e")), (QList<QPointF>{QPointF(4.0, 2.0), QPointF(5.0, 1.0)}));
    }

    void test_shrinkingRoomsCarriesTheirCustomLinesWithThem()
    {
        buildMap();
        for (int roomId = 1; roomId <= 9; ++roomId) {
            const TRoom* pRoom = map()->mpRoomDB->getRoom(roomId);
            QVERIFY(map()->setRoomCoordinates(roomId, pRoom->x() * 2 + 3, pRoom->y() * 2, 0));
        }
        QVERIFY(map()->setExit(kPlayerRoomId, kEastRoomId, DIR_EAST));
        map()->mpRoomDB->getRoom(kPlayerRoomId)->customLines[qsl("e")] = QList<QPointF>{QPointF(4.0, 2.0), QPointF(5.0, 1.0)};
        showMapper(false);
        dragFromTo(pointUnitsFromCentre(0.5, 0.5), pointUnitsFromCentre(5.5, -0.5));
        QCOMPARE(mp2dMap->mMultiSelectionHighlightRoomId, kPlayerRoomId);
        rightClickAt(pointUnitsFromCentre(5, 0));

        QVERIFY(pickFactorItem(qsl("Shrink..."), 2));

        QCOMPARE(roomPosition(kPlayerRoomId), QVector3D(3, 0, 0));
        QCOMPARE(roomPosition(kEastRoomId), QVector3D(4, 0, 0));
        QCOMPARE(map()->mpRoomDB->getRoom(kPlayerRoomId)->customLines.value(qsl("e")), (QList<QPointF>{QPointF(3.5, 1.0), QPointF(4.0, 0.5)}));
    }

    void test_shrinkFromTheMenuPullsTheSelectedRoomsInTowardsTheHighlightedOne()
    {
        buildMap();
        QVERIFY(map()->setRoomCoordinates(kWestRoomId, -4, 0, 0));
        QVERIFY(map()->setRoomCoordinates(kEastRoomId, 4, 0, 0));
        showMapper(false);
        dragFromTo(pointUnitsFromCentre(-4.5, 0.5), pointUnitsFromCentre(4.5, -0.5));
        QCOMPARE(mp2dMap->mMultiSelectionHighlightRoomId, kPlayerRoomId);
        map()->resetUnsaved();
        rightClickAt(pointUnitsFromCentre(4, 0));

        QVERIFY(pickFactorItem(qsl("Shrink..."), 2));

        QCOMPARE(roomPosition(kWestRoomId), QVector3D(-2, 0, 0));
        QCOMPARE(roomPosition(kPlayerRoomId), QVector3D(0, 0, 0));
        QCOMPARE(roomPosition(kEastRoomId), QVector3D(2, 0, 0));
        QCOMPARE(roomPosition(kNorthRoomId), QVector3D(0, 1, 0));
        QVERIFY(map()->isUnsaved());
    }

    void test_cancellingTheSpreadDialogLeavesTheRoomsWhereTheyAre()
    {
        buildMap();
        showMapper(false);
        dragFromTo(pointUnitsFromCentre(-1.5, 0.5), pointUnitsFromCentre(1.5, -0.5));
        map()->resetUnsaved();
        rightClickAt(pointUnitsFromCentre(1, 0));

        QVERIFY(pickFactorItem(qsl("Spread..."), 0));

        QCOMPARE(roomPosition(kWestRoomId), QVector3D(-1, 0, 0));
        QCOMPARE(roomPosition(kEastRoomId), QVector3D(1, 0, 0));
        QVERIFY2(!map()->isUnsaved(), "cancelling the dialog left the map needing a save");
    }

    // The coordinates typed in are for the highlighted room and the rest of the
    // selection moves by the same amount, so a block of rooms keeps its shape.
    void test_moveToPositionFromTheMenuShiftsTheWholeSelectionTogether()
    {
        buildMap();
        showMapper(false);
        dragFromTo(pointUnitsFromCentre(-1.5, 0.5), pointUnitsFromCentre(1.5, -0.5));
        QCOMPARE(mp2dMap->mMultiSelectionHighlightRoomId, kPlayerRoomId);
        map()->resetUnsaved();
        rightClickAt(pointUnitsFromCentre(1, 0));

        QVERIFY(pickMoveToPosition(3, 2, 1));

        QCOMPARE(roomPosition(kWestRoomId), QVector3D(2, 2, 1));
        QCOMPARE(roomPosition(kPlayerRoomId), QVector3D(3, 2, 1));
        QCOMPARE(roomPosition(kEastRoomId), QVector3D(4, 2, 1));
        QCOMPARE(roomPosition(kNorthRoomId), QVector3D(0, 1, 0));
        QVERIFY(map()->isUnsaved());
    }

    // Other map views and the 3D view only redraw when the map announces the
    // change, so each room edit on the menu has to announce it.
    void test_roomEditsFromTheMenuAreAnnouncedToTheOtherMapViews_data()
    {
        QTest::addColumn<QString>("item");
        // The 3D view's menu edits through the 2D map, which can be showing another area meanwhile
        QTest::addColumn<bool>("mapShowsAnotherArea");
        QTest::addColumn<bool>("selectionSpansTwoAreas");
        for (const bool elsewhere : {false, true}) {
            const char* suffix = elsewhere ? ", 2D map elsewhere" : "";
            QTest::newRow(qPrintable(qsl("Delete%1").arg(suffix))) << qsl("Delete") << elsewhere << false;
            QTest::newRow(qPrintable(qsl("Spread%1").arg(suffix))) << qsl("Spread...") << elsewhere << false;
            QTest::newRow(qPrintable(qsl("Shrink%1").arg(suffix))) << qsl("Shrink...") << elsewhere << false;
            QTest::newRow(qPrintable(qsl("Move to position%1").arg(suffix))) << qsl("Move to position...") << elsewhere << false;
        }
        QTest::newRow("Delete, two areas") << qsl("Delete") << false << true;
        QTest::newRow("Spread, two areas") << qsl("Spread...") << false << true;
        QTest::newRow("Shrink, two areas") << qsl("Shrink...") << false << true;
        QTest::newRow("Move to position, two areas") << qsl("Move to position...") << false << true;
    }

    void test_roomEditsFromTheMenuAreAnnouncedToTheOtherMapViews()
    {
        QFETCH(QString, item);
        QFETCH(bool, mapShowsAnotherArea);
        QFETCH(bool, selectionSpansTwoAreas);
        buildMap();
        const int otherAreaId = map()->mpRoomDB->addArea(qsl("Next Door"));
        QVERIFY(map()->setRoomCoordinates(kWestRoomId, -2, 0, 0));
        QVERIFY(map()->setRoomCoordinates(kEastRoomId, 2, 0, 0));
        // An unselected room of the same area leads in, which must not widen the announcement
        QVERIFY(map()->setExit(kNorthRoomId, kPlayerRoomId, DIR_SOUTH));
        showMapper(false);
        dragFromTo(pointUnitsFromCentre(-2.5, 0.5), pointUnitsFromCentre(2.5, -0.5));
        QCOMPARE(mp2dMap->mMultiSelectionHighlightRoomId, kPlayerRoomId);
        rightClickAt(pointUnitsFromCentre(2, 0));
        QCoreApplication::sendPostedEvents(map(), QEvent::MetaCall);
        const auto restoreMap = qScopeGuard([this]() {
            mp2dMap->show();
        });
        if (mapShowsAnotherArea) {
            // Hidden, as it is behind the 3D view, so no paint takes it back to the player's area
            mp2dMap->hide();
            mp2dMap->mAreaID = otherAreaId;
        }
        if (selectionSpansTwoAreas) {
            QVERIFY(map()->setRoomArea(kWestRoomId, otherAreaId));
            QVERIFY(mp2dMap->mMultiSelectionSet.contains(kWestRoomId));
            QCoreApplication::sendPostedEvents(map(), QEvent::MetaCall);
        }
        QSignalSpy announced(map(), &TMap::signal_areaChanged);

        if (item == qsl("Move to position...")) {
            QVERIFY(pickMoveToPosition(3, 2, 0));
        } else if (item == qsl("Delete")) {
            QVERIFY(pickContextMenuItem(item));
        } else {
            QVERIFY(pickFactorItem(item, 2));
        }

        QVERIFY2(QTest::qWaitFor(
                         [&announced]() {
                             return !announced.isEmpty();
                         },
                         2s),
                 "the edit was not announced, so other map views go on drawing the rooms as they were");
        QCoreApplication::sendPostedEvents(map(), QEvent::MetaCall);
        // Every area when the rooms are in several, else just theirs, so views of other areas are spared a redraw
        QCOMPARE(announced.size(), 1);
        QCOMPARE(announced.constFirst().constFirst().toInt(), selectionSpansTwoAreas ? -1 : mAreaId);
        if (selectionSpansTwoAreas && item != qsl("Delete")) {
            const TArea* otherArea = map()->mpRoomDB->getArea(otherAreaId);
            QVERIFY(otherArea);
            QCOMPARE(otherArea->min_x, static_cast<int>(roomPosition(kWestRoomId).x()));
        }
    }

    // Deleting a room also takes the exits into it away from rooms in other areas
    void test_deletingARoomIsAnnouncedToTheAreasWhoseExitsLedToIt()
    {
        buildMap();
        const int otherAreaId = map()->mpRoomDB->addArea(qsl("Next Door"));
        QVERIFY(map()->addRoom(kOtherAreaRoomId) && map()->setRoomArea(kOtherAreaRoomId, otherAreaId));
        QVERIFY(map()->setExit(kOtherAreaRoomId, kEastRoomId, DIR_WEST));
        showMapper(false);
        clickAt(pointUnitsFromCentre(1, 0));
        rightClickAt(pointUnitsFromCentre(1, 0));
        QCoreApplication::sendPostedEvents(map(), QEvent::MetaCall);
        QSignalSpy announced(map(), &TMap::signal_areaChanged);

        QVERIFY(pickContextMenuItem(qsl("Delete")));

        QVERIFY(!map()->mpRoomDB->getRoom(kEastRoomId));
        QCOMPARE(map()->mpRoomDB->getRoom(kOtherAreaRoomId)->getExit(DIR_WEST), -1);
        QCoreApplication::sendPostedEvents(map(), QEvent::MetaCall);
        QCOMPARE(announced.size(), 1);
        QVERIFY2(announced.constFirst().constFirst().toInt() == -1, "only the deleted room's area was announced, so a view of the area whose exit led to it goes on drawing that exit");
    }

    // The factor and coordinates dialogs run their own event loop, in which a
    // script can delete the room the selection is centred on.
    void test_spreadingAroundARoomAScriptDeletedLeavesTheRestWhereTheyAre()
    {
        buildMap();
        showMapper(false);
        dragFromTo(pointUnitsFromCentre(-1.5, 0.5), pointUnitsFromCentre(1.5, -0.5));
        QCOMPARE(mp2dMap->mMultiSelectionHighlightRoomId, kPlayerRoomId);
        rightClickAt(pointUnitsFromCentre(1, 0));

        QVERIFY(pickFactorItem(qsl("Spread..."), 3, qsl("deleteRoom(%1)").arg(kPlayerRoomId)));

        QVERIFY(!map()->mpRoomDB->getRoom(kPlayerRoomId));
        QCOMPARE(roomPosition(kWestRoomId), QVector3D(-1, 0, 0));
        QCOMPARE(roomPosition(kEastRoomId), QVector3D(1, 0, 0));
    }

    void test_shrinkingAroundARoomAScriptDeletedLeavesTheRestWhereTheyAre()
    {
        buildMap();
        QVERIFY(map()->setRoomCoordinates(kWestRoomId, -4, 0, 0));
        QVERIFY(map()->setRoomCoordinates(kEastRoomId, 4, 0, 0));
        showMapper(false);
        dragFromTo(pointUnitsFromCentre(-4.5, 0.5), pointUnitsFromCentre(4.5, -0.5));
        QCOMPARE(mp2dMap->mMultiSelectionHighlightRoomId, kPlayerRoomId);
        rightClickAt(pointUnitsFromCentre(4, 0));

        QVERIFY(pickFactorItem(qsl("Shrink..."), 2, qsl("deleteRoom(%1)").arg(kPlayerRoomId)));

        QVERIFY(!map()->mpRoomDB->getRoom(kPlayerRoomId));
        QCOMPARE(roomPosition(kWestRoomId), QVector3D(-4, 0, 0));
        QCOMPARE(roomPosition(kEastRoomId), QVector3D(4, 0, 0));
    }

    void test_movingASelectionWhoseHighlightedRoomAScriptDeletedLeavesTheRestWhereTheyAre()
    {
        buildMap();
        showMapper(false);
        dragFromTo(pointUnitsFromCentre(-1.5, 0.5), pointUnitsFromCentre(1.5, -0.5));
        QCOMPARE(mp2dMap->mMultiSelectionHighlightRoomId, kPlayerRoomId);
        rightClickAt(pointUnitsFromCentre(1, 0));

        QVERIFY(pickMoveToPosition(3, 2, 1, qsl("deleteRoom(%1)").arg(kPlayerRoomId)));

        QVERIFY(!map()->mpRoomDB->getRoom(kPlayerRoomId));
        QCOMPARE(roomPosition(kWestRoomId), QVector3D(-1, 0, 0));
        QCOMPARE(roomPosition(kEastRoomId), QVector3D(1, 0, 0));
    }

    void test_moveToPositionCarriesTheCustomLinesAlong()
    {
        buildMap();
        QVERIFY(map()->setExit(kPlayerRoomId, kEastRoomId, DIR_EAST));
        TRoom* pPlayerRoom = map()->mpRoomDB->getRoom(kPlayerRoomId);
        QVERIFY(pPlayerRoom);
        pPlayerRoom->customLines[qsl("e")] = QList<QPointF>{QPointF(0.5, 0.3), QPointF(0.8, -0.2)};
        pPlayerRoom->calcRoomDimensions();
        showMapper(false);
        clickAt(pointUnitsFromCentre(0, 0));
        rightClickAt(pointUnitsFromCentre(0, 0));

        QVERIFY(pickMoveToPosition(3, 2, 0));

        QCOMPARE(roomPosition(kPlayerRoomId), QVector3D(3, 2, 0));
        QCOMPARE(pPlayerRoom->customLines.value(qsl("e")), (QList<QPointF>{QPointF(3.5, 2.3), QPointF(3.8, 1.8)}));
        QCOMPARE(pPlayerRoom->max_x, 3.8);
        QCOMPARE(pPlayerRoom->min_y, 1.8);
    }

    // The view lands on the rooms that were moved rather than in the middle
    // of the area they went to, which may be a long way from them.
    void test_moveToAreaFromTheMenuMovesTheSelectionIntoThatAreaAndShowsIt()
    {
        buildMap();
        const int otherAreaId = map()->mpRoomDB->addArea(qsl("Next Door"));
        QVERIFY(otherAreaId > 0);
        const QSet<int> farRooms{20, 21};
        for (const int roomId : farRooms) {
            QVERIFY(map()->addRoom(roomId) && map()->setRoomArea(roomId, otherAreaId) && map()->setRoomCoordinates(roomId, roomId - 10, 10, 0));
        }
        showMapper(false);
        // The mapper's list of areas was filled before this map's areas existed.
        map()->mapper()->updateAreaComboBox();
        dragFromTo(pointUnitsFromCentre(-1.5, 1.5), pointUnitsFromCentre(1.5, 0.5));
        const QSet<int> northRow{kNorthWestRoomId, kNorthRoomId, kNorthEastRoomId};
        QCOMPARE(mp2dMap->mMultiSelectionSet, northRow);
        map()->resetUnsaved();
        rightClickAt(pointUnitsFromCentre(1, 1));
        QVERIFY(pickContextMenuItem(qsl("Move to area...")));
        QDialog* pDialog = moveToAreaDialog();
        QVERIFY(pDialog);
        const int nextDoorIndex = mp2dMap->arealist_combobox->findData(QString::number(otherAreaId));
        QVERIFY2(nextDoorIndex >= 0, "Next Door is not offered in the list of areas");

        mp2dMap->arealist_combobox->setCurrentIndex(nextDoorIndex);
        QCoreApplication::sendPostedEvents(map(), QEvent::MetaCall);
        QSignalSpy announced(map(), &TMap::signal_areaChanged);
        pDialog->accept();

        QVERIFY2(QTest::qWaitFor(
                         [&announced]() {
                             return !announced.isEmpty();
                         },
                         2s),
                 "the move was not announced, so other map views go on drawing the rooms where they were");
        QCOMPARE(announced.constLast().constFirst().toInt(), -1);
        QCOMPARE(roomsInArea(otherAreaId), northRow + farRooms);
        QVERIFY2(!roomsInArea(mAreaId).intersects(northRow), "the rooms are still in the area they came from");
        QCOMPARE(mp2dMap->mAreaID, otherAreaId);
        QCOMPARE(map()->mapper()->comboBox_showArea->currentText(), qsl("Next Door"));
        QCOMPARE(mp2dMap->mMapCenterX, 0.0);
        QCOMPARE(mp2dMap->mMapCenterY, -1.0);
        QVERIFY(map()->isUnsaved());
    }

    // The mapper's own list leaves the Default Area out when it is hidden, so
    // its position there is not the shown area's position in this list
    void test_moveToAreaPreselectsTheShownAreaWhenTheDefaultAreaIsHidden()
    {
        showMapWithAnotherArea();
        map()->setDefaultAreaShown(false);
        map()->mapper()->updateAreaComboBox();
        QCOMPARE(map()->mapper()->comboBox_showArea->currentText(), qsl("Mouse Area"));
        clickAt(pointUnitsFromCentre(1, 0));
        rightClickAt(pointUnitsFromCentre(1, 0));
        QVERIFY(pickContextMenuItem(qsl("Move to area...")));
        QDialog* pDialog = moveToAreaDialog();
        QVERIFY(pDialog);

        QCOMPARE(mp2dMap->arealist_combobox->currentText(), mouseAreaRow());
        pDialog->reject();
    }

    void test_typingANewAreaNameIntoMoveToAreaMakesThatArea()
    {
        buildMap();
        showMapper(false);
        clickAt(pointUnitsFromCentre(1, 0));
        map()->resetUnsaved();
        rightClickAt(pointUnitsFromCentre(1, 0));
        QVERIFY(pickContextMenuItem(qsl("Move to area...")));
        QDialog* pDialog = moveToAreaDialog();
        QVERIFY(pDialog);

        mp2dMap->arealist_combobox->setCurrentText(qsl("Brand New"));
        pDialog->accept();

        const int newAreaId = map()->mpRoomDB->getAreaNamesMap().key(qsl("Brand New"), 0);
        QVERIFY2(newAreaId > 0, "no area called Brand New was made");
        QCOMPARE(roomsInArea(newAreaId), QSet<int>{kEastRoomId});
        QCOMPARE(mp2dMap->mAreaID, newAreaId);
        QCOMPARE(map()->mapper()->comboBox_showArea->currentText(), qsl("Brand New"));
        QVERIFY(map()->isUnsaved());
    }

    void test_configureAreasListsEveryAreaWithItsIdAndPreselectsTheOneShown()
    {
        showMapWithAnotherArea();
        QVERIFY(openConfigureAreas());

        QCOMPARE(configuredAreas(), (QStringList{qsl("Default Area (-1)"), mouseAreaRow(), otherAreaRow()}));
        QCOMPARE(configuredAreaSelected(), mouseAreaRow());
        QVERIFY(configureAreasButtonEnabled(qsl("Rename")));
        QVERIFY(configureAreasButtonEnabled(qsl("Delete")));
    }

    void test_screenReadersCanNameTheConfigureAreasList()
    {
        showMapWithAnotherArea();
        QVERIFY(openConfigureAreas());

        QCOMPARE(TestAccessibility::unnamedItemViews(configureAreasDialog()), QStringList());
    }

    void test_screenReadersCanNameTheCustomLineDialogsExitList()
    {
        buildMap();
        showMapper(false);
        mp2dMap->mMultiSelectionSet = QSet<int>{kPlayerRoomId};
        mp2dMap->mMultiSelectionHighlightRoomId = kPlayerRoomId;
        mp2dMap->slot_setCustomLine();
        QVERIFY2(mp2dMap->mpCustomLinesDialog, "the custom line dialog did not open");

        QCOMPARE(TestAccessibility::unnamedItemViews(mp2dMap->mpCustomLinesDialog), QStringList());
    }

    void test_closeTakesConfigureAreasAway()
    {
        showMapWithAnotherArea();
        QVERIFY(openConfigureAreas());

        QVERIFY(pressConfigureAreasButton(qsl("Close")));

        QVERIFY(!configureAreasDialog());
    }

    void test_theDefaultAreaCannotBeRenamedOrDeletedFromConfigureAreas()
    {
        showMapWithAnotherArea();
        QVERIFY(openConfigureAreas());

        QVERIFY(selectConfiguredArea(qsl("Default Area (-1)")));
        QVERIFY(!configureAreasButtonEnabled(qsl("Rename")));
        QVERIFY(!configureAreasButtonEnabled(qsl("Delete")));
        QVERIFY(configureAreasButtonEnabled(qsl("Create")));

        QVERIFY(selectConfiguredArea(otherAreaRow()));
        QVERIFY(configureAreasButtonEnabled(qsl("Rename")));
        QVERIFY(configureAreasButtonEnabled(qsl("Delete")));
    }

    void test_creatingAnAreaFromConfigureAreasAddsItToTheListAndTheDropdown()
    {
        showMapWithAnotherArea();
        QVERIFY(openConfigureAreas());

        QVERIFY(pressAndName(qsl("Create"), qsl("Brand New")));

        const int newAreaId = map()->mpRoomDB->getAreaNamesMap().key(qsl("Brand New"), 0);
        QVERIFY2(newAreaId > 0, "no area called Brand New was made");
        QVERIFY(mLastWarningText.isEmpty());
        QCOMPARE(configuredAreas(), (QStringList{qsl("Brand New (%1)").arg(newAreaId), qsl("Default Area (-1)"), mouseAreaRow(), otherAreaRow()}));
        QCOMPARE(configuredAreaSelected(), qsl("Brand New (%1)").arg(newAreaId));
        QVERIFY2(map()->mapper()->comboBox_showArea->findText(qsl("Brand New")) >= 0, "the dropdown does not offer the new area");
        QCOMPARE(map()->mapper()->comboBox_showArea->currentText(), qsl("Mouse Area"));
        QCOMPARE(mp2dMap->mAreaID, mAreaId);
    }

    void test_creatingAnAreaWithANameAlreadyInUseIsRefused()
    {
        showMapWithAnotherArea();
        QVERIFY(openConfigureAreas());
        const QStringList before = configuredAreas();

        QVERIFY(pressAndName(qsl("Create"), qsl("Other")));

        QCOMPARE(mLastWarningText, qsl("Unable to create area. Name may be invalid or already in use."));
        QCOMPARE(configuredAreas(), before);
        QCOMPARE(map()->mpRoomDB->getAreaNamesMap().size(), 3);
    }

    void test_cancellingTheCreatePromptLeavesTheAreasAlone()
    {
        showMapWithAnotherArea();
        QVERIFY(openConfigureAreas());
        const QStringList before = configuredAreas();
        const int dropdownCountBefore = map()->mapper()->comboBox_showArea->count();

        QVERIFY(pressAndName(qsl("Create"), QString()));

        QVERIFY(mLastWarningText.isEmpty());
        QCOMPARE(configuredAreas(), before);
        QCOMPARE(configuredAreaSelected(), mouseAreaRow());
        QCOMPARE(map()->mpRoomDB->getAreaNamesMap().size(), 3);
        QCOMPARE(map()->mapper()->comboBox_showArea->count(), dropdownCountBefore);
        QCOMPARE(map()->mapper()->comboBox_showArea->currentText(), qsl("Mouse Area"));
    }

    void test_renamingTheAreaShownRenamesItInTheListAndTheDropdown()
    {
        showMapWithAnotherArea();
        QVERIFY(openConfigureAreas());

        QVERIFY(pressAndName(qsl("Rename"), qsl("Renamed Area")));

        QVERIFY(mLastWarningText.isEmpty());
        QCOMPARE(map()->mpRoomDB->getAreaNamesMap().value(mAreaId), qsl("Renamed Area"));
        QCOMPARE(configuredAreas(), (QStringList{qsl("Default Area (-1)"), otherAreaRow(), qsl("Renamed Area (%1)").arg(mAreaId)}));
        QCOMPARE(configuredAreaSelected(), qsl("Renamed Area (%1)").arg(mAreaId));
        QCOMPARE(map()->mapper()->comboBox_showArea->currentText(), qsl("Renamed Area"));
        QCOMPARE(mp2dMap->mAreaID, mAreaId);
    }

    void test_renamingAnAreaToANameAlreadyInUseIsRefused()
    {
        showMapWithAnotherArea();
        QVERIFY(openConfigureAreas());

        QVERIFY(pressAndName(qsl("Rename"), qsl("Other")));

        QCOMPARE(mLastWarningText, qsl("Unable to rename area. Name may be invalid or already in use."));
        QCOMPARE(map()->mpRoomDB->getAreaNamesMap().value(mAreaId), qsl("Mouse Area"));
        QCOMPARE(configuredAreaSelected(), mouseAreaRow());
        QCOMPARE(map()->mapper()->comboBox_showArea->currentText(), qsl("Mouse Area"));
    }

    void test_cancellingTheRenamePromptLeavesTheAreaAlone()
    {
        showMapWithAnotherArea();
        QVERIFY(openConfigureAreas());

        QVERIFY(pressAndName(qsl("Rename"), QString()));

        QVERIFY(mLastWarningText.isEmpty());
        QCOMPARE(map()->mpRoomDB->getAreaNamesMap().value(mAreaId), qsl("Mouse Area"));
        QCOMPARE(configuredAreaSelected(), mouseAreaRow());
    }

    void test_deletingAnAreaFromConfigureAreasRemovesItAndItsRoomsEverywhere()
    {
        showMapWithAnotherArea();
        QVERIFY(openConfigureAreas());
        QVERIFY(selectConfiguredArea(otherAreaRow()));

        QVERIFY(pressDeleteAndAnswer(QMessageBox::Yes));

        QVERIFY(!map()->mpRoomDB->getArea(mOtherAreaId));
        QVERIFY(!map()->mpRoomDB->getAreaNamesMap().contains(mOtherAreaId));
        QVERIFY2(!map()->mpRoomDB->getRoom(kOtherAreaRoomId), "the deleted area's room is still on the map");
        QCOMPARE(configuredAreas(), (QStringList{qsl("Default Area (-1)"), mouseAreaRow()}));
        QCOMPARE(map()->mapper()->comboBox_showArea->findText(qsl("Other")), -1);
        QCOMPARE(map()->mapper()->comboBox_showArea->currentText(), qsl("Mouse Area"));
        QCOMPARE(mp2dMap->mAreaID, mAreaId);
    }

    // There is no undo for the rooms that go with an area
    void test_cancellingTheDeletePromptKeepsTheAreaAndItsRooms()
    {
        showMapWithAnotherArea();
        QVERIFY(openConfigureAreas());
        QVERIFY(selectConfiguredArea(otherAreaRow()));
        map()->resetUnsaved();

        QVERIFY2(pressDeleteAndAnswer(QMessageBox::Cancel), "deleting an area with a room in it did not ask first");

        QVERIFY(map()->mpRoomDB->getArea(mOtherAreaId));
        QVERIFY(map()->mpRoomDB->getRoom(kOtherAreaRoomId));
        QVERIFY(!map()->isUnsaved());
        QCOMPARE(configuredAreas(), (QStringList{qsl("Default Area (-1)"), mouseAreaRow(), otherAreaRow()}));
    }

    // Scripts keep running while the prompt waits. A map they load may reuse
    // the area's id, name and room count; Yes must not delete that one unasked
    void test_aMapLoadedWhileTheDeletePromptIsUpKeepsItsArea()
    {
        showMapWithAnotherArea();
        QTemporaryDir saveDir;
        QVERIFY(saveDir.isValid());
        const QString mapFile = saveDir.filePath(qsl("same.dat"));
        QVERIFY(runLua(qsl("assert(saveMap([[%1]]))").arg(mapFile)));
        const TRoomDB* pBefore = map()->mpRoomDB.get();
        QVERIFY(openConfigureAreas());
        QVERIFY(selectConfiguredArea(otherAreaRow()));

        QVERIFY(pressDeleteAndAnswer(QMessageBox::Yes, nullptr, qsl("assert(loadMap([[%1]]))").arg(mapFile)));

        QVERIFY2(map()->mpRoomDB.get() != pBefore, "loadMap did not replace the room database, so this does not test a load");
        QVERIFY2(map()->mpRoomDB->getArea(mOtherAreaId), "the loaded map's area was deleted without being asked about");
        QVERIFY(map()->mpRoomDB->getRoom(kOtherAreaRoomId));
        QCOMPARE(mLastWarningText, qsl("The map changed while you were deciding, so nothing was deleted."));
        QCOMPARE(configuredAreas(), (QStringList{qsl("Default Area (-1)"), mouseAreaRow(), otherAreaRow()}));
    }

    // Clearing the map keeps the same room database, so only its generation shows it was replaced
    void test_aMapClearedAndRebuiltWhileTheDeletePromptIsUpKeepsItsArea()
    {
        showMapWithAnotherArea();
        QVERIFY(openConfigureAreas());
        QVERIFY(selectConfiguredArea(otherAreaRow()));

        QVERIFY(pressDeleteAndAnswer(QMessageBox::Yes,
                                     nullptr,
                                     qsl("assert(deleteMap()); assert(setAreaName(%1, 'Replacement')); assert(addRoom(%2)); assert(setRoomArea(%2, %1))").arg(mOtherAreaId).arg(kOtherAreaRoomId)));

        QVERIFY2(map()->mpRoomDB->getArea(mOtherAreaId), "the replacement map's area was deleted without being asked about");
        QVERIFY(map()->mpRoomDB->getRoom(kOtherAreaRoomId));
        QCOMPARE(mLastWarningText, qsl("The map changed while you were deciding, so nothing was deleted."));
    }

    // The auto-mapper can add rooms while the prompt waits; Yes agreed to delete the rooms it named, no more
    void test_roomsMappedIntoTheAreaWhileTheDeletePromptIsUpKeepItAlive()
    {
        showMapWithAnotherArea();
        QVERIFY(openConfigureAreas());
        QVERIFY(selectConfiguredArea(otherAreaRow()));
        const int newRoomId = kOtherAreaRoomId + 1;

        QVERIFY(pressDeleteAndAnswer(QMessageBox::Yes, nullptr, qsl("assert(addRoom(%1)); assert(setRoomArea(%1, %2))").arg(newRoomId).arg(mOtherAreaId)));

        QVERIFY2(map()->mpRoomDB->getArea(mOtherAreaId), "Yes deleted a room the prompt did not count");
        QVERIFY(map()->mpRoomDB->getRoom(newRoomId));
        QCOMPARE(mLastWarningText, qsl("The map changed while you were deciding, so nothing was deleted."));
    }

    void test_aRoomSwappedIntoTheAreaWhileTheDeletePromptIsUpKeepsItsArea()
    {
        showMapWithAnotherArea();
        QVERIFY(openConfigureAreas());
        QVERIFY(selectConfiguredArea(otherAreaRow()));
        const int newRoomId = kOtherAreaRoomId + 1;

        QVERIFY(pressDeleteAndAnswer(
                QMessageBox::Yes, nullptr, qsl("assert(setRoomArea(%1, %2)); assert(addRoom(%3)); assert(setRoomArea(%3, %4))").arg(kOtherAreaRoomId).arg(mAreaId).arg(newRoomId).arg(mOtherAreaId)));

        QVERIFY2(map()->mpRoomDB->getRoom(newRoomId), "Yes deleted a room the prompt did not describe");
        QVERIFY(map()->mpRoomDB->getArea(mOtherAreaId));
        QCOMPARE(mLastWarningText, qsl("The map changed while you were deciding, so nothing was deleted."));
    }

    void test_deletingAnEmptyAreaDoesNotAsk()
    {
        showMapWithAnotherArea();
        const int emptyAreaId = map()->mpRoomDB->addArea(qsl("Empty"));
        QVERIFY(emptyAreaId > 0);
        QVERIFY(openConfigureAreas());
        QVERIFY(selectConfiguredArea(qsl("Empty (%1)").arg(emptyAreaId)));

        QVERIFY2(!pressDeleteAndAnswer(QMessageBox::Cancel), "deleting an area with no rooms asked first");

        QVERIFY(!map()->mpRoomDB->getArea(emptyAreaId));
    }

    // As deleteArea() is: the area's children would move up while an export is between areas
    void test_noAreaIsDeletedWhileTheMapIsLoadedOrSaved()
    {
        showMapWithAnotherArea();
        const int emptyAreaId = map()->mpRoomDB->addArea(qsl("Empty"));
        QVERIFY(emptyAreaId > 0);
        QVERIFY(openConfigureAreas());
        QVERIFY(selectConfiguredArea(qsl("Empty (%1)").arg(emptyAreaId)));
        {
            const TMap::MapOperationScope operation(map());
            pressDeleteAndAnswer(QMessageBox::Cancel);
        }

        QVERIFY2(map()->mpRoomDB->getArea(emptyAreaId), "an area was deleted while the map was being saved");
        QCOMPARE(mLastWarningText, qsl("The map is being loaded or saved. Try again once that is done."));
    }

    // An area made with Create has only a name until it has rooms, and a continent may never have any: it can be nested
    // all the same. The default area cannot be
    void test_propertiesAreOfferedForEveryAreaButTheDefault()
    {
        showMapWithAnotherArea();
        const int groupId = mOtherAreaId + 10;
        QVERIFY(map()->mpRoomDB->setAreaName(groupId, qsl("Group")));
        QVERIFY(!map()->mpRoomDB->getArea(groupId));
        QVERIFY(openConfigureAreas());
        QPushButton* pProperties = configureAreasButton(qsl("Properties..."));
        QVERIFY(pProperties);

        QVERIFY(selectConfiguredArea(qsl("Group (%1)").arg(groupId)));
        QVERIFY(pProperties->isEnabled());
        QVERIFY(selectConfiguredArea(qsl("Default Area (-1)")));
        QVERIFY(!pProperties->isEnabled());
    }

    // Regression test: slot_configureAreas() used to preselect by index into
    // the mapper's dropdown, which omits the default area when it's hidden,
    // against a list that always includes it - misaligning the two whenever
    // an area sorting after "Default Area" was shown.
    void test_configureAreasPreselectsTheShownAreaWithTheDefaultAreaHidden()
    {
        showMapWithAnotherArea();
        map()->setDefaultAreaShown(false);
        map()->mapper()->updateAreaComboBox();
        QCOMPARE(map()->mapper()->comboBox_showArea->currentText(), qsl("Mouse Area"));

        QVERIFY(openConfigureAreas());

        QCOMPARE(configuredAreaSelected(), mouseAreaRow());
    }

    void test_creatingRenamingAndDeletingAnAreaMarksTheMapUnsaved()
    {
        showMapWithAnotherArea();
        QVERIFY(openConfigureAreas());

        map()->resetUnsaved();
        QVERIFY(pressAndName(qsl("Create"), qsl("Brand New")));
        QVERIFY(map()->isUnsaved());

        map()->resetUnsaved();
        QVERIFY(selectConfiguredArea(otherAreaRow()));
        QVERIFY(pressAndName(qsl("Rename"), qsl("Renamed Other")));
        QVERIFY(map()->isUnsaved());

        map()->resetUnsaved();
        QVERIFY(pressDeleteAndAnswer(QMessageBox::Yes));
        QVERIFY(map()->isUnsaved());
    }

    void test_renamingAnAreaThatIsNotShownLeavesTheDropdownAlone()
    {
        showMapWithAnotherArea();
        QVERIFY(openConfigureAreas());
        QVERIFY(selectConfiguredArea(otherAreaRow()));

        QVERIFY(pressAndName(qsl("Rename"), qsl("Renamed Area")));

        QVERIFY(mLastWarningText.isEmpty());
        QCOMPARE(map()->mpRoomDB->getAreaNamesMap().value(mOtherAreaId), qsl("Renamed Area"));
        QCOMPARE(map()->mapper()->comboBox_showArea->currentText(), qsl("Mouse Area"));
        QCOMPARE(mp2dMap->mAreaID, mAreaId);
    }

    // Regression test: create/rename/delete used to only refresh the combo
    // box of whichever view (primary or secondary) opened the dialog, so the
    // other views' dropdowns went stale.
    void test_creatingAndRenamingFromASecondaryViewUpdatesThePrimaryDropdownToo()
    {
        showMapWithAnotherArea();
        const auto [viewId, error] = mpHost->createMapView();
        QVERIFY2(viewId > 0, qPrintable(error));
        TMapView* pView = map()->getViewManager()->getView(viewId);
        QVERIFY(pView);

        QVERIFY(openConfigureAreasOn(pView->get2DMap()));
        QVERIFY(pressAndName(qsl("Create"), qsl("Brand New"), pView->get2DMap()));
        QVERIFY(mLastWarningText.isEmpty());
        QVERIFY2(map()->mapper()->comboBox_showArea->findText(qsl("Brand New")) >= 0, "the primary dropdown was not refreshed after a secondary view's dialog created an area");

        QVERIFY(selectConfiguredArea(otherAreaRow(), pView->get2DMap()));
        QVERIFY(pressAndName(qsl("Rename"), qsl("Renamed Other"), pView->get2DMap()));
        QVERIFY(mLastWarningText.isEmpty());
        QCOMPARE(map()->mapper()->comboBox_showArea->findText(qsl("Other")), -1);
        QVERIFY2(map()->mapper()->comboBox_showArea->findText(qsl("Renamed Other")) >= 0, "the primary dropdown was not refreshed after a secondary view's dialog renamed an area");

        mpHost->closeMapView(viewId);
    }

    // Regression test: slot_switchArea() treated -1 as "area not found", but
    // -1 is also the default area's real id, so falling back to it after a
    // delete left the view blank instead of showing "Default Area".
    void test_deletingTheShownAreaFromASecondaryViewMovesItToDefaultArea()
    {
        showMapWithAnotherArea();
        const auto [viewId, error] = mpHost->createMapView(mOtherAreaId);
        QVERIFY2(viewId > 0, qPrintable(error));
        TMapView* pView = map()->getViewManager()->getView(viewId);
        QVERIFY(pView);
        QCOMPARE(pView->getCurrentAreaId(), mOtherAreaId);

        QVERIFY(openConfigureAreasOn(pView->get2DMap()));
        QCOMPARE(configuredAreaSelected(pView->get2DMap()), otherAreaRow());

        QVERIFY(pressDeleteAndAnswer(QMessageBox::Yes, pView->get2DMap()));

        QVERIFY2(pView->getCurrentAreaId() != mOtherAreaId, "the secondary view is still showing the deleted area");
        QCOMPARE(pView->getCurrentAreaId(), -1);
        QCOMPARE(map()->mapper()->comboBox_showArea->findText(qsl("Other")), -1);

        mpHost->closeMapView(viewId);
    }

    void test_aMapViewClosedWithItsCloseButtonIsForgotten()
    {
        const auto [viewId, error] = mpHost->createMapView();
        QVERIFY2(viewId > 0, qPrintable(error));
        TMapViewManager* manager = map()->getViewManager();
        QPointer<QDockWidget> dock = qobject_cast<QDockWidget*>(manager->getView(viewId)->parentWidget());
        QVERIFY(dock);
        QSignalSpy closed(manager, &TMapViewManager::viewClosed);

        // what the window's X button does
        dock->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

        QVERIFY2(!dock, "closing the window only hid it");
        QVERIFY(!manager->getViewIds().contains(viewId));
        QCOMPARE(closed.count(), 1);
        QCOMPARE(closed.first().first().toInt(), viewId);
        QVERIFY(!mpHost->closeMapView(viewId).first);
    }

    void test_aMapViewWhoseWindowIsDestroyedIsForgotten()
    {
        const auto [viewId, error] = mpHost->createMapView();
        QVERIFY2(viewId > 0, qPrintable(error));
        TMapViewManager* manager = map()->getViewManager();
        QSignalSpy closed(manager, &TMapViewManager::viewClosed);

        delete manager->getView(viewId)->parentWidget();

        QVERIFY(!manager->getViewIds().contains(viewId));
        QCOMPARE(manager->getView(viewId), nullptr);
        QCOMPARE(closed.count(), 1);
    }

    void test_closingAMapViewReportsItOnce()
    {
        const auto [viewId, error] = mpHost->createMapView();
        QVERIFY2(viewId > 0, qPrintable(error));
        TMapViewManager* manager = map()->getViewManager();
        QSignalSpy closed(manager, &TMapViewManager::viewClosed);

        QVERIFY(mpHost->closeMapView(viewId).first);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

        QCOMPARE(closed.count(), 1);
    }

    void test_aScriptedLabelTakesAClickWithoutADragWhereItIsDrawn()
    {
        buildMap();
        showMapper(true);
        const int labelId = addHalfDrawnLabel();
        QVERIFY(runLua(qsl("labelLog = '' setMapLabelClickCallback(%1, %2, function(event) labelLog = labelLog .. event.button .. ' ' end)").arg(mAreaId).arg(labelId)));

        clickAt(pointOnHalfDrawnLabel(true));
        QCOMPARE(labelLog(), qsl("LeftButton"));

        clickAt(pointOnHalfDrawnLabel(false));
        QCOMPARE(labelLog(), qsl("LeftButton"));

        // The pan carries the label along under the pointer, as the frames drawn during it show
        const qreal centreBefore = mp2dMap->mMapCenterX;
        const QPoint dragEnd = pointOnHalfDrawnLabel(true) + QPoint(qRound(-3 * kPixelsPerMapUnit), 0);
        pressAt(pointOnHalfDrawnLabel(true));
        moveTo(pointOnHalfDrawnLabel(true));
        moveTo(dragEnd);
        renderFrame();
        releaseAt(dragEnd);
        QVERIFY2(mp2dMap->mMapCenterX != centreBefore, "a drag from the label did not pan");
        QCOMPARE(labelLog(), qsl("LeftButton"));
    }

    void test_aRightClickOnAScriptedLabelIsItsAndOpensNoMenu()
    {
        buildMap();
        showMapper(true);
        QVERIFY(logLabelCallbacks(addHalfDrawnLabel()));

        rightClickAt(pointOnHalfDrawnLabel(true));
        QCOMPARE(labelLog(), qsl("RightButton"));
        QVERIFY2(!mp2dMap->mActiveContextMenu, "the map's menu opened over the label");

        rightClickAt(pointOnHalfDrawnLabel(false));
        QVERIFY2(mp2dMap->mActiveContextMenu, "no map menu where the label is not drawn");
    }

    void test_aDoubleClickOnAScriptedLabelIsItsAndWalksNowhere()
    {
        buildMap();
        showMapper(true);
        QVERIFY(logLabelCallbacks(addHalfDrawnLabel()));

        clickAt(pointOnHalfDrawnLabel(true));
        doubleClickAt(pointOnHalfDrawnLabel(true));
        releaseAt(pointOnHalfDrawnLabel(true));
        QCOMPARE(labelLog(), qsl("LeftButton double"));
        QVERIFY(!mp2dMap->mPick);
    }

    void test_aScriptedLabelBelowTheRoomsGivesWayToARoom()
    {
        buildMap();
        showMapper(true);
        const int labelId = addMapImage(false);
        QVERIFY(runLua(qsl("labelLog = '' setMapLabelClickCallback(%1, %2, function(event) labelLog = labelLog .. event.button .. ' ' end)").arg(mAreaId).arg(labelId)));

        clickAt(pointUnitsFromCentre(1, 0));
        QCOMPARE(labelLog(), QString());
        clickAt(pointOnMapImageAwayFromRooms());
        QCOMPARE(labelLog(), qsl("LeftButton"));
    }

    void test_aScriptedLabelIsEditedRatherThanClickedWhileEditing()
    {
        buildMap();
        showMapper(false);
        const int labelId = addHalfDrawnLabel();
        QVERIFY(logLabelCallbacks(labelId));

        clickAt(pointOnHalfDrawnLabel(true));
        QCOMPARE(labelLog(), QString());
        QVERIFY(area()->mMapLabels.value(labelId).highlight);
    }

    // A click edits the label then, so only the tooltip, which names it, shows
    void test_aScriptedLabelShowsOnlyItsToolTipWhileEditing()
    {
        buildMap();
        showMapper(true);
        const int labelId = addHalfDrawnLabel();
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString hoverPath = dir.filePath(qsl("hover.png"));
        QImage hover(kLabelClickSize.toSize(), QImage::Format_ARGB32);
        hover.fill(Qt::green);
        QVERIFY(hover.save(hoverPath));
        QVERIFY(logLabelCallbacks(labelId));
        QVERIFY(runLua(qsl("setMapLabelToolTip(%1, %2, 'a tip') setMapLabelCursor(%1, %2, 'PointingHand') assert(setMapLabelHoverImage(%1, %2, [[%3]]))").arg(mAreaId).arg(labelId).arg(hoverPath)));
        hoverOver(pointOnHalfDrawnLabel(true));
        QCOMPARE(labelLog(), qsl("enter"));
        QCOMPARE(mp2dMap->painterView().mLitLabelId, labelId);

        // Editing begins with the pointer still over the label
        showMapper(false);
        hoverOver(pointOnHalfDrawnLabel(true));
        QCOMPARE(labelLog(), qsl("enter leave"));
        QCOMPARE(mp2dMap->painterView().mLitLabelId, -1);
        QVERIFY(mp2dMap->cursor().shape() != Qt::PointingHandCursor);
        QCOMPARE(QToolTip::text(), qsl("a tip"));

        hoverOver(pointOnHalfDrawnLabel(false));
        QTRY_VERIFY(!QToolTip::isVisible());
        hoverOver(pointOnHalfDrawnLabel(true));
        QCOMPARE(labelLog(), qsl("enter leave"));
        QTRY_COMPARE(QToolTip::text(), qsl("a tip"));
    }

    void test_aScriptedLabelAnswersHover()
    {
        buildMap();
        showMapper(true);
        const int labelId = addHalfDrawnLabel();
        QVERIFY(logLabelCallbacks(labelId));
        QVERIFY(runLua(qsl("setMapLabelToolTip(%1, %2, 'a tip') setMapLabelCursor(%1, %2, 'PointingHand')").arg(mAreaId).arg(labelId)));

        hoverOver(pointOnHalfDrawnLabel(false));
        QCOMPARE(labelLog(), QString());
        hoverOver(pointOnHalfDrawnLabel(true));
        hoverOver(pointOnHalfDrawnLabel(true) + QPoint(1, 0));
        QCOMPARE(labelLog(), qsl("enter"));
        QCOMPARE(mp2dMap->cursor().shape(), Qt::PointingHandCursor);
        QCOMPARE(QToolTip::text(), qsl("a tip"));

        hoverOver(pointOnHalfDrawnLabel(false));
        QCOMPARE(labelLog(), qsl("enter leave"));
        QVERIFY(mp2dMap->cursor().shape() != Qt::PointingHandCursor);
    }

    // The hover picture is drawn in place of the label's own only while the pointer is over where the label is drawn
    void test_aScriptedLabelShowsItsHoverPictureWhileThePointerIsOverIt()
    {
        buildMap();
        showMapper(true);
        const int labelId = addHalfDrawnLabel();
        const QPoint drawn = pointOnHalfDrawnLabel(true);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString hoverPath = dir.filePath(qsl("hover.png"));
        QImage hover(kLabelClickSize.toSize(), QImage::Format_ARGB32);
        hover.fill(Qt::green);
        QVERIFY(hover.save(hoverPath));
        auto colourAt = [this](const QPoint& point) {
            QPixmap target(kWidgetWidth, kWidgetHeight);
            target.fill(Qt::black);
            mp2dMap->render(&target, QPoint(), QRegion(), QWidget::DrawWindowBackground);
            return target.toImage().pixelColor(point);
        };
        QVERIFY(runLua(qsl("setMapLabelToolTip(%1, %2, 'a tip')").arg(mAreaId).arg(labelId)));
        hoverOver(drawn);
        QCOMPARE(colourAt(drawn), QColor(Qt::red));

        QVERIFY(runLua(qsl("assert(setMapLabelHoverImage(%1, %2, [[%3]]) == true)").arg(mAreaId).arg(labelId).arg(hoverPath)));
        hoverOver(drawn + QPoint(1, 0));
        QCOMPARE(colourAt(drawn), QColor(Qt::green));

        hoverOver(pointOnHalfDrawnLabel(false));
        QCOMPARE(colourAt(drawn), QColor(Qt::red));

        QVERIFY(runLua(qsl("ok, message = setMapLabelHoverImage(%1, %2, [[%3]]) labelLog = tostring(ok) .. ' ' .. message").arg(mAreaId).arg(labelId).arg(dir.filePath(qsl("none.png")))));
        QCOMPARE(labelLog(), qsl("nil could not read an image from '%1'").arg(dir.filePath(qsl("none.png"))));
    }

    // An SVG label rarely fills its rectangle, so editing picks it up only where it is drawn
    void test_editingPicksUpAnSvgLabelOnlyWhereItIsDrawn()
    {
        buildMap();
        showMapper(false);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString svgPath = dir.filePath(qsl("half.svg"));
        QFile svgFile(svgPath);
        QVERIFY(svgFile.open(QIODevice::WriteOnly));
        svgFile.write("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 40 20'><rect width='20' height='20' fill='red'/></svg>");
        svgFile.close();
        QVERIFY(runLua(qsl("svgLabel = createMapImageLabel(%1, [[%2]], %3, %4, 0, %5, %6, 1, true, true)")
                               .arg(mAreaId)
                               .arg(svgPath)
                               .arg(kLabelPosition.x())
                               .arg(kLabelPosition.y())
                               .arg(kLabelClickSize.width() / kPixelsPerMapUnit)
                               .arg(kLabelClickSize.height() / kPixelsPerMapUnit)));
        const int labelId = static_cast<int>(mpHost->getLuaInterpreter()->getLuaString(qsl("svgLabel")).toDouble());
        renderFrame();

        clickAt(pointOnHalfDrawnLabel(false));
        QVERIFY2(!area()->mMapLabels.value(labelId).highlight, "a click beside what the label draws picked it up");
        clickAt(pointOnHalfDrawnLabel(true));
        QVERIFY(area()->mMapLabels.value(labelId).highlight);
    }

    // Label ids are reused, so what a script gave a deleted label must not pass to the next made with its id
    void test_aDeletedScriptedLabelsCallbacksGoWithIt()
    {
        buildMap();
        showMapper(true);
        const int labelId = addHalfDrawnLabel();
        QVERIFY(runLua(qsl("labelLog = '' setMapLabelClickCallback(%1, %2, function() labelLog = labelLog .. 'clicked ' deleteMapLabel(%1, %2) end)").arg(mAreaId).arg(labelId)));

        clickAt(pointOnHalfDrawnLabel(true));
        QCOMPARE(labelLog(), qsl("clicked"));
        QVERIFY(!area()->mMapLabels.contains(labelId));

        QCOMPARE(addHalfDrawnLabel(), labelId);
        clickAt(pointOnHalfDrawnLabel(true));
        QCOMPARE(labelLog(), qsl("clicked"));
    }

    void test_aScriptedLabelsMenuOpensOnARightClickAndNamesTheLabel()
    {
        buildMap();
        showMapper(true);
        const int labelId = addHalfDrawnLabel();
        QVERIFY(runLua(qsl("labelLog = '' "
                           "addMapMenu('labelMenu', '', 'Label things') "
                           "addMapEvent('labelAction', 'labelEvent', 'labelMenu', 'Do it', 'extra') "
                           "registerAnonymousEventHandler('labelEvent', function(_, unique, area, label, extra) labelLog = labelLog .. table.concat({unique, area, label, extra}, ' ') end) "
                           "setMapLabelClickCallback(%1, %2, function(event) labelLog = labelLog .. event.button .. ' ' end) "
                           "setMapLabelMenu(%1, %2, 'labelMenu')")
                               .arg(mAreaId)
                               .arg(labelId)));

        rightClickAt(pointOnHalfDrawnLabel(true));
        QVERIFY2(!contextMenuItem(qsl("Label things")), "the label's menu opened inside another");
        QVERIFY(pickContextMenuItem(qsl("Do it")));
        QCOMPARE(labelLog(), qsl("labelAction %1 %2 extra").arg(mAreaId).arg(labelId));

        rightClickAt(pointUnitsFromCentre(1, 0));
        QVERIFY(mp2dMap->mActiveContextMenu);
        QVERIFY2(!contextMenuItem(qsl("Label things")), "the label's menu is on the map's own");
        closeContextMenu();
    }

    void test_scriptedLabelFunctionsRefuseAMissingLabel()
    {
        buildMap();
        QVERIFY(runLua(qsl("ok, message = setMapLabelClickCallback(%1, 99, function() end) labelLog = tostring(ok) .. ' ' .. message").arg(mAreaId)));
        QCOMPARE(labelLog(), qsl("nil labelID 99 does not exist in area with areaID %1").arg(mAreaId));
    }

    // A name finds the label it was given to wherever the editor moved it, and nothing once it is deleted, though its id is reused
    void test_aLabelsNameFindsItUntilItIsDeleted()
    {
        buildMap();
        const int labelId = addHalfDrawnLabel();
        const int otherId = addHalfDrawnLabel();
        QVERIFY(runLua(qsl("assert(setMapLabelName(%1, %2, 'mine') == true) "
                           "assert(getMapLabelId(%1, 'mine') == %2) "
                           "assert(getMapLabel(%1, %2).Name == 'mine') "
                           "assert(getMapLabel(%1, %3).Name == nil) "
                           "assert(getMapLabelId(%1, 'nobody') == nil)")
                               .arg(mAreaId)
                               .arg(labelId)
                               .arg(otherId)));
        QVERIFY(runLua(qsl("ok, message = setMapLabelName(%1, %2, 'mine') labelLog = tostring(ok) .. ' ' .. message").arg(mAreaId).arg(otherId)));
        QCOMPARE(labelLog(), qsl("nil name 'mine' is already label %1's in area with areaID %2").arg(labelId).arg(mAreaId));

        area()->mMapLabels[labelId].pos += QVector3D(3, -2, 0);
        QVERIFY(runLua(qsl("assert(getMapLabelId(%1, 'mine') == %2)").arg(mAreaId).arg(labelId)));

        QVERIFY(runLua(qsl("deleteMapLabel(%1, %2)").arg(mAreaId).arg(labelId)));
        QCOMPARE(area()->createLabelId(), labelId);
        area()->mMapLabels.insert(labelId, TMapLabel());
        QVERIFY(runLua(qsl("assert(getMapLabelId(%1, 'mine') == nil) "
                           "assert(setMapLabelName(%1, %2, 'mine') == true) "
                           "assert(setMapLabelName(%1, %2, '') == true) "
                           "assert(getMapLabelId(%1, 'mine') == nil)")
                               .arg(mAreaId)
                               .arg(labelId)));
    }

    void test_aLabelsNameIsSavedWithTheMap()
    {
        buildMap();
        const int labelId = addHalfDrawnLabel();
        QVERIFY(runLua(qsl("assert(setMapLabelName(%1, %2, 'kept') == true)").arg(mAreaId).arg(labelId)));
        QTemporaryDir saveDir;
        QVERIFY(saveDir.isValid());
        const QString datFile = saveDir.filePath(qsl("named.dat"));
        const QString jsonFile = saveDir.filePath(qsl("named.json"));
        QVERIFY(runLua(qsl("assert(saveMap([[%1]])) assert(saveJsonMap([[%2]]))").arg(datFile, jsonFile)));

        QVERIFY(runLua(qsl("assert(loadMap([[%1]]))").arg(datFile)));
        QCOMPARE(area()->mMapLabels.value(labelId).name, qsl("kept"));
        QVERIFY2(!area()->mUserData.contains(qsl("system.labelName_%1").arg(labelId)), "the saved name was left in the area's user data");

        QVERIFY(runLua(qsl("assert(loadJsonMap([[%1]]))").arg(jsonFile)));
        QCOMPARE(area()->mMapLabels.value(labelId).name, qsl("kept"));
    }

    void test_holdingAltAndDraggingPansWithALabelPickedUp()
    {
        buildMap();
        showMapper(false);
        const int labelId = addHalfDrawnLabel();
        clickAt(pointOnHalfDrawnLabel(true));
        QVERIFY(area()->mMapLabels.value(labelId).highlight);

        dragFromTo(pointUnitsFromCentre(-5, -5), pointUnitsFromCentre(-5, -6), Qt::AltModifier);

        QCOMPARE(area()->mMapLabels.value(labelId).pos, kLabelPosition);
        QVERIFY(!area()->mMapLabels.value(labelId).highlight);
        QCOMPARE(mp2dMap->mMapCenterY, -1.0);
    }

    void test_twoQuickClicksOnALabelWithoutADoubleClickCallbackAreTwoClicks()
    {
        buildMap();
        showMapper(true);
        const int labelId = addHalfDrawnLabel();
        QVERIFY(runLua(qsl("labelLog = '' setMapLabelClickCallback(%1, %2, function() labelLog = labelLog .. 'click ' end)").arg(mAreaId).arg(labelId)));
        const QPoint point = pointOnHalfDrawnLabel(true);

        clickAt(point);
        sendMouse(QEvent::MouseButtonDblClick, point, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        releaseAt(point);

        QCOMPARE(labelLog(), qsl("click click"));
        QVERIFY2(!mp2dMap->mStartSpeedWalk, "a double click on a label walked");
    }

    void test_aLabelWhoseMenuHasNoEntriesLeavesTheRightClickToTheMap()
    {
        buildMap();
        showMapper(true);
        const int labelId = addHalfDrawnLabel();
        QVERIFY(runLua(qsl("setMapLabelMenu(%1, %2, 'missingMenu')").arg(mAreaId).arg(labelId)));
        rightClickAt(pointOnHalfDrawnLabel(true));
        QVERIFY2(mp2dMap->mActiveContextMenu, "a missing menu kept the map's own from opening");
        closeContextMenu();

        QVERIFY(runLua(qsl("addMapMenu('missingMenu', '', 'Nothing in it')")));
        rightClickAt(pointOnHalfDrawnLabel(true));
        QVERIFY2(mp2dMap->mActiveContextMenu, "an empty menu kept the map's own from opening");
        closeContextMenu();

        QVERIFY(logLabelCallbacks(labelId));
        rightClickAt(pointOnHalfDrawnLabel(true));
        QCOMPARE(labelLog(), qsl("RightButton"));
        QVERIFY(runLua(qsl("removeMapMenu('missingMenu')")));
    }

    void test_aCustomLineOnAnotherLevelTakesNoClick()
    {
        buildMap();
        showMapper(false);
        const int labelId = addMapImage(false);
        QVERIFY(addRoomAt(50, 2, -2, 3));
        map()->mpRoomDB->getRoom(50)->customLines.insert(qsl("e"), {QPointF(3, -3)});
        renderFrame();

        clickAt(pointOnMapImageAwayFromRooms());

        QVERIFY2(area()->mMapLabels.value(labelId).highlight, "a line on another level took the click from the image");
        QCOMPARE(mp2dMap->mCustomLineSelectedRoom, 0);
    }

    // A middle click pans until the next press, with no button held and its own cursor
    void test_aHandsFreePanKeepsItsCursorOverALabel()
    {
        buildMap();
        showMapper(true);
        const int labelId = addHalfDrawnLabel();
        QVERIFY(logLabelCallbacks(labelId));
        QVERIFY(runLua(qsl("setMapLabelCursor(%1, %2, 'PointingHand')").arg(mAreaId).arg(labelId)));
        const QPoint away = pointUnitsFromCentre(-5, -5);
        auto middleClick = [&](const QPoint& position) {
            sendMouse(QEvent::MouseButtonPress, position, Qt::MiddleButton, Qt::MiddleButton, Qt::NoModifier);
            sendMouse(QEvent::MouseButtonRelease, position, Qt::MiddleButton, Qt::NoButton, Qt::NoModifier);
        };

        middleClick(away);
        QCOMPARE(mp2dMap->cursor().shape(), Qt::BlankCursor);
        hoverOver(pointOnHalfDrawnLabel(true));
        QCOMPARE(mp2dMap->cursor().shape(), Qt::BlankCursor);
        QCOMPARE(labelLog(), QString());
        middleClick(away);

        hoverOver(pointOnHalfDrawnLabel(true));
        QCOMPARE(mp2dMap->cursor().shape(), Qt::PointingHandCursor);
        middleClick(pointOnHalfDrawnLabel(true));
        QHoverEvent leave(QEvent::HoverLeave, QPointF(-1, -1), QPointF(-1, -1), QPointF(1, 1));
        QApplication::sendEvent(mp2dMap, &leave);
        QCOMPARE(mp2dMap->cursor().shape(), Qt::BlankCursor);
        middleClick(away);
        QCOMPARE(mp2dMap->cursor().shape(), Qt::ArrowCursor);
    }

    // A label deleted with its menu open leaves its id to the next one made
    void test_aLabelsMenuDoesNotActOnAnotherLabelGivenItsId()
    {
        buildMap();
        showMapper(true);
        const int labelId = addHalfDrawnLabel();
        QVERIFY(runLua(qsl("labelLog = '' "
                           "addMapMenu('reuseMenu', '', 'Label things') "
                           "addMapEvent('reuseAction', 'reuseEvent', 'reuseMenu', 'Do it') "
                           "registerAnonymousEventHandler('reuseEvent', function() labelLog = labelLog .. 'acted' end) "
                           "setMapLabelMenu(%1, %2, 'reuseMenu')")
                               .arg(mAreaId)
                               .arg(labelId)));
        rightClickAt(pointOnHalfDrawnLabel(true));
        QVERIFY(runLua(qsl("deleteMapLabel(%1, %2)").arg(mAreaId).arg(labelId)));
        QCOMPARE(addHalfDrawnLabel(), labelId);
        QVERIFY(runLua(qsl("setMapLabelMenu(%1, %2, 'reuseMenu')").arg(mAreaId).arg(labelId)));

        QVERIFY(pickContextMenuItem(qsl("Do it")));
        QCOMPARE(labelLog(), QString());

        rightClickAt(pointOnHalfDrawnLabel(true));
        QVERIFY(pickContextMenuItem(qsl("Do it")));
        QCOMPARE(labelLog(), qsl("acted"));
        QVERIFY(runLua(qsl("removeMapMenu('reuseMenu')")));
    }

    // The reset closes the Lua state the callbacks are in, and the label is still on the map
    void test_resettingTheProfileTakesALabelsCallbacksAway()
    {
        buildMap();
        showMapper(true);
        const int labelId = addHalfDrawnLabel();
        QVERIFY(logLabelCallbacks(labelId));
        QVERIFY(area()->mMapLabels.value(labelId).script);

        QVERIFY(runLua(qsl("resetProfile() resetPending = 'yes'")));
        QTRY_VERIFY_WITH_TIMEOUT(mpHost->getLuaInterpreter()->getLuaString(qsl("resetPending")).isEmpty(), 10000);

        QVERIFY(area()->mMapLabels.contains(labelId));
        QVERIFY2(!area()->mMapLabels.value(labelId).script, "the label kept references into the closed Lua state");
        QVERIFY(logLabelCallbacks(labelId));
        clickAt(pointOnHalfDrawnLabel(true));
        QCOMPARE(labelLog(), qsl("LeftButton"));
    }

    void test_anUndrawnLineTakesNoClick_data()
    {
        QTest::addColumn<bool>("grid");
        QTest::newRow("grid mode") << true;
        QTest::newRow("hidden room") << false;
    }
    void test_anUndrawnLineTakesNoClick()
    {
        QFETCH(bool, grid);
        buildMap(grid);
        QVERIFY(addLineToTheEastRoom());
        if (!grid) {
            map()->mpRoomDB->getRoom(kLineRoomId)->setHidden(true);
        }
        showMapper(false);
        const int labelId = addMapImage(false);
        area()->mMapLabels[labelId].pos = QVector3D(-2, 5, 0);
        renderFrame();
        clickAt(pointUnitsFromCentre(1, 3.5));
        QVERIFY2(area()->mMapLabels.value(labelId).highlight, "an undrawn line took the click");
    }

    // The front one is the one drawn last: by id, those above the rooms after those below
    void test_aClickOnOverlappingLabelsTakesTheFrontOne_data()
    {
        QTest::addColumn<bool>("firstOnTop");
        QTest::addColumn<bool>("secondOnTop");
        QTest::newRow("both above the rooms") << true << true;
        QTest::newRow("both below the rooms") << false << false;
        QTest::newRow("the first above the rooms") << true << false;
    }
    void test_aClickOnOverlappingLabelsTakesTheFrontOne()
    {
        QFETCH(bool, firstOnTop);
        QFETCH(bool, secondOnTop);
        buildMap();
        showMapper(false);
        const int first = addHalfDrawnLabel(firstOnTop);
        const int second = addHalfDrawnLabel(secondOnTop);
        const int front = firstOnTop && !secondOnTop ? first : second;
        const int back = front == first ? second : first;

        clickAt(pointOnHalfDrawnLabel(true));
        QVERIFY(area()->mMapLabels.value(front).highlight);
        QVERIFY(!area()->mMapLabels.value(back).highlight);
        clickAt(pointUnitsFromCentre(-1, 0));
        QVERIFY(!area()->mMapLabels.value(front).highlight);

        rightClickAt(pointOnHalfDrawnLabel(true));
        QVERIFY(!area()->mMapLabels.value(back).highlight);
        QVERIFY(pickContextMenuItem(qsl("Delete")));
        QVERIFY(!area()->mMapLabels.contains(front));
        QVERIFY(area()->mMapLabels.contains(back));
    }

    void test_rightClickOnAnotherLineActsOnThatLine()
    {
        buildMap();
        QVERIFY(addLineToTheEastRoom());
        map()->mpRoomDB->getRoom(kWestRoomId)->customLines.insert(qsl("n"), {QPointF(-1.0, 3.0), QPointF(-1.0, 4.0)});
        showMapper(false);
        const int labelId = addMapImage(false);
        area()->mMapLabels[labelId].pos = QVector3D(-2, 5, 0);
        renderFrame();
        clickAt(pointUnitsFromCentre(1, 3.5));
        QCOMPARE(mp2dMap->mCustomLineSelectedRoom, kLineRoomId);
        rightClickAt(pointUnitsFromCentre(-1, 3.5));
        const bool lineMenu = contextMenuItem(qsl("Add point")) != nullptr;
        closeContextMenu();
        QVERIFY2(lineMenu, "the line menu did not open");
        QCOMPARE(mp2dMap->mCustomLineSelectedRoom, kWestRoomId);
    }

    void test_aClickInAnotherViewLeavesAMoveAlone()
    {
        buildMap();
        showMapper(false);
        const int labelId = addHalfDrawnLabel();
        rightClickAt(pointOnHalfDrawnLabel(true));
        QVERIFY(pickContextMenuItem(qsl("Move")));
        QVERIFY(mp2dMap->mMoveLabel);
        const auto [viewId, error] = mpHost->createMapView(mAreaId);
        QVERIFY(viewId > 0);
        T2DMap* const pMain = mp2dMap;
        const int opened = viewId;
        const auto restore = qScopeGuard([this, pMain, opened] {
            mp2dMap = pMain;
            mpHost->closeMapView(opened);
        });
        mp2dMap = map()->getViewManager()->getView(viewId)->get2DMap();
        mp2dMap->resize(kWidgetWidth, kWidgetHeight);
        mp2dMap->mMapCenterX = 0;
        mp2dMap->mMapCenterY = 0;
        mp2dMap->mMapCenterZ = 0;
        renderFrame();
        clickAt(pointUnitsFromCentre(-1, 0));
        QVERIFY2(area()->mMapLabels.value(labelId).highlight, "a click in the other view ended the move");
    }

    void test_aLabelIsHitAsThisViewDrawsIt()
    {
        buildMap();
        showMapper(true);
        const int labelId = addHalfDrawnLabel();
        QVERIFY(logLabelCallbacks(labelId));
        const QPoint point = pointOnHalfDrawnLabel(true);
        // As another view zoomed out leaves it
        area()->mMapLabels[labelId].clickSize = kLabelClickSize / 8;
        clickAt(point);
        QCOMPARE(labelLog(), qsl("LeftButton"));
    }

    void test_aTransparentTextLabelAnswersAllOver()
    {
        buildMap();
        showMapper(true);
        QVERIFY(runLua(qsl("textLabel = createMapLabel(%1, 'o o', 2, 0, 0, 255, 255, 255, 0, 0, 0, 30, 14, true, false, 'Arial', 255, 0, true)").arg(mAreaId)));
        renderFrame();
        QVERIFY(!area()->mMapLabels.isEmpty());
        QVERIFY(runLua(qsl("labelLog = '' setMapLabelClickCallback(%1, textLabel, function() labelLog = labelLog .. 'x' end)").arg(mAreaId)));
        const TMapLabel label = area()->mMapLabels.last();
        int hits = 0, all = 0;
        for (int x = 1; x < 10; ++x) {
            for (int y = 1; y < 10; ++y) {
                QVERIFY(runLua(qsl("labelLog = ''")));
                clickAt(QPoint(qRound(label.pos.x() * kPixelsPerMapUnit + mp2dMap->mRX + label.clickSize.width() * x / 10),
                               qRound(-label.pos.y() * kPixelsPerMapUnit + mp2dMap->mRY + label.clickSize.height() * y / 10)));
                hits += !labelLog().isEmpty();
                ++all;
            }
        }
        QCOMPARE(hits, all);
    }

    void test_aThinSvgAtZoomOneIsHitWhereDrawn()
    {
        buildMap();
        showMapper(true);
        QTemporaryDir dir;
        const QString path = dir.filePath(qsl("ring.svg"));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 100'><rect x='3' y='3' width='94' height='94' fill='none' stroke='red' stroke-width='6'/></svg>");
        file.close();
        const int labelId = map()->createMapImageLabel(mAreaId, path, 3, 4, 0, 4, 4, 1, true, true);
        QVERIFY(labelId >= 0);
        renderFrame();
        QVERIFY(logLabelCallbacks(labelId));
        clickAt(pointUnitsFromCentre(3.5, 3.5));
        QVERIFY2(labelLog().isEmpty(), "the hollow inside took the click");
    }

    void test_anUnusedLabelMenuStaysOffTheMaps()
    {
        buildMap();
        showMapper(true);
        const int labelId = addHalfDrawnLabel();
        QVERIFY(runLua(
                qsl("addMapMenu('unusedMenu', '', 'Label things') addMapEvent('unusedAction', 'unusedEvent', 'unusedMenu', 'Do it') setMapLabelMenu(%1, %2, 'unusedMenu') deleteMapLabel(%1, %2)")
                        .arg(mAreaId)
                        .arg(labelId)));
        rightClickAt(pointUnitsFromCentre(-5, -5));
        const bool there = contextMenuItem(qsl("Label things")) != nullptr;
        closeContextMenu();
        QVERIFY(runLua(qsl("removeMapMenu('unusedMenu')")));
        QVERIFY2(!there, "the label's menu is on the map's own");
    }

    void test_theClickThatEndsAPanIsNoLabelClick()
    {
        buildMap();
        showMapper(true);
        const int labelId = addHalfDrawnLabel();
        QVERIFY(logLabelCallbacks(labelId));
        const QPoint point = pointOnHalfDrawnLabel(true);
        sendMouse(QEvent::MouseButtonPress, point, Qt::MiddleButton, Qt::MiddleButton, Qt::NoModifier);
        sendMouse(QEvent::MouseButtonRelease, point, Qt::MiddleButton, Qt::NoButton, Qt::NoModifier);
        clickAt(point);
        QCOMPARE(labelLog(), QString());
    }

    void test_aDeletedLabelIsLeft()
    {
        buildMap();
        showMapper(true);
        const int labelId = addHalfDrawnLabel();
        QVERIFY(logLabelCallbacks(labelId));
        hoverOver(pointOnHalfDrawnLabel(true));
        QCOMPARE(labelLog(), qsl("enter"));
        QVERIFY(runLua(qsl("deleteMapLabel(%1, %2)").arg(mAreaId).arg(labelId)));
        hoverOver(pointOnHalfDrawnLabel(true));
        QCOMPARE(labelLog(), qsl("enter leave"));
    }

    void test_aRebuiltLabelMenuStaysOffTheMaps()
    {
        buildMap();
        showMapper(true);
        const int labelId = addHalfDrawnLabel();
        QVERIFY(runLua(qsl("addMapMenu('labelMenu', '', 'Label things') addMapEvent('labelAction', 'labelEvent', 'labelMenu', 'Do it') setMapLabelMenu(%1, %2, 'labelMenu') "
                           "removeMapMenu('labelMenu') addMapMenu('labelMenu', '', 'Label things') addMapEvent('labelAction', 'labelEvent', 'labelMenu', 'Do it')")
                               .arg(mAreaId)
                               .arg(labelId)));
        rightClickAt(pointUnitsFromCentre(-5, -5));
        const bool there = contextMenuItem(qsl("Label things")) != nullptr;
        closeContextMenu();
        QVERIFY(runLua(qsl("removeMapMenu('labelMenu')")));
        QVERIFY2(!there, "the rebuilt menu is on the map's own");
    }

    void test_aMenuNoLabelHasAfterAResetIsBackOnTheMaps()
    {
        buildMap();
        showMapper(true);
        const int labelId = addHalfDrawnLabel();
        QVERIFY(runLua(
                qsl("addMapMenu('labelMenu', '', 'Label things') addMapEvent('labelAction', 'labelEvent', 'labelMenu', 'Do it') setMapLabelMenu(%1, %2, 'labelMenu')").arg(mAreaId).arg(labelId)));
        map()->dropLabelScripts();
        rightClickAt(pointUnitsFromCentre(-5, -5));
        const bool there = contextMenuItem(qsl("Label things")) != nullptr;
        closeContextMenu();
        QVERIFY(runLua(qsl("removeMapMenu('labelMenu')")));
        QVERIFY2(there, "the menu is gone for good");
    }

    void test_aLabelBetweenLevelsAnswersNothing()
    {
        buildMap();
        showMapper(true);
        const int labelId = addHalfDrawnLabel();
        area()->mMapLabels[labelId].pos.setZ(0.4F);
        QVERIFY(logLabelCallbacks(labelId));
        renderFrame();
        clickAt(pointOnHalfDrawnLabel(true));
        QCOMPARE(labelLog(), QString());
    }

    void test_aMoveLeftInAHiddenViewBlocksNoOther()
    {
        buildMap();
        showMapper(false);
        const int labelId = addHalfDrawnLabel();
        rightClickAt(pointOnHalfDrawnLabel(true));
        QVERIFY(pickContextMenuItem(qsl("Move")));
        const auto [viewId, error] = mpHost->createMapView(mAreaId);
        QVERIFY(viewId > 0);
        T2DMap* const pMain = mp2dMap;
        const int opened = viewId;
        const auto restore = qScopeGuard([this, pMain, opened] {
            mp2dMap = pMain;
            pMain->show();
            mpHost->closeMapView(opened);
        });
        pMain->hide();
        area()->mMapLabels[labelId].highlight = false;
        area()->mMapLabels[labelId].pos = kLabelPosition;
        mp2dMap = map()->getViewManager()->getView(viewId)->get2DMap();
        mp2dMap->resize(kWidgetWidth, kWidgetHeight);
        mp2dMap->mMapCenterX = 0;
        mp2dMap->mMapCenterY = 0;
        mp2dMap->mMapCenterZ = 0;
        renderFrame();
        clickAt(pointOnHalfDrawnLabel(true));
        QVERIFY2(area()->mMapLabels.value(labelId).highlight, "the hidden view's move blocks this one");
    }

    void test_anSvgEndsAtItsLabelsEdge()
    {
        buildMap();
        showMapper(true);
        const int labelId = addHalfDrawnLabel();
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString svgPath = dir.filePath(qsl("wide.svg"));
        QFile svgFile(svgPath);
        QVERIFY(svgFile.open(QIODevice::WriteOnly));
        svgFile.write("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 40 20'><rect width='80' height='20' fill='#00ff00'/></svg>");
        svgFile.close();
        QVERIFY(runLua(qsl("assert(setMapLabelHoverImage(%1, %2, [[%3]]))").arg(mAreaId).arg(labelId).arg(svgPath)));
        hoverOver(pointOnHalfDrawnLabel(true));
        QPixmap target(kWidgetWidth, kWidgetHeight);
        target.fill(Qt::black);
        mp2dMap->render(&target, QPoint(), QRegion(), QWidget::DrawWindowBackground);
        const QImage frame = target.toImage();
        const QPoint centre = pointOnLabel(kLabelPosition, kLabelClickSize);
        const int half = qRound(kLabelClickSize.width() / 2);
        QCOMPARE(frame.pixelColor(centre + QPoint(half - 4, 0)), QColor(Qt::green));
        QVERIFY(frame.pixelColor(centre + QPoint(half + 4, 0)) != QColor(Qt::green));
    }
};

#include "MapMouseInteractionTest.moc"
MUDLET_GROUPED_TEST_MAIN(MapMouseInteractionTest)
