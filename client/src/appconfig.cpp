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

void loadSavedDevices(QSettings& settings, QVector<SavedDevice>& out) {
    out.clear();
    const int count = settings.value(QStringLiteral("savedDevices/count"), 0).toInt();
    for (int i = 0; i < count; ++i) {
        const QString prefix = QStringLiteral("savedDevices/%1/").arg(i);
        SavedDevice d;
        d.machineId = settings.value(prefix + QStringLiteral("machineId")).toString();
        d.alias = settings.value(prefix + QStringLiteral("alias")).toString();
        d.secret = settings.value(prefix + QStringLiteral("secret")).toString();
        d.authMode = settings.value(prefix + QStringLiteral("authMode"), QStringLiteral("key")).toString();
        if (isValidMachineId(d.machineId) && !d.secret.isEmpty()) out.push_back(d);
    }
}

void saveSavedDevices(QSettings& settings, const QVector<SavedDevice>& devices) {
    settings.remove(QStringLiteral("savedDevices"));
    settings.setValue(QStringLiteral("savedDevices/count"), devices.size());
    for (int i = 0; i < devices.size(); ++i) {
        const QString prefix = QStringLiteral("savedDevices/%1/").arg(i);
        const SavedDevice& d = devices[i];
        settings.setValue(prefix + QStringLiteral("machineId"), d.machineId);
        settings.setValue(prefix + QStringLiteral("alias"), d.alias);
        settings.setValue(prefix + QStringLiteral("secret"), d.secret);
        settings.setValue(prefix + QStringLiteral("authMode"), d.authMode);
    }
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
    loadSavedDevices(settings, cfg.savedDevices);
    settings.sync();
    // Test/deployment override: HZH_SIGNALING_URL wins without touching saved settings.
    const QString envUrl = qEnvironmentVariable("HZH_SIGNALING_URL").trimmed();
    if (!envUrl.isEmpty()) cfg.signalingUrl = envUrl;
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
    saveSavedDevices(settings, savedDevices);
    settings.sync();
}

void AppConfig::upsertSavedDevice(const SavedDevice& device) {
    if (!isValidMachineId(device.machineId) || device.secret.isEmpty()) return;
    for (SavedDevice& existing : savedDevices) {
        if (existing.machineId == device.machineId) {
            existing = device;
            return;
        }
    }
    savedDevices.push_back(device);
}

void AppConfig::removeSavedDevice(const QString& machineId) {
    for (int i = 0; i < savedDevices.size(); ++i) {
        if (savedDevices[i].machineId == machineId) {
            savedDevices.removeAt(i);
            return;
        }
    }
}
