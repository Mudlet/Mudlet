/***************************************************************************
 *   Copyright (C) 2026 by the Mudlet development team                     *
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

// TConsole's foot on the design language, apart from TConsole.cpp so DesignColourLiteralTest can scan it

#include "TConsole.h"

#include "GripSplitter.h"
#include "Host.h"
#include "TCommandLine.h"
#include "mudlet.h"
#include "uiDesign.h"

#include <QAction>
#include <QApplication>
#include <QFontMetrics>
#include <QLineEdit>
#include <QSplitter>
#include <QStyle>
#include <QStyleOptionFrame>
#include <QToolButton>

#include <algorithm>

namespace {
// The switch stands in the box QLineEdit gives a side widget, two pixels taller than its glyph
constexpr int scmMatchCaseInset = 1;
constexpr int scmLatencyPadding = 6;
// The field's floor keeps room for the longer of its placeholder and this many typed characters, beside the Aa switch
constexpr int scmSearchNarrowestCharacters = 4;
// QLineEdit keeps this much between its text and its padding on either side (QLineEditPrivate::horizontalMargin)
constexpr int scmLineEditTextMargin = 2;
// Where Qt's stylesheet style puts a placeholder: the text colour at half its alpha
constexpr qreal scmPlaceholderStrength = 0.5;
// A one-line input line's height at the default minimum, so the field and buttons stand in the middle of its row
constexpr int scmFootRowMinimumHeight = 30;
constexpr int scmFootRowMaximumHeight = 31;

// The foot stands on the input line, so its tones are mixed from the profile's two colours for it
uiDesign::ThemeTokens footTokens(const QColor& background, const QColor& foreground)
{
    QPalette palette = QApplication::palette();
    palette.setColor(QPalette::Window, background);
    palette.setColor(QPalette::Base, background);
    palette.setColor(QPalette::WindowText, foreground);
    palette.setColor(QPalette::Text, foreground);
    uiDesign::ThemeTokens tokens = uiDesign::themeTokens(palette);
    // A profile picks the pair, the default grey on black among them, and softening its text towards the surface can
    // take the words below the floor; the field and the surface are the one colour unless the surface is near white
    for (const QColor& surface : {background, tokens.field}) {
        tokens.text = uiDesign::readableOn(surface, tokens.text, tokens.text, uiDesign::scmTextMinimumRatio);
        tokens.mutedText = uiDesign::readableOn(surface, tokens.mutedText, tokens.text, uiDesign::scmTextMinimumRatio);
    }
    return tokens;
}

// From a line edit's edges to its words on both sides, under whichever sheet draws it: the design's or a script's
int lineEditChrome(const QLineEdit* pEdit)
{
    QStyleOptionFrame option;
    option.initFrom(pEdit);
    // Any width will do, as only what the style takes off it is read
    option.rect = QRect(QPoint(), pEdit->sizeHint());
    option.lineWidth = pEdit->hasFrame() ? pEdit->style()->pixelMetric(QStyle::PM_DefaultFrameWidth, &option, pEdit) : 0;
    return option.rect.width() - pEdit->style()->subElementRect(QStyle::SE_LineEditContents, &option, pEdit).width() + 2 * scmLineEditTextMargin;
}

// The search field and the buttons beside it, wherever they stand: in the main console's foot, or in a find bar over
// the text, where the foot's sheet does not reach them. Each class only where a script's sheet does not take it
QString searchControlsStyleSheet(const QString& scope, const uiDesign::ThemeTokens& tokens, const int contentHeight, const bool designFields, const bool designButtons)
{
    QString sheet;
    if (designFields) {
        sheet += uiDesign::inputStyleSheet(tokens, contentHeight, scope);
    }
    if (designButtons) {
        sheet += uiDesign::iconButtonStyleSheet(scope + qsl(" > QToolButton"), tokens);
    }
    return sheet;
}

// A find bar floating over the text is a card: the card tone, see-through, inside the border hairline, at the panel's corners
QString findBarCardStyleSheet(const QString& selector, const uiDesign::ThemeTokens& tokens)
{
    return qsl("%1 { background-color: %2; border: %3px solid %4; border-radius: %5px; }")
            .arg(selector,
                 uiDesign::rgba(tokens.card, TConsole::scmFindBarCardOpacity),
                 QString::number(uiDesign::scmInputBorderWidth),
                 tokens.border.name(),
                 QString::number(uiDesign::scmRadiusPanel));
}
} // namespace

QString TConsole::latencyReadoutDisconnected()
{
    /*:
    Shown where the network latency and processing time otherwise are, under the
    main window, while the profile has no connection to the game. The readout is
    always as wide as the longest of this and the timings, so a word longer than
    those widens it whether connected or not
    */
    return tr("Disconnected");
}

void TConsole::fitSearchSideWidgets()
{
    // Only the main console's field gets this narrow. The glyph, which does nothing, goes first so the words keep room
    const bool narrows = mType == MainConsole;
    const int width = mpBufferSearchBox->width();
    mpAction_searchGlyph->setVisible(!narrows || width >= mSearchWidthForGlyph);
    // Never beside the placeholder, which has its room; Backspace still empties a field too narrow for it
    if (mpAction_searchClear) {
        const bool crossShows = !mpBufferSearchBox->text().isEmpty() && (!narrows || width >= mSearchWidthForClearCross);
        mpAction_searchClear->setVisible(crossShows);
        // Qt shows the cross itself as the field gets its first character, just before textChanged and whatever its
        // action says, and hiding an action that is already hidden does not hide the cross again
        if (!crossShows && mpSearchClearCross && mpSearchClearCross->isVisibleTo(mpBufferSearchBox)) {
            mpSearchClearCross->hide();
        }
    }
}

void TConsole::applyFootStyleForFont()
{
    if (mpCommandLine && mpCommandLine->font() != mFootFont) {
        applyFootStyle();
    }
}

void TConsole::applyFootStyle()
{
    uiDesign::ThemeTokens tokens;
    QWidget* pSheetTarget = nullptr;
    if (mType == MainConsole && commandSplitter && !mpHost.isNull()) {
        tokens = footTokens(mpHost->mCommandLineBgColor, mpHost->mCommandLineFgColor);
        pSheetTarget = commandSplitter;
    } else if (mType == CentralDebugConsole && mpFindBar) {
        tokens = uiDesign::themeTokens();
        pSheetTarget = mpFindBar;
    } else {
        return;
    }

    // Rules set here outrank the application's sheet and any sheet above the target whatever their selectors, so a class
    // a script's sheet names is left to that sheet, as on the toolbars and the tabs
    const bool designButtons = !uiDesign::scriptSheetTakes(qsl("QToolButton"), pSheetTarget);
    const bool designFields = !uiDesign::scriptSheetTakes(qsl("QLineEdit"), pSheetTarget);

    if (mType == MainConsole && mpCommandLine) {
        // Before the height is measured, which takes the tallest field under the sheet
        mFootFont = mpCommandLine->font();
        mpBufferSearchBox->setFont(mFootFont);
    }
    const int contentHeight = uiDesign::inputContentHeight(pSheetTarget);
    const int side = uiDesign::inputHeight(pSheetTarget);
    // The readout's words start as far from the stop glyph as one glyph is from the next: a button's width less its glyph.
    // Written as the left padding; right to left the stylesheet style mirrors a line edit's padding, so it stays on the
    // stop button's side there too
    const int latencyLead = std::max(0, (side - uiDesign::scmIconButtonGlyphSize) / 2 - scmLineEditTextMargin);
    const QString matchCaseRules = uiDesign::iconButtonStyleSheet(qsl("QToolButton#consoleSearchMatchCase"), tokens, scmMatchCaseInset);
    // A button in a find bar is a square of the bar's own field height
    int findBarSide = side;
    if (mType == MainConsole) {
        const QColor surface = mpHost->mCommandLineBgColor;
        // Without it the placeholder is the text colour at half its alpha, too faint on a dim pair such as the default grey on black
        const QString placeholderRule =
                qsl("QLineEdit#consoleSearchField { placeholder-text-color: %1; }")
                        .arg(uiDesign::readableOn(tokens.field, uiDesign::blend(tokens.field, tokens.text, scmPlaceholderStrength), tokens.text, uiDesign::scmQuietMinimumRatio).name());
        // background-image, not image: a sub-control's image is stretched to fill it
        QString sheet = qsl("QSplitter#consoleFootSplitter::handle { background-color: %1; background-image: url(%2); background-repeat: no-repeat; background-position: center; }")
                                .arg(surface.name(), uiDesign::gripGlyphFile(tokens.mutedText, false))
                        + qsl("QWidget#consoleFootHairline { background-color: %1; }").arg(tokens.border.name())
                        // Under a script's sheet too, as it is what places the words beside the stop button
                        + qsl("QLineEdit#consoleLatency { padding: 0px %1px 0px %2px; }").arg(QString::number(scmLatencyPadding), QString::number(latencyLead))
                        + searchControlsStyleSheet(qsl("#consoleSearchGroup"), tokens, contentHeight, designFields, designButtons);
        if (designFields) {
            sheet += qsl("QLineEdit#consoleLatency { background: transparent; border: none; color: %1; }").arg(tokens.mutedText.name()) + placeholderRule;
        }
        if (designButtons) {
            sheet += uiDesign::iconButtonStyleSheet(qsl("#buttonLayer > QToolButton"), tokens) + matchCaseRules;
        }
        commandSplitter->setStyleSheet(sheet);
        // QSplitter::restoreState() puts back the handle width saved with the sizes, so this has to follow it
        commandSplitter->setHandleWidth(uiDesign::GripSplitter::scmHandleThickness);
        // Made by the first Find while a script has the command line placed, which moves the search widgets into it
        if (mpFindBar) {
            findBarSide = uiDesign::inputHeight(mpFindBar);
            const QString findBar = qsl("QFrame#") + mpFindBar->objectName();
            mpFindBar->setStyleSheet(findBarCardStyleSheet(findBar, tokens) + searchControlsStyleSheet(findBar, tokens, uiDesign::inputContentHeight(mpFindBar), designFields, designButtons)
                                     + (designFields ? placeholderRule : QString()) + (designButtons ? matchCaseRules : QString()));
        }

        // Measured under the sheet just set, whose border and padding may be a script's. QLineEdit gives each side widget
        // its glyph, six pixels and a quarter glyph of margin (QLineEditPrivate::sideWidgetParameters)
        const int sideWidget = uiDesign::scmIconButtonGlyphSize + 6 + uiDesign::scmIconButtonGlyphSize / 4;
        const int fieldChrome = lineEditChrome(mpBufferSearchBox);
        const QFontMetrics fieldMetrics = mpBufferSearchBox->fontMetrics();
        // Four typed characters and the cursor after them, and the whole placeholder
        const int typedWords = fieldMetrics.horizontalAdvance(QString(scmSearchNarrowestCharacters, QLatin1Char('x'))) + 1;
        const int placeholder = fieldMetrics.horizontalAdvance(mpBufferSearchBox->placeholderText());
        // The floor holds the words and the Aa switch, nothing more, so the field narrows before the console's least
        // width grows; its size policy still gives it any room to spare
        mpBufferSearchBox->setMinimumWidth(std::max(placeholder, typedWords) + sideWidget + fieldChrome);
        // With text the cross shows once the typed characters fit beside it and the Aa switch
        mSearchWidthForClearCross = typedWords + 2 * sideWidget + fieldChrome;
        // The glyph once they fit beside it too, and the whole placeholder beside it and the Aa switch
        mSearchWidthForGlyph = std::max(typedWords + 3 * sideWidget, placeholder + 2 * sideWidget) + fieldChrome;
        fitSearchSideWidgets();
    } else {
        // Spelled from the name: DesignColourLiteralTest takes the first three letters of the written selector for a hex colour
        const QString findBar = qsl("#") + mpFindBar->objectName();
        QString sheet = findBarCardStyleSheet(qsl("QWidget") + findBar, tokens) + searchControlsStyleSheet(findBar, tokens, contentHeight, designFields, designButtons);
        if (designButtons) {
            sheet += matchCaseRules;
        }
        mpFindBar->setStyleSheet(sheet);
    }
    // The input recipe holds the field to the buttons' height, and a sheet with no height for it lets go of the last
    // sheet's, so this follows the sheet: under a script's the field would take its own height or fill a taller row.
    // In a find bar it is that bar's height, like the buttons beside it
    mpBufferSearchBox->setFixedHeight(mpFindBar && mpFindBar->isAncestorOf(mpBufferSearchBox) ? findBarSide : side);

    const QSize glyphSize(uiDesign::scmIconButtonGlyphSize, uiDesign::scmIconButtonGlyphSize);
    QList<QPair<QToolButton*, QString>> glyphs{{mpBufferSearchUp, qsl(":/icons/notepad-chevron-up.svg")}, {mpBufferSearchDown, qsl(":/icons/editor-chevron-down.svg")}};
    if (mType == MainConsole) {
        glyphs.append(qMakePair(timeStampButton, qsl(":/icons/menu-timestamps.svg")));
        glyphs.append(qMakePair(replayButton, qsl(":/icons/menu-record-replay.svg")));
        glyphs.append(qMakePair(logButton, qsl(":/icons/menu-record-log.svg")));
    }
    if (mpFindBar) {
        if (auto* pClose = mpFindBar->findChild<QToolButton*>(mType == MainConsole ? qsl("consoleFindBarClose") : qsl("debugFindBarClose"))) {
            glyphs.append(qMakePair(pClose, qsl(":/icons/editor-clear.svg")));
        }
    }
    for (const auto& [pButton, glyph] : std::as_const(glyphs)) {
        pButton->setIcon(uiDesign::tintedIcon(glyph, tokens));
        pButton->setIconSize(glyphSize);
        const int buttonSide = pButton->parentWidget() == mpFindBar ? findBarSide : side;
        pButton->setFixedSize(buttonSide, buttonSide);
    }
    if (mType == MainConsole) {
        // The field takes the input line's font, and a large one makes the controls taller than a one-line input line at
        // the default size
        if (QWidget* pButtonLayer = mpButtonMainLayer->findChild<QWidget*>(qsl("buttonLayer"))) {
            pButtonLayer->setMinimumHeight(std::max(scmFootRowMinimumHeight, side));
            pButtonLayer->setMaximumHeight(std::max(scmFootRowMaximumHeight, side));
        }
        // Grey at rest like the glyphs beside it. Its red as in the menu, walked for the input line's colours, shows only
        // while every script is stopped, unless the player asked for grey glyphs
        const QString stopGlyph = qsl(":/icons/menu-emergency-stop.svg");
        const QPixmap stopSource = uiDesign::glyphPixmap(stopGlyph);
        const QPixmap stopAccent = uiDesign::tintedGlyph(stopSource, tokens.accentText);
        const QPixmap stopOn = mudlet::self() && mudlet::self()->colouredIcons() ? uiDesign::identityGlyph(stopGlyph, uiDesign::scmIdentity_delete, tokens) : stopAccent;
        const QPixmap stopDisabled = uiDesign::tintedGlyph(stopSource, tokens.disabledText);
        QIcon stopIcon;
        stopIcon.addPixmap(uiDesign::tintedGlyph(stopSource, tokens.mutedText), QIcon::Normal, QIcon::Off);
        stopIcon.addPixmap(stopAccent, QIcon::Active, QIcon::Off);
        stopIcon.addPixmap(stopAccent, QIcon::Selected, QIcon::Off);
        for (const QIcon::Mode mode : {QIcon::Normal, QIcon::Active, QIcon::Selected}) {
            stopIcon.addPixmap(stopOn, mode, QIcon::On);
        }
        stopIcon.addPixmap(stopDisabled, QIcon::Disabled, QIcon::Off);
        stopIcon.addPixmap(stopDisabled, QIcon::Disabled, QIcon::On);
        emergencyStop->setIcon(stopIcon);
        emergencyStop->setIconSize(glyphSize);
        emergencyStop->setFixedSize(side, side);
    }

    mpBufferSearchMatchCase->setIcon(uiDesign::tintedIcon(qsl(":/icons/console-match-case.svg"), tokens));
    mpBufferSearchMatchCase->setIconSize(glyphSize);
    mpAction_searchGlyph->setIcon(QIcon(uiDesign::tintedGlyph(uiDesign::glyphPixmap(qsl(":/icons/settings-search.svg")), tokens.mutedText)));
    if (auto* pAction_clear = mpBufferSearchBox->findChild<QAction*>(qsl("_q_qlineeditclearaction"), Qt::FindDirectChildrenOnly)) {
        pAction_clear->setIcon(uiDesign::tintedIcon(qsl(":/icons/editor-clear.svg"), tokens));
    }
    if (mType == MainConsole && mpLineEdit_networkLatency) {
        QFont latencyFont(qsl("Bitstream Vera Sans Mono"));
        latencyFont.setStyleHint(QFont::TypeWriter);
        latencyFont.setPointSize(uiDesign::typeSize(uiDesign::TypeStep::Caption));
        mpLineEdit_networkLatency->setFont(latencyFont);
        /*:
        The first argument 'N' represents the 'N'etwork latency; the second 'S' the
        'S'ystem (processing) time
        */
        const QString dummyTextA = tr("N:%1 S:%2").arg(0.0, 0, 'f', 3).arg(0.0, 0, 'f', 3);
        /*:
        The argument 'S' represents the 'S'ystem (processing) time, in this situation
        the operating system has no round-trip time for the connection and the Game
        Server is not sending "GoAhead" signals, so we cannot deduce the network
        latency...
        */
        const QString dummyTextB = tr("<no GA> S:%1").arg(0.0, 0, 'f', 3);
        // One width for every reading and for none, so neither the buttons nor the console's least width move with the
        // connection; the widget's own font, as a script's sheet can set one
        const QFontMetrics metrics = mpLineEdit_networkLatency->fontMetrics();
        const int words = std::max({metrics.horizontalAdvance(dummyTextA), metrics.horizontalAdvance(dummyTextB), metrics.horizontalAdvance(latencyReadoutDisconnected())});
        mpLineEdit_networkLatency->setFixedWidth(words + lineEditChrome(mpLineEdit_networkLatency) + 1);
    }

    // Sized to what it holds, which the sheet and the sizes above change; the main console's whenever it is open, in the
    // profile in front or not
    if (mType == CentralDebugConsole ? mpFindBar->isVisible() : findBarShown()) {
        positionFindBar();
    }
}
