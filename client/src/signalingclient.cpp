#include "signalingclient.h"

#include "logging.h"

#include <QJsonDocument>
#include <QJsonObject>

SignalingClient::SignalingClient(QObject* parent) : QObject(parent) {
    connect(&socket_, &QWebSocket::connected, this, [this] {
        Log::info(QStringLiteral("WS"), QStringLiteral("已连接：%1").arg(url_.toString()));
        emit connected();
    });
    connect(&socket_, &QWebSocket::disconnected, this, [this] {
        Log::info(QStringLiteral("WS"), QStringLiteral("连接已断开：%1 state=%2").arg(url_.toString()).arg(int(socket_.state())));
        emit disconnected();
    });
    connect(&socket_, &QWebSocket::textMessageReceived, this, [this](const QString& text) {
        QJsonParseError error{};
        const QJsonDocument doc = QJsonDocument::fromJson(text.toUtf8(), &error);
        if (error.error != QJsonParseError::NoError || !doc.isObject()) {
            Log::warn(QStringLiteral("WS"), QStringLiteral("收到非法 JSON（%1 字节）：%2").arg(text.size()).arg(error.errorString()));
            emit errorOccurred(QStringLiteral("信令消息不是合法 JSON"));
            return;
        }
        emit messageReceived(doc.object());
    });
    connect(&socket_, &QWebSocket::errorOccurred, this, [this](QAbstractSocket::SocketError err) {
        Log::error(QStringLiteral("WS"), QStringLiteral("socket 错误：%1 (%2) · 状态 %3 · %4")
                                             .arg(int(err))
                                             .arg(socket_.errorString())
                                             .arg(int(socket_.state()))
                                             .arg(url_.toString()));
        emit errorOccurred(socket_.errorString());
    });
}

void SignalingClient::connectTo(const QUrl& url) {
    url_ = url;
    if (socket_.state() != QAbstractSocket::UnconnectedState) {
        Log::info(QStringLiteral("WS"), QStringLiteral("中止旧连接（state=%1）").arg(int(socket_.state())));
        socket_.abort();
    }
    Log::info(QStringLiteral("WS"), QStringLiteral("打开连接：%1").arg(url_.toString()));
    socket_.open(url_);
}

void SignalingClient::disconnectFromServer() {
    const auto state = socket_.state();
    Log::info(QStringLiteral("WS"), QStringLiteral("主动关闭连接（state=%1）").arg(int(state)));
    if (state == QAbstractSocket::ConnectedState) {
        socket_.close();
    } else if (state != QAbstractSocket::UnconnectedState) {
        // 连接尚未建立时调用 close() 会触发 write() 警告与 Invalid socket descriptor，
        // 直接用 abort() 取消正在进行的握手。
        socket_.abort();
    }
}

void SignalingClient::sendJson(const QJsonObject& object) {
    if (socket_.state() != QAbstractSocket::ConnectedState) return;
    socket_.sendTextMessage(QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact)));
}

bool SignalingClient::isConnected() const {
    return socket_.state() == QAbstractSocket::ConnectedState;
}
