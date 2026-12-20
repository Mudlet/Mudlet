/***************************************************************************
 *   Copyright (C) 2026 by Mudlet Developers - mudlet@mudlet.org           *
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
 * Guards the About dialog's widget shell: nothing painted onto the splash, the
 * Copy button, third-party rows held against the bundled data, no Patreon
 * button on Steam builds, the Patreon button drawn by the shared primary
 * button recipe, a Tab stop only where there is a link to show, and every
 * link card's whole address.
 *
 * Run with: ctest -R AboutDialogShellTest -V
 */

#include <algorithm>

#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QGridLayout>
#include <QGroupBox>
#include <QImage>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedWidget>
#include <QStyleOptionButton>
#include <QScopeGuard>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextDocument>
#include <QTextDocumentFragment>
#include <QTimer>
#include <QToolButton>
#include <QtTest/QtTest>

#include "AboutLinkButton.h"
#include "AboutSupporterBanner.h"
#include "Host.h"
#include "MudletApp.h"
#include "PixelTestHelper.h"
#include "ProfileSessionTestHelper.h"
#include "dlgAboutDialog.h"
#include "mudlet.h"
#include "uiDesign.h"

#include "GroupedTest.h"

using namespace std::chrono_literals;

// Stands in for the browser and the mail program
class AboutUrlCatcher : public QObject
{
    Q_OBJECT

public:
    QList<QUrl> opened;

public slots:
    void open(const QUrl& url) { opened << url; }
};

class AboutDialogShellTest : public QObject
{
    Q_OBJECT

private:
    TestProfile::Session mSession;
    dlgAboutDialog* mpDialog = nullptr;
    const QString mProfileName = qsl("AboutDialogShell-Test-Profile");

    // Fixed here: counting what the dialog shows would pass an empty page
    static constexpr int scmSwordsSupporters = 6;
    static constexpr int scmPlaqueSupporters = 2;

    // Summed over the three channels, as TestPixels::distance() measures
    static constexpr int scmStatesApart = 12;

    // Far more than a page has with every licence open, so a chain that never comes back round fails rather than hangs
    static constexpr int scmMostTabStops = 1000;

    // A card's rounded corner and its hairline, which are drawn across from the words
    static constexpr int scmCardCornerClearance = 10;

    static QString plainWords(const QLabel* pLabel) { return QTextDocumentFragment::fromHtml(pLabel->text()).toPlainText().trimmed().left(80); }

    // The words of each link, in the order Tab reaches them; formatting inside one splits it into fragments
    static QStringList linkWords(const QLabel* pLabel)
    {
        QTextDocument document;
        document.setHtml(pLabel->text());
        QStringList words;
        for (QTextBlock block = document.begin(); block.isValid(); block = block.next()) {
            QString previousHref;
            for (auto it = block.begin(); !it.atEnd(); ++it) {
                const QTextCharFormat format = it.fragment().charFormat();
                const QString href = format.isAnchor() ? format.anchorHref() : QString();
                if (!href.isEmpty()) {
                    if (href == previousHref) {
                        words.last().append(it.fragment().text());
                    } else {
                        words << it.fragment().text();
                    }
                }
                previousHref = href;
            }
        }
        return words;
    }

    // The way mudlet::slot_showAboutDialog() opens it
    dlgAboutDialog* openDialog()
    {
        auto* pDialog = new dlgAboutDialog(mudlet::self());
        pDialog->show();
        static_cast<void>(QTest::qWaitForWindowExposed(pDialog));
        QCoreApplication::processEvents();
        return pDialog;
    }

    static QList<QToolButton*> navButtons(const dlgAboutDialog* pDialog)
    {
        QList<QToolButton*> buttons;
        for (const QString& key : QStringList{qsl("mudlet"), qsl("supporters"), qsl("license"), qsl("thirdparty")}) {
            buttons << pDialog->findChild<QToolButton*>(qsl("aboutNavButton_%1").arg(key));
        }
        return buttons;
    }

    // Drawn as QPushButton::paintEvent draws, with the state on the option: QTest::mouseMove does not set
    // WA_UnderMouse, so a hover sent from a test does not reliably reach the sheet's :hover
    static QColor fillOf(QPushButton* pButton, const QStyle::State state, const QColor& page)
    {
        QImage image(pButton->size(), QImage::Format_ARGB32);
        image.setDevicePixelRatio(1.0);
        image.fill(page);
        QStyleOptionButton option;
        option.initFrom(pButton);
        option.rect = pButton->rect();
        option.text = pButton->text();
        option.state &= ~(QStyle::State_MouseOver | QStyle::State_Sunken | QStyle::State_Raised | QStyle::State_HasFocus);
        option.state |= state;
        {
            QPainter painter(&image);
            pButton->style()->drawControl(QStyle::CE_PushButton, &option, &painter, pButton);
        }
        // Inside the leading padding: clear of the centred word and below the rounded corner
        return image.pixelColor(QPoint(uiDesign::scmInputBorderWidth + 3, image.height() / 2));
    }

private slots:
    void initTestCase()
    {
        if (TestProfile::Session::configCannotBeRedirected()) {
            QSKIP(TestProfile::Session::configCannotBeRedirectedReason());
        }

        QVERIFY2(mSession.startMudlet(), qPrintable(mSession.why()));
        // Some assertions match English text
        mudlet::self()->setInterfaceLanguage(qsl("en_US"));

        QVERIFY2(mSession.openProfile(mProfileName), qPrintable(mSession.why()));

        mpDialog = openDialog();
        QVERIFY2(mpDialog, "the About dialog could not be opened");
    }

    void cleanupTestCase()
    {
        delete mpDialog;
        mpDialog = nullptr;
        mSession.stop();
    }

    void test_theShellIsAColumnOfArtAndFourPages()
    {
        QVERIFY2(mpDialog->findChild<QWidget*>(qsl("aboutShell")), "the dialog has no 'aboutShell' - it is still the .ui file's own layout");
        QVERIFY2(mpDialog->findChild<QWidget*>(qsl("aboutArtColumn")), "the artwork has no column of its own");

        auto* pStack = mpDialog->findChild<QStackedWidget*>(qsl("aboutStack"));
        QVERIFY2(pStack, "the dialog has no 'aboutStack' of pages");
        QCOMPARE(pStack->count(), 4);

        const QStringList keys{qsl("mudlet"), qsl("supporters"), qsl("license"), qsl("thirdparty")};
        const QList<QToolButton*> buttons = navButtons(mpDialog);
        for (int index = 0; index < keys.size(); ++index) {
            QToolButton* pButton = buttons.at(index);
            QVERIFY2(pButton, qPrintable(qsl("there is no 'aboutNavButton_%1'").arg(keys.at(index))));
            QVERIFY2(pButton->isCheckable(), qPrintable(qsl("the %1 button does not say whether its page is the one on show").arg(keys.at(index))));
            QVERIFY2(!pButton->icon().isNull(), qPrintable(qsl("the %1 button carries no glyph").arg(keys.at(index))));
        }

        // Every button in turn, so that a stack wired to one page cannot pass
        for (int index = 0; index < keys.size(); ++index) {
            buttons.at(index)->click();
            QCoreApplication::processEvents();
            const QWidget* pShown = pStack->currentWidget();
            const QString wanted = qsl("aboutPage_%1").arg(keys.at(index));
            QVERIFY2(pShown && pShown->objectName() == wanted,
                     qPrintable(qsl("clicking the %1 button showed '%2' rather than '%3'").arg(keys.at(index), pShown ? pShown->objectName() : qsl("nothing"), wanted)));
            QVERIFY2(buttons.at(index)->isChecked(), qPrintable(qsl("the %1 button is not lit while its own page is showing").arg(keys.at(index))));
        }

        // The footer's licence link goes through showPage()
        buttons.at(0)->click();
        QCoreApplication::processEvents();
        QVERIFY(QMetaObject::invokeMethod(mpDialog, "showPage", Q_ARG(QString, qsl("license"))));
        QCoreApplication::processEvents();
        QCOMPARE(pStack->currentWidget()->objectName(), qsl("aboutPage_license"));
        QVERIFY2(buttons.at(2)->isChecked(), "showPage(\"license\") moved the stack without lighting the License button");

        // The .ui file's browser is reused so the GPL and its translator note travel with it
        QVERIFY2(mpDialog->findChild<QGroupBox*>(qsl("aboutLicenseNotice")), "the License page has no notice card over the licence");
        auto* pLicence = mpDialog->findChild<QTextBrowser*>(qsl("textBrowser_license"));
        QVERIFY2(pLicence, "the dialog has no 'textBrowser_license' at all");
        QVERIFY2(pLicence->isVisible(), "the .ui file's licence browser is not on the License page");
        QVERIFY2(pLicence->toPlainText().contains(qsl("GNU GENERAL PUBLIC LICENSE")), "the licence browser does not hold the GPL");
        buttons.at(0)->click();
        QCoreApplication::processEvents();

        // A chip row that cannot wrap widens a maker's card and pushes the
        // third link column off the page
        auto* pMudletPage = mpDialog->findChild<QScrollArea*>(qsl("aboutPage_mudlet"));
        QVERIFY2(pMudletPage, "there is no 'aboutPage_mudlet'");
        for (const QSize& size : QList<QSize>{QSize(1080, 680), QSize(900, 560)}) {
            // The constructor clamps its opening size to the screen, which
            // offscreen is smaller than either of these
            mpDialog->resize(size);
            TestPixels::settle();
            const int overflow = pMudletPage->horizontalScrollBar()->maximum();
            qInfo().noquote() << qsl("  at %1x%2 the Mudlet page scrolls %3px sideways").arg(QString::number(mpDialog->width()), QString::number(mpDialog->height()), QString::number(overflow));
            QVERIFY2(overflow == 0,
                     qPrintable(qsl("the Mudlet page scrolls %1px sideways at %2x%3 - something on it is wider than the column it is in")
                                        .arg(QString::number(overflow), QString::number(mpDialog->width()), QString::number(mpDialog->height()))));
        }
    }

    // Read off the resolved font, not the sheet: Qt's stylesheet parser
    // silently drops a percentage font size
    void test_theShellsWordsAreSetAtTheStepsTheScaleNames()
    {
        auto* pName = mpDialog->findChild<QLabel*>(qsl("aboutName"));
        QVERIFY2(pName, "the dialog has no 'aboutName'");
        QCOMPARE(pName->font().pointSize(), uiDesign::typeSize(uiDesign::TypeStep::Title));

        auto* pVersion = mpDialog->findChild<QLabel*>(qsl("aboutVersion"));
        QVERIFY2(pVersion, "the dialog has no 'aboutVersion'");
        QCOMPARE(pVersion->font().pointSize(), uiDesign::typeSize(uiDesign::TypeStep::Caption));

        QLabel* pChip = nullptr;
        for (QLabel* pCandidate : mpDialog->findChildren<QLabel*>()) {
            if (pCandidate->property("aboutChip").toBool() && pCandidate->isVisible()) {
                pChip = pCandidate;
                break;
            }
        }
        QVERIFY2(pChip, "the dialog shows no chip, so the caption step is not being read off one");
        QCOMPARE(pChip->font().pointSize(), uiDesign::typeSize(uiDesign::TypeStep::Caption));

        // Four equal steps would pass every comparison above
        QVERIFY2(uiDesign::typeSize(uiDesign::TypeStep::Caption) < uiDesign::typeSize(uiDesign::TypeStep::Body)
                         && uiDesign::typeSize(uiDesign::TypeStep::Body) < uiDesign::typeSize(uiDesign::TypeStep::Title)
                         && uiDesign::typeSize(uiDesign::TypeStep::Title) < uiDesign::typeSize(uiDesign::TypeStep::Display),
                 qPrintable(qsl("the four steps are %1/%2/%3/%4 rather than four sizes apart")
                                    .arg(QString::number(uiDesign::typeSize(uiDesign::TypeStep::Caption)),
                                         QString::number(uiDesign::typeSize(uiDesign::TypeStep::Body)),
                                         QString::number(uiDesign::typeSize(uiDesign::TypeStep::Title)),
                                         QString::number(uiDesign::typeSize(uiDesign::TypeStep::Display)))));
    }

    void test_theArtworkCarriesNoPaintedText()
    {
        auto* pArt = mpDialog->findChild<QLabel*>(qsl("mudletTitleLabel"));
        QVERIFY2(pArt, "the dialog has no 'mudletTitleLabel'");
        const QPixmap shown = pArt->pixmap();
        QVERIFY2(!shown.isNull(), "the artwork label carries no picture at all");

        auto* pVersion = mpDialog->findChild<QLabel*>(qsl("aboutVersion"));
        QVERIFY2(pVersion, "the version is not a label - it is still painted onto the picture");
        // APP_VERSION is not defined for this test; scmVersion is "Mudlet "
        // followed by exactly what this label shows
        QVERIFY2(!pVersion->text().isEmpty(), "the version label is empty");
        QCOMPARE(MudletApp::scmVersion(), qsl("Mudlet %1").arg(pVersion->text()));
        QVERIFY2(pVersion->text().endsWith(MudletApp::buildSuffix()), qPrintable(qsl("the version label \"%1\" does not end with this build's own suffix").arg(pVersion->text())));

        // Not a second getSplashScreen() call: on 1 April that returns one of
        // twenty-four Easter eggs at random
        const QImage splash = mpDialog->splashImage();
        QVERIFY2(!splash.isNull(), "the dialog kept no splash image, so there is no picture to compare against");
        const QSize logical = shown.deviceIndependentSize().toSize();
        const int expectedHeight = qRound(static_cast<qreal>(splash.height()) * logical.width() / splash.width());
        QVERIFY2(qAbs(logical.height() - expectedHeight) <= 1,
                 qPrintable(qsl("the artwork is %1x%2 where the splash scaled to that width is %1x%3 - something else is in the label")
                                    .arg(QString::number(logical.width()), QString::number(logical.height()), QString::number(expectedHeight))));

        // The old text was painted centred at y=270 and y=340 of a 360-tall
        // picture; painted type differs in thousands of pixels, while the
        // rounded corners and the hairline lie outside this band
        const QImage drawn = shown.toImage().convertToFormat(QImage::Format_ARGB32);
        const QImage plain = splash.scaledToWidth(drawn.width(), Qt::SmoothTransformation).convertToFormat(QImage::Format_ARGB32);
        const int shortest = std::min(drawn.height(), plain.height());
        const int from = shortest * 70 / 100;
        const int to = shortest * 98 / 100;
        const int left = drawn.width() * 8 / 100;
        const int right = drawn.width() * 92 / 100;
        int differing = 0;
        int read = 0;
        for (int y = from; y < to; ++y) {
            for (int x = left; x < right; ++x) {
                ++read;
                const QColor was = plain.pixelColor(x, y);
                const QColor now = drawn.pixelColor(x, y);
                if (!TestPixels::readsAs(was, now, 8)) {
                    ++differing;
                }
            }
        }
        qInfo().noquote() << qsl("  the artwork is %1x%2 and %3 of %4 pixels in the band the version used to be painted across differ from the plain splash")
                                     .arg(QString::number(logical.width()), QString::number(logical.height()), QString::number(differing), QString::number(read));
        QVERIFY2(read > 0, "the band the old text was painted across is empty, so nothing was compared");
        QVERIFY2(differing * 100 < read,
                 qPrintable(qsl("%1 of %2 pixels of the artwork's lower band are not the splash's own - something is still painted onto the picture")
                                    .arg(QString::number(differing), QString::number(read))));
    }

    void test_copyWritesTheBuildInformationToTheClipboard()
    {
        QApplication::clipboard()->clear();
        auto* pButton = mpDialog->findChild<QPushButton*>(qsl("aboutCopyBuildInfo"));
        QVERIFY2(pButton, "the art column has no 'aboutCopyBuildInfo' button");
        const QString resting = pButton->text();
        QVERIFY2(mpDialog->findChild<QPushButton*>(qsl("aboutCopyButton")), "the build information card has no 'aboutCopyButton'");
        // Shortened, as the case reads that the word comes back rather than when. Long
        // enough still for the reading straight after the click to see the changed word.
        auto* pFeedback = mpDialog->findChild<QTimer*>(qsl("aboutCopyFeedback"));
        QVERIFY2(pFeedback, "the dialog has no 'aboutCopyFeedback' timer to put the button's word back");
        const auto feedbackInterval = pFeedback->intervalAsDuration();
        const auto restoreInterval = qScopeGuard([pFeedback, feedbackInterval]() {
            pFeedback->setInterval(feedbackInterval);
        });
        pFeedback->setInterval(200ms);

        pButton->click();
        QCoreApplication::processEvents();

        const QString onTheClipboard = QApplication::clipboard()->text();
        const QStringList lines = onTheClipboard.split(QChar::LineFeed, Qt::SkipEmptyParts);
        const QList<QPair<QString, QString>> rows = dlgAboutDialog::buildInfoRows();
        qInfo().noquote()
                << qsl("  the clipboard holds %1 line(s) against %2 build-information row(s); the first is \"%3\"").arg(QString::number(lines.size()), QString::number(rows.size()), lines.value(0));

        QVERIFY2(!onTheClipboard.isEmpty(), "Copy build information put nothing on the clipboard");
        QCOMPARE(lines.size(), rows.size());
        QCOMPARE(lines.first(), qsl("%1: %2").arg(rows.first().first, rows.first().second));
        QVERIFY2(lines.first().contains(MudletApp::scmVersion()), qPrintable(qsl("the first line is \"%1\", which does not name the version").arg(lines.first())));
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
        QVERIFY2(std::any_of(lines.cbegin(),
                             lines.cend(),
                             [](const QString& line) {
                                 return line.endsWith(qsl(": ") + QGuiApplication::platformName());
                             }),
                 qPrintable(qsl("nothing copied names the windowing system \"%1\", which Wayland and X11 bugs need: %2").arg(QGuiApplication::platformName(), lines.join(qsl(" | ")))));
#endif
        QVERIFY2(pButton->text() != resting, qPrintable(qsl("the button still reads \"%1\" straight after copying, so nothing says it worked").arg(pButton->text())));

        QTRY_COMPARE(pButton->text(), resting);
    }

    void test_everyThirdPartyRowOpensToItsLicence()
    {
        // isVisible() is false on a hidden page, whether the row is open or not
        QToolButton* pNav = mpDialog->findChild<QToolButton*>(qsl("aboutNavButton_thirdparty"));
        QVERIFY2(pNav, "there is no 'aboutNavButton_thirdparty'");
        pNav->click();
        QCoreApplication::processEvents();

        const QList<QToolButton*> toggles = mpDialog->findChildren<QToolButton*>(qsl("aboutThirdPartyToggle"));
        const QList<QLabel*> bodies = mpDialog->findChildren<QLabel*>(qsl("aboutThirdPartyBody"));
        const QVector<aboutThirdParty> components = dlgAboutDialog::thirdPartyComponents();
        qInfo().noquote() << qsl("  the Third party page shows %1 row(s) against %2 component(s) in this build").arg(QString::number(toggles.size()), QString::number(components.size()));

        QVERIFY2(!components.isEmpty(), "this build bundles no third-party components at all, so the page below proves nothing");
        QCOMPARE(toggles.size(), components.size());
        QCOMPARE(bodies.size(), components.size());

        for (QLabel* pBody : bodies) {
            QVERIFY2(!pBody->isVisible(), "a third-party licence is showing before its row has been opened");
            QVERIFY2(!pBody->text().isEmpty(), "a third-party row carries no licence text at all");
        }
        QVERIFY2(bodies.first()->textInteractionFlags().testFlag(Qt::TextSelectableByMouse), "a third-party licence cannot be selected with the mouse - the text browser it replaced could be");

        toggles.first()->setChecked(true);
        QCoreApplication::processEvents();
        QVERIFY2(bodies.first()->isVisible(), "opening the first third-party row did not show its licence");
        int stillHidden = 0;
        for (int index = 1; index < bodies.size(); ++index) {
            stillHidden += bodies.at(index)->isVisible() ? 0 : 1;
        }
        QCOMPARE(stillHidden, bodies.size() - 1);

        toggles.first()->setChecked(false);
        QCoreApplication::processEvents();
        QVERIFY2(!bodies.first()->isVisible(), "closing a third-party row left its licence on show");

        mpDialog->findChild<QToolButton*>(qsl("aboutNavButton_mudlet"))->click();
        QCoreApplication::processEvents();
    }

    void test_licenceWordsRunTheWholeWidthOfThePage()
    {
        mpDialog->findChild<QToolButton*>(qsl("aboutNavButton_license"))->click();
        QCoreApplication::processEvents();
        const auto* pNotice = mpDialog->findChild<QGroupBox*>(qsl("aboutLicenseNotice"));
        const auto* pLicence = mpDialog->findChild<QTextBrowser*>(qsl("textBrowser_license"));
        QVERIFY2(pNotice && pLicence, "the License page has lost its notice or its browser");
        QCOMPARE(pLicence->width(), pNotice->width());

        mpDialog->findChild<QToolButton*>(qsl("aboutNavButton_thirdparty"))->click();
        QCoreApplication::processEvents();
        const auto* pList = mpDialog->findChild<QGroupBox*>(qsl("aboutThirdPartyList"));
        const auto* pIntro = mpDialog->findChild<QLabel*>(qsl("aboutThirdPartyIntro"));
        QVERIFY2(pList && pIntro, "the Third party page has lost its list or its introduction");
        QCOMPARE(pIntro->width(), pList->width());

        auto* pToggle = mpDialog->findChild<QToolButton*>(qsl("aboutThirdPartyToggle"));
        const auto* pBody = mpDialog->findChild<QLabel*>(qsl("aboutThirdPartyBody"));
        QVERIFY2(pToggle && pBody, "the Third party page has no rows");
        pToggle->setChecked(true);
        QCoreApplication::processEvents();
        QCOMPARE(pBody->width(), pBody->parentWidget()->width());
        pToggle->setChecked(false);

        mpDialog->findChild<QToolButton*>(qsl("aboutNavButton_mudlet"))->click();
        QCoreApplication::processEvents();
    }

    void test_everySupporterHasABannerOfTheRightTier()
    {
        QToolButton* pNav = mpDialog->findChild<QToolButton*>(qsl("aboutNavButton_supporters"));
        QVERIFY2(pNav, "there is no 'aboutNavButton_supporters'");
        pNav->click();
        QCoreApplication::processEvents();

        const QList<uiDesign::AboutSupporterBanner*> banners = mpDialog->findChildren<uiDesign::AboutSupporterBanner*>();
        int withSwords = 0;
        QStringList names;
        for (const uiDesign::AboutSupporterBanner* pBanner : banners) {
            withSwords += pBanner->swords() ? 1 : 0;
            names << pBanner->name();
            QVERIFY2(!pBanner->name().isEmpty(), "a supporter banner carries no name");
            QCOMPARE(pBanner->accessibleName(), pBanner->name());
            // A centred widget is given its size hint rather than stretched, so
            // a pennant that hints at nothing is drawn as nothing
            QVERIFY2(pBanner->width() > 100 && pBanner->height() > 20,
                     qPrintable(qsl("the banner for \"%1\" is %2x%3").arg(pBanner->name(), QString::number(pBanner->width()), QString::number(pBanner->height()))));
        }
        qInfo().noquote() << qsl("  %1 banner(s), %2 of them with swords: %3").arg(QString::number(banners.size()), QString::number(withSwords), names.join(qsl(", ")));

        QCOMPARE(banners.size(), scmSwordsSupporters + scmPlaqueSupporters);
        QCOMPARE(withSwords, scmSwordsSupporters);

        mpDialog->findChild<QToolButton*>(qsl("aboutNavButton_mudlet"))->click();
        QCoreApplication::processEvents();
    }

    // A Steam build does not point anywhere money can change hands
    void test_steamModeOffersNoPatreon()
    {
        const bool wasSteam = mudlet::smSteamMode;
        mudlet::smSteamMode = true;
        auto* pSteamDialog = openDialog();
        const bool hasButton = pSteamDialog->findChild<QPushButton*>(qsl("aboutPatreonButton")) != nullptr;
        auto* pIntro = pSteamDialog->findChild<QLabel*>(qsl("aboutSupportersIntro"));
        const QString introText = pIntro ? pIntro->text() : QString();
        delete pSteamDialog;
        mudlet::smSteamMode = wasSteam;

        QVERIFY2(pIntro, "the Supporters page has no 'aboutSupportersIntro'");
        QVERIFY2(!hasButton, "a Steam build still offers the Patreon button");
        QVERIFY2(!introText.contains(qsl("<a")), qPrintable(qsl("a Steam build's supporters intro still carries a link: \"%1\"").arg(introText.simplified())));

        QVERIFY2(mpDialog->findChild<QPushButton*>(qsl("aboutPatreonButton")), "a non-Steam build has no Patreon button, so the check above says nothing");
    }

    // The window's own rule follows the shared recipe in one sheet, so a colour in it would win the tie with the
    // recipe's resting rule; it keeps only the bold word and the taller face
    void test_thePatreonButtonTakesThePrimaryButtonsStates()
    {
        mpDialog->findChild<QToolButton*>(qsl("aboutNavButton_supporters"))->click();
        QCoreApplication::processEvents();
        auto* pButton = mpDialog->findChild<QPushButton*>(qsl("aboutPatreonButton"));
        QVERIFY2(pButton, "the Supporters page has no 'aboutPatreonButton'");
        auto* pShell = mpDialog->findChild<QWidget*>(qsl("aboutShell"));
        QVERIFY2(pShell, "the dialog has no 'aboutShell' carrying the window's sheet");

        const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
        const QColor rest = fillOf(pButton, QStyle::State_Raised, tokens.page);
        const QColor hover = fillOf(pButton, QStyle::State_MouseOver | QStyle::State_Raised, tokens.page);
        const QColor pressed = fillOf(pButton, QStyle::State_MouseOver | QStyle::State_Sunken, tokens.page);
        const bool bold = pButton->font().bold();
        const int height = pButton->height();
        mpDialog->findChild<QToolButton*>(qsl("aboutNavButton_mudlet"))->click();
        QCoreApplication::processEvents();
        qInfo().noquote() << qsl("  the Patreon button reads rest %1, hover %2, pressed %3 against the accent %4; it is %5px tall and its word %6")
                                     .arg(rest.name(), hover.name(), pressed.name(), tokens.accent.name(), QString::number(height), bold ? qsl("bold") : qsl("not bold"));

        QVERIFY2(pButton->property(uiDesign::scmProp_primaryButton).toBool(), "the Patreon button does not carry uiPrimaryButton, so the shared primary recipe's states never reach it");

        const QString sheet = pShell->styleSheet();
        const QString selector = qsl("[aboutPrimaryButton=\"true\"]");
        int rules = 0;
        bool heightKept = false;
        for (qsizetype at = sheet.indexOf(selector); at != -1; at = sheet.indexOf(selector, at + 1)) {
            const qsizetype open = sheet.indexOf(QLatin1Char('{'), at);
            const qsizetype close = open == -1 ? -1 : sheet.indexOf(QLatin1Char('}'), open);
            QVERIFY2(close != -1, "an aboutPrimaryButton rule in the window's sheet has no body");
            const QString declarations = sheet.mid(open + 1, close - open - 1);
            ++rules;
            heightKept = heightKept || declarations.contains(qsl("min-height"));
            for (const QString& property : {qsl("background-color"), qsl("color"), qsl("border")}) {
                QVERIFY2(!declarations.contains(property),
                         qPrintable(qsl("the window's own aboutPrimaryButton rule writes %1, which outranks the shared primary recipe: \"%2\"").arg(property, declarations.simplified())));
            }
        }
        QVERIFY2(rules > 0, "the window's sheet has no aboutPrimaryButton rule, so nothing above was read");
        QVERIFY2(heightKept, "no aboutPrimaryButton rule sets min-height, so the button falls back to an ordinary button's height");

        QVERIFY2(TestPixels::distance(hover, tokens.accent) < TestPixels::distance(rest, tokens.accent),
                 qPrintable(qsl("the Patreon button reads %1 under the pointer, further from the accent %2 than its resting %3, so the pointer dims it")
                                    .arg(hover.name(), tokens.accent.name(), rest.name())));
        QVERIFY2(TestPixels::distance(pressed, hover) > scmStatesApart,
                 qPrintable(qsl("the Patreon button reads %1 pressed and %2 under the pointer, so a press looks like a hover").arg(pressed.name(), hover.name())));

        QVERIFY2(bold, "the Patreon button's word is not bold, so the window's own rule no longer reaches it");
        QVERIFY2(height > uiDesign::scmInputHeight,
                 qPrintable(qsl("the Patreon button is %1px tall, no taller than an ordinary button's %2px, so the window's own rule no longer reaches it")
                                    .arg(QString::number(height), QString::number(uiDesign::scmInputHeight))));
    }

    // QLabel bakes link colours into its document at setText() from the palette
    // of that moment, leaving anchors Qt blue (2.4:1 on dark); the readability
    // audit reads palettes and cannot see it
    void test_everyLinkCarriesTheAccentInBothAppearances()
    {
        auto* pFooter = mpDialog->findChild<QLabel*>(qsl("aboutFooter"));
        QVERIFY2(pFooter, "the art column has no 'aboutFooter'");
        QVERIFY2(pFooter->text().contains(qsl("<a ")), "the footer carries no link, so nothing below is measured");

        mudlet::self()->setAppearance(enums::Appearance::dark);
        QCoreApplication::processEvents();
        const QString onDark = uiDesign::themeTokens().accentText.name();
        const QString footerOnDark = pFooter->text();

        mudlet::self()->setAppearance(enums::Appearance::light);
        QCoreApplication::processEvents();
        const QString onLight = uiDesign::themeTokens().accentText.name();
        const QString footerOnLight = pFooter->text();
        const QString licenceHtml = mpDialog->findChild<QTextBrowser*>(qsl("textBrowser_license"))->document()->toHtml();

        mudlet::self()->setAppearance(enums::Appearance::systemSetting);
        QCoreApplication::processEvents();

        qInfo().noquote() << qsl("  the footer reads \"%1\" on dark and \"%2\" on light").arg(footerOnDark, footerOnLight);
        QVERIFY2(onDark != onLight, "the two appearances answer the same accent ink, so the check below cannot tell them apart");
        QVERIFY2(footerOnDark.contains(qsl("color: %1").arg(onDark)), qPrintable(qsl("the footer's link is not inked %1 on the dark appearance: \"%2\"").arg(onDark, footerOnDark)));
        QVERIFY2(footerOnLight.contains(qsl("color: %1").arg(onLight)),
                 qPrintable(qsl("the footer's link is not inked %1 on the light appearance - an appearance change did not re-ink it: \"%2\"").arg(onLight, footerOnLight)));
        // QTextDocument does not ink anchors with the licence head's anchor rule
        QVERIFY2(licenceHtml.contains(onLight, Qt::CaseInsensitive), qPrintable(qsl("the licence text's links do not carry the accent %1").arg(onLight)));
    }

    // Through the window, so Tab takes the route a real key press does
    void test_tabReachesEveryLinkInTheWordsAndNothingElseInThem()
    {
        const QStringList keys{qsl("mudlet"), qsl("supporters"), qsl("license"), qsl("thirdparty")};
        const QList<QToolButton*> buttons = navButtons(mpDialog);
        const QList<QToolButton*> rows = mpDialog->findChildren<QToolButton*>(qsl("aboutThirdPartyToggle"));
        auto restore = qScopeGuard([&]() {
            for (QToolButton* pRow : rows) {
                pRow->setChecked(false);
            }
            buttons.at(0)->click();
        });
        // Opened, so the licences' own links join the walk
        for (QToolButton* pRow : rows) {
            pRow->setChecked(true);
        }
        mpDialog->resize(1080, 680);
        mpDialog->activateWindow();
        QVERIFY2(QTest::qWaitForWindowActive(mpDialog), "the About dialog never became the active window, so no key reaches it");

        int chipsWithLinks = 0;
        int chipsWithout = 0;
        for (int page = 0; page < keys.size(); ++page) {
            QToolButton* pStart = buttons.at(page);
            pStart->click();
            TestPixels::settle();

            QHash<QLabel*, QStringList> expected;
            for (QLabel* pLabel : mpDialog->findChildren<QLabel*>()) {
                if (!pLabel->isVisible()) {
                    continue;
                }
                const QStringList links = linkWords(pLabel);
                const bool chip = pLabel->objectName() == qsl("aboutContactChip");
                if (links.isEmpty()) {
                    chipsWithout += chip ? 1 : 0;
                    QVERIFY2(!(pLabel->focusPolicy() & Qt::TabFocus),
                             qPrintable(qsl("on the %1 page '%2' has no link to show and is still a Tab stop: \"%3\"").arg(keys.at(page), pLabel->objectName(), plainWords(pLabel))));
                    continue;
                }
                chipsWithLinks += chip ? 1 : 0;
                expected.insert(pLabel, links);
            }
            QVERIFY2(!expected.isEmpty(), qPrintable(qsl("the %1 page shows no link in its words, so nothing below is walked").arg(keys.at(page))));

            for (const bool forwards : {true, false}) {
                const QString direction = qsl("%1 on the %2 page").arg(forwards ? qsl("Tab") : qsl("Shift+Tab"), keys.at(page));
                pStart->setFocus(Qt::OtherFocusReason);
                QHash<QLabel*, QStringList> reached;
                bool backAtTheStart = false;
                for (int step = 0; step < scmMostTabStops && !backAtTheStart; ++step) {
                    QTest::keyClick(mpDialog->windowHandle(), Qt::Key_Tab, forwards ? Qt::NoModifier : Qt::ShiftModifier);
                    QWidget* pFocus = QApplication::focusWidget();
                    QVERIFY2(pFocus, qPrintable(qsl("%1, step %2 left nothing focused").arg(direction, QString::number(step + 1))));
                    backAtTheStart = pFocus == pStart;
                    if (auto* pLabel = qobject_cast<QLabel*>(pFocus); pLabel) {
                        QVERIFY2(pLabel->hasSelectedText(),
                                 qPrintable(qsl("%1, step %2 stopped on '%3' with no link chosen, so nothing shows where the focus is: \"%4\"")
                                                    .arg(direction, QString::number(step + 1), pLabel->objectName(), plainWords(pLabel))));
                        reached[pLabel] << pLabel->selectedText();
                    }
                }
                QVERIFY2(backAtTheStart, qPrintable(qsl("%1 never came back round to its own button in %2 steps").arg(direction, QString::number(scmMostTabStops))));
                for (auto it = expected.cbegin(); it != expected.cend(); ++it) {
                    QStringList wanted = it.value();
                    if (!forwards) {
                        std::reverse(wanted.begin(), wanted.end());
                    }
                    const QStringList got = reached.value(it.key());
                    QVERIFY2(got == wanted,
                             qPrintable(qsl("%1 chose [%2] in '%3' rather than each of its links in turn, [%4]: \"%5\"")
                                                .arg(direction, got.join(qsl(", ")), it.key()->objectName(), wanted.join(qsl(", ")), plainWords(it.key()))));
                }
            }
        }
        QVERIFY2(chipsWithLinks > 0, "no contact chip carries a link, so none was walked");
        QVERIFY2(chipsWithout > 0, "every contact chip carries a link, so the Discord handles that have none were not checked");
    }

    void test_contactChipsOpenTheirAddressFromTheKeyboard()
    {
        auto* pPage = mpDialog->findChild<QScrollArea*>(qsl("aboutPage_mudlet"));
        QVERIFY2(pPage, "there is no 'aboutPage_mudlet'");
        navButtons(mpDialog).at(0)->click();
        mpDialog->activateWindow();
        QVERIFY2(QTest::qWaitForWindowActive(mpDialog), "the About dialog never became the active window, so no key reaches it");

        AboutUrlCatcher catcher;
        QDesktopServices::setUrlHandler(qsl("https"), &catcher, "open");
        QDesktopServices::setUrlHandler(qsl("mailto"), &catcher, "open");
        auto restore = qScopeGuard([]() {
            QDesktopServices::unsetUrlHandler(qsl("https"));
            QDesktopServices::unsetUrlHandler(qsl("mailto"));
        });

        const QList<QLabel*> chips = pPage->findChildren<QLabel*>(qsl("aboutContactChip"));
        for (const QString& wanted : {qsl("https://github.com/vadi2"), qsl("mailto:vadim.peretokin@mudlet.org")}) {
            const auto chip = std::find_if(chips.cbegin(), chips.cend(), [&wanted](const QLabel* pChip) {
                return plainWords(pChip).endsWith(wanted.section(QLatin1Char(':'), 1).section(QLatin1Char('/'), -1));
            });
            QVERIFY2(chip != chips.cend(), qPrintable(qsl("there is no contact chip for %1").arg(wanted)));
            catcher.opened.clear();
            (*chip)->setFocus(Qt::TabFocusReason);
            QTest::keyClick(mpDialog->windowHandle(), Qt::Key_Return);
            QCOMPARE(catcher.opened, QList<QUrl>{QUrl(wanted)});
        }
    }

    // The appearance is changed from the settings window, so with the About window not the active one, and it
    // re-inks every link through setText(), which on its own drops the link a label has chosen
    void test_aChosenLinkStaysChosenThroughAnAppearanceChange()
    {
        auto* pPage = mpDialog->findChild<QScrollArea*>(qsl("aboutPage_mudlet"));
        QVERIFY2(pPage, "there is no 'aboutPage_mudlet'");
        navButtons(mpDialog).at(0)->click();
        mpDialog->activateWindow();
        QVERIFY2(QTest::qWaitForWindowActive(mpDialog), "the About dialog never became the active window, so no key reaches it");
        QWidget elsewhere;
        elsewhere.resize(200, 100);
        auto restore = qScopeGuard([]() {
            mudlet::self()->setAppearance(enums::Appearance::systemSetting);
            QCoreApplication::processEvents();
        });

        const QList<QLabel*> chips = pPage->findChildren<QLabel*>(qsl("aboutContactChip"));
        const auto chip = std::find_if(chips.cbegin(), chips.cend(), [](const QLabel* pLabel) {
            return !linkWords(pLabel).isEmpty();
        });
        QVERIFY2(chip != chips.cend(), "no contact chip carries a link");
        const QList<QLabel*> paragraphs = pPage->findChildren<QLabel*>(qsl("aboutThanksParagraph"));
        const auto twoLinks = std::find_if(paragraphs.cbegin(), paragraphs.cend(), [](const QLabel* pLabel) {
            return linkWords(pLabel).size() >= 2;
        });
        QVERIFY2(twoLinks != paragraphs.cend(), "no thanks paragraph carries two links");

        for (QLabel* pLabel : {*chip, *twoLinks}) {
            pLabel->setFocus(Qt::TabFocusReason);
            // The second of two, so a label that only finds its first link again does not pass
            if (pLabel == *twoLinks) {
                QTest::keyClick(mpDialog->windowHandle(), Qt::Key_Tab);
            }
            const QString chosen = pLabel->selectedText();
            QVERIFY2(pLabel->hasFocus() && !chosen.isEmpty(), qPrintable(qsl("'%1' took no link from the keyboard, so there is nothing to keep").arg(pLabel->objectName())));
            for (const bool fromElsewhere : {true, false}) {
                if (fromElsewhere) {
                    elsewhere.show();
                    elsewhere.activateWindow();
                    QVERIFY2(QTest::qWaitForWindowActive(&elsewhere) && !mpDialog->isActiveWindow(), "another window could not be made the active one, so the About window was never left");
                }
                const QString inkedBefore = pLabel->text();
                mudlet::self()->setAppearance(fromElsewhere ? enums::Appearance::dark : enums::Appearance::light);
                QCoreApplication::processEvents();
                mpDialog->activateWindow();
                QVERIFY2(QTest::qWaitForWindowActive(mpDialog), "the About dialog could not be made the active window again");
                QCoreApplication::processEvents();
                QVERIFY2(pLabel->text() != inkedBefore, qPrintable(qsl("'%1' was not re-inked by the appearance change, so nothing below is tested").arg(pLabel->objectName())));
                const QString shown = pLabel->selectedText();
                const QString where = fromElsewhere ? qsl("from another window") : qsl("with the About window active");
                QVERIFY2(QApplication::focusWidget() == pLabel && shown == chosen,
                         qPrintable(qsl("after the appearance changed %1, '%2' %3 \"%4\" chosen rather than \"%5\"")
                                            .arg(where, pLabel->objectName(), QApplication::focusWidget() == pLabel ? qsl("shows") : qsl("lost the focus and shows"), shown, chosen)));
                // A chip is inked by restyleContactChips(), which the footer's test does not reach
                const QString accent = uiDesign::themeTokens().accentText.name();
                QVERIFY2(pLabel->text().contains(qsl("color: %1").arg(accent)), qPrintable(qsl("'%1' has its link not inked %2: \"%3\"").arg(pLabel->objectName(), accent, plainWords(pLabel))));
            }
        }
    }

    // Words picked out with the mouse are no chosen link, so an appearance change keeping them must not move the focus
    void test_aMouseSelectionKeepsTheFocusThroughAnAppearanceChange()
    {
        auto* pPage = mpDialog->findChild<QScrollArea*>(qsl("aboutPage_mudlet"));
        QVERIFY2(pPage, "there is no 'aboutPage_mudlet'");
        navButtons(mpDialog).at(0)->click();
        mpDialog->activateWindow();
        QVERIFY2(QTest::qWaitForWindowActive(mpDialog), "the About dialog never became the active window");
        QWidget elsewhere;
        elsewhere.resize(200, 100);
        auto restore = qScopeGuard([]() {
            mudlet::self()->setAppearance(enums::Appearance::systemSetting);
            QCoreApplication::processEvents();
        });
        const QList<QLabel*> paragraphs = pPage->findChildren<QLabel*>(qsl("aboutThanksParagraph"));
        const auto twoLinks = std::find_if(paragraphs.cbegin(), paragraphs.cend(), [](const QLabel* pLabel) {
            return linkWords(pLabel).size() >= 2;
        });
        QVERIFY2(twoLinks != paragraphs.cend(), "no thanks paragraph carries two links");
        QLabel* pLabel = *twoLinks;
        // The words after its last link, where stepping through the links runs out of them
        const int pastTheLinks = QTextDocumentFragment::fromHtml(pLabel->text()).toPlainText().size() - 8;

        for (const bool fromElsewhere : {false, true}) {
            pLabel->setFocus(Qt::MouseFocusReason);
            pLabel->setSelection(pastTheLinks, 6);
            QVERIFY2(pLabel->hasSelectedText(), "the paragraph took no selection");
            if (fromElsewhere) {
                elsewhere.show();
                elsewhere.activateWindow();
                QVERIFY2(QTest::qWaitForWindowActive(&elsewhere) && !mpDialog->isActiveWindow(), "another window could not be made the active one, so the About window was never left");
            }
            mudlet::self()->setAppearance(fromElsewhere ? enums::Appearance::light : enums::Appearance::dark);
            QCoreApplication::processEvents();
            mpDialog->activateWindow();
            QVERIFY2(QTest::qWaitForWindowActive(mpDialog), "the About dialog could not be made the active window again");
            QCoreApplication::processEvents();
            QWidget* pFocus = QApplication::focusWidget();
            QVERIFY2(pFocus == pLabel,
                     qPrintable(qsl("an appearance change %1 moved the focus from the paragraph holding a mouse selection to '%2'")
                                        .arg(fromElsewhere ? qsl("from another window") : qsl("with the About window active"), pFocus ? pFocus->objectName() : qsl("nothing"))));
        }
    }

    void test_everyLinkCardShowsItsWholeAddress()
    {
        navButtons(mpDialog).at(0)->click();
        const QList<uiDesign::AboutLinkButton*> links = mpDialog->findChildren<uiDesign::AboutLinkButton*>(qsl("aboutLinkButton"));
        QCOMPARE(links.size(), 6);
        auto* pLinks = mpDialog->findChild<QWidget*>(qsl("aboutLinks"));
        auto* pArtColumn = mpDialog->findChild<QWidget*>(qsl("aboutArtColumn"));
        auto* pPage = mpDialog->findChild<QScrollArea*>(qsl("aboutPage_mudlet"));
        QVERIFY2(pLinks && pArtColumn && pPage, "the dialog has no 'aboutLinks', 'aboutArtColumn' or 'aboutPage_mudlet'");
        const int gap = qobject_cast<QGridLayout*>(pLinks->layout())->horizontalSpacing();
        auto restore = qScopeGuard([this]() {
            mudlet::self()->setAppearance(enums::Appearance::systemSetting);
            QCoreApplication::processEvents();
            mpDialog->resize(1080, 680);
        });

        const auto cardsCutOff = [&links](const QString& where) {
            QStringList cut;
            for (const uiDesign::AboutLinkButton* pLink : links) {
                if (pLink->width() < pLink->sizeHint().width()) {
                    cut << qsl("'%1' is %2px of the %3px its whole address and name need").arg(pLink->text(), QString::number(pLink->width()), QString::number(pLink->sizeHint().width()));
                }
            }
            return cut.isEmpty() ? QString() : qsl("%1: %2").arg(where, cut.join(qsl(", ")));
        };
        const auto threeToARow = [&links]() {
            return links.at(0)->y() == links.at(2)->y();
        };

        for (const auto appearance : {enums::Appearance::light, enums::Appearance::dark}) {
            mudlet::self()->setAppearance(appearance);
            QCoreApplication::processEvents();
            const QString named = appearance == enums::Appearance::light ? qsl("light") : qsl("dark");
            const auto widest = *std::max_element(links.cbegin(), links.cend(), [](const auto* pOne, const auto* pOther) {
                return pOne->sizeHint().width() < pOther->sizeHint().width();
            });

            mpDialog->resize(1400, 680);
            TestPixels::settle();
            QVERIFY2(threeToARow(), qPrintable(qsl("on %1 at 1400px wide the cards are not three to a row").arg(named)));
            const int wideArtColumn = pArtColumn->width();
            const QImage roomy = widest->grab().toImage();
            // Measured while the page scrolls, so it takes in the scroll bar that the column choice always counts
            QVERIFY2(pPage->verticalScrollBar()->isVisible(), qPrintable(qsl("on %1 at 1400x680 the Mudlet page does not scroll, so the room beside the cards is measured short").arg(named)));
            const int besideTheCards = mpDialog->width() - pLinks->width();
            const int threeJustFit = besideTheCards + 3 * widest->sizeHint().width() + 2 * gap;

            for (const int width : {threeJustFit, threeJustFit - 1, 1080, 900}) {
                mpDialog->resize(width, 680);
                TestPixels::settle();
                const QString where = qsl("on %1 at %2px wide").arg(named, QString::number(width));
                const QString cut = cardsCutOff(where);
                QVERIFY2(cut.isEmpty(), qPrintable(cut));
                if (width == threeJustFit) {
                    QVERIFY2(pArtColumn->width() == wideArtColumn, qPrintable(qsl("%1 the art column has narrowed, so where three cards just fit cannot be checked").arg(where)));
                    QVERIFY2(threeToARow(), qPrintable(qsl("%1, just room for three cards to a row, they are two").arg(where)));
                    const QRect words(0, scmCardCornerClearance, widest->width() - scmCardCornerClearance, widest->height() - 2 * scmCardCornerClearance);
                    QVERIFY2(widest->grab().toImage().copy(words) == roomy.copy(words),
                             qPrintable(qsl("%1 the '%2' card, at the width its size hint asks for, draws its words differently from a roomy card - cut short").arg(where, widest->text())));
                }
                if (width == threeJustFit - 1) {
                    QVERIFY2(!threeToARow(), qPrintable(qsl("%1, a pixel short of room for three cards to a row, they are still three").arg(where)));
                }
            }
        }
    }

    // Lua's setAppStyleSheet() can change the cards' font while the window is open, on any of its pages
    void test_linkCardsAreMeasuredAgainForAScriptsFont()
    {
        const QList<uiDesign::AboutLinkButton*> links = mpDialog->findChildren<uiDesign::AboutLinkButton*>(qsl("aboutLinkButton"));
        QCOMPARE(links.size(), 6);
        // Sizes the cards are not already set at, so each change reaches them
        const int ownSize = qRound(links.at(0)->font().pointSizeF());
        const QString firstSize = QString::number(ownSize + 1);
        const QString largeSize = QString::number(std::max(15, ownSize + 4));
        const QString before = qApp->styleSheet();
        auto restore = qScopeGuard([this, before]() {
            mudlet::self()->setAppStyleSheet(before);
            navButtons(mpDialog).at(0)->click();
            TestPixels::settle();
            mpDialog->resize(1080, 680);
        });
        const auto threeToARow = [&links]() {
            return links.at(0)->y() == links.at(2)->y();
        };

        for (const bool elsewhere : {false, true}) {
            const QString where = elsewhere ? qsl("while another page showed") : qsl("while the Mudlet page showed");
            mudlet::self()->setAppStyleSheet(before);
            navButtons(mpDialog).at(0)->click();
            mpDialog->resize(1400, 680);
            TestPixels::settle();
            QVERIFY2(threeToARow(), "the cards are not three to a row at 1400px wide, so a larger font cannot be seen to move them");
            if (elsewhere) {
                navButtons(mpDialog).at(2)->click();
                // Only the first change on a page not showing reaches its layout
                mudlet::self()->setAppStyleSheet(qsl("QWidget { font-size: %1pt; }").arg(firstSize));
                TestPixels::settle();
            }
            mudlet::self()->setAppStyleSheet(qsl("QWidget { font-size: %1pt; }").arg(largeSize));
            TestPixels::settle();
            navButtons(mpDialog).at(0)->click();
            TestPixels::settle();

            QStringList cut;
            for (const uiDesign::AboutLinkButton* pLink : links) {
                if (pLink->width() < pLink->sizeHint().width()) {
                    cut << qsl("'%1' is %2px of %3px").arg(pLink->text(), QString::number(pLink->width()), QString::number(pLink->sizeHint().width()));
                }
            }
            QVERIFY2(cut.isEmpty(), qPrintable(qsl("after a script's stylesheet set a %1pt font %2, cards are cut off: %3").arg(largeSize, where, cut.join(qsl(", ")))));
            QVERIFY2(!threeToARow(), qPrintable(qsl("after a script's stylesheet set a %1pt font %2 the cards are still three to a row, so the font never reached them").arg(largeSize, where)));
        }
    }
};

#include "AboutDialogShellTest.moc"
MUDLET_GROUPED_TEST_MAIN(AboutDialogShellTest)
