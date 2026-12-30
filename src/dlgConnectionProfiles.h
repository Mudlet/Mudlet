#ifndef MUDLET_DLGCONNECTIONPROFILES_H
#define MUDLET_DLGCONNECTIONPROFILES_H

/***************************************************************************
 *   Copyright (C) 2008-2011 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2014 by Ahmed Charles - acharles@outlook.com            *
 *   Copyright (C) 2016, 2020-2022 by Stephen Lyons - slysven1@pm.me       *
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

#include "MudletWebImport.h"
#include "ui_connection_profiles.h"
#include <functional>
#include <memory>
#include <optional>
#include <QColor>
#include <QDateTime>
#include <QHash>
#include <QPointer>
#include <QRegularExpression>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QKeyEvent>

class QComboBox;
class QDir;
class QHBoxLayout;
class QListView;
class QMenu;
class QTabBar;
class QTextDocument;
class QToolButton;

namespace pugi {
class xml_document;
}

namespace uiDesign {
struct ThemeTokens;
}

// Paints the chip itself: QStyledItemDelegate::paint() draws the platform's selection underline,
// and `::item:hover` / `::item:selected` rules would hand the whole list to Qt's stylesheet style.
class ProfileChipDelegate : public QStyledItemDelegate
{
    Q_OBJECT

public:
    // The list's surface showing through the gap keeps the ring legible on a bright banner
    static constexpr int scmChipHaloGap = 2;
    static constexpr int scmChipHaloWidth = 2;
    static constexpr int scmCaptionGap = 4;

    explicit ProfileChipDelegate(QObject* parent = nullptr);
    ~ProfileChipDelegate() override;

    void restyle(const uiDesign::ThemeTokens& tokens);
    QColor haloInk() const;
    QColor chosenInk() const;

    // Public so the window's test reads where the halo is drawn rather than guessing
    QRect chipRect(const QListView* pView, const QModelIndex& index) const;
    QRect pinHitRect(const QRect& itemRect) const;
    void setHighlightQuery(const QString& query);
    QString highlightQuery() const;
    void clearPixmapCache();

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    // Holds the halo inside the item: a view repaints only the item's rectangle on hover
    // changes, leaving fragments of anything drawn outside it
    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;

private:
    QColor mHaloInk;
    QColor mChosenInk;
    QColor mTextInk;
    QColor mMutedTextInk;
    QColor mDisabledTextInk;
    QColor mPinInk;
    QColor mOpenInk;
    QColor mAccentInk;
    QColor mCardFill;
    QColor mBorderInk;
    QColor mMarkerFill;
    QString mHighlightQuery;
    struct Impl;
    std::unique_ptr<Impl> mpImpl;
};

class dlgConnectionProfiles : public QDialog, public Ui::connection_profiles
{
    Q_OBJECT

    friend class ConnectionDialogBadgesAndArtworkTest;
    friend class ConnectionDialogEscapeTest;
    friend class ConnectionDialogKeychainWaitTest;
    friend class ConnectionDialogNewProfileTest;
    friend class ConnectionDialogOfflineProfileTest;
    friend class SelfTestProfileIconTest;
    friend class ProfileDeletionSafetyTest;

public:
    Q_DISABLE_COPY(dlgConnectionProfiles)
    explicit dlgConnectionProfiles(QWidget* parent = nullptr);
    ~dlgConnectionProfiles();

    void fillout_form();
    QPair<bool, QString> writeProfileData(const QString& profile, const QString& item, const QString& what);
    QString readProfileData(const QString& profile, const QString& item) const;
    void accept() override;
    QList<QListWidgetItem*> findData(const QListWidget& listWidget, const QVariant& what, const int role = Qt::UserRole) const;
    QList<int> findProfilesBeginningWith(const QString&) const;
    static const int csmNameRole{Qt::UserRole};
    static constexpr int csmIconPathRole{Qt::UserRole + 1};
    static constexpr int csmCustomColorRole{Qt::UserRole + 2};
    static constexpr int csmIconBrokenRole{Qt::UserRole + 3};
    static constexpr int csmIsCatalogRole{Qt::UserRole + 4};
    static constexpr int csmHasSavedFolderRole{Qt::UserRole + 5};
    static constexpr int csmLastPlayedRole{Qt::UserRole + 6};
    static constexpr int csmPlayCountRole{Qt::UserRole + 7};
    static constexpr int csmPinnedRole{Qt::UserRole + 8};
    static constexpr int csmPinnedIndexRole{Qt::UserRole + 9};
    static constexpr int csmIsOpenRole{Qt::UserRole + 10};
    static constexpr int csmHostRole{Qt::UserRole + 11};
    static constexpr int csmPortRole{Qt::UserRole + 12};
    static constexpr int csmTlsRole{Qt::UserRole + 13};
    static constexpr int csmAutoLoginRole{Qt::UserRole + 14};
    static constexpr int csmOwnUiRole{Qt::UserRole + 15};
    static constexpr int csmLoginRole{Qt::UserRole + 16};
    static constexpr int csmCatalogOrderRole{Qt::UserRole + 17};
    static constexpr int csmSavedCountRole{Qt::UserRole + 18};
    static constexpr int csmRowKindRole{Qt::UserRole + 19};
    static constexpr int csmSavedProfileNamesRole{Qt::UserRole + 20};
    static constexpr int csmTagsRole{Qt::UserRole + 21};
    static constexpr int csmGroupKeyRole{Qt::UserRole + 22};
    static constexpr int csmGroupCountRole{Qt::UserRole + 23};
    static constexpr int csmGroupHasOpenRole{Qt::UserRole + 24};
    static constexpr int csmGroupCollapsedRole{Qt::UserRole + 25};
    static constexpr int csmIndentedChildRole{Qt::UserRole + 26};
    static constexpr int csmArchivedRole{Qt::UserRole + 27};
    static constexpr int csmLiveReachStateRole{Qt::UserRole + 28}; // 0 = unknown, 1 = online, -1 = offline
    static constexpr int csmLiveLatencyMsRole{Qt::UserRole + 29};

    enum class RowKind : int {
        Profile = 0,
        SectionHeader = 1,
        ServerGroupHeader = 2,
        ArchivedHeader = 3,
    };

    enum class MySortMode : int {
        LastPlayed = 0,
        NameAsc = 1,
        MostPlayed = 2,
        OpenFirst = 3,
    };

    enum class DiscoverSortMode : int {
        NameAsc = 0,
        OwnUiFirst = 1,
        TlsFirst = 2,
        RecentlyAdded = 3,
    };

    // Monogram badge & aspect-safe framed banner helpers (exposed for delegate & tests)
    static QString monogramForProfile(const QString& profileName);
    static QColor badgeBackgroundFor(const QString& profileName, const std::optional<QColor>& customColor, const uiDesign::ThemeTokens& tokens);
    static QColor badgeForegroundFor(const QColor& badgeBackground, const std::optional<QColor>& accentHint, const uiDesign::ThemeTokens& tokens);
    static QPixmap monogramBadgePixmap(const QString& profileName, const std::optional<QColor>& customColor, const QSize& logicalSize, const qreal ratio, const uiDesign::ThemeTokens& tokens);
    static QPixmap framedBannerPixmap(const QPixmap& source, const QSize& logicalSize, const qreal ratio, const QColor& borderColor);
    static QString formatRelativeTimestamp(const QDateTime& when, const QDateTime& now = QDateTime::currentDateTime());
    static QDateTime lastPlayedForProfile(const QString& profileName);
    static int playCountForProfile(const QString& profileName);
    static QStringList extractNoteUrls(const QString& text);
    static QString suggestAltProfileName(const QString& sourceGame, const QString& characterName, const QStringList& takenNames);

    void focusQuickConnect();
    bool createCharacterAltProfile(const QString& sourceProfile, const QString& profileName, const QString& characterName, bool copySettings = true, QString* pError = nullptr);
    void showAddCharacterAltDialog(const QString& sourceProfile = QString());
    bool createProfileBackupSnapshot(const QString& profileName, QString* pBackupPath = nullptr, QString* pError = nullptr);
    QStringList listProfileBackupSnapshots(const QString& profileName) const;
    void showRestoreBackupSnapshotDialog(const QString& profileName);
    void setLiveServerStatusEnabled(bool enabled);
    bool liveServerStatusEnabled() const;
    void startLiveServerStatusProbes(bool forceRefresh = false);

    QStringList pinnedProfiles() const;
    bool isProfilePinned(const QString& profileName) const;
    void togglePinProfile(const QString& profileName);
    void movePinnedProfile(const QString& profileName, int delta);
    bool hasActiveFilters() const;
    void clearAllFilters();
    QString searchQuery() const;
    bool switchToOpenProfile(const QString& profileName);
    bool activatePinnedShortcut(int pinnedIndex);
    // Whether a removed profile's saved sign-in is still being deleted under this name; see
    // namesWithSignInBeingRemoved(). For anything that creates a profile outside this dialog, such as a telnet:// link.
    static bool signInRemovalPending(const QString& name);
    static QString profileFolderPath(const QString& profilesPath, const QString& profile);
    // "Name" gives "Name1", "Name19" gives "Name20" and "Name01" gives "Name02", or the next number on
    // from that which is not in takenNames (ignoring case) and has no sign-in still being removed
    static QString nameForCopy(const QString& name, const QStringList& takenNames);
    // files whose presence alone does not warrant confirming a profile's removal
    static const QStringList scmConnectionDetailFiles;
    // a testing aid rather than a game, and the one list entry that is offered
    // without any profile data of its own
    static const QString scmSelfTestProfile;

    QString btn_connect_enabled_accessDesc;
    QString btn_load_enabled_accessDesc;
    QString btn_connOrLoad_disabled_accessDesc;
    QString item_profile_accessName;
    QString item_profile_accessDesc;

signals:
    void signal_load_profile(QString profile_name, bool alsoConnect);

public slots:
    void slot_updateName(const QString&);
    void slot_saveName();
    void slot_updateUrl(const QString&);
    void slot_updatePort(const QString&);
    void slot_updateSslTslPort(int state);
    void slot_updateLogin(const QString&);
    void slot_updatePassword(const QString&);
    // Not used:    void slot_updateWebsite(const QString&);
    void slot_updateDescription();

    void slot_itemClicked(QListWidgetItem*);
    void slot_addProfile();
    void slot_deleteProfile();

    void slot_updateAutoConnect(int state);
    void slot_updateAutoReconnect(int state);
    void slot_load();
    void slot_cancel();
    void slot_copyProfile();
    void slot_copyOnlySettingsOfProfile();
    void slot_importProfiles();
    // Adds the profiles in a .zip from Mudlet Web or another computer's Mudlet
    void importProfilesFrom(const QString& archivePathFileName);
    bool importingProfiles() const { return mImportingProfiles; }
    void indicatePackagesInstallOnConnect(QStringList packages);


protected:
    bool eventFilter(QObject*, QEvent*) override;
    bool event(QEvent*) override;
    void showEvent(QShowEvent*) override;
    void dragEnterEvent(QDragEnterEvent*) override;
    void dropEvent(QDropEvent*) override;
    void loadPasswordFromSettings(const QString& profile_name);
    void ensurePasswordLoadedThenConnect(bool alsoConnect);
    bool hasPendingKeychainOperation(const QString& profile_name) const;


private:
    struct RedesignState;
    std::unique_ptr<RedesignState> mpState;

    static bool copyFolder(const QString& sourceFolder, const QString& destFolder);
    void dismissTutorialInvitation();
    QString getDescription(const QString& profile_name) const;
    bool validateConnect();
    bool validateProfile();
    void finishImport(const MudletWebImport::Result&);
    void loadProfile(bool alsoConnect);
    void copyProfileSettingsOnly(const QString& oldname, const QString& newname);
    bool extractSettingsFromProfile(pugi::xml_document& newProfile, const QString& copySettingsFrom);
    void saveProfileCopy(const QDir& newProfiledir, const pugi::xml_document& newProfileXml) const;
    bool copyProfileWidget(QString& profile_name, QString& oldname, QListWidgetItem*& pItem) const;
    struct CopiedProfileData
    {
        QString host;
        QString port;
        int sslTsl;
        QString login;
        QString website;
        QString description;
    };
    CopiedProfileData captureProfileData() const;
    void saveDefaultProfileCopy(const QString& profileName, const CopiedProfileData& data, const QString& oldPassword);
    void writeCatalogDetailsTheFolderLacks(const QString& profileName, const QString& catalogName);
    bool hasCustomIcon(const QString&) const;
    void setProfileIcon() const;
    void loadCustomProfile(const QString&) const;
    void generateCustomProfile(const QString&) const;
    bool setCustomIcon(const QString&, QListWidgetItem*) const;
    void setIconOfListedProfile(const QString& profileName, const QIcon& icon) const;
    QString selectedProfileName() const;
    void migrateSecuredPassword(const QString& oldProfile, const QString& newProfile);
    void writeSecurePassword(const QString& profile, const QString& pass);
    void deleteSecurePassword(const QString& profile);
    void setupMudProfile(QListWidgetItem*, const QString& mudServer, const QString& serverDescription, const QString& iconFileName);
    void reallyDeleteProfile(const QString& profile);
    // A removed profile's name is refused until the removal of its saved sign-in has answered, since a
    // profile made or connected under it meanwhile would read it. Process-wide: the removal outlives the
    // dialog. Held as removalKey()s, because a case-insensitive disk files a variant in the same place, and
    // counted, because the same name can be removed again before the first removal answers.
    static QHash<QString, int>& namesWithSignInBeingRemoved();
    static QString removalKey(const QString& name);
    // passwordsRemoved: whether the profile's saved passwords were deleted; the player is told if they or the sign-in were not
    static void forgetSignInOfRemovedProfile(const QString& profile, QPointer<dlgConnectionProfiles> dialog, bool passwordsRemoved);
    // Test-only: when set, it is handed each removal of a removed profile's sign-in to start, so a test
    // can hold one back the way a slow keychain does
    static std::function<void(std::function<void()> startRemoval)>& signInRemovalStarterForTesting();
    bool profileRemovable(const QString& profile) const;
    void updateRemoveButtonState(const QString& profile);
    void showRemovalProblem(const QString& message);
    void showRemovalNotice(const QString& message);
    void showNotification(const QString& message, QLabel* pIcon);
    // writeProfileData() less its folder check, as a login or password typed for a game never played makes the folder
    QPair<bool, QString> saveProfileDetail(const QString& profile, const QString& item, const QString& what);
    void showUnsavedChange(const QString& message, const QString& profile, const QString& item);
    void fitWelcomeMessageToContents();
    void fitGamesListToItsColumns();
    void continueProfileSave(QListWidgetItem* pItem, const QString& newProfileName, const QString& newProfileHost, const QString& newProfilePort, const int newProfileSslTsl);
    void setItemName(QListWidgetItem*, const QString&) const;
    void setItemTooltip(QListWidgetItem*, const QString& description, const bool iconLoaded) const;
    void populateItemMetadata(QListWidgetItem* pItem, const QString& profileName, const int catalogOrder = -1) const;
    QIcon customIcon(const QString&, const std::optional<QColor>&) const;
    void refreshProfileIcons();
    void updateInspectorBanner(const QString& profileName, const QString& iconPath);
    void populateSortCombo();
    int currentSortModeForTab(int tabIndex) const;
    void sortProfileListItems();
    void recordProfileLaunch(const QString& profileName);
    void updateQuickFiltersVisibility();
    void toggleServerGroup(const QString& groupKey);
    void setAllServerGroupsExpanded(bool expanded);
    void populateServerGroupContextMenu(QMenu& menu, QListWidgetItem* pGroupHeader);
    void cancelLiveServerStatusProbes();
    void updateGroupHeaderLiveStatus();
    void updateInspectorPinButton(const QString& profileName);
    void refreshPersonalNoteLinks(const QString& notesText);
    void updateTabLabels();
    void updateItemAccessibleText(QListWidgetItem* pItem) const;
    void updateConnectButtonAppearance(const QString& profileName);
    void updateJumpToSavedControl(const QString& profileName);
    void applyFilterVisibility();
    void stepVisibleSelection(int delta);
    bool itemMatchesSearch(const QListWidgetItem* pItem, const QString& foldedQuery) const;
    void applyConnectionShellStyle();
    void resolveTabFonts();
    void setFieldState(QLineEdit* pField, const QString& state);
    void clearNotificationArea();
    void loadPasswordAsync(const QString& profileName);
    // While a keychain read is outstanding the dialog stays up and says so, rather than hiding
    // itself for however long the system prompt behind it goes unanswered
    void showKeychainWait();
    void clearKeychainWait();
    // Runs the load that Connect or Offline queued while the keychain was busy, and reports
    // whether there was one - the dialog is on its way out when there was
    bool completePendingProfileLoad(const QString& profileName);
    void hideAndLoadProfile(bool alsoConnect);
    // Drops a queued load that nothing is going to complete, and gives the dialog its buttons back
    // unless a copy is still waiting on a read
    void abandonPendingProfileLoad();
    // A copy takes the password from the field, so one chosen while the source's password is still
    // being read is held back until that read answers
    bool queueCopyBehindPasswordRead(void (dlgConnectionProfiles::*copy)());
    void runPendingCopy(const QString& profileName);
    bool dropPendingCopy(const QString& profileName);
    // What a keychain read answers with; readFailed when it timed out or was refused, not when nothing is stored
    void passwordRetrieved(const QString& profileName, bool success, const QString& password, const QString& errorMessage, bool readFailed = false);
    void schedulePasswordLoad(const QString& profile_name);
    // What a read that had timed out answers with afterwards, while the dialog is still open - a
    // load that ran closed it - so all it may do is fill a password field the user has not typed in.
    void passwordArrivedLate(const QString& profileName, bool success, const QString& password, const QString& errorMessage);
    void revealConnectionDetails();
    void presentTutorialAsBuiltIn();
    bool showingOnlyMyProfiles() const;

    static constexpr int scmMyGamesTab = 0;
    static constexpr int scmAllGamesTab = 1;

    // split into 3 properties so each one can be checked individually
    // important for creation of a folder on disk, for example: name has
    // to be valid, but other properties don't have to be
    bool validName = false;
    bool validUrl = false;
    bool validPort = false;

    QStringList mProfileList;
    QAction* mpCopyProfile = nullptr;
    QAction* mpImportProfiles = nullptr;
    // switches the profiles list between the user's own games and the full catalog
    QTabBar* mpTabBar = nullptr;
    QLabel* mpTutorialBuiltInLabel = nullptr;
    ProfileChipDelegate* mpProfileChipDelegate = nullptr;
    QPushButton* offline_button = nullptr;
    QPushButton* connect_button = nullptr;
    QString mDiscordApplicationId;
    QString mDiscordInviteURL;
    QAction* mpAction_revealPassword;
    // Up while a copy fills in the new profile: stops selecting it from blanking and re-reading the
    // password, and stops validateProfile() flagging the half-filled form
    bool mCopyingProfile = false;
    bool mImportingProfiles = false;
    // true while a profile is selected or refreshed programmatically, so that
    // it is not mistaken for the user picking a game from the list
    bool mProgrammaticProfileSelection = false;
    // the selected profile's ssl_tsl as this dialog last read or wrote it; Preferences and the
    // server can change that file while the dialog stays open
    QString mSslTslSeen;
    // dialog height before it was shrunk to fit the welcome message
    int mDialogHeightBeforeShrink = 0;
    QString mDateTimeFormat;
    QLabel* mpInspectorBanner = nullptr;
    QWidget* mpListControls = nullptr;
    QHBoxLayout* mpListToolbarLayout = nullptr;
    QComboBox* mpSortCombo = nullptr;
    QWidget* mpQuickFiltersBar = nullptr;
    QToolButton* mpPinnedFilterChip = nullptr;
    QToolButton* mpInspectorPinButton = nullptr;
    bool mFilterPinnedOnly = false;
    QTimer* mPasswordSaveTimer = nullptr;
    QPushButton* mpSkipToGamesButton = nullptr;
    QPushButton* mpStartTutorialButton = nullptr;
    // The welcome text with its Start Tutorial link, and without it for the invitation, which has the button instead
    QTextDocument* mpWelcomeDocument = nullptr;
    QTextDocument* mpInvitationDocument = nullptr;
    // The .ui file's title, restored when the invitation is dismissed
    QString mProfilesWindowTitle;
    bool mTutorialDismissed = false;
    bool mFitWelcomeMessagePending = false;

    // Async connection and password handling
    QString mPendingPasswordSaveProfile;
    QString mPendingProfileLoad;       // Profile name waiting for password load
    bool mPendingConnect = false;      // Whether to connect (true) or just load (false)
    QString mKeychainOperationProfile; // Whose password a keychain read is fetching, if any
    bool mKeychainWaitShown = false;   // Whether the dialog is showing the keychain wait
    // Hiding the dialog does not stop a click still queued for its window reaching Connect or Offline:
    // a second load run from it would close the dialog, deleting it under the first
    bool mProfileLoadStarted = false;
    // Whose password load arrived while that read was in flight, to run once it answers
    QString mDeferredPasswordLoadProfile;
    // The copy action waiting for the read of mPendingCopyProfile's password, if any
    void (dlgConnectionProfiles::*mPendingCopy)() = nullptr;
    QString mPendingCopyProfile;
    // The profile and item a shown notice says could not be saved, so saving that one later clears it
    QPair<QString, QString> mUnsavedChange;


private slots:
    void slot_applyAppearance();
    void slot_activeTabChanged(const int index);
    void slot_sortModeChanged(const int index);
    void slot_togglePinnedFilter(const bool checked);
    void slot_togglePinCurrentProfile();
    void slot_movePinnedUp();
    void slot_movePinnedDown();
    void slot_connectOrSwitch();
    void slot_itemDoubleClicked(QListWidgetItem* pItem);
    void slot_skipToGamesList();
    void slot_startTutorial();
    void slot_profileContextMenu(QPoint pos);
    void slot_setCustomIcon();
    void slot_setCustomColor();
    void slot_resetCustomIcon();
    void slot_togglePasswordVisibility(const bool);
    void slot_loadPasswordAsync();
    void slot_passwordTextChanged();
};


#endif // MUDLET_DLGCONNECTIONPROFILES_H
