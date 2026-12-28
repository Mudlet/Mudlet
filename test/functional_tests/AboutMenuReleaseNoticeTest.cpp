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
 * When an update is found the toolbar's About button says so, but the
 * "Check for updates..." item in the menubar's About menu kept saying
 * "Check for updates..." (#5110). The toolbar button itself becomes a green "!"
 * and the word "Update", in place of the old colour picture. A build without
 * the updater gets the same button once a package manager has installed a
 * newer Mudlet over the running one.
 *
 * Run with: ctest -R AboutMenuReleaseNoticeTest -V
 */

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QImage>
#include <QMessageBox>
#include <QNetworkProxy>
#include <QScopeGuard>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QToolBar>
#include <QToolButton>
#include <QtTest/QtTest>

#include <memory>

#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "mudlet.h"
#include "uiDesign.h"
#if defined(INCLUDE_UPDATER)
#include "updater.h"
#include "updater/Feed.h"
#include "updater/UpdateDialog.h"
#endif

#include "GroupedTest.h"

class AboutMenuReleaseNoticeTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;

    // By the actions on the bar: each check leaves the button before it hidden among the bar's children
    static QAction* updateAction()
    {
        QToolBar* pBar = mudlet::self()->mpMainToolBar;
        for (QAction* pAction : pBar->actions()) {
            if (const QWidget* pWidget = pBar->widgetForAction(pAction); pWidget && pWidget->objectName() == qsl("aboutUpdateButton")) {
                return pAction;
            }
        }
        return nullptr;
    }

    static QToolButton* updateButton()
    {
        QAction* pAction = updateAction();
        return pAction ? qobject_cast<QToolButton*>(mudlet::self()->mpMainToolBar->widgetForAction(pAction)) : nullptr;
    }

#if defined(INCLUDE_UPDATER)
    // The most heavily inked pixel below the glyph, which is the middle of a stroke of the word. At its own size:
    // on a bar too narrow for it, the button sits in the overflow at the 640x480 of a widget never laid out
    static QColor wordInk(QToolButton* pButton, const QColor& page)
    {
        pButton->resize(pButton->sizeHint());
        const QImage image = pButton->grab().toImage().convertToFormat(QImage::Format_ARGB32);
        const auto distance = [](const QColor& a, const QColor& b) {
            return std::abs(a.red() - b.red()) + std::abs(a.green() - b.green()) + std::abs(a.blue() - b.blue());
        };
        QColor best = page;
        for (int y = image.height() * 2 / 3; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                const QColor colour = image.pixelColor(x, y);
                if (colour.alpha() > 127 && distance(colour, page) > distance(best, page)) {
                    best = colour;
                }
            }
        }
        return best;
    }
#endif

private slots:
    void initTestCase()
    {
#if !defined(INCLUDE_UPDATER) && !defined(Q_OS_LINUX)
        QSKIP("built without the updater, and only on Linux does anything else put the button on the bar");
#else
        if (portableMarkerPresent()) {
            QSKIP("portable.txt present - it takes precedence over XDG_CONFIG_HOME, so the config dir cannot be redirected");
        }
        QVERIFY(mConfigDir.isValid());
        QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles").arg(mConfigDir.path())));
        qputenv("XDG_CONFIG_HOME", mConfigDir.path().toUtf8());

        mudlet::start();
        mudlet::self()->setupConfig();
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>(qsl("MudletInstanceCoordinator")));
        mudlet::self()->init();
#if defined(INCLUDE_UPDATER)
        QVERIFY(mudlet::self()->pUpdater);
#endif
#endif
    }

#if !defined(INCLUDE_UPDATER)
    // With no profile open, as at the connection dialog
    void test_installedVersionOffersRestart()
    {
        // Checked inside the slot: with some Qt installs moc does not see Q_OS_LINUX, so a guard around it leaves moc calling a slot the compiler never declares
#if defined(Q_OS_LINUX)
        auto* pMudlet = mudlet::self();
        QVERIFY(!pMudlet->getActiveHost());
        QVERIFY(!updateButton());
        QVERIFY(!pMudlet->dactionUpdate->isVisible());
        const QString restartText = mudlet::tr("Update installed - restart to apply");
        const auto restartItems = [&restartText]() {
            int found = 0;
            for (const QAction* pItem : updateButton()->menu()->actions()) {
                found += pItem->text() == restartText ? 1 : 0;
            }
            return found;
        };

        QVERIFY(QMetaObject::invokeMethod(pMudlet, "slot_newVersionInstalled", Q_ARG(QString, qsl("5.1.0"))));

        QVERIFY2(updateButton(), "a newer Mudlet installed over this one put no update button on the toolbar");
        QCOMPARE(updateButton()->text(), mudlet::tr("Update"));
        QVERIFY2(updateButton()->toolTip().contains(qsl("5.1.0")), "the button does not say which version was installed");
        QCOMPARE(restartItems(), 1);
        QVERIFY(updateButton()->menu()->actions().contains(pMudlet->findChild<QAction*>(qsl("about_action"))));
        QVERIFY(pMudlet->dactionUpdate->isVisible());
        QCOMPARE(pMudlet->dactionUpdate->text(), restartText);

        // A second install in the same session
        QVERIFY(QMetaObject::invokeMethod(pMudlet, "slot_newVersionInstalled", Q_ARG(QString, qsl("5.2.0"))));

        QVERIFY(updateButton()->toolTip().contains(qsl("5.2.0")));
        QCOMPARE(restartItems(), 1);
        const QList<QAction*> actions = pMudlet->mpMainToolBar->actions();
        const int position = actions.indexOf(updateAction());
        QVERIFY2(position + 1 < actions.size(), "the second install sent the button to the far end of the bar");
        QCOMPARE(actions.at(position + 1)->objectName(), qsl("fullscreen_action"));
#endif
    }
#endif

#if defined(INCLUDE_UPDATER)
    void test_menuItemAnnouncesAvailableUpdates()
    {
        auto* pMudlet = mudlet::self();
        QCOMPARE(pMudlet->dactionUpdate->text(), qsl("Check for updates..."));

        emit pMudlet->pUpdater->signal_updateAvailable();

        QCOMPARE(pMudlet->dactionUpdate->text(), mudlet::tr("Review update..."));
        QVERIFY(updateButton());
        QCOMPARE(updateButton()->toolTip(), mudlet::tr("<p>About Mudlet</p><p><i>An update is now available!</i></p>"));
        QStringList popupItems;
        for (const QAction* pItem : updateButton()->menu()->actions()) {
            popupItems << pItem->text();
        }
        QVERIFY2(popupItems.contains(mudlet::tr("Review update...")), qPrintable(popupItems.join(qsl(", "))));
    }

    void test_toolbarButtonSaysUpdateInGreen()
    {
        auto* pMudlet = mudlet::self();
        pMudlet->show();
        QVERIFY(QTest::qWaitForWindowExposed(pMudlet));
        emit pMudlet->pUpdater->signal_updateAvailable();

        const auto glyphInUpdateInk = [](QToolButton* pButton) {
            const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
            const QColor ink = uiDesign::readableOn(tokens.page, uiDesign::stateColor(uiDesign::scmStateHue_update, tokens.darkPage), tokens.text, uiDesign::scmTextMinimumRatio);
            const QImage expected = uiDesign::tintedGlyph(uiDesign::glyphPixmap(qsl(":/icons/toolbar-about-update.svg")), ink).toImage().convertToFormat(QImage::Format_ARGB32);
            return !expected.isNull() && pButton->icon().pixmap(expected.size()).toImage().convertToFormat(QImage::Format_ARGB32) == expected;
        };
        // Before any appearance change, which draws the glyph again by another route
        QVERIFY2(updateButton() && glyphInUpdateInk(updateButton()), "the button a found update puts on the bar does not show the \"!\" in the update ink");

        for (const auto appearance : {enums::Appearance::dark, enums::Appearance::light}) {
            pMudlet->setAppearance(appearance);
            QCoreApplication::processEvents();
            QToolButton* pButton = updateButton();
            QVERIFY2(pButton, "no button named aboutUpdateButton is on the toolbar after an update was found");
            QCOMPARE(pButton->text(), mudlet::tr("Update"));

            const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
            const QColor ink = uiDesign::readableOn(tokens.page, uiDesign::stateColor(uiDesign::scmStateHue_update, tokens.darkPage), tokens.text, uiDesign::scmTextMinimumRatio);
            QVERIFY2(uiDesign::contrastRatio(ink, tokens.page) >= uiDesign::scmTextMinimumRatio, "the word cannot be read on the bar");

            QVERIFY2(glyphInUpdateInk(pButton), qPrintable(qsl("the button's glyph is not the \"!\" in %1").arg(ink.name())));

            // A blend of the word's ink with the grey bar keeps the ink's hue, and a grey word has none
            const QColor word = wordInk(pButton, tokens.page);
            QVERIFY2(std::abs(word.hueF() - ink.hueF()) < 0.03, qPrintable(qsl("the word is drawn in %1 where the ink is %2").arg(word.name(), ink.name())));

            const QString sheet = pMudlet->mpMainToolBar->styleSheet();
            QVERIFY2(sheet.contains(qsl("QToolButton#aboutUpdateButton:hover { color: %1; }").arg(ink.name())), "the word loses the ink under the pointer");
            QVERIFY2(sheet.contains(qsl("QToolButton#aboutUpdateButton::menu-indicator { image: none; }")), "Qt's menu arrow is still drawn over the word");
        }
        pMudlet->setAppearance(enums::Appearance::dark);
    }

    void test_aLaterCheckLeavesTheButtonWhereItWas()
    {
        auto* pMudlet = mudlet::self();
        emit pMudlet->pUpdater->signal_updateAvailable();
        emit pMudlet->pUpdater->signal_updateAvailable();

        const QList<QAction*> actions = pMudlet->mpMainToolBar->actions();
        const int position = actions.indexOf(updateAction());
        QVERIFY2(position >= 0, "no update button is on the toolbar");
        QVERIFY2(position + 1 < actions.size(), "a later check sent the button to the far end of the bar");
        QCOMPARE(actions.at(position + 1)->objectName(), qsl("fullscreen_action"));
        QVERIFY2(!actions.contains(pMudlet->findChild<QAction*>(qsl("about_action"))), "the plain About action is back on the bar beside the update button");
    }

    void test_buttonFollowsTheToolbarIconSize()
    {
        auto* pMudlet = mudlet::self();
        emit pMudlet->pUpdater->signal_updateAvailable();
        pMudlet->setToolBarIconSize(4);
        QCOMPARE(updateButton()->iconSize(), pMudlet->mpMainToolBar->iconSize());

        emit pMudlet->pUpdater->signal_updateAvailable();
        QCOMPARE(updateButton()->iconSize(), pMudlet->mpMainToolBar->iconSize());
        pMudlet->setToolBarIconSize(3);
    }

    // With no profile open there is no console to print the failure in
    void test_failedCheckWithoutProfileIsShown()
    {
        auto* pMudlet = mudlet::self();
        QVERIFY(!pMudlet->getActiveHost());
        const QString error = qsl("Could not connect to the update server: Host not found");

        const auto shownBoxes = [pMudlet]() {
            QList<QMessageBox*> shown;
            for (QMessageBox* pBox : pMudlet->findChildren<QMessageBox*>()) {
                if (pBox->isVisible()) {
                    shown << pBox;
                }
            }
            return shown;
        };

        emit pMudlet->pUpdater->signal_updateCheckFailed(qsl("Failed to install the update."));
        emit pMudlet->pUpdater->signal_updateCheckFailed(error);

        const QList<QMessageBox*> shown = shownBoxes();
        QVERIFY2(!shown.isEmpty(), "a failed update check with no profile open showed the player nothing");
        QCOMPARE(shown.size(), 1);
        QCOMPARE(shown.constFirst()->text(), error);
        shown.constFirst()->close();
    }

    // Read while playing (#3577): it must leave the main window usable, and so may be asked for
    // again while open, and must not keep Mudlet running once the main window has closed
    void test_changelogLeavesMainWindowUsable()
    {
        auto* pMudlet = mudlet::self();
        const auto shownChangelogs = [pMudlet]() {
            QList<dblsqd::UpdateDialog*> shown;
            for (dblsqd::UpdateDialog* pDialog : pMudlet->findChildren<dblsqd::UpdateDialog*>()) {
                if (pDialog->isVisible()) {
                    shown << pDialog;
                }
            }
            return shown;
        };

        // A changelog loads the feed, and a first TLS connection leaves Qt's CA-certificate store
        // behind for LeakSanitizer: refuse the request at a proxy before any TLS starts
        QTcpServer closedPort;
        QVERIFY(closedPort.listen(QHostAddress::LocalHost));
        const quint16 refusingPort = closedPort.serverPort();
        closedPort.close();
        const QNetworkProxy realProxy = QNetworkProxy::applicationProxy();
        QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::HttpProxy, qsl("127.0.0.1"), refusingPort));
        const auto restoreProxy = qScopeGuard([&realProxy]() {
            QNetworkProxy::setApplicationProxy(realProxy);
        });

        pMudlet->pUpdater->showChangelog();
        pMudlet->pUpdater->showChangelog();

        const QList<dblsqd::UpdateDialog*> shown = shownChangelogs();
        QCOMPARE(shown.size(), 1);
        QVERIFY2(!QApplication::activeModalWidget(), "an open changelog blocks the Mudlet window");
        shown.constFirst()->close();

        auto* pFeed = pMudlet->pUpdater->findChild<dblsqd::Feed*>();
        QVERIFY(pFeed);
        QTRY_VERIFY(!pFeed->isLoading());
    }

    // The feed keeps listing an installed update until Mudlet restarts into it
    void test_laterCheckKeepsRestartPrompt()
    {
        // Checked inside the slot: with some Qt installs moc does not see Q_OS_MACOS, so a guard around it leaves moc calling a slot the compiler never declares
#if defined(Q_OS_MACOS)
        QSKIP("Sparkle installs and relaunches updates itself on macOS, so the menu has no restart prompt");
#else
        auto* pMudlet = mudlet::self();
        emit pMudlet->pUpdater->signal_updateInstalled();
        QCOMPARE(pMudlet->dactionUpdate->text(), qsl("Update installed - restart to apply"));

        emit pMudlet->pUpdater->signal_updateAvailable();

        QCOMPARE(pMudlet->dactionUpdate->text(), qsl("Update installed - restart to apply"));
#endif
    }
#endif
};

#include "AboutMenuReleaseNoticeTest.moc"
MUDLET_GROUPED_TEST_MAIN(AboutMenuReleaseNoticeTest)
