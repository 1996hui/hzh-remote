#include "appconfig.h"

#include "auth.h"

#include <QRandomGenerator>
#include <QSettings>
#include <QSysInfo>
#include <QUrl>

namespace {

bool isValidMachineId(const QString& id) {
    if (id.size() != 8) return false;
    for (const QChar ch : id) {
        if (!ch.isDigit()) return false;
    }
    return true;
}

QString generateEightDigits() {
    // 10000000..99999999 so the code always has exactly 8 digits.
    const quint32 value = QRandomGenerator::system()->bounded(10000000u, 100000000u);
    return QString::number(value);
}

}  // namespace

QString AppConfig::generateMachineId() {
    return generateEightDigits();
}

QString AppConfig::generateKey() {
    return generateEightDigits();
}

QByteArray AppConfig::randomBytes(int count) {
    return Auth::randomBytes(count);
}

QString AppConfig::toBase64(const QByteArray& bytes) {
    return Auth::toBase64(bytes);
}

QByteArray AppConfig::fromBase64(const QString& text) {
    return Auth::fromBase64(text);
}

void AppConfig::setPassword(const QString& password) {
    const QByteArray salt = Auth::randomBytes(16);
    const QByteArray verifier = Auth::derivePasswordKey(password, salt);
    passwordSalt = Auth::toBase64(salt);
    passwordVerifier = Auth::toBase64(verifier);
}

AppConfig AppConfig::load() {
    QSettings settings(QStringLiteral("Hzh"), QStringLiteral("HzhRemote"));
    AppConfig cfg;
    cfg.machineId = settings.value(QStringLiteral("machineId")).toString();
    if (!isValidMachineId(cfg.machineId)) {
        cfg.machineId = generateMachineId();
        settings.setValue(QStringLiteral("machineId"), cfg.machineId);
    }
    const QString mode = settings.value(QStringLiteral("authMode"), QStringLiteral("key")).toString();
    cfg.authMode = (mode == QStringLiteral("password")) ? QStringLiteral("password") : QStringLiteral("key");
    cfg.passwordSalt = settings.value(QStringLiteral("passwordSalt")).toString();
    cfg.passwordVerifier = settings.value(QStringLiteral("passwordVerifier")).toString();
    cfg.signalingUrl = settings.value(QStringLiteral("signalingUrl"), cfg.signalingUrl).toString().trimmed();
    if (cfg.signalingUrl.isEmpty()) cfg.signalingUrl = QStringLiteral("ws://127.0.0.1:8787/ws");
    cfg.deviceName = settings.value(QStringLiteral("deviceName"), QSysInfo::machineHostName()).toString();
    if (cfg.deviceName.isEmpty()) cfg.deviceName = QStringLiteral("Windows-PC");
    settings.sync();
    return cfg;
}

void AppConfig::save() const {
    QSettings settings(QStringLiteral("Hzh"), QStringLiteral("HzhRemote"));
    settings.setValue(QStringLiteral("machineId"), machineId);
    settings.setValue(QStringLiteral("authMode"), authMode);
    settings.setValue(QStringLiteral("passwordSalt"), passwordSalt);
    settings.setValue(QStringLiteral("passwordVerifier"), passwordVerifier);
    settings.setValue(QStringLiteral("signalingUrl"), signalingUrl);
    settings.setValue(QStringLiteral("deviceName"), deviceName);
    settings.sync();
}
