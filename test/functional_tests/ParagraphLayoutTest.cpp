/***************************************************************************
 *   Copyright (C) 2026 by Mike Conley - mike.conley@stickmud.com          *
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

#include <QApplication>
#include <QImage>
#include <QPainter>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include "Host.h"
#include "MudletApp.h"
#include "MudletInstanceCoordinator.h"
#include "PortableModeTestHelper.h"
#include "ProfileTestHelper.h"
#include "TBuffer.h"
#include "TDocumentStyle.h"
#include "TLuaInterpreter.h"
#include "TMainConsole.h"
#include "TMarkdown.h"
#include "TParagraphLayout.h"
#include "TelnetServerStub.h"
#include "ctelnet.h"
#include "mudlet.h"

#include "GroupedTest.h"

class ParagraphLayoutTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    TelnetServerStub* mpServer = nullptr;
    const QString mpHostname = qsl("Test-ParagraphLayout");
    QString mpPort;
    const QString mpLocalhost = qsl("localhost");
    Host* mpHost = nullptr;
    TMainConsole* mpConsole = nullptr;
    TDocumentStyle mStyle;

    // Sends text as the game would, inside OSC 67 unless asMarkdown is false, and returns the buffer row its first
    // line went on
    int feed(const QString& text, const bool asMarkdown = true)
    {
        TBuffer& buffer = mpConsole->buffer;
        if (!buffer.lineBuffer.constLast().isEmpty()) {
            QByteArray newline("\n");
            mpHost->mTelnet.loopbackTest(newline);
        }
        const int first = static_cast<int>(buffer.lineBuffer.size()) - 1;
        const QString on = asMarkdown ? qsl("\x1b]67;1\x1b\\") : QString();
        const QString off = asMarkdown ? qsl("\x1b]67;0\x1b\\") : QString();
        QByteArray data = (on + text + off).toUtf8();
        mpHost->mTelnet.loopbackTest(data);
        QTest::qWaitFor(
                [&]() {
                    return static_cast<int>(buffer.lineBuffer.size()) - 1 > first;
                },
                2000);
        return first;
    }

    QImage paint(const TParagraphLayout& layout, const int head, const int width) const
    {
        QImage image(width, layout.height(), QImage::Format_RGB32);
        image.fill(mStyle.background);
        QPainter painter(&image);
        layout.draw(painter, QPointF(0, 0), mpConsole->buffer, head, 1.0, 1.0);
        return image;
    }

    static QString sixtyCharacters() { return qsl("The quick brown fox jumps over the lazy dog and then sits down"); }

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
        mpServer = new TelnetServerStub(qApp);
        mpServer->start(mpLocalhost, 0);
        mpPort = QString::number(mpServer->serverPort());
        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        TestProfile::removeProfileDirectory(mpHostname);
        mpHost = TestProfile::create(mpHostname, mpLocalhost, mpPort);
        QVERIFY(mpHost);
        mpConsole = mpHost->mainConsoleView();
        mStyle = TDocumentStyle::make(mpHost->getDisplayFont(), QApplication::font(), QColorConstants::White, QColorConstants::Black);
    }

    void cleanup()
    {
        mpHost = nullptr;
        mpConsole = nullptr;
        delete mudlet::self();
        delete mpServer;
        mpServer = nullptr;
        TestProfile::removeProfileDirectory(mpHostname);
    }

    void test_aHeadingIsDrawnWithoutItsMarker()
    {
        const int head = feed(qsl("# Title\n"));
        const TMarkdownBlock* block = mpConsole->buffer.markdownBlock(head);
        QVERIFY(block);
        QCOMPARE(block->kind, TMarkdownBlock::Kind::Heading);
        const TParagraphLayout heading(mpConsole->buffer, head, mStyle, 800, false);
        QCOMPARE(heading.displayText(), qsl("Title"));
        const int plain = feed(qsl("plain words\n"));
        const TParagraphLayout paragraph(mpConsole->buffer, plain, mStyle, 800, false);
        QCOMPARE(paragraph.displayText(), qsl("plain words"));
        QVERIFY(heading.height() > paragraph.height());
    }

    void test_anItemsTextStartsAfterItsMarker()
    {
        const int head = feed(qsl("- first point\n"));
        const TMarkdownBlock* block = mpConsole->buffer.markdownBlock(head);
        QVERIFY(block);
        QCOMPARE(block->kind, TMarkdownBlock::Kind::Item);
        const TParagraphLayout item(mpConsole->buffer, head, mStyle, 800, false);
        QCOMPARE(item.displayText(), qsl("first point"));
        const int column = mpConsole->buffer.markdownHeadIndent(head) + block->contentStart;
        QVERIFY2(item.cellRect(0, column).left() >= mStyle.sideMargin + mStyle.listIndent, qPrintable(QString::number(item.cellRect(0, column).left())));
    }

    void test_aParagraphTheBufferWrappedIsOneParagraph()
    {
        mpConsole->setWrapAt(20);
        const int head = feed(sixtyCharacters() + QChar::LineFeed);
        TBuffer& buffer = mpConsole->buffer;
        QVERIFY2(buffer.paragraphLast(head) > head, "the buffer did not wrap the paragraph");
        QCOMPARE(buffer.paragraphHead(buffer.paragraphLast(head)), head);
        const TParagraphLayout layout(buffer, head, mStyle, 800, false);
        QCOMPARE(layout.rowCount(), buffer.paragraphLast(head) - head + 1);
        QCOMPARE(layout.displayText(), buffer.markdownParagraphText(head));
    }

    void test_itWrapsAtTheWidthItIsGiven()
    {
        const int head = feed(sixtyCharacters() + QChar::LineFeed);
        const TParagraphLayout wide(mpConsole->buffer, head, mStyle, 2000, false);
        QVERIFY2(qAbs(wide.height() - mStyle.bodyLineHeight) <= 1, qPrintable(qsl("%1 high, a line is %2").arg(wide.height()).arg(mStyle.bodyLineHeight)));
        const TParagraphLayout narrow(mpConsole->buffer, head, mStyle, 150, false);
        QVERIFY2(narrow.height() >= 3 * wide.height() - 2, qPrintable(qsl("%1 high at 150 pixels").arg(narrow.height())));
    }

    // A point on the second visual line of a paragraph the buffer also wrapped lands on its own cell
    void test_aPointMapsBackToItsBufferCell()
    {
        mpConsole->setWrapAt(20);
        // Split-off rows start after an indent, which is not text
        mpConsole->setHangingIndentCount(3);
        const int head = feed(sixtyCharacters() + QChar::LineFeed);
        TBuffer& buffer = mpConsole->buffer;
        QCOMPARE(buffer.wrapIndentWidth(head + 1), 3);
        const TParagraphLayout layout(buffer, head, mStyle, 80, false);
        QList<std::pair<int, int>> cells;
        for (int row = 0; row <= buffer.paragraphLast(head) - head; ++row) {
            cells.append({row, buffer.wrapIndentWidth(head + row) * (row > 0 ? 1 : 0) + buffer.markdownHeadIndent(head) * (row == 0 ? 1 : 0)});
        }
        cells.append({0, 5});
        // The indent is not text, so its cells are where the row's first character is
        QCOMPARE(layout.cellRect(1, 0), layout.cellRect(1, 3));
        for (const auto& [row, column] : cells) {
            const QRectF rect = layout.cellRect(row, column);
            const TParagraphLayout::Cell cell = layout.cellAt(rect.center());
            QVERIFY2(cell.onText, qPrintable(qsl("row %1 column %2").arg(row).arg(column)));
            QCOMPARE(cell.row, row);
            QCOMPARE(cell.column, column);
        }
        // The second visual line of the first buffer row, at width 80
        const QRectF later = layout.cellRect(0, buffer.lineBuffer.at(head).size() - 2);
        QVERIFY2(later.top() > layout.cellRect(0, 0).top(), "the first buffer row did not wrap onto a second visual line");
        const TParagraphLayout::Cell onSecondLine = layout.cellAt(later.center());
        QCOMPARE(onSecondLine.row, 0);
        QCOMPARE(onSecondLine.column, static_cast<int>(buffer.lineBuffer.at(head).size()) - 2);
        QVERIFY(!layout.cellAt(QPointF(1, layout.cellRect(0, 0).center().y())).onText);
    }

    // Past a line's end the cell is its last character's, all of it when that is a surrogate pair
    void test_aPointPastTheEndIsTheLastCharacter()
    {
        const int head = feed(qsl("Go north \U0001F642") + QChar::LineFeed, false);
        TBuffer& buffer = mpConsole->buffer;
        const TParagraphLayout layout(buffer, head, mStyle, 400, false);
        const TParagraphLayout::Cell cell = layout.cellAt(QPointF(390, layout.cellRect(0, 0).center().y()));
        QVERIFY(!cell.onText);
        QCOMPARE(cell.row, 0);
        QCOMPARE(cell.column, static_cast<int>(buffer.lineBuffer.at(head).size()) - 2);
    }

    void test_textThatIsNotMarkdownKeepsTheDisplayFont()
    {
        const int head = feed(qsl("  x   y\n"), false);
        QVERIFY(!mpConsole->buffer.markdownBlock(head));
        const TParagraphLayout layout(mpConsole->buffer, head, mStyle, 800, false);
        QCOMPARE(layout.displayText(), qsl("  x   y"));
        // Measured in the display font itself, as a test machine need not have a monospaced one
        const qreal inDisplayFont = QFontMetricsF(mStyle.mono).horizontalAdvance(qsl("x   "));
        const qreal measured = layout.cellRect(0, 6).left() - layout.cellRect(0, 2).left();
        QVERIFY2(qAbs(measured - inDisplayFont) < 1, qPrintable(qsl("%1 apart, the display font puts them %2 apart").arg(measured).arg(inDisplayFont)));
    }

    void test_aCodeLineHasAPanel()
    {
        const int head = feed(qsl("```\ncode here\n```\n"));
        const TMarkdownBlock* block = mpConsole->buffer.markdownBlock(head);
        QVERIFY(block);
        QCOMPARE(block->kind, TMarkdownBlock::Kind::Code);
        const TParagraphLayout layout(mpConsole->buffer, head, mStyle, 400, false);
        QCOMPARE(layout.displayText(), qsl("code here"));
        const QImage image = paint(layout, head, 400);
        QCOMPARE(QColor(image.pixel(400 - mStyle.sideMargin - 3, layout.height() / 2)).rgb(), mStyle.codePanel.rgb());
    }

    // A game's colours as sent, and a reversed run with its colours swapped
    void test_aRunKeepsItsColours()
    {
        const int head = feed(qsl("\x1b[41mRR\x1b[0m plain \x1b[7mVV\x1b[0m\n"), false);
        TBuffer& buffer = mpConsole->buffer;
        QCOMPARE(buffer.lineBuffer.at(head), qsl("RR plain VV"));
        const QColor red = buffer.buffer.at(head).at(0).background();
        const QColor plainForeground = buffer.buffer.at(head).at(3).foreground();
        const TParagraphLayout layout(buffer, head, mStyle, 800, false);
        const QImage image = paint(layout, head, 800);
        const QPoint redCorner = layout.cellRect(0, 0).topLeft().toPoint() + QPoint(1, 1);
        QCOMPARE(QColor(image.pixel(redCorner)).rgb(), red.rgb());
        const QPoint reversedCorner = layout.cellRect(0, 9).topLeft().toPoint() + QPoint(1, 1);
        QVERIFY(buffer.buffer.at(head).at(9).isReversed());
        QCOMPARE(QColor(image.pixel(reversedCorner)).rgb(), plainForeground.rgb());
        const QPoint plainCorner = layout.cellRect(0, 4).topLeft().toPoint() + QPoint(1, 1);
        QCOMPARE(QColor(image.pixel(plainCorner)).rgb(), mStyle.background.rgb());
    }

    void test_aSelectedCellIsDrawnSwapped()
    {
        const int head = feed(qsl("selected words here\n"));
        TBuffer& buffer = mpConsole->buffer;
        const TParagraphLayout layout(buffer, head, mStyle, 800, false);
        const QImage before = paint(layout, head, 800);
        buffer.buffer.at(head).select(0, 3);
        const QImage after = paint(layout, head, 800);
        buffer.buffer.at(head).deselect();
        const QRect chosen = layout.cellRect(0, 0).united(layout.cellRect(0, 2)).toRect();
        QVERIFY2(before.copy(chosen) != after.copy(chosen), "the selected cells were drawn as before");
        const QRectF rest = layout.cellRect(0, 4);
        const QRect beyond(qCeil(rest.left()), 0, 800 - qCeil(rest.left()), layout.height());
        QVERIFY2(before.copy(beyond) == after.copy(beyond), "cells that were not selected changed");
    }

    void test_matchesNoticesAnEdit()
    {
        const int head = feed(qsl("alpha beta gamma\n"));
        const TParagraphLayout layout(mpConsole->buffer, head, mStyle, 800, false);
        QVERIFY(layout.matches(mpConsole->buffer, head));
        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("moveCursor(0, %1) selectString('beta', 1) replace('delta')").arg(head)));
        QCOMPARE(mpConsole->buffer.lineBuffer.at(head), qsl("alpha delta gamma"));
        QVERIFY(!layout.matches(mpConsole->buffer, head));
    }

    void test_theEstimateIsNearTheRealHeight()
    {
        const int head = feed(sixtyCharacters() + QChar::LineFeed);
        const TParagraphLayout layout(mpConsole->buffer, head, mStyle, 150, false);
        const int estimate = TParagraphLayout::estimatedHeight(mpConsole->buffer, head, mStyle, 150);
        QVERIFY2(qAbs(estimate - layout.height()) <= mStyle.bodyLineHeight, qPrintable(qsl("estimated %1, laid out %2").arg(estimate).arg(layout.height())));
        const int blank = feed(qsl("words\n\nmore\n")) + 1;
        QCOMPARE(mpConsole->buffer.markdownBlock(blank)->kind, TMarkdownBlock::Kind::Blank);
        QCOMPARE(TParagraphLayout::estimatedHeight(mpConsole->buffer, blank, mStyle, 150), mStyle.blankHeight);
        QCOMPARE(TParagraphLayout(mpConsole->buffer, blank, mStyle, 150, false).height(), mStyle.blankHeight);
    }
};

#include "ParagraphLayoutTest.moc"
MUDLET_GROUPED_TEST_MAIN(ParagraphLayoutTest)
