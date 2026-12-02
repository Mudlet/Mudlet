/***************************************************************************
 *   Copyright (C) 2020 by Piotr Wilczynski - delwing@gmail.com            *
 *   Copyright (C) 2022 by Stephen Lyons - slysven@virginmedia.com         *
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

#include "MudletProxyStyle.h"

#include "ToolBarOverflow.h"
#include "uiDesign.h"
#include "utils.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QIconEngine>
#include <QMenu>
#include <QPainter>
#include <QScopedValueRollback>
#include <QStyleFactory>
#include <QStyleOption>
#include <QToolBar>
#include <QToolButton>
#include <QWheelEvent>
#include <QWidget>

#if defined(Q_OS_WIN)
#include <QCoreApplication>
#include <windows.h>
#elif defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
#include <QDBusConnection>
#include <QDBusError>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QDBusVariant>
#include <QDebug>
#endif

namespace {
#if defined(Q_OS_WIN)
bool screenReaderFlagSet()
{
    BOOL running = FALSE;
    return SystemParametersInfoW(SPI_GETSCREENREADER, 0, &running, 0) && running;
}
#elif defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
const QString csmA11yService = qsl("org.a11y.Bus");
const QString csmA11yPath = qsl("/org/a11y/bus");
const QString csmA11yStatusInterface = qsl("org.a11y.Status");
const QString csmPropertiesInterface = qsl("org.freedesktop.DBus.Properties");
const QString csmScreenReaderEnabled = qsl("ScreenReaderEnabled");
#endif

// QComboBox moves its open list's highlight to the item under the pointer on a mouse move only, so a wheel scroll
// leaves the highlight on an item the list has carried away from the pointer
class ComboListWheelTracker : public QObject
{
public:
    static constexpr const char* scmName = "mudlet_comboListWheelTracker";

    ComboListWheelTracker(QComboBox* pComboBox, QAbstractItemView* pList)
    : QObject(pList)
    , mpComboBox(pComboBox)
    , mpList(pList)
    {
        setObjectName(QLatin1StringView(scmName));
    }

    bool eventFilter(QObject* pWatched, QEvent* pEvent) override
    {
        if (pEvent->type() == QEvent::Wheel) {
            const QPoint position = static_cast<QWheelEvent*>(pEvent)->position().toPoint();
            // Queued: the list scrolls when the wheel event reaches it, after this filter
            QMetaObject::invokeMethod(
                    this,
                    [this, position]() {
                        highlightItemAt(position);
                    },
                    Qt::QueuedConnection);
        }
        return QObject::eventFilter(pWatched, pEvent);
    }

private:
    void highlightItemAt(const QPoint& position) const
    {
        if (!mpList->isVisible() || !mpComboBox->style()->styleHint(QStyle::SH_ComboBox_ListMouseTracking, nullptr, mpComboBox)) {
            return;
        }
        const QModelIndex index = mpList->indexAt(position);
        // QComboBox's own mouse tracking skips separators the same way
        if (index.isValid() && index.data(Qt::AccessibleDescriptionRole).toString() != QLatin1StringView("separator")) {
            mpList->setCurrentIndex(index);
        }
    }

    // The box owns the popup that owns the list, which owns this
    QComboBox* mpComboBox;
    QAbstractItemView* mpList;
};

void trackTheWheelInComboLists(QAbstractItemView* pList)
{
    // Not QComboBox::view(): on a box whose popup is still being built it would start building a second one
    QWidget* pPopup = pList->parentWidget();
    auto* pComboBox = pPopup && pPopup->inherits("QComboBoxPrivateContainer") ? qobject_cast<QComboBox*>(pPopup->parentWidget()) : nullptr;
    if (!pComboBox || pList->findChild<QObject*>(QLatin1StringView(ComboListWheelTracker::scmName), Qt::FindDirectChildrenOnly)) {
        return;
    }
    pList->viewport()->installEventFilter(new ComboListWheelTracker(pComboBox, pList));
}

// These draw a switched-on entry's icon in the tick's place on a sunken panel; the others draw a tick of their own
// beside the icon, which leaving the entry uncheckable would take away
bool sinksASwitchedOnIcon(const QStyle* pStyle)
{
    const QString name = pStyle->name();
    return !name.compare(QLatin1String("fusion"), Qt::CaseInsensitive) || !name.compare(QLatin1String("windows"), Qt::CaseInsensitive)
           || !name.compare(QLatin1String("windowsvista"), Qt::CaseInsensitive);
}

// Against the panel the outline uiDesign::restyleMenuGlyphs() draws into the picture reads under 3:1, and the picture
// marks the entry switched on without it
bool outlinedSwitchedOn(const QStyleOptionMenuItem& item, const QWidget* widget)
{
    if (!item.checked || item.checkType == QStyleOptionMenuItem::NotCheckable || item.icon.isNull()) {
        return false;
    }
    const auto* pMenu = qobject_cast<const QMenu*>(widget);
    const QAction* pAction = pMenu ? pMenu->actionAt(item.rect.center()) : nullptr;
    return pAction && pAction->property(uiDesign::scmProp_outlinedMenuGlyph).toBool() && pAction->icon().cacheKey() == item.icon.cacheKey();
}

// Gives the switched-on pictures as the switched-off ones, which a style asks for once the entry is not checkable. Passes
// each request on, as the menu's icons are composed when asked for and say no sizes up front
class SwitchedOnPictures : public QIconEngine
{
public:
    explicit SwitchedOnPictures(const QIcon& icon)
    : mIcon(icon)
    {
    }

    QIconEngine* clone() const override { return new SwitchedOnPictures(mIcon); }
    QPixmap pixmap(const QSize& size, const QIcon::Mode mode, const QIcon::State) override { return mIcon.pixmap(size, 1.0, mode, QIcon::On); }
    QSize actualSize(const QSize& size, const QIcon::Mode mode, const QIcon::State) override { return mIcon.actualSize(size, mode, QIcon::On); }
    void paint(QPainter* painter, const QRect& rect, const QIcon::Mode mode, const QIcon::State) override { mIcon.paint(painter, rect, Qt::AlignCenter, mode, QIcon::On); }

private:
    QIcon mIcon;
};
} // namespace

MudletProxyStyle::MudletProxyStyle()
{
    setObjectName(baseStyle()->objectName());
    watchScreenReaderStatus();
}

MudletProxyStyle::MudletProxyStyle(const QString& style)
: QProxyStyle(QStyleFactory::create(style))
{
    watchScreenReaderStatus();
}

void MudletProxyStyle::watchScreenReaderStatus()
{
#if defined(Q_OS_WIN)
    mScreenReaderRunning = screenReaderFlagSet();
    QCoreApplication::instance()->installNativeEventFilter(this);
#elif defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        qDebug().nospace().noquote() << "MudletProxyStyle::watchScreenReaderStatus() INFO - no D-Bus session bus (" << bus.lastError().message()
                                     << "), so screen readers cannot be detected and Alt-to-menu-bar navigation follows the preference only.";
        return;
    }

    bus.connect(csmA11yService, csmA11yPath, csmPropertiesInterface, qsl("PropertiesChanged"), this, SLOT(slot_a11yStatusChanged(QString, QVariantMap, QStringList)));

    // The accessibility bus can start after Mudlet does, already reporting a screen reader
    auto* busWatcher = new QDBusServiceWatcher(csmA11yService, bus, QDBusServiceWatcher::WatchForRegistration, this);
    connect(busWatcher, &QDBusServiceWatcher::serviceRegistered, this, &MudletProxyStyle::readScreenReaderStatus);
    readScreenReaderStatus();
#endif
}

#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
void MudletProxyStyle::readScreenReaderStatus()
{
    // Asynchronous, so a slow or missing accessibility bus cannot stall startup
    QDBusMessage request = QDBusMessage::createMethodCall(csmA11yService, csmA11yPath, csmPropertiesInterface, qsl("Get"));
    request << csmA11yStatusInterface << csmScreenReaderEnabled;
    auto* watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(request), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher* call) {
        const QDBusPendingReply<QDBusVariant> reply = *call;
        if (reply.isError()) {
            qDebug().nospace().noquote() << "MudletProxyStyle::readScreenReaderStatus() INFO - unable to read the screen reader status from " << csmA11yService << " (" << reply.error().name() << ": "
                                         << reply.error().message() << "), so Alt-to-menu-bar navigation follows the preference only.";
        } else {
            mScreenReaderRunning = reply.value().variant().toBool();
        }
        call->deleteLater();
    });
}
#endif

// Only installed on Windows, where screen readers announce themselves by
// setting SPI_SETSCREENREADER and broadcasting WM_SETTINGCHANGE
bool MudletProxyStyle::nativeEventFilter(const QByteArray& eventType, void* message, qintptr* result)
{
    Q_UNUSED(result)
#if defined(Q_OS_WIN)
    if (eventType == "windows_generic_MSG") {
        const auto* msg = static_cast<const MSG*>(message);
        if (msg->message == WM_SETTINGCHANGE && msg->wParam == SPI_SETSCREENREADER) {
            mScreenReaderRunning = screenReaderFlagSet();
        }
    }
#else
    Q_UNUSED(eventType)
    Q_UNUSED(message)
#endif
    return false;
}

#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
void MudletProxyStyle::slot_a11yStatusChanged(const QString& interfaceName, const QVariantMap& changedProperties, const QStringList& invalidatedProperties)
{
    Q_UNUSED(invalidatedProperties)
    if (interfaceName == csmA11yStatusInterface && changedProperties.contains(csmScreenReaderEnabled)) {
        mScreenReaderRunning = changedProperties.value(csmScreenReaderEnabled).toBool();
    }
}
#endif

int MudletProxyStyle::pixelMetric(PixelMetric metric, const QStyleOption* option, const QWidget* widget) const
{
    // QToolBarLayout has no other way to be told how much room the overflow button's word needs
    if (metric == QStyle::PM_ToolBarExtensionExtent && widget) {
        if (const int extent = widget->property(uiDesign::scmProp_toolBarOverflowExtent).toInt(); extent > 0) {
            return extent;
        }
    }
    return QProxyStyle::pixelMetric(metric, option, widget);
}

int MudletProxyStyle::styleHint(StyleHint styleHint, const QStyleOption* opt, const QWidget* widget, QStyleHintReturn* returnData) const
{
    if (styleHint == QStyle::SH_MenuBar_AltKeyNavigation) {
        // By default a lone Alt tap focuses the menu bar only for screen reader
        // users (Mudlet/Mudlet#6145). Everyone else keeps focus on the command
        // line when an Alt-based keybinding is mistimed (Mudlet/Mudlet#4280)
        switch (smAltKeyNavigation) {
        case enums::MenuBarAltKeyNavigation::Always:
            return 1;
        case enums::MenuBarAltKeyNavigation::Never:
            return 0;
        case enums::MenuBarAltKeyNavigation::WhenScreenReaderRunning:
            break;
        }
        return mScreenReaderRunning ? 1 : 0;
    }
    if (styleHint == QStyle::SH_ItemView_ActivateItemOnSingleClick) {
        return 0;
    }

    return QProxyStyle::styleHint(styleHint, opt, widget, returnData);
}

void MudletProxyStyle::drawControl(ControlElement element, const QStyleOption* option, QPainter* painter, const QWidget* widget) const
{
    if (element == CE_DockWidgetTitle && !baseStyle()->name().compare(QLatin1String("fusion"), Qt::CaseInsensitive)) {
        const QScopedValueRollback measuring(mMeasuringDockTitle, true);
        QProxyStyle::drawControl(element, option, painter, widget);
        return;
    }
    if (element == CE_MenuItem && sinksASwitchedOnIcon(baseStyle())) {
        if (const auto* pItem = qstyleoption_cast<const QStyleOptionMenuItem*>(option); pItem && outlinedSwitchedOn(*pItem, widget)) {
            QStyleOptionMenuItem item(*pItem);
            item.checkType = QStyleOptionMenuItem::NotCheckable;
            item.checked = false;
            item.icon = QIcon(new SwitchedOnPictures(pItem->icon));
            QProxyStyle::drawControl(element, &item, painter, widget);
            return;
        }
    }
    QProxyStyle::drawControl(element, option, painter, widget);
}

void MudletProxyStyle::polish(QWidget* widget)
{
    QProxyStyle::polish(widget);
    if (auto* pList = qobject_cast<QAbstractItemView*>(widget)) {
        trackTheWheelInComboLists(pList);
        return;
    }
    // A toolbar's overflow button picks its chevron only when built; setStyle() re-polishes
    // it, and the application palette is current then while the button's own is not yet
    auto* pButton = qobject_cast<QToolButton*>(widget);
    auto* pToolBar = pButton ? qobject_cast<QToolBar*>(pButton->parentWidget()) : nullptr;
    if (!pToolBar || pButton->objectName() != qsl("qt_toolbar_ext_button")) {
        return;
    }
    // The design's own overflow button draws its own glyph, which a chevron set here would replace
    if (pButton->property(uiDesign::scmProp_toolBarOverflowOwned).toBool()) {
        return;
    }
    QStyleOption option;
    option.initFrom(pButton);
    option.palette = QApplication::palette(pButton);
    const auto chevron = pToolBar->orientation() == Qt::Horizontal ? SP_ToolBarHorizontalExtensionButton : SP_ToolBarVerticalExtensionButton;
    pButton->setIcon(pButton->style()->standardIcon(chevron, &option, pButton));
}

QIcon MudletProxyStyle::standardIcon(StandardPixmap standardIcon, const QStyleOption* option, const QWidget* widget) const
{
    if (!mMeasuringDockTitle || (standardIcon != SP_TitleBarCloseButton && standardIcon != SP_TitleBarNormalButton)) {
        return QProxyStyle::standardIcon(standardIcon, option, widget);
    }
    QIcon& kept = standardIcon == SP_TitleBarCloseButton ? mDockTitleCloseIcon : mDockTitleNormalIcon;
    if (kept.isNull()) {
        kept = QProxyStyle::standardIcon(standardIcon, option, widget);
    }
    return kept;
}
