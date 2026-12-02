#ifndef MUDLET_DLGSOURCEEDITORFINDAREA_H
#define MUDLET_DLGSOURCEEDITORFINDAREA_H

/***************************************************************************
 *   Copyright (C) 2020 by Ian Adkins - ieadkins@gmail.com                 *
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


#include "ui_source_editor_find_area.h"

#include <QPointer>

class QEvent;

/*namespace Ui {
class dlgSourceEditorFindArea;
}*/

class dlgSourceEditorFindArea : public QWidget, public Ui::source_editor_find_area
{
    Q_OBJECT

public:
    Q_DISABLE_COPY(dlgSourceEditorFindArea)
    explicit dlgSourceEditorFindArea(QWidget*);

    bool eventFilter(QObject*, QEvent* event) override;
    QSize sizeHint() const override;
    // Run from the editor's restyle, on the window's StyleChange and PaletteChange, which a system theme switch under
    // "follow the system" sends without any signal_appearanceChanged. Not from the bar's own StyleChange: setting its
    // sheet sends one.
    void applyAppearance();

signals:
    void signal_sourceEditorFindPrevious();
    void signal_sourceEditorFindNext();
    void signal_sourceEditorMovementNecessary();
    void signal_sourceEditorReplace();

protected:
    void changeEvent(QEvent*) override;

private:
    void nameControls();
    QList<QPushButton*> buttons() const;

    // Where a click on a button hands the keyboard back to: the last widget in this window to have it that is not one of
    // the buttons, as a rule the code or a field
    QPointer<QWidget> mpLastFocus;
    // Where it goes when mpLastFocus is gone or can no longer take it
    QLineEdit* mpLastField = nullptr;
};

#endif // MUDLET_DLGSOURCEEDITORFINDAREA_H
