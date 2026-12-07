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
#include <QLayout>
#include <QLineEdit>
#include <QSplitter>
#include <QToolButton>

#include <algorithm>

namespace {
// The switch stands in the box QLineEdit gives a side widget, two pixels taller than its glyph
constexpr int scmMatchCaseInset = 1;
constexpr int scmLatencyPadding = 6;
// The glyph, the Aa switch and the clear cross
constexpr int scmSearchSideWidgets = 3;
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

// The search field and the buttons beside it, wherever they stand: in the main console's foot, or in a find bar over
// the text, where the foot's sheet does not reach them
QString searchControlsStyleSheet(const QString& scope, const uiDesign::ThemeTokens& tokens, const int contentHeight)
{
    return uiDesign::inputStyleSheet(tokens, contentHeight, scope) + uiDesign::iconButtonStyleSheet(scope + qsl(" > QToolButton"), tokens);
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

    if (mType == MainConsole && mpCommandLine) {
        // Before the height is measured, which takes the tallest field under the sheet
        mpBufferSearchBox->setFont(mpCommandLine->font());
        // QLineEdit gives each side widget its glyph, six pixels and a quarter glyph of margin (QLineEditPrivate::sideWidgetParameters)
        const int sideWidget = uiDesign::scmIconButtonGlyphSize + 6 + uiDesign::scmIconButtonGlyphSize / 4;
        const QFontMetrics metrics(mpBufferSearchBox->font());
        mpBufferSearchBox->setMinimumWidth(metrics.horizontalAdvance(mpBufferSearchBox->placeholderText()) + scmSearchSideWidgets * sideWidget
                                           + 2 * (uiDesign::scmInputPaddingHorizontal + uiDesign::scmInputBorderWidth + scmLineEditTextMargin));
    }
    const int contentHeight = uiDesign::inputContentHeight(pSheetTarget);
    const int side = uiDesign::inputHeight(pSheetTarget);
    // The readout's words start as far from the stop glyph as one glyph is from the next: a button's width less its glyph
    const int latencyLead = std::max(0, (side - uiDesign::scmIconButtonGlyphSize) / 2 - scmLineEditTextMargin);
    const QString matchCaseRules = uiDesign::iconButtonStyleSheet(qsl("QToolButton#consoleSearchMatchCase"), tokens, scmMatchCaseInset);
    // A button in a find bar is a square of the bar's own field height
    int findBarSide = side;
    if (mType == MainConsole) {
        const QColor surface = mpHost->mCommandLineBgColor;
        // Without it the placeholder is the text colour at half its alpha, too faint on a dim pair such as the default grey on black
        const QColor placeholder = uiDesign::readableOn(tokens.field, uiDesign::blend(tokens.field, tokens.text, scmPlaceholderStrength), tokens.text, uiDesign::scmQuietMinimumRatio);
        const QString placeholderRule = qsl("QLineEdit#consoleSearchField { placeholder-text-color: %1; }").arg(placeholder.name());
        // background-image, not image: a sub-control's image is stretched to fill it
        commandSplitter->setStyleSheet(qsl("QSplitter#consoleFootSplitter::handle { background-color: %1; background-image: url(%2); background-repeat: no-repeat; background-position: center; }")
                                               .arg(surface.name(), uiDesign::gripGlyphFile(tokens.mutedText, false))
                                       + qsl("QWidget#consoleFootHairline { background-color: %1; }").arg(tokens.border.name())
                                       + qsl("QLineEdit#consoleLatency { background: transparent; border: none; padding: 0px %1px 0px %2px; color: %3; }")
                                                 .arg(QString::number(scmLatencyPadding), QString::number(latencyLead), tokens.mutedText.name())
                                       + searchControlsStyleSheet(qsl("#consoleSearchGroup"), tokens, contentHeight) + placeholderRule
                                       + uiDesign::iconButtonStyleSheet(qsl("#buttonLayer > QToolButton"), tokens) + matchCaseRules);
        // QSplitter::restoreState() puts back the handle width saved with the sizes, so this has to follow it
        commandSplitter->setHandleWidth(uiDesign::GripSplitter::scmHandleThickness);
        // Made by the first Find while a script has the command line placed, which moves the search widgets into it
        if (mpFindBar) {
            findBarSide = uiDesign::inputHeight(mpFindBar);
            const QString findBar = qsl("QFrame#") + mpFindBar->objectName();
            mpFindBar->setStyleSheet(findBarCardStyleSheet(findBar, tokens) + searchControlsStyleSheet(findBar, tokens, uiDesign::inputContentHeight(mpFindBar)) + placeholderRule + matchCaseRules);
        }
    } else {
        // Spelled from the name: DesignColourLiteralTest takes the first three letters of the written selector for a hex colour
        const QString findBar = qsl("#") + mpFindBar->objectName();
        mpFindBar->setStyleSheet(findBarCardStyleSheet(qsl("QWidget") + findBar, tokens) + searchControlsStyleSheet(findBar, tokens, contentHeight) + matchCaseRules);
    }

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
        the Game Server is not sending "GoAhead" signals so we cannot deduce the
        network latency...
        */
        const QString dummyTextB = tr("<no GA> S:%1").arg(0.0, 0, 'f', 3);
        const QFontMetrics metrics(latencyFont);
        // Timings keep one width so the buttons do not shift with every digit; the word for no connection takes only its own
        const int timedWords = std::max(metrics.horizontalAdvance(dummyTextA), metrics.horizontalAdvance(dummyTextB));
        const int words = mLatencyTimed ? timedWords : metrics.horizontalAdvance(mpLineEdit_networkLatency->text());
        mpLineEdit_networkLatency->setFixedWidth(words + latencyLead + scmLatencyPadding + 2 * scmLineEditTextMargin + 1);
        // The pane's least width must not follow the readout: mudlet works out a hidden profile's room from the least size
        // of the profile in front, so every profile's foot needs the same floor whether it is connected or not
        if (const QWidget* pButtonLayer = mpButtonMainLayer->findChild<QWidget*>(qsl("buttonLayer")); pButtonLayer && pButtonLayer->layout()) {
            mpButtonMainLayer->setMinimumWidth(pButtonLayer->layout()->minimumSize().width() + std::max(0, timedWords - words));
        }
    }

    // Sized to what it holds, which the sheet and the sizes above change; the main console's whenever it is open, in the
    // profile in front or not
    if (mType == CentralDebugConsole ? mpFindBar->isVisible() : findBarShown()) {
        positionFindBar();
    }
}
