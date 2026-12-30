#pragma once

#include "signalingclient.h"

#include <QJsonObject>
#include <QObject>

// Given a wss:// URL, return the matching plaintext ws://host:8080/... URL
// (empty string when the input is not wss://).
QString plaintextFallbackUrl(const QString& url);

class ControllerSession : public QObject {
    Q_OBJECT
public:
    explicit ControllerSession(QObject* parent = nullptr);
    ~ControllerSession() override;

    void connectToHost(const QString& url, const QString& machineId, const QString& secret);
    void cancel();
    void sendSignal(const QJsonObject& data);
    bool isActive() const { return active_; }
    QString sessionId() const { return sessionId_; }
    QString authModeHint() const { return authMode_; }

signals:
    void statusChanged(const QString& text);
    void connected(const QString& sessionId);
    void failed(const QString& message);
    void signalReceived(const QJsonObject& data);
    void plaintextFallbackRequested(const QString& suggestedUrl);
    void finished();

private slots:
    void onSocketConnected();
    void onSocketDisconnected();
    void onSocketError(const QString& message);
    void onMessage(const QJsonObject& msg);

private:
    void fail(const QString& message);

    SignalingClient ws_;
    QString url_;
    QString machineId_;
    QString secret_;
    QString sessionId_;
    QString authMode_;
    QString lastError_;
    QByteArray salt_;
    QByteArray nonce_;
    bool pendingConnect_ = false;
    bool active_ = false;
    bool failed_ = false;
};
