/***************************************************************************
 *   Copyright (C) 2008-2013 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2014 by Ahmed Charles - acharles@outlook.com            *
 *   Copyright (C) 2016-2018, 2020-2023, 2025-2026 by Stephen Lyons        *
 *                                                        - slysven1@pm.me *
 *   Copyright (C) 2025 by Lecker Kebap - Leris@mudlet.org                 *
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


#include "dlgConnectionProfiles.h"

#include <pugixml.hpp>

#include "GMCPAuthenticator.h"
#include "Host.h"
#include "HostManager.h"
#include "LuaInterface.h"
#include "MudletApp.h"
#include "MudletWebImport.h"
#include "TGameDetails.h"
#include "XMLexport.h"
#include "XMLimport.h"
#include "discord.h"
#include "mudlet.h"
#include "CredentialManager.h"
#include "SecureStringUtils.h"
#include "uiDesign.h"
#include "widgetutils.h"
#include "utils.h"

#include <QRegularExpression>
#include <QDataStream>
#include <QSaveFile>
#include <QScopedValueRollback>
#include <QScrollBar>
#include <QtConcurrentRun>
#include <QtMath>
#include <QtUiTools>
#include <QApplication>
#include <QColorDialog>
#include <QDateTime>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetrics>
#include <QFutureWatcher>
#include <QListView>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QRandomGenerator>
#include <QSettings>
#include <QSignalBlocker>
#include <QStyle>
#include <QTabBar>
#include <QTime>
#include <QTimeZone>
#include <algorithm>
#include <array>
#include <chrono>
#include <functional>

using namespace std::chrono_literals;

static constexpr char scmProp_fieldState[] = "connectionFieldState";

static constexpr int scmProfileChipWidth = 120;
static constexpr int scmProfileChipHeight = 30;

// User pictures are rounded too: a square one beside rounded generated chips reads as another kind of thing.
// Built at the screen's pixel ratio, or the rounded edge and its text come back soft on a HiDPI screen.
static QPixmap roundedChip(const QPixmap& face, const qreal ratio)
{
    QPixmap chip(QSize(scmProfileChipWidth, scmProfileChipHeight) * ratio);
    chip.setDevicePixelRatio(ratio);
    chip.fill(Qt::transparent);

    QPainter painter(&chip);
    painter.setRenderHint(QPainter::Antialiasing);
    QPainterPath corner;
    corner.addRoundedRect(QRectF(0, 0, scmProfileChipWidth, scmProfileChipHeight), uiDesign::scmRadiusChip, uiDesign::scmRadiusChip);
    painter.setClipPath(corner);
    painter.drawPixmap(QRect(0, 0, scmProfileChipWidth, scmProfileChipHeight), face);
    return chip;
}

static QIcon chipIcon(const QPixmap& source, const qreal ratio)
{
    const QPixmap face = source.scaled(QSize(scmProfileChipWidth, scmProfileChipHeight) * ratio, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    return QIcon(roundedChip(face, ratio));
}

ProfileChipDelegate::ProfileChipDelegate(QObject* parent)
: QStyledItemDelegate(parent)
{
    restyle(uiDesign::themeTokens());
}

void ProfileChipDelegate::restyle(const uiDesign::ThemeTokens& tokens)
{
    // Walked to the quiet floor: on the light appearance the platform's accent is a pale
    // selection highlight, which on a white list is no ring at all
    mHaloInk = uiDesign::readableOn(tokens.field, tokens.accent, tokens.text, uiDesign::scmQuietMinimumRatio);
    mChosenInk = uiDesign::readableOn(tokens.field, uiDesign::stateColor(uiDesign::scmStateHue_update, tokens.darkPage), tokens.text, uiDesign::scmQuietMinimumRatio);
}

QColor ProfileChipDelegate::haloInk() const
{
    return mHaloInk;
}

QColor ProfileChipDelegate::chosenInk() const
{
    return mChosenInk;
}

static constexpr int scmChipHaloRoom = ProfileChipDelegate::scmChipHaloGap + ProfileChipDelegate::scmChipHaloWidth;
static constexpr QSize scmChipCellSize{scmProfileChipWidth + 2 * scmChipHaloRoom, scmProfileChipHeight + 2 * scmChipHaloRoom};

// Not the style's decoration rectangle: that lays the picture against the top of a
// taller row, leaving no room under it for the halo
static QRect chipRectIn(const QRect& item)
{
    if (item.width() < scmProfileChipWidth || item.height() < scmProfileChipHeight) {
        return {};
    }
    return QRect(item.left() + (item.width() - scmProfileChipWidth) / 2, item.top() + (item.height() - scmProfileChipHeight) / 2, scmProfileChipWidth, scmProfileChipHeight);
}

QRect ProfileChipDelegate::chipRect(const QListView* pView, const QModelIndex& index) const
{
    if (!pView || !index.isValid()) {
        return {};
    }
    return chipRectIn(pView->visualRect(index));
}

QSize ProfileChipDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const
{
    Q_UNUSED(option)
    // An entry with no icon, such as the self-test one, is invisible, so it takes no width either - not
    // even a style sheet's padding. It keeps a row's height: the list scrolls by its first item's height
    if (index.data(Qt::DecorationRole).value<QIcon>().isNull()) {
        return {0, scmChipCellSize.height()};
    }
    return scmChipCellSize;
}

void ProfileChipDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const
{
    const QRect chip = chipRectIn(option.rect);
    if (chip.isEmpty()) {
        return;
    }

    const bool chosen = option.state & QStyle::State_Selected;

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setBrush(Qt::NoBrush);

    const auto icon = index.data(Qt::DecorationRole).value<QIcon>();
    if (!icon.isNull()) {
        // The typed search clears a non-matching row's enabled flag; the base delegate's
        // greying for that has to be carried over here
        icon.paint(painter, chip, Qt::AlignCenter, (option.state & QStyle::State_Enabled) ? QIcon::Normal : QIcon::Disabled);
    }

    if (chosen || (option.state & QStyle::State_MouseOver)) {
        constexpr qreal standOff = scmChipHaloGap + scmChipHaloWidth / 2.0;
        painter->setPen(QPen(chosen ? mChosenInk : mHaloInk, scmChipHaloWidth));
        painter->drawRoundedRect(QRectF(chip).adjusted(-standOff, -standOff, standOff, standOff), uiDesign::scmRadiusChip + standOff, uiDesign::scmRadiusChip + standOff);
    }

    painter->restore();
}

// Listing what is expected rather than what to watch out for keeps an
// unrecognised file - a stored password, a character name the user typed - on
// the side of asking. ProfileDeletionSafetyTest fails if the connection form
// comes to write anything this does not name:
const QStringList dlgConnectionProfiles::scmConnectionDetailFiles{qsl("url"), qsl("port"), qsl("ssl_tsl"), qsl("description"), qsl("website"), qsl("autologin"), qsl("autoreconnect")};

const QString dlgConnectionProfiles::scmSelfTestProfile = qsl("Mudlet self-test");

std::optional<QColor> getCustomColor(const QString& profileName);

// Resolved textually rather than with QDir::canonicalPath() so that the answer
// does not depend on the folder existing - a predefined game has none until it
// is saved - and so that a symlinked profile folder still resolves.
QString dlgConnectionProfiles::profileFolderPath(const QString& profilesPath, const QString& profile)
{
    // Must precede the parent check below, which QDir::cleanPath() would
    // otherwise satisfy by collapsing "../profiles/Foo" straight back in:
    if (profile.isEmpty() || profile.contains(QLatin1Char('/')) || profile.contains(QLatin1Char('\\'))) {
        return {};
    }

    const QString profilesDir = QDir::cleanPath(profilesPath);
    const QString candidate = QDir::cleanPath(qsl("%1/%2").arg(profilesDir, profile));
    if (candidate == profilesDir || QFileInfo(candidate).path() != profilesDir) {
        return {};
    }
    return candidate;
}

dlgConnectionProfiles::dlgConnectionProfiles(QWidget* parent)
: QDialog(parent)
{
    setupUi(this);

    mDateTimeFormat = utils::dateTimeFormatWithoutZone(mudlet::self()->getUserLocale().dateTimeFormat());
    // Undoes the sizing the .ui pins for 64px bitmaps; done here rather than in the file so
    // its object names and connections stay where the rest of this window expects them
    if (QLayout* pNoticeLayout = notificationArea->layout()) {
        pNoticeLayout->setContentsMargins(uiDesign::scmNoticePaddingHorizontal, uiDesign::scmNoticePaddingVertical, uiDesign::scmNoticePaddingHorizontal, uiDesign::scmNoticePaddingVertical);
        pNoticeLayout->setSpacing(uiDesign::scmNoticeSpacing);
    }
    notificationArea->setMinimumHeight(0);
    // A default-constructed QFont is inherited from the parent, undoing the .ui's 16pt and 8pt
    notificationArea->setFont(QFont());
    notificationAreaMessageBox->setFont(QFont());
    notificationAreaMessageBox->setMargin(0);
    // Auto-fill would paint a square of the palette's window colour over the sheet's rounded corner
    notificationArea->setAutoFillBackground(false);
    for (QLabel* pLabel : {notificationAreaIconLabelWarning, notificationAreaIconLabelError, notificationAreaIconLabelInformation, notificationAreaMessageBox}) {
        pLabel->setAutoFillBackground(false);
    }
    // Under the details the notices mostly explain, where one coming or going only shortens the Information box.
    // Under the games list it moved the game under the pointer between the two clicks of a double-click.
    uiDesign::removeFromLayoutTree(verticalLayout_3, notificationArea);
    verticalLayout->addWidget(notificationArea);

    // selection mode is important. if this is not set the selection behaviour is
    // undefined. this is an undocumented qt bug, as it only shows on certain OS
    // and certain architectures.

    listWidget_profiles->setSelectionMode(QAbstractItemView::SingleSelection);
    mpProfileChipDelegate = new ProfileChipDelegate(listWidget_profiles);
    listWidget_profiles->setItemDelegate(mpProfileChipDelegate);
    // Hover events reach only a widget that asks for them, and this viewport has neither
    // WA_Hover nor mouse tracking: without this the delegate never sees State_MouseOver
    listWidget_profiles->viewport()->setAttribute(Qt::WA_Hover, true);
    listWidget_profiles->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(listWidget_profiles, &QWidget::customContextMenuRequested, this, &dlgConnectionProfiles::slot_profileContextMenu);

    mpTabBar = new QTabBar(this);
    // QTabWidget gives this dialog a second QTabBar, so this one needs a name
    mpTabBar->setObjectName(qsl("gamesTabBar"));
    //: Tab showing only the games the user already has profiles for
    mpTabBar->insertTab(scmMyGamesTab, tr("My games"));
    //: Tab showing every game Mudlet has a built-in profile for
    mpTabBar->insertTab(scmAllGamesTab, tr("All games"));
    mpTabBar->setAccessibleName(tr("games shown"));
    mpTabBar->setAccessibleDescription(tr("Switch between showing only your own games and all of the games Mudlet knows about."));
    // Before prepareTabStrip(), so a script's sheet that takes the tabs finds them packed as they were before the design
    mpTabBar->setExpanding(false);
    uiDesign::prepareTabStrip(mpTabBar);
    uiDesign::prepareTabStrip(tabWidget_connectionInfo->tabBar());
    verticalLayout_gamesList->insertWidget(0, mpTabBar);
    // Or the list's own frame lies against the hairline and the two read as one thick line
    verticalLayout_gamesList->insertSpacing(1, uiDesign::scmTabPaneInset);
    setTabOrder(mpTabBar, listWidget_profiles);
    // setTabOrder() drops the games list from the head of the focus chain; without this the name
    // field opens focused, where typing a game's name renames a profile instead of picking that game
    listWidget_profiles->setFocus();

    //: Shown in the connection dialog for the Mudlet Tutorial in place of the server address, port and sign-in fields, as the tutorial's game runs inside Mudlet itself
    mpTutorialBuiltInLabel = new QLabel(tr("Built into Mudlet - no internet needed"), tab_connection_info);
    mpTutorialBuiltInLabel->setObjectName(qsl("tutorialBuiltInLabel"));
    mpTutorialBuiltInLabel->hide();
    gridLayout->addWidget(mpTutorialBuiltInLabel, 1, 1, 1, 2);

    if (!mudlet::self()->mOnlyShownPredefinedProfiles.isEmpty()) {
        // dedicated single-game builds only ever show their own game(s), so
        // there is nothing to switch between
        mpTabBar->hide();
    } else {
        auto& settings = *MudletApp::getQSettings();
        int initialTab = scmMyGamesTab;
        if (settings.contains(qsl("connectionDialogActiveTab"))) {
            initialTab = settings.value(qsl("connectionDialogActiveTab")).toInt() == scmAllGamesTab ? scmAllGamesTab : scmMyGamesTab;
        } else if (settings.value(qsl("showOnlyMyProfiles"), false).toBool()) {
            // migrate the retired "Show my profiles only" context menu filter,
            // which the "My games" tab replaces
            initialTab = scmMyGamesTab;
            settings.setValue(qsl("connectionDialogActiveTab"), initialTab);
        } else if (QDir(MudletApp::getMudletPath(enums::profilesPath)).entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty()) {
            // a newcomer has no profiles yet, so show them the catalog
            initialTab = scmAllGamesTab;
        }
        // the retired filter's setting is dropped even when it was false, so it
        // cannot resurface should connectionDialogActiveTab ever go missing
        settings.remove(qsl("showOnlyMyProfiles"));
        mpTabBar->setCurrentIndex(initialTab);
    }
    // connected only after the initial tab is set, so that setting it is not
    // mistaken for the user switching tabs
    connect(mpTabBar, &QTabBar::currentChanged, this, &dlgConnectionProfiles::slot_activeTabChanged);

    QAbstractButton* abort = dialog_buttonbox->button(QDialogButtonBox::Cancel);
    connect_button = dialog_buttonbox->addButton(tr("Connect"), QDialogButtonBox::AcceptRole);
    connect_button->setObjectName(qsl("connectButton"));
    connect_button->setAccessibleDescription(btn_connOrLoad_disabled_accessDesc);
    offline_button = dialog_buttonbox->addButton(tr("Offline"), QDialogButtonBox::AcceptRole);
    offline_button->setObjectName(qsl("offlineButton"));
    offline_button->setAccessibleDescription(btn_connOrLoad_disabled_accessDesc);

    //: Button shown on first launch to skip the tutorial and show the full games list
    mpSkipToGamesButton = new QPushButton(tr("Skip - show me the games list"), this);
    mpSkipToGamesButton->setObjectName(qsl("skipToGamesButton"));
    mpSkipToGamesButton->hide();
    horizontalLayout_3->insertWidget(0, mpSkipToGamesButton);

    connect(mpSkipToGamesButton, &QPushButton::clicked, this, &dlgConnectionProfiles::slot_skipToGamesList);

    //: Main button on the first-launch welcome screen, which connects to the built-in tutorial game
    mpStartTutorialButton = dialog_buttonbox->addButton(tr("Start Tutorial"), QDialogButtonBox::AcceptRole);
    mpStartTutorialButton->setObjectName(qsl("startTutorialButton"));
    //: Screen reader description of the Start Tutorial button on the first-launch welcome screen
    mpStartTutorialButton->setAccessibleDescription(tr("Play a short guided adventure that teaches you how to use Mudlet"));
    mpStartTutorialButton->setProperty(uiDesign::scmProp_primaryButton, true);
    mpStartTutorialButton->hide();
    connect(mpStartTutorialButton, &QPushButton::clicked, this, &dlgConnectionProfiles::slot_startTutorial);
    mProfilesWindowTitle = windowTitle();

    // Pressing Enter in the connection form must always mean "Connect". The
    // tutorial invitation hides the Connect button on first show, which stops
    // Qt's automatic default-button tracking from ever settling on it - Enter
    // would then activate the first autoDefault button in the dialog, which
    // happens to be Remove, silently deleting the profile being created:
    remove_profile_button->setAutoDefault(false);
    connect_button->setDefault(true);

    // Test and set if needed mudlet::mIsIconShownOnDialogButtonBoxes - if there
    // is already a Qt provided icon on a predefined button, this is probably
    // the first and best place to test this as the "Cancel" button is a built-
    // in dialog button which will have an icon if the current system style
    // settings suggest it:
    mudlet::self()->mShowIconsOnDialogs = !abort->icon().isNull();

    //: Welcome message shown on first launch, focused on starting the tutorial.
    auto Welcome_text_template = tr("<p><center><img src=\"tutorialIcon\"/></center></p>"
                                    "<p><center><big><b>Welcome to Mudlet!</b></big></center></p>"
                                    "<p><center>Play a short guided adventure to learn<br>"
                                    "how to navigate in games, use triggers, aliases, and scripting.</center></p>"
                                    "<p><center><a href=\"mudlet-tutorial\">Start Tutorial</a></center></p>"
                                    "<p align=\"right\"><span style=\" font-family:'Sans';\">The Mudlet Team </span>"
                                    "<img src=\":/icons/mudlet_main_16px.png\"/></p>");

    QPixmap tutorialIcon(qsl(":/icons/mudlet-tutorial.png"));
    tutorialIcon = tutorialIcon.scaled(160, 40, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    mpWelcomeDocument = new QTextDocument(this);
    mpWelcomeDocument->addResource(QTextDocument::ImageResource, QUrl(qsl("tutorialIcon")), tutorialIcon);
    mpInvitationDocument = new QTextDocument(this);
    mpInvitationDocument->addResource(QTextDocument::ImageResource, QUrl(qsl("tutorialIcon")), tutorialIcon);

    mpCopyProfile = new QAction(tr("Copy"), this);
    mpCopyProfile->setObjectName(qsl("copyProfile"));
    auto copyProfileSettings = new QAction(tr("Copy settings only"), this);
    copyProfileSettings->setObjectName(qsl("copyProfileSettingsOnly"));

    copy_profile_toolbutton->addAction(mpCopyProfile);
    copy_profile_toolbutton->addAction(copyProfileSettings);
    copy_profile_toolbutton->setDefaultAction(mpCopyProfile);
    // Owned, because the menu QToolButton builds from its actions on each press is out of the
    // style pass's reach. The actions stay on the button for the accessible names below.
    auto* pMenu_copyProfile = new QMenu(copy_profile_toolbutton);
    pMenu_copyProfile->setObjectName(qsl("connectionCopyMenu"));
    pMenu_copyProfile->addAction(mpCopyProfile);
    pMenu_copyProfile->addAction(copyProfileSettings);
    copy_profile_toolbutton->setMenu(pMenu_copyProfile);
    copy_profile_toolbutton->setProperty(uiDesign::scmProp_menuButton, true);

    //: Default action of the split button that adds a profile: makes a new, empty one
    auto newProfile = new QAction(tr("New"), this);
    newProfile->setObjectName(qsl("newProfile"));
    //: Tooltip of the split button that adds a profile; the arrow is the half of the button that opens its menu
    newProfile->setToolTip(utils::richText(tr("Add a new profile. Use the arrow beside it to import profiles from a .zip file instead.")));
    //: Second action of the split button that adds a profile: adds profiles from a .zip file
    mpImportProfiles = new QAction(tr("Import from file..."), this);
    mpImportProfiles->setObjectName(qsl("importProfiles"));
    //: Tooltip of the menu entry that adds profiles from a .zip file
    mpImportProfiles->setToolTip(utils::richText(tr("Add profiles from a .zip exported by Mudlet on another computer, Mudlet Web or Mudlet for Android. "
                                                    "You can also drop the file on this window.")));
    new_profile_button->addAction(newProfile);
    new_profile_button->addAction(mpImportProfiles);
    new_profile_button->setDefaultAction(newProfile);
    // Owned for the same reason as the Copy menu
    auto* pMenu_newProfile = new QMenu(new_profile_button);
    pMenu_newProfile->setObjectName(qsl("connectionNewMenu"));
    pMenu_newProfile->setToolTipsVisible(true);
    pMenu_newProfile->addAction(newProfile);
    pMenu_newProfile->addAction(mpImportProfiles);
    new_profile_button->setMenu(pMenu_newProfile);
    new_profile_button->setProperty(uiDesign::scmProp_menuButton, true);

    auto objectList = mpCopyProfile->associatedObjects();
    QList<QWidget*> widgetList;
    for (const auto pObjectItem : std::as_const(objectList)) {
        auto pWidgetItem = qobject_cast<QWidget*>(pObjectItem);
        if (pWidgetItem) {
            widgetList << pWidgetItem;
        }
    }

    Q_ASSERT_X(!widgetList.isEmpty(), "dlgConnectionProfiles::dlgConnectionProfiles(...)", "A QWidget for mpCopyProfile QAction not found.");
    widgetList.first()->setAccessibleName(tr("copy profile"));
    widgetList.first()->setAccessibleDescription(tr("copy the entire profile to a new one that will require a different new name."));

    objectList = copyProfileSettings->associatedObjects();
    widgetList.clear();
    for (const auto pObjectItem : std::as_const(objectList)) {
        auto pWidgetItem = qobject_cast<QWidget*>(pObjectItem);
        if (pWidgetItem) {
            widgetList << pWidgetItem;
        }
    }

    Q_ASSERT_X(!widgetList.isEmpty(), "dlgConnectionProfiles::dlgConnectionProfiles(...)", "A QWidget for copyProfileSettings QAction not found.");
    widgetList.first()->setAccessibleName(tr("copy profile settings"));
    widgetList.first()->setAccessibleDescription(tr("copy the settings and some other parts of the profile to a new one that will require a different new name."));

    if (mudlet::self()->mShowIconsOnDialogs) {
        // As we are repurposing the cancel to be a close button we do want to
        // change it anyhow:
        abort->setIcon(QIcon::fromTheme(qsl("dialog-close"), QIcon(qsl(":/icons/dialog-close.png"))));

        const QIcon icon_new(QIcon::fromTheme(qsl("document-new"), QIcon(qsl(":/icons/document-new.png"))));
        const QIcon icon_connect(QIcon::fromTheme(qsl("dialog-ok-apply"), QIcon(qsl(":/icons/preferences-web-browser-cache.png"))));

        connect_button->setIcon(icon_connect);
        newProfile->setIcon(icon_new);
        new_profile_button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        mpImportProfiles->setIcon(QIcon::fromTheme(qsl("document-import"), QIcon(qsl(":/icons/import.png"))));
        remove_profile_button->setIcon(QIcon::fromTheme(qsl("edit-delete"), QIcon(qsl(":/icons/edit-delete.png"))));

        copy_profile_toolbutton->setIcon(QIcon::fromTheme(qsl("edit-copy"), QIcon(qsl(":/icons/edit-copy.png"))));
        copy_profile_toolbutton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        mpCopyProfile->setIcon(QIcon::fromTheme(qsl("edit-copy"), QIcon(qsl(":/icons/edit-copy.png"))));
    }

    const QString welcomeHtml = qsl("<html><head/><body>%1</body></html>").arg(Welcome_text_template);
    mpWelcomeDocument->setHtml(welcomeHtml);
    // Matched on the markup, which translations keep, so their wording of the link does not matter
    static const QRegularExpression tutorialLinkParagraph(qsl(R"(<p><center><a href="mudlet-tutorial">.*?</a></center></p>)"));
    mpInvitationDocument->setHtml(QString(welcomeHtml).remove(tutorialLinkParagraph));
    welcome_message->setDocument(mpWelcomeDocument);
    welcome_message->setOpenLinks(false);
    welcome_message->setOpenExternalLinks(false);

    connect(welcome_message, &QTextBrowser::anchorClicked, this, [this](const QUrl& link) {
        if (link.toString() == qsl("mudlet-tutorial")) {
            slot_startTutorial();
        }
    });

    mpAction_revealPassword = new QAction(this);
    mpAction_revealPassword->setCheckable(true);
    mpAction_revealPassword->setObjectName(qsl("mpAction_revealPassword"));
    slot_togglePasswordVisibility(false);

    character_password_entry->addAction(mpAction_revealPassword, QLineEdit::TrailingPosition);
    if (MudletApp::storingPasswordsSecurely()) {
        character_password_entry->setToolTip(utils::richText(tr("The character's password, stored securely in the computer's credential manager")));
    } else {
        character_password_entry->setToolTip(utils::richText(tr("The character's password. Note that the password is not encrypted in storage")));
    }

    connect(mpAction_revealPassword, &QAction::triggered, this, &dlgConnectionProfiles::slot_togglePasswordVisibility);
    connect(offline_button, &QAbstractButton::clicked, this, &dlgConnectionProfiles::slot_load);
    connect(connect_button, &QAbstractButton::clicked, this, &dlgConnectionProfiles::accept);
    connect(abort, &QAbstractButton::clicked, this, &dlgConnectionProfiles::slot_cancel);
    // The action rather than the button's clicked(), which fires as well and would add two
    connect(newProfile, &QAction::triggered, this, &dlgConnectionProfiles::slot_addProfile);
    connect(mpCopyProfile, &QAction::triggered, this, &dlgConnectionProfiles::slot_copyProfile);
    connect(copyProfileSettings, &QAction::triggered, this, &dlgConnectionProfiles::slot_copyOnlySettingsOfProfile);
    connect(mpImportProfiles, &QAction::triggered, this, &dlgConnectionProfiles::slot_importProfiles);
    setAcceptDrops(true);
    connect(remove_profile_button, &QAbstractButton::clicked, this, &dlgConnectionProfiles::slot_deleteProfile);
    connect(profile_name_entry, &QLineEdit::textChanged, this, &dlgConnectionProfiles::slot_updateName);
    connect(profile_name_entry, &QLineEdit::editingFinished, this, &dlgConnectionProfiles::slot_saveName);
    connect(host_name_entry, &QLineEdit::textChanged, this, &dlgConnectionProfiles::slot_updateUrl);
    connect(port_entry, &QLineEdit::textChanged, this, &dlgConnectionProfiles::slot_updatePort);
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
    connect(port_ssl_tsl, &QCheckBox::checkStateChanged, this, &dlgConnectionProfiles::slot_updateSslTslPort);
    connect(autologin_checkBox, &QCheckBox::checkStateChanged, this, &dlgConnectionProfiles::slot_updateAutoConnect);
    connect(auto_reconnect, &QCheckBox::checkStateChanged, this, &dlgConnectionProfiles::slot_updateAutoReconnect);
#else
    connect(port_ssl_tsl, &QCheckBox::stateChanged, this, &dlgConnectionProfiles::slot_updateSslTslPort);
    connect(autologin_checkBox, &QCheckBox::stateChanged, this, &dlgConnectionProfiles::slot_updateAutoConnect);
    connect(auto_reconnect, &QCheckBox::stateChanged, this, &dlgConnectionProfiles::slot_updateAutoReconnect);
#endif
    connect(login_entry, &QLineEdit::textEdited, this, &dlgConnectionProfiles::slot_updateLogin);
    // Use textChanged with timer debouncing to avoid saving on every keystroke
    connect(character_password_entry, &QLineEdit::textChanged, this, &dlgConnectionProfiles::slot_passwordTextChanged);

    // Refresh the current profile's password field after a migration; this
    // is not the user picking a game so keep the welcome message up
    const auto refreshAfterPasswordMigration = [this]() {
        mProgrammaticProfileSelection = true;
        slot_itemClicked(listWidget_profiles->currentItem());
        mProgrammaticProfileSelection = false;
    };
    connect(mudlet::self(), &mudlet::signal_passwordsMigratedToSecure, this, refreshAfterPasswordMigration);
    connect(mudlet::self(), &mudlet::signal_passwordsMigratedToProfiles, this, refreshAfterPasswordMigration);
    connect(mudlet::self(), &mudlet::signal_characterPasswordsMigrated, this, refreshAfterPasswordMigration);

    connect(mud_description_textedit, &QPlainTextEdit::textChanged, this, &dlgConnectionProfiles::slot_updateDescription);
    connect(listWidget_profiles, &QListWidget::currentItemChanged, this, &dlgConnectionProfiles::slot_itemClicked);
    // clicking the item that is already current (a profile gets pre-selected
    // before the dialog is shown) does not change the current item, so it
    // still needs to reveal the connection details on a fresh install
    connect(listWidget_profiles, &QListWidget::itemClicked, this, &dlgConnectionProfiles::revealConnectionDetails);
    connect(listWidget_profiles, &QListWidget::itemDoubleClicked, this, &dlgConnectionProfiles::accept);

    // website_entry atm is only a label
    //connect(website_entry, SIGNAL(textEdited(const QString)), this, SLOT(slot_updateWebsite(const QString)));

    clearNotificationArea();

#if !defined(QT_NO_SSL)
    if (QSslSocket::supportsSsl()) {
        port_ssl_tsl->setEnabled(true);
    } else {
#endif
        port_ssl_tsl->setEnabled(false);
#if !defined(QT_NO_SSL)
    }
#endif

    listWidget_profiles->setViewMode(QListView::IconMode);

    btn_load_enabled_accessDesc = tr("Click to load but not connect the selected profile.");
    btn_connect_enabled_accessDesc = tr("Click to load and connect the selected profile.");
    btn_connOrLoad_disabled_accessDesc = tr("Need to have a valid profile name, game server address and port before this button can be enabled.");
    item_profile_accessName = tr("Game name: %1");
    //: Some text to speech engines will spell out initials like MUD so stick to lower case if that is a better option
    item_profile_accessDesc = tr("Button to select a mud game to play, double-click it to connect and start playing it.");

    // Set up some initial black/white/greys:
    // theme-fixed: the fills a generated profile icon can take - values the user picks between, not chrome
    mCustomIconColors = {{QColor(0, 0, 0)}, {QColor(63, 63, 63)}, {QColor(128, 128, 128)}, {QColor(192, 192, 192)}, {QColor(255, 255, 255)}};

    // Add some color ones with evenly spaced hue
    for (quint16 i = 0; i < 360; i += 24) {
        mCustomIconColors.append(QColor::fromHsv(i, 255, 255));
        mCustomIconColors.append(QColor::fromHsv(i, 192, 255));
        mCustomIconColors.append(QColor::fromHsv(i, 128, 255));
    }

    mSearchTextTimer.setInterval(1s);
    mSearchTextTimer.setSingleShot(true);
    QCoreApplication::instance()->installEventFilter(this);
    connect(&mSearchTextTimer, &QTimer::timeout, this, &dlgConnectionProfiles::clearProfileSearch);

    profile_history->view()->setTextElideMode(Qt::ElideNone);

    applyConnectionShellStyle();
    connect(mudlet::self(), &mudlet::signal_appearanceChanged, this, &dlgConnectionProfiles::slot_applyAppearance);
    uiDesign::restyleOnInputHeightChange({tab_connection_info, tab_options, informationArea, profileAdminArea, widget_bottom}, this, [this]() {
        applyConnectionShellStyle();
    });
}

void dlgConnectionProfiles::slot_applyAppearance()
{
    applyConnectionShellStyle();
}

// Sheets go on the pages, the button containers and the two tab strips, never the dialog, whose stylesheet
// a profile's Lua one is assigned to on every show
void dlgConnectionProfiles::applyConnectionShellStyle()
{
    const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
    const QColor errorColour = uiDesign::errorInk(tokens);

    const bool designedTabs = uiDesign::prepareTabStrip(mpTabBar);
    uiDesign::prepareTabStrip(tabWidget_connectionInfo->tabBar());
    // On the bar itself: a sheet on widget_topLeft would reach the games list, which draws its own selection
    mpTabBar->setStyleSheet(designedTabs ? uiDesign::tabBarStyleSheet(qsl("QWidget#widget_topLeft"), tokens, uiDesign::scmTabPaneInset, mpTabBar->layoutDirection()) : QString());
    // No inset: the strip's first word and the form under it start on the tab widget's own edge, the line the
    // information box below them stands on
    tabWidget_connectionInfo->setStyleSheet(designedTabs ? uiDesign::tabBarStyleSheet(qsl("QTabWidget#tabWidget_connectionInfo"), tokens, 0, tabWidget_connectionInfo->layoutDirection()) : QString());
    for (QWidget* pPage : {tab_connection_info, tab_options}) {
        QLayout* pForm = pPage->layout();
        if (!pForm) {
            continue;
        }
        if (designedTabs) {
            QStyle* pStyle = pPage->style();
            pForm->setContentsMargins(0, pStyle->pixelMetric(QStyle::PM_LayoutTopMargin, nullptr, pPage), 0, pStyle->pixelMetric(QStyle::PM_LayoutBottomMargin, nullptr, pPage));
        } else {
            // The pane a script's sheet leaves is Qt's framed one, which the labels stand clear of
            pForm->unsetContentsMargins();
        }
    }

    // Unscoped: the page the sheet is set on is the scope
    const auto sheetOn = [&tokens, &errorColour](const QWidget* pPage) {
        return uiDesign::inputStyleSheet(tokens, uiDesign::inputContentHeight(pPage))
               + uiDesign::choiceStyleSheet(tokens)
               // Labels are chrome; typed values keep the full ink inputStyleSheet() writes
               + qsl("QLabel, QCheckBox { color: %1; }"
                     "QLabel:disabled, QCheckBox:disabled { color: %2; }")
                         .arg(tokens.mutedText.name(), tokens.disabledText.name())
               // After the shared rules to win the specificity tie with QLineEdit:focus, as a full border
               // shorthand and with the field's own padding: border-color alone keeps the focus frame's width
               // and style, and the focus frame's narrower padding would move the words
               + qsl("QLineEdit[%1=\"error\"] { border: %2px solid %3; background-color: %4; padding: %5px %6px; }")
                         .arg(QString::fromLatin1(scmProp_fieldState),
                              QString::number(uiDesign::scmInputBorderWidth),
                              errorColour.name(),
                              uiDesign::blend(tokens.field, errorColour, uiDesign::scmSoftWashStrength).name(),
                              QString::number(uiDesign::scmInputPaddingVertical),
                              QString::number(uiDesign::scmInputPaddingHorizontal))
               + qsl("QLineEdit:read-only { background-color: %1; border: %2px solid %3; padding: %4px %5px; }")
                         .arg(uiDesign::disabledFieldColour(tokens).name(),
                              QString::number(uiDesign::scmInputBorderWidth),
                              uiDesign::disabledBorderColour(tokens).name(),
                              QString::number(uiDesign::scmInputPaddingVertical),
                              QString::number(uiDesign::scmInputPaddingHorizontal));
    };

    tab_connection_info->setStyleSheet(sheetOn(tab_connection_info));
    tab_options->setStyleSheet(sheetOn(tab_options));

    // The title is chrome like the form's labels. The website links below it keep their link colour
    informationArea->setStyleSheet(uiDesign::inputStyleSheet(tokens, uiDesign::inputContentHeight(informationArea), qsl("#informationArea"))
                                   + uiDesign::scrollBarStyleSheet(qsl("#informationArea QPlainTextEdit"), tokens, tokens.field)
                                   + qsl("QLabel#label_information { color: %1; }").arg(tokens.mutedText.name()));

    // The Copy and New menus are parented under this row, so the row's sheet reaches them
    profileAdminArea->setStyleSheet(uiDesign::buttonStyleSheet(tokens, uiDesign::inputContentHeight(profileAdminArea)) + uiDesign::menuStyleSheet(tokens));
    // Marked by weight alone: an accent fill beside two plain buttons reads as a button held down
    widget_bottom->setStyleSheet(uiDesign::buttonStyleSheet(tokens, uiDesign::inputContentHeight(widget_bottom)) + qsl("QPushButton#connectButton { font-weight: 600; }"));
    uiDesign::letPopupsTakeTheFieldsCorner(profileAdminArea);

    uiDesign::keepClickFocusOffControls(tabWidget_connectionInfo);
    uiDesign::letPopupsTakeTheFieldsCorner(tabWidget_connectionInfo);
    uiDesign::lineUpNumberBoxesWithFields(tabWidget_connectionInfo);
    uiDesign::keepClickFocusOffControls(profileAdminArea);
    uiDesign::keepClickFocusOffControls(widget_bottom);

    // Painted rather than a sheet, so a new appearance reaches the halo only through here
    if (mpProfileChipDelegate) {
        mpProfileChipDelegate->restyle(tokens);
        listWidget_profiles->viewport()->update();
    }

    notificationArea->setStyleSheet(uiDesign::noticeStyleSheet(qsl("QFrame#notificationArea"), tokens));
    // On the label, not left to the rule above: the hidden area is polished only when a notice
    // shows, which writes the application's ink into the label's palette; the label's own sheet survives
    notificationAreaMessageBox->setStyleSheet(qsl("color: %1;").arg(tokens.mutedText.name()));
    uiDesign::applyNoticeGlyph(notificationAreaIconLabelInformation, uiDesign::NoticeKind::Information, tokens);
    uiDesign::applyNoticeGlyph(notificationAreaIconLabelWarning, uiDesign::NoticeKind::Warning, tokens);
    uiDesign::applyNoticeGlyph(notificationAreaIconLabelError, uiDesign::NoticeKind::Error, tokens);

    resolveTabFonts();

    // Measured: the .ui's 40-50px suits only the 9pt font it pins; one digit of slack for the cursor.
    const QFontMetrics fm(port_entry->font());
    port_entry->setFixedWidth(fm.horizontalAdvance(qsl("65535")) + 2 * (uiDesign::scmInputPaddingHorizontal + uiDesign::scmInputBorderWidth) + fm.horizontalAdvance(QLatin1Char('0')));
}

// Under a sheet, a widget with a class font (a label or checkbox on macOS) resolves against that font
// at polish, not its parent's; one page is polished before its sheet is set and the other after.
void dlgConnectionProfiles::resolveTabFonts()
{
    tabWidget_connectionInfo->ensurePolished();
    // From the tab widget rather than the pages: it carries the strip's sheet, which no font crosses otherwise
    uiDesign::resolveFontsUnderStyleSheets(tabWidget_connectionInfo);
}

// A widget under a sheet takes the application's face from its own font change event, so the tabs
// are resolved again, queued, once that round is over
bool dlgConnectionProfiles::event(QEvent* event)
{
    if (event->type() == QEvent::ApplicationFontChange || event->type() == QEvent::FontChange) {
        QMetaObject::invokeMethod(this, &dlgConnectionProfiles::resolveTabFonts, Qt::QueuedConnection);
        // The invitation's text is held to the height it measured at the old font
        if (widget_topLeft->isHidden() && !welcome_message->isHidden()) {
            QMetaObject::invokeMethod(this, &dlgConnectionProfiles::fitWelcomeMessageToContents, Qt::QueuedConnection);
        }
    }
    if (event->type() == QEvent::StyleChange) {
        // A script's sheet comes or goes with one, on the application or on this dialog
        if (uiDesign::tabStripOutOfDate(mpTabBar)) {
            applyConnectionShellStyle();
        }
        QMetaObject::invokeMethod(this, &dlgConnectionProfiles::fitGamesListToItsColumns, Qt::QueuedConnection);
    }
    return QDialog::event(event);
}

// validateProfile() runs on every keystroke, and a re-polish rebuilds the style even when nothing changed
void dlgConnectionProfiles::setFieldState(QLineEdit* pField, const QString& state)
{
    if (pField->property(scmProp_fieldState).toString() == state) {
        return;
    }
    pField->setProperty(scmProp_fieldState, state.isEmpty() ? QVariant() : QVariant(state));
    uiDesign::repolish(pField);
    // the polish under the page's sheet hands the field the application's face
    uiDesign::resolveFontsUnderStyleSheets(pField);
}

dlgConnectionProfiles::~dlgConnectionProfiles()
{
    // ~QDialog hides the dialog once this destructor is done, and the profile
    // name field reacts to losing the focus by emitting editingFinished() into
    // slot_saveName() when this object is no longer a valid receiver (#9574)
    widgetutils::disconnectChildSignals(this);

    if (mPasswordSaveTimer) {
        mPasswordSaveTimer->stop();
    }
    mPendingPasswordSaveProfile.clear();

    // Clear any pending operation flags
    mKeychainOperationProfile.clear();
    mPendingProfileLoad.clear();

    // Check if QCoreApplication is still valid during shutdown
    if (QCoreApplication::instance()) {
        QCoreApplication::instance()->removeEventFilter(this);
    }
}

// Restores the widgets that the first-launch tutorial invitation hides, so
// every path out of the invitation (Skip button, New profile) leaves the
// dialog in its regular state - bar the keyboard focus, which hiding those
// widgets scatters and each caller has to claim for itself:
void dlgConnectionProfiles::dismissTutorialInvitation()
{
    mTutorialDismissed = true;
    if (!widget_topLeft->isHidden()) {
        // the invitation is not up, so there is nothing to restore - and the
        // resize below would make the dialog jump in size for no reason
        return;
    }
    widget_topLeft->show();
    welcome_message->hide();
    tabWidget_connectionInfo->show();
    informationArea->show();
    mpSkipToGamesButton->hide();
    mpStartTutorialButton->hide();
    connect_button->show();
    offline_button->show();
    // Start Tutorial took the default from Connect while the invitation was up
    connect_button->setDefault(true);
    setWindowTitle(mProfilesWindowTitle);
    // The text can come back beside an empty "My games" list, where its link is the way to the tutorial
    welcome_message->setDocument(mpWelcomeDocument);
    welcome_message->setMaximumHeight(QWIDGETSIZE_MAX);
    // The invitation shrank the dialog to fit its short message; size the
    // restored full interface from its own layout instead:
    resize(sizeHint().expandedTo(minimumSize()));
}

void dlgConnectionProfiles::slot_skipToGamesList()
{
    dismissTutorialInvitation();
    const auto items = findData(*listWidget_profiles, qsl("Mudlet Tutorial"), csmNameRole);
    if (!items.isEmpty()) {
        listWidget_profiles->setCurrentItem(items.first());
    }
    // Hiding the invitation passed the focus down the chain to the name field
    listWidget_profiles->setFocus();
}

void dlgConnectionProfiles::slot_startTutorial()
{
    mTutorialDismissed = true;
    profile_name_entry->setText(qsl("Mudlet Tutorial"));
    host_name_entry->setText(qsl("localhost"));
    port_entry->setText(qsl("0"));
    validName = true;
    validUrl = true;
    validPort = true;
    loadProfile(true);
}

// the dialog can be accepted by pressing Enter on an qlineedit; this is a safeguard against it
// accepting invalid data
void dlgConnectionProfiles::accept()
{
    if (validName && validUrl && validPort) {
        // Hiding the dialog is left to ensurePasswordLoadedThenConnect(): a load that has to wait
        // for the keychain keeps it on screen instead
        ensurePasswordLoadedThenConnect(true);
    }
}

void dlgConnectionProfiles::slot_load()
{
    ensurePasswordLoadedThenConnect(false);
}

void dlgConnectionProfiles::ensurePasswordLoadedThenConnect(bool alsoConnect)
{
    if (mProfileLoadStarted) {
        return;
    }

    const QString profile_name = profile_name_entry->text().trimmed();

    if (profile_name.isEmpty()) {
        QDialog::accept();
        return;
    }

    // Check if we have any pending keychain operations for this profile
    if (hasPendingKeychainOperation(profile_name)) {
        // Queue the profile loading until keychain completes
        mPendingConnect = alsoConnect;
        mPendingProfileLoad = profile_name;
        // That read can be sitting behind a system prompt for as long as the user takes to
        // answer it: a hidden dialog would leave nothing on screen to explain the wait
        showKeychainWait();
        return; // Will be handled by keychain callback
    }

    // No pending keychain operations, proceed immediately
    hideAndLoadProfile(alsoConnect);
}

void dlgConnectionProfiles::hideAndLoadProfile(bool alsoConnect)
{
    mProfileLoadStarted = true;
    setVisible(false);
    // This is needed to make the above take effect as fast as possible - the profile load below
    // is synchronous, so without this the hidden dialog is still on screen throughout it:
    qApp->processEvents();

    loadProfile(alsoConnect);
    QDialog::accept();
}

void dlgConnectionProfiles::showKeychainWait()
{
    mKeychainWaitShown = true;
    connect_button->setEnabled(false);
    offline_button->setEnabled(false);
    // Picking another profile now would leave the queued load pointing at the profile that was left
    // behind.
    // A disabled list gets no key events either, so the type-to-search stops with it.
    listWidget_profiles->setEnabled(false);
    // so is switching the games tab, which picks a profile of its own when the new tab lacks this one
    mpTabBar->setEnabled(false);
    // An edit would run validateProfile(), which hands Connect and Offline back and clears the
    // notice below, and what the queued load reads from these fields is what they held at Connect
    tabWidget_connectionInfo->setEnabled(false);
    profileAdminArea->setEnabled(false);
    //: Shown in the connection dialog while the profile's password is being fetched from the system keychain
    showNotification(tr("Waiting for the keychain..."), notificationAreaIconLabelInformation);
}

void dlgConnectionProfiles::clearKeychainWait()
{
    if (!mKeychainWaitShown) {
        return;
    }

    mKeychainWaitShown = false;
    clearNotificationArea();
    // the wait only ever took away buttons that a profile passing validation had enabled
    const bool profileIsUsable = validName && validUrl && validPort;
    connect_button->setEnabled(profileIsUsable);
    offline_button->setEnabled(profileIsUsable);
    listWidget_profiles->setEnabled(true);
    mpTabBar->setEnabled(true);
    tabWidget_connectionInfo->setEnabled(true);
    profileAdminArea->setEnabled(true);
}

bool dlgConnectionProfiles::completePendingProfileLoad(const QString& profileName)
{
    if (mPendingProfileLoad.isEmpty() || mPendingProfileLoad != profileName) {
        return false;
    }

    qDebug() << "dlgConnectionProfiles: Password load completed, proceeding with pending connection for" << profileName;

    const bool shouldConnect = mPendingConnect;
    // cleared before the load, as the processEvents() below can deliver the answer of another
    // read, which must not find it still queued and run it a second time
    mPendingProfileLoad.clear();
    mPendingConnect = false;

    // the dialog stayed up while the keychain was busy, so this is where the wait ends and the
    // dialog goes away
    clearKeychainWait();
    hideAndLoadProfile(shouldConnect);
    return true;
}

// Nothing is queued for the profile whose read answered: drop whatever is, rather than let a
// later read connect out of nowhere, and, unless a copy is still queued, hand the dialog its
// buttons back so Connect can be pressed again
void dlgConnectionProfiles::abandonPendingProfileLoad()
{
    mPendingProfileLoad.clear();
    mPendingConnect = false;
    // a queued copy keeps the form locked until runPendingCopy() or dropPendingCopy() lets it go
    if (!mPendingCopy) {
        clearKeychainWait();
    }
}

bool dlgConnectionProfiles::queueCopyBehindPasswordRead(void (dlgConnectionProfiles::*copy)())
{
    const QString source = profile_name_entry->text().trimmed();
    if (!hasPendingKeychainOperation(source)) {
        return false;
    }

    mPendingCopy = copy;
    mPendingCopyProfile = source;
    showKeychainWait();
    return true;
}

void dlgConnectionProfiles::runPendingCopy(const QString& profileName)
{
    const auto copy = mPendingCopy;
    if (!dropPendingCopy(profileName)) {
        return;
    }

    clearKeychainWait();
    (this->*copy)();
}

bool dlgConnectionProfiles::dropPendingCopy(const QString& profileName)
{
    if (!mPendingCopy || mPendingCopyProfile != profileName) {
        return false;
    }
    mPendingCopy = nullptr;
    mPendingCopyProfile.clear();
    return true;
}

bool dlgConnectionProfiles::hasPendingKeychainOperation(const QString& profile_name) const
{
    // Only a load of this profile's own password is worth waiting for, whether it is reading now or
    // queued behind another profile's read
    return !profile_name.isEmpty() && (mKeychainOperationProfile == profile_name || mDeferredPasswordLoadProfile == profile_name);
}

void dlgConnectionProfiles::slot_updateDescription()
{
    QListWidgetItem* pItem = listWidget_profiles->currentItem();

    if (pItem) {
        const QString description = mud_description_textedit->toPlainText();
        writeProfileData(pItem->data(csmNameRole).toString(), qsl("description"), description);

        // don't display custom profile descriptions as a tooltip, as passwords could be stored in there
    }
}

void dlgConnectionProfiles::indicatePackagesInstallOnConnect(QStringList packages)
{
    if (packages.isEmpty()) {
        return;
    }

    QWidget widget;
    QGroupBox* packageGroupBox = new QGroupBox("Select and load a profile to install the following package(s) into:", this);
    QVBoxLayout* packageInfoLayout = new QVBoxLayout(packageGroupBox);

    packageInfoLayout->setContentsMargins(8, 8, 8, 8);
    packageGroupBox->setStyleSheet("QGroupBox:title { padding-left: 8px; }");

    for (const QString& package : packages) {
        QFileInfo fileInfo(package);
        QString packageName = fileInfo.baseName();
        QLabel* packageLabel = new QLabel(packageName);
        packageInfoLayout->addWidget(packageLabel);
    }

    layout()->addWidget(packageGroupBox);
}

// Not used:
//void dlgConnectionProfiles::slot_updateWebsite(const QString& url)
//{
//    QListWidgetItem* pItem = listWidget_profiles->currentItem();
//    if (pItem) {
//        writeProfileData(pItem->data(csmNameRole).toString(), qsl("website"), url);
//    }
//}

void dlgConnectionProfiles::slot_updatePassword(const QString& pass)
{
    QListWidgetItem* pItem = listWidget_profiles->currentItem();
    if (!pItem) {
        return;
    }

    const QString profileName = pItem->data(csmNameRole).toString();
    // An open profile read this when it loaded, and would otherwise sign in with the old password until reopened
    if (Host* pHost = HostManager::self()->getHost(profileName)) {
        pHost->setPassTypedByPlayer(pass);
    }

    if (MudletApp::storingPasswordsSecurely()) {
        if (pass.trimmed().isEmpty()) {
            // If password is empty, remove it from secure storage
            deleteSecurePassword(profileName);
        } else {
            // Store the password securely
            writeSecurePassword(profileName, pass);
        }
    } else {
        // Recorded process-wide, so an earlier failure is cleared before this save is asked about
        SecureStringUtils::takeUnprotectedSecretPath();
        if (saveProfileDetail(profileName, qsl("password"), pass).first && !SecureStringUtils::takeUnprotectedSecretPath().isEmpty()) {
            //: Shown in the connection dialog when a password was saved but its file could not be made unreadable to other users of the computer. %1 is a profile name.
            showNotification(tr("The password for '%1' was saved, but other accounts on this computer can still read it.").arg(profileName), notificationAreaIconLabelWarning);
        }
    }
}

void dlgConnectionProfiles::writeSecurePassword(const QString& profile, const QString& pass)
{
    // Validate that we have a password to store
    if (pass.trimmed().isEmpty()) {
        qDebug() << "dlgConnectionProfiles: Skipping storage of empty password for profile" << profile;
        return;
    }

    // Use async API for QtKeychain integration with file fallback
    auto* credManager = new CredentialManager(this);
    QPointer<dlgConnectionProfiles> safeThis = this;

    credManager->storePassword(profile, "character", pass, [credManager, profile, safeThis](bool success, const QString& errorMessage) {
        if (success) {
            qDebug() << "dlgConnectionProfiles: Successfully stored password for profile" << profile;
            // The store reports success even if other accounts can still read the file, so check separately,
            // asking the manager that did this store so the answer is about this password.
            const QString unprotectedPath = credManager->unprotectedSecretPath();

            if (!unprotectedPath.isEmpty() && safeThis) {
                //: Shown in the connection dialog when a password was saved but its file could not be made unreadable to other users of the computer. %1 is a profile name.
                safeThis->showNotification(tr("The password for '%1' was saved, but other accounts on this computer can still read it.").arg(profile), safeThis->notificationAreaIconLabelWarning);
            } else if (const QString refusal = credManager->keychainRefusal(); !refusal.isEmpty() && safeThis) {
                //: Shown in the connection dialog when the system keychain (macOS Keychain, Windows Credential Manager, Secret Service on Linux) would not store a password, so Mudlet saved it encrypted in the profile's own folder instead. %1 is a profile name, %2 is the error the keychain gave, which may not be translated.
                safeThis->showNotification(tr("The system keychain would not store the password for '%1' (%2), so it was saved encrypted in the profile's folder instead.").arg(profile, refusal),
                                           safeThis->notificationAreaIconLabelWarning);
            }
        } else {
            qWarning() << "dlgConnectionProfiles: Failed to store password for profile" << profile << ":" << errorMessage;
            if (safeThis) {
                //: Shown in the connection dialog when a password could not be saved, for example because there is nowhere to keep the key that encrypts it. %1 is a profile name.
                safeThis->showNotification(tr("The password for '%1' could not be saved, so any password saved for it before is still the one that will be used.").arg(profile),
                                           safeThis->notificationAreaIconLabelWarning);
            }
        }

        // Clean up the credential manager
        credManager->deleteLater();
    });
}

void dlgConnectionProfiles::deleteSecurePassword(const QString& profile)
{
    // Use async API for QtKeychain integration with file fallback
    auto* credManager = new CredentialManager(this);

    credManager->removePassword(profile, "character", [credManager, profile](bool success, const QString& errorMessage) {
        if (success) {
            qDebug() << "dlgConnectionProfiles: Successfully removed password for profile" << profile;
        } else {
            qWarning() << "dlgConnectionProfiles: Failed to remove password for profile" << profile << ":" << errorMessage;
        }

        // Clean up the credential manager
        credManager->deleteLater();
    });
}

void dlgConnectionProfiles::slot_updateLogin(const QString& login)
{
    QListWidgetItem* pItem = listWidget_profiles->currentItem();
    if (!pItem) {
        return;
    }
    const QString profile = pItem->data(csmNameRole).toString();
    saveProfileDetail(profile, qsl("login"), login);
    // An open profile read this when it loaded, and would otherwise sign in with the old name until reopened
    if (Host* pHost = HostManager::self()->getHost(profile)) {
        pHost->setLogin(login.trimmed());
    }
}

void dlgConnectionProfiles::slot_updateUrl(const QString& url)
{
    if (url.isEmpty()) {
        // Nothing to write out, but the buttons and the notification area still
        // have to be brought up to date - and Offline stays available, as
        // opening a profile does not need a server address
        validateProfile();
        return;
    }

    if (validateProfile()) {
        QListWidgetItem* pItem = listWidget_profiles->currentItem();
        if (!pItem) {
            return;
        }
        writeProfileData(pItem->data(csmNameRole).toString(), qsl("url"), host_name_entry->text());
    }
}

void dlgConnectionProfiles::slot_updateAutoConnect(int state)
{
    QListWidgetItem* pItem = listWidget_profiles->currentItem();
    if (!pItem) {
        return;
    }
    writeProfileData(pItem->data(csmNameRole).toString(), qsl("autologin"), QString::number(state));
}

void dlgConnectionProfiles::slot_updateAutoReconnect(int state)
{
    QListWidgetItem* pItem = listWidget_profiles->currentItem();
    if (!pItem) {
        return;
    }
    const QString profile = pItem->data(csmNameRole).toString();
    writeProfileData(profile, qsl("autoreconnect"), QString::number(state));
    // An open profile read this when it loaded, and the dialog is the only place to change it
    if (Host* pHost = HostManager::self()->getHost(profile)) {
        pHost->setAutoReconnect(state == Qt::Checked);
    }
}

void dlgConnectionProfiles::slot_updatePort(const QString& ignoreBlank)
{
    const QString port = port_entry->text().trimmed();

    if (ignoreBlank.isEmpty()) {
        validateProfile();
        return;
    }

    if (validateProfile()) {
        QListWidgetItem* pItem = listWidget_profiles->currentItem();
        if (!pItem) {
            return;
        }
        writeProfileData(pItem->data(csmNameRole).toString(), qsl("port"), port);
    }
}

void dlgConnectionProfiles::slot_updateSslTslPort(int state)
{
    if (validateProfile()) {
        QListWidgetItem* pItem = listWidget_profiles->currentItem();
        if (!pItem) {
            return;
        }
        if (writeProfileData(pItem->data(csmNameRole).toString(), qsl("ssl_tsl"), QString::number(state)).first) {
            mSslTslSeen = QString::number(state);
        }
    }
}

void dlgConnectionProfiles::slot_updateName(const QString&)
{
    presentTutorialAsBuiltIn();
    validateProfile();
    // A new profile's tile would read "new profile name" until the name is committed; read after
    // validating, as that strips characters a name cannot have
    const QString placeholderName = tr("new profile name");
    const QString placeholderFolder = profileFolderPath(MudletApp::getMudletPath(enums::profilesPath), placeholderName);
    const bool placeholderSaved = !placeholderFolder.isEmpty() && QDir(placeholderFolder).exists();
    if (QListWidgetItem* pItem = listWidget_profiles->currentItem(); pItem && !placeholderSaved && pItem->data(csmNameRole).toString() == placeholderName) {
        const QString shownName = profile_name_entry->text().trimmed();
        const bool taken = mProfileList.contains(shownName, Qt::CaseInsensitive);
        pItem->setIcon(customIcon(shownName.isEmpty() || taken ? placeholderName : shownName, std::nullopt));
    }
}

void dlgConnectionProfiles::slot_saveName()
{
    QListWidgetItem* pItem = listWidget_profiles->currentItem();
    const QString newProfileName = profile_name_entry->text().trimmed();
    const QString newProfileHost = host_name_entry->text().trimmed();
    const QString newProfilePort = port_entry->text().trimmed();
    const int newProfileSslTsl = port_ssl_tsl->isChecked() * 2;

    validateProfile();
    if (!validName || newProfileName.isEmpty() || !pItem) {
        return;
    }

    const QString currentProfileEditName = pItem->data(csmNameRole).toString();
    // don't do anything if this was just a normal click, and not an edit of any sort
    if (currentProfileEditName == newProfileName) {
        return;
    }

    // Check for orphaned keychain entries when creating a new profile with a name
    // that doesn't exist as a directory but might have keychain entries from
    // a previously deleted profile (deleted outside Mudlet interface)
    if (MudletApp::storingPasswordsSecurely() && currentProfileEditName == tr("new profile name") && !QDir(MudletApp::getMudletPath(enums::profileHomePath, newProfileName)).exists()) {
        // Check if there are orphaned keychain entries for this profile name
        // Use QPointer to safely detect if dialog or credManager is destroyed during async operations
        // Create CredentialManager without a parent to avoid destruction when dialog closes
        QPointer<dlgConnectionProfiles> safeThis = this;
        QPointer<CredentialManager> safeCredManager = new CredentialManager(nullptr);

        safeCredManager->retrievePassword(
                newProfileName,
                "character",
                [safeThis, safeCredManager, currentProfileEditName, newProfileName, newProfileHost, newProfilePort, newProfileSslTsl](
                        bool foundCharacterEntry, const QString& characterPassword, const QString& errorMessage) {
                    Q_UNUSED(characterPassword)
                    Q_UNUSED(errorMessage)

                    // Check if credManager was destroyed
                    if (!safeCredManager) {
                        qWarning() << "dlgConnectionProfiles: CredentialManager destroyed during keychain operation, aborting";
                        return;
                    }

                    // Check if dialog was destroyed during async operation
                    if (!safeThis) {
                        qWarning() << "dlgConnectionProfiles: Dialog destroyed during keychain operation, aborting";
                        safeCredManager->deleteLater();
                        return;
                    }

                    safeCredManager->retrievePassword(
                            newProfileName,
                            "proxy",
                            [safeThis, safeCredManager, currentProfileEditName, newProfileName, newProfileHost, newProfilePort, newProfileSslTsl, foundCharacterEntry](
                                    bool foundProxyEntry, const QString& proxyPassword, const QString& errorMessage) {
                                Q_UNUSED(proxyPassword)
                                Q_UNUSED(errorMessage)

                                // Check if credManager was destroyed
                                if (!safeCredManager) {
                                    qWarning() << "dlgConnectionProfiles: CredentialManager destroyed during keychain operation, aborting";
                                    return;
                                }

                                // Check if dialog was destroyed during async operation
                                if (!safeThis) {
                                    qWarning() << "dlgConnectionProfiles: Dialog destroyed during keychain operation, aborting";
                                    safeCredManager->deleteLater();
                                    return;
                                }

                                // Define a helper lambda to continue after cleanup is done
                                // CredentialManager only supports one operation at a time, so we must chain removals
                                // Captures QPointers to safely detect if dialog or credManager has been destroyed
                                // -- each must be checked for null before use
                                auto continueAfterCleanup = [safeThis, safeCredManager, currentProfileEditName, newProfileName, newProfileHost, newProfilePort, newProfileSslTsl]() {
                                    // Clean up credManager if still valid
                                    if (safeCredManager) {
                                        safeCredManager->deleteLater();
                                    }

                                    // Final safety check before accessing dialog members
                                    if (!safeThis) {
                                        qWarning() << "dlgConnectionProfiles: Dialog destroyed before continueProfileSave, aborting";
                                        return;
                                    }

                                    // Find the current item by the old profile name instead of using a captured pointer
                                    auto items = safeThis->findData(*safeThis->listWidget_profiles, currentProfileEditName, csmNameRole);
                                    if (items.isEmpty()) {
                                        qWarning() << "dlgConnectionProfiles: Could not find profile item for" << currentProfileEditName << "after async operation";
                                        return;
                                    }

                                    safeThis->continueProfileSave(items.first(), newProfileName, newProfileHost, newProfilePort, newProfileSslTsl);
                                };

                                // If we found any orphaned entries, clean them up (chained to avoid lost callbacks)
                                if (foundCharacterEntry && foundProxyEntry) {
                                    // Both need cleanup - chain them
                                    safeCredManager->removePassword(newProfileName, "character", [safeCredManager, newProfileName, continueAfterCleanup](bool success, const QString& errorMessage) {
                                        if (!success) {
                                            qWarning() << "dlgConnectionProfiles: Failed to clean up orphaned character password for" << newProfileName << ":" << errorMessage;
                                        }
                                        // Check credManager before chaining next operation
                                        if (!safeCredManager) {
                                            qWarning() << "dlgConnectionProfiles: CredentialManager destroyed, cannot clean up proxy password";
                                            continueAfterCleanup();
                                            return;
                                        }
                                        // Now clean up proxy (chained)
                                        safeCredManager->removePassword(newProfileName, "proxy", [newProfileName, continueAfterCleanup](bool proxySuccess, const QString& proxyError) {
                                            if (!proxySuccess) {
                                                qWarning() << "dlgConnectionProfiles: Failed to clean up orphaned proxy password for" << newProfileName << ":" << proxyError;
                                            }
                                            continueAfterCleanup();
                                        });
                                    });
                                } else if (foundCharacterEntry) {
                                    safeCredManager->removePassword(newProfileName, "character", [newProfileName, continueAfterCleanup](bool success, const QString& errorMessage) {
                                        if (!success) {
                                            qWarning() << "dlgConnectionProfiles: Failed to clean up orphaned character password for" << newProfileName << ":" << errorMessage;
                                        }
                                        continueAfterCleanup();
                                    });
                                } else if (foundProxyEntry) {
                                    safeCredManager->removePassword(newProfileName, "proxy", [newProfileName, continueAfterCleanup](bool success, const QString& errorMessage) {
                                        if (!success) {
                                            qWarning() << "dlgConnectionProfiles: Failed to clean up orphaned proxy password for" << newProfileName << ":" << errorMessage;
                                        }
                                        continueAfterCleanup();
                                    });
                                } else {
                                    // No cleanup needed
                                    continueAfterCleanup();
                                }
                            });
                });

        return; // Exit here - continueProfileSave will be called from the callback
    }

    if (MudletApp::storingPasswordsSecurely()) {
        migrateSecuredPassword(currentProfileEditName, newProfileName);
    }

    continueProfileSave(pItem, newProfileName, newProfileHost, newProfilePort, newProfileSslTsl);
}

// An icon-mode list resizes a changed item where it stands, which would draw an entry that took no room over the next one
static void setListedIcon(QListWidgetItem* pItem, const QIcon& icon)
{
    const bool tookNoRoom = pItem->icon().isNull();
    pItem->setIcon(icon);
    if (tookNoRoom && pItem->listWidget()) {
        pItem->listWidget()->doItemsLayout();
    }
}

void dlgConnectionProfiles::continueProfileSave(QListWidgetItem* pItem, const QString& newProfileName, const QString& newProfileHost, const QString& newProfilePort, const int newProfileSslTsl)
{
    const QString currentProfileEditName = pItem->data(csmNameRole).toString();
    setItemName(pItem, newProfileName);
    if (mDeferredPasswordLoadProfile == currentProfileEditName) {
        mDeferredPasswordLoadProfile = newProfileName;
    }
    // A load still queued under the old name would find that name no longer selected and drop itself
    for (auto* timer : findChildren<QTimer*>(Qt::FindDirectChildrenOnly)) {
        if (timer->property("profileName").toString() == currentProfileEditName) {
            timer->setProperty("profileName", newProfileName);
        }
    }

    const QDir currentPath(MudletApp::getMudletPath(enums::profileHomePath, currentProfileEditName));
    const QDir dir;

    if (currentPath.exists()) {
        // CHECKME: previous code specified a path ending in a '/'
        QDir parentpath(MudletApp::getMudletPath(enums::profilesPath));
        if (!parentpath.rename(currentProfileEditName, newProfileName)) {
            notificationArea->show();
            notificationAreaIconLabelWarning->show();
            notificationAreaIconLabelError->hide();
            notificationAreaIconLabelInformation->hide();
            notificationAreaMessageBox->show();
            notificationAreaMessageBox->setText(tr("Could not rename your profile data on the computer."));
        }
    } else if (!dir.mkpath(MudletApp::getMudletPath(enums::profileHomePath, newProfileName))) {
        notificationArea->show();
        notificationAreaIconLabelWarning->show();
        notificationAreaIconLabelError->hide();
        notificationAreaIconLabelInformation->hide();
        notificationAreaMessageBox->show();
        notificationAreaMessageBox->setText(tr("Could not create the new profile folder on your computer."));
    }

    if (!newProfileHost.isEmpty()) {
        slot_updateUrl(newProfileHost);
    }

    if (!newProfilePort.isEmpty()) {
        slot_updatePort(newProfilePort);
    }

    slot_updateSslTslPort(newProfileSslTsl);
    writeCatalogDetailsTheFolderLacks(newProfileName, currentProfileEditName);

    // if this was a previously deleted profile, restore it
    auto& settings = *MudletApp::getQSettings();
    auto deletedDefaultMuds = settings.value(qsl("deletedDefaultMuds"), QStringList()).toStringList();
    if (deletedDefaultMuds.contains(newProfileName)) {
        deletedDefaultMuds.removeOne(newProfileName);
        settings.setValue(qsl("deletedDefaultMuds"), deletedDefaultMuds);
        // run fillout_form to re-create the default profile icon and description
        fillout_form();
        // and re-select the profile since focus is lost
        auto pRestoredItems = findData(*listWidget_profiles, newProfileName, csmNameRole);
        Q_ASSERT_X(pRestoredItems.count() == 1, "dlgConnectionProfiles::continueProfileSave", "Couldn't find exactly 1 restored profile to select");

        // As we are using QAbstractItemView::SingleSelection this will
        // automatically unselect the previous item:
        listWidget_profiles->setCurrentItem(pRestoredItems.first());
        slot_itemClicked(pRestoredItems.first());
    } else {
        setItemName(pItem, newProfileName);
        if (pItem->icon().isNull() && QApplication::mouseButtons() != Qt::NoButton) {
            // A click on another game commits the rename before the click is placed, so an entry that took no room
            // goes last, moving no game from under the pointer. Blocked, or its neighbour would fill the form
            const QSignalBlocker blocker(listWidget_profiles);
            listWidget_profiles->takeItem(listWidget_profiles->row(pItem));
            listWidget_profiles->addItem(pItem);
            listWidget_profiles->setCurrentItem(pItem);
        }
        setListedIcon(pItem, customIcon(newProfileName, std::nullopt));
    }
}

bool dlgConnectionProfiles::showingOnlyMyProfiles() const
{
    // the tab bar is hidden for dedicated single-game builds, which list their
    // own game(s) unfiltered
    return !mpTabBar->isHidden() && mpTabBar->currentIndex() == scmMyGamesTab;
}

void dlgConnectionProfiles::slot_activeTabChanged(const int index)
{
    MudletApp::getQSettings()->setValue(qsl("connectionDialogActiveTab"), index);

    const auto* pCurrentItem = listWidget_profiles->currentItem();
    const QString previousSelection = pCurrentItem ? pCurrentItem->data(csmNameRole).toString() : QString();

    fillout_form();

    if (previousSelection.isEmpty()) {
        return;
    }
    // keep the same game selected if the newly shown tab also lists it,
    // otherwise the automatic selection made by fillout_form() stands
    const auto pPreviousItems = findData(*listWidget_profiles, previousSelection, csmNameRole);
    if (!pPreviousItems.isEmpty()) {
        listWidget_profiles->setCurrentItem(pPreviousItems.first());
    }
}

// On a fresh install with no saved profiles the dialog shows the welcome
// message in place of the connection details; swap them back in and undo the
// shrink that was applied to fit the welcome message.
void dlgConnectionProfiles::revealConnectionDetails()
{
    if (mProgrammaticProfileSelection || welcome_message->isHidden()) {
        return;
    }
    welcome_message->hide();
    tabWidget_connectionInfo->show();
    informationArea->show();
    if (mDialogHeightBeforeShrink > height()) {
        resize(width(), mDialogHeightBeforeShrink);
    }
}

void dlgConnectionProfiles::slot_addProfile()
{
    profile_name_entry->setReadOnly(false);
    // while normally handled by fillout_form, due to it's asynchronous nature it is better UX to reset it here
    // Block signals to prevent triggering password save for the previously selected profile
    {
        const QSignalBlocker blocker(character_password_entry);
        character_password_entry->setText(QString());
    }
    dismissTutorialInvitation();
    fillout_form();
    revealConnectionDetails();
    // The name and address to fill in are on this tab, whichever one the last game was showing
    tabWidget_connectionInfo->setCurrentWidget(tab_connection_info);

    const QString newname = tr("new profile name");

    auto pItem = new (std::nothrow) QListWidgetItem();
    if (!pItem) {
        return;
    }
    setItemName(pItem, newname);
    // without an icon the item is invisible and takes no room in the list
    pItem->setIcon(customIcon(newname, std::nullopt));

    // insert the new entry at the top of the list - appending would bury it
    // at the bottom, below all the predefined games
    listWidget_profiles->insertItem(0, pItem);

    // As we are using QAbstractItemView::SingleSelection this will
    // automatically unselect the previous item, and auto-scroll brings the
    // new item into view:
    listWidget_profiles->setCurrentItem(pItem);

    profile_name_entry->setText(newname);
    profile_name_entry->setFocus();
    profile_name_entry->selectAll();
    profile_name_entry->setReadOnly(false);
    host_name_entry->setReadOnly(false);
    port_entry->setReadOnly(false);

    validName = false;
    validUrl = false;
    validPort = false;
    offline_button->setEnabled(false);
    offline_button->setAccessibleDescription(btn_connOrLoad_disabled_accessDesc);
    connect_button->setEnabled(false);
    connect_button->setAccessibleDescription(btn_connOrLoad_disabled_accessDesc);
}

void dlgConnectionProfiles::showRemovalProblem(const QString& message)
{
    showNotification(message, notificationAreaIconLabelWarning);
}

void dlgConnectionProfiles::showRemovalNotice(const QString& message)
{
    showNotification(message, notificationAreaIconLabelInformation);
}

void dlgConnectionProfiles::showNotification(const QString& message, QLabel* pIcon)
{
    mUnsavedChange = {};
    notificationArea->show();
    for (auto* pCandidate : {notificationAreaIconLabelWarning, notificationAreaIconLabelError, notificationAreaIconLabelInformation}) {
        pCandidate->setVisible(pCandidate == pIcon);
    }
    notificationAreaMessageBox->show();
    notificationAreaMessageBox->setText(message);
}

// Kept out of slot_itemClicked() because a removal has to refresh the button
// without that whole selection path, which ignores a repeat of the same profile
void dlgConnectionProfiles::updateRemoveButtonState(const QString& profile)
{
    if (HostManager::self()->getHost(profile)) {
        remove_profile_button->setEnabled(false);
        remove_profile_button->setToolTip(utils::richText(tr("A profile that is in use cannot be removed")));
        return;
    }

    if (!profileRemovable(profile)) {
        remove_profile_button->setEnabled(false);
        //: %1 is a game name, e.g. Achaea, that has never been played and so has no profile to remove
        remove_profile_button->setToolTip(utils::richText(tr("Nothing has been saved for %1 yet, so there is nothing to remove").arg(profile)));
        return;
    }

    remove_profile_button->setEnabled(true);
    remove_profile_button->setToolTip(QString());
}

// "Remove" deletes a profile's own data, and the games catalog goes on offering
// a pre-installed game either way - so on one that has never been played there
// is nothing a removal could do. Everything else in the list can be taken out
// of it: a profile of the user's own, saved or not yet, and the self-test
// entry, which is listed without data of its own and removed to dismiss it.
bool dlgConnectionProfiles::profileRemovable(const QString& profile) const
{
    const QString profileFolder = profileFolderPath(MudletApp::getMudletPath(enums::profilesPath), profile);
    if (!profileFolder.isEmpty() && QDir(profileFolder).exists()) {
        return true;
    }
    return profile == scmSelfTestProfile || TGameDetails::findGame(profile) == TGameDetails::scmDefaultGames.end();
}

void dlgConnectionProfiles::reallyDeleteProfile(const QString& profile)
{
    const QString profilesPath = MudletApp::getMudletPath(enums::profilesPath);
    const QString profileFolder = profileFolderPath(profilesPath, profile);
    if (profileFolder.isEmpty()) {
        qWarning().nospace() << "dlgConnectionProfiles::reallyDeleteProfile(\"" << profile << "\") ERROR - refusing to delete: that name does not address a folder inside \"" << profilesPath << "\".";
        // rebuild the list first: it re-selects a profile, and that clears the
        // notification area on its way through validateProfile()
        fillout_form();
        //: %1 is a profile name that does not name a folder of its own, so there is nothing that could be removed for it
        showRemovalProblem(tr("'%1' has no profile folder of its own, so there is nothing to remove.").arg(profile));
        return;
    }

    QDir dir(profileFolder);
    // QDir::removeRecursively() calls a folder that was never there a success,
    // which for a catalog game nobody has played would leave the removal
    // claiming to have done something
    const bool anythingSaved = dir.exists();
    if (anythingSaved && !dir.removeRecursively()) {
        // the profile is still on disk, so its password and its list entry stay:
        // removing either would strand the data that is left
        qWarning().nospace() << "dlgConnectionProfiles::reallyDeleteProfile(\"" << profile << "\") ERROR - could not completely remove \"" << profileFolder << "\".";
        fillout_form();
        //: %1 is a profile name. Shown when some of the profile's files could not be deleted, e.g. because another program has them open
        showRemovalProblem(tr("Could not remove everything belonging to '%1'. Close it if it is open elsewhere, check that you may write to its folder, and try again.").arg(profile));
        return;
    }

    ++namesWithSignInBeingRemoved()[removalKey(profile)];
    QPointer<dlgConnectionProfiles> safeThis = this;

    // Clean up keychain entries for the deleted profile
    // Note: CredentialManager only supports one operation at a time, so we must
    // chain the operations - the second removal starts only after the first completes.
    // This prevents lost callbacks from aborting in-progress keychain operations.
    // Crash prevention comes from parentless CredentialManager + QPointer guards.
    // Create CredentialManager without a parent to avoid destruction when dialog closes
    if (MudletApp::storingPasswordsSecurely()) {
        QPointer<CredentialManager> safeCredManager = new CredentialManager(nullptr);

        // Clean up character password entry first, then chain proxy cleanup
        safeCredManager->removePassword(profile, "character", [safeCredManager, profile, safeThis](bool success, const QString& errorMessage) {
            if (!success) {
                qWarning() << "dlgConnectionProfiles: Failed to clean up character password for deleted profile" << profile << ":" << errorMessage;
            }

            // Check if credManager was destroyed before chaining next operation
            if (!safeCredManager) {
                qWarning() << "dlgConnectionProfiles: CredentialManager destroyed, cannot clean up proxy password";
                forgetSignInOfRemovedProfile(profile, safeThis, false);
                return;
            }

            // Now clean up proxy password entry (chained after character password removal completes)
            safeCredManager->removePassword(profile, "proxy", [safeCredManager, profile, safeThis, characterRemoved = success](bool proxySuccess, const QString& proxyErrorMessage) {
                if (!proxySuccess) {
                    qWarning() << "dlgConnectionProfiles: Failed to clean up proxy password for deleted profile" << profile << ":" << proxyErrorMessage;
                }

                // Clean up the credential manager after both operations complete (if still valid)
                if (safeCredManager) {
                    safeCredManager->deleteLater();
                }

                // Only now: keychain jobs run one at a time, and each times out while it waits its turn
                forgetSignInOfRemovedProfile(profile, safeThis, characterRemoved && proxySuccess);
            });
        });
    } else {
        // Passwords stored with the profile went with its folder; the sign-in never lives there
        forgetSignInOfRemovedProfile(profile, safeThis, true);
    }

    // only the self-test entry needs its removal recorded: fillout_form() lists
    // it without profile data of its own, so nothing else would keep it away.
    // continueProfileSave() clears the entry on profile re-creation
    if (profile == scmSelfTestProfile) {
        auto& settings = *MudletApp::getQSettings();
        auto deletedDefaultMuds = settings.value(qsl("deletedDefaultMuds"), QStringList()).toStringList();
        if (!deletedDefaultMuds.contains(profile)) {
            deletedDefaultMuds.append(profile);
            settings.setValue(qsl("deletedDefaultMuds"), deletedDefaultMuds);
        }
    }

    fillout_form();
    listWidget_profiles->setFocus();
    if (auto* pCurrentItem = listWidget_profiles->currentItem()) {
        updateRemoveButtonState(pCurrentItem->data(csmNameRole).toString());
    }
    if (!findData(*listWidget_profiles, profile, csmNameRole).isEmpty()) {
        // the catalog still offers the game, so the list itself shows no sign
        // of what just happened
        if (anythingSaved) {
            //: %1 is a game name, e.g. Achaea
            showRemovalNotice(tr("Removed everything saved for '%1'. The game itself stays in the list, ready to play again.").arg(profile));
        } else {
            //: %1 is a game name, e.g. Achaea, that has never been played and so has nothing saved to remove
            showRemovalNotice(tr("Nothing has been saved for '%1' yet, so there was nothing to remove.").arg(profile));
        }
    }
}

/*static*/ QHash<QString, int>& dlgConnectionProfiles::namesWithSignInBeingRemoved()
{
    static QHash<QString, int> names;
    return names;
}

/*static*/ bool dlgConnectionProfiles::signInRemovalPending(const QString& name)
{
    return namesWithSignInBeingRemoved().contains(removalKey(name));
}

/*static*/ QString dlgConnectionProfiles::removalKey(const QString& name)
{
    // Folded only where profile folders, and the credential files beside them, ignore case: elsewhere a
    // name differing in case is another profile, with a sign-in of its own
#if defined(Q_OS_WINDOWS) || defined(Q_OS_MACOS)
    return name.trimmed().toCaseFolded();
#else
    return name.trimmed();
#endif
}

/*static*/ std::function<void(std::function<void()> startRemoval)>& dlgConnectionProfiles::signInRemovalStarterForTesting()
{
    static std::function<void(std::function<void()>)> starter;
    return starter;
}

/*static*/ void dlgConnectionProfiles::forgetSignInOfRemovedProfile(const QString& profile, QPointer<dlgConnectionProfiles> dialog, bool passwordsRemoved)
{
    auto startRemoval = [profile, dialog, passwordsRemoved]() {
        GMCPAuthenticator::forgetSavedSignInOfRemovedProfile(profile, [profile, dialog, passwordsRemoved](bool signInRemoved) {
            const QString key = removalKey(profile);
            auto& pending = namesWithSignInBeingRemoved();
            if (--pending[key] <= 0) {
                pending.remove(key);
                // Every connection dialog, not just the one that removed it: one opened since would otherwise
                // stay refused until a field is edited. Only where it is the form being refused, as
                // revalidating clears the notification area, which may be saying the removal went through.
                for (auto* window : QApplication::topLevelWidgets()) {
                    auto* openDialog = qobject_cast<dlgConnectionProfiles*>(window);
                    if (openDialog && removalKey(openDialog->profile_name_entry->text()) == key) {
                        openDialog->validateProfile();
                    }
                }
            }
            if (dialog && !(passwordsRemoved && signInRemoved)) {
                // Next turn of the event loop: without a keychain this answers before the removal has put up
                // its own notice, which would otherwise replace this one
                QTimer::singleShot(0, dialog.data(), [dialog, profile]() {
                    if (dialog) {
                        //: %1 is a profile name. Shown when the profile was removed but its saved password or sign-in could not be deleted from where it is kept, e.g. the computer's password manager was locked
                        dialog->showRemovalProblem(tr("'%1' was removed, but its saved password or sign-in could not be deleted, so it is still stored on this computer. "
                                                      "Don't make a new profile called '%1' until it has been removed.")
                                                           .arg(profile));
                    }
                });
            }
        });
    };
    if (auto& starter = signInRemovalStarterForTesting()) {
        starter(std::move(startRemoval));
    } else {
        startRemoval();
    }
}

// called when the 'delete' button is pressed, raises a dialog to confirm deletion
// if this profile has been used
void dlgConnectionProfiles::slot_deleteProfile()
{
    if (!listWidget_profiles->currentItem()) {
        return;
    }

    const QString profile = listWidget_profiles->currentItem()->data(csmNameRole).toString();
    const QStringList& onlyShownPredefinedProfiles{mudlet::self()->mOnlyShownPredefinedProfiles};
    if (!onlyShownPredefinedProfiles.isEmpty() && onlyShownPredefinedProfiles.contains(profile)) {
        // Do NOT allow deletion of the prioritised predefined MUD:
        return;
    }

    const QDir profileDir(MudletApp::getMudletPath(enums::profileHomePath, profile));
    bool nothingToLose = !profileDir.exists() || profileDir.entryList(QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot).isEmpty();
    if (nothingToLose) {
        for (const QString& fileName : profileDir.entryList(QDir::Files | QDir::Hidden)) {
            if (!scmConnectionDetailFiles.contains(fileName)) {
                nothingToLose = false;
                break;
            }
        }
    }
    if (nothingToLose) {
        reallyDeleteProfile(profile);
        return;
    }

    QUiLoader loader;

    QFile file(qsl(":/ui/delete_profile_confirmation.ui"));
    if (!file.open(QFile::ReadOnly)) {
        qWarning() << "dlgConnectionProfiles: failed to open UI file for reading:" << file.errorString();
        return;
    }

    auto* delete_profile_dialog = dynamic_cast<QDialog*>(loader.load(&file, this));
    file.close();

    if (!delete_profile_dialog) {
        qWarning() << "dlgConnectionProfiles::slot_deleteProfile() ERROR - the deletion confirmation did not load as a dialog.";
        //: %1 is a profile name. Shown when the dialog asking the user to confirm a removal could not be built
        showRemovalProblem(tr("Could not open the confirmation, so '%1' has not been removed.").arg(profile));
        return;
    }

    auto* nameEntry = delete_profile_dialog->findChild<QLineEdit*>(qsl("delete_profile_lineedit"));
    auto* deleteButton = delete_profile_dialog->findChild<QPushButton*>(qsl("delete_button"));
    auto* cancelButton = delete_profile_dialog->findChild<QPushButton*>(qsl("cancel_button"));

    if (!nameEntry || !deleteButton || !cancelButton) {
        qWarning() << "dlgConnectionProfiles::slot_deleteProfile() ERROR - the deletion confirmation is missing one of its widgets.";
        showRemovalProblem(tr("Could not open the confirmation, so '%1' has not been removed.").arg(profile));
        delete delete_profile_dialog;
        return;
    }

    // The confirmation is not modal, so by the time it is answered the selection
    // may have moved on, or a second confirmation may be open alongside it:
    connect(nameEntry, &QLineEdit::textChanged, delete_profile_dialog, [deleteButton, profile](const QString& text) {
        deleteButton->setEnabled(text == profile);
        if (deleteButton->isEnabled()) {
            deleteButton->setFocus();
        }
    });
    connect(delete_profile_dialog, &QDialog::accepted, this, [this, profile]() {
        reallyDeleteProfile(profile);
    });

    nameEntry->setPlaceholderText(profile);
    nameEntry->setFocus();
    deleteButton->setEnabled(false);
    delete_profile_dialog->setWindowTitle(tr("Deleting '%1'").arg(profile));
    delete_profile_dialog->setAttribute(Qt::WA_DeleteOnClose);

    delete_profile_dialog->show();
    delete_profile_dialog->raise();
}

QString dlgConnectionProfiles::readProfileData(const QString& profile, const QString& item) const
{
    return MudletApp::readProfileData(profile, item);
}

// A new item here may need adding to scmConnectionDetailFiles above. Unlike
// MudletApp::writeProfileData() this does not create the profile's folder, so a
// write before there is one is quietly dropped.
QPair<bool, QString> dlgConnectionProfiles::writeProfileData(const QString& profile, const QString& item, const QString& what)
{
    if (!QDir(MudletApp::getMudletPath(enums::profileHomePath, profile)).exists()) {
        return {false, qsl("there is no folder for the %1 profile").arg(profile)};
    }
    return saveProfileDetail(profile, item, what);
}

// Selecting a profile sets every field, and each one writes itself back: skipping a value that is
// already stored keeps a profile that cannot be written from raising a notice about a change nobody made
QPair<bool, QString> dlgConnectionProfiles::saveProfileDetail(const QString& profile, const QString& item, const QString& what)
{
    const auto result = readProfileData(profile, item) == what ? qMakePair(true, QString()) : MudletApp::writeProfileData(profile, item, what);
    if (!result.first) {
        //: Shown in the connection dialog when a change to a profile's details could not be saved; %1 is the profile name, %2 the reason, e.g. "No space left on device"
        showUnsavedChange(tr("Could not save this change to %1: %2").arg(profile, result.second), profile, item);
    } else if (mUnsavedChange == qMakePair(profile, item)) {
        clearNotificationArea();
    }
    return result;
}

void dlgConnectionProfiles::showUnsavedChange(const QString& message, const QString& profile, const QString& item)
{
    showNotification(message, notificationAreaIconLabelError);
    mUnsavedChange = {profile, item};
}

QString dlgConnectionProfiles::getDescription(const QString& profile_name) const
{
    QString profileDesc = readProfileData(profile_name, qsl("description"));

    if (profileDesc.isEmpty()) {
        auto itDetails = TGameDetails::findGame(profile_name);
        if (itDetails != TGameDetails::scmDefaultGames.constEnd()) {
            if (!(*itDetails).description.isEmpty()) {
                return (*itDetails).description;
            }
        }
    }

    return profileDesc;
}

void dlgConnectionProfiles::slot_itemClicked(QListWidgetItem* pItem)
{
    if (!pItem) {
        qDebug() << "dlgConnectionProfiles::slot_itemClicked() called with null item";
        return;
    }

    // on a fresh install picking a game has to swap the welcome message for
    // the connection details, just as creating a new profile does
    revealConnectionDetails();

    const QString profile_name = pItem->data(csmNameRole).toString();

    // Prevent rapid duplicate clicks on the same profile
    static QString lastProfileClicked;
    static QTime lastClickTime;

    // Never debounce the dialog's own selection: fillout_form() blanks the details first, so skipping
    // a repeat would leave them empty with a profile highlighted
    if (!mProgrammaticProfileSelection && profile_name == lastProfileClicked && lastClickTime.isValid() && lastClickTime.msecsTo(QTime::currentTime()) < 100) {
        return;
    }

    lastProfileClicked = profile_name;
    lastClickTime = QTime::currentTime();

    slot_togglePasswordVisibility(false);

    // The dialog re-picking a game for itself (e.g. after the startup password migration) must leave the
    // first-launch tutorial invitation up: it hides the games list, so the player could not get back to it
    if (!mProgrammaticProfileSelection || !widget_topLeft->isHidden()) {
        welcome_message->hide();
        tabWidget_connectionInfo->show();
        informationArea->show();
    }

    profile_name_entry->setText(profile_name);

    QString host_url = readProfileData(profile_name, qsl("url"));
    if (host_url.isEmpty()) {
        // Host to connect to, see below for port
        auto it = TGameDetails::findGame(profile_name);
        if (it != TGameDetails::scmDefaultGames.end()) {
            host_url = (*it).hostUrl;
        }
    }

    // Showing a profile is not editing it: these fields' slots would pin the catalog's details in it
    std::array blockers{QSignalBlocker(host_name_entry),
                        QSignalBlocker(port_entry),
                        QSignalBlocker(port_ssl_tsl),
                        QSignalBlocker(autologin_checkBox),
                        QSignalBlocker(auto_reconnect),
                        QSignalBlocker(mud_description_textedit)};

    host_name_entry->setText(host_url);

    QString host_port = readProfileData(profile_name, qsl("port"));
    QString val = readProfileData(profile_name, qsl("ssl_tsl"));
    mSslTslSeen = val;
    port_ssl_tsl->setChecked(val.toInt() == Qt::Checked);

    // Each detail the folder lacks comes from the catalog on its own: editing only the port saves only the port
    if (auto it = TGameDetails::findGame(profile_name); it != TGameDetails::scmDefaultGames.end()) {
        if (host_port.isEmpty()) {
            host_port = QString::number((*it).port);
        }
        // the game's default must not override a choice already saved, e.g. from Preferences
        if (val.isEmpty()) {
            port_ssl_tsl->setChecked((*it).tlsEnabled);
        }
    }

    port_entry->setText(host_port);

    // While a copy fills in the new profile its password is not in storage yet, so the field keeps
    // the one being copied
    if (!mCopyingProfile) {
        // Cancel any pending password save from the previous profile to prevent
        // cross-profile password corruption when rapidly switching profiles
        if (mPasswordSaveTimer) {
            mPasswordSaveTimer->stop();
        }
        mPendingPasswordSaveProfile.clear();

        // Block signals when clearing to prevent triggering a save for the wrong profile
        {
            const QSignalBlocker blocker(character_password_entry);
            character_password_entry->setText(QString());
        }
        schedulePasswordLoad(profile_name);
    }

    val = readProfileData(profile_name, qsl("login"));
    login_entry->setText(val);

    val = readProfileData(profile_name, qsl("autologin"));
    if (val.toInt() == Qt::Checked) {
        autologin_checkBox->setChecked(true);
    } else {
        autologin_checkBox->setChecked(false);
    }

    val = readProfileData(profile_name, qsl("autoreconnect"));
    if (!val.isEmpty() && val.toInt() == Qt::Checked) {
        auto_reconnect->setChecked(true);
    } else {
        auto_reconnect->setChecked(false);
    }

    mDiscordApplicationId = readProfileData(profile_name, qsl("discordApplicationId"));
    mDiscordInviteURL = readProfileData(profile_name, qsl("discordInviteURL"));

    mud_description_textedit->setPlainText(getDescription(profile_name));

    val = readProfileData(profile_name, qsl("website"));
    if (val.isEmpty()) {
        auto it = TGameDetails::findGame(profile_name);
        if (it != TGameDetails::scmDefaultGames.end()) {
            val = (*it).websiteInfo;
        }
        website_entry->setVisible(!val.isEmpty());
    } else {
        website_entry->show();
    }
    website_entry->setText(val);

    // Unblocked first, as validateProfile() trims a bad saved port through port_entry's own slot, which saves the trimmed one
    for (auto& blocker : blockers) {
        blocker.unblock();
    }
    validateProfile();

    profile_history->clear();

    QDir dir(MudletApp::getMudletPath(enums::profileXmlFilesPath, profile_name));
    dir.setSorting(QDir::Time);
    // Only offer real profile saves (*.xml) as history entries; leftover QSaveFile
    // temporaries from an interrupted save (e.g. "....xml.AbCdEf") must not be loadable
    const QStringList entries = dir.entryList(QStringList{qsl("*.xml")}, QDir::Files | QDir::NoDotAndDotDot, QDir::Time);

    const QLocale& locale = mudlet::self()->getUserLocale();
    // A damaged save is often far smaller than the good ones around it, so the size helps pick one to restore
    auto historyLabel = [&dir, &locale](const QString& when, const QString& entry) {
        //: Entry in the connection dialog's list of a profile's saves: %1 is when it was saved (or its file name), %2 its size, e.g. "1.5 MB"
        return tr("%1 (%2)").arg(when, locale.formattedDataSize(QFileInfo(dir, entry).size(), 1, QLocale::DataSizeTraditionalFormat));
    };

    for (const auto& entry : entries) {
        const QRegularExpression rx(qsl("(\\d+)\\-(\\d+)\\-(\\d+)#(\\d+)\\-(\\d+)\\-(\\d+).xml"));
        const QRegularExpressionMatch match = rx.match(entry);

        if (match.capturedStart() != -1) {
            QString day;
            const QString month = match.captured(2);
            QString year;
            const QString hour = match.captured(4);
            const QString minute = match.captured(5);
            const QString second = match.captured(6);
            if (match.captured(1).toInt() > 31 && match.captured(3).toInt() >= 1 && match.captured(3).toInt() <= 31) {
                // I have been experimenting with code that puts the year first
                // which is actually quite useful - this accommodates such cases
                // as well... - SlySven
                year = match.captured(1);
                day = match.captured(3);
            } else {
                day = match.captured(1);
                year = match.captured(3);
            }

            QDateTime datetime;
            datetime.setTime(QTime(hour.toInt(), minute.toInt(), second.toInt()));
            datetime.setDate(QDate(year.toInt(), month.toInt(), day.toInt()));
            profile_history->addItem(historyLabel(locale.toString(datetime, mDateTimeFormat), entry), QVariant(entry));
        } else if (entry == QLatin1String("autosave.xml")) {
            const QFileInfo fileInfo(dir, entry);
            profile_history->addItem(
                    QIcon::fromTheme(qsl("document-save"), QIcon(qsl(":/icons/document-save.png"))), historyLabel(locale.toString(fileInfo.lastModified(), mDateTimeFormat), entry), QVariant(entry));
        } else if (entry.endsWith(QLatin1String(".xml"), Qt::CaseInsensitive)) {
            profile_history->addItem(historyLabel(entry, entry), QVariant(entry)); // a custom-named save is listed by its name
        }
    }

    profile_history->setEnabled(static_cast<bool>(profile_history->count()));

    const QString profileLoadedMessage = tr("This profile is currently loaded - close it before changing the connection parameters.");

    updateRemoveButtonState(profile_name);

    if (HostManager::self()->getHost(profile_name)) {
        connect_button->setEnabled(false);
        offline_button->setEnabled(false);

        profile_name_entry->setReadOnly(true);
        host_name_entry->setReadOnly(true);
        port_entry->setReadOnly(true);

        profile_name_entry->setFocusPolicy(Qt::NoFocus);
        host_name_entry->setFocusPolicy(Qt::NoFocus);
        port_entry->setFocusPolicy(Qt::NoFocus);

        notificationArea->show();
        notificationAreaIconLabelWarning->hide();
        notificationAreaIconLabelError->hide();
        notificationAreaIconLabelInformation->show();
        notificationAreaMessageBox->show();
        notificationAreaMessageBox->setText(profileLoadedMessage);
    } else {
        profile_name_entry->setReadOnly(false);
        host_name_entry->setReadOnly(false);
        port_entry->setReadOnly(false);

        profile_name_entry->setFocusPolicy(Qt::StrongFocus);
        host_name_entry->setFocusPolicy(Qt::StrongFocus);
        port_entry->setFocusPolicy(Qt::StrongFocus);

        if (notificationAreaMessageBox->text() == profileLoadedMessage) {
            clearNotificationArea();
        }
    }

    presentTutorialAsBuiltIn();
}

// The tutorial's game runs inside Mudlet: an edited address would quietly stop it being the tutorial, and it asks for no sign-in
void dlgConnectionProfiles::presentTutorialAsBuiltIn()
{
    // The catalog's tutorial entry; HostManager installs the tutorial only for this name and "localhost"
    bool portIsNumber = false;
    const int port = port_entry->text().trimmed().toInt(&portIsNumber);
    const bool builtIn =
            profile_name_entry->text().trimmed() == qsl("Mudlet Tutorial") && host_name_entry->text().trimmed().compare(qsl("localhost"), Qt::CaseInsensitive) == 0 && portIsNumber && port == 0;
    for (QWidget* pServerDetail :
         std::initializer_list<QWidget*>{label_serverUrl, host_name_entry, label_port, port_entry, port_ssl_tsl, label_characterName, login_entry, label_password, character_password_entry}) {
        pServerDetail->setHidden(builtIn);
    }
    mpTutorialBuiltInLabel->setVisible(builtIn);
}

// (re-)creates the dialogs profile list
void dlgConnectionProfiles::fillout_form()
{
    listWidget_profiles->clear();
    profile_name_entry->clear();
    host_name_entry->clear();
    port_entry->clear();

    mProfileList = QDir(MudletApp::getMudletPath(enums::profilesPath)).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    // mProfileList gains non-disk entries (e.g. the QT_DEBUG-only self-test
    // profile) further down, so capture whether the user has any saved
    // profiles while it still only holds the on-disk ones:
    const bool noSavedProfiles = mProfileList.isEmpty();

    if (noSavedProfiles) {
        // remember the height so revealConnectionDetails() can undo the
        // shrink below, but not when the welcome message is already up as the
        // dialog is then already shrunken
        if (!mDialogHeightBeforeShrink || welcome_message->isHidden()) {
            mDialogHeightBeforeShrink = height();
        }
        // hide before show: with both visible for a moment the layout grows
        // the dialog to fit them together and it never shrinks back
        tabWidget_connectionInfo->hide();
        informationArea->hide();
        welcome_message->show();
    } else {
        welcome_message->hide();

        tabWidget_connectionInfo->show();
        informationArea->show();
    }

    listWidget_profiles->setIconSize(QSize(120, 30));
    QListWidgetItem* pItem;

    const QStringList& onlyShownPredefinedProfiles{mudlet::self()->mOnlyShownPredefinedProfiles};
    const bool showOnlyMyProfiles = showingOnlyMyProfiles();
    const auto deletedDefaultMuds = MudletApp::getQSettings()->value(qsl("deletedDefaultMuds"), QStringList()).toStringList();
    if (onlyShownPredefinedProfiles.isEmpty()) {
        const auto defaultGames = TGameDetails::keys();
        // "My games" only lists games with profile data on disk; "All games"
        // must keep offering every pre-installed game, even ones whose profile
        // was just deleted. The self-test entry is the exception: it is a
        // testing aid rather than a game, and is offered even without profile
        // data on disk, so dismissing it has to keep it out of both tabs -
        // which is all deletedDefaultMuds records
        for (auto& game : defaultGames) {
            if (game == scmSelfTestProfile && deletedDefaultMuds.contains(game)) {
                continue;
            }
            if (showOnlyMyProfiles && !mProfileList.contains(game, Qt::CaseInsensitive)) {
                continue;
            }
            pItem = new QListWidgetItem();
            auto details = TGameDetails::findGame(game);
            setupMudProfile(pItem, game, (*details).description, (*details).icon);
        }

#if defined(QT_DEBUG)
        if (!deletedDefaultMuds.contains(scmSelfTestProfile) && !mProfileList.contains(scmSelfTestProfile)) {
            mProfileList.append(scmSelfTestProfile);
            // "All games" already listed it from TGameDetails above, only
            // "My games" is still missing an entry:
            if (findData(*listWidget_profiles, scmSelfTestProfile, csmNameRole).isEmpty()) {
                pItem = new QListWidgetItem();
                setupMudProfile(pItem, scmSelfTestProfile, getDescription(qsl("mudlet.org")), QString());
            }
        }
#endif
    } else {
        for (const QString& onlyShownPredefinedProfile : onlyShownPredefinedProfiles) {
            pItem = new QListWidgetItem();
            auto details = TGameDetails::findGame(onlyShownPredefinedProfile);
            setupMudProfile(pItem, onlyShownPredefinedProfile, (*details).description, (*details).icon);
        }
    }

    setProfileIcon();

    QDateTime test_date;
    QString toselectProfileName;
    int toselectRow = -1;
    int test_profile_row = -1;
    int predefined_profile_row = -1;
    int firstOnDiskProfileRow = -1;
    bool firstMudletLaunch = true;

    for (int i = 0; i < listWidget_profiles->count(); i++) {
        const auto profile = listWidget_profiles->item(i);
        const auto profileName = profile->data(csmNameRole).toString();
        if (profileName == scmSelfTestProfile) {
            test_profile_row = i;
        }
        // The self-test entry can be in mProfileList without a folder on disk
        if (firstOnDiskProfileRow == -1 && profileName != scmSelfTestProfile && mProfileList.contains(profileName, Qt::CaseInsensitive)) {
            firstOnDiskProfileRow = i;
        }
        const auto fileinfo = QFileInfo(MudletApp::getMudletPath(enums::profileXmlFilesPath, profileName));
        if (fileinfo.exists()) {
            firstMudletLaunch = false;
            const QDateTime profile_lastRead = fileinfo.lastModified();
            // Since Qt 5.x null QTimes and QDateTimes are invalid - and might not
            // work as expected - so test for validity of the test_date value as well
            if ((!test_date.isValid()) || profile_lastRead > test_date) {
                test_date = profile_lastRead;
                toselectProfileName = profileName;
                toselectRow = i;
            }
        }
        if (!onlyShownPredefinedProfiles.isEmpty() && profileName == onlyShownPredefinedProfiles.first()) {
            predefined_profile_row = i;
        }
    }

    if (firstMudletLaunch) {
        if (onlyShownPredefinedProfiles.isEmpty()) {
            // Select the tutorial profile on first launch
            for (int i = 0; i < listWidget_profiles->count(); i++) {
                if (listWidget_profiles->item(i)->data(csmNameRole).toString() == qsl("Mudlet Tutorial")) {
                    toselectRow = i;
                    break;
                }
            }
            if (listWidget_profiles->count() == 1 && test_profile_row != 0) {
                // The "My games" tab can show a single profile that has not been
                // saved to its XML yet, so select it to fill in its details
                // instead of leaving the form blank with a game highlighted
                toselectRow = 0;
            }
        } else if (predefined_profile_row >= 0) {
            // If the user is starting one of a MUD's "dedicated" Mudlet versions then
            // select the first of THAT/THOSE predefined one(s) on first launch:
            toselectRow = predefined_profile_row;
        }
    }

    if (toselectRow == -1 && firstOnDiskProfileRow != -1) {
        // Profiles never connected have no dated save to pick from, and the fallbacks above cover only
        // the tutorial, a lone row or a dedicated build's game. With nothing picked, QAbstractItemView makes
        // its first row current but not selected on focus, and the details fill from it with Connect
        // enabled while nothing looks picked. So pick the first row with a profile folder (never self-test).
        toselectRow = firstOnDiskProfileRow;
    }

    if (toselectRow != -1) {
        // this automatic selection must not be taken for the user picking a
        // game, which would dismiss the welcome message shown above
        mProgrammaticProfileSelection = true;
        listWidget_profiles->setCurrentRow(toselectRow);
        mProgrammaticProfileSelection = false;
    }

    // Dedicated single-game builds go straight to their game's profile instead
    // of the Mudlet tutorial invitation, and someone with a history of using
    // Mudlet gets the games list rather than a beginner's invitation - the same
    // call the UI tour makes:
    if (firstMudletLaunch && noSavedProfiles && !mTutorialDismissed && onlyShownPredefinedProfiles.isEmpty() && !mudlet::self()->experiencedMudletPlayer()) {
        // Hide the profile list and show only the tutorial-focused welcome
        widget_topLeft->hide();
        welcome_message->show();
        welcome_message->setDocument(mpInvitationDocument);
        tabWidget_connectionInfo->hide();
        informationArea->hide();
        connect_button->hide();
        offline_button->hide();
        mpSkipToGamesButton->show();
        mpStartTutorialButton->show();
        mpStartTutorialButton->setDefault(true);
        mpStartTutorialButton->setFocus();
        //: Window title of the connection dialog while it shows only the first-launch welcome screen
        setWindowTitle(tr("Welcome to Mudlet"));
        if (isVisible()) {
            fitWelcomeMessageToContents();
        } else {
            mFitWelcomeMessagePending = true;
        }
    }
}

// A dialog that has not been up yet has no laid-out widgets to measure, so a
// first launch takes its invitation sizing from here instead. It has to happen
// before QDialog::showEvent(), which centres the dialog on its parent for the
// size it has at that moment.
void dlgConnectionProfiles::showEvent(QShowEvent* pEvent)
{
    fitGamesListToItsColumns();
    if (mFitWelcomeMessagePending) {
        mFitWelcomeMessagePending = false;
        fitWelcomeMessageToContents();
    }
    QDialog::showEvent(pEvent);
}

// QListView wraps an icon row while the next cell would reach the bounds' last pixel, and takes the style's
// scroll bar extent off those bounds whether or not the bar is up; a styled bar can be wider than that extent
void dlgConnectionProfiles::fitGamesListToItsColumns()
{
    constexpr int columns = 3;
    QListWidget* pList = listWidget_profiles;
    QStyle* pStyle = pList->style();
    int frameAroundContents = 0;
    if (pStyle->styleHint(QStyle::SH_ScrollView_FrameOnlyAroundContents, nullptr, pList)) {
        QStyleOption option;
        option.initFrom(pList);
        frameAroundContents = 2 * pStyle->pixelMetric(QStyle::PM_DefaultFrameWidth, &option, pList);
    }
    QScrollBar* pScrollBar = pList->verticalScrollBar();
    const int wrapRoom = pStyle->pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, pScrollBar) + 1;
    const int scrollBarRoom = qMax(wrapRoom, pScrollBar->sizeHint().width());
    pList->setMinimumWidth(columns * scmChipCellSize.width() + 2 * pList->frameWidth() + scrollBarRoom + frameAroundContents);
}

// A QTextBrowser reports the same size hint whatever it holds, so shrinking the
// dialog around the invitation with adjustSize() alone cuts off its last line
// and leaves a scrollbar, or leaves a blank band under shorter text. Fix its
// height to the text's.
void dlgConnectionProfiles::fitWelcomeMessageToContents()
{
    auto* pDocument = welcome_message->document();
    pDocument->setTextWidth(welcome_message->viewport()->width());
    welcome_message->setFixedHeight(qCeil(pDocument->size().height()) + 2 * welcome_message->frameWidth());
    adjustSize();
}

void dlgConnectionProfiles::setProfileIcon() const
{
    const QStringList defaultGames = TGameDetails::keys();

    for (const QString& profileName : mProfileList) {
        if (profileName.isEmpty()) {
            continue;
        }

        if (hasCustomIcon(profileName)) {
            loadCustomProfile(profileName);
        } else {
            // mProfileList is derived from a filesystem directory, but MacOS is not
            // necessarily case preserving for file names so any tests on them
            // should be case insensitive
            // skip creating icons for default MUDs as they are already created above
            if (defaultGames.contains(profileName, Qt::CaseInsensitive)) {
                continue;
            }

            // This will instantiate a new QListWidgetItem for the profile:
            generateCustomProfile(profileName);
        }
    }
}

bool dlgConnectionProfiles::hasCustomIcon(const QString& profileName) const
{
    return QFileInfo::exists(MudletApp::getMudletPath(enums::profileDataItemPath, profileName, qsl("profileicon")));
}

void dlgConnectionProfiles::loadCustomProfile(const QString& profileName) const
{
    auto pItem = new QListWidgetItem();
    setItemName(pItem, profileName);

    const bool iconLoaded = setCustomIcon(profileName, pItem);
    setItemTooltip(pItem, getDescription(profileName), iconLoaded);
    listWidget_profiles->addItem(pItem);
}

// hasCustomIcon() only checks the file exists, so an empty or non-image one still reaches here
bool dlgConnectionProfiles::setCustomIcon(const QString& profileName, QListWidgetItem* profile) const
{
    const auto profileIconPath = MudletApp::getMudletPath(enums::profileDataItemPath, profileName, qsl("profileicon"));
    const QPixmap pixmap(profileIconPath);
    if (pixmap.isNull()) {
        qWarning() << profileName << "has an icon file that could not be read:" << profileIconPath;
        profile->setIcon(customIcon(profileName, getCustomColor(profileName)));
        return false;
    }

    profile->setIcon(chipIcon(pixmap, devicePixelRatioF()));
    return true;
}

// The list draws an entry as its icon alone, so one whose icon failed gets a name plate instead
// of an invisible row, and its tooltip says why
void dlgConnectionProfiles::setItemTooltip(QListWidgetItem* pItem, const QString& description, const bool iconLoaded) const
{
    QStringList lines;
    if (!description.isEmpty()) {
        // Plain text going into a rich-text tooltip: unescaped markup would be acted on and could
        // swallow the warning line below
        lines << description.toHtmlEscaped();
    }
    if (!iconLoaded) {
        //: Tooltip line on an entry in the connection dialog's games list whose icon file is present but cannot be read, so a plate with the entry's name is drawn in its place
        lines << tr("This entry's artwork could not be read, so its name is shown instead.");
    }
    if (!lines.isEmpty()) {
        // The wrapper makes Qt::mightBeRichText() pick rich text whatever the description holds
        pItem->setToolTip(utils::richText(lines.join(qsl("<br>"))));
    }
}

// When a profile is renamed, migrate password storage to the new profile
void dlgConnectionProfiles::migrateSecuredPassword(const QString& oldProfile, const QString& newProfile)
{
    const auto& password = character_password_entry->text().trimmed();

    deleteSecurePassword(oldProfile);

    // Only store the password if it's not empty
    if (!password.isEmpty()) {
        writeSecurePassword(newProfile, password);
    }
}

std::optional<QColor> getCustomColor(const QString& profileName)
{
    auto profileColorPath = MudletApp::getMudletPath(enums::profileDataItemPath, profileName, qsl("profilecolor"));
    if (QFileInfo::exists(profileColorPath)) {
        QFile file(profileColorPath);
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            return std::nullopt;
        }

        QTextStream in(&file);
        const QString colorString = in.readLine();
        QColor color(colorString);
        if (color.isValid()) {
            return {color};
        }
    }
    return std::nullopt;
}

void dlgConnectionProfiles::generateCustomProfile(const QString& profileName) const
{
    auto pItem = new QListWidgetItem();
    setItemName(pItem, profileName);
    pItem->setIcon(customIcon(profileName, getCustomColor(profileName)));
    listWidget_profiles->addItem(pItem);
}

// fillout_form() destroys and rebuilds every item, so callers that have let the
// event loop run cannot hold on to one.
void dlgConnectionProfiles::setIconOfListedProfile(const QString& profileName, const QIcon& icon) const
{
    const auto pItems = findData(*listWidget_profiles, profileName, csmNameRole);
    if (pItems.isEmpty()) {
        return;
    }
    setListedIcon(pItems.first(), icon);
}

// Empty when nothing is selected. The context-menu actions re-check rather than
// trust slot_profileContextMenu(): menu.exec() runs a nested event loop, and the
// profile-copy completion handler calls fillout_form() from it, which can clear
// the selection - or leave a different profile current, in which case the action
// still mis-targets. Only the crash of acting on nothing is handled here.
QString dlgConnectionProfiles::selectedProfileName() const
{
    const auto* pItem = listWidget_profiles->currentItem();
    return pItem ? pItem->data(csmNameRole).toString() : QString();
}

void dlgConnectionProfiles::slot_profileContextMenu(QPoint pos)
{
    // "My games" on a fresh install lists nothing, so nothing is current
    const auto profileName = selectedProfileName();
    if (profileName.isEmpty()) {
        return;
    }

    const QPoint globalPos = listWidget_profiles->mapToGlobal(pos);

    QMenu menu;
    const bool customIconSet = hasCustomIcon(profileName);
    if (!customIconSet) {
        menu.addAction(QIcon(":/icons/mudlet_main_16px.png"),
                       //: Set a custom picture to show for the profile in the connection dialog
                       tr("Set custom icon"),
                       this,
                       &dlgConnectionProfiles::slot_setCustomIcon);
        menu.addAction(QIcon(":/icons/mudlet_main_16px.png"),
                       //: Set a custom color to show for the profile in the connection dialog
                       tr("Set custom color"),
                       this,
                       &dlgConnectionProfiles::slot_setCustomColor);
    }
    if (customIconSet || getCustomColor(profileName)) {
        //: Reset the custom picture or color for this profile in the connection dialog and show the default one instead
        menu.addAction(tr("Reset icon"), this, &dlgConnectionProfiles::slot_resetCustomIcon);
    }

    // Built per call, out of the style pass's reach
    menu.setStyleSheet(uiDesign::menuStyleSheet(uiDesign::themeTokens()));
    uiDesign::letPopupsTakeTheFieldsCorner(&menu);

    menu.exec(globalPos);
}

void dlgConnectionProfiles::slot_setCustomIcon()
{
    const auto profileName = selectedProfileName();
    if (profileName.isEmpty()) {
        return;
    }

    QSettings& settings = *MudletApp::getQSettings();
    QString lastDir = settings.value("lastFileDialogLocation", QDir::homePath()).toString();

    const QString imageLocation = QFileDialog::getOpenFileName(this, tr("Select custom image for profile (should be 120x30)"), lastDir, tr("Images (%1)").arg(qsl("*.png *.gif *.jpg")));
    if (imageLocation.isEmpty()) {
        return;
    }

    lastDir = QFileInfo(imageLocation).absolutePath();
    settings.setValue("lastFileDialogLocation", lastDir);

    const bool success = MudletApp::setProfileIcon(profileName, imageLocation).first;
    if (!success) {
        return;
    }

    // the file dialog ran a nested event loop, so the current item may have moved
    setIconOfListedProfile(profileName, chipIcon(QPixmap(imageLocation), devicePixelRatioF()));
}
void dlgConnectionProfiles::slot_setCustomColor()
{
    const auto profileName = selectedProfileName();
    if (profileName.isEmpty()) {
        return;
    }
    // theme-fixed: the colour the picker opens on when the profile has none - a value the user is choosing, not chrome
    QColor color = QColorDialog::getColor(getCustomColor(profileName).value_or(QColor(255, 255, 255)));
    if (color.isValid()) {
        auto profileColorPath = MudletApp::getMudletPath(enums::profileDataItemPath, profileName, qsl("profilecolor"));
        QSaveFile file(profileColorPath);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
            qWarning() << "dlgConnectionProfiles: failed to open profile color file for writing:" << file.errorString();
            return;
        }
        auto colorName = color.name();
        file.write(colorName.toUtf8(), colorName.length());
        if (!file.commit()) {
            qDebug() << "dlgConnectionProfiles::slot_setCustomColor: error saving custom icon color: " << file.errorString();
        }
        setIconOfListedProfile(profileName, customIcon(profileName, {color}));
    }
}
void dlgConnectionProfiles::slot_resetCustomIcon()
{
    const auto profileName = selectedProfileName();
    if (profileName.isEmpty()) {
        return;
    }

    const bool success = MudletApp::resetProfileIcon(profileName).first;
    if (!success) {
        return;
    }
    const QString profileColorPath = MudletApp::getMudletPath(enums::profileDataItemPath, profileName, qsl("profilecolor"));
    if (QFileInfo::exists(profileColorPath) && !QFile::remove(profileColorPath)) {
        // no return: the picture is already gone, so the list still has to be redrawn
        qWarning() << "dlgConnectionProfiles::slot_resetCustomIcon: couldn't remove custom color file" << profileColorPath;
    }

    auto currentRow = listWidget_profiles->currentRow();
    fillout_form();
    listWidget_profiles->setCurrentRow(currentRow);
}

void dlgConnectionProfiles::slot_cancel()
{
    // QDialog::Rejected is the enum value (= 0) return value for a "cancelled"
    // outcome...
    QDialog::done(QDialog::Rejected);
}

// QFile::copy() keeps the source's mode, so the copy of a password file left open to other
// accounts would be open too
static void narrowCopiedSecrets(const QString& profile)
{
    const QDir profileDir(MudletApp::getMudletPath(enums::profileHomePath, profile));
    for (const QString& item : profileDir.entryList(QDir::Files | QDir::Hidden)) {
        if (MudletApp::profileDataItemHoldsSecret(item)) {
            SecureStringUtils::restrictFileToOwner(profileDir.filePath(item));
        }
    }
}

void dlgConnectionProfiles::slot_copyProfile()
{
    if (queueCopyBehindPasswordRead(&dlgConnectionProfiles::slot_copyProfile)) {
        return;
    }

    mCopyingProfile = true;

    QString profile_name;
    QString oldname;
    QListWidgetItem* pItem;
    const auto oldPassword = character_password_entry->text();
    const CopiedProfileData data = captureProfileData();

    if (!copyProfileWidget(profile_name, oldname, pItem)) {
        mCopyingProfile = false;
        return;
    }

    // A default profile (one of the predefined games) only exists in memory, so
    // there is no folder to copy on-disk. Persist the displayed connection data
    // into the new profile the same way saving a profile does, so the copy is
    const QDir dir(MudletApp::getMudletPath(enums::profileHomePath, oldname));
    if (!dir.exists()) {
        saveDefaultProfileCopy(profile_name, data, oldPassword);
        return;
    }

    QApplication::setOverrideCursor(Qt::BusyCursor);
    mpCopyProfile->setText(tr("Copying..."));
    mpCopyProfile->setEnabled(false);
    auto future = QtConcurrent::run(dlgConnectionProfiles::copyFolder, MudletApp::getMudletPath(enums::profileHomePath, oldname), MudletApp::getMudletPath(enums::profileHomePath, profile_name));
    auto watcher = new QFutureWatcher<bool>(this);
    connect(watcher, &QFutureWatcher<bool>::finished, this, [this, profile_name, oldname, oldPassword, watcher]() {
        narrowCopiedSecrets(profile_name);
        const bool copiedAll = watcher->result();
        if (!mProfileList.contains(profile_name)) {
            mProfileList << profile_name;
        }

        writeCatalogDetailsTheFolderLacks(profile_name, oldname);

        // The copy takes every file in the profile directory, and the saved sign-in's record is one
        // of them now that it lives there. Its token is not: that is filed under the profile it was
        // saved for, so the copy would carry an account and a provider with nothing behind them and
        // ask the game to sign that account in again. A copy starts with no saved sign-in, which is
        // what it had before the record moved out of the credential store.
        QFile::remove(GMCPAuthenticator::savedSignInRecordPath(profile_name));

        // The dialog stays usable while the copy runs, and switching the games
        // tab calls fillout_form(), which destroys every item - including the
        // one made for this copy. Hence look it up by name rather than hold it.
        auto pCopiedItems = findData(*listWidget_profiles, profile_name, csmNameRole);
        if (pCopiedItems.isEmpty()) {
            // that rebuild scanned the profiles directory before the copy
            // landed in it
            fillout_form();
            pCopiedItems = findData(*listWidget_profiles, profile_name, csmNameRole);
        }
        if (!pCopiedItems.isEmpty()) {
            auto* pCopiedItem = pCopiedItems.first();
            // A quick copy refills within slot_itemClicked()'s double-click guard of its first pick
            const QScopedValueRollback programmaticSelection(mProgrammaticProfileSelection, true);
            if (listWidget_profiles->currentItem() == pCopiedItem) {
                slot_itemClicked(pCopiedItem);
            } else {
                // reaches slot_itemClicked() through currentItemChanged
                listWidget_profiles->setCurrentItem(pCopiedItem);
            }
            // slot_itemClicked() cleared copyProfileWidget()'s selection, which lets typing rename the copy
            profile_name_entry->selectAll();
        }

        // restore the password, which won't be copied by the disk copy if stored in the credential manager
        // Temporarily block textChanged signal to avoid triggering save on programmatic setText
        {
            const QSignalBlocker blocker(character_password_entry);
            character_password_entry->setText(oldPassword);
        }

        if (MudletApp::storingPasswordsSecurely() && !oldPassword.trimmed().isEmpty()) {
            writeSecurePassword(profile_name, oldPassword);
        }
        mCopyingProfile = false;
        mpCopyProfile->setText(tr("Copy"));
        mpCopyProfile->setEnabled(true);
        QApplication::restoreOverrideCursor();
        validateProfile();
        // after validateProfile(), which clears the notification area
        if (!copiedAll) {
            //: Shown in the connection dialog when copying a profile could not copy all of its files, e.g. as the disk is full or the profiles folder is read-only
            showNotification(tr("Could not copy all of the profile's files, so the copy is incomplete."), notificationAreaIconLabelError);
        }
        watcher->deleteLater();
    });
    watcher->setFuture(future);
}

// A catalog game's folder holds only the details the player changed, and a copied or renamed
// profile's own name will not find the rest in the catalog
void dlgConnectionProfiles::writeCatalogDetailsTheFolderLacks(const QString& profileName, const QString& catalogName)
{
    const auto it = TGameDetails::findGame(catalogName);
    if (it == TGameDetails::scmDefaultGames.end()) {
        return;
    }

    const QList<QPair<QString, QString>> details{{qsl("url"), (*it).hostUrl},
                                                 {qsl("port"), QString::number((*it).port)},
                                                 {qsl("ssl_tsl"), QString::number((*it).tlsEnabled ? Qt::Checked : Qt::Unchecked)},
                                                 {qsl("description"), (*it).description},
                                                 {qsl("website"), (*it).websiteInfo}};
    for (const auto& [item, value] : details) {
        if (!value.isEmpty() && readProfileData(profileName, item).isEmpty()) {
            writeProfileData(profileName, item, value);
        }
    }
}

dlgConnectionProfiles::CopiedProfileData dlgConnectionProfiles::captureProfileData() const
{
    return {host_name_entry->text(), port_entry->text(), port_ssl_tsl->isChecked() ? Qt::Checked : Qt::Unchecked, login_entry->text(), website_entry->text(), mud_description_textedit->toPlainText()};
}

// Copying a default profile (one of the predefined games) has nothing to copy
// on-disk, because such profiles only exist in memory until saved. Create the
// new profile's folder and persist the captured connection data, so the copy is
// a faithful, functional profile that survives reopening the connection screen.
// url/port/SSL go through the same writers used when saving a profile; the
// remaining fields are written directly.
void dlgConnectionProfiles::saveDefaultProfileCopy(const QString& profileName, const CopiedProfileData& data, const QString& oldPassword)
{
    const QDir dir;
    if (!dir.mkpath(MudletApp::getMudletPath(enums::profileHomePath, profileName))) {
        notificationArea->show();
        notificationAreaIconLabelWarning->show();
        notificationAreaIconLabelError->hide();
        notificationAreaIconLabelInformation->hide();
        notificationAreaMessageBox->show();
        notificationAreaMessageBox->setText(tr("Could not create the new profile folder on your computer."));
        mCopyingProfile = false;
        return;
    }

    mProfileList << profileName;
    // keep the copying flag up to the end: it stops the re-selection below
    // from blanking the password field and stops validateProfile() from
    // flagging the half-filled intermediate states
    mCopyingProfile = true;

    // the copy now exists on disk, so rebuilding the list shows it like any
    // other saved profile - on a fresh install this also swaps the welcome
    // message for the connection details, which would otherwise leave the
    // copy invisible - then select it and fill in its details
    fillout_form();
    const auto pCopiedItems = findData(*listWidget_profiles, profileName, csmNameRole);
    if (!pCopiedItems.isEmpty()) {
        listWidget_profiles->setCurrentItem(pCopiedItems.first());
    }

    {
        const QSignalBlocker nameBlocker(profile_name_entry);
        const QSignalBlocker urlBlocker(host_name_entry);
        const QSignalBlocker portBlocker(port_entry);
        const QSignalBlocker sslBlocker(port_ssl_tsl);
        const QSignalBlocker loginBlocker(login_entry);
        profile_name_entry->setText(profileName);
        host_name_entry->setText(data.host);
        port_entry->setText(data.port);
        port_ssl_tsl->setChecked(data.sslTsl == Qt::Checked);
        login_entry->setText(data.login);
        website_entry->setText(data.website);
        website_entry->setVisible(!data.website.isEmpty());
        mud_description_textedit->setPlainText(data.description);
    }
    slot_updateUrl(data.host);
    slot_updatePort(data.port);
    slot_updateSslTslPort(data.sslTsl);
    if (!data.login.isEmpty()) {
        writeProfileData(profileName, qsl("login"), data.login);
    }
    if (!data.website.isEmpty()) {
        writeProfileData(profileName, qsl("website"), data.website);
    }
    if (!data.description.isEmpty()) {
        writeProfileData(profileName, qsl("description"), data.description);
    }
    {
        const QSignalBlocker blocker(character_password_entry);
        character_password_entry->setText(oldPassword);
    }
    if (MudletApp::storingPasswordsSecurely() && !oldPassword.trimmed().isEmpty()) {
        writeSecurePassword(profileName, oldPassword);
    }
    mCopyingProfile = false;
    // validateProfile() clears the notification area, which would hide a detail of the copy that could not be saved
    const auto unsavedChange = mUnsavedChange;
    const QString unsavedMessage = notificationAreaMessageBox->text();
    if (validateProfile() && !unsavedChange.first.isEmpty()) {
        showUnsavedChange(unsavedMessage, unsavedChange.first, unsavedChange.second);
    }
}

void dlgConnectionProfiles::slot_importProfiles()
{
    //: Title of the file picker for importing profiles
    const QString fileName = QFileDialog::getOpenFileName(this,
                                                          tr("Import profiles"),
                                                          QDir::homePath(),
                                                          //: File type filter in the file picker for importing profiles
                                                          tr("Profile archives (*.zip);;All files (*)"));
    if (!fileName.isEmpty()) {
        importProfilesFrom(fileName);
    }
}

namespace {

// One removal at a time, as a CredentialManager runs only one operation
void removeStoredPasswords(QPointer<CredentialManager> manager, QList<std::pair<QString, QString>> pending, std::function<void()> then)
{
    if (!manager || pending.isEmpty()) {
        if (manager) {
            manager->deleteLater();
        }
        then();
        return;
    }
    const auto next = pending.takeFirst();
    manager->removePassword(next.first, next.second, [manager, pending, then, next](bool success, const QString& errorMessage) {
        if (!success) {
            qWarning() << "dlgConnectionProfiles: Failed to clear the" << next.second << "password left under the imported profile's name" << next.first << ":" << errorMessage;
        }
        removeStoredPasswords(manager, pending, then);
    });
}

} // namespace

void dlgConnectionProfiles::importProfilesFrom(const QString& archivePathFileName)
{
    if (mImportingProfiles) {
        return;
    }
    mImportingProfiles = true;
    mpImportProfiles->setEnabled(false);
    //: Shown in place of "Import from file..." in the New button's menu while profiles are being imported
    mpImportProfiles->setText(tr("Importing..."));

    // No busy cursor, unlike copying: closing the dialog takes this watcher with
    // it, and nothing would be left to restore the cursor
    auto watcher = new QFutureWatcher<MudletWebImport::Result>(this);
    connect(watcher, &QFutureWatcher<MudletWebImport::Result>::finished, this, [this, watcher]() {
        const MudletWebImport::Result result = watcher->result();
        watcher->deleteLater();
        if (result.error.isEmpty() && MudletApp::storingPasswordsSecurely()) {
            // A profile folder deleted outside Mudlet leaves its passwords stored under its name, which an import may take
            QList<std::pair<QString, QString>> stale;
            for (const auto& name : result.profiles) {
                stale.append({name, qsl("character")});
                stale.append({name, qsl("proxy")});
            }
            removeStoredPasswords(new CredentialManager(nullptr), stale, [dialog = QPointer<dlgConnectionProfiles>(this), result]() {
                if (dialog) {
                    dialog->finishImport(result);
                }
            });
            return;
        }
        finishImport(result);
    });
    watcher->setFuture(QtConcurrent::run(&MudletWebImport::importArchive, archivePathFileName, MudletApp::getMudletPath(enums::profilesPath), qint64{-1}));
}

void dlgConnectionProfiles::finishImport(const MudletWebImport::Result& result)
{
    mImportingProfiles = false;
    mpImportProfiles->setEnabled(true);
    //: Second action of the split button that adds a profile: adds profiles from a .zip file
    mpImportProfiles->setText(tr("Import from file..."));

    if (!result.error.isEmpty()) {
        //: Title of the message shown when importing profiles fails
        QMessageBox::warning(this, tr("Import profiles"), result.error);
        return;
    }

    // They are the player's own now, and easier found there than in the whole catalog
    if (mpTabBar->isVisible() && mpTabBar->currentIndex() != scmMyGamesTab) {
        mpTabBar->setCurrentIndex(scmMyGamesTab);
    } else {
        fillout_form();
    }
    const auto imported = findData(*listWidget_profiles, result.profiles.constFirst(), csmNameRole);
    if (!imported.isEmpty()) {
        if (listWidget_profiles->currentItem() == imported.constFirst()) {
            slot_itemClicked(imported.constFirst());
        } else {
            listWidget_profiles->setCurrentItem(imported.constFirst());
        }
    }

    QStringList names;
    for (const auto& name : result.profiles) {
        names.append(qsl("<li>%1</li>").arg(name.toHtmlEscaped()));
    }
    //: Shown after importing profiles; %1 lists the profiles that were added. Connect is the button that starts playing.
    QString message = tr("<p>Added to your profiles:</p><ul>%1</ul><p>Pick one and click <b>Connect</b> to play.</p>").arg(names.join(QString()));
    if (!result.warnings.isEmpty()) {
        QStringList warnings;
        for (const auto& warning : result.warnings) {
            warnings.append(qsl("<li>%1</li>").arg(warning.toHtmlEscaped()));
        }
        //: Shown after importing profiles, below the list of what was added; %1 lists what could not be brought over.
        message += tr("<p>Please note:</p><ul>%1</ul>").arg(warnings.join(QString()));
    }
    //: Title of the message shown after importing profiles
    const QString title = tr("Profiles imported");
    if (result.warnings.isEmpty()) {
        QMessageBox::information(this, title, message);
    } else {
        QMessageBox::warning(this, title, message);
    }
}

void dlgConnectionProfiles::dragEnterEvent(QDragEnterEvent* event)
{
    const QList<QUrl> urls = event->mimeData()->urls();
    // Anything local is taken, so that dropping the wrong thing is explained rather than ignored
    if (!mImportingProfiles && !urls.isEmpty() && std::all_of(urls.cbegin(), urls.cend(), [](const QUrl& url) {
            return url.isLocalFile();
        })) {
        event->acceptProposedAction();
        return;
    }
    QDialog::dragEnterEvent(event);
}

void dlgConnectionProfiles::dropEvent(QDropEvent* event)
{
    const QList<QUrl> urls = event->mimeData()->urls();
    if (urls.isEmpty() || !urls.constFirst().isLocalFile()) {
        QDialog::dropEvent(event);
        return;
    }
    event->acceptProposedAction();
    const QString fileName = urls.constFirst().toLocalFile();
    if (urls.size() == 1 && QFileInfo(fileName).isFile() && fileName.endsWith(qsl(".zip"), Qt::CaseInsensitive)) {
        importProfilesFrom(fileName);
        return;
    }
    //: Title of the message shown when importing profiles fails
    const QString title = tr("Import profiles");
    //: Shown when something other than one .zip file is dropped on the Connect window. Safari and Finder name what macOS users see.
    const QString message = tr("Drop one .zip file exported from Mudlet, Mudlet Web or Mudlet for Android. If your browser unpacked it into a folder (Safari does), "
                               "compress that folder into a .zip first - in Finder, right-click it and choose Compress - then drop the .zip.");
    // Not from within the drop: a nested event loop there keeps Explorer or Finder waiting until it closes
    QTimer::singleShot(0, this, [this, title, message]() {
        QMessageBox::information(this, title, message);
    });
}

void dlgConnectionProfiles::slot_copyOnlySettingsOfProfile()
{
    if (queueCopyBehindPasswordRead(&dlgConnectionProfiles::slot_copyOnlySettingsOfProfile)) {
        return;
    }

    QString profile_name;
    QString oldname;
    QListWidgetItem* pItem;
    const auto oldPassword = character_password_entry->text();
    const CopiedProfileData data = captureProfileData();
    // A full copy may still be running and owns the flag until it finishes
    const bool fullCopyRunning = mCopyingProfile;
    const bool securePasswords = MudletApp::storingPasswordsSecurely();
    // With secure storage the copy's password slot is still empty, so selecting the copy must not blank the field and read it;
    // without, the "password" file the copy takes is what should be read back
    if (securePasswords) {
        mCopyingProfile = true;
    }
    if (!copyProfileWidget(profile_name, oldname, pItem)) {
        mCopyingProfile = fullCopyRunning;
        return;
    }
    const QDir oldProfileDir(MudletApp::getMudletPath(enums::profileHomePath, oldname));
    if (!oldProfileDir.exists()) {
        saveDefaultProfileCopy(profile_name, data, oldPassword);
        mCopyingProfile = fullCopyRunning;
        return;
    }

    const QDir newProfileDir(MudletApp::getMudletPath(enums::profileHomePath, profile_name));
    newProfileDir.mkpath(newProfileDir.path());
    if (!newProfileDir.exists()) {
        qWarning().nospace().noquote() << "dlgConnectionProfiles::slot_copyOnlySettingsOfProfile() ERROR - could not create \"" << newProfileDir.path() << "\".";
        mCopyingProfile = fullCopyRunning;
        // selects another profile, which shows its own details in place of the source's still in the form
        delete pItem;
        //: Shown in the connection dialog when "Copy settings only" could not create the folder for the new profile
        showNotification(tr("Could not create the new profile folder on your computer."), notificationAreaIconLabelError);
        return;
    }

    // copy relevant profile files
    for (const QString& file : {qsl("url"), qsl("port"), qsl("ssl_tsl"), qsl("password"), qsl("login"), qsl("description")}) {
        auto filePath = qsl("%1/%2").arg(MudletApp::getMudletPath(enums::profileHomePath, oldname), file);
        auto newFilePath = qsl("%1/%2").arg(MudletApp::getMudletPath(enums::profileHomePath, profile_name), file);
        QFile::copy(filePath, newFilePath);
    }
    narrowCopiedSecrets(profile_name);

    writeCatalogDetailsTheFolderLacks(profile_name, oldname);
    copyProfileSettingsOnly(oldname, profile_name);

    mProfileList << profile_name;
    {
        // copyProfileWidget() picked this item a moment ago, so the double-click guard would drop this refill
        const QScopedValueRollback programmaticSelection(mProgrammaticProfileSelection, true);
        slot_itemClicked(pItem);
        profile_name_entry->selectAll();
    }

    mCopyingProfile = fullCopyRunning;
    // before the password is saved, as it clears the notification a failed save shows
    validateProfile();
    // the "password" file copied above only holds it when passwords are not stored securely
    if (securePasswords && !oldPassword.trimmed().isEmpty()) {
        writeSecurePassword(profile_name, oldPassword);
    }
}

/*static*/ QString dlgConnectionProfiles::nameForCopy(const QString& name, const QStringList& takenNames)
{
    qsizetype digitsStart = name.size();
    while (digitsStart > 0 && name.at(digitsStart - 1) >= u'0' && name.at(digitsStart - 1) <= u'9') {
        --digitsStart;
    }

    QString stem = name;
    qulonglong number = 0;
    qsizetype width = 0;
    const qsizetype digitCount = name.size() - digitsStart;
    // Counting on past every taken name cannot overflow from 18 digits; a longer number stays in the stem
    if (digitCount > 0 && digitCount <= 18) {
        stem = name.first(digitsStart);
        number = name.sliced(digitsStart).toULongLong();
        width = digitCount;
    }

    QString candidate;
    do {
        candidate = stem + QString::number(++number).rightJustified(width, u'0');
    } while (takenNames.contains(candidate, Qt::CaseInsensitive) || signInRemovalPending(candidate));
    return candidate;
}

bool dlgConnectionProfiles::copyProfileWidget(QString& profile_name, QString& oldname, QListWidgetItem*& pItem) const
{
    profile_name = profile_name_entry->text().trimmed();
    oldname = profile_name;
    if (profile_name.isEmpty()) {
        return false;
    }

    profile_name = nameForCopy(profile_name, mProfileList);

    pItem = new (std::nothrow) QListWidgetItem();
    if (!pItem) {
        return false;
    }
    setItemName(pItem, profile_name);

    // add the new widget in
    listWidget_profiles->addItem(pItem);
    pItem->setIcon(customIcon(profile_name, std::nullopt));
    listWidget_profiles->setCurrentItem(pItem);

    profile_name_entry->setText(profile_name);
    profile_name_entry->setFocus();
    profile_name_entry->selectAll();
    profile_name_entry->setReadOnly(false);
    host_name_entry->setReadOnly(false);
    port_entry->setReadOnly(false);

    return true;
}

void dlgConnectionProfiles::copyProfileSettingsOnly(const QString& oldname, const QString& newname)
{
    const QDir oldProfiledir(MudletApp::getMudletPath(enums::profileXmlFilesPath, oldname));
    const QDir newProfiledir(MudletApp::getMudletPath(enums::profileXmlFilesPath, newname));
    newProfiledir.mkpath(newProfiledir.absolutePath());
    // Only copy from a real profile save (*.xml): the newest file of any name could
    // be a leftover QSaveFile temporary from an interrupted save (e.g. "....xml.AbCdEf")
    QStringList entries = oldProfiledir.entryList(QStringList{qsl("*.xml")}, QDir::Files | QDir::NoDotAndDotDot, QDir::Time);
    if (entries.empty()) {
        return;
    }

    auto copySettingsFromFile = oldProfiledir.absoluteFilePath(entries.first());

    pugi::xml_document newProfileXml;
    if (extractSettingsFromProfile(newProfileXml, copySettingsFromFile)) {
        saveProfileCopy(newProfiledir, newProfileXml);
    }
}

bool dlgConnectionProfiles::extractSettingsFromProfile(pugi::xml_document& newProfile, const QString& copySettingsFrom)
{
    pugi::xml_document oldProfile;
    pugi::xml_parse_result const result = oldProfile.load_file(copySettingsFrom.toUtf8().constData());
    if (!result) {
        qWarning() << "dlgConnectionProfiles::copyProfileSettingsOnly() ERROR: couldn't parse" << copySettingsFrom;
        qWarning() << "Parse error: " << result.description() << ", character pos= " << result.offset;
        return false;
    }

    // write header
    auto declaration = newProfile.prepend_child(pugi::node_declaration);
    declaration.append_attribute("version") = "1.0";
    declaration.append_attribute("encoding") = "UTF-8";
    newProfile.append_child(pugi::node_doctype).set_value("MudletPackage");

    // copy /MudletPackage attributes
    auto mudletPackage = newProfile.append_child("MudletPackage");
    const auto attributeNodes = oldProfile.select_nodes("/MudletPackage/attribute::*");
    for (pugi::xpath_node_set::const_iterator it = attributeNodes.begin(); it != attributeNodes.end(); ++it) {
        auto node = *it;
        mudletPackage.append_attribute(node.attribute().name()) = node.attribute().value();
    }

    // remove installed packages/modules
    const auto hostPackageResults = oldProfile.select_nodes("/MudletPackage/HostPackage");
    pugi::xml_node const hostPackage = hostPackageResults.first().node();
    auto host = hostPackage.child("Host");
    host.remove_child("mInstalledPackages");
    host.remove_child("mInstalledModules");

    // copy in the /Mudlet/HostPackage
    mudletPackage.append_copy(hostPackage);
    return true;
}

// The writer a profile save uses: pugixml's own save leaves a carriage return raw, which the reader takes for a line ending.
// It logs a failure with the file name and the reason itself.
void dlgConnectionProfiles::saveProfileCopy(const QDir& newProfiledir, const pugi::xml_document& newProfileXml) const
{
    XMLexport::saveXmlDocToFile(newProfiledir.absoluteFilePath(qsl("Copied profile (settings only).xml")), newProfileXml);
}

void dlgConnectionProfiles::loadProfile(bool alsoConnect)
{
    const QString profile_name = profile_name_entry->text().trimmed();

    if (profile_name.isEmpty()) {
        return;
    }

    // Check if the host already exists before calling mudlet::loadProfile()
    Host* pHostBeforeLoad = HostManager::self()->getHost(profile_name);
    bool hostExistedBefore = (pHostBeforeLoad != nullptr);

    if (pHostBeforeLoad) {
        // An open profile read these as it loaded, and its automatic login takes them from it at each connection
        pHostBeforeLoad->setLogin(login_entry->text().trimmed());
        const QString password = character_password_entry->text();
        if (character_password_entry->isModified()) {
            pHostBeforeLoad->setPassTypedByPlayer(password);
        } else if (!password.isEmpty()) {
            // Filled in from the store, not typed; one the dialog left empty may only mean the store could not be read here
            pHostBeforeLoad->setPassFilledInByDialog(password);
        }
    }

    Host* pHost = mudlet::self()->loadProfile(profile_name, alsoConnect, profile_history->currentData().toString());

    // overwrite the generic profile with user supplied name, url and login information
    if (pHost) {
        Host* pActiveHost = mudlet::self()->getActiveHost();

        if (pActiveHost && pActiveHost->getName() == profile_name) {
            // Skip reconnect if mudlet::loadProfile already connected for existing hosts
            if (alsoConnect && hostExistedBefore) {
                QDialog::accept();
                return;
            }
            // Reconnect to the active profile
            pActiveHost->mTelnet.reconnect();
            QDialog::accept();
            return;
        }

        // Skip signal emission if mudlet::loadProfile already handled the connection
        if (alsoConnect && hostExistedBefore) {
            QDialog::accept();
            return;
        }

        pHost->setName(profile_name);

        if (!host_name_entry->text().trimmed().isEmpty()) {
            pHost->setUrl(host_name_entry->text().trimmed());
        } else {
            slot_updateUrl(pHost->getUrl());
        }

        if (!port_entry->text().trimmed().isEmpty()) {
            pHost->setPort(port_entry->text().trimmed().toInt());
        } else {
            slot_updatePort(QString::number(pHost->getPort()));
        }

        if (const QString saved = readProfileData(profile_name, qsl("ssl_tsl")); saved != mSslTslSeen) {
            port_ssl_tsl->setChecked(saved.toInt() == Qt::Checked);
            mSslTslSeen = saved;
        }
        pHost->mSslTsl = port_ssl_tsl->isChecked();

        if (!character_password_entry->text().trimmed().isEmpty()) {
            pHost->setPass(character_password_entry->text().trimmed());
        }
        // Note: If password field is empty, we don't call slot_updatePassword() because:
        // 1. The host's password was already loaded via Host::loadSecuredPassword()
        // 2. Calling slot_updatePassword with empty password would delete the stored password
        // 3. slot_updatePassword reads profile from list widget which could mismatch

        if (!login_entry->text().trimmed().isEmpty()) {
            pHost->setLogin(login_entry->text().trimmed());
        } else {
            slot_updateLogin(pHost->getLogin());
        }

        // This settings also need to be configured, note that the only time not to
        // save the setting is on profile loading. Only override the default UTF-8
        // encoding if a saved encoding exists:
        const QByteArray savedEncoding = readProfileData(profile_name, qsl("encoding")).toUtf8();
        if (!savedEncoding.isEmpty()) {
            pHost->mTelnet.setEncoding(savedEncoding, false);
        }
        // Needed to ensure setting is correct on start-up:
        pHost->setWideAmbiguousEAsianGlyphs(pHost->getWideAmbiguousEAsianGlyphsControlState());
        pHost->setAutoReconnect(auto_reconnect->isChecked());

        // This also writes the value out to the profile's base directory:
        Discord::self()->setApplicationID(pHost, mDiscordApplicationId);
    }

    emit signal_load_profile(profile_name, alsoConnect);
    QDialog::accept();
}

bool dlgConnectionProfiles::validateProfile()
{
    bool valid = true;

    // don't validate url duplication during copy, as information will already exist when we try to set it
    if (mCopyingProfile) {
        return true;
    }

    // The form is locked while the dialog waits for the keychain, so nothing in it has changed
    // since it was last validated - but a field losing the focus as it is locked still asks, and
    // an answer would hand Connect and Offline back and clear the notice in the middle of the wait
    if (mKeychainWaitShown) {
        return validName && validUrl && validPort;
    }

    validName = true, validPort = true, validUrl = true;
    // Written once at the end: setText() on a corrected field re-enters this function, and the
    // outer pass's reading has to be the one left showing
    QString portState;
    QString hostState;

    clearNotificationArea();

    QListWidgetItem* pItem = listWidget_profiles->currentItem();

    if (pItem) {
        QString name = profile_name_entry->text().trimmed();

        // Only check the characters of a new or edited name: a profile folder
        // already on disk may have been created outside of Mudlet (e.g. by a
        // file manager copying a folder) with characters we would not permit
        // for a new name - such a profile must still be loadable. Comparing
        // against the trimmed item name covers folders with leading/trailing
        // whitespace too, as the entered name always arrives trimmed. Names
        // the rest of Mudlet cannot work with get no exemption: renaming them
        // is worse for the user than a profile whose password never saves.
        // "." and ".." name something that exists without being a profile, so
        // the exemption needs a folder that is genuinely the profile's own.
        const QString selectedName = pItem->data(csmNameRole).toString();
        const QString selectedFolder = profileFolderPath(MudletApp::getMudletPath(enums::profilesPath), selectedName);
        const bool nameIsFolderOnDisk = (name == selectedName.trimmed()) && !selectedFolder.isEmpty() && QDir(selectedFolder).exists();
        const bool nameUnchangedAndOnDisk = nameIsFolderOnDisk && MudletApp::profileNameUsableAsIs(name);
        // Nothing has been typed over the placeholder New puts in the name field yet
        const bool unnamedNewProfile = !nameIsFolderOnDisk && selectedName == tr("new profile name") && name == selectedName;
        const QChar invalidChar = nameUnchangedAndOnDisk ? QChar() : MudletApp::firstInvalidProfileNameChar(name);
        if (!invalidChar.isNull()) {
            notificationAreaIconLabelWarning->show();
            notificationAreaMessageBox->setText(
                    qsl("%1\n%2\n%3\n")
                            .arg(notificationAreaMessageBox->text(), tr("The %1 character is not permitted. Use one of the following:").arg(invalidChar), MudletApp::scmAllowedProfileNameChars));
            name.remove(invalidChar);
            profile_name_entry->setText(name);
            validName = false;
            valid = false;
        } else if (!nameIsFolderOnDisk && !name.isEmpty() && !MudletApp::profileNameUsableAsIs(name)) {
            // Nothing to strip here, unlike the branch above: the characters
            // are all permitted, it is the whole name that cannot be a folder
            notificationAreaIconLabelWarning->show();
            notificationAreaMessageBox->setText(
                    qsl("%1\n%2\n")
                            .arg(notificationAreaMessageBox->text(),
                                 //: Shown when a profile name would not name a folder of its own. Keep the quoted dots as they are, they are literal characters the user typed
                                 tr("A profile name cannot be \".\" or contain \"..\", as those refer to other folders on your computer. Please pick a different name.")));
            validName = false;
            valid = false;
        }

        // see if there is an edit that already uses a similar name
        if ((QString::compare(pItem->data(csmNameRole).toString(), name, Qt::CaseInsensitive) != 0) && mProfileList.contains(name, Qt::CaseInsensitive)) {
            notificationAreaIconLabelError->show();
            notificationAreaMessageBox->setText(qsl("%1\n%2").arg(notificationAreaMessageBox->text(), tr("This profile name is already in use.")));
            validName = false;
            valid = false;
        }

        if (signInRemovalPending(name)) {
            notificationAreaIconLabelError->show();
            notificationAreaMessageBox->setText(
                    qsl("%1\n%2").arg(notificationAreaMessageBox->text(),
                                      //: Shown after a profile is removed, while its saved sign-in is still being deleted from the password store; it clears by itself when that finishes
                                      tr("A profile with this name was just removed, and its saved sign-in is still being deleted. This will clear on its own in a moment.")));
            validName = false;
            valid = false;
        }

        const QString port = port_entry->text().trimmed();
        const bool portIsDigits = port.indexOf(QRegularExpression(qsl("^\\d+$")), 0) != -1;
        if (!port.isEmpty() && !portIsDigits) {
            QString val = port;
            val.chop(1);
            port_entry->setText(val);
            notificationAreaIconLabelError->show();
            notificationAreaMessageBox->setText(qsl("%1\n%2").arg(notificationAreaMessageBox->text(), tr("You have to enter a number. Other characters are not permitted.")));
            portState = qsl("error");
            validPort = false;
            valid = false;
        }

        bool ok;
        const int num = port.trimmed().toInt(&ok);
        // Digits that do not fit an int are too high as well; not 0, which the tutorial's profile is given
        if (portIsDigits && (!ok || (num > 0 && !MudletApp::gamePortUsable(num)))) {
            notificationAreaIconLabelError->show();
            notificationAreaMessageBox->setText(qsl("%1\n%2\n\n")
                                                        .arg(notificationAreaMessageBox->text(),
                                                             //: Shown in the connection dialog when the port typed is too high for one a game server can use
                                                             tr("Port number must be 65535 or less.")));
            portState = qsl("error");
            validPort = false;
            valid = false;
        }

#if defined(QT_NO_SSL)
        port_ssl_tsl->setEnabled(false);
        port_ssl_tsl->setToolTip(utils::richText(tr("Mudlet is not configured for secure connections.")));
        if (port_ssl_tsl->isChecked()) {
            notificationAreaIconLabelError->show();
            notificationAreaMessageBox->setText(qsl("%1\n%2\n\n").arg(notificationAreaMessageBox->text(), tr("Mudlet is not configured for secure connections.")));
            port_ssl_tsl->setEnabled(true);
            validPort = false;
            valid = false;
        }
#else
        if (!QSslSocket::supportsSsl()) {
            if (port_ssl_tsl->isChecked()) {
                notificationAreaIconLabelError->show();
                notificationAreaMessageBox->setText(qsl("%1\n%2\n\n").arg(notificationAreaMessageBox->text(), tr("Mudlet can not load support for secure connections.")));
                validPort = false;
                valid = false;
            }
        } else {
            port_ssl_tsl->setEnabled(true);
            port_ssl_tsl->setToolTip(QString());
        }
#endif

        QUrl check;
        const QString url = host_name_entry->text().trimmed();
        check.setHost(url);

        if (unnamedNewProfile) {
            notificationAreaIconLabelWarning->show();
            notificationAreaMessageBox->setText(qsl("%1\n%2\n\n")
                                                        .arg(notificationAreaMessageBox->text(),
                                                             url.isEmpty()
                                                                     //: Shown in the connection dialog after New, while the profile still has neither a name of its own nor a game server address
                                                                     ? tr("Please enter a name for this profile and the address of the game server to connect to it.")
                                                                     //: Shown in the connection dialog after New, while the profile still has no name of its own
                                                                     : tr("Please enter a name for this profile.")));
            validName = false;
            valid = false;
        } else if (url.isEmpty()) {
            notificationAreaIconLabelWarning->show();
            notificationAreaMessageBox->setText(
                    qsl("%1\n%2\n\n")
                            .arg(notificationAreaMessageBox->text(),
                                 //: Shown in the connection dialog when a profile has no game server address. "Offline" is the dialog's own button and should be translated the same way it is
                                 tr("Please enter the address of the game server to connect to it. Without one this profile can still be opened with the Offline button.")));
        }
        if (url.isEmpty()) {
            hostState = qsl("error");
            validUrl = false;
            valid = false;
        }

        if (!check.isValid()) {
            notificationAreaIconLabelError->show();
            notificationAreaMessageBox->setText(qsl("%1\n%2\n\n%3").arg(notificationAreaMessageBox->text(), tr("Please enter the URL or IP address of the Game server."), check.errorString()));
            hostState = qsl("error");
            validUrl = false;
            valid = false;
        }

        // Need to reject raw IP addresses (of either version 4 or 6 type) as
        // it is very unlikely that the Security Certificates include them as
        // a Host Name.
        if (port_ssl_tsl->isChecked() && (cTelnet::isRawIPv4Address(url) || cTelnet::isRawIPv6Address(url))) {
            notificationAreaIconLabelError->show();
            // As the only tags are not on the first line the default
            // Qt::AutoFormat won't detect that rich-text is present in this text!
            notificationAreaMessageBox->setTextFormat(Qt::RichText);
            /*: Please use two line-feeds after the first line so the second
 line can be italicised and spaced out - if appropriate for
 the locale.*/
            notificationAreaMessageBox->setText(qsl("%1%2\n\n%3")
                                                        .arg(!notificationAreaMessageBox->text().isEmpty() ? notificationAreaMessageBox->text().append(QChar::LineFeed) : QString(),
                                                             tr("Please enter the URL of the Game server.\n\n"
                                                                "<i>SSL/TLS connections require a URL, as an IP address is not a suitable "
                                                                "identifier for the certification of the Game Server.</i>"),
                                                             check.errorString()));
            hostState = qsl("error");
            validUrl = false;
            valid = false;
        }

        setFieldState(port_entry, portState);
        setFieldState(host_name_entry, hostState);

        if (valid) {
            clearNotificationArea();
            validName = true;
            validPort = true;
            validUrl = true;

            if (offline_button) {
                offline_button->setEnabled(true);
                offline_button->setToolTip(utils::richText(tr("Load profile without connecting.")));
                offline_button->setAccessibleDescription(btn_load_enabled_accessDesc);
            }
            if (connect_button) {
                connect_button->setEnabled(true);
                connect_button->setToolTip(QString());
                connect_button->setAccessibleDescription(btn_connect_enabled_accessDesc);
            }
            return true;
        }
        // Each problem above is added between line breaks, which leaves blank lines over and under the words
        notificationAreaMessageBox->setText(notificationAreaMessageBox->text().trimmed());
        if (!notificationAreaMessageBox->text().isEmpty()) {
            notificationArea->show();
            notificationAreaMessageBox->show();
        }
        // Opening a profile needs nothing but a name that can be a folder of
        // its own: Mudlet already opens a profile with no server address
        // (--profile <name> --offline does), and a profile kept for package
        // development, log reading or one whose url file was lost never has
        // one. Refusing those left them listed under My games and unreachable,
        // with nothing said - a disabled button cannot explain itself, as Qt
        // does not deliver a tooltip to one. What is missing is in the
        // notification area above instead.
        if (offline_button) {
            const bool nameUsable = validName && !name.isEmpty();
            offline_button->setEnabled(nameUsable);
            offline_button->setToolTip(utils::richText(nameUsable ? tr("Load profile without connecting.") : tr("Please set a valid profile name before loading.")));
            offline_button->setAccessibleDescription(nameUsable ? btn_load_enabled_accessDesc : btn_connOrLoad_disabled_accessDesc);
        }
        if (connect_button) {
            connect_button->setEnabled(false);
            connect_button->setToolTip(utils::richText(tr("Please set a valid profile name, game server address and the game port before connecting.")));
            connect_button->setAccessibleDescription(btn_connOrLoad_disabled_accessDesc);
        }
        return false;
    }
    return false;
}

// QFile::copy() dates a copy by when it was made on some platforms, and loading a profile or its
// map picks the newest save by that date, which would then be whichever was copied last
static void keepModificationTime(const QString& source, const QString& copy)
{
    const QDateTime modified = QFileInfo(source).lastModified(QTimeZone::UTC);
    QFile file(copy);
    // Not WriteOnly, which would truncate the copy
    if (!file.open(QIODevice::ReadWrite) || !file.setFileTime(modified, QFileDevice::FileModificationTime)) {
        qWarning().noquote() << "dlgConnectionProfiles::copyFolder(...) WARNING - could not give" << copy << "the modification time of" << source << "-" << file.errorString();
    }
}

// credit: http://www.qtcentre.org/archive/index.php/t-23469.html
bool dlgConnectionProfiles::copyFolder(const QString& sourceFolder, const QString& destFolder)
{
    const QDir sourceDir(sourceFolder);
    if (!sourceDir.exists()) {
        return false;
    }

    const QDir destDir(destFolder);
    if (!destDir.exists() && !destDir.mkdir(destFolder)) {
        return false;
    }
    bool copiedAll = true;
    QStringList files = sourceDir.entryList(QDir::Files);
    for (const QString& file : std::as_const(files)) {
        const QString srcName = sourceFolder + QDir::separator() + file;
        const QString destName = destFolder + QDir::separator() + file;
        if (QFile::copy(srcName, destName)) {
            keepModificationTime(srcName, destName);
        } else {
            copiedAll = false;
        }
    }
    files.clear();
    files = sourceDir.entryList(QDir::AllDirs | QDir::NoDotAndDotDot);
    for (const QString& file : std::as_const(files)) {
        const QString srcName = sourceFolder + QDir::separator() + file;
        const QString destName = destFolder + QDir::separator() + file;
        copiedAll = copyFolder(srcName, destName) && copiedAll;
    }
    return copiedAll;
}

// As it is wired to the triggered() signal it is only called that way when
// the user clicks on the action, and not when setChecked() is used.
void dlgConnectionProfiles::slot_togglePasswordVisibility(const bool showPassword)
{
    if (mpAction_revealPassword->isChecked() != showPassword) {
        // This will only be reached and needed by a call NOT prompted by the
        // user clicking on the icon - i.e. either when a different profile is
        // selected or when called from the constructor:
        mpAction_revealPassword->setChecked(showPassword);
    }

    if (mpAction_revealPassword->isChecked()) {
        character_password_entry->setEchoMode(QLineEdit::Normal);
        // In practice I could not get the icon to change based upon supplying
        // different QPixmaps for the QIcon for different states - so let's do it
        // directly:
        mpAction_revealPassword->setIcon(QIcon::fromTheme(qsl("password-show-on"), QIcon(qsl(":/icons/password-show-on.png"))));
        mpAction_revealPassword->setToolTip(utils::richText(tr("Click to hide the password; it will also hide if another profile is selected.")));
    } else {
        character_password_entry->setEchoMode(QLineEdit::Password);
        mpAction_revealPassword->setIcon(QIcon::fromTheme(qsl("password-show-off"), QIcon(qsl(":/icons/password-show-off.png"))));
        mpAction_revealPassword->setToolTip(utils::richText(tr("Click to reveal the password for this profile.")));
    }
}

QList<QListWidgetItem*> dlgConnectionProfiles::findData(const QListWidget& listWidget, const QVariant& what, const int role) const
{
    QList<QListWidgetItem*> results;
    for (int index = 0, total = listWidget.count(); index < total; ++index) {
        if (listWidget.item(index)->data(role) == what) {
            results.append(listWidget.item(index));
        }
    }
    return results;
}

QList<int> dlgConnectionProfiles::findProfilesBeginningWith(const QString& what) const
{
    QList<int> results;
    for (int index = 0, total = listWidget_profiles->count(); index < total; ++index) {
        if (listWidget_profiles->item(index)->data(csmNameRole).toString().startsWith(what, Qt::CaseInsensitive)) {
            results.append(index);
        }
    }
    return results;
}

void dlgConnectionProfiles::setItemName(QListWidgetItem* pI, const QString& name) const
{
    if (!pI) {
        // Avoid any problems should the supplied argument be a nullptr:
        return;
    }

    pI->setData(csmNameRole, name);
    pI->setData(Qt::AccessibleTextRole, item_profile_accessName.arg(name));
    pI->setData(Qt::AccessibleDescriptionRole, item_profile_accessDesc);
}

void dlgConnectionProfiles::setupMudProfile(QListWidgetItem* pItem, const QString& mudServer, const QString& serverDescription, const QString& iconFileName)
{
    setItemName(pItem, mudServer);

    listWidget_profiles->addItem(pItem);
    // Only the "Mudlet self-test" entry has no catalog artwork, and it is deliberately kept out of
    // players' way (https://github.com/Mudlet/Mudlet/issues/6443), so leaving it invisible is fine. Named
    // artwork that won't load gets a name plate and a warning, as nothing else would show it is broken
    bool iconLoaded = true;
    if (hasCustomIcon(mudServer)) {
        iconLoaded = setCustomIcon(mudServer, pItem);
    } else if (const auto customColor = getCustomColor(mudServer)) {
        pItem->setIcon(customIcon(mudServer, customColor));
    } else if (!iconFileName.isEmpty()) {
        if (const QPixmap pixmap(iconFileName); pixmap.isNull()) {
            qWarning() << mudServer << "doesn't have a valid icon";
            iconLoaded = false;
            pItem->setIcon(customIcon(mudServer, getCustomColor(mudServer)));
        } else {
            pItem->setIcon(chipIcon(pixmap, devicePixelRatioF()));
        }
    }
    setItemTooltip(pItem, serverDescription, iconLoaded);
}

QIcon dlgConnectionProfiles::customIcon(const QString& text, const std::optional<QColor>& backgroundColor) const
{
    const qreal ratio = devicePixelRatioF();
    QPixmap background(QSize(scmProfileChipWidth, scmProfileChipHeight) * ratio);
    background.setDevicePixelRatio(ratio);

    const QColor color = backgroundColor.value_or(mCustomIconColors.at(static_cast<int>((qHash(text) * 8131) % mCustomIconColors.count())));
    background.fill(color);

    // Set to one larger than wanted so that do loop can contain the decrementor
    int fontSize = 30;
    QFont font(qsl("Bitstream Vera Sans Mono"), fontSize, QFont::Normal);
    // For an icon of size 120x30 allow 89x29 for the text:
    const QRect textRectangle(0, 0, 89, 29);
    QRect testRect;
    // Really long names will be drawn very small (font size 6) with the ends clipped off:
    do {
        font.setPointSize(--fontSize);
        const QFontMetrics metrics(font);
        testRect = metrics.boundingRect(textRectangle, Qt::AlignCenter | Qt::TextWordWrap, text);
    } while (fontSize > 6 && !textRectangle.contains(testRect));

    { // Enclosed in braces to limit lifespan of QPainter:
        QPainter painter(&background);
        painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
        const QPixmap pixmap(qsl(":/icons/mudlet_main_32px.png"));
        painter.drawPixmap(QRect(5, 5, 20, 20), pixmap);
        // theme-fixed: ink over the icon's own fill, which is the profile's colour rather than the theme's
        if (color.lightness() > 127) {
            painter.setPen(Qt::black);
        } else {
            painter.setPen(Qt::white);
        }
        painter.setFont(font);
        painter.drawText(QRect(30, 0, 90, 30), Qt::AlignCenter | Qt::TextWordWrap, text);
    }
    return QIcon(roundedChip(background, ratio));
}

void dlgConnectionProfiles::clearNotificationArea()
{
    mUnsavedChange = {};
    notificationArea->hide();
    notificationAreaIconLabelWarning->hide();
    notificationAreaIconLabelError->hide();
    notificationAreaIconLabelInformation->hide();
    notificationAreaMessageBox->clear();
}

void dlgConnectionProfiles::clearProfileSearch()
{
    mSearchTextTimer.stop();
    mSearchText.clear();
    for (int i = 0, total = listWidget_profiles->count(); i < total; ++i) {
        listWidget_profiles->item(i)->setFlags(listWidget_profiles->item(i)->flags() | Qt::ItemIsEnabled);
    }
}

bool dlgConnectionProfiles::eventFilter(QObject* obj, QEvent* event)
{
    if (obj == listWidget_profiles && event->type() == QEvent::KeyPress) {
        QKeyEvent* keyEvent = static_cast<QKeyEvent*>(event);
        switch (keyEvent->key()) {
            // Process all the keys that could be used in a profile name,
            // i.e. the "scmAllowedProfileNameChars" list
        default:
            // For other keys handle them as normal:
            return QObject::eventFilter(obj, event);

        case Qt::Key_Escape:
            if (mSearchText.isEmpty()) {
                // A held Escape must not close the dialog once it has cleared a
                // search, nor carry on into it from a window it has just closed
                if (keyEvent->isAutoRepeat()) {
                    return true;
                }
                return QObject::eventFilter(obj, event);
            }
            clearProfileSearch();
            // Eat (filter) this event so it goes no further:
            return true;

        case Qt::Key_Period:
        case Qt::Key_Space:
        case Qt::Key_Underscore:
        case Qt::Key_0:
        case Qt::Key_1:
        case Qt::Key_2:
        case Qt::Key_3:
        case Qt::Key_4:
        case Qt::Key_5:
        case Qt::Key_6:
        case Qt::Key_7:
        case Qt::Key_8:
        case Qt::Key_9:
        case Qt::Key_Minus:
        case Qt::Key_NumberSign:
        case Qt::Key_Ampersand:
        case Qt::Key_ParenLeft:
        case Qt::Key_ParenRight:
        case Qt::Key_A:
        case Qt::Key_B:
        case Qt::Key_C:
        case Qt::Key_D:
        case Qt::Key_E:
        case Qt::Key_F:
        case Qt::Key_G:
        case Qt::Key_H:
        case Qt::Key_I:
        case Qt::Key_J:
        case Qt::Key_K:
        case Qt::Key_L:
        case Qt::Key_M:
        case Qt::Key_N:
        case Qt::Key_O:
        case Qt::Key_P:
        case Qt::Key_Q:
        case Qt::Key_R:
        case Qt::Key_S:
        case Qt::Key_T:
        case Qt::Key_U:
        case Qt::Key_V:
        case Qt::Key_W:
        case Qt::Key_X:
        case Qt::Key_Y:
        case Qt::Key_Z:
            if (keyEvent->modifiers() & ~(Qt::ShiftModifier)) {
                // There is a modifier in play OTHER than the shift one so treat
                // it as normal:
                return QObject::eventFilter(obj, event);
            }

            mSearchTextTimer.stop();
            addLetterToProfileSearch(keyEvent->key());
            // Restart the timeout for another keypress:
            mSearchTextTimer.start();
            // Eat (filter) this event so it goes no further:
            return true;
        }
    }

    // standard event processing
    return QObject::eventFilter(obj, event);
}

void dlgConnectionProfiles::addLetterToProfileSearch(const int key)
{
    if ((key < 0) || (key > 128)) {
        // out of range of normal ASCII keys
        return;
    }

    // As it happens the values for key correspond to those of the corresponding
    // ASCII (upper-case for letters) character codes
    mSearchText.append(QLatin1Char(static_cast<unsigned char>(key)));
    auto indexes = findProfilesBeginningWith(mSearchText);

    if (indexes.isEmpty()) {
        // No matches at all so clearing search term and reset all profiles to
        // be enabled:
        clearProfileSearch();
        return;
    }

    for (int i = 0, total = listWidget_profiles->count(); i < total; ++i) {
        auto flags = listWidget_profiles->item(i)->flags();
        if (indexes.isEmpty() || !indexes.contains(i)) {
            flags &= ~Qt::ItemIsEnabled;
        } else {
            flags |= Qt::ItemIsEnabled;
        }
        listWidget_profiles->item(i)->setFlags(flags);
    }

    listWidget_profiles->setCurrentRow(indexes.first());
}

void dlgConnectionProfiles::schedulePasswordLoad(const QString& profile_name)
{
    // Asynchronously, to avoid event loop issues
    auto* timer = new QTimer(this);
    timer->setSingleShot(true);
    timer->setProperty("profileName", profile_name);
    connect(timer, &QTimer::timeout, this, &dlgConnectionProfiles::slot_loadPasswordAsync);
    timer->start(0ms);
}

void dlgConnectionProfiles::slot_loadPasswordAsync()
{
    if (!sender()) {
        return;
    }

    // Get the profile name from the timer's property
    QTimer* timer = qobject_cast<QTimer*>(sender());
    if (!timer) {
        return;
    }

    const QString profile_name = timer->property("profileName").toString();
    timer->deleteLater();

    if (profile_name.isEmpty()) {
        return;
    }

    if (!mKeychainOperationProfile.isEmpty()) {
        // A second read of the same profile would only duplicate the one in flight; another
        // profile's has to wait for it, as the dialog handles one read at a time
        if (mKeychainOperationProfile != profile_name) {
            qDebug() << "dlgConnectionProfiles: Deferring the password load for" << profile_name << "until the one for" << mKeychainOperationProfile << "has answered";
            mDeferredPasswordLoadProfile = profile_name;
        } else if (!mDeferredPasswordLoadProfile.isEmpty()) {
            qDebug() << "dlgConnectionProfiles: Dropping the deferred password load for" << mDeferredPasswordLoadProfile << "as" << profile_name << "was picked again";
            mDeferredPasswordLoadProfile.clear();
        }
        return;
    }

    if (mDeferredPasswordLoadProfile == profile_name) {
        mDeferredPasswordLoadProfile.clear();
    }

    // Check if this dialog is still valid and the profile is still selected
    const QString currentProfileName = listWidget_profiles->currentItem() ? listWidget_profiles->currentItem()->data(csmNameRole).toString() : QString();
    if (currentProfileName != profile_name) {
        qDebug() << "dlgConnectionProfiles: Dropping the password load for" << profile_name << "as the selection has changed";
        // A Connect or a copy waiting on this load would otherwise wait for good
        const bool copyWaiting = dropPendingCopy(profile_name);
        if (mPendingProfileLoad == profile_name || copyWaiting) {
            abandonPendingProfileLoad();
        }
        return;
    }

    // If secure storage is enabled, try keychain first, then fallback to QSettings
    if (MudletApp::storingPasswordsSecurely()) {
        mKeychainOperationProfile = profile_name;
        auto* credManager = new CredentialManager(this);
        credManager->retrievePassword(
                profile_name,
                "character",
                [this, credManager, profile_name](bool success, const QString& retrievedPassword, const QString& errorMessage, CredentialManager::ReadOutcome outcome) {
                    bool readFailed = outcome == CredentialManager::ReadOutcome::TimedOut || outcome == CredentialManager::ReadOutcome::Unreadable;
#if defined(Q_OS_ANDROID)
                    // as in Host::lookUpSecuredPassword(): on Android Unavailable is a KeyStore error, on a desktop
                    // only the missing keychain service it reports on every read
                    readFailed = readFailed || outcome == CredentialManager::ReadOutcome::Unavailable;
#endif
                    passwordRetrieved(profile_name, success, retrievedPassword, errorMessage, readFailed);

                    credManager->deleteLater();
                },
                this,
                [this, profile_name](bool success, const QString& retrievedPassword, const QString& errorMessage) {
                    passwordArrivedLate(profile_name, success, retrievedPassword, errorMessage);
                });
    } else {
        // Secure storage disabled, use QSettings directly
        loadPasswordFromSettings(profile_name);

        // Check if there's a pending connection waiting
        if (!completePendingProfileLoad(profile_name)) {
            abandonPendingProfileLoad();
        }
        runPendingCopy(profile_name);
    }
}

void dlgConnectionProfiles::passwordRetrieved(const QString& profileName, bool success, const QString& password, const QString& errorMessage, bool readFailed)
{
    const bool profileStillSelected = listWidget_profiles->currentItem() && listWidget_profiles->currentItem()->data(csmNameRole).toString() == profileName;
    bool passwordUnreadable = false;

    // Clear the operation flag first
    mKeychainOperationProfile.clear();

    // Left set until the load runs, so a Connect in between still waits for it; the selection is
    // checked again then
    const QString deferred = mDeferredPasswordLoadProfile;
    if (!deferred.isEmpty()) {
        schedulePasswordLoad(deferred);
    }

    // Check if profile selection has changed while we were waiting
    if (profileStillSelected) {
        if (success) {
            // A read can answer long after the profile was picked, behind a keychain prompt or queued
            // behind another profile's read: whatever the player typed or erased since is theirs
            if (character_password_entry->isModified()) {
                qDebug() << "dlgConnectionProfiles: Keeping the password field as edited while the saved password for" << profileName << "was being read";
            } else {
                // Temporarily block textChanged signal to avoid triggering save on programmatic setText
                {
                    const QSignalBlocker blocker(character_password_entry);
                    character_password_entry->setText(password);
                }

                if (password.isEmpty()) {
                    qDebug() << "dlgConnectionProfiles: Keychain returned empty password for" << profileName;
                } else {
                    // Any lookup stage (keychain formats or the encrypted file) may have answered, and each logs
                    // where it found the password, so this line names no source.
                    qDebug() << "dlgConnectionProfiles: Successfully loaded the saved password for" << profileName;
                }
            }
        } else {
            // Fallback to QSettings only if credential retrieval failed, and only into an empty
            // field: one the keychain answered late for an earlier read has the password already
            if (character_password_entry->text().isEmpty()) {
                loadPasswordFromSettings(profileName);
            }
            qDebug() << "dlgConnectionProfiles: Credential retrieval unsuccessful for" << profileName << "-" << errorMessage;
            passwordUnreadable = character_password_entry->text().isEmpty() && errorMessage == CredentialManager::unreadableFileError(profileName);
        }
    }

    // A Connect waiting on this read stops here, so the warning stays up and the password can be typed.
    // Offline sends no password, so its load goes ahead.
    const bool offlineLoadQueued = mPendingProfileLoad == profileName && !mPendingConnect;
    // A copy waits only to take the password, so one whose read gave none it should have is not made
    const bool noPasswordToCopy = passwordUnreadable || (readFailed && character_password_entry->text().isEmpty());
    if (noPasswordToCopy && dropPendingCopy(profileName)) {
        abandonPendingProfileLoad();
        //: Shown in the connection dialog when a profile was to be copied but its saved password could not be read from the keychain or its file
        showNotification(tr("The saved password for this profile could not be read, so the profile was not copied. Enter the password, then copy the profile again."),
                         notificationAreaIconLabelWarning);
        return;
    }
    if (passwordUnreadable && !offlineLoadQueued) {
        abandonPendingProfileLoad();
        //: Shown in the connection dialog when a password was saved for the profile but its file could not be opened or decrypted, for example because it is damaged
        showNotification(tr("The saved password for this profile could not be read. Please enter it again."), notificationAreaIconLabelWarning);
        return;
    }

    // Check if there's a pending connection waiting for this password load
    // (do this regardless of profile selection state to avoid hanging); one waiting for the deferred
    // load is completed by that load instead
    if (!completePendingProfileLoad(profileName) && (deferred.isEmpty() || mPendingProfileLoad != deferred)) {
        abandonPendingProfileLoad();
    }
    runPendingCopy(profileName);
}

void dlgConnectionProfiles::passwordArrivedLate(const QString& profileName, bool success, const QString& password, const QString& errorMessage)
{
    if (!success) {
        qDebug() << "dlgConnectionProfiles: Credential retrieval that had timed out was answered unsuccessfully for" << profileName << "-" << errorMessage;
        return;
    }

    // A password typed in the meantime is the user's; anything else came from a store, and may be the
    // encrypted file's copy answered at the deadline, which a keychain write leaves older
    const bool profileStillSelected = listWidget_profiles->currentItem() && listWidget_profiles->currentItem()->data(csmNameRole).toString() == profileName;
    const bool typedInMeantime = character_password_entry->isModified() && !character_password_entry->text().isEmpty();
    if (!password.isEmpty() && profileStillSelected && !typedInMeantime) {
        const QSignalBlocker blocker(character_password_entry);
        character_password_entry->setText(password);
        qDebug() << "dlgConnectionProfiles: Credential retrieval that had timed out was answered, filling the password field for" << profileName;
    }
}

void dlgConnectionProfiles::loadPasswordFromSettings(const QString& profile_name)
{
    // The profile's own "password" file first, because that is where this dialog
    // writes it when passwords are kept in the profile (slot_updatePassword), and
    // where Host reads it back. The settings below are the older location, from
    // before there were profile data files at all: reading only those left the
    // field blank for everyone whose password lives in the file, which is everyone
    // who has chosen profile storage since that choice existed.
    const QString fromProfile = readProfileData(profile_name, qsl("password"));
    if (!fromProfile.isEmpty()) {
        const QSignalBlocker blocker(character_password_entry);
        character_password_entry->setText(fromProfile);
        return;
    }

    auto& settings = *MudletApp::getQSettings();
    settings.beginGroup(qsl("profiles/%1").arg(profile_name));

    // Get password and handle migration
    const QString password = settings.value(qsl("password"), QString()).toString();
    const QString oldPassword = settings.value(qsl("login"), QString()).toString();

    // Temporarily block textChanged signal to avoid triggering save on programmatic setText
    {
        const QSignalBlocker blocker(character_password_entry);

        if (!password.isEmpty()) {
            character_password_entry->setText(password);
        } else if (!oldPassword.isEmpty()) {
            // Migrate old password
            character_password_entry->setText(oldPassword);
            settings.setValue(qsl("password"), oldPassword);
            settings.remove(qsl("login"));
        } else {
            character_password_entry->setText(QString());
        }
    }

    settings.endGroup();
}

void dlgConnectionProfiles::slot_passwordTextChanged()
{
    QListWidgetItem* pItem = listWidget_profiles->currentItem();
    if (!pItem) {
        return;
    }
    mPendingPasswordSaveProfile = pItem->data(csmNameRole).toString();

    // Cancel any pending password save
    if (mPasswordSaveTimer) {
        mPasswordSaveTimer->stop();
    } else {
        mPasswordSaveTimer = new QTimer(this);
        mPasswordSaveTimer->setSingleShot(true);
        mPasswordSaveTimer->setInterval(500ms); // 500ms debounce
        connect(mPasswordSaveTimer, &QTimer::timeout, this, [this]() {
            if (!mPendingPasswordSaveProfile.isEmpty()) {
                // Check if this profile is STILL selected - if not, don't save
                // (user switched away, so the password field content is for a different profile)
                QListWidgetItem* currentItem = listWidget_profiles->currentItem();
                if (currentItem && currentItem->data(csmNameRole).toString() == mPendingPasswordSaveProfile) {
                    slot_updatePassword(character_password_entry->text());
                }
            }
        });
    }
    mPasswordSaveTimer->start();
}
