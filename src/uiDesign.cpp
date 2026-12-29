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

#include "uiDesign.h"

#include "MudletApp.h"
#include "TKeySequenceEdit.h"
#include "utils.h"

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAbstractScrollArea>
#include <QAction>
#include <QApplication>
#include <QBoxLayout>
#include <QBuffer>
#include <QCheckBox>
#include <QComboBox>
#include <QCommonStyle>
#include <QDateTime>
#include <QDateTimeEdit>
#include <QDir>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QFocusEvent>
#include <QFontComboBox>
#include <QFontDatabase>
#include <QFontInfo>
#include <QFontMetrics>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QIconEngine>
#include <QKeyEvent>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPixmapCache>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSpinBox>
#include <QStandardPaths>
#include <QtMath>
#include <QStyle>
#include <QStyleOption>
#include <QStyleOptionGroupBox>
#include <QStyleOptionViewItem>
#include <QSvgRenderer>
#include <iterator>
#include <QStyleOptionTab>
#include <QStyleOptionTabWidgetFrame>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QTransform>
#include <QWidget>

#include <algorithm>
#include <cmath>
#include <functional>
#include <tuple>
#include <utility>

#if defined(MUDLET_HAS_XCB) && QT_CONFIG(xcb)
#include <QGuiApplication>
#include <cstdlib>
#include <xcb/xcb.h>
#endif

namespace uiDesign {

namespace {
constexpr qreal scmStateSaturation = 0.55;
// A red at scmStateSaturation reads as salmon, so the error hue carries its own
constexpr qreal scmErrorStateSaturation = 0.85;
constexpr qreal scmStateLightnessOnDark = 0.58;
constexpr qreal scmStateLightnessOnLight = 0.36;
constexpr qreal scmMarkerHue = 0.13;
constexpr qreal scmMarkerSaturation = 0.9;
constexpr qreal scmMarkerLightnessOnDark = 0.34;
constexpr qreal scmMarkerLightnessOnLight = 0.72;
// The same lightness step reads far larger on a dark page, so it takes a fraction of the light one's lift
constexpr qreal scmCardLiftOnDark = 0.06;
constexpr qreal scmCardLiftOnLight = 0.55;
// macOS's light appearance answers white for Window and Base alike, and a card lifted off a white page lands back
// on it, so the page steps down instead
constexpr int scmMinimumCardLift = 6;
constexpr qreal scmPageDropUnderCard = 0.05;
// A fraction of the card's lift rather than of the room above the page, so it stays small on both themes with one
// number
constexpr qreal scmPaneLiftTowardsCard = 0.2;
// A light page is near white, where the dark page's drop would draw a grey rule rather than a seam
constexpr qreal scmSeparatorDropOnDark = 0.36;
constexpr qreal scmSeparatorDropOnLight = 0.10;
// A palette's pure white or black WindowText glares; a light theme gives up less before small type fades
constexpr qreal scmTextSoftenOnDark = 0.16;
constexpr qreal scmTextSoftenOnLight = 0.10;
// A dark theme's near-black Base reads as a hole in the window, and a check box on a card as a black well in a bright
// ring; lifting a light theme's white Base only muddies it
constexpr qreal scmFieldLiftOnDark = 0.85;
// Only a starting point: on a light theme it lands near 2.3:1, so themeTokens() walks it on to scmQuietMinimumRatio
constexpr qreal scmDisabledTextWeight = 0.32;
constexpr qreal scmDisabledBarTextWeight = 0.20;
constexpr qreal scmMutedTextWeight = 0.70;
constexpr qreal scmAccentTextLiftOnDark = 0.45;
constexpr qreal scmAccentTextDropOnLight = 0.2;
constexpr qreal scmToneWeightStep = 0.02;
constexpr int scmReadabilitySteps = 12;
constexpr int scmInputArrowSize = 8;
constexpr int scmInputStepperArrowSize = 7;
// Twice the body's pressed wash, since the half is drawn over a body already carrying it
constexpr qreal scmSplitHalfPressedWash = 2 * scmSoftWashStrength;
// Black rather than the text tone, which lightens a dark surface: a press has to sink past the hover on both appearances
constexpr qreal scmPressedSinkStrength = 0.10;
constexpr int scmSidebarItemGutter = 10;
constexpr int scmSidebarItemPadding = scmSidebarItemGutter - scmAccentBarWidth;
constexpr int scmSidebarFocusRingWidth = 1;
// The same on both themes: any less on a light one falls under the 3:1 a control's boundary needs on a white card
constexpr qreal scmChoiceOutlineOnDark = 0.55;
constexpr qreal scmChoiceOutlineOnLight = 0.55;
// Off the radius scale: the box is a glyph, not a box a window is laid out in
constexpr int scmChoiceBoxRadius = 3;
constexpr int scmChoiceLabelSpacing = 6;
// A branch cell's width, which is a view's own indentation step
constexpr int scmTreeBranchBoxSize = 16;
constexpr int scmTreeBranchGlyphSize = 10;
constexpr qreal scmDisabledFieldTowardsPage = 0.6;
constexpr qreal scmDisabledBorderWeight = 0.10;
constexpr qreal scmButtonFaceLiftOnDark = 0.08;
constexpr qreal scmButtonFaceLiftOnLight = 0.04;
constexpr int scmButtonPaddingHorizontal = 12;
// More than a field's 2px, which leaves the glyph touching the frame
constexpr int scmDisclosurePaddingVertical = 5;
constexpr int scmButtonMenuIndicatorInset = 6;
// Keeps the first and last rows inside the frame's rounded corner
constexpr int scmMenuSurfacePadding = 4;
constexpr int scmMenuItemPaddingVertical = 4;
constexpr int scmMenuItemPaddingLeading = scmChoiceIndicatorSize + scmChoiceLabelSpacing;
constexpr int scmMenuItemPaddingTrailing = scmButtonPaddingHorizontal;
// A sub-control is placed from the row's padding box, the edge its highlight starts at, so a mark left there sits on
// the highlight's arc
constexpr int scmMenuItemMarkInset = (scmMenuItemPaddingLeading - scmChoiceIndicatorSize) / 2;
// Room round a switched-on entry's glyph for its wash; the box moves back by as much, so the glyph stays put
constexpr int scmMenuIconWashPadding = 2;
// Brings Lucide's outermost line, 0.83px in at a 16px icon, a menu pixel clear of the 1px outline outlinedGlyph() draws
constexpr qreal scmOutlinedGlyphScale = 0.83;

constexpr qreal scmTypeRatio_caption = 0.85;
constexpr qreal scmTypeRatio_title = 1.15;
constexpr qreal scmTypeRatio_display = 1.45;

qreal linearised(const qreal channel)
{
    return channel <= 0.04045 ? channel / 12.92 : std::pow((channel + 0.055) / 1.055, 2.4);
}

qreal relativeLuminance(const QColor& color)
{
    return 0.2126 * linearised(color.redF()) + 0.7152 * linearised(color.greenF()) + 0.0722 * linearised(color.blueF());
}
} // namespace

bool alignInLayoutTree(QLayout* pLayout, const QWidget* pWidget, const Qt::Alignment alignment)
{
    for (int i = 0, total = pLayout->count(); i < total; ++i) {
        QLayoutItem* pItem = pLayout->itemAt(i);
        if (pItem->widget() == pWidget) {
            pItem->setAlignment(alignment);
            return true;
        }
        if (QLayout* pChildLayout = pItem->layout(); pChildLayout && alignInLayoutTree(pChildLayout, pWidget, alignment)) {
            return true;
        }
    }
    return false;
}

bool removeFromLayoutTree(QLayout* pLayout, QWidget* pWidget)
{
    for (int i = 0, total = pLayout->count(); i < total; ++i) {
        QLayoutItem* pItem = pLayout->itemAt(i);
        if (pItem->widget() == pWidget) {
            delete pLayout->takeAt(i);
            pLayout->invalidate();
            return true;
        }
        if (QLayout* pChildLayout = pItem->layout(); pChildLayout && removeFromLayoutTree(pChildLayout, pWidget)) {
            return true;
        }
    }
    return false;
}

void detachFromLayout(QWidget* pWidget)
{
    QWidget* pParent = pWidget->parentWidget();
    if (QLayout* pLayout = pParent ? pParent->layout() : nullptr; pLayout) {
        removeFromLayoutTree(pLayout, pWidget);
    }
}

// Layout changes are posted, and no event loop runs before we measure, so flush by hand:
// invalidate() drops the layout's cache, updateGeometry() the widget's size hints.
void invalidateLayoutsUpTo(QWidget* pWidget, const QWidget* pTop)
{
    for (QWidget* pAncestor = pWidget; pAncestor; pAncestor = pAncestor->parentWidget()) {
        if (QLayout* pLayout = pAncestor->layout(); pLayout) {
            pLayout->invalidate();
        }
        pAncestor->updateGeometry();
        if (pAncestor == pTop) {
            return;
        }
    }
}

void markAsShellSurface(QWidget* pWidget)
{
    pWidget->setProperty("settingsSurface", true);
}

void insertGridRowAtTop(QGridLayout* pGrid, QWidget* pWidget)
{
    const int rows = pGrid->rowCount();
    const int columns = std::max(1, pGrid->columnCount());
    QList<std::pair<int, int>> rowProperties;
    rowProperties.reserve(rows);
    for (int row = 0; row < rows; ++row) {
        rowProperties.append({pGrid->rowStretch(row), pGrid->rowMinimumHeight(row)});
    }

    QList<std::tuple<QLayoutItem*, int, int, int, int>> items;
    items.reserve(pGrid->count());
    while (pGrid->count()) {
        int row = 0;
        int column = 0;
        int rowSpan = 1;
        int columnSpan = 1;
        pGrid->getItemPosition(0, &row, &column, &rowSpan, &columnSpan);
        items.append({pGrid->takeAt(0), row, column, rowSpan, columnSpan});
    }

    pGrid->addWidget(pWidget, 0, 0, 1, columns);
    for (const auto& [pItem, row, column, rowSpan, columnSpan] : items) {
        pGrid->addItem(pItem, row + 1, column, rowSpan, columnSpan, pItem->alignment());
    }
    pGrid->setRowStretch(0, 0);
    pGrid->setRowMinimumHeight(0, 0);
    for (int row = 0; row < rows; ++row) {
        pGrid->setRowStretch(row + 1, rowProperties.at(row).first);
        pGrid->setRowMinimumHeight(row + 1, rowProperties.at(row).second);
    }
}

void buildControlSentenceRow(QBoxLayout* pRow, const QString& translatedSentence, QWidget* pControl)
{
    // A screen reader announces a field by its own name and not by the labels
    // beside it, so the control is given the whole sentence it sits in
    pControl->setAccessibleName(QString(translatedSentence).remove(qsl("%1")).simplified());
    buildControlSentenceRow(pRow, translatedSentence, QList<QWidget*>{pControl});
}

void buildControlSentenceRow(QBoxLayout* pRow, const QString& translatedSentence, const QList<QWidget*>& controls)
{
    // Null while the row is a bare layout waiting to be added to another one,
    // and Qt reparents everything in it at that point
    QWidget* pParent = pRow->parentWidget();

    // The gaps between the words and the controls are the row's own spacing, so
    // each run of words is trimmed of what would otherwise double it
    const auto addWords = [pRow, pParent](const QString& words) {
        const QString trimmed = words.trimmed();
        if (!trimmed.isEmpty()) {
            pRow->addWidget(new QLabel(trimmed, pParent));
        }
    };

    QList<bool> placed(controls.size(), false);
    static const QRegularExpression placeholderPattern(qsl("%(\\d+)"));
    qsizetype wordsFrom = 0;
    QRegularExpressionMatchIterator placeholders = placeholderPattern.globalMatch(translatedSentence);
    while (placeholders.hasNext()) {
        const QRegularExpressionMatch placeholder = placeholders.next();
        const int index = placeholder.captured(1).toInt() - 1;
        if (index < 0 || index >= controls.size() || placed.at(index)) {
            continue;
        }
        addWords(translatedSentence.mid(wordsFrom, placeholder.capturedStart() - wordsFrom));
        pRow->addWidget(controls.at(index));
        placed[index] = true;
        wordsFrom = placeholder.capturedEnd();
    }
    addWords(translatedSentence.mid(wordsFrom));

    // A translation that lost a placeholder is a mistake in the .ts file, and
    // the row it produces still has to hold every control it was given
    for (qsizetype index = 0; index < controls.size(); ++index) {
        if (!placed.at(index)) {
            pRow->addWidget(controls.at(index));
        }
    }
}

void makeChevronRow(QAbstractButton* pButton)
{
    pButton->setProperty("settingsChevronRow", true);
    pButton->setCursor(Qt::PointingHandCursor);
    pButton->setSizePolicy(QSizePolicy::MinimumExpanding, QSizePolicy::Fixed);
    // Search-result rows are made long after the shell's own focus pass ran
    keepClickFocusOffControls(pButton);
}

void collectFocusableInLayoutOrder(const QLayout* pLayout, QList<QWidget*>& chain)
{
    for (int i = 0, total = pLayout->count(); i < total; ++i) {
        QLayoutItem* pItem = pLayout->itemAt(i);
        if (QWidget* pWidget = pItem->widget(); pWidget) {
            if ((pWidget->focusPolicy() & Qt::TabFocus) == Qt::TabFocus) {
                chain.append(pWidget);
            }
            if (const QLayout* pChildLayout = pWidget->layout(); pChildLayout) {
                collectFocusableInLayoutOrder(pChildLayout, chain);
            }
        } else if (const QLayout* pChildLayout = pItem->layout(); pChildLayout) {
            collectFocusableInLayoutOrder(pChildLayout, chain);
        }
    }
}

QString spotlightStyleSheet(const QColor& accent, const qreal strength)
{
    // Drawn round a card, so it takes a card's corner
    return qsl("#settingsSpotlight { border: 2px solid rgba(%1, %2, %3, %4); border-radius: %6px; background-color: rgba(%1, %2, %3, %5); }")
            .arg(QString::number(accent.red()), QString::number(accent.green()), QString::number(accent.blue()), QString::number(strength, 'f', 3), QString::number(strength * 0.08, 'f', 3))
            .arg(QString::number(scmRadiusPanel));
}

QString foldForSearch(const QString& text)
{
    QString plain;
    plain.reserve(text.size());
    bool inTag = false;
    for (const QChar character : text) {
        if (character == QLatin1Char('<')) {
            inTag = true;
        } else if (character == QLatin1Char('>')) {
            inTag = false;
        } else if (!inTag && character != QLatin1Char('&')) {
            plain.append(character);
        }
    }

    const QString decomposed = plain.normalized(QString::NormalizationForm_KD);
    QString folded;
    folded.reserve(decomposed.size());
    for (const QChar character : decomposed) {
        if (character.category() != QChar::Mark_NonSpacing) {
            folded.append(character);
        }
    }
    return folded.simplified().toCaseFolded();
}

QString visibleTextOf(const QWidget* pWidget)
{
    if (const auto* pLabel = qobject_cast<const QLabel*>(pWidget); pLabel) {
        return pLabel->text();
    }
    if (const auto* pGroupBox = qobject_cast<const QGroupBox*>(pWidget); pGroupBox) {
        return pGroupBox->title();
    }
    if (const auto* pButton = qobject_cast<const QAbstractButton*>(pWidget); pButton) {
        return pButton->text();
    }
    return QString();
}

void collectSearchText(const QWidget* pWidget, QStringList& parts)
{
    parts << pWidget->property(scmProp_searchKeywords).toString() << pWidget->toolTip();
    const auto* pComboBox = qobject_cast<const QComboBox*>(pWidget);
    if (!pComboBox) {
        parts << visibleTextOf(pWidget);
        return;
    }
    // Not a font picker's items: they are the installed fonts, which would make its card match "color" or "mono"
    if (qobject_cast<const QFontComboBox*>(pWidget)) {
        return;
    }
    for (int i = 0, total = pComboBox->count(); i < total; ++i) {
        parts << pComboBox->itemText(i);
    }
}

QString highlightTextOf(const QWidget* pWidget)
{
    const QString text = visibleTextOf(pWidget);
    if (text.isEmpty()) {
        return QString();
    }
    const QString keywords = pWidget->property(scmProp_searchKeywords).toString();
    return keywords.isEmpty() ? text : qsl("%1 %2").arg(text, keywords);
}

namespace {
bool writtenWithoutSpaces(const QString& needle)
{
    switch (needle.at(0).script()) {
    case QChar::Script_Han:
    case QChar::Script_Hiragana:
    case QChar::Script_Katakana:
    case QChar::Script_Hangul:
        return true;
    default:
        return false;
    }
}

// Only these alphabets reliably start a word after a space or punctuation: Arabic and Hebrew join "the",
// "in" and the like onto the front of a word, so a short word there has to be found inside a longer one
bool spaceSeparatedWord(const QString& needle)
{
    for (const QChar character : needle) {
        switch (character.script()) {
        case QChar::Script_Latin:
        case QChar::Script_Greek:
        case QChar::Script_Cyrillic:
        case QChar::Script_Common:
            break;
        default:
            return false;
        }
    }
    return true;
}
} // namespace

bool wordEnoughToSearch(const QStringList& needles)
{
    for (const QString& needle : needles) {
        if (needle.size() >= 2 || writtenWithoutSpaces(needle)) {
            return true;
        }
    }
    return false;
}

QStringList searchNeedles(const QString& query)
{
    const QStringList words = foldForSearch(query).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    QStringList needles;
    for (const QString& word : words) {
        if (word.size() >= 3 || !spaceSeparatedWord(word)) {
            needles << word;
        }
    }
    return needles.isEmpty() ? words : needles;
}

bool searchTextMatches(const QString& foldedText, const QString& needle)
{
    if (needle.size() >= 4 || !spaceSeparatedWord(needle)) {
        return foldedText.contains(needle);
    }
    for (qsizetype from = foldedText.indexOf(needle); from >= 0; from = foldedText.indexOf(needle, from + 1)) {
        if (from == 0 || !foldedText.at(from - 1).isLetterOrNumber()) {
            return true;
        }
    }
    return false;
}

void repolish(QWidget* pWidget)
{
    pWidget->style()->unpolish(pWidget);
    pWidget->style()->polish(pWidget);
    pWidget->update();
}

void setSearchMatch(QWidget* pWidget, const QVariant& matched)
{
    pWidget->setProperty("searchMatch", matched);
    repolish(pWidget);
}

StyleSheetFontLift::StyleSheetFontLift(QWidget* pWidget)
{
    // a widget takes nothing from a parent that carries the flag, whatever its own says
    if (auto* pParent = pWidget->parentWidget(); pParent && pParent->testAttribute(Qt::WA_StyleSheet)) {
        pParent->setAttribute(Qt::WA_StyleSheet, false);
        mLifted.append(pParent);
    }
    lift(pWidget);
}

void StyleSheetFontLift::lift(QWidget* pWidget)
{
    if (pWidget->testAttribute(Qt::WA_StyleSheet)) {
        pWidget->setAttribute(Qt::WA_StyleSheet, false);
        mLifted.append(pWidget);
    }
    for (auto* pChild : pWidget->children()) {
        auto* pChildWidget = qobject_cast<QWidget*>(pChild);
        // a popup or a window of its own is a font tree of its own, as it is for Qt
        if (pChildWidget && !pChildWidget->isWindow()) {
            lift(pChildWidget);
        }
    }
}

StyleSheetFontLift::~StyleSheetFontLift()
{
    for (const auto& pWidget : mLifted) {
        if (pWidget) {
            pWidget->setAttribute(Qt::WA_StyleSheet, true);
        }
    }
}

void resolveFontsUnderStyleSheets(QWidget* pRoot)
{
    const StyleSheetFontLift lift(pRoot);
    QEvent fontEvent(QEvent::ApplicationFontChange);
    const auto resolve = [&fontEvent](QWidget* pWidget) {
        // Qt hands its own "qt_" internals the parent's font with its whole resolve mask at polish, which would pin them
        if (pWidget->objectName().startsWith(QLatin1String("qt_"))) {
            pWidget->setFont(QFont());
        } else {
            QCoreApplication::sendEvent(pWidget, &fontEvent);
        }
    };
    if (!pRoot->isWindow()) {
        resolve(pRoot);
    }
    for (auto* pChild : pRoot->findChildren<QWidget*>()) {
        if (pChild->window() == pRoot->window()) {
            resolve(pChild);
        }
    }
}

QColor blend(const QColor& from, const QColor& to, const qreal amount)
{
    return QColor::fromRgbF(from.redF() + (to.redF() - from.redF()) * amount, from.greenF() + (to.greenF() - from.greenF()) * amount, from.blueF() + (to.blueF() - from.blueF()) * amount);
}

namespace {
QString rgbaText(const QColor& color, const qreal alpha)
{
    return qsl("rgba(%1, %2, %3, %4)").arg(QString::number(color.red()), QString::number(color.green()), QString::number(color.blue()), QString::number(alpha, 'f', 3));
}

// over laid on under as one translucent colour, so a single rule still lays the pair on whatever surface is beneath
QColor layered(const QColor& under, const QColor& over)
{
    const qreal alpha = over.alphaF() + under.alphaF() * (1.0 - over.alphaF());
    if (alpha <= 0.0) {
        return under;
    }
    const auto channel = [&](const qreal overChannel, const qreal underChannel) {
        return (overChannel * over.alphaF() + underChannel * under.alphaF() * (1.0 - over.alphaF())) / alpha;
    };
    return QColor::fromRgbF(channel(over.redF(), under.redF()), channel(over.greenF(), under.greenF()), channel(over.blueF(), under.blueF()), alpha);
}

QColor lightnessLimit(const bool darkSurface)
{
    return darkSurface ? QColor(Qt::white) : QColor(Qt::black); // theme-fixed: the ends of the lightness axis an ink is walked along, not colours of a theme
}

// From started towards limit in scmReadabilitySteps steps, stopping at the first that reads on every wash
QColor walkedToReadOn(const QList<QColor>& washes, const QColor& started, const QColor& limit, const qreal minimumRatio = scmTextMinimumRatio)
{
    const auto readsOnEveryWash = [&washes, minimumRatio](const QColor& ink) {
        return std::all_of(washes.cbegin(), washes.cend(), [&ink, minimumRatio](const QColor& wash) {
            return contrastRatio(ink, wash) >= minimumRatio;
        });
    };
    QColor ink = started;
    for (int step = 1; step <= scmReadabilitySteps && !readsOnEveryWash(ink); ++step) {
        ink = blend(started, limit, static_cast<qreal>(step) / scmReadabilitySteps);
    }
    return ink;
}
} // namespace

QString rgba(const QColor& color, const qreal alpha)
{
    return rgbaText(color, alpha);
}

QString rgba(const QColor& colourWithAlpha)
{
    return rgbaText(colourWithAlpha, colourWithAlpha.alphaF());
}

void paintAccentBar(QPainter* pPainter, const QRect& row, const QColor& accent, const int cornerRadius)
{
    pPainter->save();
    // A rect clip keeps the trailing edge on whole pixels; the antialiased path gives both ends the pill's own arc
    pPainter->setClipRect(QRect(row.left(), row.top(), scmAccentBarWidth, row.height()), Qt::IntersectClip);
    pPainter->setRenderHint(QPainter::Antialiasing);
    QPainterPath pill;
    pill.addRoundedRect(row, cornerRadius, cornerRadius);
    pPainter->fillPath(pill, accent);
    pPainter->restore();
}

qreal contrastRatio(const QColor& first, const QColor& second)
{
    const qreal firstLuminance = relativeLuminance(first);
    const qreal secondLuminance = relativeLuminance(second);
    return (std::max(firstLuminance, secondLuminance) + 0.05) / (std::min(firstLuminance, secondLuminance) + 0.05);
}

QColor readableOn(const QColor& background, const QColor& wanted, const QColor& fallback, const qreal minimumRatio)
{
    if (!wanted.isValid() || !background.isValid()) {
        return wanted.isValid() ? wanted : fallback;
    }
    if (contrastRatio(background, wanted) >= minimumRatio) {
        return wanted;
    }
    // Towards the end of the lightness axis rather than the text colour: the hue says what this is, so only the
    // lightness is spent
    const QColor limit = lightnessLimit(background.lightness() < 128);
    for (int step = 1; step <= scmReadabilitySteps; ++step) {
        const QColor moved = blend(wanted, limit, static_cast<qreal>(step) / scmReadabilitySteps);
        if (contrastRatio(background, moved) >= minimumRatio) {
            return moved;
        }
    }
    return fallback;
}

void setReadablePlaceholder(QPalette& palette)
{
    const QColor base = palette.color(QPalette::Base);
    const QColor text = palette.color(QPalette::Text);
    palette.setColor(QPalette::PlaceholderText, readableOn(base, blend(base, text, 0.5), text, scmQuietMinimumRatio));
}

ThemeTokens themeTokens()
{
    // The application palette, not a widget's: a stylesheet freezes its widget's palette, and a PaletteChange is still
    // undelivered while a window restyles. mudlet::setAppearance() swaps qApp's synchronously.
    return themeTokens(QApplication::palette());
}

ThemeTokens themeTokens(const QPalette& themePalette)
{
    ThemeTokens tokens;
    tokens.accent = themePalette.color(QPalette::Highlight);
    // Window, not Base: a page mixed off Base is darker than the fields on it, which cannot read as depth
    tokens.page = themePalette.color(QPalette::Window);
    tokens.darkPage = tokens.page.lightness() < 128;
    tokens.card = blend(tokens.page, QColor(Qt::white), tokens.darkPage ? scmCardLiftOnDark : scmCardLiftOnLight);
    if (tokens.card.lightness() - tokens.page.lightness() < scmMinimumCardLift) {
        tokens.card = tokens.page;
        tokens.page = blend(tokens.page, QColor(Qt::black), scmPageDropUnderCard);
    }
    // After the step above, which may move the page the words are softened towards
    tokens.text = blend(themePalette.color(QPalette::WindowText), tokens.page, tokens.darkPage ? scmTextSoftenOnDark : scmTextSoftenOnLight);
    tokens.field = tokens.darkPage ? blend(themePalette.color(QPalette::Base), tokens.page, scmFieldLiftOnDark) : themePalette.color(QPalette::Base);
    tokens.pane = blend(tokens.page, tokens.card, scmPaneLiftTowardsCard);
    tokens.separator = blend(tokens.page, QColor(Qt::black), tokens.darkPage ? scmSeparatorDropOnDark : scmSeparatorDropOnLight);
    // From page and text, the one pair a palette must keep apart: Mudlet's light appearance has Window, Base and Mid
    // within three levels, so a border mixed from those is invisible
    tokens.border = blend(tokens.page, tokens.text, tokens.darkPage ? 0.22 : 0.18);
    tokens.mutedText = blend(tokens.page, tokens.text, scmMutedTextWeight);
    // Muted words are still body text, so they are held to scmTextMinimumRatio on every surface
    for (qreal weight = scmMutedTextWeight; weight < 1.0
                                            && (contrastRatio(tokens.mutedText, tokens.page) < scmTextMinimumRatio || contrastRatio(tokens.mutedText, tokens.pane) < scmTextMinimumRatio
                                                || contrastRatio(tokens.mutedText, tokens.card) < scmTextMinimumRatio);) {
        weight = std::min(1.0, weight + scmToneWeightStep);
        tokens.mutedText = blend(tokens.page, tokens.text, weight);
    }
    tokens.disabledText = blend(tokens.page, tokens.text, scmDisabledTextWeight);
    for (qreal weight = scmDisabledTextWeight;
         weight < 1.0
         && (contrastRatio(tokens.disabledText, tokens.page) < scmQuietMinimumRatio || contrastRatio(tokens.disabledText, tokens.pane) < scmQuietMinimumRatio
             || contrastRatio(tokens.disabledText, tokens.card) < scmQuietMinimumRatio || contrastRatio(tokens.disabledText, tokens.field) < scmQuietMinimumRatio);) {
        weight = std::min(1.0, weight + scmToneWeightStep);
        tokens.disabledText = blend(tokens.page, tokens.text, weight);
    }
    // Only the page: every bar is drawn on it, where disabledText is held up by the card it must also read on
    tokens.disabledBarText = blend(tokens.page, tokens.text, scmDisabledBarTextWeight);
    for (qreal weight = scmDisabledBarTextWeight; weight < 1.0 && contrastRatio(tokens.disabledBarText, tokens.page) < scmDisabledBarMinimumRatio;) {
        weight = std::min(1.0, weight + scmToneWeightStep);
        tokens.disabledBarText = blend(tokens.page, tokens.text, weight);
    }
    // Drawn on an accent wash wherever it appears, so walked until it reads on the deepest one over each surface
    {
        const QColor limit = lightnessLimit(tokens.darkPage);
        const QColor started = blend(tokens.accent, limit, tokens.darkPage ? scmAccentTextLiftOnDark : scmAccentTextDropOnLight);
        QList<QColor> washes;
        for (const QColor& surface : {tokens.page, tokens.pane, tokens.card, tokens.field}) {
            washes << blend(surface, tokens.accent, scmAccentWashStrength);
        }
        // A dropped list highlights its row with the soft wash, which over a pale accent can be the darker one
        washes << blend(tokens.field, tokens.accent, scmSoftWashStrength);
        tokens.accentText = walkedToReadOn(washes, started, limit);
    }
    // Against every surface a focused control stands on or is filled with, since a frame is read against both
    tokens.focus = walkedToReadOn({tokens.page, tokens.pane, tokens.card, tokens.field}, tokens.accent, lightnessLimit(tokens.darkPage), scmQuietMinimumRatio);
    tokens.marker = QColor::fromHslF(scmMarkerHue, scmMarkerSaturation, tokens.darkPage ? scmMarkerLightnessOnDark : scmMarkerLightnessOnLight);
    // Mixed once as colours and written out of them, so the sheet a rule carries
    // and the fill a painter reaches for cannot come apart
    tokens.hoverWash = tokens.text;
    tokens.hoverWash.setAlphaF(scmHoverWashStrength);
    tokens.accentWash = tokens.accent;
    tokens.accentWash.setAlphaF(scmSoftWashStrength);
    tokens.hoverSoft = rgba(tokens.hoverWash);
    tokens.accentSoft = rgba(tokens.accentWash);
    return tokens;
}

QColor stateColor(const qreal hue, const bool darkPage)
{
    const qreal saturation = qFuzzyCompare(hue, scmStateHue_error) ? scmErrorStateSaturation : scmStateSaturation;
    return QColor::fromHslF(hue, saturation, darkPage ? scmStateLightnessOnDark : scmStateLightnessOnLight);
}

QColor errorInk(const ThemeTokens& tokens)
{
    return readableOn(tokens.separator, stateColor(scmStateHue_error, tokens.darkPage), tokens.text, scmTextMinimumRatio);
}

QColor sectionHeadingInk(const ThemeTokens& tokens, const QColor& surface)
{
    return readableOn(surface, stateColor(scmHeadingHue, tokens.darkPage), tokens.text, scmTextMinimumRatio);
}

QColor primaryPressedInk(const ThemeTokens& tokens)
{
    QList<QColor> washes;
    for (const QColor& surface : {tokens.page, tokens.pane, tokens.card}) {
        washes << blend(blend(surface, tokens.accent, scmAccentWashStrength), tokens.text, scmHoverWashStrength);
    }
    return walkedToReadOn(washes, tokens.accentText, lightnessLimit(tokens.darkPage));
}

QString scrollBarStyleSheet(const QString& selectorPrefix, const ThemeTokens& tokens, const QColor& surface)
{
    const QColor groove = surface.isValid() ? surface : tokens.page;
    return qsl("%1 QScrollBar:vertical { background-color: %2; width: %5px; margin: 0px; border: none; }"
               "%1 QScrollBar:horizontal { background-color: %2; height: %5px; margin: 0px; border: none; }"
               "%1 QScrollBar::handle:vertical { background-color: %3; border-radius: 5px; min-height: 32px; margin: 1px; }"
               "%1 QScrollBar::handle:horizontal { background-color: %3; border-radius: 5px; min-width: 32px; margin: 1px; }"
               "%1 QScrollBar::handle:hover { background-color: %4; }"
               "%1 QScrollBar::add-line, %1 QScrollBar::sub-line { width: 0px; height: 0px; }"
               "%1 QScrollBar::add-page, %1 QScrollBar::sub-page { background-color: %2; }")
            .arg(selectorPrefix, groove.name(), blend(groove, tokens.text, 0.22).name(), blend(groove, tokens.text, 0.40).name(), QString::number(scmScrollBarThickness));
}

QString scrollBarGapStyleSheet(const QString& scrollAreaSelector, const Qt::LayoutDirection direction)
{
    // A child selector, as a descendant one also reaches the bars of what the area holds, which stand against their own text
    return qsl("%1 > #qt_scrollarea_vcontainer > QScrollBar:vertical { width: %2px; %3: %4px; }")
            .arg(scrollAreaSelector,
                 QString::number(scmScrollBarThickness + scmScrollBarGap),
                 direction == Qt::RightToLeft ? qsl("margin-right") : qsl("margin-left"),
                 QString::number(scmScrollBarGap));
}

namespace {
// QScrollBar shows itself whatever its range as a touchpad swipe begins, and on a style change that ends transient
// bars; neither moves the range, so no rangeChanged comes to hide it again
class EmptyScrollBarHider : public QObject
{
public:
    explicit EmptyScrollBarHider(QScrollBar* pBar)
    : QObject(pBar)
    , mpBar(pBar)
    {
        pBar->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject* pWatched, QEvent* pEvent) override
    {
        // Inside the Show event, before the event loop can paint the bar; a queued hide leaves it a frame to show in
        if (pWatched == mpBar && pEvent->type() == QEvent::Show && mpBar->maximum() <= mpBar->minimum()) {
            mpBar->hide();
        }
        return QObject::eventFilter(pWatched, pEvent);
    }

private:
    QScrollBar* mpBar = nullptr;
};

class RowFocusFromKeyboard : public QObject
{
public:
    explicit RowFocusFromKeyboard(QAbstractItemView* pView)
    : QObject(pView)
    , mpView(pView)
    {
        pView->installEventFilter(this);
        pView->viewport()->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject* pWatched, QEvent* pEvent) override
    {
        switch (pEvent->type()) {
        case QEvent::FocusIn:
            if (pWatched == mpView) {
                followFocusReason(static_cast<QFocusEvent*>(pEvent)->reason());
            }
            break;
        // A shortcut is taken before its key press reaches the view, and may hand the view the keyboard it already has
        case QEvent::ShortcutOverride:
        case QEvent::KeyPress:
            if (pWatched == mpView && !modifierOnly(static_cast<QKeyEvent*>(pEvent)->key())) {
                setShown(true);
            }
            break;
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonDblClick:
            if (pWatched == mpView->viewport()) {
                setShown(false);
            }
            break;
        default:
            break;
        }
        return QObject::eventFilter(pWatched, pEvent);
    }

private:
    void followFocusReason(const Qt::FocusReason reason)
    {
        switch (reason) {
        case Qt::TabFocusReason:
        case Qt::BacktabFocusReason:
        case Qt::ShortcutFocusReason:
            setShown(true);
            return;
        case Qt::MouseFocusReason:
        // A window handing a view the keyboard from code mostly does so after a click, and a key brings it back
        case Qt::OtherFocusReason:
            setShown(false);
            return;
        default:
            // Coming back from another window or a menu keeps what was shown before
            return;
        }
    }

    static bool modifierOnly(const int key)
    {
        switch (key) {
        case Qt::Key_Shift:
        case Qt::Key_Control:
        case Qt::Key_Meta:
        case Qt::Key_Alt:
        case Qt::Key_AltGr:
        case Qt::Key_CapsLock:
        case Qt::Key_NumLock:
        case Qt::Key_ScrollLock:
        // The Windows key, on X11 and Wayland
        case Qt::Key_Super_L:
        case Qt::Key_Super_R:
        case Qt::Key_Hyper_L:
        case Qt::Key_Hyper_R:
            return true;
        default:
            return false;
        }
    }

    void setShown(const bool shown)
    {
        if (mpView->property(scmProp_keyboardFocus).toBool() == shown) {
            return;
        }
        mpView->setProperty(scmProp_keyboardFocus, shown);
        // Unpolishing hands the view back the palette it had before its sheet, and the windows ink their rows after it
        const QPalette inks = mpView->palette();
        repolish(mpView);
        mpView->setPalette(inks);
    }

    QAbstractItemView* mpView = nullptr;
};
} // namespace

void keepRoomForVerticalScrollBar(QAbstractScrollArea* pArea)
{
    // Qt then sizes the viewport as if the bar always shows; it shows and hides only the bar's container
    pArea->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    QScrollBar* pBar = pArea->verticalScrollBar();
    // Otherwise a hidden bar collapses its container to no height, and on showing is drawn a layout pass late
    QSizePolicy policy = pBar->sizePolicy();
    policy.setRetainSizeWhenHidden(true);
    pBar->setSizePolicy(policy);
    QObject::connect(pBar, &QAbstractSlider::rangeChanged, pBar, [pBar](const int minimum, const int maximum) {
        pBar->setVisible(maximum > minimum);
    });
    new EmptyScrollBarHider(pBar);
    pBar->setVisible(pBar->maximum() > pBar->minimum());
}

void showRowFocusFromKeyboard(QAbstractItemView* pView)
{
    new RowFocusFromKeyboard(pView);
}

QString itemRowStyleSheet(const QString& viewSelector, const ThemeTokens& tokens, const QColor& surface, const int rowGutter)
{
    const QColor selectedRow = blend(surface, tokens.accent, scmAccentWashStrength);
    const QString row = viewSelector + qsl("::item");
    return viewSelector + qsl(" { background-color: %1; border: none; outline: none; show-decoration-selected: 1; }").arg(surface.name()) + row
           + qsl(" { border-radius: %1px; border-left: %2px solid transparent; padding: %3px %4px %3px %5px; }")
                     .arg(QString::number(scmRadiusPanel), QString::number(scmAccentBarWidth), QString::number(scmItemRowPaddingVertical))
                     .arg(QString::number(scmItemRowPaddingTrailing), QString::number(rowGutter - scmAccentBarWidth))
           + row + qsl(":hover { background-color: %1; }").arg(tokens.hoverSoft) + row
           + qsl(":selected { color: %1; background-color: %2; }").arg(tokens.accentText.name(), selectedRow.name())
           // Border and padding keep their width on every side, so a row's contents stay put as it takes the focus; a
           // view's own ::item padding outranks this rule, and its delegate then lays the row out from its rectangle
           + viewSelector
           + qsl("[%1=\"true\"]::item:focus { border: %2px solid %3; padding: %4px %5px %4px %6px; }")
                     .arg(QLatin1StringView(scmProp_keyboardFocus), QString::number(scmFocusBorderWidth), tokens.focus.name(), QString::number(scmItemRowPaddingVertical - scmFocusBorderWidth))
                     .arg(QString::number(scmItemRowPaddingTrailing - scmFocusBorderWidth), QString::number(rowGutter - scmFocusBorderWidth));
}

QString sidebarStyleSheet(const QString& listName, const QString& separatorName, const QColor& itemColor, const SidebarMetrics& metrics, const ThemeTokens& tokens)
{
    // A border-left accent bar is drawn as an arc at the pill's corner radius, pinching to nothing at both
    // ends; a gradient is clipped by the radius instead, keeping the bar's width and the rounded corners.
    const auto barStop = [](const int width, const int padding) {
        return static_cast<qreal>(scmAccentBarWidth) / std::max(1, width - 2 * padding);
    };
    // Two stops a ten-thousandth apart rather than one: a gradient is
    // interpolated between its stops, and the bar has to end rather than fade
    const auto pillFill = [&tokens](const qreal stop) {
        return qsl("qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 %1, stop:%2 %1, stop:%3 %4, stop:1 %4)")
                .arg(tokens.accent.name(), QString::number(stop, 'f', 5), QString::number(stop + 0.0001, 'f', 5), tokens.accentSoft);
    };

    const QString list = QLatin1Char('#') + listName;
    const QString separator = QLatin1Char('#') + separatorName;
    const QString accentBar = QString::number(scmAccentBarWidth);
    const QString focusRing = QString::number(scmSidebarFocusRingWidth);
    const QString itemPadding = QString::number(scmSidebarItemPadding);
    const QString focusedItemPadding = QString::number(scmSidebarItemPadding - 2 * scmSidebarFocusRingWidth);
    const QString railProperty = QLatin1StringView(scmProp_rail);
    const QString focusedProperty = QLatin1StringView(scmProp_focused);
    // Or the platform style draws a square selection inside the rounded pill
    return list
           + qsl(" { background: transparent; border: none; outline: none; show-decoration-selected: 1;"
                 " selection-background-color: transparent; selection-color: %1; }")
                     .arg(tokens.accentText.name())
           // The transparent left border stops a selected item's text shifting under its accent bar;
           // outline:none drops a square focus rectangle inside the round pill
           + list + qsl("::item { border-radius: 8px; border-left: %1px solid transparent; padding-left: %2px; color: %3; outline: none; }").arg(accentBar, itemPadding, itemColor.name()) + list
           + qsl("::item:hover { background-color: %1; }").arg(tokens.hoverSoft)
           + list
           // No font-weight: a sheet's font on an ::item never reaches the painter, so SidebarItemDelegate sets the bold
           + qsl("::item:selected { color: %1; background: %2; }").arg(tokens.accentText.name(), pillFill(barStop(metrics.expandedWidth, metrics.padding)))
           // Otherwise keyboard focus looks like selection; an event filter on the list sets scmProp_focused
           + list
           + qsl("[%1=\"true\"]::item:selected { border: %2px solid %3; border-left: %4px solid %3; padding-left: %5px; }")
                     .arg(focusedProperty, focusRing, tokens.focus.name(), accentBar, focusedItemPadding)
           // On a rail the item is only as wide as its icon: no padding, and its own bar fraction
           + list + qsl("[%1=\"true\"]::item { padding-left: 0px; }").arg(railProperty) + list
           + qsl("[%1=\"true\"]::item:selected { background: %2; }").arg(railProperty, pillFill(barStop(metrics.railWidth, metrics.railPadding))) + separator
           + qsl(" { border: none; background-color: %1; margin: 8px %2px; }").arg(tokens.border.name(), QString::number(metrics.separatorInset)) + separator
           + qsl("[%1=\"true\"] { margin: 8px 2px; }").arg(railProperty);
}

int sidebarRowWidth(const QListWidget* pList, const QString& name)
{
    if (!pList) {
        return 0;
    }
    QStyleOptionViewItem option;
    option.initFrom(pList);
    // The chosen row is drawn bold, so it is the bold name that has to fit
    QFont nameFont = pList->font();
    nameFont.setBold(true);
    option.font = nameFont;
    option.fontMetrics = QFontMetrics(nameFont);
    option.text = name;
    option.features |= QStyleOptionViewItem::HasDisplay | QStyleOptionViewItem::HasDecoration;
    // The list's icon size, not scmSidebarIconSize: the editor has a preference that changes it
    option.decorationSize = pList->iconSize();
    option.decorationPosition = QStyleOptionViewItem::Left;
    option.displayAlignment = Qt::AlignLeft | Qt::AlignVCenter;
    QPixmap blank(pList->iconSize());
    blank.fill(Qt::transparent);
    option.icon = QIcon(blank);
    // No widget, so a stylesheet style defers to the style underneath, whose margins the rows are drawn with
    option.widget = nullptr;
    const int fromTheStyle = qApp->style()->sizeFromContents(QStyle::CT_ItemViewItem, &option, QSize(), nullptr).width();
    // What the sheet adds to every row, which no style knows about
    return fromTheStyle + scmAccentBarWidth + scmSidebarItemPadding;
}

bool setSidebarCollapsed(QWidget* pPane, QListWidget* pList, const QString& separatorName, const bool collapsed, const SidebarMetrics& metrics)
{
    const int wanted = collapsed ? metrics.railWidth : metrics.expandedWidth;
    if (collapsed == pList->property(scmProp_rail).toBool() && pPane->width() == wanted) {
        return false;
    }
    const int padding = collapsed ? metrics.railPadding : metrics.padding;
    pPane->setFixedWidth(wanted);
    pPane->layout()->setContentsMargins(padding, metrics.verticalPadding, padding, metrics.verticalPadding);
    pList->setProperty(scmProp_rail, collapsed);
    repolish(pList);
    for (auto* pSeparator : pList->findChildren<QFrame*>(separatorName)) {
        pSeparator->setProperty(scmProp_rail, collapsed);
        repolish(pSeparator);
    }
    pList->doItemsLayout();
    return true;
}

// A stylesheet takes pictures only from files and cannot recolour them, so tinted glyphs are written here. The
// colour is part of each file name: Qt caches a sheet's images by path.
// A folder per build, so a glyph a later build draws differently is drawn again. A folder no build has written to
// for a week goes when another build makes its own
static QString glyphCacheFile(const QString& fileName)
{
    const QString cacheRoot = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (cacheRoot.isEmpty()) {
        return QString();
    }
    QString build = MudletApp::scmVersion();
    build.replace(QRegularExpression(qsl("[^A-Za-z0-9._-]")), qsl("_"));
    const QDir glyphs(cacheRoot + qsl("/ui-glyphs"));
    if (!glyphs.exists(build)) {
        const QDateTime weekAgo = QDateTime::currentDateTime().addDays(-7);
        for (const QFileInfo& old : glyphs.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            if (old.lastModified() < weekAgo) {
                QDir(old.absoluteFilePath()).removeRecursively();
            }
        }
        // Written before the cache had a folder per build
        for (const QString& unversioned : glyphs.entryList(QDir::Files)) {
            QFile::remove(glyphs.absoluteFilePath(unversioned));
        }
        if (!glyphs.mkpath(build)) {
            return QString();
        }
    }
    return glyphs.absoluteFilePath(qsl("%1/%2").arg(build, fileName));
}

// Written at 1x with @2x and higher twins beside it: a stylesheet loads its path through QPixmap, which rounds the
// screen's ratio up to pick a twin and takes it as drawn at that whole ratio. The @2x twin is written whatever the
// screen, so a cache first written at 1x serves a high-DPI screen too. Answers the 1x path, or nothing where the
// cache could not be written
static QString cachedGlyphFile(const QString& stem, const std::function<QPixmap(qreal)>& drawnAt)
{
    const QString filePath = glyphCacheFile(stem + qsl(".png"));
    if (filePath.isEmpty()) {
        return filePath;
    }

    const int most = std::max(2, qCeil(qApp ? qApp->devicePixelRatio() : 1.0));
    for (int at = 1; at <= most; ++at) {
        const QString wanted = at > 1 ? glyphCacheFile(qsl("%1@%2x.png").arg(stem, QString::number(at))) : filePath;
        if (QFileInfo::exists(wanted)) {
            continue;
        }
        const QPixmap glyph = drawnAt(at);
        if (glyph.isNull() || !glyph.save(wanted, "PNG")) {
            return QString();
        }
    }
    return filePath;
}

QString gripGlyphFile(const QColor& color, const bool alongTheBar)
{
    const int columns = alongTheBar ? scmGripDotsAlong : scmGripDotsAcross;
    const int rows = alongTheBar ? scmGripDotsAcross : scmGripDotsAlong;
    const qreal width = (columns - 1) * scmGripDotPitch + scmGripDotDiameter;
    const qreal height = (rows - 1) * scmGripDotPitch + scmGripDotDiameter;
    return cachedGlyphFile(qsl("grip-%1-%2x%3").arg(color.name().mid(1), QString::number(columns), QString::number(rows)), [&color, columns, rows, width, height](const qreal drawnAt) {
        QPixmap grip(qRound(width * drawnAt), qRound(height * drawnAt));
        grip.fill(Qt::transparent);
        QPainter painter(&grip);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.scale(drawnAt, drawnAt);
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        for (int column = 0; column < columns; ++column) {
            for (int row = 0; row < rows; ++row) {
                painter.drawEllipse(QRectF(column * scmGripDotPitch, row * scmGripDotPitch, scmGripDotDiameter, scmGripDotDiameter));
            }
        }
        painter.end();
        return grip;
    });
}

// Lucide's 24-unit box leaves a margin that an 8px control arrow would spend half its height on
static QPixmap croppedToItsInk(const QPixmap& glyph)
{
    const QImage image = glyph.toImage().convertToFormat(QImage::Format_ARGB32);
    int left = image.width();
    int right = -1;
    int top = image.height();
    int bottom = -1;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            if (qAlpha(image.pixel(x, y)) == 0) {
                continue;
            }
            left = std::min(left, x);
            right = std::max(right, x);
            top = std::min(top, y);
            bottom = std::max(bottom, y);
        }
    }
    if (right < left || bottom < top) {
        return glyph;
    }
    return glyph.copy(QRect(QPoint(left, top), QPoint(right, bottom)));
}

static QString themedArrowFile(const QColor& color, const bool pointingUp, const int size)
{
    // Not "arrow": caches written by earlier builds hold a stretched shape under that name
    const QString stem = qsl("chevron-%1-%2-%3").arg(pointingUp ? qsl("up") : qsl("down"), color.name().mid(1), QString::number(size));
    return cachedGlyphFile(stem, [&color, pointingUp, size](const qreal drawnAt) {
        QPixmap source = croppedToItsInk(glyphPixmap(qsl(":/icons/editor-chevron-down.svg")));
        if (source.isNull()) {
            return source;
        }
        if (pointingUp) {
            source = source.transformed(QTransform().rotate(180));
        }
        source = tintedGlyph(source, color);
        const int drawnSize = qRound(size * drawnAt);
        // KeepAspectRatio: a chevron is twice as wide as tall, and stretched to a square it reads as a heavy V
        return source.scaled(drawnSize, drawnSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    });
}

QPixmap themedGlyphPixmap(const QString& glyphFile, const QColor& color, const int boxSize, const int glyphSize, const qreal devicePixelRatio)
{
    const QString key = qsl("uiDesign-themedGlyph-%1-%2-%3-%4-%5")
                                .arg(QFileInfo(glyphFile).baseName(), color.name(QColor::HexArgb), QString::number(boxSize), QString::number(glyphSize), QString::number(devicePixelRatio));
    QPixmap glyph;
    if (QPixmapCache::find(key, &glyph)) {
        return glyph;
    }

    QPixmap source = croppedToItsInk(glyphPixmap(glyphFile));
    if (source.isNull()) {
        return QPixmap();
    }
    source = tintedGlyph(source, color);

    // KeepAspectRatio: a dash stretched to a square reads as a rule across the box
    const int drawnSize = qRound(glyphSize * devicePixelRatio);
    const QPixmap mark = source.scaled(drawnSize, drawnSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    glyph = QPixmap(qRound(boxSize * devicePixelRatio), qRound(boxSize * devicePixelRatio));
    glyph.fill(Qt::transparent);
    QPainter painter(&glyph);
    painter.drawPixmap(QPoint((glyph.width() - mark.width()) / 2, (glyph.height() - mark.height()) / 2), mark);
    painter.end();
    glyph.setDevicePixelRatio(devicePixelRatio);

    QPixmapCache::insert(key, glyph);
    return glyph;
}

// The mark carries its own margin: a sub-control scales its image down to its contents, never up, from whichever
// of the 1x and 2x files the platform picked, so only a baked-in margin holds the size.
static QString themedGlyphFile(const QString& glyphFile, const QColor& color, const int boxSize, const int glyphSize)
{
    const QString stem = qsl("%1-%2-%3-%4").arg(QFileInfo(glyphFile).baseName(), color.name().mid(1), QString::number(boxSize), QString::number(glyphSize));
    return cachedGlyphFile(stem, [&glyphFile, &color, boxSize, glyphSize](const qreal drawnAt) {
        return themedGlyphPixmap(glyphFile, color, boxSize, glyphSize, drawnAt);
    });
}

// Painted rather than a Lucide glyph: no Lucide circle survives being drawn at six pixels
static QString dotGlyphFile(const QColor& color, const int boxSize, const int diameter)
{
    const QString stem = qsl("dot-%1-%2-%3").arg(color.name().mid(1), QString::number(boxSize), QString::number(diameter));
    return cachedGlyphFile(stem, [&color, boxSize, diameter](const qreal drawnAt) {
        QPixmap dot(qRound(boxSize * drawnAt), qRound(boxSize * drawnAt));
        dot.fill(Qt::transparent);
        QPainter painter(&dot);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.scale(drawnAt, drawnAt);
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        const qreal inset = (boxSize - diameter) / 2.0;
        painter.drawEllipse(QRectF(inset, inset, diameter, diameter));
        painter.end();
        return dot;
    });
}

static QString scopedTo(const QString& selectorPrefix, const QStringList& selectors)
{
    if (selectorPrefix.isEmpty()) {
        return selectors.join(qsl(", "));
    }
    QStringList scopedSelectors;
    scopedSelectors.reserve(selectors.size());
    for (const QString& selector : selectors) {
        scopedSelectors << selectorPrefix + QLatin1Char(' ') + selector;
    }
    return scopedSelectors.join(qsl(", "));
}

QColor disabledFieldColour(const ThemeTokens& tokens)
{
    return blend(tokens.field, tokens.page, scmDisabledFieldTowardsPage);
}

QColor disabledBorderColour(const ThemeTokens& tokens)
{
    return blend(tokens.page, tokens.text, scmDisabledBorderWeight);
}

QString inputStyleSheet(const ThemeTokens& tokens, const int contentHeight, const QString& selectorPrefix)
{
    const QColor disabledField = disabledFieldColour(tokens);
    const QColor disabledBorder = disabledBorderColour(tokens);

    const auto scoped = [&selectorPrefix](const QStringList& selectors) {
        return scopedTo(selectorPrefix, selectors);
    };

    // A styled frame loses its arrows, and macOS then draws a combo box as a line edit and a spin box without steppers,
    // so those two are claimed only once the arrow files exist. Each size gets its own file: a picture a stylesheet
    // scales is drawn at neither.
    const QString downArrow = themedArrowFile(tokens.mutedText, false, scmInputArrowSize);
    const QString upArrow = themedArrowFile(tokens.mutedText, true, scmInputArrowSize);
    const QString stepperDownArrow = themedArrowFile(tokens.mutedText, false, scmInputStepperArrowSize);
    const QString stepperUpArrow = themedArrowFile(tokens.mutedText, true, scmInputStepperArrowSize);
    const bool arrowsAvailable = !downArrow.isEmpty() && !upArrow.isEmpty();

    QStringList fieldTypes{qsl("QLineEdit"), qsl("QPlainTextEdit"), qsl("QTextEdit")};
    QStringList singleLineTypes{qsl("QLineEdit")};
    if (arrowsAvailable) {
        fieldTypes << qsl("QComboBox") << qsl("QAbstractSpinBox");
        singleLineTypes << qsl("QComboBox") << qsl("QAbstractSpinBox");
    }
    QStringList focusedTypes;
    QStringList disabledTypes;
    for (const QString& fieldType : std::as_const(fieldTypes)) {
        focusedTypes << fieldType + qsl(":focus");
        disabledTypes << fieldType + qsl(":disabled");
    }
    // The focus frame's extra width comes out of the padding, so neither the box nor the words in it move
    const int focusExtra = scmFocusBorderWidth - scmInputBorderWidth;

    QString rules =
            scoped(fieldTypes)
            + qsl(" { background-color: %1; color: %2; border: %10px solid %3; border-radius: %4px;"
                  " padding: %5px %6px; min-height: %7px;"
                  " selection-background-color: %8; selection-color: %9; }")
                      .arg(tokens.field.name(), tokens.text.name(), tokens.border.name(), QString::number(scmRadiusInput))
                      .arg(QString::number(scmInputPaddingVertical), QString::number(scmInputPaddingHorizontal), QString::number(scmInputContentHeight))
                      .arg(tokens.accentSoft, tokens.accentText.name(), QString::number(scmInputBorderWidth))
            // Qt makes a rule's max-height the widget's maximum at every polish, as it does min-height, and caps the
            // size hint with it, which for a spin box is a few pixels taller than a field's. A multi-line field grows.
            + scoped(singleLineTypes)
            + qsl(" { min-height: %1px; max-height: %1px; }").arg(QString::number(contentHeight))
            // A frame rather than an outer ring: where the platform draws a ring of its own, two read as a fault
            + scoped(focusedTypes)
            + qsl(" { border: %2px solid %1; padding: %3px %4px; }")
                      .arg(tokens.focus.name(), QString::number(scmFocusBorderWidth), QString::number(scmInputPaddingVertical - focusExtra), QString::number(scmInputPaddingHorizontal - focusExtra))
            + scoped(disabledTypes)
            + qsl(" { color: %1; background-color: %2; border: %4px solid %3; }").arg(tokens.disabledText.name(), disabledField.name(), disabledBorder.name(), QString::number(scmInputBorderWidth))
            // The popup's QFrame bevel is out of reach of the field rules, so it is cleared and the list carries the surface; the
            // window's square corner is opened by letPopupsTakeTheFieldsCorner(). The 2px padding keeps the viewport inside
            // the arc.
            + scoped({qsl("QComboBox QFrame")}) + qsl(" { border: none; margin: 0px; padding: 0px; background: transparent; }") + scoped({qsl("QComboBox QAbstractItemView")})
            + qsl(" { background-color: %1; color: %2; border: %4px solid %3; border-radius: %5px; padding: 2px; outline: none; }")
                      .arg(tokens.field.name(), tokens.text.name(), tokens.border.name(), QString::number(scmInputBorderWidth), QString::number(scmRadiusInput))
            // Both of those hold a QLineEdit of their own, which the rules above
            // would otherwise draw as a second field inside the first, and hold to a field's height inside a box held
            // taller than one
            + scoped({qsl("QComboBox QLineEdit"), qsl("QAbstractSpinBox QLineEdit")})
            + qsl(" { background: transparent; border: none; border-radius: 0px; padding: 0px; min-height: 0px; max-height: %1px; }").arg(QString::number(QWIDGETSIZE_MAX))
            // Where the style drops a box's rows as menu items, they are painted from the box's ::item rule rather than the
            // list's; one on the box itself would reach the text selection of an editable box's own field
            + scoped({qsl("QComboBox QAbstractItemView"), qsl("QComboBox::item")}) + qsl(" { selection-background-color: %1; selection-color: %2; }").arg(tokens.accentSoft, tokens.accentText.name());

    if (arrowsAvailable) {
        rules += scoped({qsl("QComboBox::drop-down")})
                 + qsl(" { subcontrol-origin: padding; subcontrol-position: center right; width: %1px; border: none; background: transparent; }").arg(QString::number(scmInputDropDownWidth))
                 + scoped({qsl("QComboBox::down-arrow")}) + qsl(" { image: url(\"%1\"); width: %2px; height: %2px; }").arg(downArrow, QString::number(scmInputArrowSize))
                 + scoped({qsl("QAbstractSpinBox::up-button")})
                 + qsl(" { subcontrol-origin: border; subcontrol-position: top right; width: %1px; border: none; background: transparent; }").arg(QString::number(scmInputStepperWidth))
                 + scoped({qsl("QAbstractSpinBox::down-button")})
                 + qsl(" { subcontrol-origin: border; subcontrol-position: bottom right; width: %1px; border: none; background: transparent; }").arg(QString::number(scmInputStepperWidth))
                 + scoped({qsl("QAbstractSpinBox::up-arrow")}) + qsl(" { image: url(\"%1\"); width: %2px; height: %2px; }").arg(stepperUpArrow, QString::number(scmInputStepperArrowSize))
                 + scoped({qsl("QAbstractSpinBox::down-arrow")}) + qsl(" { image: url(\"%1\"); width: %2px; height: %2px; }").arg(stepperDownArrow, QString::number(scmInputStepperArrowSize));
        // The drop-down is placed off the padding rectangle, which the focus frame takes in; the steppers are placed off
        // the border rectangle and stay put
        rules += scoped({qsl("QComboBox::drop-down:focus")}) + qsl(" { right: -%1px; }").arg(QString::number(focusExtra));

        const QString accentArrow = themedArrowFile(tokens.accent, false, scmInputArrowSize);
        const QString accentStepperDownArrow = themedArrowFile(tokens.accent, false, scmInputStepperArrowSize);
        const QString accentStepperUpArrow = themedArrowFile(tokens.accent, true, scmInputStepperArrowSize);
        if (!accentArrow.isEmpty()) {
            rules += scoped({qsl("QComboBox::down-arrow:hover"), qsl("QComboBox::down-arrow:pressed")})
                     + qsl(" { image: url(\"%1\"); width: %2px; height: %2px; }").arg(accentArrow, QString::number(scmInputArrowSize));
        }
        if (!accentStepperUpArrow.isEmpty() && !accentStepperDownArrow.isEmpty()) {
            rules += scoped({qsl("QAbstractSpinBox::up-arrow:hover"), qsl("QAbstractSpinBox::up-arrow:pressed")})
                     + qsl(" { image: url(\"%1\"); width: %2px; height: %2px; }").arg(accentStepperUpArrow, QString::number(scmInputStepperArrowSize))
                     + scoped({qsl("QAbstractSpinBox::down-arrow:hover"), qsl("QAbstractSpinBox::down-arrow:pressed")})
                     + qsl(" { image: url(\"%1\"); width: %2px; height: %2px; }").arg(accentStepperDownArrow, QString::number(scmInputStepperArrowSize));
        }
        rules += scoped({qsl("QAbstractSpinBox::up-button:hover"), qsl("QAbstractSpinBox::down-button:hover")}) + qsl(" { background-color: %1; }").arg(tokens.hoverSoft)
                 + scoped({qsl("QAbstractSpinBox::up-button:pressed"), qsl("QAbstractSpinBox::down-button:pressed")}) + qsl(" { background-color: %1; }").arg(tokens.accentSoft);
    }
    return rules;
}

namespace {

// What QLineEdit leaves for its cursor at either end of its text
constexpr int scmLineEditCursorRoom = 2;
// ...and how far inside its trailing edge right-aligned text ends: that room, and as much again that QLineEdit keeps
// for the cursor drawn after the last character
constexpr int scmRightAlignedTextRoom = 2 * scmLineEditCursorRoom;

// On every box fitNumberBoxes() looks after, which places its values itself
constexpr const char* scmFittedNumberBox = "uiFittedNumberBox";

QLineEdit* editFieldOf(const QAbstractSpinBox* pBox)
{
    return pBox->findChild<QLineEdit*>(QString(), Qt::FindDirectChildrenOnly);
}

class NumberBoxFit : public QObject
{
public:
    explicit NumberBoxFit(const QList<QSpinBox*>& boxes)
    : QObject(boxes.first())
    {
        for (QSpinBox* pBox : boxes) {
            mBoxes.append(pBox);
            pBox->setProperty(scmFittedNumberBox, true);
            pBox->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
            pBox->installEventFilter(this);
            if (QLineEdit* pEdit = editFieldOf(pBox)) {
                pEdit->installEventFilter(this);
            }
            // As holdHeight(): a box's first Polish reaches the filter before the style does
            pBox->ensurePolished();
        }
        fit();
    }

protected:
    bool eventFilter(QObject* pWatched, QEvent* pEvent) override
    {
        switch (pEvent->type()) {
        // The width is measured in the box's font, which a sheet landing can change
        case QEvent::Polish:
        case QEvent::StyleChange:
        case QEvent::FontChange:
            if (qobject_cast<QSpinBox*>(pWatched)) {
                fit();
            }
            break;
        case QEvent::Resize:
        case QEvent::LayoutDirectionChange:
            if (auto* pEdit = qobject_cast<QLineEdit*>(pWatched)) {
                insetFromTrailingEdge(pEdit);
            }
            break;
        default:
            break;
        }
        return QObject::eventFilter(pWatched, pEvent);
    }

private:
    [[nodiscard]] int widestValue() const
    {
        int widest = 0;
        for (const QSpinBox* pBox : mBoxes) {
            if (!pBox) {
                continue;
            }
            const QFontMetrics metrics(pBox->font());
            for (const int value : {pBox->minimum(), pBox->maximum()}) {
                widest = std::max(widest, metrics.horizontalAdvance(pBox->prefix() + pBox->locale().toString(value) + pBox->suffix()));
            }
        }
        return widest;
    }

    // As wide as the widest value needs, where a spin box measures itself for far more
    void fit()
    {
        const int width = 2 * (scmInputBorderWidth + scmInputPaddingHorizontal + scmLineEditCursorRoom) + widestValue() + scmInputStepperWidth;
        for (QSpinBox* pBox : std::as_const(mBoxes)) {
            if (!pBox) {
                continue;
            }
            pBox->setFixedSize(width, inputHeight(pBox));
            if (QLineEdit* pEdit = editFieldOf(pBox)) {
                insetFromTrailingEdge(pEdit);
            }
        }
    }

    // So the widest value is centred in the field, and a shorter one ends where it does
    void insetFromTrailingEdge(QLineEdit* pEdit) const
    {
        const int inset = std::max(0, (pEdit->width() - widestValue()) / 2 - scmRightAlignedTextRoom);
        if (pEdit->layoutDirection() == Qt::RightToLeft) {
            pEdit->setTextMargins(inset, 0, 0, 0);
        } else {
            pEdit->setTextMargins(0, 0, inset, 0);
        }
    }

    QList<QPointer<QSpinBox>> mBoxes;
};

// QStyleSheetStyle lays a spin box's editor against the frame on the left but inside the padding on the right; a text
// margin gives a value the room a field's text has, measured again whenever the box lays the editor out
class NumberBoxInset : public QObject
{
public:
    NumberBoxInset(QAbstractSpinBox* pBox, QLineEdit* pEdit)
    : QObject(pBox)
    , mpBox(pBox)
    , mpEdit(pEdit)
    {
        pEdit->installEventFilter(this);
        inset();
    }

    void inset()
    {
        if (!mpBox || !mpEdit || mpBox->property(scmFittedNumberBox).toBool()) {
            return;
        }
        // Only a value starting at the leading edge, in a box the input recipe draws
        const bool leading = (mpBox->alignment() & Qt::AlignHorizontal_Mask) == Qt::AlignLeft;
        if (!leading || !mpBox->testAttribute(Qt::WA_StyleSheetTarget)) {
            if (mInsetApplied) {
                mpEdit->setTextMargins(0, 0, 0, 0);
                mInsetApplied = false;
            }
            return;
        }
        const bool rightToLeft = mpEdit->layoutDirection() == Qt::RightToLeft;
        const QRect edit = mpEdit->geometry();
        const int room = rightToLeft ? mpBox->width() - 1 - edit.right() : edit.left();
        const int inset = std::max(0, scmInputBorderWidth + scmInputPaddingHorizontal - room);
        mpEdit->setTextMargins(rightToLeft ? 0 : inset, 0, rightToLeft ? inset : 0, 0);
        mInsetApplied = true;
    }

protected:
    bool eventFilter(QObject* pWatched, QEvent* pEvent) override
    {
        switch (pEvent->type()) {
        case QEvent::Move:
        case QEvent::Resize:
        case QEvent::LayoutDirectionChange:
            inset();
            break;
        default:
            break;
        }
        return QObject::eventFilter(pWatched, pEvent);
    }

private:
    QPointer<QAbstractSpinBox> mpBox;
    QPointer<QLineEdit> mpEdit;
    bool mInsetApplied = false;
};

class HeldHeight : public QObject
{
public:
    HeldHeight(QWidget* pWidget, const int height)
    : QObject(pWidget)
    , mHeight(height)
    {
        pWidget->installEventFilter(this);
    }

    void hold(QWidget* pWidget, const int height)
    {
        mHeight = height;
        pWidget->setFixedHeight(height);
    }

protected:
    bool eventFilter(QObject* pWatched, QEvent* pEvent) override
    {
        if (pEvent->type() == QEvent::Polish || pEvent->type() == QEvent::StyleChange) {
            static_cast<QWidget*>(pWatched)->setFixedHeight(mHeight);
        }
        return QObject::eventFilter(pWatched, pEvent);
    }

private:
    int mHeight;
};

} // namespace

void fitNumberBoxes(const QList<QSpinBox*>& boxes)
{
    if (!boxes.isEmpty()) {
        new NumberBoxFit(boxes);
    }
}

void lineUpNumberBoxesWithFields(QWidget* pRoot)
{
    for (QAbstractSpinBox* pBox : pRoot->findChildren<QAbstractSpinBox*>()) {
        QLineEdit* pEdit = editFieldOf(pBox);
        if (!pEdit || pBox->property(scmFittedNumberBox).toBool()) {
            continue;
        }
        // Not findChild(), for the reason holdHeight() gives
        NumberBoxInset* pInset = nullptr;
        for (QObject* pChild : pBox->children()) {
            if ((pInset = dynamic_cast<NumberBoxInset*>(pChild))) {
                break;
            }
        }
        if (pInset) {
            pInset->inset();
        } else {
            new NumberBoxInset(pBox, pEdit);
        }
    }
}

void holdHeight(QWidget* pWidget, const int height)
{
    // Not findChild(): without Q_OBJECT of its own, a HeldHeight is any QObject to the meta-object system
    HeldHeight* pHeld = nullptr;
    for (QObject* pChild : pWidget->children()) {
        if ((pHeld = dynamic_cast<HeldHeight*>(pChild))) {
            break;
        }
    }
    if (!pHeld) {
        pHeld = new HeldHeight(pWidget, height);
    }
    // Polished first: a widget's first Polish reaches the filter before the style, which then puts a sheet's
    // min-height and max-height back over the hold
    pWidget->ensurePolished();
    pHeld->hold(pWidget, height);
}

namespace {

int fontLine(const QWidget* pWidget)
{
    // A button lays its words out on a line rounded up from the font's height, which can be a pixel more than the
    // rounded height a field's text takes
    return std::max(pWidget->fontMetrics().height(), qCeil(QFontMetricsF(pWidget->font()).height()));
}

bool heldToItsOwnHeight(const QWidget* pWidget)
{
    // Not findChild(), for the reason holdHeight() gives
    return pWidget && std::any_of(pWidget->children().cbegin(), pWidget->children().cend(), [](const QObject* pChild) {
               return dynamic_cast<const HeldHeight*>(pChild) != nullptr;
           });
}

} // namespace

int inputContentHeight(const QWidget* pWidget)
{
    int line = fontLine(pWidget);
    // A sheet can give the controls a font of their own, larger than the window's, and the input recipe holds them all
    // to one height
    for (const QWidget* pControl : pWidget->findChildren<QWidget*>()) {
        if ((qobject_cast<const QLineEdit*>(pControl) || qobject_cast<const QComboBox*>(pControl) || qobject_cast<const QAbstractSpinBox*>(pControl)) && !heldToItsOwnHeight(pControl)
            && !heldToItsOwnHeight(pControl->parentWidget())) {
            line = std::max(line, fontLine(pControl));
        }
    }
    return std::max(scmInputContentHeight, line);
}

int inputHeight(const QWidget* pWidget)
{
    return inputContentHeight(pWidget) + scmInputHeight - scmInputContentHeight;
}

namespace {

class InputHeightWatch : public QObject
{
public:
    InputHeightWatch(const QList<QWidget*>& sheetTargets, QObject* pOwner, const std::function<void()>& restyle)
    : QObject(pOwner)
    , mRestyle(restyle)
    {
        for (QWidget* pTarget : sheetTargets) {
            mTargets.append({pTarget, 0});
            pTarget->installEventFilter(this);
        }
        measure();
    }

protected:
    bool eventFilter(QObject* pWatched, QEvent* pEvent) override
    {
        const QEvent::Type type = pEvent->type();
        // A sheet that sets a font on the controls alone reaches the target as a polish or a style change, before
        // the controls under it are polished with that font
        if ((type == QEvent::FontChange || type == QEvent::StyleChange || type == QEvent::Polish) && !mQueued) {
            mQueued = true;
            // Queued: a sheet's font lands while the widget is polished, and a sheet set from in there polishes it again
            QMetaObject::invokeMethod(
                    this,
                    [this]() {
                        mQueued = false;
                        if (moved()) {
                            mRestyle();
                            measure();
                        }
                    },
                    Qt::QueuedConnection);
        }
        return QObject::eventFilter(pWatched, pEvent);
    }

private:
    struct Target
    {
        QPointer<QWidget> pWidget;
        int measured = 0;
    };

    void measure()
    {
        for (Target& target : mTargets) {
            target.measured = target.pWidget ? inputContentHeight(target.pWidget) : 0;
        }
    }

    [[nodiscard]] bool moved() const
    {
        return std::any_of(mTargets.cbegin(), mTargets.cend(), [](const Target& target) {
            return target.pWidget && inputContentHeight(target.pWidget) != target.measured;
        });
    }

    QList<Target> mTargets;
    std::function<void()> mRestyle;
    bool mQueued = false;
};

} // namespace

void restyleOnInputHeightChange(const QList<QWidget*>& sheetTargets, QObject* pOwner, const std::function<void()>& restyle)
{
    new InputHeightWatch(sheetTargets, pOwner, restyle);
}

namespace {
struct ChoiceMarkInks
{
    QColor outline;
    QColor disabledBorder;
    QColor disabledFill;
    // Empty where the cache could not be written, which leaves out the rule that would point at it
    QString tick;
    QString dash;
    QString quietTick;
    QString quietDash;
    QString dot;
    QString quietDot;
};
} // namespace

static ChoiceMarkInks choiceMarkInks(const ThemeTokens& tokens)
{
    ChoiceMarkInks inks;
    inks.outline = blend(tokens.card, tokens.text, tokens.darkPage ? scmChoiceOutlineOnDark : scmChoiceOutlineOnLight);
    inks.disabledBorder = disabledBorderColour(tokens);
    inks.disabledFill = disabledFieldColour(tokens);
    // Against the field fill it is drawn on, not the accent hairline round it
    const QColor markInk = readableOn(tokens.field, tokens.accent, tokens.text, scmQuietMinimumRatio);
    inks.tick = themedGlyphFile(qsl(":/icons/control-check.svg"), markInk, scmChoiceIndicatorSize, scmChoiceGlyphSize);
    inks.dash = themedGlyphFile(qsl(":/icons/control-minus.svg"), markInk, scmChoiceIndicatorSize, scmChoiceGlyphSize);
    inks.quietTick = themedGlyphFile(qsl(":/icons/control-check.svg"), tokens.disabledText, scmChoiceIndicatorSize, scmChoiceGlyphSize);
    inks.quietDash = themedGlyphFile(qsl(":/icons/control-minus.svg"), tokens.disabledText, scmChoiceIndicatorSize, scmChoiceGlyphSize);
    inks.dot = dotGlyphFile(markInk, scmChoiceIndicatorSize, scmChoiceDotDiameter);
    inks.quietDot = dotGlyphFile(tokens.disabledText, scmChoiceIndicatorSize, scmChoiceDotDiameter);
    return inks;
}

// An empty picture leaves its rule out
static QString choiceMarkRules(
        const QString& selector, const int radius, const QString& set, const QString& part, const QString& quietSet, const QString& quietPart, const ChoiceMarkInks& inks, const ThemeTokens& tokens)
{
    QString rules = qsl("%1 { width: %2px; height: %2px; border: %3px solid %4; border-radius: %5px; background-color: %6; }"
                        "%1:hover { border: %3px solid %7; }"
                        "%1:pressed { background-color: %8; }")
                            .arg(selector, QString::number(scmChoiceIndicatorSize), QString::number(scmInputBorderWidth), inks.outline.name(), QString::number(radius), tokens.field.name())
                            .arg(tokens.accent.name(), tokens.accentSoft);
    if (!set.isEmpty()) {
        rules += qsl("%1:checked { border: %2px solid %3; image: url(\"%4\"); }").arg(selector, QString::number(scmInputBorderWidth), tokens.accent.name(), set);
    }
    if (!part.isEmpty()) {
        rules += qsl("%1:indeterminate { border: %2px solid %3; image: url(\"%4\"); }").arg(selector, QString::number(scmInputBorderWidth), tokens.accent.name(), part);
    }
    // After :checked and :indeterminate, or they win the tie and a focused mark keeps their hairline. The negative
    // padding gives the frame's extra width back, so the mark and the picture inside it keep their size
    rules += qsl("%1:focus { border: %2px solid %3; padding: -%4px; }")
                     .arg(selector, QString::number(scmFocusBorderWidth), tokens.focus.name(), QString::number(scmFocusBorderWidth - scmInputBorderWidth));
    // Last, so it wins the specificity tie with :checked and :indeterminate
    rules += qsl("%1:disabled { border: %2px solid %3; background-color: %4; }").arg(selector, QString::number(scmInputBorderWidth), inks.disabledBorder.name(), inks.disabledFill.name());
    if (!quietSet.isEmpty()) {
        rules += qsl("%1:disabled:checked { image: url(\"%2\"); }").arg(selector, quietSet);
    }
    if (!quietPart.isEmpty()) {
        rules += qsl("%1:disabled:indeterminate { image: url(\"%2\"); }").arg(selector, quietPart);
    }
    return rules;
}

QString choiceStyleSheet(const ThemeTokens& tokens, const QString& selectorPrefix)
{
    const ChoiceMarkInks inks = choiceMarkInks(tokens);
    // Half its size, which Qt clamps to a circle
    const int dotRadius = (scmChoiceIndicatorSize + 1) / 2;
    return choiceMarkRules(scopedTo(selectorPrefix, {qsl("QCheckBox::indicator")}), scmChoiceBoxRadius, inks.tick, inks.dash, inks.quietTick, inks.quietDash, inks, tokens)
           + choiceMarkRules(scopedTo(selectorPrefix, {qsl("QRadioButton::indicator")}), dotRadius, inks.dot, QString(), inks.quietDot, QString(), inks, tokens)
           // A style measures the gap after an indicator off the one it would draw, so it is named here. border: none, or the
           // macOS style trims 11px off a check box's layout rect for its bezel and the next control covers this one's words.
           + scopedTo(selectorPrefix, {qsl("QCheckBox"), qsl("QRadioButton")})
           + qsl(" { spacing: %1px; border: none; }").arg(QString::number(scmChoiceLabelSpacing))
           // Or the platform's focus ring doubles the accent the indicator takes
           + scopedTo(selectorPrefix, {qsl("QCheckBox:focus"), qsl("QRadioButton:focus")}) + qsl(" { outline: none; }");
}

QString itemCheckMarkStyleSheet(const QString& viewSelector, const ThemeTokens& tokens)
{
    const ChoiceMarkInks inks = choiceMarkInks(tokens);
    return choiceMarkRules(viewSelector + qsl("::indicator"), scmChoiceBoxRadius, inks.tick, inks.dash, inks.quietTick, inks.quietDash, inks, tokens);
}

QString tableStyleSheet(const QString& viewSelector, const ThemeTokens& tokens)
{
    const QString hairline = QString::number(scmInputBorderWidth);
    QString rules = viewSelector
                    + qsl(" { background-color: %1; color: %2; border: %3px solid %4; border-radius: %5px; selection-background-color: %6; selection-color: %7; outline: none; }")
                              .arg(tokens.field.name(), tokens.text.name(), hairline, tokens.border.name(), QString::number(scmRadiusInput), tokens.accentSoft, tokens.accentText.name())
                    + viewSelector + qsl(" QHeaderView { background: transparent; border: none; color: %1; }").arg(tokens.mutedText.name()) + viewSelector
                    + qsl(" QHeaderView::section { background: transparent; color: %1; border: none; border-bottom: %2px solid %3; padding: %4px %5px; font-size: %6pt; }")
                              .arg(tokens.mutedText.name(),
                                   hairline,
                                   tokens.separator.name(),
                                   QString::number(scmInputPaddingVertical),
                                   QString::number(scmInputPaddingHorizontal),
                                   QString::number(typeSize(TypeStep::Caption)))
                    // A line between the headings, or a sort chevron at a column's end reads as the next one's
                    + viewSelector + qsl(" QHeaderView::section:!last { border-right: %1px solid %2; }").arg(hairline, tokens.separator.name());
    const QString upArrow = themedArrowFile(tokens.mutedText, true, scmInputArrowSize);
    const QString downArrow = themedArrowFile(tokens.mutedText, false, scmInputArrowSize);
    if (!upArrow.isEmpty() && !downArrow.isEmpty()) {
        // Inside the section's padding, with room kept for it in every section, or it stands at the section's edge
        // against the next heading
        const QString arrowPlace = qsl(" width: %1px; height: %1px; subcontrol-origin: padding; subcontrol-position: center right; position: relative; right: %2px; }")
                                           .arg(QString::number(scmInputArrowSize), QString::number(scmInputPaddingHorizontal));
        rules += viewSelector + qsl(" QHeaderView::section { padding-right: %1px; }").arg(QString::number(2 * scmInputPaddingHorizontal + scmInputArrowSize)) + viewSelector
                 + qsl(" QHeaderView::up-arrow { image: url(\"%1\");").arg(upArrow) + arrowPlace + viewSelector + qsl(" QHeaderView::down-arrow { image: url(\"%1\");").arg(downArrow) + arrowPlace;
    }
    return rules;
}

QString treeBranchStyleSheet(const QString& viewSelector, const ThemeTokens& tokens, const QColor& surface)
{
    const QString closed = themedGlyphFile(qsl(":/icons/about-chevron-right.svg"), tokens.mutedText, scmTreeBranchBoxSize, scmTreeBranchGlyphSize);
    const QString open = themedGlyphFile(qsl(":/icons/editor-chevron-down.svg"), tokens.mutedText, scmTreeBranchBoxSize, scmTreeBranchGlyphSize);
    if (closed.isEmpty() || open.isEmpty()) {
        return QString();
    }

    const QString branch = viewSelector + qsl("::branch");
    // Painted with the surface under :selected and :hover: a tree fills a chosen row's indentation with the palette
    // highlight before it draws a branch
    return branch + qsl(" { background: transparent; border-image: none; image: none; }") + branch + qsl(":selected, ") + branch + qsl(":hover { background-color: %1; }").arg(surface.name()) + branch
           + qsl(":has-children:closed { image: url(\"%1\"); }").arg(closed) + branch + qsl(":has-children:open { image: url(\"%1\"); }").arg(open);
}

static QColor buttonFaceColour(const ThemeTokens& tokens)
{
    return blend(tokens.card, tokens.text, tokens.darkPage ? scmButtonFaceLiftOnDark : scmButtonFaceLiftOnLight);
}

QString buttonStyleSheet(const ThemeTokens& tokens, const int contentHeight, const QString& selectorPrefix)
{
    const QColor face = buttonFaceColour(tokens);
    const auto scoped = [&selectorPrefix](const QStringList& selectors) {
        return scopedTo(selectorPrefix, selectors);
    };

    // A split button must stay a QToolButton, so the opted-in ones join the push button rules
    const QString menuButton = qsl("QToolButton[%1=\"true\"]").arg(QString::fromLatin1(scmProp_menuButton));

    QColor pressedSink(Qt::black);
    pressedSink.setAlphaF(scmPressedSinkStrength);

    // The focus frame's extra width comes out of the padding, so the words hold still
    const int focusExtra = scmFocusBorderWidth - scmInputBorderWidth;

    QString rules =
            scoped({qsl("QPushButton"), menuButton})
            + qsl(" { background-color: %1; color: %2; border: %3px solid %4; border-radius: %5px; padding: %6px %7px; min-height: %8px; }")
                      .arg(face.name(), tokens.text.name(), QString::number(scmInputBorderWidth), tokens.border.name(), QString::number(scmRadiusInput))
                      .arg(QString::number(scmInputPaddingVertical), QString::number(scmButtonPaddingHorizontal), QString::number(contentHeight))
            + scoped({qsl("QPushButton:hover"), menuButton + qsl(":hover")})
            + qsl(" { border: %2px solid %1; background-color: %3; }").arg(tokens.accent.name(), QString::number(scmInputBorderWidth), tokens.hoverSoft)
            + scoped({qsl("QPushButton:pressed"), menuButton + qsl(":pressed")}) + qsl(" { background-color: %1; }").arg(rgba(layered(tokens.accentWash, pressedSink)))
            + scoped({qsl("QPushButton:focus"), menuButton + qsl(":focus")})
            + qsl(" { border: %2px solid %1; padding: %3px %4px; }")
                      .arg(tokens.focus.name(), QString::number(scmFocusBorderWidth), QString::number(scmInputPaddingVertical - focusExtra), QString::number(scmButtonPaddingHorizontal - focusExtra))
            + scoped({qsl("QPushButton:disabled"), menuButton + qsl(":disabled")})
            + qsl(" { color: %1; border: %3px solid %2; background-color: transparent; }").arg(tokens.disabledText.name(), disabledBorderColour(tokens).name(), QString::number(scmInputBorderWidth));

    // Styling a button removes the platform's menu indicator, so this is claimed only once the chevron file exists
    const QString menuChevron = themedArrowFile(tokens.mutedText, false, scmInputArrowSize);
    if (!menuChevron.isEmpty()) {
        rules += scoped({qsl("QPushButton::menu-indicator")})
                 + qsl(" { image: url(\"%1\"); subcontrol-origin: padding; subcontrol-position: center right; right: %2px; width: %3px; height: %3px; }")
                           .arg(menuChevron, QString::number(scmButtonMenuIndicatorInset), QString::number(scmInputArrowSize));
        // The label is laid out across the whole contents rect, so the padding leaves the menu half its width
        rules += scoped({menuButton}) + qsl(" { padding-right: %1px; }").arg(QString::number(scmButtonPaddingHorizontal + scmInputDropDownWidth))
                 + splitButtonMenuHalfStyleSheet(scoped({menuButton}), scmRadiusInput, tokens);

        const QString accentChevron = themedArrowFile(tokens.accent, false, scmInputArrowSize);
        if (!accentChevron.isEmpty()) {
            rules += scoped({qsl("QPushButton::menu-indicator:hover"), qsl("QPushButton::menu-indicator:pressed")})
                     + qsl(" { image: url(\"%1\"); subcontrol-origin: padding; subcontrol-position: center right; right: %2px; width: %3px; height: %3px; }")
                               .arg(accentChevron, QString::number(scmButtonMenuIndicatorInset), QString::number(scmInputArrowSize));
        }
        // The chevron and the menu half are placed off the padding rectangle, which the focus frame takes in. After the
        // :hover rule above, to win the tie with it
        rules += scoped({menuButton + qsl(":focus")}) + qsl(" { padding-right: %1px; }").arg(QString::number(scmButtonPaddingHorizontal + scmInputDropDownWidth - focusExtra))
                 + scoped({qsl("QPushButton::menu-indicator:focus")}) + qsl(" { right: %1px; }").arg(QString::number(scmButtonMenuIndicatorInset - focusExtra))
                 + scoped({menuButton + qsl("::menu-button:focus")}) + qsl(" { right: -%1px; }").arg(QString::number(focusExtra));
    }

    // Last, to win the specificity tie with the resting rules; its own :hover, :pressed and :disabled follow, or the
    // shared ones would lose to its resting rule on order alone. :pressed after :hover, which still matches while held
    QColor deepenedWash = tokens.accent;
    deepenedWash.setAlphaF(scmAccentWashStrength);
    const QString primary = scoped({qsl("QPushButton[%1=\"true\"]").arg(QString::fromLatin1(scmProp_primaryButton))});
    // With the button's own padding, or the focus rule's narrower one reaches a face that keeps its hairline
    rules += primary
             + qsl(" { background-color: %1; color: %2; border: %3px solid %4; padding: %5px %6px; }")
                       .arg(tokens.accentSoft,
                            tokens.accentText.name(),
                            QString::number(scmInputBorderWidth),
                            tokens.accent.name(),
                            QString::number(scmInputPaddingVertical),
                            QString::number(scmButtonPaddingHorizontal))
             + scoped({qsl("QPushButton[%1=\"true\"]:hover").arg(QString::fromLatin1(scmProp_primaryButton))}) + qsl(" { background-color: %1; }").arg(rgba(deepenedWash))
             + scoped({qsl("QPushButton[%1=\"true\"]:pressed").arg(QString::fromLatin1(scmProp_primaryButton))})
             + qsl(" { background-color: %1; color: %2; }").arg(rgba(layered(deepenedWash, tokens.hoverWash)), primaryPressedInk(tokens).name())
             + scoped({qsl("QPushButton[%1=\"true\"]:disabled").arg(QString::fromLatin1(scmProp_primaryButton))})
             + qsl(" { color: %1; border: %3px solid %2; background-color: %4; }")
                       .arg(tokens.disabledText.name(), disabledBorderColour(tokens).name(), QString::number(scmInputBorderWidth), disabledFieldColour(tokens).name());
    return rules;
}

// QStyleSheetStyle does not answer hitTestComplexControl for CC_ToolButton, so :hover matches anywhere on the
// button; the half's wash is a step ahead of the body's to still read as its own target. Presses are routed through
// subControlRect(), which the sheet does answer.
QString splitButtonMenuHalfStyleSheet(const QString& buttonSelector, const int cornerRadius, const ThemeTokens& tokens)
{
    const QString chevron = themedArrowFile(tokens.mutedText, false, scmInputArrowSize);
    if (chevron.isEmpty()) {
        return QString();
    }

    QString rules = buttonSelector
                    + qsl("::menu-button { subcontrol-origin: padding; subcontrol-position: center right; width: %1px;"
                          " border: none; border-left: %2px solid %3; background: transparent;"
                          " border-top-right-radius: %4px; border-bottom-right-radius: %4px; }")
                              .arg(QString::number(scmInputDropDownWidth), QString::number(scmInputBorderWidth), tokens.border.name(), QString::number(cornerRadius))
                    + buttonSelector + qsl("::menu-button:hover { background-color: %1; }").arg(tokens.accentSoft) + buttonSelector
                    + qsl("::menu-button:pressed { background-color: %1; }").arg(rgba(tokens.accent, scmSplitHalfPressedWash)) + buttonSelector
                    + qsl("::menu-arrow { image: url(\"%1\"); width: %2px; height: %2px; }").arg(chevron, QString::number(scmInputArrowSize));

    const QString accentChevron = themedArrowFile(tokens.accent, false, scmInputArrowSize);
    if (!accentChevron.isEmpty()) {
        rules += buttonSelector + qsl("::menu-arrow:hover, ") + buttonSelector
                 + qsl("::menu-arrow:pressed { image: url(\"%1\"); width: %2px; height: %2px; }").arg(accentChevron, QString::number(scmInputArrowSize));
    }
    return rules;
}

QString toolBarStyleSheet(const QString& toolBarSelector, const ToolBarSeam seam, const ThemeTokens& tokens)
{
    // Styling the bar reduces the platform's handle to a pair of faint dots
    const QString gripAcross = gripGlyphFile(tokens.mutedText, false);
    const QString gripAlong = gripGlyphFile(tokens.mutedText, true);
    const QString seamEdge = seam == ToolBarSeam::Bottom ? qsl("bottom") : qsl("top");
    const qreal buttonPointSize = QApplication::font("QToolButton").pointSizeF();

    return toolBarSelector + qsl(" { background-color: %1; border: none; border-%2: 1px solid %3; spacing: 2px; padding: 4px 6px; }").arg(tokens.page.name(), seamEdge, tokens.border.name())
           + toolBarSelector
           + qsl("::separator { background-color: %1; width: 1px; margin: 5px 6px; }").arg(tokens.border.name())
           // background-image, not image: a sub-control's image is stretched to fill it
           + toolBarSelector
           + qsl("::handle { background-image: url(%1); background-repeat: no-repeat; background-position: center; width: %2px; margin: 6px 2px; }")
                     .arg(gripAcross, QString::number(scmToolBarGripExtent))
           + toolBarSelector
           + qsl("::handle:vertical { background-image: url(%1); height: %2px; margin: 2px 6px; }").arg(gripAlong, QString::number(scmToolBarGripExtent))
           // The transparent border keeps the label from stepping sideways when
           // a hovered button gains one
           + toolBarSelector
           + qsl(" QToolButton { color: %1; border: 1px solid transparent; border-radius: %2px; padding: %3px %4px; }")
                     .arg(tokens.mutedText.name(), QString::number(scmToolBarButtonRadius), QString::number(scmToolBarButtonPaddingVertical), QString::number(scmToolBarButtonPaddingHorizontal))
           // accentText, to light with the glyph's QIcon::Active ink
           + toolBarSelector + qsl(" QToolButton:hover { color: %1; background-color: %2; }").arg(tokens.accentText.name(), tokens.hoverSoft) + toolBarSelector
           + qsl(" QToolButton:pressed { background-color: %1; }").arg(tokens.accentSoft)
           // accentText, to light with the glyph's QIcon::On ink
           + toolBarSelector + qsl(" QToolButton:checked { color: %1; background-color: %2; }").arg(tokens.accentText.name(), tokens.accentSoft) + toolBarSelector
           + qsl(" QToolButton:disabled { color: %1; }").arg(tokens.disabledBarText.name())
           // Qt hides at most one more button to make room for the overflow button and tightens every gap in the row if that
           // leaves too little, so this one is kept about as narrow as the bar's own
           + toolBarSelector
           + qsl(" QToolBarExtension { padding-left: 0px; padding-right: 0px; }")
           // macOS gives the bar's own buttons a smaller font than the overflow button, and setFont() does not hold under a
           // sheet. By class, not object name: this specificity lets a profile's "QToolButton" font rule, written later, win
           + (buttonPointSize > 0 ? toolBarSelector + qsl(" QToolBarExtension { font-size: %1pt; }").arg(buttonPointSize) : QString());
}

QString disclosureButtonStyleSheet(const QString& buttonSelector, const ThemeTokens& tokens)
{
    return buttonSelector
           + qsl(" { color: %1; border: %2px solid %3; border-radius: %4px; padding: %5px %6px; background-color: %7; }")
                     .arg(tokens.mutedText.name(), QString::number(scmInputBorderWidth), tokens.border.name(), QString::number(scmRadiusInput), QString::number(scmDisclosurePaddingVertical))
                     .arg(QString::number(scmButtonPaddingHorizontal), buttonFaceColour(tokens).name())
           + buttonSelector + qsl(":hover { color: %1; background-color: %2; }").arg(tokens.accentText.name(), tokens.hoverSoft) + buttonSelector
           + qsl(":checked { color: %1; border: %2px solid %3; background-color: %4; }").arg(tokens.accentText.name(), QString::number(scmInputBorderWidth), tokens.accent.name(), tokens.accentSoft)
           // The frame's extra width comes out of the padding, so the glyph and the word hold still
           + buttonSelector
           + qsl(":focus { border: %1px solid %2; padding: %3px %4px; }")
                     .arg(QString::number(scmFocusBorderWidth),
                          tokens.focus.name(),
                          QString::number(scmDisclosurePaddingVertical - (scmFocusBorderWidth - scmInputBorderWidth)),
                          QString::number(scmButtonPaddingHorizontal - (scmFocusBorderWidth - scmInputBorderWidth)));
}

QString iconButtonStyleSheet(const QString& buttonSelector, const ThemeTokens& tokens, const int inset)
{
    return buttonSelector
           + qsl(" { border: %1px solid transparent; border-radius: %2px; background: transparent; padding: %3px; }")
                     .arg(QString::number(scmInputBorderWidth), QString::number(scmRadiusChip), QString::number(std::max(0, inset - scmInputBorderWidth)))
           + buttonSelector
           + qsl(":hover { background-color: %1; }").arg(tokens.hoverSoft)
           // The frame's extra width comes out of the padding, so the glyph holds still
           + buttonSelector
           + qsl(":focus { border: %1px solid %2; padding: %3px; }").arg(QString::number(scmFocusBorderWidth), tokens.focus.name(), QString::number(std::max(0, inset - scmFocusBorderWidth)))
           // After :hover, so a switch that is on keeps its wash under the pointer; the glyph's QIcon::On ink is accentText
           + buttonSelector + qsl(":checked { background-color: %1; }").arg(tokens.accentSoft);
}

namespace {
// A sheet-drawn entry with an icon gets no check mark (QStyleSheetStyle::renderMenuItemIcon()), so a switched-on one is
// washed behind its glyph, as a switched-on toolbar button is; the box grows by the padding round the glyph
QString menuIconWashDeclarations(const ThemeTokens& tokens)
{
    return qsl("background-color: %1; border-radius: %2px; padding: %3px;").arg(tokens.accentSoft, QString::number(scmRadiusChip), QString::number(scmMenuIconWashPadding));
}
} // namespace

// No font here: a menu is read in the font of whatever it hangs from
QString menuStyleSheet(const ThemeTokens& tokens, const QString& selectorPrefix)
{
    const auto scoped = [&selectorPrefix](const QStringList& selectors) {
        return scopedTo(selectorPrefix, selectors);
    };

    QString rules =
            scoped({qsl("QMenu")})
            + qsl(" { background-color: %1; color: %2; border: %3px solid %4; border-radius: %5px; padding: %6px; }")
                      .arg(tokens.card.name(), tokens.text.name(), QString::number(scmInputBorderWidth), tokens.border.name(), QString::number(scmRadiusInput))
                      .arg(QString::number(scmMenuSurfacePadding))
            + scoped({qsl("QMenu::item")})
            + qsl(" { background: transparent; border-radius: %1px; padding: %2px %3px %2px %4px; }")
                      .arg(QString::number(scmRadiusChip), QString::number(scmMenuItemPaddingVertical), QString::number(scmMenuItemPaddingTrailing), QString::number(scmMenuItemPaddingLeading))
            + scoped({qsl("QMenu::item:selected")}) + qsl(" { background-color: %1; color: %2; }").arg(tokens.accentSoft, tokens.accentText.name()) + scoped({qsl("QMenu::item:disabled")})
            + qsl(" { color: %1; }").arg(tokens.disabledText.name())
            // Inset like the rows rather than full width: it parts the rows either side of it, not the frame
            + scoped({qsl("QMenu::separator")})
            + qsl(" { height: 1px; background-color: %1; margin: %2px %3px; }").arg(tokens.separator.name(), QString::number(scmMenuSurfacePadding), QString::number(scmMenuItemPaddingLeading));

    // Exclusive rows would come out as boxes rather than circles; none of these menus has one
    const ChoiceMarkInks inks = choiceMarkInks(tokens);
    rules += choiceMarkRules(scoped({qsl("QMenu::indicator")}), scmChoiceBoxRadius, inks.tick, QString(), inks.quietTick, QString(), inks, tokens)
             + scoped({qsl("QMenu::indicator"), qsl("QMenu::icon")}) + qsl(" { left: %1px; }").arg(QString::number(scmMenuItemMarkInset)) + scoped({qsl("QMenu::icon:checked")})
             + qsl(" { %1 left: %2px; }").arg(menuIconWashDeclarations(tokens), QString::number(scmMenuItemMarkInset - scmMenuIconWashPadding));
    return rules;
}

namespace {
QColor menuIconOutlineInk(const ThemeTokens& tokens, const QColor& fill)
{
    return readableOn(fill, tokens.accent, lightnessLimit(fill.lightness() < 128), scmQuietMinimumRatio);
}

QString menuIconOutlineDeclarations(const ThemeTokens& tokens, const QColor& rowFill)
{
    return qsl("border: %1px solid %2;").arg(QString::number(scmInputBorderWidth), menuIconOutlineInk(tokens, rowFill).name());
}

QString chosenMenuIconOutlineRule(const ThemeTokens& tokens, const QColor& chosenRowFill)
{
    return qsl(" QMenu::icon:checked:selected { border-color: %1; }").arg(menuIconOutlineInk(tokens, chosenRowFill).name());
}
} // namespace

QString menuIconWashStyleSheet(const ThemeTokens& tokens, const QColor& rowFill, const QColor& chosenRowFill)
{
    // Every glyph takes the box's room, as a script's sheet may start the icon at the row's edge, where the row's clip
    // would cut a box moved back off. The outline is for a script's dark menu, where the wash alone is near 1.2:1
    return qsl("QMenu::icon { padding: %1px; } QMenu::icon:checked { %2 %3 padding: %4px; }")
                   .arg(QString::number(scmMenuIconWashPadding),
                        menuIconWashDeclarations(tokens),
                        menuIconOutlineDeclarations(tokens, rowFill),
                        QString::number(scmMenuIconWashPadding - scmInputBorderWidth))
           + chosenMenuIconOutlineRule(tokens, chosenRowFill);
}

QString menuIconOutlineStyleSheet(const ThemeTokens& tokens, const QColor& rowFill, const QColor& chosenRowFill)
{
    return qsl("QMenu::icon:checked { %1 }").arg(menuIconOutlineDeclarations(tokens, rowFill)) + chosenMenuIconOutlineRule(tokens, chosenRowFill);
}

QColor menuRowFill(QMenu* pMenu, const bool chosen)
{
    pMenu->ensurePolished();
    // The class's palette, as menuPaletteOf() reads it: an appearance change reaches the menu's own only once events run
    const QPalette palette = pMenu->testAttribute(Qt::WA_SetPalette) ? pMenu->palette() : QApplication::palette(pMenu);
    // Wide and tall enough that a sheet's padding, border and rounded corners leave the middle to the fill
    const QRect row(0, 0, 64, 32);
    QImage drawn(row.size(), QImage::Format_ARGB32_Premultiplied);
    drawn.fill(palette.color(pMenu->backgroundRole()));
    QPainter painter(&drawn);
    QStyleOptionMenuItem option;
    option.initFrom(pMenu);
    option.palette = palette;
    option.rect = row;
    option.menuRect = row;
    option.checkType = QStyleOptionMenuItem::NotCheckable;
    option.state = QStyle::State_None;
    pMenu->style()->drawPrimitive(QStyle::PE_PanelMenu, &option, &painter, pMenu);
    option.menuItemType = QStyleOptionMenuItem::Normal;
    option.state = QStyle::State_Enabled | (chosen ? QStyle::State_Selected : QStyle::State_None);
    pMenu->style()->drawControl(QStyle::CE_MenuItem, &option, &painter, pMenu);
    painter.end();
    return drawn.pixelColor(row.center());
}

QString tabBarStyleSheet(const QString& tabWidgetSelector, const ThemeTokens& tokens, const int paneInset, const Qt::LayoutDirection direction)
{
    // The bar is both a sub-control of the tab widget (::tab-bar) and a QTabBar descendant, so both selectors are used
    const QString bar = tabWidgetSelector + qsl(" QTabBar");
    const QString inset = QString::number(paneInset);
    const QString hairline = QString::number(scmInputBorderWidth);
    const QString gap = QString::number(scmTabGap);
    const QString trailingGap = direction == Qt::RightToLeft ? qsl("0px 0px 0px %1px").arg(gap) : qsl("0px %1px 0px 0px").arg(gap);

    QString rules =
            // The pane's top edge is the hairline, lifted onto the bar's bottom row so the chosen tab's underline covers it
            tabWidgetSelector
            + qsl("::pane { background: transparent; border: none; border-top: %1px solid %2; margin: 0px %3px %3px %3px; padding-top: %3px; top: -%1px; }").arg(hairline, tokens.border.name(), inset)
            + tabWidgetSelector
            + qsl("::tab-bar { left: %1px; }").arg(inset)
            // A rule of its own, so QStyleSheetStyle places a corner widget from the lifted pane: the application style
            // would place it from a pane of its own, which stands the widget a row clear of the hairline
            + tabWidgetSelector + qsl("::left-corner, ") + tabWidgetSelector
            + qsl("::right-corner { left: 0px; }")
            // No outline: QCommonStyle frames a focused tab's word, and the underline already says where the keyboard is
            + bar
            + qsl(" { background: transparent; border: none; outline: none; }")
            // Every state is measured at the chosen weight, as this rule's font is what QStyleSheetStyle sizes each tab by;
            // the strip's style sets the word of a tab not chosen back to the bar's own weight
            + bar
            + qsl("::tab { background: transparent; color: %1; font-weight: %2; border: none; border-bottom: %3px solid transparent;"
                  " padding: %4px 0px %5px 0px; margin: %6; }")
                      .arg(tokens.mutedText.name(), QString::number(static_cast<int>(scmTabChosenWeight)), QString::number(scmTabUnderlineWidth), QString::number(scmTabPaddingTop))
                      .arg(QString::number(scmTabUnderlineAir), trailingGap)
            + bar + qsl("::tab:hover { color: %1; }").arg(tokens.accentText.name()) + bar
            + qsl("::tab:selected { color: %1; border-bottom-color: %2; }").arg(tokens.accentText.name(), tokens.accent.name())
            // After :selected, which it would otherwise lose the tie to
            + bar
            + qsl("::tab:focus { border-bottom: %1px solid %2; padding-bottom: %3px; }")
                      .arg(QString::number(scmTabFocusUnderlineWidth), tokens.focus.name(), QString::number(scmTabPaddingBottom - scmTabFocusUnderlineWidth))
            + bar + qsl("::tab:disabled { color: %1; }").arg(tokens.disabledText.name());

    // Left out if the cache cannot be written, so the tab keeps the platform's own cross
    const QString quietCross = themedGlyphFile(qsl(":/icons/editor-clear.svg"), tokens.mutedText, scmTabCloseBoxSize, scmTabCloseGlyphSize);
    const QString litCross = themedGlyphFile(qsl(":/icons/editor-clear.svg"), tokens.accentText, scmTabCloseBoxSize, scmTabCloseGlyphSize);
    if (!quietCross.isEmpty()) {
        // Washed under the pointer as a flat toolbar button is
        rules += bar
                 + qsl("::close-button { image: url(\"%1\"); subcontrol-position: right; width: %2px; height: %2px; border-radius: %3px; }")
                           .arg(quietCross, QString::number(scmTabCloseBoxSize), QString::number(scmToolBarButtonRadius));
        if (!litCross.isEmpty()) {
            rules += bar + qsl("::close-button:hover { image: url(\"%1\"); width: %2px; height: %2px; background-color: %3; }").arg(litCross, QString::number(scmTabCloseBoxSize), tokens.hoverSoft);
            rules += bar + qsl("::close-button:pressed { background-color: %1; }").arg(tokens.accentSoft);
        }
    }
    return rules;
}

namespace {
// Qt's close button sizes itself in its constructor from PM_TabCloseIndicatorWidth, and QStyleSheetStyle never
// reads the ::close-button size for it (20px under Fusion, 14 under macOS). ChildPolished arrives before that
// resize(), so a fixed size set then holds.
class TabCloseBoxKeeper : public QObject
{
public:
    // Named rather than found by type: without Q_OBJECT - which it has no
    // signals to want - a qobject_cast for this class matches every QObject
    static constexpr char scmName[] = "uiDesignTabCloseBoxKeeper";

    // Made before the strip is readied, so it holds what the bar had for releaseTabStrip() to put back
    explicit TabCloseBoxKeeper(QTabBar* pTabBar)
    : QObject(pTabBar)
    , mPlainDrawBase(pTabBar->drawBase())
    , mPlainExpanding(pTabBar->expanding())
    {
        setObjectName(QLatin1StringView(scmName));
        if (const auto* pTabWidget = qobject_cast<const QTabWidget*>(pTabBar->parentWidget())) {
            mPlainDocumentMode = pTabWidget->documentMode();
        }
    }

    bool plainDrawBase() const { return mPlainDrawBase; }
    bool plainExpanding() const { return mPlainExpanding; }
    bool plainDocumentMode() const { return mPlainDocumentMode; }

    void keep(QAbstractButton* pButton)
    {
        pButton->setFixedSize(scmTabCloseBoxSize, scmTabCloseBoxSize);
        pButton->installEventFilter(this);
    }

    // With a ::tab box, SE_TabBarTabRightButton places the button on the tab's raw rect, which puts it in the trailing
    // gap and centres it on the whole tab rather than on the word, which stands higher for the underline below it.
    // layoutTab() applies it with move(), so each QEvent::Move puts it back; moving sends another, hence the compare.
    void placeBesideTheWord(QWidget* pButton)
    {
        auto* pTabBar = qobject_cast<QTabBar*>(parent());
        if (!pTabBar || !pButton || pButton->parentWidget() != pTabBar) {
            return;
        }
        for (int i = 0; i < pTabBar->count(); ++i) {
            for (const QTabBar::ButtonPosition side : {QTabBar::LeftSide, QTabBar::RightSide}) {
                if (pTabBar->tabButton(i, side) != pButton) {
                    continue;
                }
                const QRect tab = pTabBar->tabRect(i);
                const QRect line(tab.left(), tab.top() + scmTabPaddingTop, tab.width() - scmTabGap, tab.height() - scmTabPaddingTop - scmTabPaddingBottom);
                QRect wanted(QPoint(0, 0), pButton->size());
                if (side == QTabBar::RightSide) {
                    wanted.moveRight(line.right());
                } else {
                    wanted.moveLeft(line.left());
                }
                wanted.moveTop(line.top() + (line.height() - wanted.height()) / 2);
                wanted = QStyle::visualRect(pTabBar->layoutDirection(), tab, wanted);
                if (pButton->pos() != wanted.topLeft()) {
                    pButton->move(wanted.topLeft());
                }
                return;
            }
        }
    }

protected:
    bool eventFilter(QObject* pWatched, QEvent* pEvent) override
    {
        if (pEvent->type() == QEvent::ChildPolished) {
            QObject* pChild = static_cast<QChildEvent*>(pEvent)->child();
            auto* pButton = qobject_cast<QAbstractButton*>(pChild);
            if (pButton && !qobject_cast<QToolButton*>(pChild)) {
                keep(pButton);
            }
        } else if (pEvent->type() == QEvent::Move) {
            placeBesideTheWord(qobject_cast<QWidget*>(pWatched));
        }
        return QObject::eventFilter(pWatched, pEvent);
    }

private:
    const bool mPlainDrawBase;
    const bool mPlainExpanding;
    bool mPlainDocumentMode = false;
};

// Every call goes on to the application style of the moment, so it follows the base style the appearance swaps in.
// Under a sheet QStyleSheetStyle passes what it does not draw to the style set on a widget, for its children too.
class ApplicationStyleRelay : public QCommonStyle
{
public:
    void polish(QWidget* pWidget) override { qApp->style()->polish(pWidget); }
    void unpolish(QWidget* pWidget) override { qApp->style()->unpolish(pWidget); }

    void drawPrimitive(PrimitiveElement element, const QStyleOption* pOption, QPainter* pPainter, const QWidget* pWidget = nullptr) const override
    {
        qApp->style()->drawPrimitive(element, pOption, pPainter, pWidget);
    }

    void drawControl(ControlElement element, const QStyleOption* pOption, QPainter* pPainter, const QWidget* pWidget = nullptr) const override
    {
        qApp->style()->drawControl(element, pOption, pPainter, pWidget);
    }

    void drawComplexControl(ComplexControl control, const QStyleOptionComplex* pOption, QPainter* pPainter, const QWidget* pWidget = nullptr) const override
    {
        qApp->style()->drawComplexControl(control, pOption, pPainter, pWidget);
    }

    void drawItemText(QPainter* pPainter, const QRect& rect, int flags, const QPalette& palette, bool enabled, const QString& text, QPalette::ColorRole textRole = QPalette::NoRole) const override
    {
        qApp->style()->drawItemText(pPainter, rect, flags, palette, enabled, text, textRole);
    }

    void drawItemPixmap(QPainter* pPainter, const QRect& rect, int alignment, const QPixmap& pixmap) const override { qApp->style()->drawItemPixmap(pPainter, rect, alignment, pixmap); }

    QRect itemTextRect(const QFontMetrics& metrics, const QRect& rect, int flags, bool enabled, const QString& text) const override
    {
        return qApp->style()->itemTextRect(metrics, rect, flags, enabled, text);
    }

    QRect itemPixmapRect(const QRect& rect, int flags, const QPixmap& pixmap) const override { return qApp->style()->itemPixmapRect(rect, flags, pixmap); }

    QRect subElementRect(SubElement element, const QStyleOption* pOption, const QWidget* pWidget = nullptr) const override { return qApp->style()->subElementRect(element, pOption, pWidget); }

    QRect subControlRect(ComplexControl control, const QStyleOptionComplex* pOption, SubControl subControl, const QWidget* pWidget = nullptr) const override
    {
        return qApp->style()->subControlRect(control, pOption, subControl, pWidget);
    }

    SubControl hitTestComplexControl(ComplexControl control, const QStyleOptionComplex* pOption, const QPoint& position, const QWidget* pWidget = nullptr) const override
    {
        return qApp->style()->hitTestComplexControl(control, pOption, position, pWidget);
    }

    QSize sizeFromContents(ContentsType type, const QStyleOption* pOption, const QSize& contentsSize, const QWidget* pWidget = nullptr) const override
    {
        return qApp->style()->sizeFromContents(type, pOption, contentsSize, pWidget);
    }

    int pixelMetric(PixelMetric metric, const QStyleOption* pOption = nullptr, const QWidget* pWidget = nullptr) const override { return qApp->style()->pixelMetric(metric, pOption, pWidget); }

    int styleHint(StyleHint hint, const QStyleOption* pOption = nullptr, const QWidget* pWidget = nullptr, QStyleHintReturn* pReturnData = nullptr) const override
    {
        return qApp->style()->styleHint(hint, pOption, pWidget, pReturnData);
    }

    QPixmap standardPixmap(StandardPixmap pixmap, const QStyleOption* pOption = nullptr, const QWidget* pWidget = nullptr) const override
    {
        return qApp->style()->standardPixmap(pixmap, pOption, pWidget);
    }

    QIcon standardIcon(StandardPixmap icon, const QStyleOption* pOption = nullptr, const QWidget* pWidget = nullptr) const override { return qApp->style()->standardIcon(icon, pOption, pWidget); }

    QPixmap generatedIconPixmap(QIcon::Mode mode, const QPixmap& pixmap, const QStyleOption* pOption) const override { return qApp->style()->generatedIconPixmap(mode, pixmap, pOption); }

    int layoutSpacing(QSizePolicy::ControlType one, QSizePolicy::ControlType other, Qt::Orientation orientation, const QStyleOption* pOption, const QWidget* pWidget) const override
    {
        return qApp->style()->layoutSpacing(one, other, orientation, pOption, pWidget);
    }
};

// What QStyleSheetStyle leaves to the style under it while the strip's sheet draws the tabs: the word, the base and
// where the tabs line up. The rest goes to the application style, as it would for a bar with no style of its own.
class TabStripStyle : public ApplicationStyleRelay
{
public:
    void drawPrimitive(PrimitiveElement element, const QStyleOption* pOption, QPainter* pPainter, const QWidget* pWidget = nullptr) const override
    {
        // The platform's own base is a band behind the whole bar on macOS
        if (element == PE_FrameTabBarBase && pOption) {
            paintTabStripHairline(pPainter, pOption->rect, themeTokens());
            return;
        }
        qApp->style()->drawPrimitive(element, pOption, pPainter, pWidget);
    }

    void drawItemText(QPainter* pPainter, const QRect& rect, int flags, const QPalette& palette, bool enabled, const QString& text, QPalette::ColorRole textRole = QPalette::NoRole) const override
    {
        const bool aTabsWord = mTabWordNext && text == mTabWord;
        mTabWordNext = false;
        if (!aTabsWord) {
            qApp->style()->drawItemText(pPainter, rect, flags, palette, enabled, text, textRole);
            return;
        }
        pPainter->save();
        if (mTabWordQuiet) {
            QFont font = pPainter->font();
            font.setWeight(mQuietWeight);
            pPainter->setFont(font);
        }
        // From the leading edge: a word lighter than the box it was measured for would otherwise stand off the line
        // every other row of the window starts on
        qApp->style()->drawItemText(pPainter, rect, (flags & ~Qt::AlignHorizontal_Mask) | QStyle::visualAlignment(mTabWordDirection, Qt::AlignLeft), palette, enabled, text, textRole);
        pPainter->restore();
    }

    int pixelMetric(PixelMetric metric, const QStyleOption* pOption = nullptr, const QWidget* pWidget = nullptr) const override
    {
        if (metric == PM_TabCloseIndicatorWidth || metric == PM_TabCloseIndicatorHeight) {
            return scmTabCloseBoxSize;
        }
        return qApp->style()->pixelMetric(metric, pOption, pWidget);
    }

    int styleHint(StyleHint hint, const QStyleOption* pOption = nullptr, const QWidget* pWidget = nullptr, QStyleHintReturn* pReturnData = nullptr) const override
    {
        switch (hint) {
        // The macOS style centres the tabs, which leaves a bar as wide as its pane starting its first word mid-way
        case SH_TabBar_Alignment:
            return Qt::AlignLeft;
        // A strip short of room scrolls; a word cut short no longer says which view it is
        case SH_TabBar_ElideMode:
            return Qt::ElideNone;
        // QCommonStyle asks this of a tab right before it hands its word to drawItemText(), which is given no tab to
        // tell a chosen word from the rest by
        case SH_UnderlineShortcut:
            if (const auto* pTab = qstyleoption_cast<const QStyleOptionTab*>(pOption)) {
                mTabWordNext = true;
                mTabWord = pTab->text;
                mTabWordQuiet = !(pTab->state & State_Selected);
                mTabWordDirection = pTab->direction;
                mQuietWeight = pWidget ? pWidget->font().weight() : QFont::Normal;
            }
            break;
        default:
            break;
        }
        return qApp->style()->styleHint(hint, pOption, pWidget, pReturnData);
    }

private:
    mutable bool mTabWordNext = false;
    mutable bool mTabWordQuiet = false;
    mutable Qt::LayoutDirection mTabWordDirection = Qt::LeftToRight;
    mutable QString mTabWord;
    mutable QFont::Weight mQuietWeight = QFont::Normal;
};

// Shared by every strip and never deleted: a bar can outlive any one owner chosen for it
QStyle* tabStripStyle()
{
    static auto* spStyle = new TabStripStyle;
    return spStyle;
}

// QTabWidget's size hints are its pages and strip plus CT_TabWidget, a fixed 4px each way in the base styles, while
// its pages are laid out in SE_TabWidgetTabContents, which follows the sheet's ::pane. Here CT_TabWidget is that room.
class TabPaneStyle : public ApplicationStyleRelay
{
public:
    QSize sizeFromContents(ContentsType type, const QStyleOption* pOption, const QSize& contentsSize, const QWidget* pWidget = nullptr) const override
    {
        const auto* pFrame = qstyleoption_cast<const QStyleOptionTabWidgetFrame*>(pOption);
        // A tab widget on one of the pages reaches this through the sheet's style without having it set
        if (type != CT_TabWidget || !pFrame || !pWidget || !pWidget->testAttribute(Qt::WA_SetStyle)) {
            return ApplicationStyleRelay::sizeFromContents(type, pOption, contentsSize, pWidget);
        }
        // Measured by the style QTabWidget lays out with (the sheet's, while one reaches it) on a pane too large for any
        // side to be cut short. The same room for any contents: heightForWidth() takes it from empty contents.
        QStyleOptionTabWidgetFrame trial(*pFrame);
        trial.rect = QRect(0, 0, QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
        QSize room = trial.rect.size() - pWidget->style()->subElementRect(SE_TabWidgetTabContents, &trial, pWidget).size();
        // contentsSize holds the strip already
        switch (pFrame->shape) {
        case QTabBar::RoundedWest:
        case QTabBar::RoundedEast:
        case QTabBar::TriangularWest:
        case QTabBar::TriangularEast:
            room.rwidth() -= pFrame->tabBarSize.width();
            break;
        default:
            room.rheight() -= pFrame->tabBarSize.height();
            break;
        }
        return contentsSize + room;
    }
};

// Shared by every tab widget on the recipe and never deleted, as tabStripStyle() is
QStyle* tabPaneStyle()
{
    static auto* spStyle = new TabPaneStyle;
    return spStyle;
}

// There while the strip is readied, and only then
TabCloseBoxKeeper* keeperOf(const QTabBar* pTabBar)
{
    QObject* pFound = pTabBar->findChild<QObject*>(QLatin1StringView(TabCloseBoxKeeper::scmName), Qt::FindDirectChildrenOnly);
    return pFound ? static_cast<TabCloseBoxKeeper*>(pFound) : nullptr;
}

QList<QAbstractButton*> crossesOf(const QTabBar* pTabBar)
{
    QList<QAbstractButton*> crosses;
    for (int i = 0; i < pTabBar->count(); ++i) {
        for (const QTabBar::ButtonPosition side : {QTabBar::LeftSide, QTabBar::RightSide}) {
            auto* pCross = qobject_cast<QAbstractButton*>(pTabBar->tabButton(i, side));
            if (pCross && !qobject_cast<QToolButton*>(pCross)) {
                crosses << pCross;
            }
        }
    }
    return crosses;
}

void readyTabStrip(QTabBar* pTabBar)
{
    TabCloseBoxKeeper* pKeeper = keeperOf(pTabBar);
    if (!pKeeper) {
        pKeeper = new TabCloseBoxKeeper(pTabBar);
        // In document mode QTabWidget paints no pane, and the pane's top edge is the hairline here; setDocumentMode()
        // also sets the bar's base, so it goes first
        auto* pTabWidget = qobject_cast<QTabWidget*>(pTabBar->parentWidget());
        if (pTabWidget) {
            pTabWidget->setDocumentMode(false);
            pTabWidget->setStyle(tabPaneStyle());
        }
        // A bar of its own spans its pane and draws the hairline as its base; under a tab widget the pane draws it
        pTabBar->setDrawBase(!pTabWidget);
        // Or a bar as wide as its pane stretches its tabs across it
        pTabBar->setExpanding(false);
        pTabBar->setStyle(tabStripStyle());
        pTabBar->installEventFilter(pKeeper);
    }

    // Crosses made before the filter was installed are caught here; the StyleChange makes the bar re-lay its tabs from
    // their new size()
    bool anyCut = false;
    for (QAbstractButton* pCross : crossesOf(pTabBar)) {
        anyCut = anyCut || pCross->size() != QSize(scmTabCloseBoxSize, scmTabCloseBoxSize);
        pKeeper->keep(pCross);
        pKeeper->placeBesideTheWord(pCross);
    }
    if (anyCut) {
        QEvent styleChanged(QEvent::StyleChange);
        QApplication::sendEvent(pTabBar, &styleChanged);
    }
}

// The bar a script's sheet then draws behaves as a plain QTabBar: Qt's own measure and place for its crosses, the
// application style's metrics and hints, the base and document mode it had
void releaseTabStrip(QTabBar* pTabBar)
{
    TabCloseBoxKeeper* pKeeper = keeperOf(pTabBar);
    if (!pKeeper) {
        return;
    }
    // First: the crosses are measured below by the style they inherit from the bar
    pTabBar->setStyle(nullptr);
    if (auto* pTabWidget = qobject_cast<QTabWidget*>(pTabBar->parentWidget())) {
        // It sets the bar's base too, so it goes first
        pTabWidget->setDocumentMode(pKeeper->plainDocumentMode());
        pTabWidget->setStyle(nullptr);
    }
    pTabBar->setDrawBase(pKeeper->plainDrawBase());
    pTabBar->setExpanding(pKeeper->plainExpanding());
    // Its filters on the bar and on the crosses go with it
    delete pKeeper;
    for (QAbstractButton* pCross : crossesOf(pTabBar)) {
        pCross->setMinimumSize(0, 0);
        pCross->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
        pCross->resize(pCross->sizeHint());
    }
    QEvent styleChanged(QEvent::StyleChange);
    QApplication::sendEvent(pTabBar, &styleChanged);
}

// Qt carries a sheet into a window from every widget above it, across window edges too: a dialog made under the mapper
// takes the profile's sheet set there
bool scriptSheetReachesTheStrip(const QTabBar* pTabBar)
{
    for (const QWidget* pHolder = pTabBar->window(); pHolder; pHolder = pHolder->parentWidget()) {
        if (scriptSheetTakesTheTabs(pHolder)) {
            return true;
        }
    }
    return false;
}
} // namespace

void paintTabStripHairline(QPainter* pPainter, const QRect& base, const ThemeTokens& tokens)
{
    if (!pPainter || base.isEmpty()) {
        return;
    }
    pPainter->fillRect(QRect(base.left(), base.bottom() - scmInputBorderWidth + 1, base.width(), scmInputBorderWidth), tokens.border);
}

bool scriptSheetTakesTheTabs(const QWidget* pScriptSheetHolder)
{
    return qApp->styleSheet().contains(qsl("QTabBar")) || (pScriptSheetHolder && pScriptSheetHolder->styleSheet().contains(qsl("QTabBar")));
}

bool scriptSheetTakes(const QString& className, const QWidget* pSheetTarget)
{
    if (qApp->styleSheet().contains(className)) {
        return true;
    }
    for (const QWidget* pHolder = pSheetTarget ? pSheetTarget->parentWidget() : nullptr; pHolder; pHolder = pHolder->parentWidget()) {
        if (pHolder->styleSheet().contains(className)) {
            return true;
        }
    }
    return false;
}

bool prepareTabStrip(QTabBar* pTabBar)
{
    if (!pTabBar) {
        return false;
    }
    if (scriptSheetReachesTheStrip(pTabBar)) {
        releaseTabStrip(pTabBar);
        return false;
    }
    readyTabStrip(pTabBar);
    return true;
}

bool tabStripOutOfDate(const QTabBar* pTabBar)
{
    return pTabBar && (keeperOf(pTabBar) != nullptr) == scriptSheetReachesTheStrip(pTabBar);
}

void keepClickFocusOffControls(QWidget* pRoot)
{
    if (!pRoot) {
        return;
    }
    const auto leaveItToTheKeyboard = [](QWidget* pControl) {
        // A control asking for no focus at all is left saying so: the point
        // here is which way focus arrives, not whether it can
        if (pControl->focusPolicy() == Qt::NoFocus) {
            return;
        }
        const auto* pCard = qobject_cast<QGroupBox*>(pControl);
        if (!qobject_cast<QCheckBox*>(pControl) && !qobject_cast<QRadioButton*>(pControl) && !qobject_cast<QPushButton*>(pControl) && !(pCard && pCard->isCheckable())) {
            return;
        }
        pControl->setFocusPolicy(Qt::TabFocus);
    };
    leaveItToTheKeyboard(pRoot);
    for (QWidget* pControl : pRoot->findChildren<QWidget*>()) {
        leaveItToTheKeyboard(pControl);
    }
}

namespace {
// A popup window is filled before its rounded frame is drawn, so its square corners show unless it paints nothing.
// A stylesheet cannot clear a QFrame subclass's background, and Qt::WA_WindowPropagation hands the popup the
// field's brushes, so Window and Base are cleared; the words' ink still follows the appearance.
void namePopupSurfaceAsNothing(QWidget* pPopup)
{
    // An opaque window painted with nothing shows black where nothing composites
    if (!pPopup->testAttribute(Qt::WA_TranslucentBackground)) {
        return;
    }
    QPalette unpainted = pPopup->palette();
    unpainted.setBrush(QPalette::Window, Qt::transparent);
    unpainted.setBrush(QPalette::Base, Qt::transparent);
    pPopup->setPalette(unpainted);
}

// An appearance change re-resolves every palette after the shell has restyled, so the brushes are cleared again on
// each Show
class PopupSurfaceKeeper : public QObject
{
public:
    // Named rather than found by type: without Q_OBJECT - which it has no
    // signals to want - a qobject_cast for this class matches every QObject
    static constexpr char scmName[] = "uiDesignPopupSurfaceKeeper";

    explicit PopupSurfaceKeeper(QObject* pParent)
    : QObject(pParent)
    {
        setObjectName(QLatin1StringView(scmName));
    }

protected:
    bool eventFilter(QObject* pWatched, QEvent* pEvent) override
    {
        if (pEvent->type() == QEvent::Show) {
            if (auto* pPopup = qobject_cast<QWidget*>(pWatched)) {
                namePopupSurfaceAsNothing(pPopup);
            }
        }
        return QObject::eventFilter(pWatched, pEvent);
    }
};

// Qt sizes a list dropped as menu items with the box's top padding as PM_MenuVMargin, which the focus frame thins, but its
// updateTopBottomMargin() reads it when the popup is built or restyled, never on a focus change: a list dropped with the
// focus would lose a row to a scroller
void matchPopupMarginsToTheBox(QWidget* pPopup)
{
    // An open popup has moved the focus off the box, and keeps the margins it was sized with
    if (!pPopup->isVisible()) {
        QEvent styleChange(QEvent::StyleChange);
        QCoreApplication::sendEvent(pPopup, &styleChange);
    }
}

class PopupMarginKeeper : public QObject
{
public:
    static constexpr char scmName[] = "uiDesignPopupMarginKeeper";

    PopupMarginKeeper(QComboBox* pComboBox, QWidget* pPopup)
    : QObject(pComboBox)
    , mpPopup(pPopup)
    {
        setObjectName(QLatin1StringView(scmName));
        pComboBox->installEventFilter(this);
        pPopup->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject* pWatched, QEvent* pEvent) override
    {
        switch (pEvent->type()) {
        case QEvent::FocusIn:
        case QEvent::FocusOut:
        // The popup's: closing hands the box its focus back while the popup still counts as visible
        case QEvent::Hide:
            if (mpPopup) {
                matchPopupMarginsToTheBox(mpPopup);
            }
            break;
        default:
            break;
        }
        return QObject::eventFilter(pWatched, pEvent);
    }

private:
    // ~QComboBox deletes the popup before ~QWidget's clearFocus() sends a FocusOut
    QPointer<QWidget> mpPopup;
};
} // namespace

bool seeThroughWindowsShow()
{
#if defined(MUDLET_HAS_XCB) && QT_CONFIG(xcb)
    const auto* pX11 = qGuiApp ? qGuiApp->nativeInterface<QNativeInterface::QX11Application>() : nullptr;
    xcb_connection_t* pConnection = pX11 ? pX11->connection() : nullptr;
    if (!pConnection) {
        return true;
    }
    // A compositing manager owns the _NET_WM_CM_S<screen> selection of each screen it composites
    const int screens = xcb_setup_roots_length(xcb_get_setup(pConnection));
    for (int screen = 0; screen < screens; ++screen) {
        const QByteArray name = QByteArrayLiteral("_NET_WM_CM_S") + QByteArray::number(screen);
        xcb_intern_atom_reply_t* pAtom = xcb_intern_atom_reply(pConnection, xcb_intern_atom(pConnection, 0, static_cast<uint16_t>(name.size()), name.constData()), nullptr);
        if (!pAtom) {
            continue;
        }
        xcb_get_selection_owner_reply_t* pOwner = xcb_get_selection_owner_reply(pConnection, xcb_get_selection_owner(pConnection, pAtom->atom), nullptr);
        std::free(pAtom);
        const bool composited = pOwner && pOwner->owner != XCB_NONE;
        std::free(pOwner);
        if (composited) {
            return true;
        }
    }
    return false;
#else
    return true;
#endif
}

void letPopupsTakeTheFieldsCorner(QWidget* pRoot)
{
    if (!pRoot) {
        return;
    }
    const bool seeThrough = seeThroughWindowsShow();
    const auto openTheCorner = [seeThrough](QComboBox* pComboBox) {
        // view() makes the container on the first call, which is what lets this
        // run before the box has ever been dropped down
        QAbstractItemView* pList = pComboBox->view();
        if (!pList) {
            return;
        }
        // The container window, not the list: the platform makes its surface for the window
        QWidget* pPopup = pList->window();
        if (!pPopup || pPopup == pComboBox->window()) {
            return;
        }
        pPopup->setAttribute(Qt::WA_TranslucentBackground, seeThrough);
        namePopupSurfaceAsNothing(pPopup);
        if (!pPopup->findChild<QObject*>(QLatin1StringView(PopupSurfaceKeeper::scmName), Qt::FindDirectChildrenOnly)) {
            pPopup->installEventFilter(new PopupSurfaceKeeper(pPopup));
        }
        if (!pComboBox->findChild<QObject*>(QLatin1StringView(PopupMarginKeeper::scmName), Qt::FindDirectChildrenOnly)) {
            new PopupMarginKeeper(pComboBox, pPopup);
        }
        // The box may hold the focus already, with no focus change to come before it drops
        matchPopupMarginsToTheBox(pPopup);
    };
    const auto openTheMenusCorner = [seeThrough](QMenu* pMenu) {
        pMenu->setAttribute(Qt::WA_TranslucentBackground, seeThrough);
        namePopupSurfaceAsNothing(pMenu);
        if (!pMenu->findChild<QObject*>(QLatin1StringView(PopupSurfaceKeeper::scmName), Qt::FindDirectChildrenOnly)) {
            pMenu->installEventFilter(new PopupSurfaceKeeper(pMenu));
        }
    };
    if (auto* pComboBox = qobject_cast<QComboBox*>(pRoot)) {
        openTheCorner(pComboBox);
    }
    for (QComboBox* pComboBox : pRoot->findChildren<QComboBox*>()) {
        openTheCorner(pComboBox);
    }
    if (auto* pMenu = qobject_cast<QMenu*>(pRoot)) {
        openTheMenusCorner(pMenu);
    }
    for (QMenu* pMenu : pRoot->findChildren<QMenu*>()) {
        openTheMenusCorner(pMenu);
    }
}

QPixmap glyphPixmap(const QString& file)
{
    const QString key = qsl("uiDesign-glyph-%1-%2").arg(file, QString::number(scmGlyphStrokeWidth));
    QPixmap glyph;
    if (QPixmapCache::find(key, &glyph)) {
        return glyph;
    }

    if (!file.endsWith(QLatin1StringView(".svg"), Qt::CaseInsensitive)) {
        glyph = QPixmap(file);
        QPixmapCache::insert(key, glyph);
        return glyph;
    }

    QFile source(file);
    if (!source.open(QIODevice::ReadOnly)) {
        return glyph;
    }
    QByteArray svg = source.readAll();
    // Lucide writes the weight into every file as stroke-width="2"; swapping it
    // here is what makes the weight a token instead of a property of the asset
    svg.replace(QByteArrayLiteral(R"(stroke-width="2")"), QByteArrayLiteral(R"(stroke-width=")") + QByteArray::number(scmGlyphStrokeWidth) + '"');

    QSvgRenderer renderer(svg);
    if (!renderer.isValid()) {
        return glyph;
    }
    glyph = QPixmap(scmGlyphRasterSize, scmGlyphRasterSize);
    glyph.fill(Qt::transparent);
    QPainter painter(&glyph);
    painter.setRenderHint(QPainter::Antialiasing);
    renderer.render(&painter);
    painter.end();

    QPixmapCache::insert(key, glyph);
    return glyph;
}

QPixmap glyphFillPixmap(const QString& file)
{
    if (!file.endsWith(QLatin1StringView(".svg"), Qt::CaseInsensitive)) {
        return QPixmap();
    }
    const QString key = qsl("uiDesign-glyph-fill-%1").arg(file);
    QPixmap fill;
    if (QPixmapCache::find(key, &fill)) {
        return fill;
    }

    QString shapeFile = file;
    shapeFile.insert(shapeFile.size() - 4, qsl("-fill"));
    QFile source(QFile::exists(shapeFile) ? shapeFile : file);
    if (!source.open(QIODevice::ReadOnly)) {
        return fill;
    }
    QByteArray svg = source.readAll();
    // Lucide sets both on the root element and nowhere else, so these two swaps turn every line into its shape
    svg.replace(QByteArrayLiteral(R"(fill="none")"), QByteArrayLiteral(R"(fill="black")"));
    svg.replace(QByteArrayLiteral(R"(stroke="currentColor")"), QByteArrayLiteral(R"(stroke="none")"));

    QSvgRenderer renderer(svg);
    if (!renderer.isValid()) {
        return fill;
    }
    fill = QPixmap(scmGlyphRasterSize, scmGlyphRasterSize);
    fill.fill(Qt::transparent);
    QPainter painter(&fill);
    painter.setRenderHint(QPainter::Antialiasing);
    renderer.render(&painter);
    painter.end();

    QPixmapCache::insert(key, fill);
    return fill;
}

QColor identityInk(const IdentityColour& identity, const ThemeTokens& tokens)
{
    if (identity.hue < 0.0) {
        return tokens.mutedText;
    }
    const QColor wanted = QColor::fromHslF(identity.hue, identity.saturation, identity.lightness);
    // The card second: a split button's menu is drawn on it, and walking only ever moves away from both
    return readableOn(tokens.card, readableOn(tokens.page, wanted, tokens.mutedText, scmQuietMinimumRatio), tokens.mutedText, scmQuietMinimumRatio);
}

QColor identityFill(const IdentityColour& identity, const ThemeTokens& tokens)
{
    QColor fill = QColor::fromHslF(identity.hue, identity.saturation, identity.lightness);
    fill.setAlphaF(tokens.darkPage ? scmIdentityFillOnDark : scmIdentityFillOnLight);
    return fill;
}

QPixmap tintedGlyph(const QPixmap& source, const QColor& color)
{
    QPixmap glyph = source;
    QPainter painter(&glyph);
    painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
    painter.fillRect(glyph.rect(), color);
    painter.end();
    return glyph;
}

// Black and white squares four pixels on a side. The picture's own squares are
// three times as tall as they are wide, as it was drawn to be squeezed into a
// 3:1 icon, so it is squeezed by the same amount here.
QPixmap checkerboardTile(const qreal devicePixelRatio)
{
    QPixmap tile = QPixmap(qsl(":/icons/black_white_transparent_check_1x3_ratio.png")).scaled(QSize(48, 16) * devicePixelRatio, Qt::IgnoreAspectRatio, Qt::FastTransformation);
    tile.setDevicePixelRatio(devicePixelRatio);
    return tile;
}

namespace {
QIcon tintedIconDisabledIn(const QString& glyphOff, const QString& glyphOn, const ThemeTokens& tokens, const QColor& disabledInk)
{
    const QPixmap sourceOff = glyphPixmap(glyphOff);
    const QPixmap sourceOn = glyphOn == glyphOff ? sourceOff : glyphPixmap(glyphOn);

    QIcon icon;
    icon.addPixmap(tintedGlyph(sourceOff, tokens.mutedText), QIcon::Normal, QIcon::Off);
    const QPixmap accentOff = tintedGlyph(sourceOff, tokens.accentText);
    icon.addPixmap(accentOff, QIcon::Active, QIcon::Off);
    icon.addPixmap(accentOff, QIcon::Selected, QIcon::Off);
    const QPixmap accentOn = glyphOn == glyphOff ? accentOff : tintedGlyph(sourceOn, tokens.accentText);
    icon.addPixmap(accentOn, QIcon::Normal, QIcon::On);
    icon.addPixmap(accentOn, QIcon::Active, QIcon::On);
    icon.addPixmap(accentOn, QIcon::Selected, QIcon::On);
    const QPixmap disabledOff = tintedGlyph(sourceOff, disabledInk);
    icon.addPixmap(disabledOff, QIcon::Disabled, QIcon::Off);
    icon.addPixmap(glyphOn == glyphOff ? disabledOff : tintedGlyph(sourceOn, disabledInk), QIcon::Disabled, QIcon::On);
    return icon;
}

void restyleGlyphsDisabledIn(const QList<ActionGlyph>& glyphs, const ThemeTokens& tokens, const QColor& disabledInk)
{
    for (const ActionGlyph& glyph : glyphs) {
        if (glyph.pAction) {
            glyph.pAction->setIcon(tintedIconDisabledIn(glyph.glyphOff, glyph.glyphOn.isEmpty() ? glyph.glyphOff : glyph.glyphOn, tokens, disabledInk));
        }
    }
}

} // namespace

void addPaintDots(QPixmap& glyph, const QString& file, const ThemeTokens& tokens)
{
    QString dotsFile = file;
    dotsFile.insert(dotsFile.size() - 4, qsl("-dots"));
    QFile source(dotsFile);
    if (!source.exists() || !source.open(QIODevice::ReadOnly)) {
        return;
    }
    QSvgRenderer renderer(source.readAll());
    if (!renderer.isValid()) {
        return;
    }
    const qreal scale = static_cast<qreal>(glyph.width()) / renderer.viewBoxF().width();
    QPainter painter(&glyph);
    for (int dot = 0; dot < static_cast<int>(std::size(scmIdentityPaintDots)); ++dot) {
        const QString id = qsl("dot-%1").arg(dot);
        if (!renderer.elementExists(id)) {
            continue;
        }
        QPixmap shape(glyph.size());
        shape.fill(Qt::transparent);
        {
            QPainter shapePainter(&shape);
            shapePainter.setRenderHint(QPainter::Antialiasing);
            const QRectF bounds = renderer.boundsOnElement(id);
            renderer.render(&shapePainter, id, QRectF(bounds.topLeft() * scale, bounds.size() * scale));
        }
        painter.drawPixmap(0, 0, tintedGlyph(shape, identityInk(scmIdentityPaintDots[dot], tokens)));
    }
}

QPixmap identityGlyph(const QString& file, const IdentityColour& identity, const ThemeTokens& tokens)
{
    QPixmap glyph = tintedGlyph(glyphPixmap(file), identityInk(identity, tokens));
    const QPixmap fill = identity.filled ? glyphFillPixmap(file) : QPixmap();
    if (!fill.isNull()) {
        QPixmap washed = tintedGlyph(fill, identityFill(identity, tokens));
        QPainter painter(&washed);
        painter.drawPixmap(0, 0, glyph);
        painter.end();
        glyph = washed;
    }
    addPaintDots(glyph, file, tokens);
    return glyph;
}

QIcon identityIcon(const QString& glyphOff, const QString& glyphOn, const IdentityColour& identity, const ThemeTokens& tokens, const QColor& disabledInk)
{
    const QPixmap colouredOff = identityGlyph(glyphOff, identity, tokens);
    const QPixmap colouredOn = glyphOn == glyphOff ? colouredOff : identityGlyph(glyphOn, identity, tokens);
    QIcon icon;
    for (const QIcon::Mode mode : {QIcon::Normal, QIcon::Active, QIcon::Selected}) {
        icon.addPixmap(colouredOff, mode, QIcon::Off);
        icon.addPixmap(colouredOn, mode, QIcon::On);
    }
    const QPixmap disabledOff = tintedGlyph(glyphPixmap(glyphOff), disabledInk);
    icon.addPixmap(disabledOff, QIcon::Disabled, QIcon::Off);
    icon.addPixmap(glyphOn == glyphOff ? disabledOff : tintedGlyph(glyphPixmap(glyphOn), disabledInk), QIcon::Disabled, QIcon::On);
    return icon;
}

QIcon tintedIcon(const QString& glyphOff, const QString& glyphOn, const ThemeTokens& tokens)
{
    return tintedIconDisabledIn(glyphOff, glyphOn, tokens, tokens.disabledText);
}

QIcon tintedIcon(const QString& glyph, const ThemeTokens& tokens)
{
    return tintedIcon(glyph, glyph, tokens);
}

void restyleActionGlyphs(const QList<ActionGlyph>& glyphs, const ThemeTokens& tokens)
{
    restyleGlyphsDisabledIn(glyphs, tokens, tokens.disabledText);
}

namespace {
QIcon identityOrTintedIcon(const ActionGlyph& glyph, const ThemeTokens& tokens, const bool coloured, const QColor& disabledInk)
{
    const QString glyphOn = glyph.glyphOn.isEmpty() ? glyph.glyphOff : glyph.glyphOn;
    return coloured && glyph.identity.hue >= 0.0 ? identityIcon(glyph.glyphOff, glyphOn, glyph.identity, tokens, disabledInk) : tintedIconDisabledIn(glyph.glyphOff, glyphOn, tokens, disabledInk);
}
} // namespace

void restyleToolBarGlyphs(const QList<ActionGlyph>& glyphs, const ThemeTokens& tokens, const bool coloured)
{
    for (const ActionGlyph& glyph : glyphs) {
        if (glyph.pAction) {
            glyph.pAction->setIcon(identityOrTintedIcon(glyph, tokens, coloured, tokens.disabledBarText));
        }
    }
}

namespace {
const QMenu* menuHolding(const QAction* pAction)
{
    for (QObject* pObject : pAction->associatedObjects()) {
        if (const auto* pMenu = qobject_cast<const QMenu*>(pObject)) {
            return pMenu;
        }
    }
    return nullptr;
}

// A menu is drawn in its palette(), which an appearance change reaches only once events run, so unless one was set on
// the menu itself this is the class's it resolves from, which a platform theme may set apart (Windows)
QPalette menuPaletteOf(const QAction* pAction)
{
    if (const QMenu* pMenu = menuHolding(pAction)) {
        return pMenu->testAttribute(Qt::WA_SetPalette) ? pMenu->palette() : QApplication::palette(pMenu);
    }
    return QApplication::palette("QMenu");
}

int menuIconSizeOf(const QAction* pAction)
{
    const QMenu* pMenu = menuHolding(pAction);
    const QStyle* pStyle = pMenu ? pMenu->style() : QApplication::style();
    // With the menu's font, which Fusion sizes the drawn icon by: without it the metric is 16 offscreen on macOS, drawn at 21
    QStyleOption option;
    if (pMenu) {
        option.initFrom(pMenu);
    }
    return qMax(1, pStyle->pixelMetric(QStyle::PM_SmallIconSize, pMenu ? &option : nullptr, pMenu));
}

// A base style draws a switched-on entry's icon in place of its tick, so the picture carries the mark; MudletProxyStyle
// keeps the sunken box Fusion and the Windows styles draw from behind it (scmProp_outlinedMenuGlyph). Same size as the
// glyph, as a style scales whatever it is given down to its icon size, glyph and all
QPixmap outlinedGlyph(const QPixmap& glyph, const QColor& outline, const QColor& wash, const int iconSize)
{
    const qreal pictureToMenu = static_cast<qreal>(glyph.width()) / iconSize;
    // In whole pixels of the picture, or the one only partly covered is averaged into the menu pixel the outline lands on
    const qreal outlineWidth = std::ceil(scmInputBorderWidth * pictureToMenu);
    const qreal inset = outlineWidth / 2.0;
    const qreal radius = scmRadiusChip * pictureToMenu - inset;

    QPixmap outlined(glyph.size());
    outlined.fill(Qt::transparent);
    QPainter painter(&outlined);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(outline, outlineWidth));
    painter.setBrush(wash.isValid() ? QBrush(wash) : QBrush(Qt::NoBrush));
    painter.drawRoundedRect(QRectF(outlined.rect()).adjusted(inset, inset, -inset, -inset), radius, radius);
    painter.drawPixmap(0, 0, glyphInsideOutline(glyph));
    painter.end();
    return outlined;
}

struct MenuGlyphRecipe
{
    QString glyphOff;
    QString glyphOn;
    IdentityColour identity;
    ThemeTokens tokens;
    bool coloured = false;
    MenuDrawnBy drawnBy = MenuDrawnBy::BaseStyle;
    bool outlined = false;
    QColor chosenRowInk;
    int iconSize = 1;
};

// Composed whole when a size is first asked for, then kept at that size alone: a whole picture for every mode and state
// is 64KB, over 12MB across the menu bar
class MenuGlyphEngine : public QIconEngine
{
public:
    explicit MenuGlyphEngine(MenuGlyphRecipe recipe)
    : mRecipe(std::move(recipe))
    {
    }

    QIconEngine* clone() const override { return new MenuGlyphEngine(mRecipe); }
    QString key() const override { return qsl("MenuGlyphEngine"); }

    QPixmap pixmap(const QSize& size, const QIcon::Mode mode, const QIcon::State state) override
    {
        // Never above the whole picture, as a pixmap engine does not scale one up
        const int side = qMin(qMin(size.width(), size.height()), scmGlyphRasterSize);
        if (side <= 0) {
            return QPixmap();
        }
        const quint64 key = (static_cast<quint64>(side) << 8) | (static_cast<quint64>(mode) << 1) | static_cast<quint64>(state);
        if (const auto drawn = mDrawn.constFind(key); drawn != mDrawn.cend()) {
            return drawn.value();
        }
        QPixmap picture = composed(mode, state);
        if (picture.width() != side) {
            picture = picture.scaled(side, side, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        }
        // Each screen's pixel ratio and each mode and state: a few at most, unless something asks for every size
        if (mDrawn.size() >= scmMostDrawnSizes) {
            mDrawn.clear();
        }
        mDrawn.insert(key, picture);
        return picture;
    }

    void paint(QPainter* painter, const QRect& rect, const QIcon::Mode mode, const QIcon::State state) override
    {
        const qreal ratio = painter->device() ? painter->device()->devicePixelRatio() : 1.0;
        QPixmap picture = pixmap(rect.size() * ratio, mode, state);
        picture.setDevicePixelRatio(ratio);
        painter->drawPixmap(rect, picture);
    }

private:
    static constexpr qsizetype scmMostDrawnSizes = 16;

    QPixmap composed(const QIcon::Mode mode, const QIcon::State state) const
    {
        const MenuGlyphRecipe& recipe = mRecipe;
        const ThemeTokens& tokens = recipe.tokens;
        const QString& file = state == QIcon::On ? recipe.glyphOn : recipe.glyphOff;
        const bool outlined = recipe.outlined && state == QIcon::On;
        if (mode == QIcon::Disabled) {
            const QPixmap glyph = tintedGlyph(glyphPixmap(file), tokens.disabledText);
            return outlined ? outlinedGlyph(glyph, tokens.disabledText, QColor(), recipe.iconSize) : glyph;
        }
        // A base style fills the row under the pointer with Highlight and writes its words in HighlightedText; it asks
        // the icon for Active (Fusion, the Windows styles) or Selected (Breeze, while the row is pressed)
        if (mode != QIcon::Normal && recipe.drawnBy != MenuDrawnBy::ScriptSheet) {
            const QPixmap glyph = tintedGlyph(glyphPixmap(file), recipe.chosenRowInk);
            return outlined ? outlinedGlyph(glyph, recipe.chosenRowInk, QColor(), recipe.iconSize) : glyph;
        }
        QPixmap glyph;
        if (recipe.coloured && recipe.identity.hue >= 0.0) {
            glyph = identityGlyph(file, recipe.identity, tokens);
        } else {
            glyph = tintedGlyph(glyphPixmap(file), state == QIcon::On ? tokens.accentText : tokens.mutedText);
        }
        return outlined ? outlinedGlyph(glyph, tokens.accent, tokens.accentWash, recipe.iconSize) : glyph;
    }

    MenuGlyphRecipe mRecipe;
    QHash<quint64, QPixmap> mDrawn;
};
} // namespace

QPixmap glyphInsideOutline(const QPixmap& glyph)
{
    const QSize inner = glyph.size() * scmOutlinedGlyphScale;
    QPixmap inside(glyph.size());
    inside.fill(Qt::transparent);
    QPainter painter(&inside);
    painter.drawPixmap((glyph.width() - inner.width()) / 2, (glyph.height() - inner.height()) / 2, glyph.scaled(inner, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
    painter.end();
    return inside;
}

void restyleMenuGlyphs(const QList<ActionGlyph>& glyphs, const ThemeTokens& tokens, const bool coloured, const MenuDrawnBy drawnBy)
{
    for (const ActionGlyph& glyph : glyphs) {
        if (!glyph.pAction) {
            continue;
        }
        MenuGlyphRecipe recipe;
        recipe.glyphOff = glyph.glyphOff;
        recipe.glyphOn = glyph.glyphOn.isEmpty() ? glyph.glyphOff : glyph.glyphOn;
        recipe.identity = glyph.identity;
        recipe.tokens = tokens;
        recipe.coloured = coloured;
        recipe.drawnBy = drawnBy;
        recipe.outlined = drawnBy == MenuDrawnBy::BaseStyle && glyph.pAction->isCheckable();
        recipe.iconSize = menuIconSizeOf(glyph.pAction);
        if (drawnBy != MenuDrawnBy::ScriptSheet) {
            const QPalette palette = menuPaletteOf(glyph.pAction);
            const QColor highlightedText = palette.color(QPalette::HighlightedText);
            recipe.chosenRowInk = readableOn(palette.color(QPalette::Highlight), highlightedText, highlightedText, scmQuietMinimumRatio);
        }
        glyph.pAction->setProperty(scmProp_outlinedMenuGlyph, recipe.outlined);
        glyph.pAction->setIcon(QIcon(new MenuGlyphEngine(std::move(recipe))));
    }
}

QString noticeStyleSheet(const QString& frameSelector, const ThemeTokens& tokens)
{
    return qsl("%1 { background-color: %2; border: 1px solid %3; border-radius: %5px; }"
               "%1 QLabel { background: transparent; color: %4; }")
            .arg(frameSelector, tokens.accentSoft, tokens.accent.name(), tokens.mutedText.name(), QString::number(scmRadiusPanel));
}

QPixmap noticeGlyph(const NoticeKind kind, const ThemeTokens& tokens, const qreal devicePixelRatio)
{
    // Line glyphs, not the .ui files' bitmaps: tinting keeps only the alpha channel, and theirs is a solid disc or
    // triangle
    QString glyphFile;
    QColor glyphColour;
    switch (kind) {
    case NoticeKind::Warning:
        glyphFile = qsl(":/icons/editor-notice-warning.svg");
        glyphColour = stateColor(scmStateHue_warning, tokens.darkPage);
        break;
    case NoticeKind::Error:
        glyphFile = qsl(":/icons/editor-notice-error.svg");
        glyphColour = errorInk(tokens);
        break;
    case NoticeKind::Information:
        glyphFile = qsl(":/icons/editor-notice-info.svg");
        glyphColour = tokens.accentText;
        break;
    }

    QPixmap glyph = tintedGlyph(glyphPixmap(glyphFile), glyphColour).scaled(QSize(scmNoticeGlyphSize, scmNoticeGlyphSize) * devicePixelRatio, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    glyph.setDevicePixelRatio(devicePixelRatio);
    return glyph;
}

void applyNoticeGlyph(QLabel* pLabel, const NoticeKind kind, const ThemeTokens& tokens)
{
    if (!pLabel) {
        return;
    }
    pLabel->setPixmap(noticeGlyph(kind, tokens, pLabel->devicePixelRatioF()));
    pLabel->setMargin(0);
    pLabel->setFixedSize(scmNoticeGlyphSize, scmNoticeGlyphSize);
}

QString cardStyleSheet(const CardMetrics& metrics, const ThemeTokens& tokens)
{
    const QString cardProperty = QLatin1StringView(metrics.cardProperty);
    const QString padding = QString::number(metrics.padding);
    QString rules =
            qsl("QGroupBox[%1=\"true\"] { background-color: %2; border: 1px solid %3; border-radius: %4px;"
                " padding: %5px %6px %6px %6px; font-weight: bold; }"
                "QGroupBox[%1=\"true\"]::title { subcontrol-origin: padding; subcontrol-position: top left;"
                " left: %6px; top: %6px; padding: 0px; }"
                "QGroupBox[%1=\"true\"] > * { font-weight: normal; }")
                    .arg(cardProperty, tokens.card.name(), tokens.border.name(), QString::number(scmRadiusPanel), QString::number(metrics.padding + metrics.titleHeight + scmCardTitleGap), padding);
    if (metrics.plainProperty) {
        rules += qsl("QGroupBox[%1=\"true\"] { padding-top: %2px; }").arg(QLatin1StringView(metrics.plainProperty), padding);
    }
    if (metrics.flattenNestedGroupBoxes) {
        rules += qsl("QGroupBox[%1=\"true\"] QGroupBox { border: none; background: transparent; margin-top: 20px; padding: 0px 0px 0px 8px; font-weight: bold; }"
                     "QGroupBox[%1=\"true\"] QGroupBox::title { subcontrol-origin: margin; subcontrol-position: top left; left: 0px; padding: 0px; }")
                         .arg(cardProperty);
    }
    return rules;
}

QString cardIndicatorStyleSheet(const char* cardProperty, const ThemeTokens& tokens)
{
    const ChoiceMarkInks inks = choiceMarkInks(tokens);
    return choiceMarkRules(qsl("QGroupBox[%1=\"true\"]::indicator").arg(QLatin1StringView(cardProperty)), scmChoiceBoxRadius, inks.tick, inks.dash, inks.quietTick, inks.quietDash, inks, tokens);
}

static QRect measuredCardTitleRect(QWidget* pShell, const QString& indicatorRules, const char* cardProperty, const bool checkable)
{
    // Beside the shell, not in it: the shell's sheet is the one being built, and from the second restyle on it still
    // holds the last card rules, which would be measured too
    QGroupBox box(pShell->parentWidget());
    box.setProperty(cardProperty, true);
    box.setCheckable(checkable);
    // Never shown, but a box with no title has no label to place
    box.setTitle(qsl("Aa"));
    // Bold, as the title's line height is measured
    box.setStyleSheet(indicatorRules + qsl("QGroupBox[%1=\"true\"] { font-weight: bold; }").arg(QString::fromLatin1(cardProperty)));
    QStyleOptionGroupBox option;
    option.initFrom(&box);
    option.subControls = QStyle::SC_GroupBoxFrame | QStyle::SC_GroupBoxLabel;
    if (checkable) {
        option.subControls |= QStyle::SC_GroupBoxCheckBox;
        option.state |= QStyle::State_On;
    }
    option.text = box.title();
    option.textAlignment = Qt::AlignLeft;
    option.lineWidth = 0;
    option.midLineWidth = 0;
    return box.style()->subControlRect(QStyle::CC_GroupBox, &option, QStyle::SC_GroupBoxLabel, &box);
}

int measuredCardTitleHeight(QWidget* pShell, const QString& indicatorRules, const char* cardProperty)
{
    // A checkable title is as tall as its indicator when the type is smaller than the box
    return qMax(measuredCardTitleRect(pShell, indicatorRules, cardProperty, true).height(), measuredCardTitleRect(pShell, indicatorRules, cardProperty, false).height());
}

QString inlineGlyph(const QPixmap& glyph)
{
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    glyph.save(&buffer, "PNG");
    return qsl(R"(<img src="data:image/png;base64,%1" width="18" height="18">)").arg(QString::fromLatin1(png.toBase64()));
}

QString withLinkColour(const QString& richText, const QColor& colour)
{
    // Every anchor this is asked about is written "<a href=", so a plain
    // replace reaches all of them without parsing the document
    return QString(richText).replace(qsl("<a "), qsl("<a style=\"color: %1\" ").arg(colour.name()));
}

QFont fixedPitchFont(const QFont& base, const qreal scale)
{
    QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    // A platform with no theme of its own, as offscreen on Windows, answers with its proportional default. The bundled
    // face where the fonts folder registered it, or else any fixed-pitch family there is: registering one here would
    // change the font database under any font picker open at the time.
    if (!QFontInfo(font).fixedPitch()) {
        static const QString fixedFamily = []() {
            if (const QString bundled = qsl("Bitstream Vera Sans Mono"); QFontDatabase::hasFamily(bundled)) {
                return bundled;
            }
            const QStringList families = QFontDatabase::families();
            const auto found = std::find_if(families.cbegin(), families.cend(), [](const QString& family) {
                return QFontDatabase::isFixedPitch(family);
            });
            return found == families.cend() ? QString() : *found;
        }();
        font = QFont(fixedFamily);
        font.setStyleHint(QFont::TypeWriter);
    }
    if (base.pointSizeF() > 0.0) {
        font.setPointSizeF(base.pointSizeF() * scale);
    } else {
        font.setPixelSize(std::max(1, qRound(base.pixelSize() * scale)));
    }
    return font;
}

int typeSize(const TypeStep step)
{
    const QFont applicationFont = QApplication::font();
    // A font set in pixels answers -1 for its point size, so the size it is
    // actually rendered at is asked of QFontInfo instead
    qreal base = applicationFont.pointSizeF();
    if (base <= 0.0) {
        base = QFontInfo(applicationFont).pointSizeF();
    }

    qreal ratio = 1.0;
    switch (step) {
    case TypeStep::Caption:
        ratio = scmTypeRatio_caption;
        break;
    case TypeStep::Body:
        break;
    case TypeStep::Title:
        ratio = scmTypeRatio_title;
        break;
    case TypeStep::Display:
        ratio = scmTypeRatio_display;
        break;
    }
    return std::max(1, qRound(base * ratio));
}

QVariant controlValue(const QObject* pControl)
{
    if (const auto* pGroupBox = qobject_cast<const QGroupBox*>(pControl)) {
        return pGroupBox->isCheckable() ? QVariant(pGroupBox->isChecked()) : QVariant();
    }
    if (const auto* pCheckBox = qobject_cast<const QCheckBox*>(pControl)) {
        // The check state rather than isChecked(), for the tri-state boxes
        return QVariant::fromValue(pCheckBox->checkState());
    }
    if (const auto* pButton = qobject_cast<const QAbstractButton*>(pControl)) {
        if (qobject_cast<const QPushButton*>(pControl) || qobject_cast<const QToolButton*>(pControl)) {
            return {};
        }
        return pButton->isChecked();
    }
    if (const auto* pFontComboBox = qobject_cast<const QFontComboBox*>(pControl)) {
        return pFontComboBox->currentFont();
    }
    if (const auto* pComboBox = qobject_cast<const QComboBox*>(pControl)) {
        return pComboBox->currentIndex();
    }
    if (const auto* pSpinBox = qobject_cast<const QSpinBox*>(pControl)) {
        return pSpinBox->value();
    }
    if (const auto* pDoubleSpinBox = qobject_cast<const QDoubleSpinBox*>(pControl)) {
        return pDoubleSpinBox->value();
    }
    if (const auto* pDateTimeEdit = qobject_cast<const QDateTimeEdit*>(pControl)) {
        return pDateTimeEdit->dateTime();
    }
    if (const auto* pLineEdit = qobject_cast<const QLineEdit*>(pControl)) {
        return pLineEdit->text();
    }
    return {};
}

bool beingTypedInto(const QObject* pControl)
{
    // A spin box types into a line edit of its own, while emitting valueChanged() for each digit that makes a number
    if (const auto* pSpinBox = qobject_cast<const QAbstractSpinBox*>(pControl)) {
        pControl = pSpinBox->findChild<QLineEdit*>(QString(), Qt::FindDirectChildrenOnly);
    }
    const auto* pLineEdit = qobject_cast<const QLineEdit*>(pControl);
    return pLineEdit && pLineEdit->hasFocus() && pLineEdit->isModified();
}

SettingsSnapshot::SettingsSnapshot(const QWidget& owner, const QMap<QString, QKeySequence>& shortcuts)
: mOwner(owner)
, mCurrentShortcuts(shortcuts)
{
}

bool SettingsSnapshot::carriesValue(const QObject* pControl)
{
    return controlValue(pControl).isValid();
}

void SettingsSnapshot::take()
{
    const QHash<const QObject*, QVariant> previous = mValues;
    mValues.clear();
    for (const auto* pWidget : mOwner.findChildren<QWidget*>()) {
        const QVariant value = controlValue(pWidget);
        if (!value.isValid()) {
            continue;
        }
        // The preceding apply skipped a half-typed field, so its last populated value stands until the edit finishes
        if (const auto it = previous.constFind(pWidget); beingTypedInto(pWidget) && it != previous.constEnd()) {
            mValues.insert(pWidget, *it);
            continue;
        }
        mValues.insert(pWidget, value);
    }
    mShortcuts = mCurrentShortcuts;
}

void SettingsSnapshot::take(const QObject* pControl)
{
    mValues.insert(pControl, controlValue(pControl));
}

bool SettingsSnapshot::dirty(const QObject* pControl) const
{
    // The debounce is shared, so the apply about to read this was likely started by another control's edit
    if (beingTypedInto(pControl)) {
        return false;
    }
    const auto it = mValues.constFind(pControl);
    if (it == mValues.constEnd()) {
        return true;
    }
    return *it != controlValue(pControl);
}

bool SettingsSnapshot::edited(const QObject* pControl) const
{
    return beingTypedInto(pControl) || dirty(pControl);
}

void SettingsSnapshot::takeWithParts(const QWidget* pControl)
{
    take(pControl);
    for (const auto* pPart : pControl->findChildren<QWidget*>()) {
        if (carriesValue(pPart)) {
            take(pPart);
        }
    }
}

bool SettingsSnapshot::editedWithParts(const QWidget* pControl) const
{
    if (edited(pControl)) {
        return true;
    }
    for (const auto* pPart : pControl->findChildren<QWidget*>()) {
        if (carriesValue(pPart) && edited(pPart)) {
            return true;
        }
    }
    return false;
}

// For a setting spread over several controls (borders, Discord privacy flags), any one changing triggers the
// write, still composed per control: a clean control contributes the Host's current value, not what it
// shows, which a script may have changed since. Members that are separate settings take their own guard.
bool SettingsSnapshot::anyDirty(const QList<const QObject*>& controls) const
{
    for (const auto* pControl : controls) {
        if (dirty(pControl)) {
            return true;
        }
    }
    return false;
}

bool SettingsSnapshot::shortcutsDirty() const
{
    return mCurrentShortcuts != mShortcuts;
}

bool SettingsSnapshot::shortcutDirty(const QString& key) const
{
    return mCurrentShortcuts.value(key) != mShortcuts.value(key);
}

bool SettingsSnapshot::pendingEdits(const QTimer* pApplyTimer, const QLineEdit* pSearchField) const
{
    // Until the apply runs the controls hold the user's values, and its closing refresh re-reads them anyway
    if (pApplyTimer && pApplyTimer->isActive()) {
        return true;
    }
    for (const auto* pWidget : mOwner.findChildren<QWidget*>()) {
        if (pWidget == pSearchField || !carriesValue(pWidget)) {
            continue;
        }
        if (edited(pWidget)) {
            return true;
        }
    }
    if (shortcutsDirty()) {
        return true;
    }
    // A shortcut editor holds a capture until editingFinished, so differing from its last commit is an edit
    for (auto it = mEditors.cbegin(), end = mEditors.cend(); it != end; ++it) {
        if (it.value() && it.value()->keySequence() != mCurrentShortcuts.value(it.key())) {
            return true;
        }
    }
    return false;
}

TKeySequenceEdit* SettingsSnapshot::editorFor(const QString& key) const
{
    return mEditors.value(key).data();
}

void SettingsSnapshot::addEditor(const QString& key, TKeySequenceEdit* pEditor)
{
    mEditors.insert(key, pEditor);
}

void SettingsSnapshot::clearEditors()
{
    for (const auto& pEditor : std::as_const(mEditors)) {
        if (pEditor) {
            pEditor->clear();
        }
    }
}

} // namespace uiDesign
