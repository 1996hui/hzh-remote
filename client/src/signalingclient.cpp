#include "signalingclient.h"

#include <QJsonDocument>
#include <QJsonObject>

SignalingClient::SignalingClient(QObject* parent) : QObject(parent) {
    connect(&socket_, &QWebSocket::connected, this, &SignalingClient::connected);
    connect(&socket_, &QWebSocket::disconnected, this, &SignalingClient::disconnected);
    connect(&socket_, &QWebSocket::textMessageReceived, this, [this](const QString& text) {
        QJsonParseError error{};
        const QJsonDocument doc = QJsonDocument::fromJson(text.toUtf8(), &error);
        if (error.error != QJsonParseError::NoError || !doc.isObject()) {
            emit errorOccurred(QStringLiteral("信令消息不是合法 JSON"));
            return;
        }
        emit messageReceived(doc.object());
    });
    connect(&socket_, &QWebSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
        emit errorOccurred(socket_.errorString());
    });
}

void SignalingClient::connectTo(const QUrl& url) {
    url_ = url;
    if (socket_.state() != QAbstractSocket::UnconnectedState) {
        socket_.abort();
    }
    socket_.open(url_);
}

void SignalingClient::disconnectFromServer() {
    socket_.close();
}

void SignalingClient::sendJson(const QJsonObject& object) {
    if (socket_.state() != QAbstractSocket::ConnectedState) return;
    socket_.sendTextMessage(QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact)));
}

bool SignalingClient::isConnected() const {
    return socket_.state() == QAbstractSocket::ConnectedState;
}
