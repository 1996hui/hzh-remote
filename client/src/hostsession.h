#pragma once

#include "appconfig.h"
#include "signalingclient.h"

#include <QElapsedTimer>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QTimer>

struct ControllerEntry {
    QString sessionId;
    QString name;
    QString remote;
};

class HostSession : public QObject {
    Q_OBJECT
public:
    explicit HostSession(QObject* parent = nullptr);
    ~HostSession() override;

    void start(const AppConfig& cfg);
    void stop();
    void applyConfig(const AppConfig& cfg);
    void regenerateKey();
    void regenerateMachineId();
    void disconnectController(const QString& sessionId);
    void sendSignal(const QString& sessionId, const QJsonObject& data);

    QString machineId() const { return cfg_.machineId; }
    QString currentKey() const { return key_; }
    bool isOnline() const { return registered_; }
    bool isRunning() const { return running_; }
    qint64 bytesToWrite() const { return ws_.bytesToWrite(); }
    QList<ControllerEntry> controllers() const;

signals:
    void statusChanged(const QString& text);
    void onlineChanged(bool online);
    void keyChanged(const QString& key);
    void machineIdChanged(const QString& id);
    void controllersChanged();
    void logMessage(const QString& line);
    void signalReceived(const QString& sessionId, const QJsonObject& data);

private slots:
    void onSocketConnected();
    void onSocketDisconnected();
    void onSocketError(const QString& message);
    void onMessage(const QJsonObject& msg);

private:
    struct PendingAuth {
        QByteArray nonce;
        QByteArray salt;
        QString authMode;
    };

    void connectSocket();
    void restartConnection();
    void registerHost();
    void handleConnectRequest(const QJsonObject& msg);
    void handleAuthProof(const QJsonObject& msg);
    void scheduleReconnect();

    AppConfig cfg_;
    QString key_;
    SignalingClient ws_;
    QTimer reconnectTimer_;
    bool running_ = false;
    bool registered_ = false;
    bool restarting_ = false;
    QHash<QString, PendingAuth> pending_;
    QHash<QString, ControllerEntry> controllers_;
    int failedAttempts_ = 0;
    QElapsedTimer lockTimer_;
    bool locked_ = false;

    static constexpr int kMaxFailures = 5;
    static constexpr qint64 kLockMs = 60000;
};
