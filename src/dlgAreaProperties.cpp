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
#include "TMapViewsFrontend.h"
#include "TRoomDB.h"
#include "mudlet.h"
#include "uiDesign.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFormLayout>
#include <QHash>
#include <QLabel>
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
    const TArea* pArea = pMap->mpRoomDB->getArea(areaId);
    mAreaSerial = pArea ? pArea->serial() : 0;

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

    auto* pButtons = new QDialogButtonBox(mpShell);
    pButtons->setObjectName(qsl("areaPropertiesButtons"));
    if (mpParentList) {
        pButtons->setStandardButtons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        pButtons->button(QDialogButtonBox::Ok)->setProperty(uiDesign::scmProp_primaryButton, true);
        connect(pButtons, &QDialogButtonBox::accepted, this, &dlgAreaProperties::accept);
    } else {
        pForm->hide();
        pButtons->setStandardButtons(QDialogButtonBox::Close);
    }
    connect(pButtons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    pLayout->addStretch(1);
    pLayout->addWidget(pButtons);

    applyAreaPropertiesStyle();
    uiDesign::restyleOnInputHeightChange({mpShell}, this, [this]() {
        applyAreaPropertiesStyle();
    });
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
    const QList<int> inside = mpMap->mpRoomDB->getAreaChildren(mAreaId, true);
    QList<int> candidates;
    QHash<QString, int> nameCounts;
    for (auto it = names.cbegin(); it != names.cend(); ++it) {
        ++nameCounts[it.value()];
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
        //: An area in the parent area list whose name another area shares too; %1 is the name, %2 the area's ID
        mpParentList->addItem(nameCounts.value(name) > 1 ? tr("%1 (ID %2)").arg(name, QString::number(id)) : name, id);
        // To tell it on OK from another area a script made under its ID meanwhile; 0 for one that only has a name
        const TArea* pCandidate = mpMap->mpRoomDB->getArea(id);
        mpParentList->setItemData(mpParentList->count() - 1, pCandidate ? pCandidate->serial() : 0, scmSerialRole);
    }
    if (currentParent) {
        mpParentList->setCurrentIndex(mpParentList->findData(*currentParent));
    }
    mInitialParentIndex = mpParentList->currentIndex();
    //: Tooltip of the parent area list in the area properties dialog
    mpParentList->setToolTip(tr("<p>The area this one is grouped under, such as the continent a zone is on.</p>"));
    //: Name a screen reader announces for the parent area list in the area properties dialog
    mpParentList->setAccessibleName(tr("Parent area"));
    //: Label of the list choosing the area this one is nested in
    auto* pLabel = new QLabel(tr("Parent area"), pForm);
    pLabel->setBuddy(mpParentList);
    pFormLayout->addRow(pLabel, mpParentList);
}

void dlgAreaProperties::accept()
{
    if (!parentEdited()) {
        QDialog::accept();
        return;
    }
    if (!mpMap || mpMap->mpRoomDB->mapGeneration() != mMapGeneration) {
        //: Shown on OK when a script loaded or deleted the map while the area properties dialog was open
        tellNothingWasKept(tr("The map was replaced while this was open, so nothing was kept."));
        QDialog::reject();
        return;
    }
    // setAreaParent() is refused then too: an export runs events between areas, and could save parents that never were
    // the map's at one time. The choice stays, for OK again once it is over.
    if (mpMap->mapOperationInProgress()) {
        //: Title of the message saying why the area properties could not be kept
        QMessageBox::warning(this, tr("Area properties"),
                             //: Shown on OK in the area properties dialog while the map is being loaded or saved
                             tr("The map is being loaded or saved. Press OK again once that is done."));
        return;
    }
    if (!mpMap->mpRoomDB->getAreaNamesMap().contains(mAreaId)) {
        //: Shown on OK when a script deleted the area while the area properties dialog was open
        tellNothingWasKept(tr("The area was deleted while this was open, so nothing was kept."));
        QDialog::reject();
        return;
    }
    // Scripts keep running while the dialog is open: one may have deleted the area and made another under its ID. An
    // area that only had a name gets a serial once it has rooms, and is still the same area then
    const TArea* pArea = mpMap->mpRoomDB->getArea(mAreaId);
    if (mAreaSerial && (!pArea || pArea->serial() != mAreaSerial)) {
        //: Shown on OK when a script deleted the area and made another under its ID while the area properties dialog was open
        tellNothingWasKept(tr("The area was changed while this was open, so nothing was kept."));
        QDialog::reject();
        return;
    }
    std::optional<int> parentId;
    if (const QVariant data = mpParentList->currentData(); data.isValid()) {
        parentId = data.toInt();
    }
    if (const QString refusal = parentRefusal(parentId); !refusal.isEmpty()) {
        //: Title of the message saying why the area properties could not be kept
        QMessageBox::warning(this, tr("Area properties"), refusal);
        return;
    }
    if (mpMap->mpRoomDB->setAreaParent(mAreaId, parentId) == TRoomDB::AreaParentResult::Changed) {
        // The area selectors list nested areas under their parent
        mpMap->announceAreaListChanged();
        mpMap->mapViewsFrontend()->updateAllViews();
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

// Called only once the parent was changed: closing a dialog nobody changed loses nothing, and says nothing
void dlgAreaProperties::tellNothingWasKept(const QString& why)
{
    //: Title of the message saying why the area properties could not be kept
    QMessageBox::warning(this, tr("Area properties"), why);
}

void dlgAreaProperties::applyAreaPropertiesStyle()
{
    const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
    const QString shell = qsl("#areaPropertiesShell");
    const int contentHeight = uiDesign::inputContentHeight(mpShell);
    mpShell->setStyleSheet(qsl("QWidget#areaPropertiesShell { background-color: %1; } %2 QLabel { color: %3; }").arg(tokens.page.name(), shell, tokens.mutedText.name())
                           + uiDesign::inputStyleSheet(tokens, contentHeight, shell) + uiDesign::buttonStyleSheet(tokens, contentHeight, shell));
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
