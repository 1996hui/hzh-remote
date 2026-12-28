#pragma once

#include <QByteArray>
#include <QString>

namespace Auth {

constexpr int kPbkdf2Iterations = 120000;

QByteArray randomBytes(int count);
QString toBase64(const QByteArray& bytes);
QByteArray fromBase64(const QString& text);

/// Derive the 32-byte password key from password + salt (PBKDF2-HMAC-SHA256).
QByteArray derivePasswordKey(const QString& password, const QByteArray& salt);

/// HMAC-SHA256(key, nonce) -> base64. Used for both the random-key and password modes.
QString proofForKey(const QByteArray& key, const QByteArray& nonce);
QString proofForPassword(const QString& password, const QByteArray& salt, const QByteArray& nonce);

bool constantTimeEquals(const QString& a, const QString& b);

}  // namespace Auth
