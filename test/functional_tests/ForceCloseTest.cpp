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
 * closeMudlet() walks every open profile, and each one pumps the event loop to
 * show its closing message; whatever that pump runs may close a profile, and
 * the walk must survive the pool changing underneath it.
 */

#include "Host.h"
#include "HostDialogs.h"
#include "HostManager.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "TLuaInterpreter.h"
#include "TMap.h"
#include "TTabBar.h"
#include "dlgTriggerEditor.h"
#include "mudlet.h"

#include "edbee/models/textdocument.h"

#include "GroupedTest.h"

#include <QApplication>
#include <QDialog>
#include <QMessageBox>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include <memory>
#include <optional>

using namespace std::chrono_literals;

class ForceCloseTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    const QStringList mProfileNames{qsl("ForceClose-Test-1"), qsl("ForceClose-Test-2"), qsl("ForceClose-Test-3")};
    QPointer<mudlet> mWindow;

    // What a modal dialog asked: a message box's text, as macOS gives a message box no title
    static QString question(const QDialog* dialog)
    {
        if (const auto* box = qobject_cast<const QMessageBox*>(dialog)) {
            return box->text();
        }
        return dialog->windowTitle();
    }

    static bool provisionProfileOnDisk(const QString& name)
    {
        return QDir().mkpath(MudletApp::getMudletPath(enums::profileHomePath, name)) && MudletApp::writeProfileData(name, qsl("url"), qsl("localhost")).first
               && MudletApp::writeProfileData(name, qsl("port"), qsl("23")).first;
    }

private slots:
    void initTestCase()
    {
        if (portableMarkerPresent()) {
            QSKIP("portable.txt present - it takes precedence over XDG_CONFIG_HOME, so the config dir cannot be redirected");
        }

        QVERIFY(mConfigDir.isValid());
        QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles").arg(mConfigDir.path())));
        mSavedXdg = qgetenv("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", mConfigDir.path().toUtf8());
    }

    void cleanupTestCase() { mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg); }

    void init()
    {
        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        // Keeps the first-run UI tour and the starter UI package out of this test
        MudletApp::getQSettings()->setValue(qsl("uiTourShown"), true);
        MudletApp::getQSettings()->sync();
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>(qsl("MudletInstanceCoordinator")));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        QVERIFY2(mudlet::self()->experiencedMudletPlayer(), "the first-run UI would open over this test");
        mWindow = mudlet::self();
    }

    // Already null when the case let the window close; a failed case leaves it
    void cleanup() { delete mudlet::self(); }

    // The tab close button, or a detached window's, closes the profile on a
    // posted event, which forceClose()'s pump for the closing message delivers
    void test_aProfileCloseStillPendingDoesNotBreakTheWalk()
    {
        for (const auto& name : mProfileNames) {
            QVERIFY(provisionProfileOnDisk(name));
        }
        mWindow->startAutoLogin(mProfileNames, true);
        QList<QPointer<Host>> hosts;
        for (const auto& name : mProfileNames) {
            hosts.append(HostManager::self()->getHost(name));
            QVERIFY2(hosts.last(), qPrintable(qsl("%1 did not load").arg(name)));
        }

        // The first profile the walk visits, so its own pump removes the entry it stands on
        mWindow->slot_closeProfileByName(mProfileNames.first());
        QVERIFY2(HostManager::self()->getHost(mProfileNames.first()), "the profile closed at once, so nothing was left for the walk to meet");
        mWindow->forceClose();

        QTRY_VERIFY2_WITH_TIMEOUT(mWindow.isNull(), "forceClose() never closed the window", 30s);
        for (const auto& host : std::as_const(hosts)) {
            QVERIFY2(host.isNull(), "the window closed but left a profile loaded");
        }
    }

    // A telnet URI handed over by another instance loads its profile on an event
    // that forceClose()'s pump may deliver, after the walk took its snapshot
    void test_aProfileLoadedDuringTheWalkIsForcedClosedToo()
    {
        const QString early = mProfileNames.first();
        const QString late = mProfileNames.last();
        QVERIFY(provisionProfileOnDisk(early));
        QVERIFY(provisionProfileOnDisk(late));
        mWindow->startAutoLogin({early}, true);
        QVERIFY2(HostManager::self()->getHost(early), "the first profile did not load");

        QPointer<Host> lateHost;
        bool lateLoaded = false;
        QTimer::singleShot(0, mWindow, [this, &late, &lateHost, &lateLoaded]() {
            mWindow->startAutoLogin({late}, true);
            lateHost = HostManager::self()->getHost(late);
            if (lateHost) {
                lateLoaded = true;
                lateHost->mFORCE_SAVE_ON_EXIT = false;
            }
        });

        // Without save on exit an unforced profile asks whether to save it, which would hold the close open
        QString askedTitle;
        QTimer modalWatch;
        connect(&modalWatch, &QTimer::timeout, this, [&askedTitle]() {
            if (auto dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
                if (askedTitle.isEmpty()) {
                    askedTitle = dialog->windowTitle();
                }
                dialog->reject();
            }
        });
        modalWatch.start(50);

        mWindow->forceClose();

        QTRY_VERIFY2_WITH_TIMEOUT(mWindow.isNull() || !askedTitle.isEmpty(), "forceClose() never closed the window", 30s);
        QVERIFY2(lateLoaded, "the late profile did not load during the walk, so nothing was tested");
        QVERIFY2(askedTitle.isEmpty(), qPrintable(qsl("forceClose() asked \"%1\" about a profile it should have forced closed").arg(askedTitle)));
        QVERIFY2(mWindow.isNull(), "forceClose() did not close the window");
        QVERIFY2(lateHost.isNull(), "the window closed but left the late profile loaded");
    }

    // A save still running when the close comes would turn the close's own save away, losing whatever changed after it began
    void test_aSaveRunningAtTheCloseDoesNotLoseTheLastChanges()
    {
        const QString name = mProfileNames.first();
        QVERIFY(provisionProfileOnDisk(name));
        mWindow->startAutoLogin({name}, true);
        QPointer<Host> host = HostManager::self()->getHost(name);
        QVERIFY2(host, "the profile did not load");
        host->waitForProfileSave();
        const QString lateChange = qsl("forceclose-late-change");
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("registerAnonymousEventHandler('sysExitEvent', function()\n"
                                                                       "  assert(saveProfile(getMudletHomeDir() .. '/current', 'forceclose-inflight'))\n"
                                                                       "  permAlias('%1', '', '^%1$', '')\n"
                                                                       "end)")
                                                                           .arg(lateChange)));

        mWindow->forceClose();

        QTRY_VERIFY2_WITH_TIMEOUT(mWindow.isNull(), "forceClose() never closed the window", 30s);
        const QDir current(MudletApp::getMudletPath(enums::profileXmlFilesPath, name));
        QVERIFY2(current.exists(qsl("forceclose-inflight.xml")), "SETUP: the sysExitEvent handler's save was not made, so no save was running at the close");
        bool saved = false;
        for (const auto& entry : current.entryList(QStringList{qsl("*.xml")}, QDir::Files)) {
            QFile file(current.absoluteFilePath(entry));
            if (entry != qsl("forceclose-inflight.xml") && file.open(QFile::ReadOnly | QFile::Text) && QString::fromUtf8(file.readAll()).contains(lateChange)) {
                saved = true;
            }
        }
        QVERIFY2(saved, "the close did not save the change made after the running save began");
    }

    void test_whatIsBeingTypedInTheEditorIsSavedAtTheClose()
    {
        const QString name = mProfileNames.first();
        QVERIFY(provisionProfileOnDisk(name));
        mWindow->startAutoLogin({name}, true);
        QPointer<Host> host = HostManager::self()->getHost(name);
        QVERIFY2(host, "the profile did not load");
        host->waitForProfileSave();
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("permAlias('forceclose-open-alias', '', '^forceclose$', '')")));
        mWindow->slot_showEditorDialog();
        dlgTriggerEditor* pEditor = HostDialogs::of(host).mpEditorDialog;
        QVERIFY(pEditor);
        // Being shown puts the editor on a view of its own once events run
        QCoreApplication::processEvents();
        pEditor->slot_showAliases();
        QCoreApplication::processEvents();
        const QList<QTreeWidgetItem*> rows = pEditor->treeWidget_aliases->findItems(qsl("forceclose-open-alias"), Qt::MatchExactly | Qt::MatchRecursive, 0);
        QCOMPARE(rows.size(), 1);
        pEditor->treeWidget_aliases->setCurrentItem(rows.first());
        QCoreApplication::processEvents();
        QCOMPARE(pEditor->mCurrentView, EditorViewType::cmAliasView);
        const QString typed = qsl("-- forceclose-typed-text");
        pEditor->mpSourceEditorEdbeeDocument->setText(typed);

        mWindow->forceClose();

        QTRY_VERIFY2_WITH_TIMEOUT(mWindow.isNull(), "forceClose() never closed the window", 30s);
        const QDir current(MudletApp::getMudletPath(enums::profileXmlFilesPath, name));
        bool saved = false;
        for (const auto& entry : current.entryList(QStringList{qsl("*.xml")}, QDir::Files)) {
            QFile file(current.absoluteFilePath(entry));
            saved = saved || (file.open(QFile::ReadOnly | QFile::Text) && QString::fromUtf8(file.readAll()).contains(typed));
        }
        QVERIFY2(saved, "the text being typed in the editor was lost at the close");
    }

    // Closing would take the dialog down inside its own exec(), so closeMudlet() waits for the player to close it
    void test_aCloseMudletWhileADialogIsOpenWaitsForTheDialog()
    {
        const QString name = mProfileNames.first();
        QVERIFY(provisionProfileOnDisk(name));
        mWindow->startAutoLogin({name});
        QPointer<Host> host = HostManager::self()->getHost(name);
        QVERIFY2(host, "the profile did not load");

        const QPointer<QDialog> dialog(new QDialog(mWindow));
        bool openedAndKeptWaiting = false;
        QTimer::singleShot(0, dialog.data(), [this, &host, &dialog, &openedAndKeptWaiting]() {
            host->getLuaInterpreter()->compileAndExecuteScript(qsl("closeMudlet()"));
            QTimer::singleShot(500ms, dialog.data(), [this, &host, &dialog, &openedAndKeptWaiting]() {
                openedAndKeptWaiting = mWindow && host && !host->closeStarted();
                dialog->reject();
            });
        });
        dialog->exec();

        QVERIFY2(openedAndKeptWaiting, "closeMudlet() closed the profile while the dialog was still open");
        QTRY_VERIFY2_WITH_TIMEOUT(mWindow.isNull(), "closeMudlet() never closed the window once the dialog closed", 30s);
        QVERIFY(host.isNull());
    }

    // As GMCPAuthenticator reconnects after a rejected sign-in: from a timer, with no Lua running. The socket is
    // still connected, so connectIt() aborts it, and a handler of that disconnection asks to quit and runs the event
    // loop, where the close closeMudlet() posted runs.
    void test_aCloseDuringAReconnectWaitsForIt()
    {
        const QString name = mProfileNames.first();
        QVERIFY(provisionProfileOnDisk(name));
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QVERIFY(MudletApp::writeProfileData(name, qsl("port"), QString::number(server.serverPort())).first);
        mWindow->startAutoLogin({name});
        QPointer<Host> host = HostManager::self()->getHost(name);
        QVERIFY2(host, "the profile did not load");
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 10s);
        std::unique_ptr<QTcpSocket> game(server.nextPendingConnection());
        QTRY_COMPARE_WITH_TIMEOUT(host->mTelnet.getConnectionState(), QAbstractSocket::ConnectedState, 10s);

        std::optional<bool> outlivedReconnect;
        bool closedInReconnect = false;
        connect(
                &host->mTelnet,
                &cTelnet::signal_disconnected,
                this,
                [&host]() {
                    host->getLuaInterpreter()->compileAndExecuteScript(qsl("closeMudlet()"));
                    QCoreApplication::processEvents();
                },
                Qt::SingleShotConnection);
        QTimer::singleShot(0, host, [&host, &outlivedReconnect, &closedInReconnect]() {
            host->mTelnet.reconnect();
            outlivedReconnect = !host.isNull();
            closedInReconnect = host && host->closeStarted();
        });

        QTRY_VERIFY_WITH_TIMEOUT(outlivedReconnect.has_value(), 30s);
        QVERIFY2(*outlivedReconnect, "the profile was deleted in the middle of its reconnect");
        QVERIFY2(closedInReconnect, "SETUP: the close did not run inside the reconnect");
        QTRY_VERIFY2_WITH_TIMEOUT(mWindow.isNull(), "forceClose() never closed the window", 30s);
        QVERIFY(host.isNull());
    }

    // With the window left open, only the close itself, put off until the reconnect returns, deletes the profile
    void test_aTabClosedDuringAReconnectClosesOnceItReturns()
    {
        const QString name = mProfileNames.first();
        QVERIFY(provisionProfileOnDisk(name));
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QVERIFY(MudletApp::writeProfileData(name, qsl("port"), QString::number(server.serverPort())).first);
        mWindow->startAutoLogin({name});
        QPointer<Host> host = HostManager::self()->getHost(name);
        QVERIFY2(host, "the profile did not load");
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 10s);
        std::unique_ptr<QTcpSocket> game(server.nextPendingConnection());
        QTRY_COMPARE_WITH_TIMEOUT(host->mTelnet.getConnectionState(), QAbstractSocket::ConnectedState, 10s);

        std::optional<bool> outlivedReconnect;
        bool closedInReconnect = false;
        bool connectingOnceClosed = false;
        QTimer::singleShot(0, host, [&host, &outlivedReconnect, &closedInReconnect, &connectingOnceClosed]() {
            host->mTelnet.reconnect();
            outlivedReconnect = !host.isNull();
            if (host) {
                closedInReconnect = host->closeStarted();
                connectingOnceClosed = host->mTelnet.getConnectionState() != QAbstractSocket::UnconnectedState;
            }
        });
        // Delivers the close it posted while the reconnect, whose abort reported the disconnection, still runs
        connect(
                &host->mTelnet,
                &cTelnet::signal_disconnected,
                this,
                [this, &name]() {
                    mWindow->slot_closeProfileByName(name);
                    QCoreApplication::processEvents();
                },
                Qt::SingleShotConnection);

        QTRY_VERIFY_WITH_TIMEOUT(outlivedReconnect.has_value(), 30s);
        QVERIFY2(*outlivedReconnect, "the profile was deleted in the middle of its reconnect");
        QVERIFY2(closedInReconnect, "SETUP: the close did not run inside the reconnect");
        QVERIFY2(!connectingOnceClosed, "the reconnect went on to connect a profile that had closed");
        QTRY_VERIFY2_WITH_TIMEOUT(host.isNull(), "the profile was left loaded once its reconnect had returned", 10s);
        QVERIFY(mWindow);
        QCOMPARE(mWindow->mpTabBar->tabIndex(name), -1);
    }

    // The quit closes the reconnecting profile, whose deletion waits for the reconnect, and is then cancelled at
    // another profile's save question, leaving the window open: the waiting close alone deletes that profile
    void test_aQuitCancelledDuringAReconnectStillDeletesTheProfileItClosed()
    {
        const QString reconnecting = mProfileNames.first();
        const QString asking = mProfileNames.at(1);
        QVERIFY(provisionProfileOnDisk(reconnecting));
        QVERIFY(provisionProfileOnDisk(asking));
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QVERIFY(MudletApp::writeProfileData(reconnecting, qsl("port"), QString::number(server.serverPort())).first);
        mWindow->startAutoLogin({asking}, true);
        mWindow->startAutoLogin({reconnecting});
        QPointer<Host> host = HostManager::self()->getHost(reconnecting);
        const QPointer<Host> other = HostManager::self()->getHost(asking);
        QVERIFY2(host && other, "the profiles did not load");
        host->mFORCE_SAVE_ON_EXIT = true;
        other->mFORCE_SAVE_ON_EXIT = false;
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 10s);
        std::unique_ptr<QTcpSocket> game(server.nextPendingConnection());
        QTRY_COMPARE_WITH_TIMEOUT(host->mTelnet.getConnectionState(), QAbstractSocket::ConnectedState, 10s);

        // The save question, then the notice that the quit was called off
        QStringList asked;
        QTimer modalWatch;
        connect(&modalWatch, &QTimer::timeout, this, [&asked]() {
            if (auto dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
                asked.append(question(dialog));
                dialog->reject();
            }
        });
        modalWatch.start(50);
        std::optional<bool> outlivedReconnect;
        bool closedInReconnect = false;
        QTimer::singleShot(0, host, [&host, &outlivedReconnect, &closedInReconnect]() {
            host->mTelnet.reconnect();
            outlivedReconnect = !host.isNull();
            closedInReconnect = host && host->closeStarted();
        });
        // From a handler of the disconnection the reconnect's abort reports, with the reconnect still on the stack
        connect(
                &host->mTelnet,
                &cTelnet::signal_disconnected,
                this,
                [this]() {
                    mWindow->close();
                },
                Qt::SingleShotConnection);

        QTRY_VERIFY_WITH_TIMEOUT(outlivedReconnect.has_value(), 30s);
        QVERIFY2(*outlivedReconnect, "the profile was deleted in the middle of its reconnect");
        QVERIFY2(closedInReconnect, "SETUP: the quit did not close the profile inside the reconnect");
        QVERIFY2(!asked.filter(asking).isEmpty(), qPrintable(qsl("SETUP: the other profile did not ask to be saved, so the quit was not cancelled; asked: \"%1\"").arg(asked.join(qsl("\", \"")))));
        QTRY_VERIFY2_WITH_TIMEOUT(host.isNull(), "the profile the cancelled quit closed was left loaded", 10s);
        QVERIFY(mWindow);
        QVERIFY(other);
        QCOMPARE(mWindow->mpTabBar->tabIndex(reconnecting), -1);
    }

    // The import runs the event loop to keep its progress dialog alive, so a quit can arrive with the import, and the
    // script that asked for it, still on the stack
    void test_aQuitDuringAMapImportWaitsForIt()
    {
        const QString name = mProfileNames.first();
        QVERIFY(provisionProfileOnDisk(name));
        mWindow->startAutoLogin({name}, true);
        const QPointer<Host> host = HostManager::self()->getHost(name);
        QVERIFY2(host, "the profile did not load");
        const QString mapFile = qsl("%1/quit-during-import.json").arg(mConfigDir.path());
        QVERIFY(host->getLuaInterpreter()->compileAndExecuteScript(qsl("openMapWidget()\n"
                                                                       "local area = addAreaName('quit-during-import')\n"
                                                                       "for id = 1, 20 do assert(addRoom(id)) setRoomArea(id, area) end\n"
                                                                       "assert(saveJsonMap([[%1]]))")
                                                                           .arg(mapFile)));

        bool quitDuringImport = false;
        bool quitHeld = false;
        bool importStopped = false;
        std::optional<bool> outlivedImport;
        QTimer::singleShot(0, host, [this, &host, &mapFile, &quitDuringImport, &quitHeld, &importStopped, &outlivedImport]() {
            QTimer::singleShot(0, mWindow, [this, &host, &quitDuringImport, &quitHeld]() {
                quitDuringImport = host->mpMap->mapOperationInProgress();
                // close() reports false only when its QCloseEvent was ignored
                quitHeld = !mWindow->close();
            });
            importStopped = host->getLuaInterpreter()->compileAndExecuteScript(qsl("local loaded, reason = loadJsonMap([[%1]])\n"
                                                                                   "assert(loaded == nil and reason == 'aborted by user')")
                                                                                       .arg(mapFile));
            outlivedImport = mWindow && host;
        });

        QTRY_VERIFY_WITH_TIMEOUT(outlivedImport.has_value(), 30s);
        QVERIFY2(quitDuringImport, "SETUP: the quit did not arrive inside the import");
        QVERIFY2(quitHeld, "the quit went ahead in the middle of the map import");
        QVERIFY2(*outlivedImport, "the quit deleted the profile in the middle of its map import");
        QVERIFY2(importStopped, "the quit did not stop the map import");
        QTRY_VERIFY2_WITH_TIMEOUT(mWindow.isNull(), "the quit asked for during the import never happened", 30s);
        QVERIFY(host.isNull());
    }
};

#include "ForceCloseTest.moc"
MUDLET_GROUPED_TEST_MAIN(ForceCloseTest)
