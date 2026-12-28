#include "auth.h"

#include <QCryptographicHash>
#include <QMessageAuthenticationCode>
#include <QPasswordDigestor>
#include <QRandomGenerator>

namespace Auth {

QByteArray randomBytes(int count) {
    QByteArray out(count, Qt::Uninitialized);
    if (count <= 0) return out;
    QRandomGenerator* rng = QRandomGenerator::system();
    int i = 0;
    while (i < count) {
        quint32 value = rng->generate();
        for (int b = 0; b < 4 && i < count; ++b, ++i) {
            out[i] = static_cast<char>((value >> (b * 8)) & 0xFFu);
        }
    }
    return out;
}

QString toBase64(const QByteArray& bytes) {
    return QString::fromLatin1(bytes.toBase64());
}

QByteArray fromBase64(const QString& text) {
    return QByteArray::fromBase64(text.toLatin1());
}

QByteArray derivePasswordKey(const QString& password, const QByteArray& salt) {
    return QPasswordDigestor::deriveKeyPbkdf2(
        QCryptographicHash::Sha256, password.toUtf8(), salt, kPbkdf2Iterations, 32);
}

QString proofForKey(const QByteArray& key, const QByteArray& nonce) {
    return toBase64(QMessageAuthenticationCode::hash(nonce, key, QCryptographicHash::Sha256));
}

QString proofForPassword(const QString& password, const QByteArray& salt, const QByteArray& nonce) {
    const QByteArray key = derivePasswordKey(password, salt);
    return proofForKey(key, nonce);
}

bool constantTimeEquals(const QString& a, const QString& b) {
    const QByteArray x = a.toUtf8();
    const QByteArray y = b.toUtf8();
    if (x.size() != y.size()) return false;
    unsigned char diff = 0;
    for (int i = 0; i < x.size(); ++i) {
        diff |= static_cast<unsigned char>(x[i]) ^ static_cast<unsigned char>(y[i]);
    }
    return diff == 0;
}

}  // namespace Auth
