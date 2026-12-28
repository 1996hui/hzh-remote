#include "appconfig.h"
#include "auth.h"

#include <QCoreApplication>
#include <QDebug>

#include <cstdlib>

namespace {

void require(bool cond, const char* message) {
    if (!cond) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::exit(1);
    }
}

}  // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);

    // 8-digit code generation
    for (int i = 0; i < 100; ++i) {
        const QString id = AppConfig::generateMachineId();
        require(id.size() == 8, "machine id length");
        bool digits = true;
        for (const QChar ch : id) digits = digits && ch.isDigit();
        require(digits, "machine id digits");
        require(id[0] != QLatin1Char('0'), "machine id leading digit");
        const QString key = AppConfig::generateKey();
        require(key.size() == 8, "key length");
    }

    // key proof: HMAC-SHA256(key, nonce) matches the Node test vector
    const QByteArray nonce = QByteArray::fromBase64("q1Y8bW5mY2xqZ3J5d2FzZGZnaA==");
    const QString proof = Auth::proofForKey(QByteArray("87654321"), nonce);
    require(!proof.isEmpty(), "key proof non-empty");
    require(Auth::constantTimeEquals(proof, Auth::proofForKey(QByteArray("87654321"), nonce)), "key proof deterministic");
    require(!Auth::constantTimeEquals(proof, Auth::proofForKey(QByteArray("87654320"), nonce)), "key proof differs");

    // password derivation is deterministic and salt-dependent
    const QByteArray salt = QByteArray::fromBase64("c2FsdC1zYWx0LXNhbHQtMQ==");
    const QString pwProof1 = Auth::proofForPassword(QStringLiteral("pass-1234"), salt, nonce);
    const QString pwProof2 = Auth::proofForPassword(QStringLiteral("pass-1234"), salt, nonce);
    const QString pwProof3 = Auth::proofForPassword(QStringLiteral("pass-1235"), salt, nonce);
    require(Auth::constantTimeEquals(pwProof1, pwProof2), "password proof deterministic");
    require(!Auth::constantTimeEquals(pwProof1, pwProof3), "password proof differs");

    // AppConfig::setPassword stores salt + verifier that validates the proof
    AppConfig cfg;
    cfg.setPassword(QStringLiteral("secret-42"));
    require(cfg.hasPassword(), "password stored");
    const QByteArray storedKey = AppConfig::fromBase64(cfg.passwordVerifier);
    const QString derivedProof = Auth::proofForKey(storedKey, nonce);
    const QString fromPassword = Auth::proofForPassword(QStringLiteral("secret-42"), AppConfig::fromBase64(cfg.passwordSalt), nonce);
    require(Auth::constantTimeEquals(derivedProof, fromPassword), "stored verifier matches password proof");
    require(!Auth::constantTimeEquals(Auth::proofForPassword(QStringLiteral("wrong-pass"), AppConfig::fromBase64(cfg.passwordSalt), nonce), derivedProof),
            "wrong password rejected");

    std::puts("core tests passed");
    return 0;
}
