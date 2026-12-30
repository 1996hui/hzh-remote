#pragma once

#include <QByteArray>
#include <QString>
#include <QVector>

struct SavedDevice {
    QString machineId;
    QString alias;
    QString secret;   // 8-digit key or custom password
    QString authMode; // "key" or "password"
};

struct AppConfig {
    QString machineId;         // persistent 8-digit device id
    QString authMode = "key";  // "key" (random 8-digit per launch) or "password"
    QString passwordSalt;      // base64, 16 bytes
    QString passwordVerifier;  // base64, PBKDF2 derived key (32 bytes)
    QString signalingUrl = "ws://127.0.0.1:8787/ws";
    QString deviceName;
    QVector<SavedDevice> savedDevices;  // remembered controllers' targets

    static AppConfig load();
    void save() const;

    bool hasPassword() const { return !passwordSalt.isEmpty() && !passwordVerifier.isEmpty(); }
    void setPassword(const QString& password);

    void upsertSavedDevice(const SavedDevice& device);
    void removeSavedDevice(const QString& machineId);

    static QString generateMachineId();  // 8 digits, 10000000..99999999
    static QString generateKey();        // 8 digits, 10000000..99999999
    static QByteArray randomBytes(int count);
    static QString toBase64(const QByteArray& bytes);
    static QByteArray fromBase64(const QString& text);
};
