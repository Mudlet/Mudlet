/***************************************************************************
 *   Copyright (C) 2026 by Mudlet Developers                               *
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

#include <QFileInfo>
#include <QScreen>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include "Host.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "ProfileTestHelper.h"
#include "TDetachedWindow.h"
#include "TTabBar.h"
#include "TelnetServerStub.h"
#include "mudlet.h"

#include "GroupedTest.h"

// A detach has to leave the window on screen, from the tab's context menu or from a tab dropped near a screen edge.
class DetachedWindowPlacementTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    QString mPort;
    const QString mLocalhost = qsl("localhost");
    const QString mFirstHostname = qsl("DetachedWindowPlacement-First");
    const QString mSecondHostname = qsl("DetachedWindowPlacement-Second");

    static bool portableMarkerPresent()
    {
        return QFileInfo::exists(qsl("%1/portable.txt").arg(QCoreApplication::applicationDirPath())) || QFileInfo::exists(qsl("%1/.config/mudlet/portable.txt").arg(QDir::homePath()));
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

        mpServer = new TelnetServerStub(qApp);
        mpServer->start(mLocalhost, 0);
        mPort = QString::number(mpServer->serverPort());
        mudlet::start();
        mudlet::self()->setupConfig();
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        mudlet::self()->show();

        deleteProfileDirectory(mFirstHostname);
        deleteProfileDirectory(mSecondHostname);
        // Two of them: detachTab() leaves the main window at least one tab
        startProfile(mFirstHostname);
        if (QTest::currentTestFailed()) {
            return;
        }
        startProfile(mSecondHostname);
    }

    void cleanupTestCase()
    {
        delete mpServer;
        mpServer = nullptr;
        if (mudlet::self()) {
            deleteProfileDirectory(mFirstHostname);
            deleteProfileDirectory(mSecondHostname);
            delete mudlet::self();
        }
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    void init() { QVERIFY2(mudlet::self()->getDetachedWindows().isEmpty(), "a detached window was left over from an earlier case"); }

    void cleanup()
    {
        const QStringList detachedProfiles = mudlet::self()->getDetachedWindows().keys();
        for (const QString& profileName : detachedProfiles) {
            mudlet::self()->slot_tabReattachRequested(profileName);
        }
    }

    void test_aDetachedWindowStartsOnScreen_data()
    {
        const QScreen* pScreen = mudlet::self()->screen();
        QVERIFY(pScreen);
        const QRect available = pScreen->availableGeometry();
        QTest::addColumn<bool>("fromContextMenu");
        QTest::addColumn<QPoint>("drop");
        QTest::newRow("context menu") << true << QPoint();
        QTest::newRow("dropped at the top left corner") << false << available.topLeft() + QPoint(2, 2);
        // A real drop at (0, 0) is a point like any other, not the context menu's lack of one
        QTest::newRow("dropped at the screen's origin") << false << available.topLeft();
        QTest::newRow("dropped at the bottom right corner") << false << available.bottomRight() - QPoint(2, 2);
        QTest::newRow("dropped on no screen") << false << QPoint(-5000, -5000);
        QTest::newRow("dropped mid-screen") << false << available.topLeft() + QPoint(available.width() / 2, available.height() / 8);
    }

    void test_aDetachedWindowStartsOnScreen()
    {
        QFETCH(bool, fromContextMenu);
        QFETCH(QPoint, drop);
        const QScreen* pScreen = mudlet::self()->screen();
        QVERIFY(pScreen);
        const QRect available = pScreen->availableGeometry();

        const int tabIndex = mudlet::self()->mpTabBar->tabIndex(mSecondHostname);
        QVERIFY(tabIndex > 0);
        if (fromContextMenu) {
            mudlet::self()->detachTab(tabIndex, std::nullopt);
        } else {
            mudlet::self()->slot_tabDetachRequested(tabIndex, drop);
        }
        TDetachedWindow* pWindow = mudlet::self()->getDetachedWindows().value(mSecondHostname);
        QVERIFY(pWindow);

        const QRect frame = pWindow->frameGeometry();
        QString message;
        QDebug(&message).nospace() << "the window " << frame << " is not on the screen's available area " << available;
        QVERIFY2(available.contains(frame.topLeft()), qPrintable(message));
        // A window bigger than the screen cannot fit across it, but its top left corner can still be on it
        if (frame.width() <= available.width()) {
            QVERIFY2(frame.right() <= available.right(), qPrintable(message));
        }
        if (frame.height() <= available.height()) {
            QVERIFY2(frame.bottom() <= available.bottom(), qPrintable(message));
        }
        // Where it fits, the window opens just above and left of the drop, under the cursor
        if (QTest::currentDataTag() == QByteArrayLiteral("dropped at the screen's origin")) {
            QCOMPARE(frame.topLeft(), available.topLeft());
        }
        if (QTest::currentDataTag() == QByteArrayLiteral("dropped mid-screen")) {
            QCOMPARE(frame.topLeft(), drop - QPoint(50, 25));
        }
    }

private:
    void startProfile(const QString& hostname)
    {
        auto host = TestProfile::create(hostname, mLocalhost, mPort);
        if (!host) {
            QFAIL("No active host available for the test.");
        }
        if (!TestProfile::waitForConnection(host)) {
            QFAIL("Could not connect with the host.");
        }
    }

    void deleteProfileDirectory(const QString& profileName)
    {
        QDir dir(MudletApp::getMudletPath(enums::profileHomePath, profileName));
        if (dir.exists()) {
            dir.removeRecursively();
        }
    }
};

#include "DetachedWindowPlacementTest.moc"
MUDLET_GROUPED_TEST_MAIN(DetachedWindowPlacementTest)
