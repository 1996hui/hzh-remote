#pragma once

#include <QObject>
#include <QUrl>
#include <QWebSocket>

class SignalingClient : public QObject {
    Q_OBJECT
public:
    explicit SignalingClient(QObject* parent = nullptr);

    void connectTo(const QUrl& url);
    void disconnectFromServer();
    void sendJson(const QJsonObject& object);
    bool isConnected() const;
    qint64 bytesToWrite() const { return socket_.bytesToWrite(); }
    QUrl url() const { return url_; }

signals:
    void connected();
    void disconnected();
    void messageReceived(const QJsonObject& message);
    void errorOccurred(const QString& message);

private:
    QWebSocket socket_;
    QUrl url_;
};
