#include "hostsession.h"

#include "auth.h"
#include "logging.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QUrl>

HostSession::HostSession(QObject* parent) : QObject(parent) {
    reconnectTimer_.setSingleShot(true);
    reconnectTimer_.setInterval(2000);
    connect(&reconnectTimer_, &QTimer::timeout, this, &HostSession::connectSocket);
    connect(&ws_, &SignalingClient::connected, this, &HostSession::onSocketConnected);
    connect(&ws_, &SignalingClient::disconnected, this, &HostSession::onSocketDisconnected);
    connect(&ws_, &SignalingClient::errorOccurred, this, &HostSession::onSocketError);
    connect(&ws_, &SignalingClient::messageReceived, this, &HostSession::onMessage);
}

HostSession::~HostSession() {
    stop();
}

void HostSession::start(const AppConfig& cfg) {
    cfg_ = cfg;
    if (cfg_.authMode != QStringLiteral("password")) cfg_.authMode = QStringLiteral("key");
    key_ = AppConfig::generateKey();
    emit keyChanged(key_);
    running_ = true;
    registered_ = false;
    failedAttempts_ = 0;
    locked_ = false;
    pending_.clear();
    controllers_.clear();
    emit controllersChanged();
    Log::info(QStringLiteral("Host"), QStringLiteral("启动被控端：本机 ID=%1 认证=%2 设备=%3 信令=%4")
                                          .arg(cfg_.machineId, cfg_.authMode, cfg_.deviceName, cfg_.signalingUrl));
    connectSocket();
}

void HostSession::stop() {
    if (!running_) return;
    Log::info(QStringLiteral("Host"), QStringLiteral("停止被控端"));
    running_ = false;
    reconnectTimer_.stop();
    ws_.disconnectFromServer();
    registered_ = false;
    pending_.clear();
    controllers_.clear();
    emit controllersChanged();
    emit onlineChanged(false);
    emit statusChanged(QStringLiteral("已停止被控"));
}

void HostSession::applyConfig(const AppConfig& cfg) {
    const bool urlChanged = cfg.signalingUrl != cfg_.signalingUrl;
    const bool idChanged = cfg.machineId != cfg_.machineId;
    const bool authChanged = cfg.authMode != cfg_.authMode || cfg.passwordVerifier != cfg_.passwordVerifier;
    cfg_ = cfg;
    if (cfg_.authMode != QStringLiteral("password")) cfg_.authMode = QStringLiteral("key");
    if (idChanged) emit machineIdChanged(cfg_.machineId);
    if (!running_) return;
    if (urlChanged || idChanged) {
        Log::info(QStringLiteral("Host"), QStringLiteral("配置变更重连：urlChanged=%1 idChanged=%2 新地址=%3")
                                              .arg(urlChanged).arg(idChanged).arg(cfg_.signalingUrl));
        restartConnection();
        return;
    }
    if (authChanged && registered_) {
        Log::info(QStringLiteral("Host"), QStringLiteral("认证方式变更：%1").arg(cfg_.authMode));
        ws_.sendJson({
            {QStringLiteral("type"), QStringLiteral("host_update")},
            {QStringLiteral("authMode"), cfg_.authMode},
            {QStringLiteral("name"), cfg_.deviceName},
        });
    }
}

void HostSession::regenerateKey() {
    key_ = AppConfig::generateKey();
    emit keyChanged(key_);
    emit logMessage(QStringLiteral("已刷新 8 位随机密钥，新连接需使用新密钥"));
}

void HostSession::regenerateMachineId() {
    cfg_.machineId = AppConfig::generateMachineId();
    cfg_.save();
    emit machineIdChanged(cfg_.machineId);
    if (running_) restartConnection();
}

QList<ControllerEntry> HostSession::controllers() const {
    return controllers_.values();
}

void HostSession::disconnectController(const QString& sessionId) {
    if (!controllers_.contains(sessionId)) return;
    ws_.sendJson({
        {QStringLiteral("type"), QStringLiteral("disconnect")},
        {QStringLiteral("sessionId"), sessionId},
    });
    controllers_.remove(sessionId);
    emit controllersChanged();
    emit logMessage(QStringLiteral("已断开控制端 %1").arg(sessionId.left(8)));
}

void HostSession::sendSignal(const QString& sessionId, const QJsonObject& data) {
    const QString type = data.value(QStringLiteral("type")).toString();
    if (type != QStringLiteral("video") && type != QStringLiteral("video_chunk") && type != QStringLiteral("audio")) {
        Log::info(QStringLiteral("Host"), QStringLiteral("发送 signal → %1：type=%2 size=%3")
                                              .arg(sessionId.left(8), type)
                                              .arg(QString::fromUtf8(QJsonDocument(data).toJson(QJsonDocument::Compact)).size()));
    }
    ws_.sendJson({
        {QStringLiteral("type"), QStringLiteral("signal")},
        {QStringLiteral("sessionId"), sessionId},
        {QStringLiteral("data"), data},
    });
}

void HostSession::connectSocket() {
    if (!running_) return;
    // 取消任何待触发的重连定时器，避免旧周期定时器打断刚发起的新连接。
    reconnectTimer_.stop();
    Log::info(QStringLiteral("Host"), QStringLiteral("连接信令服务器：%1").arg(cfg_.signalingUrl));
    emit statusChanged(QStringLiteral("正在连接信令服务器…"));
    ws_.connectTo(QUrl(cfg_.signalingUrl));
}

// Intentional restart (URL/ID changed): drop the old socket without triggering
// the auto-reconnect timer, then immediately open the new connection.
void HostSession::restartConnection() {
    reconnectTimer_.stop();
    const bool wasRegistered = registered_;
    registered_ = false;
    if (wasRegistered) {
        controllers_.clear();
        pending_.clear();
        emit controllersChanged();
        emit onlineChanged(false);
    }
    restarting_ = true;
    ws_.disconnectFromServer();
    restarting_ = false;
    connectSocket();
}

void HostSession::registerHost() {
    ws_.sendJson({
        {QStringLiteral("type"), QStringLiteral("host_register")},
        {QStringLiteral("v"), 1},
        {QStringLiteral("machineId"), cfg_.machineId},
        {QStringLiteral("authMode"), cfg_.authMode},
        {QStringLiteral("name"), cfg_.deviceName},
        {QStringLiteral("version"), QStringLiteral("0.2.2")},
    });
    emit statusChanged(QStringLiteral("已连接信令，正在注册本机 ID…"));
}

void HostSession::onSocketConnected() {
    Log::info(QStringLiteral("Host"), QStringLiteral("信令 socket 已连接，发送注册"));
    registerHost();
}

void HostSession::onSocketDisconnected() {
    if (restarting_) {
        Log::info(QStringLiteral("Host"), QStringLiteral("主动重启连接，忽略旧 socket 断开事件"));
        return;
    }
    const bool wasRegistered = registered_;
    Log::info(QStringLiteral("Host"), QStringLiteral("信令 socket 已断开：wasRegistered=%1 running=%2").arg(wasRegistered).arg(running_));
    registered_ = false;
    if (wasRegistered) {
        controllers_.clear();
        emit controllersChanged();
    }
    emit onlineChanged(false);
    if (running_) {
        emit statusChanged(QStringLiteral("信令已断开，2 秒后自动重连…"));
        scheduleReconnect();
    }
}

void HostSession::onSocketError(const QString& message) {
    if (restarting_) {
        Log::info(QStringLiteral("Host"), QStringLiteral("主动重启连接，忽略旧 socket 错误：%1").arg(message));
        return;
    }
    Log::error(QStringLiteral("Host"), QStringLiteral("信令 socket 错误：%1").arg(message));
    emit statusChanged(QStringLiteral("信令连接异常：%1").arg(message));
    emit logMessage(QStringLiteral("信令错误：%1").arg(message));
}

void HostSession::scheduleReconnect() {
    if (running_ && !reconnectTimer_.isActive()) reconnectTimer_.start();
}

void HostSession::onMessage(const QJsonObject& msg) {
    const QString type = msg.value(QStringLiteral("type")).toString();
    if (type == QStringLiteral("host_registered")) {
        registered_ = true;
        emit onlineChanged(true);
        emit statusChanged(QStringLiteral("在线 · 本机 ID %1 · 等待控制连接").arg(cfg_.machineId));
        emit logMessage(QStringLiteral("信令注册成功，本机 ID %1").arg(cfg_.machineId));
        Log::info(QStringLiteral("Host"), QStringLiteral("注册成功：本机 ID=%1 maxControllers=%2")
                                              .arg(cfg_.machineId).arg(msg.value(QStringLiteral("maxControllers")).toInt()));
    } else if (type == QStringLiteral("host_updated")) {
        emit logMessage(QStringLiteral("认证方式已更新为：%1").arg(cfg_.authMode == QStringLiteral("password") ? QStringLiteral("自定义密码") : QStringLiteral("随机密钥")));
    } else if (type == QStringLiteral("connect_request")) {
        handleConnectRequest(msg);
    } else if (type == QStringLiteral("auth_proof")) {
        handleAuthProof(msg);
    } else if (type == QStringLiteral("controller_joined")) {
        ControllerEntry entry;
        entry.sessionId = msg.value(QStringLiteral("sessionId")).toString();
        entry.name = msg.value(QStringLiteral("name")).toString();
        entry.remote = msg.value(QStringLiteral("remote")).toString();
        controllers_.insert(entry.sessionId, entry);
        emit controllersChanged();
        emit logMessage(QStringLiteral("控制端已加入：%1 (%2)").arg(entry.name, entry.remote));
        Log::info(QStringLiteral("Host"), QStringLiteral("控制端加入：session=%1 name=%2 remote=%3 当前控制端数=%4")
                                              .arg(entry.sessionId.left(8), entry.name, entry.remote).arg(controllers_.size()));
    } else if (type == QStringLiteral("peer_left")) {
        const QString sessionId = msg.value(QStringLiteral("sessionId")).toString();
        if (controllers_.remove(sessionId) > 0) {
            emit controllersChanged();
            emit logMessage(QStringLiteral("控制端已离开：%1").arg(sessionId.left(8)));
        }
        pending_.remove(sessionId);
        Log::info(QStringLiteral("Host"), QStringLiteral("控制端离开：session=%1 reason=%2 剩余=%3")
                                              .arg(sessionId.left(8), msg.value(QStringLiteral("reason")).toString()).arg(controllers_.size()));
    } else if (type == QStringLiteral("signal")) {
        const QString sessionId = msg.value(QStringLiteral("sessionId")).toString();
        const QJsonObject data = msg.value(QStringLiteral("data")).toObject();
        const QString sigType = data.value(QStringLiteral("type")).toString();
        if (sigType != QStringLiteral("move")) {
            Log::info(QStringLiteral("Host"), QStringLiteral("收到 signal ← %1：type=%2")
                                                  .arg(sessionId.left(8), sigType.isEmpty() ? data.value(QStringLiteral("kind")).toString() : sigType));
        }
        emit signalReceived(sessionId, data);
    } else if (type == QStringLiteral("error")) {
        const QString code = msg.value(QStringLiteral("code")).toString();
        const QString message = msg.value(QStringLiteral("message")).toString();
        Log::error(QStringLiteral("Host"), QStringLiteral("服务端返回错误：code=%1 message=%2").arg(code, message));
        if (code == QStringLiteral("machine_taken")) {
            registered_ = false;
            emit onlineChanged(false);
            emit statusChanged(QStringLiteral("本机 ID 已被占用，请点击“换一个 ID”后重试"));
        } else {
            emit logMessage(QStringLiteral("信令错误 [%1]：%2").arg(code, message));
        }
    } else {
        Log::debug(QStringLiteral("Host"), QStringLiteral("收到消息：type=%1").arg(type));
    }
}

void HostSession::handleConnectRequest(const QJsonObject& msg) {
    const QString sessionId = msg.value(QStringLiteral("sessionId")).toString();
    const QString name = msg.value(QStringLiteral("name")).toString();
    const QString remote = msg.value(QStringLiteral("remote")).toString();

    auto reject = [this, &sessionId](const QString& reason) {
        ws_.sendJson({
            {QStringLiteral("type"), QStringLiteral("auth_result")},
            {QStringLiteral("sessionId"), sessionId},
            {QStringLiteral("ok"), false},
            {QStringLiteral("message"), reason},
        });
    };

    if (locked_) {
        if (lockTimer_.elapsed() < kLockMs) {
            reject(QStringLiteral("尝试次数过多，请稍后再试"));
            emit logMessage(QStringLiteral("拒绝连接：认证失败锁定中"));
            Log::warn(QStringLiteral("Host"), QStringLiteral("拒绝连接 %1：认证失败锁定中").arg(sessionId.left(8)));
            return;
        }
        locked_ = false;
        failedAttempts_ = 0;
    }

    Log::info(QStringLiteral("Host"), QStringLiteral("收到控制请求：session=%1 name=%2 remote=%3 authMode=%4")
                                          .arg(sessionId.left(8), name, remote, cfg_.authMode));

    const QString authMode = (cfg_.authMode == QStringLiteral("password")) ? QStringLiteral("password") : QStringLiteral("key");
    if (authMode == QStringLiteral("password") && !cfg_.hasPassword()) {
        reject(QStringLiteral("被控端尚未设置密码"));
        emit logMessage(QStringLiteral("拒绝连接：被控端未设置密码"));
        Log::warn(QStringLiteral("Host"), QStringLiteral("拒绝连接 %1：被控端未设置密码").arg(sessionId.left(8)));
        return;
    }

    PendingAuth pending;
    pending.authMode = authMode;
    pending.nonce = Auth::randomBytes(16);
    if (authMode == QStringLiteral("password")) pending.salt = AppConfig::fromBase64(cfg_.passwordSalt);
    pending_.insert(sessionId, pending);

    ws_.sendJson({
        {QStringLiteral("type"), QStringLiteral("auth_challenge")},
        {QStringLiteral("sessionId"), sessionId},
        {QStringLiteral("authMode"), authMode},
        {QStringLiteral("salt"), authMode == QStringLiteral("password") ? Auth::toBase64(pending.salt) : QString()},
        {QStringLiteral("nonce"), Auth::toBase64(pending.nonce)},
    });
    emit logMessage(QStringLiteral("收到控制请求：%1 (%2)，已发送认证挑战").arg(name, remote));
}

void HostSession::handleAuthProof(const QJsonObject& msg) {
    const QString sessionId = msg.value(QStringLiteral("sessionId")).toString();
    const QString proof = msg.value(QStringLiteral("proof")).toString();
    const auto it = pending_.find(sessionId);
    if (it == pending_.end()) {
        ws_.sendJson({
            {QStringLiteral("type"), QStringLiteral("auth_result")},
            {QStringLiteral("sessionId"), sessionId},
            {QStringLiteral("ok"), false},
            {QStringLiteral("message"), QStringLiteral("会话已过期，请重新连接")},
        });
        return;
    }
    const PendingAuth pending = it.value();
    pending_.erase(it);

    QByteArray key;
    if (pending.authMode == QStringLiteral("password")) {
        key = AppConfig::fromBase64(cfg_.passwordVerifier);
    } else {
        key = key_.toUtf8();
    }
    const QString expected = Auth::proofForKey(key, pending.nonce);
    const bool ok = Auth::constantTimeEquals(expected, proof);

    if (ok) {
        failedAttempts_ = 0;
        locked_ = false;
        ws_.sendJson({
            {QStringLiteral("type"), QStringLiteral("auth_result")},
            {QStringLiteral("sessionId"), sessionId},
            {QStringLiteral("ok"), true},
        });
        emit logMessage(QStringLiteral("认证通过：%1").arg(sessionId.left(8)));
        Log::info(QStringLiteral("Host"), QStringLiteral("认证通过：session=%1 mode=%2").arg(sessionId.left(8), pending.authMode));
    } else {
        ++failedAttempts_;
        Log::warn(QStringLiteral("Host"), QStringLiteral("认证失败：session=%1 mode=%2 连续失败=%3")
                                               .arg(sessionId.left(8), pending.authMode).arg(failedAttempts_));
        QString reason = pending.authMode == QStringLiteral("password") ? QStringLiteral("密码错误") : QStringLiteral("密钥错误");
        if (failedAttempts_ >= kMaxFailures) {
            locked_ = true;
            failedAttempts_ = 0;
            lockTimer_.restart();
            emit logMessage(QStringLiteral("连续认证失败 %1 次，锁定 %2 秒").arg(kMaxFailures).arg(kLockMs / 1000));
        }
        ws_.sendJson({
            {QStringLiteral("type"), QStringLiteral("auth_result")},
            {QStringLiteral("sessionId"), sessionId},
            {QStringLiteral("ok"), false},
            {QStringLiteral("message"), reason},
        });
        emit logMessage(QStringLiteral("认证失败：%1（%2）").arg(sessionId.left(8), reason));
    }
}
