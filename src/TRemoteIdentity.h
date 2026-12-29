#ifndef MUDLET_TREMOTEIDENTITY_H
#define MUDLET_TREMOTEIDENTITY_H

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

#include <QByteArray>
#include <QString>

// This PC as paired phones know it: an id the introducing server routes by, a secret only paired phones hold, and a
// DTLS certificate whose fingerprint the phone checks every answer against. Kept in a folder of its own, readable by
// the user alone, so that a phone stays paired across runs.
class TRemoteIdentity
{
public:
    // Reads the identity from dir, making a new one on the first run or when the file there is damaged; an empty
    // string on success, else why not
    QString load(const QString& dir);
    // A new id, secret and certificate in dir: every phone paired before has to scan the code again
    QString renew(const QString& dir);

    const QString& id() const { return mParts.id; }
    const QByteArray& certificatePem() const { return mParts.certificatePem; }
    const QByteArray& keyPem() const { return mParts.keyPem; }
    // As an SDP a=fingerprint:sha-256 line writes it: "AB:CD:..."
    const QString& fingerprint() const { return mFingerprint; }
    const QByteArray& secret() const { return mParts.secret; }
    bool loaded() const { return !mFingerprint.isEmpty(); }

    // True when mac is the hex HMAC-SHA256, keyed with the secret, of the phone's DTLS fingerprint, which only a phone
    // that scanned this PC's code can make
    bool verify(const QString& phoneFingerprint, const QString& mac) const;
    // What a paired phone sends as mac for that fingerprint
    static QByteArray macFor(const QByteArray& secret, const QString& phoneFingerprint);

private:
    struct Parts
    {
        QString id;
        QByteArray secret;
        QByteArray certificatePem;
        QByteArray keyPem;
    };
    QString filePath() const;
    QString useDir(const QString& dir);
    static QString makeCertificate(Parts&);
    bool take(const Parts&);

    QString mDir;
    Parts mParts;
    QString mFingerprint;
};

#endif // MUDLET_TREMOTEIDENTITY_H
