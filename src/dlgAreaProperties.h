#ifndef MUDLET_DLGAREAPROPERTIES_H
#define MUDLET_DLGAREAPROPERTIES_H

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

#include <QDialog>
#include <QPointer>

#include <optional>

class QComboBox;
class QFormLayout;
class TMap;

// Edits one area: the area it is nested in. The parent chosen is checked again on OK, as scripts keep changing the map
// while the dialog is open.
class dlgAreaProperties : public QDialog
{
    Q_OBJECT

public:
    dlgAreaProperties(TMap* pMap, int areaId, QWidget* parent = nullptr);

public slots:
    void accept() override;

protected:
    void changeEvent(QEvent*) override;

private:
    void buildParentRow(QFormLayout*);
    void applyAreaPropertiesStyle();
    [[nodiscard]] bool parentEdited() const;
    // Why the parent chosen cannot be set now, as the map changed while the dialog was open; empty where it can
    [[nodiscard]] QString parentRefusal(std::optional<int> parentId) const;
    // A message on OK that nothing was kept
    void tellNothingWasKept(const QString& why);

    QPointer<TMap> mpMap;
    int mAreaId = 0;
    // A map loaded or deleted while the dialog is open moves this on, and its area of the same ID is another area
    unsigned int mMapGeneration = 0;
    // The area the dialog was opened for, 0 for one that so far only has a name
    quint64 mAreaSerial = 0;
    QWidget* mpShell = nullptr;
    // None for the default area, which cannot be nested
    QComboBox* mpParentList = nullptr;
    int mInitialParentIndex = -1;
};

#endif // MUDLET_DLGAREAPROPERTIES_H
