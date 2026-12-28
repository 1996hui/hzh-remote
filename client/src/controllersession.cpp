#include "controllersession.h"

#include "auth.h"

#include <QUrl>

ControllerSession::ControllerSession(QObject* parent) : QObject(parent) {
    connect(&ws_, &SignalingClient::connected, this, &ControllerSession::onSocketConnected);
    connect(&ws_, &SignalingClient::disconnected, this, &ControllerSession::onSocketDisconnected);
    connect(&ws_, &SignalingClient::errorOccurred, this, &ControllerSession::onSocketError);
    connect(&ws_, &SignalingClient::messageReceived, this, &ControllerSession::onMessage);
}

ControllerSession::~ControllerSession() {
    ws_.disconnectFromServer();
}

void ControllerSession::connectToHost(const QString& url, const QString& machineId, const QString& secret) {
    ws_.disconnectFromServer();
    machineId_ = machineId;
    secret_ = secret;
    sessionId_.clear();
    authMode_.clear();
    salt_.clear();
    nonce_.clear();
    pendingConnect_ = true;
    active_ = false;
    failed_ = false;
    emit statusChanged(QStringLiteral("正在连接信令服务器…"));
    ws_.connectTo(QUrl(url));
}

void ControllerSession::cancel() {
    pendingConnect_ = false;
    active_ = false;
    ws_.disconnectFromServer();
    emit statusChanged(QStringLiteral("已取消连接"));
    emit finished();
}

void ControllerSession::sendSignal(const QJsonObject& data) {
    if (!active_ || sessionId_.isEmpty()) return;
    ws_.sendJson({
        {QStringLiteral("type"), QStringLiteral("signal")},
        {QStringLiteral("sessionId"), sessionId_},
        {QStringLiteral("data"), data},
    });
}

void ControllerSession::fail(const QString& message) {
    if (failed_) return;
    failed_ = true;
    pendingConnect_ = false;
    active_ = false;
    emit statusChanged(message);
    emit failed(message);
    emit finished();
    ws_.disconnectFromServer();
}

void ControllerSession::onSocketConnected() {
    if (!pendingConnect_) return;
    emit statusChanged(QStringLiteral("正在查找本机 ID %1…").arg(machineId_));
    ws_.sendJson({
        {QStringLiteral("type"), QStringLiteral("controller_connect")},
        {QStringLiteral("v"), 1},
        {QStringLiteral("machineId"), machineId_},
        {QStringLiteral("name"), QStringLiteral("HzhRemote-Controller")},
        {QStringLiteral("version"), QStringLiteral("0.1.0")},
    });
}

void ControllerSession::onSocketDisconnected() {
    if (failed_) return;
    if (active_) {
        fail(QStringLiteral("与被控端的连接已断开"));
    } else if (pendingConnect_) {
        const QString detail = lastError_.isEmpty() ? QString() : QStringLiteral("（%1）").arg(lastError_);
        fail(QStringLiteral("无法连接信令服务器%1，请检查地址与网络").arg(detail));
    }
}

void ControllerSession::onSocketError(const QString& message) {
    lastError_ = message;
    if (!failed_) emit statusChanged(QStringLiteral("信令连接异常：%1").arg(message));
}

void ControllerSession::onMessage(const QJsonObject& msg) {
    const QString type = msg.value(QStringLiteral("type")).toString();
    if (type == QStringLiteral("connect_pending")) {
        sessionId_ = msg.value(QStringLiteral("sessionId")).toString();
        emit statusChanged(QStringLiteral("已找到被控端，等待认证挑战…"));
    } else if (type == QStringLiteral("auth_challenge")) {
        authMode_ = msg.value(QStringLiteral("authMode")).toString();
        salt_ = Auth::fromBase64(msg.value(QStringLiteral("salt")).toString());
        nonce_ = Auth::fromBase64(msg.value(QStringLiteral("nonce")).toString());
        const QString proof = (authMode_ == QStringLiteral("password"))
            ? Auth::proofForPassword(secret_, salt_, nonce_)
            : Auth::proofForKey(secret_.toUtf8(), nonce_);
        ws_.sendJson({
            {QStringLiteral("type"), QStringLiteral("auth_proof")},
            {QStringLiteral("sessionId"), sessionId_},
            {QStringLiteral("proof"), proof},
        });
        emit statusChanged(QStringLiteral("正在验证%1…").arg(authMode_ == QStringLiteral("password") ? QStringLiteral("密码") : QStringLiteral("密钥")));
    } else if (type == QStringLiteral("auth_result")) {
        const bool ok = msg.value(QStringLiteral("ok")).toBool();
        if (!ok) {
            const QString message = msg.value(QStringLiteral("message")).toString();
            fail(message.isEmpty() ? QStringLiteral("认证失败") : message);
        } else {
            emit statusChanged(QStringLiteral("认证通过，正在建立通道…"));
        }
    } else if (type == QStringLiteral("connected")) {
        active_ = true;
        pendingConnect_ = false;
        sessionId_ = msg.value(QStringLiteral("sessionId")).toString();
        emit statusChanged(QStringLiteral("已连接 · 会话 %1（视频与控制模块待接入）").arg(sessionId_.left(8)));
        emit connected(sessionId_);
    } else if (type == QStringLiteral("peer_left")) {
        const QString reason = msg.value(QStringLiteral("reason")).toString();
        QString text = QStringLiteral("连接已断开");
        if (reason == QStringLiteral("host_offline")) text = QStringLiteral("被控端已离线");
        else if (reason == QStringLiteral("auth_failed")) text = QStringLiteral("认证失败");
        fail(text);
    } else if (type == QStringLiteral("signal")) {
        emit signalReceived(msg.value(QStringLiteral("data")).toObject());
    } else if (type == QStringLiteral("error")) {
        const QString code = msg.value(QStringLiteral("code")).toString();
        const QString message = msg.value(QStringLiteral("message")).toString();
        QString text = message.isEmpty() ? QStringLiteral("连接失败") : message;
        if (code == QStringLiteral("host_offline")) text = QStringLiteral("被控端不在线，请检查本机 ID");
        else if (code == QStringLiteral("rate_limited")) text = QStringLiteral("请求过于频繁，请稍后再试");
        else if (code == QStringLiteral("host_busy")) text = QStringLiteral("被控端连接数已满");
        else if (code == QStringLiteral("bad_machine_id")) text = QStringLiteral("本机 ID 必须是 8 位数字");
        fail(text);
    }
}
