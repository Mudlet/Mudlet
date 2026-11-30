/***************************************************************************
 *   Copyright (C) 2026 by Jens Wegener - code@jenswegener.net             *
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

#include "dlgAreaProperties.h"

#include "TArea.h"
#include "TMap.h"
#include "TRoomDB.h"
#include "mudlet.h"
#include "uiDesign.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

namespace {
// On an entry of the parent area list, the area's TArea::serial() when the list was made
constexpr int scmSerialRole = Qt::UserRole + 1;
} // namespace

dlgAreaProperties::dlgAreaProperties(TMap* pMap, const int areaId, QWidget* parent)
: QDialog(parent)
, mpMap(pMap)
, mAreaId(areaId)
, mMapGeneration(pMap->mpRoomDB->mapGeneration())
{
    setAttribute(Qt::WA_DeleteOnClose);
    setObjectName(qsl("areaPropertiesDialog"));
    //: Title of the dialog editing one area's properties, opened from Configure Areas; %1 is the area's name
    setWindowTitle(tr("Area properties: %1").arg(pMap->mpRoomDB->getAreaNamesMap().value(areaId)));

    auto* pOuter = new QVBoxLayout(this);
    pOuter->setContentsMargins(0, 0, 0, 0);
    // Sheets go on this, not the dialog: a profile's Lua stylesheet replaces the dialog's on every show
    mpShell = new QWidget(this);
    mpShell->setObjectName(qsl("areaPropertiesShell"));
    uiDesign::markAsShellSurface(mpShell);
    pOuter->addWidget(mpShell);
    auto* pLayout = new QVBoxLayout(mpShell);

    auto* pForm = new QWidget(mpShell);
    pForm->setObjectName(qsl("areaPropertiesForm"));
    pLayout->addWidget(pForm);
    auto* pFormLayout = new QFormLayout(pForm);
    pFormLayout->setContentsMargins(0, 0, 0, 0);
    buildParentRow(pFormLayout);
    buildRows(pFormLayout);
    if (mpParentList) {
        // What an inherited field would take follows the parent chosen, before OK keeps it
        connect(mpParentList, qOverload<int>(&QComboBox::currentIndexChanged), this, [this]() {
            // A map loaded while the dialog is open has other areas under these IDs; OK then keeps nothing anyway
            if (!mpMap || mpMap->mpRoomDB->mapGeneration() != mMapGeneration) {
                return;
            }
            const QVariant data = mpParentList->currentData();
            const std::optional<int> parentId = data.isValid() ? std::optional<int>(data.toInt()) : std::nullopt;
            for (const Row& row : std::as_const(mRows)) {
                showInherited(row, parentId);
            }
        });
    }

    auto* pButtons = new QDialogButtonBox(mpShell);
    pButtons->setObjectName(qsl("areaPropertiesButtons"));
    if (mRows.isEmpty()) {
        auto* pNone = new QLabel(mpShell);
        pNone->setObjectName(qsl("areaPropertiesNoFields"));
        pNone->setWordWrap(true);
        //: Shown under the parent area when the map defines no area properties; setMapAreaFields is a Lua function name and stays as it is
        pNone->setText(tr("This map has no area properties yet. A mapper script defines them with setMapAreaFields()."));
        pLayout->insertWidget(1, pNone);
    }
    buildExploration(pLayout);
    if (mRows.isEmpty() && !mpParentList) {
        pForm->hide();
        pButtons->setStandardButtons(QDialogButtonBox::Close);
        connect(pButtons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    } else {
        pButtons->setStandardButtons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        pButtons->button(QDialogButtonBox::Ok)->setProperty(uiDesign::scmProp_primaryButton, true);
        connect(pButtons, &QDialogButtonBox::accepted, this, &dlgAreaProperties::accept);
        connect(pButtons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    }
    pLayout->addStretch(1);
    pLayout->addWidget(pButtons);

    applyAreaPropertiesStyle();
    connect(mudlet::self(), &mudlet::signal_appearanceChanged, this, &dlgAreaProperties::applyAreaPropertiesStyle);
}

// The area it is nested in, or none for the top level: any area but itself, the ones inside it, which would make a loop,
// and the default area, which holds the rooms of no area and nothing else
void dlgAreaProperties::buildParentRow(QFormLayout* pFormLayout)
{
    if (mAreaId < 1) {
        return;
    }
    QWidget* pForm = pFormLayout->parentWidget();
    const QMap<int, QString>& names = mpMap->mpRoomDB->getAreaNamesMap();
    const std::optional<int> currentParent = mpMap->mpRoomDB->getAreaParent(mAreaId);
    QList<int> inside = mpMap->mpRoomDB->getAreaChildren(mAreaId, true);
    QList<int> candidates;
    for (auto it = names.cbegin(); it != names.cend(); ++it) {
        // The current parent stays on offer whatever a hand-edited map file made of it, so OK untouched changes nothing
        if (it.key() == currentParent || (it.key() > 0 && it.key() != mAreaId && !inside.contains(it.key()))) {
            candidates << it.key();
        }
    }
    std::sort(candidates.begin(), candidates.end(), [&names](const int a, const int b) {
        return QString::localeAwareCompare(names.value(a), names.value(b)) < 0;
    });

    mpParentList = new QComboBox(pForm);
    mpParentList->setObjectName(qsl("areaPropertiesParent"));
    //: The entry of the parent area list that puts the area at the top level, nested in no other area
    mpParentList->addItem(tr("(none, top level)"));
    for (const int id : std::as_const(candidates)) {
        const QString& name = names.value(id);
        // Two areas can share a name, and only their IDs tell them apart then
        const bool shared = std::count(names.cbegin(), names.cend(), name) > 1;
        //: An area in the parent area list whose name another area shares too; %1 is the name, %2 the area's ID
        mpParentList->addItem(shared ? tr("%1 (ID %2)").arg(name, QString::number(id)) : name, id);
        // To tell it on OK from another area a script made under its ID meanwhile; 0 for one that only has a name
        const TArea* pCandidate = mpMap->mpRoomDB->getArea(id);
        mpParentList->setItemData(mpParentList->count() - 1, pCandidate ? pCandidate->serial() : 0, scmSerialRole);
    }
    if (currentParent) {
        mpParentList->setCurrentIndex(mpParentList->findData(*currentParent));
    }
    mInitialParentIndex = mpParentList->currentIndex();
    //: Tooltip of the parent area list in the area properties dialog
    mpParentList->setToolTip(tr("<p>The area this one is grouped under, such as the continent a zone is on. Properties a map passes down to nested areas come from here.</p>"));
    //: Name a screen reader announces for the parent area list in the area properties dialog
    mpParentList->setAccessibleName(tr("Parent area"));
    //: Label of the list choosing the area this one is nested in
    auto* pLabel = new QLabel(tr("Parent area"), pForm);
    pLabel->setBuddy(mpParentList);
    pFormLayout->addRow(pLabel, mpParentList);
}

void dlgAreaProperties::buildRows(QFormLayout* pFormLayout)
{
    QWidget* pForm = pFormLayout->parentWidget();
    const TArea* pArea = mpMap->mpRoomDB->getArea(mAreaId);
    mAreaSerial = pArea ? pArea->serial() : 0;
    mFields = TAreaFields::fields(*mpMap);
    for (const TAreaFields::Field& field : std::as_const(mFields)) {
        Row row;
        row.field = field;
        if (pArea && pArea->mUserData.contains(field.key)) {
            row.original = pArea->mUserData.value(field.key);
        }
        QWidget* pEditor = nullptr;
        if (field.type == TAreaFields::Type::YesNo || field.type == TAreaFields::Type::Choice) {
            row.pList = new QComboBox(pForm);
            // Without item data, which is how rowText() tells it apart from a value; showInherited() words it
            row.pList->addItem(QString());
            if (field.type == TAreaFields::Type::YesNo) {
                //: An answer for a yes/no area property
                row.pList->addItem(tr("Yes"), qsl("true"));
                //: An answer for a yes/no area property
                row.pList->addItem(tr("No"), qsl("false"));
            } else {
                for (const QString& choice : field.choices) {
                    row.pList->addItem(choice, choice);
                }
            }
            if (row.original) {
                if (const std::optional<QVariant> value = TAreaFields::parseValue(field, *row.original)) {
                    row.pList->setCurrentIndex(row.pList->findData(TAreaFields::formatValue(field, *value)));
                } else {
                    // Kept as it is, so that opening the dialog and pressing OK changes nothing
                    row.pList->addItem(*row.original, *row.original);
                    row.pList->setCurrentIndex(row.pList->count() - 1);
                }
            }
            pEditor = row.pList;
        } else {
            row.pLine = new QLineEdit(pForm);
            row.pLine->setText(row.original.value_or(QString()));
            pEditor = row.pLine;
        }
        showInherited(row, mpMap->mpRoomDB->getAreaParent(mAreaId));
        row.initialText = row.pLine ? row.pLine->text() : QString();
        row.initialIndex = row.pList ? row.pList->currentIndex() : -1;
        pEditor->setObjectName(qsl("areaPropertiesField"));
        pEditor->setProperty("areaField", field.key);
        pEditor->setAccessibleName(field.name);
        auto* pLabel = new QLabel(field.name, pForm);
        pLabel->setBuddy(pEditor);
        pFormLayout->addRow(pLabel, pEditor);
        mRows.append(row);
    }
}

// What is mapped of the area, as getAreaExploration() and getAreaConnections() count it, when the dialog opened
void dlgAreaProperties::buildExploration(QVBoxLayout* pLayout)
{
    TRoomDB* pRoomDB = mpMap->mpRoomDB.get();
    // An area that so far only has a name has no rooms, and so no neighbours
    const TRoomDB::AreaExploration exploration = pRoomDB->areaExploration(mAreaId).value_or(TRoomDB::AreaExploration{});
    const QMap<int, TRoomDB::AreaNeighbour> connections = pRoomDB->areaConnections(mAreaId).value_or(QMap<int, TRoomDB::AreaNeighbour>{});
    const QMap<int, QString>& names = pRoomDB->getAreaNamesMap();

    auto* pBox = new QWidget(mpShell);
    pBox->setObjectName(qsl("areaPropertiesExploration"));
    auto* pBoxLayout = new QFormLayout(pBox);
    pBoxLayout->setContentsMargins(0, 0, 0, 0);
    //: Heading over what the area properties dialog shows of how much of the area is mapped
    auto* pHeading = new QLabel(tr("Mapped so far"), pBox);
    pHeading->setObjectName(qsl("areaPropertiesExplorationHeading"));
    pBoxLayout->addRow(pHeading);
    const auto addRow = [pBox, pBoxLayout](const QString& label, const QString& value, const QString& objectName) {
        auto* pValue = new QLabel(value, pBox);
        pValue->setObjectName(objectName);
        pValue->setWordWrap(true);
        pValue->setTextFormat(Qt::PlainText);
        pValue->setTextInteractionFlags(Qt::TextSelectableByMouse);
        auto* pLabel = new QLabel(label, pBox);
        pLabel->setBuddy(pValue);
        pBoxLayout->addRow(pLabel, pValue);
    };

    //: Label of the number of rooms mapped in an area, in the area properties dialog
    addRow(tr("Rooms"), QLocale().toString(exploration.rooms), qsl("areaPropertiesRooms"));
    addRow(
            //: Label of the exits in an area known to exist but not mapped yet (exit stubs), in the area properties dialog
            tr("Unexplored exits"),
            exploration.openExits == 0
                    //: There are no unexplored exits in the area
                    ? tr("none", "no unexplored exits")
                    //: Unexplored exits in an area; %1 is how many, %Ln the number of rooms they leave from
                    : tr("%1 in %Ln room(s)", nullptr, exploration.roomsWithOpenExits.size()).arg(QLocale().toString(exploration.openExits)),
            qsl("areaPropertiesUnexplored"));

    QList<int> neighbourIds = connections.keys();
    std::sort(neighbourIds.begin(), neighbourIds.end(), [&names](const int a, const int b) {
        const int byName = QString::localeAwareCompare(names.value(a), names.value(b));
        return byName < 0 || (byName == 0 && a < b);
    });
    QStringList lines;
    for (const int id : std::as_const(neighbourIds)) {
        const TRoomDB::AreaNeighbour& neighbour = connections[id];
        QStringList counts;
        if (!neighbour.exits.isEmpty()) {
            //: How many exits lead from this area into a neighbouring one
            counts << tr("%Ln way(s) out", nullptr, neighbour.exits.size());
        }
        if (!neighbour.entrances.isEmpty()) {
            //: How many exits lead from a neighbouring area into this one
            counts << tr("%Ln way(s) in", nullptr, neighbour.entrances.size());
        }
        const QString& name = names.value(id);
        // Two areas can share a name, and only their IDs tell them apart then
        const bool shared = std::count(names.cbegin(), names.cend(), name) > 1;
        //: A neighbouring area whose name another area shares too; %1 is the name, %2 the area's ID
        const QString shownName = shared ? tr("%1 (ID %2)").arg(name, QString::number(id)) : name;
        //: A neighbouring area in the area properties dialog; %1 is its name, %2 how many ways lead out and in, such as "2 ways out, 1 way in"
        lines << tr("%1 (%2)").arg(shownName, counts.join(tr(", ", "separates the counts of ways out and in")));
    }
    //: Label of the areas the area has exits to or entrances from, in the area properties dialog
    addRow(tr("Neighbouring areas"),
           //: The area has no exits to or entrances from another area
           lines.isEmpty() ? tr("none", "no neighbouring areas") : lines.join(QChar::LineFeed),
           qsl("areaPropertiesNeighbours"));
    pLayout->addWidget(pBox);
}

// What the area would take from the parent area while it has no value of its own, as the field's editor words it:
// the first entry of a list, or what an empty line shows
void dlgAreaProperties::showInherited(const Row& row, const std::optional<int> parentId) const
{
    QString inheritedValue;
    QString inheritedFrom;
    if (row.field.inherit && parentId) {
        const TAreaFields::Lookup found = TAreaFields::valueFor(*mpMap, *parentId, row.field);
        if (found.value) {
            //: An answer for a yes/no area property, here the one a parent area gives
            inheritedValue = row.field.type == TAreaFields::Type::YesNo ? (found.value->toBool() ? tr("Yes") : tr("No")) : TAreaFields::formatValue(row.field, *found.value);
            inheritedFrom = mpMap->mpRoomDB->getAreaNamesMap().value(found.areaId);
        }
    }
    if (row.pList) {
        row.pList->setItemText(0,
                               inheritedFrom.isEmpty()
                                       //: The entry of an area property's list that leaves it unset
                                       ? tr("(not set)")
                                       //: The entry of an area property's list that leaves it unset, so that it takes a parent area's value; %1 is that area's name, %2 the value
                                       : tr("(from %1: %2)").arg(inheritedFrom, inheritedValue));
    } else if (!inheritedFrom.isEmpty()) {
        //: Shown in an empty area property that takes its value from a parent area; %1 is the value, %2 the parent area's name
        row.pLine->setPlaceholderText(tr("%1 (from %2)").arg(inheritedValue, inheritedFrom));
    } else if (row.field.type == TAreaFields::Type::Range) {
        //: Placeholder of an area property holding a range of numbers, showing how to write one
        row.pLine->setPlaceholderText(tr("e.g. 10-20"));
    } else {
        row.pLine->setPlaceholderText(QString());
    }
}

std::optional<QString> dlgAreaProperties::rowText(const Row& row, QString& error) const
{
    // Untouched, it keeps what the area had to the byte, spaces and "yes" for "true" included
    if (!rowEdited(row)) {
        return row.original;
    }
    QString text;
    if (row.pList) {
        if (!row.pList->currentData().isValid()) {
            return std::nullopt;
        }
        text = row.pList->currentData().toString();
    } else {
        // Spaces belong to a text value, as setAreaFieldValue() keeps them; only a number or a range is read without
        text = row.field.type == TAreaFields::Type::Text ? row.pLine->text() : row.pLine->text().trimmed();
        if (text.isEmpty()) {
            return std::nullopt;
        }
    }
    if (row.original && text == *row.original) {
        return text;
    }
    const std::optional<QVariant> value = TAreaFields::parseValue(row.field, text);
    if (!value) {
        switch (row.field.type) {
        case TAreaFields::Type::Number:
            //: Why an area property could not be kept; %1 is the property's name
            error = tr("%1 has to be a number.").arg(row.field.name);
            break;
        case TAreaFields::Type::Range:
            //: Why an area property could not be kept; %1 is the property's name
            error = tr("%1 has to be two numbers with a dash between them, the lower first, such as 10-20.").arg(row.field.name);
            break;
        default:
            //: Why an area property could not be kept; %1 is the property's name
            error = tr("%1 does not have a valid value.").arg(row.field.name);
        }
        return text;
    }
    // Kept as setAreaFieldValue() keeps it, so "1e3" is "1000" and "10 - 20" is "10-20" whichever of the two wrote it
    return TAreaFields::formatValue(row.field, *value);
}

void dlgAreaProperties::accept()
{
    if (!mpMap || mpMap->mpRoomDB->mapGeneration() != mMapGeneration) {
        //: Shown on OK when a script loaded or deleted the map while the area properties dialog was open
        tellNothingWasKept(tr("The map was replaced while this was open, so nothing was kept."));
        QDialog::reject();
        return;
    }
    // setAreaFieldValue() is refused then too: an export runs events between areas, and could save values that do not
    // match the fields it already wrote. The edits stay, for OK again once it is over.
    if (mpMap->mapOperationInProgress() && anyRowEdited()) {
        //: Title of the message listing area properties that could not be kept
        QMessageBox::warning(this, tr("Area properties"),
                             //: Shown on OK in the area properties dialog while the map is being loaded or saved
                             tr("The map is being loaded or saved. Press OK again once that is done."));
        return;
    }
    TArea* pArea = mpMap->mpRoomDB->getArea(mAreaId);
    // Deleted and named anew under its ID, it is listed again, as an area with no data of its own yet
    if (!pArea && mpMap->mpRoomDB->getAreaNamesMap().contains(mAreaId)) {
        tellNothingWasKept(areaChangedText());
        QDialog::reject();
        return;
    }
    if (!pArea) {
        //: Shown on OK when a script deleted the area while the area properties dialog was open
        tellNothingWasKept(tr("The area was deleted while this was open, so nothing was kept."));
        QDialog::reject();
        return;
    }
    // The dialog is not modal: a script may have deleted the area and made another under its ID, or defined the
    // fields anew, and the rows would then be written to the wrong area, or checked against types no longer the map's
    if (pArea->serial() != mAreaSerial || TAreaFields::fields(*mpMap) != mFields) {
        tellNothingWasKept(areaChangedText());
        QDialog::reject();
        return;
    }
    QStringList errors;
    QList<std::pair<QString, std::optional<QString>>> changes;
    for (const Row& row : std::as_const(mRows)) {
        QString error;
        const std::optional<QString> text = rowText(row, error);
        if (!error.isEmpty()) {
            errors << error;
            continue;
        }
        if (text != row.original) {
            changes.append({row.field.key, text});
        }
    }
    std::optional<int> parentId;
    if (parentEdited()) {
        if (const QVariant data = mpParentList->currentData(); data.isValid()) {
            parentId = data.toInt();
        }
        if (const QString refusal = parentRefusal(parentId); !refusal.isEmpty()) {
            errors << refusal;
        }
    }
    if (!errors.isEmpty()) {
        //: Title of the message listing area properties that could not be kept
        QMessageBox::warning(this, tr("Area properties"), errors.join(QLatin1Char('\n')));
        return;
    }
    for (const auto& [key, text] : std::as_const(changes)) {
        if (text) {
            pArea->mUserData.insert(key, *text);
        } else {
            pArea->mUserData.remove(key);
        }
    }
    if (!changes.isEmpty()) {
        mpMap->setUnsaved(__func__);
        // As setAreaFieldValue() does, so what shows the area reads its values again
        mpMap->updateArea(mAreaId);
    }
    // Last, as its sysAreaParentChanged handlers may change the map, or delete the area, once all else is kept
    if (parentEdited()) {
        mpMap->mpRoomDB->setAreaParent(mAreaId, parentId);
    }
    QDialog::accept();
}

QString dlgAreaProperties::parentRefusal(const std::optional<int> parentId) const
{
    if (!parentId) {
        return {};
    }
    const QString name = mpParentList->currentText();
    const quint64 serial = mpParentList->currentData(scmSerialRole).toULongLong();
    const TArea* pParent = mpMap->mpRoomDB->getArea(*parentId);
    if (!mpMap->mpRoomDB->getAreaNamesMap().contains(*parentId) || (serial && (!pParent || pParent->serial() != serial))) {
        //: Why the parent area chosen could not be set; %1 is that area's name
        return tr("%1 was deleted while this was open, so it cannot be the parent area.").arg(name);
    }
    if (*parentId == mAreaId || mpMap->mpRoomDB->getAreaChildren(mAreaId, true).contains(*parentId)) {
        //: Why the parent area chosen could not be set; %1 is that area's name
        return tr("%1 was moved inside this area while this was open, so it cannot be its parent.").arg(name);
    }
    return {};
}

bool dlgAreaProperties::parentEdited() const
{
    return mpParentList && mpParentList->currentIndex() != mInitialParentIndex;
}

bool dlgAreaProperties::rowEdited(const Row& row)
{
    return row.pList ? row.pList->currentIndex() != row.initialIndex : row.pLine->text() != row.initialText;
}

bool dlgAreaProperties::anyRowEdited() const
{
    return parentEdited() || std::any_of(mRows.cbegin(), mRows.cend(), &dlgAreaProperties::rowEdited);
}

QString dlgAreaProperties::areaChangedText()
{
    //: Shown on OK when a script replaced the area or redefined the area properties while the area properties dialog was open
    return tr("The area or its properties were changed while this was open, so nothing was kept.");
}

// Closing a dialog nobody typed in loses nothing, so OK then says nothing either
void dlgAreaProperties::tellNothingWasKept(const QString& why)
{
    if (anyRowEdited()) {
        //: Title of the message listing area properties that could not be kept
        QMessageBox::warning(this, tr("Area properties"), why);
    }
}

void dlgAreaProperties::applyAreaPropertiesStyle()
{
    const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
    const QString shell = qsl("#areaPropertiesShell");
    mpShell->setStyleSheet(qsl("QWidget#areaPropertiesShell { background-color: %1; } %2 QLabel { color: %3; } %2 QLabel#areaPropertiesExplorationHeading { color: %4; font-weight: bold; }")
                                   .arg(tokens.page.name(), shell, tokens.mutedText.name(), tokens.text.name())
                           + uiDesign::inputStyleSheet(tokens, shell) + uiDesign::buttonStyleSheet(tokens, shell));
    uiDesign::letPopupsTakeTheFieldsCorner(mpShell);
    uiDesign::keepClickFocusOffControls(mpShell);
}

// Under "follow the system" a system theme change emits no signal_appearanceChanged; the style or palette change Qt
// sends is the only notice
void dlgAreaProperties::changeEvent(QEvent* event)
{
    QDialog::changeEvent(event);
    if (mpShell && (event->type() == QEvent::StyleChange || event->type() == QEvent::PaletteChange)) {
        applyAreaPropertiesStyle();
    }
}
