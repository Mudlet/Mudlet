#ifndef MUDLET_DLGREMOTEACCESS_H
#define MUDLET_DLGREMOTEACCESS_H

/***************************************************************************
 *   Copyright (C) 2026 by Mudlet Developers                               *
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
#include <QImage>
#include <QPointer>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class TRemoteAccess;

// Turns playing from a phone on and off, and shows the code a phone scans to pair with this computer
class dlgRemoteAccess : public QDialog
{
    Q_OBJECT

public:
    explicit dlgRemoteAccess(TRemoteAccess* pRemoteAccess, QWidget* parent = nullptr);

    // The pairing code as a picture, dark modules on light, scale pixels to a module with the spec's quiet zone; null for
    // text too long for a code
    static QImage qrImage(const QString& text, int scale);

protected:
    void changeEvent(QEvent* event) override;

private:
    void applySettings();
    void showState();
    void forgetPairedPhones();
    void applyRemoteAccessStyle();

    QPointer<TRemoteAccess> mpRemoteAccess;
    QWidget* mpShell = nullptr;
    QCheckBox* mpEnabled = nullptr;
    QLineEdit* mpServer = nullptr;
    QSpinBox* mpPort = nullptr;
    QLabel* mpStatus = nullptr;
    QLabel* mpCode = nullptr;
    QLabel* mpCodeHint = nullptr;
    QPushButton* mpCopyLink = nullptr;
    QPushButton* mpForget = nullptr;
};

#endif // MUDLET_DLGREMOTEACCESS_H
