#include "mainwindow.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDateTime>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QRegularExpression>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpressionValidator>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <QWidget>

namespace {

QLabel* makeTitle(const QString& text) {
    auto* label = new QLabel(text);
    label->setObjectName(QStringLiteral("title"));
    return label;
}

QLabel* makeHint(const QString& text) {
    auto* label = new QLabel(text);
    label->setObjectName(QStringLiteral("hint"));
    label->setWordWrap(true);
    return label;
}

QFrame* makeCard(QWidget* parent = nullptr) {
    auto* card = new QFrame(parent);
    card->setObjectName(QStringLiteral("card"));
    return card;
}

}  // namespace

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    cfg_ = AppConfig::load();
    setWindowTitle(QStringLiteral("HZH Remote · 网页远程控制"));
    resize(860, 640);
    setMinimumSize(720, 560);

    host_ = new HostSession(this);
    controller_ = new ControllerSession(this);

    stack_ = new QStackedWidget(this);
    homePage_ = buildHomePage();
    hostPage_ = buildHostPage();
    controllerPage_ = buildControllerPage();
    stack_->addWidget(homePage_);
    stack_->addWidget(hostPage_);
    stack_->addWidget(controllerPage_);
    setCentralWidget(stack_);

    connect(host_, &HostSession::statusChanged, this, &MainWindow::onHostStatus);
    connect(host_, &HostSession::onlineChanged, this, &MainWindow::onHostOnline);
    connect(host_, &HostSession::keyChanged, this, &MainWindow::onHostKeyChanged);
    connect(host_, &HostSession::machineIdChanged, this, &MainWindow::onHostMachineIdChanged);
    connect(host_, &HostSession::controllersChanged, this, &MainWindow::refreshControllers);
    connect(host_, &HostSession::logMessage, this, &MainWindow::appendLog);
    connect(host_, &HostSession::signalReceived, this, [this](const QString& sessionId, const QJsonObject& data) {
        appendLog(QStringLiteral("收到信令 [%1]：%2").arg(sessionId.left(8), QString::fromUtf8(QJsonDocument(data).toJson(QJsonDocument::Compact))));
    });

    connect(controller_, &ControllerSession::statusChanged, this, &MainWindow::onControllerStatus);
    connect(controller_, &ControllerSession::connected, this, &MainWindow::onControllerConnected);
    connect(controller_, &ControllerSession::failed, this, &MainWindow::onControllerFailed);
    connect(controller_, &ControllerSession::finished, this, [this] {
        if (!controller_->isActive()) {
            connectBtn_->setEnabled(true);
            targetIdEdit_->setEnabled(true);
            secretEdit_->setEnabled(true);
            cancelBtn_->setEnabled(false);
        }
    });

    refreshControllers();
    refreshHomeStatus();
    showHome();

    // 程序启动后即注册被控端，保持在线等待连接。
    host_->start(cfg_);
}

MainWindow::~MainWindow() {
    host_->stop();
    controller_->cancel();
}

QWidget* MainWindow::buildHomePage() {
    auto* page = new QWidget;
    page->setObjectName(QStringLiteral("page"));
    auto* root = new QVBoxLayout(page);
    root->setContentsMargins(34, 30, 34, 30);
    root->setSpacing(18);

    root->addWidget(makeTitle(QStringLiteral("HZH REMOTE")));
    root->addWidget(makeHint(QStringLiteral("控制端与被控端集成在同一程序：本机 ID 固定 8 位，随机密钥每次启动/刷新生成，也可改用自定义密码。")));

    auto* roles = new QHBoxLayout;
    roles->setSpacing(16);
    auto* controllerBtn = new QPushButton(QStringLiteral("控制他人\n输入本机 ID + 密钥/密码"));
    controllerBtn->setObjectName(QStringLiteral("role"));
    controllerBtn->setMinimumHeight(110);
    auto* hostBtn = new QPushButton(QStringLiteral("允许被控\n本机 ID + 当前密钥/密码"));
    hostBtn->setObjectName(QStringLiteral("role"));
    hostBtn->setMinimumHeight(110);
    roles->addWidget(controllerBtn);
    roles->addWidget(hostBtn);
    root->addLayout(roles);

    auto* statusCard = makeCard();
    auto* statusLayout = new QVBoxLayout(statusCard);
    statusLayout->setContentsMargins(18, 16, 18, 16);
    statusLayout->setSpacing(8);
    homeHostState_ = new QLabel;
    homeHostState_->setObjectName(QStringLiteral("status"));
    homeHostState_->setWordWrap(true);
    homeStatus_ = new QLabel;
    homeStatus_->setObjectName(QStringLiteral("hint"));
    homeStatus_->setWordWrap(true);
    statusLayout->addWidget(homeHostState_);
    statusLayout->addWidget(homeStatus_);
    root->addWidget(statusCard);

    auto* settingsCard = makeCard();
    auto* settingsLayout = new QVBoxLayout(settingsCard);
    settingsLayout->setContentsMargins(18, 16, 18, 16);
    settingsLayout->setSpacing(8);
    settingsLayout->addWidget(new QLabel(QStringLiteral("信令服务器地址")));
    auto* urlRow = new QHBoxLayout;
    urlEdit_ = new QLineEdit(cfg_.signalingUrl);
    urlEdit_->setPlaceholderText(QStringLiteral("ws://127.0.0.1:8787/ws 或 wss://hzhblog.com/remote-ws"));
    auto* saveBtn = new QPushButton(QStringLiteral("保存"));
    saveBtn->setObjectName(QStringLiteral("primary"));
    urlRow->addWidget(urlEdit_, 1);
    urlRow->addWidget(saveBtn);
    settingsLayout->addLayout(urlRow);
    settingsLayout->addWidget(makeHint(QStringLiteral("本地联调用 ws://127.0.0.1:8787/ws；部署到域名后改成 wss:// 地址。保存后被控端会自动重连。")));
    root->addWidget(settingsCard);
    root->addStretch(1);

    connect(controllerBtn, &QPushButton::clicked, this, &MainWindow::showController);
    connect(hostBtn, &QPushButton::clicked, this, &MainWindow::showHost);
    connect(saveBtn, &QPushButton::clicked, this, &MainWindow::saveSettings);
    connect(urlEdit_, &QLineEdit::returnPressed, this, &MainWindow::saveSettings);
    return page;
}

QWidget* MainWindow::buildHostPage() {
    auto* page = new QWidget;
    page->setObjectName(QStringLiteral("page"));
    auto* root = new QVBoxLayout(page);
    root->setContentsMargins(30, 24, 30, 24);
    root->setSpacing(14);

    auto* top = new QHBoxLayout;
    auto* back = new QPushButton(QStringLiteral("← 返回"));
    top->addWidget(back);
    top->addWidget(makeTitle(QStringLiteral("允许被控")), 1);
    hostToggleBtn_ = new QPushButton(QStringLiteral("停止被控"));
    top->addWidget(hostToggleBtn_);
    root->addLayout(top);

    auto* codeCard = makeCard();
    auto* grid = new QGridLayout(codeCard);
    grid->setContentsMargins(18, 16, 18, 16);
    grid->setHorizontalSpacing(14);
    grid->setVerticalSpacing(8);

    grid->addWidget(new QLabel(QStringLiteral("本机 ID（固定 8 位）")), 0, 0);
    hostIdLabel_ = new QLabel(cfg_.machineId);
    hostIdLabel_->setObjectName(QStringLiteral("bigCode"));
    hostIdLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    grid->addWidget(hostIdLabel_, 1, 0);
    auto* idButtons = new QHBoxLayout;
    auto* copyIdBtn = new QPushButton(QStringLiteral("复制 ID"));
    auto* regenIdBtn = new QPushButton(QStringLiteral("换一个 ID"));
    idButtons->addWidget(copyIdBtn);
    idButtons->addWidget(regenIdBtn);
    idButtons->addStretch(1);
    grid->addLayout(idButtons, 1, 1);

    grid->addWidget(new QLabel(QStringLiteral("当前随机密钥（每次启动/刷新变化）")), 2, 0);
    hostKeyLabel_ = new QLabel(QStringLiteral("--------"));
    hostKeyLabel_->setObjectName(QStringLiteral("bigCode"));
    hostKeyLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    grid->addWidget(hostKeyLabel_, 3, 0);
    auto* keyButtons = new QHBoxLayout;
    auto* copyKeyBtn = new QPushButton(QStringLiteral("复制密钥"));
    auto* refreshKeyBtn = new QPushButton(QStringLiteral("刷新密钥"));
    keyButtons->addWidget(copyKeyBtn);
    keyButtons->addWidget(refreshKeyBtn);
    keyButtons->addStretch(1);
    grid->addLayout(keyButtons, 3, 1);
    root->addWidget(codeCard);

    auto* authCard = makeCard();
    auto* authLayout = new QVBoxLayout(authCard);
    authLayout->setContentsMargins(18, 16, 18, 16);
    authLayout->setSpacing(8);
    auto* modeRow = new QHBoxLayout;
    modeRow->addWidget(new QLabel(QStringLiteral("认证方式")));
    authModeBox_ = new QComboBox;
    authModeBox_->addItem(QStringLiteral("随机 8 位密钥（每次启动/刷新）"));
    authModeBox_->addItem(QStringLiteral("自定义密码"));
    authModeBox_->setCurrentIndex(cfg_.authMode == QStringLiteral("password") ? 1 : 0);
    modeRow->addWidget(authModeBox_, 1);
    authLayout->addLayout(modeRow);
    passwordHint_ = makeHint(QString());
    authLayout->addWidget(passwordHint_);

    passwordPanel_ = new QWidget;
    auto* pwLayout = new QGridLayout(passwordPanel_);
    pwLayout->setContentsMargins(0, 4, 0, 0);
    pwLayout->setHorizontalSpacing(10);
    pwLayout->setVerticalSpacing(8);
    passwordEdit_ = new QLineEdit;
    passwordEdit_->setEchoMode(QLineEdit::Password);
    passwordEdit_->setPlaceholderText(QStringLiteral("新密码（至少 6 位）"));
    passwordConfirmEdit_ = new QLineEdit;
    passwordConfirmEdit_->setEchoMode(QLineEdit::Password);
    passwordConfirmEdit_->setPlaceholderText(QStringLiteral("再次输入密码"));
    auto* savePwBtn = new QPushButton(QStringLiteral("保存密码"));
    savePwBtn->setObjectName(QStringLiteral("primary"));
    pwLayout->addWidget(new QLabel(QStringLiteral("密码")), 0, 0);
    pwLayout->addWidget(passwordEdit_, 0, 1);
    pwLayout->addWidget(new QLabel(QStringLiteral("确认")), 1, 0);
    pwLayout->addWidget(passwordConfirmEdit_, 1, 1);
    pwLayout->addWidget(savePwBtn, 2, 1, 1, 1, Qt::AlignLeft);
    authLayout->addWidget(passwordPanel_);
    root->addWidget(authCard);

    auto* statusCard = makeCard();
    auto* statusLayout = new QVBoxLayout(statusCard);
    statusLayout->setContentsMargins(18, 14, 18, 14);
    statusLayout->setSpacing(6);
    hostStatusLabel_ = new QLabel(QStringLiteral("准备中…"));
    hostStatusLabel_->setObjectName(QStringLiteral("status"));
    hostStatusLabel_->setWordWrap(true);
    hostModeHint_ = makeHint(QString());
    statusLayout->addWidget(hostStatusLabel_);
    statusLayout->addWidget(hostModeHint_);
    root->addWidget(statusCard);

    auto* ctrlCard = makeCard();
    auto* ctrlLayout = new QVBoxLayout(ctrlCard);
    ctrlLayout->setContentsMargins(18, 14, 18, 14);
    ctrlLayout->setSpacing(8);
    auto* ctrlTop = new QHBoxLayout;
    auto* ctrlTitle = new QLabel(QStringLiteral("已连接的控制端"));
    ctrlTitle->setObjectName(QStringLiteral("section"));
    disconnectBtn_ = new QPushButton(QStringLiteral("断开选中"));
    ctrlTop->addWidget(ctrlTitle, 1);
    ctrlTop->addWidget(disconnectBtn_);
    ctrlLayout->addLayout(ctrlTop);
    controllersList_ = new QListWidget;
    controllersList_->setMaximumHeight(110);
    ctrlLayout->addWidget(controllersList_);
    root->addWidget(ctrlCard);

    logView_ = new QPlainTextEdit;
    logView_->setReadOnly(true);
    logView_->setMaximumHeight(96);
    logView_->setPlaceholderText(QStringLiteral("事件日志…"));
    root->addWidget(logView_);

    connect(back, &QPushButton::clicked, this, &MainWindow::showHome);
    connect(hostToggleBtn_, &QPushButton::clicked, this, [this] {
        if (host_->isRunning()) stopHost();
        else startHost();
    });
    connect(copyIdBtn, &QPushButton::clicked, this, &MainWindow::copyMachineId);
    connect(copyKeyBtn, &QPushButton::clicked, this, &MainWindow::copyKey);
    connect(refreshKeyBtn, &QPushButton::clicked, this, &MainWindow::regenerateKey);
    connect(regenIdBtn, &QPushButton::clicked, this, &MainWindow::regenerateMachineId);
    connect(authModeBox_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::onAuthModeChanged);
    connect(savePwBtn, &QPushButton::clicked, this, &MainWindow::savePassword);
    connect(disconnectBtn_, &QPushButton::clicked, this, &MainWindow::disconnectSelectedController);

    updateHostModeUi();
    updatePasswordHint();
    return page;
}

QWidget* MainWindow::buildControllerPage() {
    auto* page = new QWidget;
    page->setObjectName(QStringLiteral("page"));
    auto* root = new QVBoxLayout(page);
    root->setContentsMargins(30, 24, 30, 24);
    root->setSpacing(14);

    auto* top = new QHBoxLayout;
    auto* back = new QPushButton(QStringLiteral("← 返回"));
    top->addWidget(back);
    top->addWidget(makeTitle(QStringLiteral("控制他人")), 1);
    root->addLayout(top);

    auto* formCard = makeCard();
    auto* form = new QGridLayout(formCard);
    form->setContentsMargins(18, 18, 18, 18);
    form->setHorizontalSpacing(12);
    form->setVerticalSpacing(12);

    form->addWidget(new QLabel(QStringLiteral("本机 ID")), 0, 0);
    targetIdEdit_ = new QLineEdit;
    targetIdEdit_->setMaxLength(8);
    targetIdEdit_->setPlaceholderText(QStringLiteral("被控端显示的 8 位数字 ID"));
    targetIdEdit_->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("\\d{0,8}")), targetIdEdit_));
    form->addWidget(targetIdEdit_, 0, 1);

    form->addWidget(new QLabel(QStringLiteral("密钥 / 密码")), 1, 0);
    secretEdit_ = new QLineEdit;
    secretEdit_->setEchoMode(QLineEdit::Password);
    secretEdit_->setPlaceholderText(QStringLiteral("被控端的随机 8 位密钥或自定义密码"));
    form->addWidget(secretEdit_, 1, 1);

    auto* buttons = new QHBoxLayout;
    connectBtn_ = new QPushButton(QStringLiteral("连接"));
    connectBtn_->setObjectName(QStringLiteral("primary"));
    cancelBtn_ = new QPushButton(QStringLiteral("断开"));
    cancelBtn_->setEnabled(false);
    buttons->addWidget(connectBtn_);
    buttons->addWidget(cancelBtn_);
    buttons->addStretch(1);
    form->addLayout(buttons, 2, 0, 1, 2);
    root->addWidget(formCard);

    auto* statusCard = makeCard();
    auto* statusLayout = new QVBoxLayout(statusCard);
    statusLayout->setContentsMargins(18, 16, 18, 16);
    statusLayout->setSpacing(8);
    controllerStatus_ = new QLabel(QStringLiteral("输入本机 ID 与密钥/密码后点击连接"));
    controllerStatus_->setObjectName(QStringLiteral("status"));
    controllerStatus_->setWordWrap(true);
    controllerHint_ = makeHint(QStringLiteral("密钥模式：填写被控端当前显示的 8 位随机密钥；密码模式：填写被控端设置的自定义密码。信令只转发认证挑战与 SDP/ICE，不接触密钥或密码。"));
    statusLayout->addWidget(controllerStatus_);
    statusLayout->addWidget(controllerHint_);
    root->addWidget(statusCard);
    root->addStretch(1);

    connect(back, &QPushButton::clicked, this, [this] {
        controller_->cancel();
        resetControllerUi();
        showHome();
    });
    connect(connectBtn_, &QPushButton::clicked, this, &MainWindow::startControllerConnection);
    connect(cancelBtn_, &QPushButton::clicked, this, &MainWindow::cancelControllerConnection);
    connect(secretEdit_, &QLineEdit::returnPressed, this, &MainWindow::startControllerConnection);
    return page;
}

void MainWindow::showHome() {
    refreshHomeStatus();
    stack_->setCurrentWidget(homePage_);
}

void MainWindow::showHost() {
    stack_->setCurrentWidget(hostPage_);
    updateHostModeUi();
    updatePasswordHint();
    if (!host_->isRunning()) startHost();
}

void MainWindow::showController() {
    stack_->setCurrentWidget(controllerPage_);
}

void MainWindow::refreshHomeStatus() {
    if (!homeHostState_) return;
    if (host_->isRunning()) {
        const QString mode = cfg_.authMode == QStringLiteral("password") ? QStringLiteral("自定义密码") : QStringLiteral("随机密钥");
        homeHostState_->setText(QStringLiteral("被控端：%1 · 本机 ID %2 · 认证方式：%3")
                                    .arg(host_->isOnline() ? QStringLiteral("在线") : QStringLiteral("连接信令中…"),
                                         cfg_.machineId, mode));
    } else {
        homeHostState_->setText(QStringLiteral("被控端：已停止（本机 ID %1）").arg(cfg_.machineId));
    }
}

void MainWindow::saveSettings() {
    const QString url = urlEdit_->text().trimmed();
    if (!url.startsWith(QStringLiteral("ws://")) && !url.startsWith(QStringLiteral("wss://"))) {
        homeStatus_->setText(QStringLiteral("信令地址必须以 ws:// 或 wss:// 开头"));
        return;
    }
    cfg_.signalingUrl = url;
    cfg_.save();
    host_->applyConfig(cfg_);
    homeStatus_->setText(QStringLiteral("已保存信令地址：%1").arg(url));
    refreshHomeStatus();
}

void MainWindow::startHost() {
    cfg_.signalingUrl = urlEdit_ ? urlEdit_->text().trimmed() : cfg_.signalingUrl;
    host_->start(cfg_);
    updateHostModeUi();
    refreshHomeStatus();
}

void MainWindow::stopHost() {
    host_->stop();
    updateHostModeUi();
    refreshHomeStatus();
}

void MainWindow::onHostStatus(const QString& text) {
    if (hostStatusLabel_) hostStatusLabel_->setText(text);
    if (homeStatus_ && stack_->currentWidget() == homePage_) homeStatus_->setText(text);
    refreshHomeStatus();
}

void MainWindow::onHostOnline(bool online) {
    Q_UNUSED(online);
    updateHostModeUi();
    refreshHomeStatus();
}

void MainWindow::onHostKeyChanged(const QString& key) {
    if (hostKeyLabel_) hostKeyLabel_->setText(key);
}

void MainWindow::onHostMachineIdChanged(const QString& id) {
    if (hostIdLabel_) hostIdLabel_->setText(id);
    refreshHomeStatus();
}

void MainWindow::refreshControllers() {
    if (!controllersList_) return;
    controllersList_->clear();
    const QList<ControllerEntry> list = host_->controllers();
    for (const ControllerEntry& entry : list) {
        auto* item = new QListWidgetItem(QStringLiteral("%1  ·  %2  ·  会话 %3").arg(entry.name, entry.remote, entry.sessionId.left(8)));
        item->setData(Qt::UserRole, entry.sessionId);
        controllersList_->addItem(item);
    }
    if (disconnectBtn_) disconnectBtn_->setEnabled(!list.isEmpty());
}

void MainWindow::appendLog(const QString& line) {
    if (!logView_) return;
    logView_->appendPlainText(QStringLiteral("[%1] %2").arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")), line));
}

void MainWindow::copyMachineId() {
    QApplication::clipboard()->setText(cfg_.machineId);
    appendLog(QStringLiteral("已复制本机 ID：%1").arg(cfg_.machineId));
}

void MainWindow::copyKey() {
    QApplication::clipboard()->setText(host_->currentKey());
    appendLog(QStringLiteral("已复制当前密钥"));
}

void MainWindow::regenerateKey() {
    host_->regenerateKey();
}

void MainWindow::regenerateMachineId() {
    host_->regenerateMachineId();
    appendLog(QStringLiteral("本机 ID 已更换为 %1").arg(cfg_.machineId));
    cfg_.machineId = host_->machineId();
    refreshHomeStatus();
}

void MainWindow::onAuthModeChanged(int index) {
    cfg_.authMode = (index == 1) ? QStringLiteral("password") : QStringLiteral("key");
    cfg_.save();
    host_->applyConfig(cfg_);
    updateHostModeUi();
    updatePasswordHint();
    refreshHomeStatus();
    appendLog(QStringLiteral("认证方式切换为：%1").arg(cfg_.authMode == QStringLiteral("password") ? QStringLiteral("自定义密码") : QStringLiteral("随机密钥")));
}

void MainWindow::savePassword() {
    const QString pw = passwordEdit_->text();
    const QString confirm = passwordConfirmEdit_->text();
    if (pw.size() < 6) {
        passwordHint_->setText(QStringLiteral("密码至少 6 位"));
        return;
    }
    if (pw != confirm) {
        passwordHint_->setText(QStringLiteral("两次输入的密码不一致"));
        return;
    }
    cfg_.setPassword(pw);
    cfg_.authMode = QStringLiteral("password");
    cfg_.save();
    host_->applyConfig(cfg_);
    passwordEdit_->clear();
    passwordConfirmEdit_->clear();
    updatePasswordHint();
    refreshHomeStatus();
    appendLog(QStringLiteral("自定义密码已更新（本机只保存 salt 与 PBKDF2 校验值）"));
}

void MainWindow::disconnectSelectedController() {
    const QListWidgetItem* item = controllersList_->currentItem();
    if (!item) return;
    host_->disconnectController(item->data(Qt::UserRole).toString());
}

void MainWindow::startControllerConnection() {
    // 同步首页输入框里的信令地址（用户可能改了地址但没点保存）
    if (urlEdit_) {
        const QString url = urlEdit_->text().trimmed();
        if (!url.startsWith(QStringLiteral("ws://")) && !url.startsWith(QStringLiteral("wss://"))) {
            controllerStatus_->setText(QStringLiteral("信令地址必须以 ws:// 或 wss:// 开头，请返回首页填写"));
            return;
        }
        if (url != cfg_.signalingUrl) {
            cfg_.signalingUrl = url;
            cfg_.save();
        }
    }
    const QString id = targetIdEdit_->text().trimmed();
    const QString secret = secretEdit_->text();
    if (id.size() != 8) {
        controllerStatus_->setText(QStringLiteral("请输入 8 位本机 ID"));
        return;
    }
    if (secret.isEmpty()) {
        controllerStatus_->setText(QStringLiteral("请输入密钥或密码"));
        return;
    }
    targetIdEdit_->setEnabled(false);
    secretEdit_->setEnabled(false);
    connectBtn_->setEnabled(false);
    cancelBtn_->setEnabled(true);
    controllerStatus_->setText(QStringLiteral("正在连接 %1 …").arg(cfg_.signalingUrl));
    controller_->connectToHost(cfg_.signalingUrl, id, secret);
}

void MainWindow::cancelControllerConnection() {
    controller_->cancel();
    resetControllerUi();
}

void MainWindow::onControllerStatus(const QString& text) {
    if (controllerStatus_) controllerStatus_->setText(text);
}

void MainWindow::onControllerConnected(const QString& sessionId) {
    Q_UNUSED(sessionId);
    connectBtn_->setEnabled(false);
    cancelBtn_->setEnabled(true);
    appendLog(QStringLiteral("控制端已连接：%1").arg(sessionId.left(8)));
}

void MainWindow::onControllerFailed(const QString& message) {
    Q_UNUSED(message);
    resetControllerUi();
}

void MainWindow::resetControllerUi() {
    if (!connectBtn_) return;
    targetIdEdit_->setEnabled(true);
    secretEdit_->setEnabled(true);
    connectBtn_->setEnabled(true);
    cancelBtn_->setEnabled(false);
}

void MainWindow::updateHostModeUi() {
    if (!hostToggleBtn_) return;
    hostToggleBtn_->setText(host_->isRunning() ? QStringLiteral("停止被控") : QStringLiteral("开始被控"));
    if (hostModeHint_) {
        const QString mode = cfg_.authMode == QStringLiteral("password") ? QStringLiteral("自定义密码") : QStringLiteral("随机 8 位密钥");
        hostModeHint_->setText(QStringLiteral("当前认证方式：%1。控制端需要输入本机 ID + %1；支持同时接入多个控制端。").arg(mode));
    }
}

void MainWindow::updatePasswordHint() {
    if (!passwordPanel_ || !passwordHint_) return;
    const bool passwordMode = cfg_.authMode == QStringLiteral("password");
    passwordPanel_->setVisible(passwordMode);
    if (!passwordMode) {
        passwordHint_->setText(QStringLiteral("当前使用随机 8 位密钥：每次启动或点击“刷新密钥”都会变化，控制端需输入最新密钥。"));
    } else if (cfg_.hasPassword()) {
        passwordHint_->setText(QStringLiteral("已设置自定义密码（本机只保存 salt 与 PBKDF2 校验值，信令服务器看不到密码）。"));
    } else {
        passwordHint_->setText(QStringLiteral("尚未设置密码：请在下方输入并保存密码，否则连接请求会被拒绝。"));
    }
}
