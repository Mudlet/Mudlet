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

#include "dlgRemoteAccess.h"

#include "MudletApp.h"
#include "TRemoteAccess.h"
#include "mudlet.h"
#include "uiDesign.h"
#include "utils.h"

#include <QCheckBox>
#include <QClipboard>
#include <QDebug>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFormLayout>
#include <QGuiApplication>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QVBoxLayout>

#include <qrcodegen.hpp>

#include <optional>

namespace {
// Room for a phone's camera to find the code from a step back
constexpr int csmCodeModulePixels = 5;
// The margin the QR code standard asks for
constexpr int csmCodeQuietModules = 4;
} // namespace

dlgRemoteAccess::dlgRemoteAccess(TRemoteAccess* pRemoteAccess, QWidget* parent)
: QDialog(parent)
, mpRemoteAccess(pRemoteAccess)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setObjectName(qsl("remoteAccessDialog"));
    //: Title of the dialog that pairs a phone with this computer, so the player can play from the phone
    setWindowTitle(tr("Play from your phone"));

    auto* pOuter = new QVBoxLayout(this);
    pOuter->setContentsMargins(0, 0, 0, 0);
    // Sheets go on this, not the dialog: a profile's Lua stylesheet replaces the dialog's on every show
    mpShell = new QWidget(this);
    mpShell->setObjectName(qsl("remoteAccessShell"));
    uiDesign::markAsShellSurface(mpShell);
    pOuter->addWidget(mpShell);
    auto* pLayout = new QVBoxLayout(mpShell);

    //: What the phone pairing dialog does, at its top
    auto* pIntro = new QLabel(tr("<p>Play from your phone while this Mudlet keeps the game, your triggers and your scripts "
                                 "running. Your phone talks to this computer directly: the introducing server passes on how "
                                 "the two can reach each other, and serves the page your phone opens, so use a server "
                                 "you trust.</p>"),
                              mpShell);
    pIntro->setObjectName(qsl("remoteAccessIntro"));
    pIntro->setWordWrap(true);
    pLayout->addWidget(pIntro);

    //: Check box turning on playing from a paired phone through this Mudlet
    mpEnabled = new QCheckBox(tr("Let a paired phone play through this Mudlet"), mpShell);
    mpEnabled->setObjectName(qsl("remoteAccessEnabled"));
    pLayout->addWidget(mpEnabled);

    auto* pForm = new QWidget(mpShell);
    pForm->setObjectName(qsl("remoteAccessForm"));
    auto* pFormLayout = new QFormLayout(pForm);
    pFormLayout->setContentsMargins(0, 0, 0, 0);
    mpServer = new QLineEdit(pForm);
    mpServer->setObjectName(qsl("remoteAccessServer"));
    mpServer->setPlaceholderText(qsl("https://"));
    //: Tooltip of the introducing server's address in the phone pairing dialog
    mpServer->setToolTip(tr("<p>The web address of the server that introduces your phone to this computer. It passes on "
                            "how the two can reach each other and serves the page your phone opens. It has to start "
                            "with https://, or http:// for a test server on this computer.</p>"));
    //: Label of the introducing server's address in the phone pairing dialog
    auto* pServerLabel = new QLabel(tr("Introducing server"), pForm);
    pServerLabel->setBuddy(mpServer);
    pFormLayout->addRow(pServerLabel, mpServer);
    mpPort = new QSpinBox(pForm);
    mpPort->setObjectName(qsl("remoteAccessPort"));
    mpPort->setRange(0, 65535);
    //: Shown in the UDP port box of the phone pairing dialog when it is 0: the system picks a port for each phone
    mpPort->setSpecialValueText(tr("Any"));
    //: Tooltip of the UDP port in the phone pairing dialog
    mpPort->setToolTip(tr("<p>The one UDP port your phone connects to. Let it through this computer's firewall, and "
                          "forward it to this computer if your phone is to connect from outside your home network.</p>"));
    //: Label of the UDP port phones connect to, in the phone pairing dialog
    auto* pPortLabel = new QLabel(tr("UDP port"), pForm);
    pPortLabel->setBuddy(mpPort);
    pFormLayout->addRow(pPortLabel, mpPort);
    pLayout->addWidget(pForm);

    mpStatus = new QLabel(mpShell);
    // It carries the introducing server's own words, which are not to be read as markup
    mpStatus->setTextFormat(Qt::PlainText);
    mpStatus->setObjectName(qsl("remoteAccessStatus"));
    mpStatus->setWordWrap(true);
    mpStatus->setTextInteractionFlags(Qt::TextSelectableByMouse);
    pLayout->addWidget(mpStatus);

    mpCode = new QLabel(mpShell);
    mpCode->setObjectName(qsl("remoteAccessCode"));
    mpCode->setAlignment(Qt::AlignCenter);
    //: Name a screen reader announces for the QR code a phone scans to pair with this computer
    mpCode->setAccessibleName(tr("Pairing code"));
    pLayout->addWidget(mpCode);
    //: Under the QR code in the phone pairing dialog
    mpCodeHint = new QLabel(tr("Scan this with your phone's camera to pair it. Anyone who scans it can play as you, so "
                               "show it to no one else."),
                            mpShell);
    mpCodeHint->setObjectName(qsl("remoteAccessCodeHint"));
    mpCodeHint->setWordWrap(true);
    mpCodeHint->setAlignment(Qt::AlignCenter);
    pLayout->addWidget(mpCodeHint);

    auto* pButtons = new QDialogButtonBox(mpShell);
    pButtons->setObjectName(qsl("remoteAccessButtons"));
    //: Button copying the phone pairing link, for a phone that cannot scan the QR code
    mpCopyLink = pButtons->addButton(tr("Copy pairing link"), QDialogButtonBox::ActionRole);
    mpCopyLink->setObjectName(qsl("remoteAccessCopyLink"));
    //: Button making new pairing details, so that every phone paired before has to scan the new code
    mpForget = pButtons->addButton(tr("Forget paired phones"), QDialogButtonBox::ResetRole);
    mpForget->setObjectName(qsl("remoteAccessForget"));
    pButtons->addButton(QDialogButtonBox::Close);
    connect(pButtons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    pLayout->addWidget(pButtons);

    if (mpRemoteAccess) {
        const TRemoteAccess::Settings& settings = mpRemoteAccess->settings();
        mpEnabled->setChecked(settings.enabled);
        mpServer->setText(settings.server);
        mpPort->setValue(settings.udpPort);
        connect(mpRemoteAccess, &TRemoteAccess::signal_stateChanged, this, &dlgRemoteAccess::showState);
    }
    connect(mpEnabled, &QCheckBox::toggled, this, &dlgRemoteAccess::applySettings);
    connect(mpServer, &QLineEdit::editingFinished, this, &dlgRemoteAccess::applySettings);
    connect(mpPort, &QSpinBox::editingFinished, this, &dlgRemoteAccess::applySettings);
    connect(mpCopyLink, &QPushButton::clicked, this, [this]() {
        if (mpRemoteAccess) {
            QGuiApplication::clipboard()->setText(mpRemoteAccess->pairingUrl());
        }
    });
    connect(mpForget, &QPushButton::clicked, this, &dlgRemoteAccess::forgetPairedPhones);

    applyRemoteAccessStyle();
    uiDesign::restyleOnInputHeightChange({mpShell}, this, [this]() {
        applyRemoteAccessStyle();
    });
    connect(mudlet::self(), &mudlet::signal_appearanceChanged, this, &dlgRemoteAccess::applyRemoteAccessStyle);
    showState();
}

void dlgRemoteAccess::applySettings()
{
    if (!mpRemoteAccess) {
        return;
    }
    TRemoteAccess::Settings settings;
    settings.enabled = mpEnabled->isChecked();
    settings.server = mpServer->text().trimmed();
    settings.udpPort = static_cast<quint16>(mpPort->value());
    TRemoteAccess::writeSettings(*MudletApp::getQSettings(), settings);
    mpRemoteAccess->apply(settings);
    showState();
}

void dlgRemoteAccess::showState()
{
    if (!mpRemoteAccess) {
        return;
    }
    const TRemoteAccess::Settings& settings = mpRemoteAccess->settings();
    QString status;
    switch (mpRemoteAccess->state()) {
    case TRemoteAccess::State::Off:
        //: Status in the phone pairing dialog while playing from a phone is turned off
        status = tr("Off.");
        break;
    case TRemoteAccess::State::Connecting:
        //: Status in the phone pairing dialog while this computer reaches the introducing server
        status = tr("Reaching the introducing server...");
        break;
    case TRemoteAccess::State::Waiting:
        //: Status in the phone pairing dialog once a paired phone may connect
        status = tr("Ready: a paired phone can connect now.");
        break;
    case TRemoteAccess::State::PhoneConnected:
        if (mpRemoteAccess->path().isEmpty()) {
            //: Status in the phone pairing dialog while a phone plays
            status = tr("A phone is connected.");
        } else {
            //: Status in the phone pairing dialog while a phone plays; %1 says how it is connected, such as "directly, on the same network"
            status = tr("A phone is connected %1.").arg(mpRemoteAccess->path());
        }
        break;
    case TRemoteAccess::State::Failed:
        status = mpRemoteAccess->error();
        break;
    }
    if (settings.enabled && settings.udpPort) {
        //: Added to the status in the phone pairing dialog; %1 is the UDP port number
        status.append(qsl(" ") + tr("Phones connect to UDP port %1.").arg(settings.udpPort));
    }

    const QString pairing = mpRemoteAccess->pairingUrl();
    const bool wantCode = settings.enabled && !pairing.isEmpty();
    const int pixelRatio = qRound(devicePixelRatioF());
    const QImage image = wantCode ? qrImage(pairing, csmCodeModulePixels * pixelRatio) : QImage();
    const bool showCode = !image.isNull();
    if (showCode) {
        QPixmap pixmap = QPixmap::fromImage(image);
        pixmap.setDevicePixelRatio(pixelRatio);
        mpCode->setPixmap(pixmap);
    } else {
        mpCode->clear();
        if (wantCode) {
            //: Added to the status in the phone pairing dialog when the pairing link does not fit in a QR code
            status.append(qsl(" ") + tr("The introducing server's address is too long to fit in a pairing code."));
        }
    }
    if (!mpRemoteAccess->problem().isEmpty()) {
        status.append(qsl("\n") + mpRemoteAccess->problem());
    }
    mpStatus->setText(status);
    mpCode->setVisible(showCode);
    mpCodeHint->setVisible(showCode);
    mpCopyLink->setEnabled(wantCode);
}

void dlgRemoteAccess::forgetPairedPhones()
{
    if (!mpRemoteAccess) {
        return;
    }
    //: Title of the question asked before every paired phone is forgotten
    const auto answer = QMessageBox::question(this,
                                              tr("Forget paired phones"),
                                              //: Asked before every paired phone is forgotten
                                              tr("Every phone paired with this computer will have to scan the new code "
                                                 "before it can connect again. Forget them?"));
    if (answer != QMessageBox::Yes) {
        return;
    }
    mpRemoteAccess->forgetPairedPhones();
    showState();
}

QImage dlgRemoteAccess::qrImage(const QString& text, const int scale)
{
    std::optional<qrcodegen::QrCode> encoded;
    try {
        encoded.emplace(qrcodegen::QrCode::encodeText(text.toUtf8().constData(), qrcodegen::QrCode::Ecc::MEDIUM));
    } catch (const std::exception& e) {
        qWarning() << "dlgRemoteAccess: cannot make a pairing code:" << e.what();
        return {};
    }
    const qrcodegen::QrCode& code = *encoded;
    const int modules = code.getSize() + 2 * csmCodeQuietModules;
    QImage image(modules * scale, modules * scale, QImage::Format_RGB32);
    // theme-fixed: a camera reads a QR code as dark modules on a light ground, whatever the appearance
    image.fill(QColorConstants::White);
    QPainter painter(&image);
    for (int y = 0; y < code.getSize(); ++y) {
        for (int x = 0; x < code.getSize(); ++x) {
            if (code.getModule(x, y)) {
                painter.fillRect((x + csmCodeQuietModules) * scale, (y + csmCodeQuietModules) * scale, scale, scale, QColorConstants::Black);
            }
        }
    }
    return image;
}

void dlgRemoteAccess::applyRemoteAccessStyle()
{
    const uiDesign::ThemeTokens tokens = uiDesign::themeTokens();
    const QString shell = qsl("#remoteAccessShell");
    const int contentHeight = uiDesign::inputContentHeight(mpShell);
    mpShell->setStyleSheet(qsl("QWidget#remoteAccessShell { background-color: %1; } %2 QLabel { color: %3; }").arg(tokens.page.name(), shell, tokens.mutedText.name())
                           + uiDesign::inputStyleSheet(tokens, contentHeight, shell) + uiDesign::choiceStyleSheet(tokens, shell) + uiDesign::buttonStyleSheet(tokens, contentHeight, shell));
    uiDesign::keepClickFocusOffControls(mpShell);
}

// Under "follow the system" a system theme change emits no signal_appearanceChanged; the style or palette change Qt
// sends is the only notice
void dlgRemoteAccess::changeEvent(QEvent* event)
{
    QDialog::changeEvent(event);
    if (mpShell && (event->type() == QEvent::StyleChange || event->type() == QEvent::PaletteChange)) {
        applyRemoteAccessStyle();
    }
}
