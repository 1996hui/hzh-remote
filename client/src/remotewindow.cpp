#include "remotewindow.h"

#include "logging.h"
#include "remoteview.h"

#include <QCloseEvent>
#include <QHBoxLayout>
#include <QKeySequence>
#include <QLabel>
#include <QPushButton>
#include <QShortcut>
#include <QVBoxLayout>

namespace {

QString formatElapsed(qint64 seconds) {
    const qint64 h = seconds / 3600;
    const qint64 m = (seconds % 3600) / 60;
    const qint64 s = seconds % 60;
    return QStringLiteral("%1:%2:%3")
        .arg(h, 2, 10, QLatin1Char('0'))
        .arg(m, 2, 10, QLatin1Char('0'))
        .arg(s, 2, 10, QLatin1Char('0'));
}

}  // namespace

RemoteWindow::RemoteWindow(QWidget* parent) : QWidget(parent, Qt::Window) {
    setWindowTitle(QStringLiteral("HZH Remote · 远程桌面"));
    resize(1024, 640);
    setMinimumSize(640, 420);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto* bar = new QWidget(this);
    bar->setObjectName(QStringLiteral("remoteBar"));
    auto* barLayout = new QHBoxLayout(bar);
    barLayout->setContentsMargins(12, 6, 12, 6);
    barLayout->setSpacing(14);

    statusLabel_ = new QLabel(QStringLiteral("● 未连接"), bar);
    statusLabel_->setObjectName(QStringLiteral("remoteStatus"));
    pingLabel_ = new QLabel(QStringLiteral("延迟 -- ms"), bar);
    pingLabel_->setObjectName(QStringLiteral("remoteStat"));
    timeLabel_ = new QLabel(QStringLiteral("时长 00:00:00"), bar);
    timeLabel_->setObjectName(QStringLiteral("remoteStat"));
    streamLabel_ = new QLabel(QStringLiteral("画面 --"), bar);
    streamLabel_->setObjectName(QStringLiteral("remoteStat"));

    barLayout->addWidget(statusLabel_);
    barLayout->addWidget(pingLabel_);
    barLayout->addWidget(timeLabel_);
    barLayout->addWidget(streamLabel_);
    barLayout->addStretch(1);

    auto* sendClipBtn = new QPushButton(QStringLiteral("发送剪贴板"), bar);
    sendClipBtn->setToolTip(QStringLiteral("把本机剪贴板文本发送到被控端"));
    auto* fetchClipBtn = new QPushButton(QStringLiteral("获取被控端剪贴板"), bar);
    fetchClipBtn->setToolTip(QStringLiteral("读取被控端剪贴板文本到本机"));
    fullscreenBtn_ = new QPushButton(QStringLiteral("全屏 (F11)"), bar);
    fullscreenBtn_->setObjectName(QStringLiteral("primary"));
    disconnectBtn_ = new QPushButton(QStringLiteral("断开"), bar);
    barLayout->addWidget(sendClipBtn);
    barLayout->addWidget(fetchClipBtn);
    barLayout->addWidget(fullscreenBtn_);
    barLayout->addWidget(disconnectBtn_);
    root->addWidget(bar);

    view_ = new RemoteView(this);
    view_->setObjectName(QStringLiteral("remoteView"));
    root->addWidget(view_, 1);

    connect(fullscreenBtn_, &QPushButton::clicked, this, [this] {
        toggleFullscreen();
        if (view_) view_->setFocus();
    });
    connect(disconnectBtn_, &QPushButton::clicked, this, &RemoteWindow::disconnectRequested);
    connect(sendClipBtn, &QPushButton::clicked, this, [this] {
        emit sendClipboardRequested();
        if (view_) view_->setFocus();
    });
    connect(fetchClipBtn, &QPushButton::clicked, this, [this] {
        emit fetchClipboardRequested();
        if (view_) view_->setFocus();
    });

    // F11 toggles fullscreen; Esc is intentionally NOT captured so it can be sent to the host.
    auto* fsShortcut = new QShortcut(QKeySequence(Qt::Key_F11), this);
    connect(fsShortcut, &QShortcut::activated, this, &RemoteWindow::toggleFullscreen);
}

void RemoteWindow::setPeerTitle(const QString& text) {
    setWindowTitle(QStringLiteral("HZH Remote · 远程桌面 · %1").arg(text));
}

void RemoteWindow::setStatusText(const QString& text) {
    if (statusLabel_) statusLabel_->setText(text);
}

void RemoteWindow::setPingMs(int ms) {
    if (!pingLabel_) return;
    if (ms < 0) {
        pingLabel_->setText(QStringLiteral("延迟 -- ms"));
        pingLabel_->setStyleSheet(QString());
        return;
    }
    pingLabel_->setText(QStringLiteral("延迟 %1 ms").arg(ms));
    const QString color = ms <= 80 ? QStringLiteral("#00ffaa") : (ms <= 200 ? QStringLiteral("#ffd166") : QStringLiteral("#ff6b6b"));
    pingLabel_->setStyleSheet(QStringLiteral("color:%1;").arg(color));
}

void RemoteWindow::setElapsedSeconds(qint64 seconds) {
    if (timeLabel_) timeLabel_->setText(QStringLiteral("时长 %1").arg(formatElapsed(seconds)));
}

void RemoteWindow::setStreamInfo(int width, int height, double fps, double kbps) {
    if (!streamLabel_) return;
    if (width <= 0 || height <= 0) {
        streamLabel_->setText(QStringLiteral("画面 --"));
        return;
    }
    streamLabel_->setText(QStringLiteral("画面 %1×%2 · %3 fps · %4 kbps")
                              .arg(width).arg(height).arg(fps, 0, 'f', 1).arg(kbps, 0, 'f', 0));
}

void RemoteWindow::toggleFullscreen() {
    if (isFullScreen()) {
        showNormal();
    } else {
        showFullScreen();
    }
    updateFullscreenButton();
}

void RemoteWindow::showWindowed() {
    if (isFullScreen()) showNormal();
    updateFullscreenButton();
}

void RemoteWindow::updateFullscreenButton() {
    if (fullscreenBtn_) fullscreenBtn_->setText(isFullScreen() ? QStringLiteral("窗口化 (F11)") : QStringLiteral("全屏 (F11)"));
}

void RemoteWindow::closeEvent(QCloseEvent* event) {
    Log::info(QStringLiteral("UI"), QStringLiteral("远程窗口被关闭"));
    event->accept();
    emit userClosed();
}

void RemoteWindow::changeEvent(QEvent* event) {
    if (event->type() == QEvent::ActivationChange && !isActiveWindow()) {
        emit deactivated();
    }
    QWidget::changeEvent(event);
}
