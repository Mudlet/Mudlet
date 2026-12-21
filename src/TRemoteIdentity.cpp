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

#include "TRemoteIdentity.h"

#include "utils.h"

#include <QCryptographicHash>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageAuthenticationCode>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QSslCertificate>

#include <openssl/bio.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509.h>

#include <memory>

namespace {

constexpr int csmSecretBytes = 32;
constexpr int csmIdBytes = 16;
constexpr auto csmBase64Url = QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals;
constexpr auto csmOwnerOnly = QFileDevice::ReadOwner | QFileDevice::WriteOwner;

QByteArray randomBytes(const int count)
{
    QByteArray bytes(count, Qt::Uninitialized);
    QRandomGenerator::system()->generate(bytes.begin(), bytes.end());
    return bytes;
}

// The file is made unreadable to others before anything secret is written into it; an empty string on success
QString writePrivately(const QString& path, const QByteArray& contents)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        return file.errorString();
    }
    if (!file.setPermissions(csmOwnerOnly)) {
        qWarning().noquote() << "TRemoteIdentity: cannot make" << path << "readable by its owner alone";
    }
    if (file.write(contents) != contents.size()) {
        const QString error = file.errorString();
        file.cancelWriting();
        return error;
    }
    return file.commit() ? QString() : file.errorString();
}

QByteArray drain(BIO* bio)
{
    char* data = nullptr;
    const auto size = BIO_get_mem_data(bio, &data);
    return size > 0 ? QByteArray(data, static_cast<qsizetype>(size)) : QByteArray();
}

} // namespace

QString TRemoteIdentity::useDir(const QString& dir)
{
    mDir = dir;
    if (!QDir().mkpath(dir)) {
        return qsl("cannot make %1").arg(dir);
    }
    QFile::setPermissions(dir, csmOwnerOnly | QFileDevice::ExeOwner);
    return {};
}

QString TRemoteIdentity::load(const QString& dir)
{
    if (const QString error = useDir(dir); !error.isEmpty()) {
        return error;
    }

    QFile file(filePath());
    if (file.exists() && !file.open(QIODevice::ReadOnly)) {
        // Not replaced: a file that cannot be read now, such as one a backup holds open, may be readable next time
        return qsl("cannot read %1: %2").arg(filePath(), file.errorString());
    }
    if (file.isOpen()) {
        const QJsonObject json = QJsonDocument::fromJson(file.readAll()).object();
        // Closed before renewing: Windows will not remove a file that is open
        file.close();
        Parts parts;
        parts.id = json.value(qsl("id")).toString();
        parts.secret = QByteArray::fromBase64(json.value(qsl("secret")).toString().toLatin1(), csmBase64Url);
        parts.certificatePem = json.value(qsl("certificate")).toString().toLatin1();
        parts.keyPem = json.value(qsl("key")).toString().toLatin1();
        if (!parts.id.isEmpty() && parts.secret.size() == csmSecretBytes && !parts.keyPem.isEmpty() && take(parts)) {
            return {};
        }
        qWarning().noquote() << "TRemoteIdentity:" << filePath() << "cannot be read, so this computer gets a new identity and every phone has to pair again";
    }
    return renew(dir);
}

QString TRemoteIdentity::renew(const QString& dir)
{
    if (const QString error = useDir(dir); !error.isEmpty()) {
        return error;
    }
    // Cleared first, so this Mudlet answers no phone with the old identity even if what follows fails: renewing is
    // how a lost phone is shut out
    mParts = {};
    mFingerprint.clear();
    if (QFile::exists(filePath()) && !QFile::remove(filePath())) {
        return qsl("cannot remove %1, so the phones paired before can still connect").arg(filePath());
    }

    Parts parts;
    parts.id = QString::fromLatin1(randomBytes(csmIdBytes).toBase64(csmBase64Url));
    parts.secret = randomBytes(csmSecretBytes);
    if (const QString error = makeCertificate(parts); !error.isEmpty()) {
        return error;
    }
    const QJsonObject json{{qsl("id"), parts.id},
                           {qsl("secret"), QString::fromLatin1(parts.secret.toBase64(csmBase64Url))},
                           {qsl("certificate"), QString::fromLatin1(parts.certificatePem)},
                           {qsl("key"), QString::fromLatin1(parts.keyPem)}};
    if (const QString error = writePrivately(filePath(), QJsonDocument(json).toJson()); !error.isEmpty()) {
        return qsl("cannot write %1: %2").arg(filePath(), error);
    }
    if (!take(parts)) {
        return qsl("cannot read the certificate just made");
    }
    return {};
}

QString TRemoteIdentity::filePath() const
{
    return qsl("%1/identity.json").arg(mDir);
}

bool TRemoteIdentity::take(const Parts& parts)
{
    const QList<QSslCertificate> certificates = QSslCertificate::fromData(parts.certificatePem, QSsl::Pem);
    if (certificates.isEmpty() || certificates.constFirst().isNull()) {
        return false;
    }
    // A key that is not the certificate's would fail every handshake, with the phones blaming the network
    const std::unique_ptr<BIO, decltype(&BIO_free)> certificateBio(BIO_new_mem_buf(parts.certificatePem.constData(), static_cast<int>(parts.certificatePem.size())), &BIO_free);
    const std::unique_ptr<BIO, decltype(&BIO_free)> keyBio(BIO_new_mem_buf(parts.keyPem.constData(), static_cast<int>(parts.keyPem.size())), &BIO_free);
    if (!certificateBio || !keyBio) {
        return false;
    }
    const std::unique_ptr<X509, decltype(&X509_free)> certificate(PEM_read_bio_X509(certificateBio.get(), nullptr, nullptr, nullptr), &X509_free);
    const std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key(PEM_read_bio_PrivateKey(keyBio.get(), nullptr, nullptr, nullptr), &EVP_PKEY_free);
    if (!certificate || !key || X509_check_private_key(certificate.get(), key.get()) != 1) {
        return false;
    }
    mParts = parts;
    mFingerprint = QString::fromLatin1(certificates.constFirst().digest(QCryptographicHash::Sha256).toHex(':').toUpper());
    return true;
}

QString TRemoteIdentity::makeCertificate(Parts& parts)
{
    const std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key(EVP_EC_gen("P-256"), &EVP_PKEY_free);
    const std::unique_ptr<X509, decltype(&X509_free)> certificate(X509_new(), &X509_free);
    if (!key || !certificate) {
        return qsl("cannot make a key");
    }
    X509_set_version(certificate.get(), 2);
    ASN1_INTEGER_set(X509_get_serialNumber(certificate.get()), QRandomGenerator::system()->bounded(1, 1 << 30));
    // A day back, so a phone whose clock is a little behind still takes it
    X509_gmtime_adj(X509_getm_notBefore(certificate.get()), -24L * 3600);
    X509_gmtime_adj(X509_getm_notAfter(certificate.get()), 10L * 365 * 24 * 3600);
    X509_set_pubkey(certificate.get(), key.get());
    // A name of its own: OpenSSL 4 hands out the certificate's subject name as const
    const std::unique_ptr<X509_NAME, decltype(&X509_NAME_free)> name(X509_NAME_new(), &X509_NAME_free);
    if (!name || X509_NAME_add_entry_by_txt(name.get(), "CN", MBSTRING_ASC, reinterpret_cast<const unsigned char*>("mudlet-remote"), -1, -1, 0) != 1
        || X509_set_subject_name(certificate.get(), name.get()) != 1 || X509_set_issuer_name(certificate.get(), name.get()) != 1) {
        return qsl("cannot name the certificate");
    }
    if (X509_sign(certificate.get(), key.get(), EVP_sha256()) <= 0) {
        return qsl("cannot sign the certificate");
    }

    const std::unique_ptr<BIO, decltype(&BIO_free)> keyPem(BIO_new(BIO_s_mem()), &BIO_free);
    const std::unique_ptr<BIO, decltype(&BIO_free)> certificatePem(BIO_new(BIO_s_mem()), &BIO_free);
    if (!keyPem || !certificatePem || PEM_write_bio_PrivateKey(keyPem.get(), key.get(), nullptr, nullptr, 0, nullptr, nullptr) != 1
        || PEM_write_bio_X509(certificatePem.get(), certificate.get()) != 1) {
        return qsl("cannot encode the certificate");
    }
    parts.keyPem = drain(keyPem.get());
    parts.certificatePem = drain(certificatePem.get());
    return {};
}

QByteArray TRemoteIdentity::macFor(const QByteArray& secret, const QString& phoneFingerprint)
{
    return QMessageAuthenticationCode::hash(phoneFingerprint.toUpper().toLatin1(), secret, QCryptographicHash::Sha256).toHex();
}

bool TRemoteIdentity::verify(const QString& phoneFingerprint, const QString& mac) const
{
    if (mParts.secret.isEmpty() || phoneFingerprint.isEmpty()) {
        return false;
    }
    const QByteArray expected = macFor(mParts.secret, phoneFingerprint);
    const QByteArray given = mac.toLower().toLatin1();
    // In constant time, so how long a refusal takes says nothing of how much of the mac was right
    return given.size() == expected.size() && CRYPTO_memcmp(expected.constData(), given.constData(), static_cast<size_t>(expected.size())) == 0;
}
