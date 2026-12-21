#ifndef MUDLET_TNULLCONSOLEFRONTEND_H
#define MUDLET_TNULLCONSOLEFRONTEND_H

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

#include "TCommandLineCompletion.h"
#include "TConsoleFrontend.h"
#include "TMxpFrameFrontend.h"
#include "TNullMapView.h"
#include "TPrintSink.h"
#include "TWindowNotifier.h"
#include "TWindowRegistry.h"
#include "utils.h"

#include <QColor>
#include <QElapsedTimer>
#include <QObject>
#include <QPoint>
#include <QPointer>
#include <QRect>
#include <QSet>
#include <QSize>
#include <QString>

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

class Host;
class QDataStream;
class QMovie;
class TNullConsoleFrontend;
struct TLabelModel;

// Writes to a model what TConsole's own print sink writes to a widget's
class TConsoleModelSink final : public TPrintSink
{
public:
    explicit TConsoleModelSink(TConsoleModel& model)
    : mModel(model)
    {
    }

    void printFormatted(const QString& text, const std::vector<TChar>& formatting, const TLinkStore& sourceLinkStore) override;
    void discardAll() override;
    void discardLastLine() override;

private:
    TConsoleModel& mModel;
};

// Each frame gets a mini console model of the null view's under the frame's name, as a real frame gets a
// mini console, so <DEST> text lands where scripts can read it. A frame with a header keeps its tabs as
// TMxpFrameWidgets' QTabWidget does, and only the page in front of each header shows.
class TNullMxpFrameFrontend final : public TMxpFrameFrontend
{
public:
    explicit TNullMxpFrameFrontend(TNullConsoleFrontend& view)
    : mView(view)
    {
    }

    void createInternalFrame(const QString& name, const QString& hostName, const QString& title, const QRect& geometry, bool showHeader, bool scrolling) override;
    std::optional<QSize> createExternalFrame(const QString& name, const QString&, const QSize& size, bool scrolling) override;
    void createTabFrame(const QString& name, const QString& title, const QString& parentName, const QSize& size, bool scrolling, bool select) override;
    bool removeFromParentTabs(const QString& name, const QString& parentName) override;
    void destroyFrame(const QString& name) override;
    void showFrame(const QString& name) override;
    void focusFrame(const QString& name) override;
    void setGeometry(const QString& name, const QRect& geometry) override;
    void reportSize() override;
    TPrintSink* sink(const QString& name) const override;
    bool hasFrameWidget(const QString& name) const override;
    // False for a frame on a tab page behind another, or inside a frame on one or in an external frame that is hidden
    bool pageShown(const QString& name) const;
    // As an external frame's console reports what it holds when it is hidden or shown
    void reportFramesWithin(const QString& name);
    void clear();
    // The frame whose widget a frame is built inside, empty for the main window and for a window of its own
    QString host(const QString& name) const;
    // Where a frame's console is in that widget: under the header of the frame it is a page of, else at its frame's corner
    QPoint consolePlace(const QString& name) const;
    // A frame's tab header, as TMxpFrameWidgets' QTabWidget shows it: each page's frame name and the title on its tab,
    // the first being the frame's own console, the index of the page in front, and whether the header shows; none for
    // a frame without a header, or whose own console a script moved out of it or deleted
    struct Tabs
    {
        std::vector<std::pair<QString, QString>> pages;
        size_t current = 0;
        bool shown = false;
    };
    std::optional<Tabs> tabs(const QString& name) const;
    // The frame whose header has name among its pages, its own included; none for a frame that is no page
    std::optional<QString> headerOf(const QString& name) const;
    // As a click on pageName's tab in headerName's tab header, which QTabWidget::setCurrentIndex() makes: the page
    // comes to the front, at the size the header gives the page in front. Nothing when it is no page of that header.
    void selectPage(const QString& headerName, const QString& pageName);

private:
    // A QTabWidget's pages by frame name, the first being the header frame's own console
    struct Header
    {
        std::vector<QString> pages;
        size_t current = 0;
        // QStackedLayout gives the page in front all of it, and leaves the others at the size they had
        QSize area;
    };

    QSize consoleSize(const QString& name, const QSize& frameSize) const;
    void reportTabArea(const QString& name, const QSize& size);
    void removePage(Header& header, size_t index);
    void reportPages();

    TNullConsoleFrontend& mView;
    std::map<QString, Header> mHeaders;
    // The frame whose widget each frame is built inside, as TMxpFrameWidgets builds it, empty for the main window
    std::map<QString, QString> mHosts;
    // The size each frame's container last laid its console out at
    std::map<QString, QSize> mConsoleSizes;
    // Each internal frame's container's corner, in the widget it is built inside
    std::map<QString, QPoint> mPlaces;
    // The title on the tab of each frame that is a page of a header, its own included
    std::map<QString, QString> mTitles;
};

// The view a Host has while no real one is attached: before its console is made, after that has
// gone, and in a run with no GUI. Labels, mini consoles, buffers, user windows and MXP frames made through
// it get a model of their own, registered as a real view registers its widgets', so scripts can find
// them, echo to them and delete them. What a real view would record of them as it moves, shows,
// styles, titles or scrolls them, this records too, so a later getter agrees. Every other operation fails,
// has no value or does nothing; a close has nothing to refuse it.
class TNullConsoleFrontend : public TConsoleFrontend
{
public:
    // Some callers hand a failure's message straight to Lua, so it has to say why.
    static std::pair<bool, QString> noView() { return {false, qsl("the profile has no main window")}; }

    struct Placement
    {
        QRect geometry;
        bool shown = false;

        friend QDataStream& operator<<(QDataStream&, const Placement&);
        friend QDataStream& operator>>(QDataStream&, Placement&);
    };

    // A window a script made, as an app that embeds Mudlet draws it in place of the GUI's widget
    struct WindowRecord
    {
        enum class Kind { miniConsole, userWindow, label, commandLine, textBox, scrollBox, mapper, mxpFrame };
        QString name;
        Kind kind = Kind::label;
        // The user window or scroll box it is in, the console whose own command line it is, or the MXP frame an MXP
        // frame is built inside; empty for the main window
        QString parent;
        // In its parent's pixels; none for a console's own command line, which the console lays out along its bottom
        QRect geometry;
        // Its own flag, which a hidden parent leaves alone
        bool visible = false;
        // QWidget::isVisibleTo() the main window: visible, and so is every window it is in
        bool shown = false;
        // Among the windows of one parent, a higher one is drawn over a lower one
        qint64 stackOrder = 0;
        // Invalid where the window keeps no colour of its own
        QColor background;
        // A default QFont where the window keeps no font of its own
        QFont font;
        // One of the main window's QDockWidgets, or an EXTERNAL MXP frame's own window, rather than a widget in its area
        bool inDock = false;
        // A user window's dock: where openUserWindow() put it, whether the player may dock it, and its title
        bool autoDock = true;
        Qt::DockWidgetArea dockArea = Qt::RightDockWidgetArea;
        bool floating = false;
        QString title;
        // A console's: the line it is scrolled back to, as getScroll() gives it, none while it follows new lines; its
        // upper pane's columns and rows; whether its scroll bar and its timestamps are shown
        std::optional<int> scrolledBackTo;
        QSize grid;
        bool scrollBar = false;
        bool timeStamps = false;
        // What its parent is, as a scroll box may share its name with a user window or console
        Kind parentKind = Kind::userWindow;
        // A command line's own sheet, as setCmdLineStyleSheet() gave it
        QString styleSheet;
    };

    explicit TNullConsoleFrontend(Host* pHost);
    // Virtual, as Host deletes whichever view it holds as this type
    virtual ~TNullConsoleFrontend();

    void dropWindows();
    // For Host's constructor, as TConsole's constructor makes the main command line ahead of any other
    void makeMainCommandLine(bool savesHistory);
    // The main command line's history writer goes as a view attaches, with the main window's stand-in that is
    // its parent. Once the view goes, these make it again, so the view's last setting is still saved.
    void followView(QObject* view);
    void resumeMainCommandLine();
    // As the view goes: the profile's sheet went to it, and the console it replaced took its sheet's font with it
    void resumeMainText();
    // As the main command line keeps a sent line, as its aliases left it, unless the game hid what was typed; a
    // line nothing wrote to since holdMainCommandLineForSend() is kept as sent
    void addMainCommandLineHistory(const QString& sent);
    QStringList mainCommandLineHistory() const;
    // Why the main command line's history file could not be read, if it could not
    std::optional<QString> mainCommandLineHistoryReadError() const;
    // As TCommandLine::enterCommand(): the line holds what is sent while its aliases run, then is emptied or
    // selected as the profile says, unless something wrote to it meanwhile
    bool holdMainCommandLineForSend(const QString& line);
    void mainCommandLineSent();
    // As the GUI's command line as it is typed into, or as it is set by a history recall or Tab completion
    void typeMainCommandLine(const QString& text, bool playerTyped);
    // As TMainConsole::openPasswordEntry(): a line typed ahead of the prompt that opens the box goes into it. True
    // if it took one.
    bool hiddenInputOpened();
    // As TCommandLine::enterCommand() empties, behind the box, a line nothing wrote to while it was sent: the empty
    // line a send could not report
    void hiddenInputClosed();
    bool ownsContainer(const QString& windowname) const;
    bool subConsoleShown(const QString& name) const;
    void reportUserWindowVisibility();
    bool holdsWindow(const QString& name) const { return mLabels.contains(name) || subConsoleModel(name) || mScrollBoxes.contains(name) || mCommandLines.contains(name) || mTextBoxes.contains(name); }
    // A deleted window's model can still be in use, as a sysBufferShrinkEvent handler runs inside its
    // buffer's append(), so models are kept until deferred deletes next run, as a real view's widgets are
    // by deleteLater(). Host calls this itself as it goes, while its Lua interpreter is still alive, since
    // a label's model frees its callbacks' Lua references when it goes.
    void releaseRetired();

    void createLabel(const QString& windowname, const QString& name, int x, int y, int width, int height, bool fillBackground, bool clickThrough) override;
    void deleteLabel(const QString& name) override;
    std::pair<bool, QString> setLabelStyleSheet(const QString& name, const QString& stylesheet) override;
    std::pair<bool, QString> createImageViewport(const QString& windowname, const QString& name, int x, int y, int width, int height) override;
    bool deleteImageViewport(const QString& name) override;
    std::pair<bool, QString> setImageViewportSource(const QString& name, const QString& imagePath, int fallbackWidth, int fallbackHeight) override;
    std::pair<bool, QString> paintImageViewportTile(const QString& name, int destX, int destY, const QString& tilesetPath, int srcX, int srcY, int width, int height) override;
    std::pair<bool, QString> addImageViewportMarker(const QString& name, const QString& markerId, int x, int y, const QString& iconOrText, bool ignoreZoom) override;
    std::pair<bool, bool> removeImageViewportMarker(const QString& name, const QString& markerId) override;
    bool centerImageViewport(const QString& name, int x, int y, double zoom) override;
    bool setImageViewportClickCallback(const QString& name, lua_State* L, int ref) override;
    std::pair<bool, QString> saveImageViewport(const QString& name, const QString& filePath) override;
    std::optional<QSize> getLabelSizeHint(const QString& name) const override;
    std::pair<bool, QString> setLabelToolTip(const QString& name, const QString& text, double duration) override;
    std::pair<bool, QString> setLabelCursor(const QString& name, int shape) override;
    std::pair<bool, QString> setLabelCustomCursor(const QString& name, const QString& pixMapLocation, int hotX, int hotY) override;
    bool setLabelClickThrough(const QString& name, bool clickThrough) override;
    bool setLabelLinkStyle(const QString& name, const QString& linkColor, const QString& linkVisitedColor, bool underline) override;
    bool resetLabelLinkStyle(const QString& name) override;
    bool clearLabelVisitedLinks(const QString& name) override;
    // TLabel::slot_linkActivated()'s marking of the link visited, and the restyle where a visited colour is set;
    // nothing where no label has the name
    void visitLabelLink(const QString& name, const QString& link);
    bool showLabel(const QString& name) override { return setLabelShown(name, true); }
    bool hideLabel(const QString& name) override { return setLabelShown(name, false); }
    bool resizeLabel(const QString& name, int width, int height) override;
    bool moveLabel(const QString& name, int x, int y) override;
    bool reparentLabel(const QString& windowname, const QString& name, int x, int y, bool show) override;
    bool setLabelText(const QString& name, const QString& text) override;
    std::pair<bool, QString> setLabelMovie(const QString& name, const QString& moviePath) override;
    bool setLabelBackgroundColor(const QString& name, const QColor& color) override;
    std::optional<QColor> getLabelBackgroundColor(const QString& name) const override;
    bool setLabelBackgroundImage(const QString& name, const QString& path) override;
    bool resetLabelBackgroundImage(const QString& name) override;
    bool setLabelSvgTint(const QString& name, const QColor& color) override;
    bool resetLabelSvgTint(const QString& name) override { return setLabelSvgTint(name, QColor()); }
    bool setLabelSvgRotation(const QString& name, double angle) override;
    bool resetLabelSvgRotation(const QString& name) override { return setLabelSvgRotation(name, 0.0); }
    bool setLabelSvgShear(const QString& name, double shearX, double shearY) override;
    bool resetLabelSvgShear(const QString& name) override { return setLabelSvgShear(name, 0.0, 0.0); }
    bool resetLabelSvgTransform(const QString& name) override { return setLabelSvgRotation(name, 0.0) && setLabelSvgShear(name, 0.0, 0.0); }
    bool setLabelFont(const QString& name, const QFont& font) override;
    std::optional<bool> labelShowsMovie(const QString& name) const override;
    bool startLabelMovie(const QString& name) override;
    bool pauseLabelMovie(const QString& name) override;
    bool setLabelMovieFrame(const QString& name, int frame) override;
    bool setLabelMovieSpeed(const QString& name, int percent) override;
    bool scaleLabelMovie(const QString& name, bool followLabelSize) override;
    std::pair<bool, QString> createCommandLine(const QString& windowname, const QString& name, int x, int y, int width, int height) override;
    std::pair<bool, QString> deleteCommandLine(const QString& name) override;
    bool setCommandLineAction(const QString& name, int func) override;
    bool resetCommandLineAction(const QString& name) override;
    std::pair<bool, QString> setCmdLineStyleSheet(const QString& name, const QString& styleSheet) override;
    bool setCommandLinePlaceholder(const QString& name, const QString& text) override;
    bool resetCommandLinePlaceholder(const QString& name) override;
    bool replaceCommandLineText(const QString& name, const QString& text) override;
    bool appendCommandLineText(const QString& name, const QString& text) override;
    bool clearCommandLine(const QString& name) override { return replaceCommandLineText(name, QString()); }
    // Only typing and tab completion read what these set, and with no view nothing is typed
    bool selectCommandLineText(const QString& name) override;
    bool addCommandLineSuggestion(const QString& name, const QString& word) override;
    bool removeCommandLineSuggestion(const QString& name, const QString& word) override;
    bool clearCommandLineSuggestions(const QString& name) override;
    bool addCommandLineBlacklistWord(const QString& name, const QString& word) override;
    bool removeCommandLineBlacklistWord(const QString& name, const QString& word) override;
    bool clearCommandLineBlacklist(const QString& name) override;
    // A command line from createCommandLine() or a console's own, never the main one. typeCommandLine() is the
    // player's typing, which tells no one; the rest are the parts of TCommandLine::enterCommand(), which runs
    // scripts between them: the Lua function a line is handed to, 0 for none, a console's echo of a line it sent,
    // and the history and the emptying after the last line.
    void typeCommandLine(const QString& name, const QString& text);
    void holdCommandLineForSend(const QString& name);
    std::optional<int> commandLineAction(const QString& name) const;
    // The line under the name, which one deleted and made again under it is not
    const QObject* commandLineInstance(const QString& name) const;
    // Whether a player could type on it: shown, as is each window it is in, and not disabled
    bool commandLineShown(const QString& name) const;
    void echoSentCommandLine(const QString& name, QString command);
    void commandLineSent(const QString& name);
    const QSet<QString>& mainCommandLineSuggestions() const { return mMainCommandLine.suggestions; }
    const QSet<QString>& mainCommandLineBlacklist() const { return mMainCommandLine.blacklist; }
    // As Tab or Shift+Tab on the GUI's main command line: the line it leaves, set as not typed, or nullopt with nothing
    // to complete
    std::optional<QString> tabCompleteMainCommandLine(bool forward);
    // As Up on a line typed into the GUI's main command line with "Highlight history" on, the completed tail taken as
    // still selected: the line it leaves, set as not typed, or nullopt if it is left as it was
    std::optional<QString> historyCompleteMainCommandLine();
    // As the GUI's line once Escape, a recall, a kept send or a script has selected all of it, so its Up recalls whole
    // lines rather than completing what was typed
    bool mainCommandLineWhollySelected() const { return mMainCommandLineWhollySelected; }
    // As Escape on the GUI's line ends the cycle
    void resetMainCommandLineCompletion()
    {
        mMainCommandLineCompletion.reset();
        mMainCommandLineCompletion.restartHistoryWalk();
    }
    bool addCommandLineMenuItem(const QString& name, const QString& label, const QString& eventName) override;
    std::optional<bool> removeCommandLineMenuItem(const QString& name, const QString& label) override;
    bool setCommandLineSavesHistory(const QString& name, bool savesHistory) override;
    bool setCommandLineVisible(const QString& name, bool visible) override;
    bool setWindowCommandLineVisible(const QString& name, bool visible) override;
    // With no window there is no footer row to take the main command line out of
    std::pair<bool, QString> setMainCommandLineGeometry(const QString&, int, int, int, int, int) override { return noView(); }
    bool resetMainCommandLineGeometry() override { return false; }
    std::optional<std::pair<QString, QRect>> mainCommandLineGeometry() const override { return std::nullopt; }
    int mainCommandLineMaxHeight() const override { return 0; }
    void updateCommandLineSpellCheck(bool) override {}
    void setCommandLineText(const QString& text) override;
    void focusActiveCommandLine() override {}
    std::pair<bool, QString> createTextBox(const QString& windowname, const QString& name, int x, int y, int width, int height) override;
    std::pair<bool, QString> deleteTextBox(const QString& name) override;
    bool setTextBoxText(const QString& name, const QString& text) override;
    bool clearTextBox(const QString& name) override { return setTextBoxText(name, QString()); }
    bool setTextBoxReadOnly(const QString& name, bool readOnly) override;
    // What these set no Lua call reads back; textBoxRecord() gives it to a frontend that draws the box
    bool setTextBoxPlaceholder(const QString& name, const QString& text) override;
    bool setTextBoxStyleSheet(const QString& name, const QString& styleSheet) override;
    bool setTextBoxTabMovesFocus(const QString& name, bool tabMovesFocus) override;
    bool setTextBoxFont(const QString& name, const QFont& font) override;
    void createBuffer(const QString& name) override;
    void addMiniConsole(const QString& windowname, const QString& name, int x, int y, int width, int height) override;
    void deleteMiniConsole(const QString& name) override;
    bool showSubConsole(const QString& name) override { return setSubConsoleShown(name, true); }
    bool hideSubConsole(const QString& name) override { return setSubConsoleShown(name, false); }
    bool resizeSubConsole(const QString& name, int width, int height) override;
    bool moveSubConsole(const QString& name, int x, int y) override;
    void closeSubConsole(const QString& name) override;
    bool openUserWindow(const QString& name, bool loadLayout, bool autoDock, const QString& area) override;
    std::pair<bool, QString> setUserWindowStyleSheet(const QString& name, const QString& userWindowStyleSheet) override;
    std::pair<bool, QString> setUserWindowTitle(const QString& name, const QString& text) override;
    bool createScrollBox(const QString& windowname, const QString& name, int x, int y, int width, int height) override;
    std::pair<bool, QString> deleteScrollBox(const QString& name) override;
    // A scroll box, a command line or a text box
    bool showPlainWindow(const QString& name) override { return setPlainWindowShown(name, true); }
    bool hidePlainWindow(const QString& name) override { return setPlainWindowShown(name, false); }
    bool resizePlainWindow(const QString& name, int width, int height) override;
    bool movePlainWindow(const QString& name, int x, int y) override;
    bool raiseWindow(const QString& name) override { return restack(name, true); }
    bool lowerWindow(const QString& name) override { return restack(name, false); }
    std::pair<bool, QString> reparentWindow(const QString& windowname, const QString& name, int x, int y, bool show) override;
    bool setWindowScrollBarVisible(const QString& name, bool visible) override;
    bool setWindowHorizontalScrollBarVisible(const QString& name, bool visible) override;
    bool setWindowScrolling(const QString& name, bool enabled) override;
    bool scrollWindowTo(const QString& name, int line, bool toEnd) override;
    bool windowFollowsNewLines(const QString& name) override;
    std::optional<std::pair<bool, QString>> setWindowFontFamily(const QString& name, const QString& family, QFont::Weight weight) override;
    bool setWindowFontSize(const QString& name, int size) override;
    std::optional<QSize> consoleFontSize(const QString& name) const override;
    std::optional<int> consoleColumnWidth(const QString& name) const override;
    void setConsoleBgColor(int, int, int, int) override {}
    // TConsole::setConsoleBackgroundImage() builds a stylesheet for the image without loading it
    bool setConsoleBackgroundImage(const QString&, int mode) override { return mode >= 1 && mode <= 4; }
    bool resetConsoleBackgroundImage() override { return true; }
    bool setWindowBackgroundImage(const QString& imgPath, int mode) override;
    bool resetWindowBackgroundImage() override { return true; }
    void setBorderColor(const QColor& color) override;
    void changeColors() override {}
    void setProfileStyleSheet(const QString& styleSheet) override;
    void applyBorders() override;
    QFont displayFont() const override;
    QFont mainTextFont() const override;
    void setFont(const QFont&) override {}
    void setFontSize(int) override {}
    bool setSubConsoleBackgroundColor(const QString& name, const QColor& color) override;
    bool setSubConsoleBackgroundImage(const QString& name, const QString&, int) override { return subConsoleModel(name); }
    bool resetSubConsoleBackgroundImage(const QString& name) override { return subConsoleModel(name); }
    bool setSubConsoleCommandBackgroundColor(const QString& name, const QColor& color) override;
    bool setSubConsoleCommandForegroundColor(const QString& name, const QColor& color) override;
    void changeSubConsoleColors(const QString&) override {}
    std::pair<bool, QString> createMapper(const QString& windowname, int, int, int, int) override;
    void createMapperDock(const QString& title, const QString&) override;
    void showNewMapperDock() override;
    std::pair<bool, QString> placeMapWidget(const QString& area, int x, int y, int width, int height) override;
    bool mapWidgetCreated() const override { return mMapWidget.has_value(); }
    bool setMapWidgetTitle(const QString& title) override;
    std::optional<QString> mapWidgetTitle() const override;
    std::optional<QRect> mapWidgetGeometry() const override;
    bool hideMapWidget() override;
    // Where the map widget is and whether it shows, even while hidden, for the window layout
    std::optional<Placement> mapWidgetPlacement() const;
    // As restoreState() places and shows or hides a dock, with no event of its own
    void restoreMapWidgetPlacement(const Placement&);
    // A map widget or an embedded mapper, either of which a real view would draw the map in
    bool hasMapper() const { return mapView() != nullptr; }
    TMapViewFrontend* mapView() const { return mpEmbeddedMapper ? mpEmbeddedMapper.data() : mMapWidget ? mMapWidget->pView.get() : nullptr; }
    // Called by the map view where the GUI asks T2DMap for an update(), for an app that draws the map
    std::function<void()> mMapRepaintRequested;
    // Set once an app has its own map of the profile (THeadlessSession::renderAppMap()), which opens the map for
    // scripts as the player opening the GUI's mapper does, so centerview() follows the player on it: Host::mapOpen()
    bool mAppMapOpened = false;
    void restoreOwnMapper() override {}
    // TMainConsole shows the dlgMapper drawing the map after a load; a closed map widget's dock keeps it hidden
    void showLoadedMap() override { showEmbeddedMapper(); }
    void showMapAfterFailedLoad() override { showEmbeddedMapper(); }
    void showMapAtPlayerArea() override {}
    bool mapperShown() const override { return false; }
    void setMapperShown(bool) override {}
    void setMapperPanelVisible(bool) override {}
    void setMapLargeAreaExitArrows(bool) override {}
    void requestMapRepaint() override {}
    void regenerateToolBars(const std::list<TAction*>&) override {}
    void regenerateEasyButtonBars(const std::list<TAction*>&) override {}
    void detachActionBars(TAction*) override {}
    void disposeActionBars(TAction*) override {}
    bool hasEasyButtonBar(TAction*) const override { return false; }
    void setActionButtonChecked(TAction*, bool) override {}
    bool restyleActionButton(TAction*) override { return false; }
    void releaseParentActionBars(TAction*, TAction*) override {}
    void renameActionToolBar(TAction*, const QString&) override {}
    void deleteActionToolBars() override {}
    void deleteActionToolBarsLater() override {}
    bool commitToolBarLayoutChanges() override { return false; }
    void discardToolBarLayoutChanges() override {}
    void setDockLayoutChanged(const QString&) override {}
    bool clearDockLayoutChanged(const QString&) override { return false; }
    bool startIncomingText() override;
    void alertNewData() override;
    void finishIncomingText(bool) override;
    void finalize() override { showNewLines(); }
    void showNewLines() override { followNewLines(); }
    // Lets getScroll() follow the main console's last line again
    void followNewLines();
    void holdNewLinesAfterClear();
    void showCommandEcho(const TConsoleModel::CommandEcho& echo) override;
    // The main console's last line as the incoming text under way began, which is where the GUI's pane
    // stays until that text is shown; none between such texts
    std::optional<int> newLinesHeldAt() const;
    void markSelectionDirty() override {}
    void refreshView() const override {}
    void requestRepaintAfterCommand() override {}
    bool requestClose() override { return true; }
    void resetMainConsole() override;
    void setProfileName(const QString&) override {}
    void setF3SearchEnabled(bool) override {}
    void setCompactInputLine(bool) override {}
    void setCaretMode(bool) override {}
    std::optional<QPoint> mousePosition() const override { return mMousePosition; }
    bool hasKeyboardFocus() const override { return false; }
    TMxpFrameFrontend& mxpFrames() override { return mMxpFrames; }
    const TMxpFrameFrontend& mxpFrames() const override { return mMxpFrames; }
    // The same, for what only the null view's frames tell: their tab headers
    TNullMxpFrameFrontend& nullMxpFrames() { return mMxpFrames; }
    const TNullMxpFrameFrontend& nullMxpFrames() const { return mMxpFrames; }
    // Every window a script made and every MXP frame of the game, in no order; not buffers, which are never shown
    std::vector<WindowRecord> windowRecords() const;
    // The model of a console windowRecords() lists; null for any other name
    TConsoleModel* listedConsoleModel(const QString& name) const;
    // What a label shows beside its model: the files and cursor a real TLabel keeps in its widget
    struct LabelRecord
    {
        // Each only while the label shows it: a raster background, which text or a movie takes down, or an SVG one
        QString image;
        bool svg = false;
        QString movie;
        bool moviePaused = false;
        int movieFrame = -1;
        int movieSpeed = 100;
        QSize movieSize;
        double toolTipDuration = 0.0;
        // Unset, a shape of Qt::CursorShape, or Qt::BitmapCursor for a custom one from its file
        std::optional<Qt::CursorShape> cursor;
        QString customCursor;
        QPoint customCursorHotSpot;
        // Which label of its name it is: one deleted and made again under the name has another
        qint64 made = 0;
    };
    std::optional<LabelRecord> labelRecord(const QString& name) const;
    // What a text box keeps beside its text and font, which are the registry's, as a real TTextBox keeps it in its
    // widget; and whether a player could type in it, as it shows, as does each window it is in
    struct TextBoxRecord
    {
        bool readOnly = false;
        QString placeholder;
        QString styleSheet;
        bool tabMovesFocus = false;
        bool shown = false;
    };
    std::optional<TextBoxRecord> textBoxRecord(const QString& name) const;
    // The player's typing in it, as QPlainTextEdit::textChanged gives the registry its text, which raises nothing
    void typeTextBox(const QString& name, const QString& text);
    // A label's model while it is made, or once deleted till deferred deletes run, as the GUI's TLabel is
    bool holdsLabelModel(const TLabelModel* pModel) const;
    // Changes as the label of the name is made, hides or moves into another window, or as the console or scroll box
    // of the name is made, as Qt drops the mouse's grab of a widget then (QWidgetPrivate::deactivateWidgetCleanup());
    // that of a console or box is on a widget inside it, which its hide or move leaves alone
    std::optional<qint64> deactivated(const QString& name, bool label) const;
    TWindowNotifier& windowNotifier() { return mWindowNotifier; }
    // Where the app last said its pointer was, in the main window's area
    void setMousePosition(const QPoint& position) { mMousePosition = position; }
    // Where an app put a user window's dock, as the GUI's dock is moved and resized by its layout or the player
    bool placeUserWindow(const QString& name, const QRect& geometry, bool floating);
    bool userWindow(const QString& name) const;

    // A widget as a style sheet's selectors see it: its classes, most derived first, its object name, and the properties
    // a selector can name that are modelled here
    struct SheetNode
    {
        QStringList classNames;
        QString objectName;
        QList<std::pair<QString, QString>> properties;
        bool operator==(const SheetNode&) const = default;
    };
    // A widget, then each widget it is in out to the main window
    using SheetChain = QList<SheetNode>;

private:
    friend class TNullMxpFrameFrontend;

    // Lives as long as a TCommandLine would, as that writes its history and its history setting on each end of
    // session profile save until it is destroyed. Each window that can hold one has a QObject standing for its
    // widget, as a parent.
    class HistoryWriter : public QObject
    {
    public:
        using QObject::QObject;
        bool savesHistory = true;
        // TCommandLine::mBackingFileName and mHistoryList
        QString fileName;
        QStringList history;
        // So a file that could not be read is not written over with what little was
        bool readFailed = false;
        QString readError;
    };

    // QWidget's minimumSize() and maximumSize(), which QStyleSheetStyle::setGeometry() sets from a sheet
    struct SizeLimits
    {
        QSize minimum{0, 0};
        // QWIDGETSIZE_MAX
        QSize maximum{(1 << 24) - 1, (1 << 24) - 1};
        // As QWidget::resize() bounds a size, the minimum winning
        QSize bounded(const QSize& size) const { return size.boundedTo(maximum).expandedTo(minimum); }
    };
    // A scroll box takes the font of the user window it is in, as does a label inside it with no style
    // sheet, but not a new label, whose background colour is a sheet, nor a mini console, which has its
    // own. Deleting it takes what it holds out of the registry once deferred deletes run, as
    // TScrollBox's children are destroyed with it then.
    struct ScrollBox
    {
        QString userWindow;
        std::shared_ptr<ScrollBox> box;
        bool shown = true;
        QPointer<QObject> holder;
        qint64 stackOrder = 0;
        qint64 deactivated = 0;
    };
    // A window made inside a user window goes with it, as a real one is its dock's child widget, though
    // out of the registry at once rather than when deferred deletes run.
    // shown is the window's own flag, as QWidget::isHidden() is a widget's; what scripts read is also
    // false while the user window holding it is hidden.
    // A command line or a text box, whose text is in the registry, as a real one's is
    struct PlainWindow
    {
        QString userWindow;
        std::shared_ptr<ScrollBox> box;
        bool shown = true;
        // Its own, which the registry has only while TMainConsole::plainWindowWidget() would take this for the name
        QRect geometry;
        // A command line's TCommandLine::mActionFunction, a Lua registry index
        int action = 0;
        // A command line's TCommandLine::contextMenuItems, event names by label
        std::map<QString, QString> menuItems;
        // A command line's TCommandLine::commandLineSuggestions and tabCompleteBlacklist
        QSet<QString> suggestions;
        QSet<QString> blacklist;
        QPointer<HistoryWriter> writer;
        // As TCommandLine::enterCommand(): whether the line went to a function when a send began, and whether
        // anything wrote to it since, either of which decides whether the send empties it
        bool sentToAction = false;
        bool rewritten = false;
        // A console's own command line, still in TConsole::layerCommandLine, which TConsole::setCmdVisible() shows
        // and hides with it
        bool inConsole = false;
        bool layerShown = true;
        // Whether the console holding its own command line shows, once that console has left the registry
        bool consoleShown = true;
        SizeLimits limits;
        // QPlainTextEdit::isReadOnly() and the window's own sheet, which its limits depend on
        bool readOnly = false;
        QString styleSheet;
        // A text box's QPlainTextEdit::placeholderText() and tabChangesFocus()
        QString placeholder;
        bool tabMovesFocus = false;
        qint64 stackOrder = 0;
    };
    struct SubConsole
    {
        std::unique_ptr<TConsoleModel> pModel;
        QString userWindow;
        std::shared_ptr<ScrollBox> box;
        bool shown = false;
        // Only for an MXP frame's, which is how a frame tells its own from a script's window of the same name
        std::unique_ptr<TConsoleModelSink> pFrameSink;
        QPointer<QObject> holder;
        // TConsole::mpCommandLine, which still holds a deleted command line until deferred deletes run
        QPointer<HistoryWriter> ownLine;
        // A user window's console: its size, which a resize while the dock is hidden reaches only as it shows, and its
        // QWidget::WA_PendingResizeEvent, set on a new one and by a size it takes while not visible
        QSize consoleSize;
        bool resizePending = true;
        // From a show sending that resize until its handlers return, or a show nested in them after a hide ends
        bool sendingResize = false;
        // TDockWidget::hasLayoutAlready: whether opening this user window has asked for the saved layout,
        // which a load already running refuses
        bool layoutRequested = false;
        // TConsole::mDimensions and mReportedTimeStampWidth, what was last reported, and whether the pane was
        // resized or had its timestamps toggled while hidden, as its TTextEdit::resizeEvent() and
        // TConsole::showEvent() then wait for the pane to show
        QSize reportedGrid;
        int reportedTimeStampWidth = 0;
        bool paneResizePending = true;
        qint64 stackOrder = 0;
        // QDockWidget::allowedAreas() being all of them, the area it was last docked in, and isFloating()
        bool autoDock = true;
        Qt::DockWidgetArea dockArea = Qt::RightDockWidgetArea;
        bool floating = false;
        qint64 deactivated = 0;
        // TConsole::mDisplayFontDetails, the font scripts gave it, which a sheet that styles the console lies over
        QFont scriptFont;
        // A user window's font from before its sheet gave its text one, which clearing the sheet hands back
        std::optional<QFont> fontBeforeSheet;
        // Where the text was last styled; a move that puts it somewhere else restyles it
        SheetChain paneChain;
    };
    // As TConsole::mpCommandLine tells a console's own command line from another of its name
    static bool ownsLine(const SubConsole& console, const PlainWindow& commandLine) { return commandLine.writer && commandLine.writer == console.ownLine; }
    struct Label
    {
        std::unique_ptr<TLabelModel> pModel;
        QString userWindow;
        std::shared_ptr<ScrollBox> box;
        bool shown = true;
        // What a real label's QWidget and QStyleSheetStyle keep beside its font: which of its
        // attributes were set on it, and the font each restyle starts again from
        uint fontMask = 0;
        std::optional<QFont> savedFont;
        // The font properties the label's own sheet and its window's declare, if they declare any
        std::optional<QFont> sheetFont;
        // The sheet of the window it is in, and where the label was, as it was last restyled
        QString windowSheet;
        SheetChain sheetChain;
        // The widths SE_ShapedFrameContents takes off each side under its sheet, as top, right, bottom and left
        std::array<int, 4> frame{};
        SizeLimits limits;
        // Qt::WA_StyleSheet
        bool styled = false;
        // TLabel::mPaletteSetSinceStyled
        bool restyleDue = false;
        // TLabel::mRepolished
        bool repolished = false;
        // QLabel only measures its text once it has been given some, and caches the answer
        bool textLabel = false;
        mutable std::optional<QSize> sizeHint;
        // TLabel::mpMovie, which outlives its place in QLabel so a later setMovie() reuses it
        std::unique_ptr<QMovie> movie;
        // QLabel::movie() is set
        bool showsMovie = false;
        // TMainConsole::scaleLabelMovie()'s connection to TLabel::resized
        bool movieFollowsSize = false;
        // Qt::WA_PendingResizeEvent
        bool resizePending = false;
        // QLabel::pixmap()'s size, which a raster background image puts in place of the text or movie
        std::optional<QSize> pixmapSize;
        // TLabel::mpSvgRenderer's default size, as an SVG background image paints under the content
        std::optional<QSize> svgSize;
        qint64 stackOrder = 0;
        // The files whose sizes those are, and the movie's is its own
        QString pixmapPath;
        QString svgPath;
        double toolTipDuration = 0.0;
        std::optional<Qt::CursorShape> cursor;
        QString customCursor;
        QPoint customCursorHotSpot;
        qint64 made = 0;
        qint64 deactivated = 0;
    };
    struct MapWidget
    {
        QString title;
        QRect geometry;
        bool shown = false;
        std::unique_ptr<TNullMapView> pView;
        qint64 stackOrder = 0;

        void setShown(bool show);
    };
    // TMainConsole::raiseWindow(), lowerWindow() and reparentWindow() take "mapper" in any case for it
    bool namesEmbeddedMapper(const QString& name) const { return mpEmbeddedMapper && !name.compare(QLatin1String("mapper"), Qt::CaseInsensitive); }
    void copyPlayerRoomStyleToMap();
    void removeHiddenMapWidget();
    // As QWidget::raise() and lower() among the windows of its parent, in TMainConsole::raiseWindow()'s order of kinds
    bool restack(const QString& name, bool raise);
    QString parentName(const QString& userWindow, const ScrollBox* box) const;
    bool inRetiredWindow(const QString& userWindow, const ScrollBox* box) const;
    void showEmbeddedMapper();
    void reportEmbeddedMapperVisibility();
    QMovie* shownMovie(const QString& name) const;
    void setLabelVisible(Label& label, bool visible);
    void setLabelSize(Label& label, const QSize& size);
    void restylePlainWindow(const QString& name, PlainWindow& window, bool commandLine);
    void clearLabelContents(Label& label);

    TConsoleModel& addSubConsole(const QString& name, TWindowRegistry::SubConsoleKind kind, const QString& windowname);
    // keepWidget for a console whose widget outlives its place in the registry, with its own command line
    void removeSubConsole(const QString& name, bool keepWidget = false);
    void removeWindowContents(const QString& userWindow);
    QString retireWindowContents(const QString& name, const SubConsole& window);
    void addFrameConsole(const QString& name, const QSize& size, bool external, const QString& hostFrame, bool scrolling);
    void sizeFrameConsole(const QString& name, const QSize& size);
    // False for a frame's console a script has moved out of the frame
    bool inOwnFrame(const QString& name) const;
    // TMxpFrameWidgets::createExternalFrame() gives such a frame no container, only its console
    bool externalFrame(const QString& name) const;
    void removeFrameConsole(const QString& name);
    TConsoleModelSink* frameSink(const QString& name) const;
    void removeLabel(const QString& name);
    void queueRelease();
    QString userWindowOrMain(const QString& windowname) const;
    std::pair<QString, std::shared_ptr<ScrollBox>> containerFor(const QString& windowname, bool scrollBoxFirst) const;
    bool shownWithin(const QString& userWindow, const ScrollBox* box) const;
    bool paneShown(const SubConsole& console) const { return console.shown && shownWithin(console.userWindow, console.box.get()); }
    bool setPlainWindowShown(const QString& name, bool shown);
    bool ownsCommandLine(const QString& name) const;
    PlainWindow* commandLineNamed(const QString& name);
    void releaseCommandLine(const QString& name, const PlainWindow& commandLine);
    // typeMainCommandLine() less its end of Tab's cycle, for a completion to leave its line with
    void writeMainCommandLine(const QString& plain, bool playerTyped);
    void endMainCommandLineCompletion();
    QObject* holderFor(const QString& userWindow, const ScrollBox* box) const;
    HistoryWriter* makeHistoryWriter(QObject* parent, const QString& name, const QString& fileName, bool savesHistory);
    void dropModels();
    PlainWindow* plainWindow(const QString& name);
    void republishPlainWindow(const QString& name);
    static bool within(const ScrollBox* container, const ScrollBox* box);
    void removeScrollBoxContents(const ScrollBox* box);
    void moveScrollBoxContents(const ScrollBox* box, const QString& fromWindow);
    bool labelSheetsMoved(const Label& label) const;
    bool paneSheetsMoved(const QString& name, const SubConsole& console) const;
    void inheritLabelFont(Label& label, bool restyle);
    void showLabelText(Label& label, const QString& shown);
    static void updateShownContent(Label& label);
    void reapplyLabelLinkStyle(Label& label);
    TLabelModel* labelModel(const QString& name) const;
    TConsoleModel* subConsoleModel(const QString& name) const;
    bool setLabelShown(const QString& name, bool shown);
    QFont naturalLabelFont(const Label& label) const;
    void setLabelWidgetFont(Label& label, const QFont& font, bool applySheet);
    void polishLabel(Label& label);
    void restyleLabel(Label& label, const QString& sheet);
    bool setSubConsoleShown(const QString& name, bool shown);
    void raiseUserWindowResize(const QString& name);
    void reportVisibility(const QString& changedWindow, const ScrollBox* changedBox);
    void reportWindowVisibility(const QString& name);
    std::optional<QFont> consoleFont(const QString& name) const;
    std::optional<QFont> consoleTextFont(const QString& name) const;
    void setSubConsoleFont(const QString& name, const QFont& font);
    void applyUserWindowSheet(const QString& name, const QString& sheet);
    void applyUserWindowSheetFont(const QString& name, const QString& sheet);
    QString windowSheet(const QString& userWindow) const;
    SheetChain containerSheetChain(const QString& userWindow, const ScrollBox* box) const;
    SheetChain consoleSheetChain(const QString& name) const;
    SheetChain paneSheetChain(const QString& name) const;
    SheetChain labelSheetChain(const Label& label) const;
    SheetChain plainWindowSheetChain(const QString& name, const PlainWindow& window, bool commandLine) const;
    void restyleWindowContents(const QString& userWindow);
    QString consoleWindowSheet(const QString& name) const;
    QFont underConsoleSheet(const QString& name, const QFont& font) const;
    void reportDisplayFontChange(const QFont& before);
    void restyleMainText();
    std::optional<QFont> profileMainTextSheetFont() const;
    void changeDisplayFont(const std::function<void()>& change);
    void raiseFontEvent(const QString& eventName, const QString& subject, const QFont& font);
    void reportGridSize(const QString& name);
    static bool listsConsole(std::optional<TWindowRegistry::SubConsoleKind> kind);
    void reportLinesOverflow(const TConsoleModel& model, int lineCount);
    void resizePane(const QString& name);
    void sendPendingPaneResize(const QString& name);
    void reportConsoleSize(const QString& name);

    Host* mpHost = nullptr;
    TNullMxpFrameFrontend mMxpFrames{*this};
    std::map<QString, SubConsole> mSubConsoles;
    std::map<QString, Label> mLabels;
    std::map<QString, std::shared_ptr<ScrollBox>> mScrollBoxes;
    std::map<QString, PlainWindow> mCommandLines;
    // Only its menu items, words for Tab and history writer, as its text, sheet and setting are in the registry
    PlainWindow mMainCommandLine;
    std::map<QString, PlainWindow> mTextBoxes;
    std::vector<std::unique_ptr<TConsoleModel>> mRetiredConsoles;
    std::vector<std::unique_ptr<TLabelModel>> mRetiredLabels;
    bool mReleaseQueued = false;
    // While a hidden user window is removed, the names its deferred deletes are to report
    QStringList* mpDeferredReports = nullptr;
    bool mDroppingWindows = false;
    // What a deleted user window gave the windows it held, which live on until deferred deletes run
    struct RetiredWindow
    {
        QString name;
        QString sheet;
        QFont font;
        bool floating = false;
    };
    std::map<QString, RetiredWindow> mRetiredWindows;
    int mRetiredWindowCount = 0;
    // QStyleSheetStyle leaves the main console's widgets on the application's font once it has had a sheet
    bool mProfileSheetSeen = false;
    // What a profile sheet that styles the main console gave its text when the display font last changed, and the font
    // one gives the text itself
    std::optional<QFont> mMainConsoleSheetFont;
    std::optional<QFont> mMainTextSheetFont;
    // As TCommandLine::playerTypedLine()
    bool mMainCommandLineTyped = false;
    // As the GUI's line once selectAll() has run, so what the player types next replaces it
    bool mMainCommandLineAllSelected = false;
    // TCommandLine's own, for Tab and Up
    TCommandLineCompletion mMainCommandLineCompletion;
    // The line a completion last left, which the app handing back does not edit, until the cycle ends
    std::optional<QString> mMainCommandLineCompleted;
    // Unlike mMainCommandLineAllSelected, not set by a completion
    bool mMainCommandLineWhollySelected = false;
    // Whether a script, the player or the frontend's clear of a sent line wrote to the main line since a send last
    // held it; then addMainCommandLineHistory() records the line as it is and mainCommandLineSent() leaves it
    bool mMainCommandLineRewritten = false;
    // A send emptied the line while hidden input was wanted, which the app has not been told
    bool mMainCommandLineClearPending = false;
    // The main window, which holds what a script makes in it
    std::unique_ptr<QObject> mpMainHolder = std::make_unique<QObject>();
    // TMxpFrameWidgets' container widget of each frame, which holds the frame's console until a script moves it
    std::map<QString, QPointer<QObject>> mFrameHolders;
    std::optional<MapWidget> mMapWidget;
    // In place of the dlgMapper createMapper() makes, a child of what holds it, so it goes with the window it is in
    QPointer<TNullMapView> mpEmbeddedMapper;
    // Where it is and whether it shows there, as it paints only while it and the windows holding it show
    QString mEmbeddedMapperWindow;
    std::shared_ptr<ScrollBox> mpEmbeddedMapperBox;
    bool mEmbeddedMapperShown = false;
    QRect mEmbeddedMapperGeometry;
    qint64 mEmbeddedMapperStackOrder = 0;
    // As a QWidget made or reparented goes on top of its siblings, and a lowered one below them
    qint64 mTopOfStack = 0;
    qint64 mBottomOfStack = 0;
    qint64 mLabelsMade = 0;
    qint64 mDeactivations = 0;
    TWindowNotifier mWindowNotifier;
    std::optional<QPoint> mMousePosition;
    QElapsedTimer mIncomingTextTimer;
    // Counted from the first line the buffer ever held, so a trim leaves it on its line
    std::optional<qint64> mNewLinesHeldAt;
    // Incoming texts under way, one inside another for what a trigger feeds
    int mIncomingTexts = 0;
    void holdNewLinesAtEnd();
};

#endif // MUDLET_TNULLCONSOLEFRONTEND_H
