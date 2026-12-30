#include "appconfig.h"
#include "controllersession.h"
#include "hostsession.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QJsonObject>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QTimer>

#include <cstdio>
#include <cstdlib>

namespace {

template <typename Obj, typename Signal, typename Handler>
bool waitEvent(Obj* obj, Signal signal, Handler handler, int timeoutMs = 6000) {
    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    bool ok = false;
    const QMetaObject::Connection conn = QObject::connect(obj, signal, &loop, [&](auto&&... args) {
        if (handler(std::forward<decltype(args)>(args)...)) {
            ok = true;
            loop.quit();
        }
    });
    QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
    timer.start(timeoutMs);
    loop.exec();
    QObject::disconnect(conn);
    return ok;
}

bool waitControllers(HostSession& host, int expected, int timeoutMs = 6000) {
    if (host.controllers().size() == expected) return true;
    return waitEvent(&host, &HostSession::controllersChanged, [&] { return host.controllers().size() == expected; }, timeoutMs);
}

void require(bool cond, const char* message) {
    if (!cond) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::exit(1);
    }
}

}  // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    const QString wsUrl = qEnvironmentVariable("HZH_TEST_WS");
    if (wsUrl.isEmpty()) {
        std::puts("HZH_TEST_WS not set, skipping integration test");
        return 0;
    }
    // Optional: trust a self-signed CA for local wss:// testing.
    const QString caPath = qEnvironmentVariable("HZH_TEST_CA");
    if (!caPath.isEmpty()) {
        const QList<QSslCertificate> ca = QSslCertificate::fromPath(caPath);
        require(!ca.isEmpty(), "load test CA");
        auto cfg = QSslConfiguration::defaultConfiguration();
        auto caList = cfg.caCertificates();
        caList.append(ca.first());
        cfg.setCaCertificates(caList);
        QSslConfiguration::setDefaultConfiguration(cfg);
        std::printf("[info] trusted test CA: %s\n", qPrintable(caPath));
    }

    AppConfig cfg;
    cfg.machineId = QStringLiteral("48291375");
    cfg.authMode = QStringLiteral("key");
    cfg.signalingUrl = wsUrl;
    cfg.deviceName = QStringLiteral("IT-HOST");

    HostSession host;
    host.start(cfg);
    require(waitEvent(&host, &HostSession::onlineChanged, [](bool on) { return on; }), "host goes online");
    require(host.currentKey().size() == 8, "host generates 8-digit key");
    require(host.controllers().isEmpty(), "no controllers initially");
    std::puts("[ok] host registers and generates 8-digit key");

    ControllerSession c1;
    c1.connectToHost(wsUrl, cfg.machineId, host.currentKey());
    require(waitEvent(&c1, &ControllerSession::connected, [](const QString&) { return true; }), "controller 1 connected (key)");
    require(waitControllers(host, 1), "host sees 1 controller");
    std::puts("[ok] key auth connects controller 1");

    // signal relay both ways
    QString offerSession;
    QJsonObject offerData;
    const QMetaObject::Connection hconn = QObject::connect(&host, &HostSession::signalReceived, [&](const QString& sid, const QJsonObject& data) {
        offerSession = sid;
        offerData = data;
    });
    c1.sendSignal({{QStringLiteral("kind"), QStringLiteral("offer")}, {QStringLiteral("sdp"), QStringLiteral("v=0-test")}});
    require(waitEvent(&host, &HostSession::signalReceived, [&](const QString&, const QJsonObject& d) {
        return d.value(QStringLiteral("kind")).toString() == QStringLiteral("offer");
    }), "host receives offer");
    QObject::disconnect(hconn);
    require(offerSession == c1.sessionId(), "signal routed to right session");
    require(offerData.value(QStringLiteral("sdp")).toString() == QStringLiteral("v=0-test"), "offer payload intact");

    QJsonObject answerData;
    const QMetaObject::Connection cconn = QObject::connect(&c1, &ControllerSession::signalReceived, [&](const QJsonObject& data) { answerData = data; });
    host.sendSignal(c1.sessionId(), {{QStringLiteral("kind"), QStringLiteral("answer")}, {QStringLiteral("sdp"), QStringLiteral("v=0-answer")}});
    require(waitEvent(&c1, &ControllerSession::signalReceived, [&](const QJsonObject& d) {
        return d.value(QStringLiteral("kind")).toString() == QStringLiteral("answer");
    }), "controller receives answer");
    QObject::disconnect(cconn);
    require(answerData.value(QStringLiteral("sdp")).toString() == QStringLiteral("v=0-answer"), "answer payload intact");
    std::puts("[ok] signal relay both ways");

    // Large chunked payload relay: video frames >100KB base64 travel as 100000-char chunks
    // so each signaling message stays below the server's 256KB MAX_PAYLOAD limit.
    QString bigChunk(100000, QLatin1Char('A'));
    QString receivedChunk;
    qint64 receivedPts = -1;
    const QMetaObject::Connection bconn = QObject::connect(&host, &HostSession::signalReceived, [&](const QString&, const QJsonObject& d) {
        if (d.value(QStringLiteral("type")).toString() == QStringLiteral("video_chunk")) {
            receivedChunk = d.value(QStringLiteral("data")).toString();
            receivedPts = d.value(QStringLiteral("pts")).toVariant().toLongLong();
        }
    });
    c1.sendSignal({{QStringLiteral("type"), QStringLiteral("video_chunk")},
                   {QStringLiteral("pts"), 123},
                   {QStringLiteral("seq"), 0},
                   {QStringLiteral("total"), 3},
                   {QStringLiteral("data"), bigChunk}});
    require(waitEvent(&host, &HostSession::signalReceived, [&](const QString&, const QJsonObject& d) {
        return d.value(QStringLiteral("type")).toString() == QStringLiteral("video_chunk");
    }), "host receives 100KB chunk");
    QObject::disconnect(bconn);
    require(receivedChunk.size() == 100000, "chunk payload intact");
    require(receivedPts == 123, "chunk pts intact");
    std::puts("[ok] 100KB video chunk relayed");

    // multiple controllers
    ControllerSession c2;
    c2.connectToHost(wsUrl, cfg.machineId, host.currentKey());
    require(waitEvent(&c2, &ControllerSession::connected, [](const QString&) { return true; }), "controller 2 connected (key)");
    require(waitControllers(host, 2), "host sees 2 controllers");
    std::puts("[ok] multiple controllers allowed");

    // wrong key
    ControllerSession c3;
    c3.connectToHost(wsUrl, cfg.machineId, QStringLiteral("00000000"));
    require(waitEvent(&c3, &ControllerSession::failed, [](const QString&) { return true; }), "wrong key fails");
    require(waitControllers(host, 2), "wrong key does not add controller");
    std::puts("[ok] wrong key rejected");

    // switch to password mode
    AppConfig pwCfg = cfg;
    pwCfg.setPassword(QStringLiteral("pass-1234"));
    pwCfg.authMode = QStringLiteral("password");
    host.applyConfig(pwCfg);

    ControllerSession c4;
    c4.connectToHost(wsUrl, cfg.machineId, QStringLiteral("pass-1234"));
    require(waitEvent(&c4, &ControllerSession::connected, [](const QString&) { return true; }), "controller 4 connected (password)");
    require(waitControllers(host, 3), "host sees 3 controllers");

    ControllerSession c5;
    c5.connectToHost(wsUrl, cfg.machineId, QStringLiteral("wrong-pass"));
    require(waitEvent(&c5, &ControllerSession::failed, [](const QString&) { return true; }), "wrong password fails");
    require(waitControllers(host, 3), "wrong password does not add controller");
    std::puts("[ok] password auth accepts correct and rejects wrong password");

    // controller leaves
    c1.cancel();
    require(waitControllers(host, 2), "host sees controller 1 leave");
    std::puts("[ok] controller disconnect removes session");

    // host stops -> remaining controllers notified
    host.stop();
    require(waitEvent(&c2, &ControllerSession::failed, [](const QString&) { return true; }), "controller 2 notified host offline");
    require(waitEvent(&c4, &ControllerSession::failed, [](const QString&) { return true; }), "controller 4 notified host offline");
    std::puts("[ok] host stop notifies controllers");

    // Switching signaling URL while the previous connection attempt is still in progress
    // must not leave a reconnect timer that aborts the new connection every 2 seconds.
    {
        AppConfig badCfg = cfg;
        badCfg.machineId = QStringLiteral("48291376");
        badCfg.signalingUrl = QStringLiteral("ws://127.0.0.1:19999/ws");
        HostSession h2;
        h2.start(badCfg);
        QEventLoop delay;
        QTimer::singleShot(400, &delay, &QEventLoop::quit);
        delay.exec();
        AppConfig goodCfg = badCfg;
        goodCfg.signalingUrl = wsUrl;
        h2.applyConfig(goodCfg);
        require(waitEvent(&h2, &HostSession::onlineChanged, [](bool on) { return on; }, 8000), "host comes online after URL switch");
        QEventLoop settle;
        QTimer::singleShot(3000, &settle, &QEventLoop::quit);
        settle.exec();
        require(h2.isOnline(), "host stays online after URL switch (no reconnect loop)");
        h2.stop();
        std::puts("[ok] URL switch during pending connect reconnects cleanly");
    }

    std::puts("integration tests passed");
    return 0;
}
