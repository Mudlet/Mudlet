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

#include "TAreaFields.h"

#include <QDialog>
#include <QList>
#include <QPointer>

#include <optional>

class QComboBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QVBoxLayout;
class TMap;

// Edits one area: the area it is nested in, and its values for the fields its map defines (TAreaFields): a line for
// text, a number or a range, a list for yes/no or a choice. What is kept is checked against the field's type on OK, and
// nothing is written until all of it fits. Under them, read only, how much of the area is mapped and which areas it
// connects to.
class dlgAreaProperties : public QDialog
{
    Q_OBJECT

public:
    dlgAreaProperties(TMap* pMap, int areaId, QWidget* parent = nullptr);

    // The fields shown, one per row, in the order of their keys
    int fieldCount() const { return mRows.size(); }

public slots:
    void accept() override;

protected:
    void changeEvent(QEvent*) override;

private:
    struct Row
    {
        TAreaFields::Field field;
        // The area's own text for the field, which is left as it is while it is not changed, even where it does not fit
        std::optional<QString> original;
        QLineEdit* pLine = nullptr;
        QComboBox* pList = nullptr;
        // The editor as the dialog filled it in: a row left like this keeps the area's text exactly as it was
        QString initialText;
        int initialIndex = -1;
    };

    void buildParentRow(QFormLayout*);
    void buildRows(QFormLayout*);
    void buildExploration(QVBoxLayout*);
    void applyAreaPropertiesStyle();
    // Words what a row's field takes from the parent area given while the area has no value of its own
    void showInherited(const Row&, std::optional<int> parentId) const;
    // What a row asks to keep: none to remove the value, or the text to store; an error where it does not fit
    std::optional<QString> rowText(const Row&, QString& error) const;
    // Whether a row's editor, or any row's or the parent's, differs from how the dialog filled it in
    [[nodiscard]] static bool rowEdited(const Row&);
    [[nodiscard]] bool parentEdited() const;
    [[nodiscard]] bool anyRowEdited() const;
    // Why the parent chosen cannot be set now, as the map changed while the dialog was open; empty where it can
    [[nodiscard]] QString parentRefusal(std::optional<int> parentId) const;
    // A message on OK that nothing was kept, given only where there were edits to keep
    void tellNothingWasKept(const QString& why);
    [[nodiscard]] static QString areaChangedText();

    QPointer<TMap> mpMap;
    int mAreaId = 0;
    // A map loaded or deleted while the dialog is open moves this on, and its area of the same ID is another area
    unsigned int mMapGeneration = 0;
    // The area and the field definitions the rows were made from, 0 for an area that so far only has a name
    quint64 mAreaSerial = 0;
    QMap<QString, TAreaFields::Field> mFields;
    QWidget* mpShell = nullptr;
    QList<Row> mRows;
    // None for the default area, which cannot be nested
    QComboBox* mpParentList = nullptr;
    int mInitialParentIndex = -1;
};

#endif // MUDLET_DLGAREAPROPERTIES_H
