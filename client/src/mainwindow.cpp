#include "mainwindow.h"

#include "logging.h"
#include "remotewindow.h"
#include "remoteview.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QRegularExpression>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpressionValidator>
#include <QScrollArea>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <QWidget>

namespace {

QScrollArea* wrapScroll(QWidget* content) {
    auto* area = new QScrollArea;
    area->setObjectName(QStringLiteral("pageScroll"));
    area->setWidgetResizable(true);
    area->setFrameShape(QFrame::NoFrame);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    area->setWidget(content);
    return area;
}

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

// True when the Annex-B access unit contains an IDR slice (NAL type 5).
bool isKeyframe(const QByteArray& annexb) {
    const auto* p = reinterpret_cast<const uint8_t*>(annexb.constData());
    const int n = annexb.size();
    int i = 0;
    while (i + 3 < n) {
        int scLen = 0;
        if (p[i] == 0 && p[i + 1] == 0 && p[i + 2] == 1) {
            scLen = 3;
        } else if (i + 4 <= n && p[i] == 0 && p[i + 1] == 0 && p[i + 2] == 0 && p[i + 3] == 1) {
            scLen = 4;
        }
        if (scLen == 0) {
            ++i;
            continue;
        }
        if (i + scLen < n) {
            const int nalType = p[i + scLen] & 0x1F;
            if (nalType == 5) return true;
            if (nalType == 1) return false;
        }
        i += scLen + 1;
    }
    return false;
}

}  // namespace

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    cfg_ = AppConfig::load();
    setWindowTitle(QStringLiteral("HZH Remote · 网页远程控制"));
    resize(980, 760);
    setMinimumSize(760, 600);

    host_ = new HostSession(this);
    controller_ = new ControllerSession(this);
    remoteWindow_ = new RemoteWindow();

    stack_ = new QStackedWidget(this);
    homePage_ = buildHomePage();
    hostPage_ = buildHostPage();
    controllerPage_ = buildControllerPage();
    homeScroll_ = wrapScroll(homePage_);
    hostScroll_ = wrapScroll(hostPage_);
    controllerScroll_ = wrapScroll(controllerPage_);
    stack_->addWidget(homeScroll_);
    stack_->addWidget(hostScroll_);
    stack_->addWidget(controllerScroll_);
    setCentralWidget(stack_);

    // Remote window toolbar / view signals
    connect(remoteWindow_, &RemoteWindow::disconnectRequested, this, &MainWindow::cancelControllerConnection);
    connect(remoteWindow_, &RemoteWindow::userClosed, this, &MainWindow::onRemoteWindowClosed);
    connect(remoteWindow_, &RemoteWindow::sendClipboardRequested, this, &MainWindow::sendClipboardToHost);
    connect(remoteWindow_, &RemoteWindow::fetchClipboardRequested, this, &MainWindow::requestHostClipboard);
    connect(remoteWindow_, &RemoteWindow::deactivated, this, &MainWindow::onRemoteDeactivated);
    // Low-level keyboard hook: route every key while the remote window is foreground.
    remoteWindow_->show();
    remoteWindow_->hide();  // materialize the native HWND
    keyboardHook_.setTargetWindow(static_cast<quintptr>(remoteWindow_->winId()));
    connect(&keyboardHook_, &KeyboardHook::keyEvent, this, &MainWindow::onKeyboardHookKey);
    RemoteView* view = remoteWindow_->view();
    connect(view, &RemoteView::pointerMoved, this, [this](double nx, double ny) {
        sendInput({{QStringLiteral("type"), QStringLiteral("input")},
                   {QStringLiteral("kind"), QStringLiteral("move")},
                   {QStringLiteral("x"), nx}, {QStringLiteral("y"), ny}});
    });
    connect(view, &RemoteView::buttonClicked, this, [this](int button, bool down) {
        if (down) pressedMouseButtons_.insert(button);
        else pressedMouseButtons_.remove(button);
        sendInput({{QStringLiteral("type"), QStringLiteral("input")},
                   {QStringLiteral("kind"), QStringLiteral("button")},
                   {QStringLiteral("button"), button}, {QStringLiteral("down"), down}});
    });
    connect(view, &RemoteView::wheelScrolled, this, [this](int delta) {
        sendInput({{QStringLiteral("type"), QStringLiteral("input")},
                   {QStringLiteral("kind"), QStringLiteral("wheel")},
                   {QStringLiteral("delta"), delta}});
    });
    connect(view, &RemoteView::keyToggled, this, [this](int vk, bool down) {
        sendInput({{QStringLiteral("type"), QStringLiteral("input")},
                   {QStringLiteral("kind"), QStringLiteral("key")},
                   {QStringLiteral("vk"), vk}, {QStringLiteral("down"), down}});
    });

    connect(host_, &HostSession::statusChanged, this, &MainWindow::onHostStatus);
    connect(host_, &HostSession::onlineChanged, this, &MainWindow::onHostOnline);
    connect(host_, &HostSession::keyChanged, this, &MainWindow::onHostKeyChanged);
    connect(host_, &HostSession::machineIdChanged, this, &MainWindow::onHostMachineIdChanged);
    connect(host_, &HostSession::controllersChanged, this, &MainWindow::refreshControllers);
    connect(host_, &HostSession::logMessage, this, &MainWindow::appendLog);
    connect(host_, &HostSession::signalReceived, this, &MainWindow::onHostSignal);
    connect(&capture_, &CaptureEngine::errorOccurred, this, [this](const QString& msg) {
        appendLog(QStringLiteral("采集错误：%1").arg(msg));
    });
    connect(&audioCapture_, &AudioCapture::errorOccurred, this, [this](const QString& msg) {
        appendLog(QStringLiteral("音频采集错误：%1").arg(msg));
    });

    connect(controller_, &ControllerSession::statusChanged, this, &MainWindow::onControllerStatus);
    connect(controller_, &ControllerSession::connected, this, &MainWindow::onControllerConnected);
    connect(controller_, &ControllerSession::failed, this, &MainWindow::onControllerFailed);
    connect(controller_, &ControllerSession::plaintextFallbackRequested, this, &MainWindow::onPlaintextFallback);
    connect(controller_, &ControllerSession::signalReceived, this, &MainWindow::onControllerSignal);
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

    Log::info(QStringLiteral("UI"), QStringLiteral("配置：本机 ID=%1 认证方式=%2 信令地址=%3 设备名=%4 已设密码=%5")
                                       .arg(cfg_.machineId, cfg_.authMode, cfg_.signalingUrl, cfg_.deviceName,
                                            cfg_.hasPassword() ? QStringLiteral("是") : QStringLiteral("否")));
    Log::info(QStringLiteral("UI"), QStringLiteral("日志文件：%1").arg(Log::logFilePath()));

    statsTimer_.setInterval(5000);
    connect(&statsTimer_, &QTimer::timeout, this, &MainWindow::logMediaStats);
    statsTimer_.start();

    pingTimer_.setInterval(1000);
    connect(&pingTimer_, &QTimer::timeout, this, [this] {
        if (controller_ && controller_->isActive()) {
            controller_->sendSignal({
                {QStringLiteral("type"), QStringLiteral("ping")},
                {QStringLiteral("t"), QDateTime::currentMSecsSinceEpoch()},
            });
        }
    });
    clockTimer_.setInterval(1000);
    connect(&clockTimer_, &QTimer::timeout, this, [this] {
        if (!remoteWindow_) return;
        remoteWindow_->setElapsedSeconds(connectedTimer_.elapsed() / 1000);
        const double secs = 1.0;
        const double fps = rxFrameAccum_ / secs;
        const double kbps = rxBytesAccum_ * 8.0 / 1000.0 / secs;
        remoteWindow_->setStreamInfo(lastFrameW_, lastFrameH_, fps, kbps);
        rxFrameAccum_ = 0;
        rxBytesAccum_ = 0;
    });

    // 程序启动后即注册被控端，保持在线等待连接。
    host_->start(cfg_);
}

MainWindow::~MainWindow() {
    host_->stop();
    controller_->cancel();
    if (remoteWindow_) {
        remoteWindow_->hide();
        delete remoteWindow_;
        remoteWindow_ = nullptr;
    }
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

    auto* logRow = new QHBoxLayout;
    auto* logPathLabel = new QLabel(QStringLiteral("日志：%1").arg(Log::logFilePath()));
    logPathLabel->setObjectName(QStringLiteral("hint"));
    logPathLabel->setWordWrap(true);
    logPathLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto* openLogBtn = new QPushButton(QStringLiteral("打开日志目录"));
    logRow->addWidget(logPathLabel, 1);
    logRow->addWidget(openLogBtn);
    settingsLayout->addLayout(logRow);
    connect(openLogBtn, &QPushButton::clicked, this, [] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(Log::logDir()));
    });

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
    hostIdLabel_->setMinimumHeight(46);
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
    hostKeyLabel_->setMinimumHeight(46);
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

    form->addWidget(new QLabel(QStringLiteral("备注名称")), 2, 0);
    aliasEdit_ = new QLineEdit;
    aliasEdit_->setMaxLength(32);
    aliasEdit_->setPlaceholderText(QStringLiteral("可选，例如「家中台式机」"));
    form->addWidget(aliasEdit_, 2, 1);

    rememberDeviceBox_ = new QCheckBox(QStringLiteral("记住此设备（保存 ID 与密钥/密码，下次点设备卡片直接连接）"));
    rememberDeviceBox_->setChecked(true);
    form->addWidget(rememberDeviceBox_, 3, 0, 1, 2);

    auto* buttons = new QHBoxLayout;
    connectBtn_ = new QPushButton(QStringLiteral("连接"));
    connectBtn_->setObjectName(QStringLiteral("primary"));
    cancelBtn_ = new QPushButton(QStringLiteral("断开"));
    cancelBtn_->setEnabled(false);
    buttons->addWidget(connectBtn_);
    buttons->addWidget(cancelBtn_);
    buttons->addStretch(1);
    form->addLayout(buttons, 4, 0, 1, 2);
    root->addWidget(formCard);

    // 已保存的设备（含别名与凭据，点击即可连接）
    auto* savedCard = makeCard();
    auto* savedLayout = new QVBoxLayout(savedCard);
    savedLayout->setContentsMargins(16, 12, 16, 12);
    savedLayout->setSpacing(8);
    auto* savedTitleRow = new QHBoxLayout;
    auto* savedTitle = new QLabel(QStringLiteral("已保存的设备"));
    savedTitle->setObjectName(QStringLiteral("section"));
    savedTitleRow->addWidget(savedTitle, 1);
    aliasDeviceBtn_ = new QPushButton(QStringLiteral("改备注"));
    removeDeviceBtn_ = new QPushButton(QStringLiteral("删除"));
    savedTitleRow->addWidget(aliasDeviceBtn_);
    savedTitleRow->addWidget(removeDeviceBtn_);
    savedLayout->addLayout(savedTitleRow);
    savedDevicesList_ = new QListWidget;
    savedDevicesList_->setMaximumHeight(130);
    savedLayout->addWidget(savedDevicesList_);
    savedLayout->addWidget(makeHint(QStringLiteral("双击设备或点「连接」直接登录；仅保存到本机，不会上传。若输入的是自定义密码，也会一并记住。")));
    root->addWidget(savedCard);

    // 画质 / 分辨率 / 帧率设置（控制端下发到被控端）
    auto* qualityCard = makeCard();
    auto* qLayout = new QGridLayout(qualityCard);
    qLayout->setContentsMargins(16, 12, 16, 12);
    qLayout->setHorizontalSpacing(10);
    qLayout->setVerticalSpacing(8);
    qLayout->addWidget(new QLabel(QStringLiteral("分辨率")), 0, 0);
    resolutionBox_ = new QComboBox;
    resolutionBox_->addItem(QStringLiteral("1920 × 1080"), 0x07800438);
    resolutionBox_->addItem(QStringLiteral("1280 × 720"), 0x050002D0);
    resolutionBox_->addItem(QStringLiteral("960 × 540"), 0x03C0021C);
    resolutionBox_->addItem(QStringLiteral("640 × 360"), 0x02800168);
    resolutionBox_->setCurrentIndex(2);
    qLayout->addWidget(resolutionBox_, 0, 1);

    qLayout->addWidget(new QLabel(QStringLiteral("帧率")), 0, 2);
    fpsBox_ = new QComboBox;
    fpsBox_->addItem(QStringLiteral("8 fps"), 8);
    fpsBox_->addItem(QStringLiteral("12 fps"), 12);
    fpsBox_->addItem(QStringLiteral("18 fps"), 18);
    fpsBox_->addItem(QStringLiteral("24 fps"), 24);
    fpsBox_->addItem(QStringLiteral("30 fps"), 30);
    fpsBox_->setCurrentIndex(1);
    qLayout->addWidget(fpsBox_, 0, 3);

    qLayout->addWidget(new QLabel(QStringLiteral("画质")), 1, 0);
    qualityBox_ = new QComboBox;
    qualityBox_->addItem(QStringLiteral("高 (CRF 20)"), 20);
    qualityBox_->addItem(QStringLiteral("中 (CRF 26)"), 26);
    qualityBox_->addItem(QStringLiteral("流畅 (CRF 32)"), 32);
    qualityBox_->setCurrentIndex(1);
    qLayout->addWidget(qualityBox_, 1, 1);
    applyQualityBtn_ = new QPushButton(QStringLiteral("应用画质"));
    applyQualityBtn_->setObjectName(QStringLiteral("primary"));
    qLayout->addWidget(applyQualityBtn_, 1, 2);
    streamInfo_ = new QLabel(QStringLiteral("未连接"));
    streamInfo_->setObjectName(QStringLiteral("hint"));
    qLayout->addWidget(streamInfo_, 1, 3);
    root->addWidget(qualityCard);

    // 远端画面在独立窗口显示（支持全屏、延迟/状态/连接时长，不遮挡画面）
    auto* viewerHintCard = makeCard();
    auto* viewerHintLayout = new QVBoxLayout(viewerHintCard);
    viewerHintLayout->setContentsMargins(18, 14, 18, 14);
    viewerHintLayout->setSpacing(6);
    auto* viewerHintTitle = new QLabel(QStringLiteral("远端画面窗口"));
    viewerHintTitle->setObjectName(QStringLiteral("section"));
    viewerHintLayout->addWidget(viewerHintTitle);
    viewerHintLayout->addWidget(makeHint(QStringLiteral("连接成功后会自动弹出独立的远程桌面窗口：顶部显示连接状态、延迟、连接时长与画面码率，可切换全屏（F11）或窗口化，工具栏在画面之外不会遮挡画面。")));
    root->addWidget(viewerHintCard);

    auto* statusCard = makeCard();
    auto* statusLayout = new QVBoxLayout(statusCard);
    statusLayout->setContentsMargins(18, 12, 18, 12);
    statusLayout->setSpacing(6);
    controllerStatus_ = new QLabel(QStringLiteral("输入本机 ID 与密钥/密码后点击连接"));
    controllerStatus_->setObjectName(QStringLiteral("status"));
    controllerStatus_->setWordWrap(true);
    statusLayout->addWidget(controllerStatus_);
    root->addWidget(statusCard);

    connect(back, &QPushButton::clicked, this, [this] {
        controller_->cancel();
        stopControllerMedia();
        resetControllerUi();
        showHome();
    });
    connect(connectBtn_, &QPushButton::clicked, this, &MainWindow::startControllerConnection);
    connect(cancelBtn_, &QPushButton::clicked, this, &MainWindow::cancelControllerConnection);
    connect(secretEdit_, &QLineEdit::returnPressed, this, &MainWindow::startControllerConnection);
    connect(applyQualityBtn_, &QPushButton::clicked, this, &MainWindow::applyQualitySettings);
    connect(savedDevicesList_, &QListWidget::itemDoubleClicked, this, &MainWindow::onSavedDeviceActivated);
    connect(aliasDeviceBtn_, &QPushButton::clicked, this, &MainWindow::aliasSelectedDevice);
    connect(removeDeviceBtn_, &QPushButton::clicked, this, &MainWindow::removeSelectedDevice);
    refreshSavedDevices();
    return page;
}

void MainWindow::showHome() {
    refreshHomeStatus();
    stack_->setCurrentWidget(homeScroll_);
}

void MainWindow::showHost() {
    stack_->setCurrentWidget(hostScroll_);
    updateHostModeUi();
    updatePasswordHint();
    if (!host_->isRunning()) startHost();
}

void MainWindow::showController() {
    stack_->setCurrentWidget(controllerScroll_);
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
    Log::info(QStringLiteral("UI"), QStringLiteral("保存信令地址：%1 → %2").arg(cfg_.signalingUrl, url));
    cfg_.signalingUrl = url;
    cfg_.save();
    host_->applyConfig(cfg_);
    homeStatus_->setText(QStringLiteral("已保存信令地址：%1").arg(url));
    refreshHomeStatus();
}

void MainWindow::startHost() {
    cfg_.signalingUrl = urlEdit_ ? urlEdit_->text().trimmed() : cfg_.signalingUrl;
    Log::info(QStringLiteral("UI"), QStringLiteral("点击开始被控：%1").arg(cfg_.signalingUrl));
    host_->start(cfg_);
    updateHostModeUi();
    refreshHomeStatus();
}

void MainWindow::stopHost() {
    Log::info(QStringLiteral("UI"), QStringLiteral("点击停止被控"));
    host_->stop();
    stopHostMedia();
    updateHostModeUi();
    refreshHomeStatus();
}

void MainWindow::onHostStatus(const QString& text) {
    Log::info(QStringLiteral("Host"), QStringLiteral("状态：%1").arg(text));
    if (hostStatusLabel_) hostStatusLabel_->setText(text);
    if (homeStatus_ && stack_->currentWidget() == homeScroll_) homeStatus_->setText(text);
    refreshHomeStatus();
    maybeSuggestHostPlaintext(text);
}

void MainWindow::maybeSuggestHostPlaintext(const QString& statusText) {
    if (hostPlaintextPrompted_) return;
    if (!statusText.contains(QStringLiteral("信令连接异常"))) return;
    if (!cfg_.signalingUrl.startsWith(QStringLiteral("wss://"))) return;
    hostPlaintextPrompted_ = true;
    const QString suggested = plaintextFallbackUrl(cfg_.signalingUrl);
    if (suggested.isEmpty()) return;
    Log::info(QStringLiteral("UI"), QStringLiteral("被控端 wss 连接失败，弹窗询问是否切换明文：%1").arg(suggested));
    const auto reply = QMessageBox::question(
        this,
        QStringLiteral("被控端无法连接信令服务器"),
        QStringLiteral("加密连接（wss://）失败，可能是本地网络或代理拦截了 TLS 握手。\n\n"
                       "是否让被控端改用明文 WebSocket 重连？\n  %1\n\n"
                       "认证仍使用挑战-应答，密钥/密码不会明文传输。").arg(suggested),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
    Log::info(QStringLiteral("UI"), QStringLiteral("被控端明文切换弹窗选择：%1").arg(reply == QMessageBox::Yes ? QStringLiteral("是") : QStringLiteral("否")));
    if (reply != QMessageBox::Yes) return;
    if (urlEdit_) urlEdit_->setText(suggested);
    cfg_.signalingUrl = suggested;
    cfg_.save();
    host_->applyConfig(cfg_);
    appendLog(QStringLiteral("被控端已切换到明文模式：%1").arg(suggested));
    refreshHomeStatus();
}

void MainWindow::onHostOnline(bool online) {
    Log::info(QStringLiteral("Host"), QStringLiteral("在线状态：%1").arg(online ? QStringLiteral("在线") : QStringLiteral("离线")));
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
    // 所有控制端都断开后停止本机采集，避免空转
    if (list.isEmpty()) {
        capture_.stop();
        audioCapture_.stop();
    }
}

void MainWindow::appendLog(const QString& line) {
    Log::info(QStringLiteral("Event"), line);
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
    Log::info(QStringLiteral("UI"), QStringLiteral("刷新随机密钥"));
    host_->regenerateKey();
}

void MainWindow::regenerateMachineId() {
    host_->regenerateMachineId();
    Log::info(QStringLiteral("UI"), QStringLiteral("更换本机 ID → %1").arg(host_->machineId()));
    appendLog(QStringLiteral("本机 ID 已更换为 %1").arg(cfg_.machineId));
    cfg_.machineId = host_->machineId();
    refreshHomeStatus();
}

void MainWindow::onAuthModeChanged(int index) {
    cfg_.authMode = (index == 1) ? QStringLiteral("password") : QStringLiteral("key");
    Log::info(QStringLiteral("UI"), QStringLiteral("切换认证方式 → %1").arg(cfg_.authMode));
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
    Log::info(QStringLiteral("UI"), QStringLiteral("已设置自定义密码（不记录明文）"));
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
    Log::info(QStringLiteral("UI"), QStringLiteral("开始连接：信令=%1 目标 ID=%2 密钥长度=%3")
                                       .arg(cfg_.signalingUrl, id).arg(secret.size()));
    // 记住本次凭据（仅认证成功后落盘）
    pendingDevice_.machineId = id;
    pendingDevice_.secret = secret;
    pendingDevice_.alias = aliasEdit_ ? aliasEdit_->text().trimmed() : QString();
    pendingDevice_.authMode = controller_->authModeHint();
    hasPendingDevice_ = rememberDeviceBox_ ? rememberDeviceBox_->isChecked() : false;
    targetIdEdit_->setEnabled(false);
    secretEdit_->setEnabled(false);
    connectBtn_->setEnabled(false);
    cancelBtn_->setEnabled(true);
    controllerStatus_->setText(QStringLiteral("正在连接 %1 …").arg(cfg_.signalingUrl));
    controller_->connectToHost(cfg_.signalingUrl, id, secret);
}

void MainWindow::cancelControllerConnection() {
    Log::info(QStringLiteral("UI"), QStringLiteral("用户点击断开控制"));
    controller_->cancel();
    stopControllerMedia();
    resetControllerUi();
    if (streamInfo_) streamInfo_->setText(QStringLiteral("未连接"));
}

void MainWindow::onControllerStatus(const QString& text) {
    Log::info(QStringLiteral("Controller"), QStringLiteral("状态：%1").arg(text));
    if (controllerStatus_) controllerStatus_->setText(text);
}

void MainWindow::onControllerConnected(const QString& sessionId) {
    Q_UNUSED(sessionId);
    Log::info(QStringLiteral("Controller"), QStringLiteral("已连接被控端，会话 %1，打开远程窗口并请求画质").arg(sessionId.left(8)));
    connectBtn_->setEnabled(false);
    cancelBtn_->setEnabled(true);
    appendLog(QStringLiteral("控制端已连接：%1").arg(sessionId.left(8)));
    pendingVideo_.store(0);
    pendingAudio_.store(0);
    videoWaitKeyframe_.store(false);
    videoAccum_.clear();
    videoAccumNext_ = -1;
    lastFrameW_ = 0;
    lastFrameH_ = 0;
    rxFrameAccum_ = 0;
    rxBytesAccum_ = 0;
    connectedTimer_.restart();
    audioPlayer_.start();
    if (hasPendingDevice_ && pendingDevice_.machineId == targetIdEdit_->text().trimmed()) {
        cfg_.upsertSavedDevice(pendingDevice_);
        cfg_.save();
        refreshSavedDevices();
        Log::info(QStringLiteral("UI"), QStringLiteral("已记住设备：ID=%1 别名=%2 认证=%3")
                                           .arg(pendingDevice_.machineId,
                                                pendingDevice_.alias.isEmpty() ? QStringLiteral("(无)") : pendingDevice_.alias,
                                                pendingDevice_.authMode));
        hasPendingDevice_ = false;
    }
    if (remoteWindow_) {
        remoteWindow_->setPeerTitle(targetIdEdit_ ? targetIdEdit_->text().trimmed() : QString());
        remoteWindow_->setStatusText(QStringLiteral("● 已连接"));
        remoteWindow_->setPingMs(-1);
        remoteWindow_->setElapsedSeconds(0);
        remoteWindow_->setStreamInfo(0, 0, 0, 0);
        remoteWindow_->showWindowed();
        remoteWindow_->show();
        remoteWindow_->raise();
        remoteWindow_->activateWindow();
        remoteWindow_->view()->setFocus();
    }
    pingTimer_.start();
    clockTimer_.start();
    // 连接成功后下发画质配置，被控端据此启动采集
    applyQualitySettings();
    // 立即测一次延迟
    controller_->sendSignal({
        {QStringLiteral("type"), QStringLiteral("ping")},
        {QStringLiteral("t"), QDateTime::currentMSecsSinceEpoch()},
    });
}

void MainWindow::onControllerFailed(const QString& message) {
    Log::info(QStringLiteral("Controller"), QStringLiteral("连接结束/失败：%1").arg(message));
    Q_UNUSED(message);
    stopControllerMedia();
    resetControllerUi();
    if (streamInfo_) streamInfo_->setText(QStringLiteral("未连接"));
}

void MainWindow::onRemoteWindowClosed() {
    Log::info(QStringLiteral("UI"), QStringLiteral("用户关闭远程桌面窗口，断开连接"));
    cancelControllerConnection();
}

void MainWindow::onRemoteDeactivated() {
    // 远程窗口失焦：释放所有还按着的修饰键与鼠标按键，避免被控端卡键
    keyboardHook_.releaseAll();
    if (!pressedMouseButtons_.isEmpty()) {
        const QList<int> buttons = pressedMouseButtons_.values();
        pressedMouseButtons_.clear();
        for (int button : buttons) {
            sendInput({{QStringLiteral("type"), QStringLiteral("input")},
                       {QStringLiteral("kind"), QStringLiteral("button")},
                       {QStringLiteral("button"), button}, {QStringLiteral("down"), false}});
        }
    }
}

void MainWindow::onKeyboardHookKey(int vk, bool down) {
    if (!controller_ || !controller_->isActive()) return;
    // F11 保留给本地全屏切换，不发送到被控端
    if (vk == 0x7A) {
        if (!down && remoteWindow_) remoteWindow_->toggleFullscreen();
        return;
    }
    sendInput({{QStringLiteral("type"), QStringLiteral("input")},
               {QStringLiteral("kind"), QStringLiteral("key")},
               {QStringLiteral("vk"), vk}, {QStringLiteral("down"), down}});
}

void MainWindow::refreshSavedDevices() {
    if (!savedDevicesList_) return;
    const QString selected = savedDevicesList_->currentItem()
        ? savedDevicesList_->currentItem()->data(Qt::UserRole).toString() : QString();
    savedDevicesList_->clear();
    for (const SavedDevice& d : cfg_.savedDevices) {
        const QString title = d.alias.isEmpty()
            ? QStringLiteral("设备 %1").arg(d.machineId)
            : QStringLiteral("%1  ·  %2").arg(d.alias, d.machineId);
        auto* item = new QListWidgetItem(title);
        item->setData(Qt::UserRole, d.machineId);
        savedDevicesList_->addItem(item);
        if (d.machineId == selected) savedDevicesList_->setCurrentItem(item);
    }
    const bool hasSelection = savedDevicesList_->currentItem() != nullptr;
    if (aliasDeviceBtn_) aliasDeviceBtn_->setEnabled(hasSelection);
    if (removeDeviceBtn_) removeDeviceBtn_->setEnabled(hasSelection);
}

void MainWindow::onSavedDeviceActivated(QListWidgetItem* item) {
    if (!item) return;
    connectSavedDevice(item->data(Qt::UserRole).toString());
}

void MainWindow::connectSavedDevice(const QString& machineId) {
    for (const SavedDevice& d : cfg_.savedDevices) {
        if (d.machineId != machineId) continue;
        targetIdEdit_->setText(d.machineId);
        secretEdit_->setText(d.secret);
        aliasEdit_->setText(d.alias);
        if (rememberDeviceBox_) rememberDeviceBox_->setChecked(true);
        Log::info(QStringLiteral("UI"), QStringLiteral("点击已保存设备直接连接：ID=%1 别名=%2")
                                           .arg(d.machineId, d.alias.isEmpty() ? QStringLiteral("(无)") : d.alias));
        startControllerConnection();
        return;
    }
}

void MainWindow::saveCurrentAsDevice() {
    if (hasPendingDevice_) {
        cfg_.upsertSavedDevice(pendingDevice_);
        cfg_.save();
        refreshSavedDevices();
        hasPendingDevice_ = false;
    }
}

void MainWindow::removeSelectedDevice() {
    const QListWidgetItem* item = savedDevicesList_ ? savedDevicesList_->currentItem() : nullptr;
    if (!item) return;
    const QString id = item->data(Qt::UserRole).toString();
    cfg_.removeSavedDevice(id);
    cfg_.save();
    refreshSavedDevices();
    appendLog(QStringLiteral("已删除保存的设备：%1").arg(id));
}

void MainWindow::aliasSelectedDevice() {
    const QListWidgetItem* item = savedDevicesList_ ? savedDevicesList_->currentItem() : nullptr;
    if (!item) return;
    const QString id = item->data(Qt::UserRole).toString();
    QString current;
    for (const SavedDevice& d : cfg_.savedDevices) if (d.machineId == id) current = d.alias;
    bool ok = false;
    const QString alias = QInputDialog::getText(this, QStringLiteral("设置设备备注"),
        QStringLiteral("为设备 %1 设置备注名称：").arg(id), QLineEdit::Normal, current, &ok);
    if (!ok) return;
    for (SavedDevice& d : cfg_.savedDevices) {
        if (d.machineId == id) {
            d.alias = alias.trimmed();
            cfg_.save();
            refreshSavedDevices();
            appendLog(QStringLiteral("已更新设备备注：%1 → %2").arg(id, d.alias.isEmpty() ? QStringLiteral("(无)") : d.alias));
            return;
        }
    }
}

void MainWindow::onPlaintextFallback(const QString& suggestedUrl) {
    if (suggestedUrl.isEmpty()) return;
    Log::info(QStringLiteral("UI"), QStringLiteral("wss 连接失败，弹窗询问是否切换明文：%1").arg(suggestedUrl));
    const auto reply = QMessageBox::question(
        this,
        QStringLiteral("切换到明文连接？"),
        QStringLiteral("加密连接（wss://）失败，可能是本地网络或代理拦截了 TLS 握手。\n\n"
                       "是否改用明文 WebSocket 重试？\n  %1\n\n"
                       "认证仍使用挑战-应答，密钥/密码不会明文传输。").arg(suggestedUrl),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
    Log::info(QStringLiteral("UI"), QStringLiteral("明文切换弹窗选择：%1").arg(reply == QMessageBox::Yes ? QStringLiteral("是") : QStringLiteral("否")));
    if (reply != QMessageBox::Yes) return;
    // 更新首页地址并保存，然后用明文地址重新连接
    if (urlEdit_) urlEdit_->setText(suggestedUrl);
    cfg_.signalingUrl = suggestedUrl;
    cfg_.save();
    appendLog(QStringLiteral("已切换到明文模式：%1").arg(suggestedUrl));
    const QString id = targetIdEdit_->text().trimmed();
    const QString secret = secretEdit_->text();
    if (id.size() == 8 && !secret.isEmpty()) {
        controllerStatus_->setText(QStringLiteral("正在用明文连接 %1 …").arg(suggestedUrl));
        controller_->connectToHost(suggestedUrl, id, secret);
    }
}

CaptureSettings MainWindow::currentCaptureSettings() const {
    CaptureSettings s;
    if (resolutionBox_ && resolutionBox_->count() > 0) {
        const int packed = resolutionBox_->currentData().toInt();
        s.width = (packed >> 16) & 0xFFFF;
        s.height = packed & 0xFFFF;
    }
    if (fpsBox_) s.fps = fpsBox_->currentData().toInt();
    if (qualityBox_) s.crf = qualityBox_->currentData().toInt();
    return s;
}

void MainWindow::applyQualitySettings() {
    if (!controller_ || !controller_->isActive()) {
        if (streamInfo_) streamInfo_->setText(QStringLiteral("未连接"));
        return;
    }
    const CaptureSettings s = currentCaptureSettings();
    Log::info(QStringLiteral("UI"), QStringLiteral("下发画质：%1×%2 @ %3fps CRF %4").arg(s.width).arg(s.height).arg(s.fps).arg(s.crf));
    controller_->sendSignal({
        {QStringLiteral("type"), QStringLiteral("media_config")},
        {QStringLiteral("width"), s.width},
        {QStringLiteral("height"), s.height},
        {QStringLiteral("fps"), s.fps},
        {QStringLiteral("crf"), s.crf},
    });
    if (streamInfo_) {
        streamInfo_->setText(QStringLiteral("%1×%2 @ %3fps · CRF %4 · 含系统声音")
                                 .arg(s.width).arg(s.height).arg(s.fps).arg(s.crf));
    }
    appendLog(QStringLiteral("已下发画质：%1×%2 @ %3fps CRF%4")
                  .arg(s.width).arg(s.height).arg(s.fps).arg(s.crf));
}

void MainWindow::sendInput(const QJsonObject& data) {
    if (controller_ && controller_->isActive()) {
        controller_->sendSignal(data);
    }
}

void MainWindow::stopHostMedia() {
    capture_.stop();
    audioCapture_.stop();
}

void MainWindow::stopControllerMedia() {
    pingTimer_.stop();
    clockTimer_.stop();
    audioPlayer_.stop();
    videoAccum_.clear();
    videoAccumNext_ = -1;
    if (remoteWindow_) {
        remoteWindow_->setPingMs(-1);
        remoteWindow_->setStatusText(QStringLiteral("● 未连接"));
        remoteWindow_->showWindowed();
        remoteWindow_->hide();
    }
}

void MainWindow::sendClipboardToHost() {
    if (!controller_ || !controller_->isActive()) return;
    QString text = QApplication::clipboard()->text();
    constexpr int kMaxClipboardChars = 30000;
    if (text.size() > kMaxClipboardChars) text.truncate(kMaxClipboardChars);
    Log::info(QStringLiteral("UI"), QStringLiteral("发送剪贴板到被控端：%1 字符").arg(text.size()));
    controller_->sendSignal({
        {QStringLiteral("type"), QStringLiteral("clipboard")},
        {QStringLiteral("action"), QStringLiteral("set")},
        {QStringLiteral("text"), text},
    });
    if (remoteWindow_) remoteWindow_->setStatusText(QStringLiteral("● 已连接 · 已发送剪贴板"));
}

void MainWindow::requestHostClipboard() {
    if (!controller_ || !controller_->isActive()) return;
    ++clipboardReqSeq_;
    Log::info(QStringLiteral("UI"), QStringLiteral("请求被控端剪贴板：req=%1").arg(clipboardReqSeq_));
    controller_->sendSignal({
        {QStringLiteral("type"), QStringLiteral("clipboard")},
        {QStringLiteral("action"), QStringLiteral("get")},
        {QStringLiteral("reqId"), clipboardReqSeq_},
    });
}

void MainWindow::onHostSignal(const QString& sessionId, const QJsonObject& data) {
    const QString type = data.value(QStringLiteral("type")).toString();
    if (type == QStringLiteral("media_config")) {
        CaptureSettings s;
        s.width = data.value(QStringLiteral("width")).toInt(1280);
        s.height = data.value(QStringLiteral("height")).toInt(720);
        s.fps = data.value(QStringLiteral("fps")).toInt(12);
        s.crf = data.value(QStringLiteral("crf")).toInt(26);
        Log::info(QStringLiteral("Host"), QStringLiteral("收到 media_config ← %1：%2×%3 @ %4fps CRF %5（采集运行中=%6 音频运行中=%7）")
                                               .arg(sessionId.left(8)).arg(s.width).arg(s.height).arg(s.fps).arg(s.crf)
                                               .arg(capture_.isRunning()).arg(audioCapture_.isRunning()));
        capture_.updateSettings(s);
        if (!capture_.isRunning()) {
            capture_.start(s, [this](const QByteArray& annexb, qint64 ptsMs) {
                // 丢帧后跳到下一个关键帧再恢复，避免 P 帧缺失导致花屏
                if (videoWaitKeyframe_.load()) {
                    if (!isKeyframe(annexb)) {
                        statVideoKeyWait_.fetch_add(1);
                        return;
                    }
                    videoWaitKeyframe_.store(false);
                }
                // 采集线程 → 主线程，避免跨线程操作 QWebSocket；积压超过 3 帧则丢弃
                if (pendingVideo_.fetch_add(1) > 2) {
                    pendingVideo_.fetch_sub(1);
                    videoWaitKeyframe_.store(true);
                    statVideoDropped_.fetch_add(1);
                    return;
                }
                QMetaObject::invokeMethod(this, [this, annexb, ptsMs]() {
                    pendingVideo_.fetch_sub(1);
                    if (!host_ || host_->controllers().isEmpty()) return;
                    // 发送积压保护：QWebSocket 缓冲区超过 48KB 时不再排队新帧，等下一个关键帧再恢复，
                    // 避免慢上行（如 1~3 Mbps 云服务器）下延迟越积越大导致画面十几秒后才动。
                    constexpr qint64 kVideoBacklogLimit = 48 * 1024;
                    if (host_->bytesToWrite() > kVideoBacklogLimit) {
                        videoWaitKeyframe_.store(true);
                        statVideoDropped_.fetch_add(1);
                        return;
                    }
                    const QString b64 = QString::fromLatin1(annexb.toBase64());
                    // 信令服务单条消息上限 256 KB：大帧（如 1080p 关键帧）按 100000 字符分片发送。
                    constexpr int kChunkChars = 100000;
                    if (b64.size() <= kChunkChars) {
                        for (const ControllerEntry& entry : host_->controllers()) {
                            host_->sendSignal(entry.sessionId, {
                                {QStringLiteral("type"), QStringLiteral("video")},
                                {QStringLiteral("pts"), ptsMs},
                                {QStringLiteral("data"), b64},
                            });
                        }
                    } else {
                        const int total = (b64.size() + kChunkChars - 1) / kChunkChars;
                        for (const ControllerEntry& entry : host_->controllers()) {
                            for (int seq = 0; seq < total; ++seq) {
                                host_->sendSignal(entry.sessionId, {
                                    {QStringLiteral("type"), QStringLiteral("video_chunk")},
                                    {QStringLiteral("pts"), ptsMs},
                                    {QStringLiteral("seq"), seq},
                                    {QStringLiteral("total"), total},
                                    {QStringLiteral("data"), b64.mid(seq * kChunkChars, kChunkChars)},
                                });
                            }
                        }
                    }
                    statVideoSent_.fetch_add(1);
                    statVideoBytes_.fetch_add(annexb.size());
                }, Qt::QueuedConnection);
            });
        }
        if (!audioCapture_.isRunning()) {
            audioCapture_.start([this](const QByteArray& pcm16) {
                if (pendingAudio_.fetch_add(1) > 7) {
                    pendingAudio_.fetch_sub(1);
                    statAudioDropped_.fetch_add(1);
                    return;
                }
                QMetaObject::invokeMethod(this, [this, pcm16]() {
                    pendingAudio_.fetch_sub(1);
                    if (!host_ || host_->controllers().isEmpty()) return;
                    const QString b64 = QString::fromLatin1(pcm16.toBase64());
                    for (const ControllerEntry& entry : host_->controllers()) {
                        host_->sendSignal(entry.sessionId, {
                            {QStringLiteral("type"), QStringLiteral("audio")},
                            {QStringLiteral("data"), b64},
                        });
                    }
                    statAudioSent_.fetch_add(1);
                    statAudioBytes_.fetch_add(pcm16.size());
                }, Qt::QueuedConnection);
            });
        }
        appendLog(QStringLiteral("开始采集推流（画面+系统声音）→ %1（%2×%3 @ %4fps）")
                      .arg(sessionId.left(8)).arg(s.width).arg(s.height).arg(s.fps));
    } else if (type == QStringLiteral("stop_media")) {
        Log::info(QStringLiteral("Host"), QStringLiteral("收到 stop_media ← %1").arg(sessionId.left(8)));
        stopHostMedia();
        appendLog(QStringLiteral("停止采集推流"));
    } else if (type == QStringLiteral("ping")) {
        host_->sendSignal(sessionId, {
            {QStringLiteral("type"), QStringLiteral("pong")},
            {QStringLiteral("t"), data.value(QStringLiteral("t")).toVariant().toLongLong()},
        });
    } else if (type == QStringLiteral("clipboard")) {
        const QString action = data.value(QStringLiteral("action")).toString();
        if (action == QStringLiteral("set")) {
            QString text = data.value(QStringLiteral("text")).toString();
            constexpr int kMaxClipboardChars = 30000;
            if (text.size() > kMaxClipboardChars) text.truncate(kMaxClipboardChars);
            QApplication::clipboard()->setText(text);
            Log::info(QStringLiteral("Host"), QStringLiteral("已设置被控端剪贴板：%1 字符（来自 %2）").arg(text.size()).arg(sessionId.left(8)));
            appendLog(QStringLiteral("控制端写入剪贴板：%1 字符").arg(text.size()));
        } else if (action == QStringLiteral("get")) {
            QString text = QApplication::clipboard()->text();
            constexpr int kMaxClipboardChars = 30000;
            if (text.size() > kMaxClipboardChars) text.truncate(kMaxClipboardChars);
            Log::info(QStringLiteral("Host"), QStringLiteral("读取被控端剪贴板：%1 字符（请求 %2）").arg(text.size()).arg(sessionId.left(8)));
            host_->sendSignal(sessionId, {
                {QStringLiteral("type"), QStringLiteral("clipboard")},
                {QStringLiteral("action"), QStringLiteral("data")},
                {QStringLiteral("reqId"), data.value(QStringLiteral("reqId")).toInt()},
                {QStringLiteral("text"), text},
            });
        }
    } else if (type == QStringLiteral("input")) {
        const QString kind = data.value(QStringLiteral("kind")).toString();
        if (kind == QStringLiteral("move")) {
            statInputMove_.fetch_add(1);
            injector_.movePointer(data.value(QStringLiteral("x")).toDouble(),
                                  data.value(QStringLiteral("y")).toDouble());
        } else if (kind == QStringLiteral("button")) {
            statInputButton_.fetch_add(1);
            injector_.button(data.value(QStringLiteral("button")).toInt(),
                             data.value(QStringLiteral("down")).toBool());
        } else if (kind == QStringLiteral("wheel")) {
            statInputWheel_.fetch_add(1);
            injector_.wheel(data.value(QStringLiteral("delta")).toInt());
        } else if (kind == QStringLiteral("key")) {
            statInputKey_.fetch_add(1);
            injector_.key(data.value(QStringLiteral("vk")).toInt(),
                          data.value(QStringLiteral("down")).toBool());
        }
    }
}

void MainWindow::onControllerSignal(const QJsonObject& data) {
    const QString type = data.value(QStringLiteral("type")).toString();
    RemoteView* view = remoteWindow_ ? remoteWindow_->view() : nullptr;
    auto showFrame = [this, view](const QByteArray& annexb) {
        statVideoRecv_.fetch_add(1);
        statVideoRecvBytes_.fetch_add(annexb.size());
        rxFrameAccum_ += 1;
        rxBytesAccum_ += annexb.size();
        QImage image;
        if (decoder_.decode(annexb, image) && view) {
            if (lastFrameW_ != image.width() || lastFrameH_ != image.height()) {
                lastFrameW_ = image.width();
                lastFrameH_ = image.height();
            }
            view->setFrame(image);
        } else if (!annexb.isEmpty()) {
            statDecodeFail_.fetch_add(1);
        }
    };
    if (type == QStringLiteral("video")) {
        const QByteArray annexb = QByteArray::fromBase64(
            data.value(QStringLiteral("data")).toString().toLatin1());
        showFrame(annexb);
    } else if (type == QStringLiteral("video_chunk")) {
        const qint64 pts = data.value(QStringLiteral("pts")).toVariant().toLongLong();
        const int seq = data.value(QStringLiteral("seq")).toInt();
        const int total = data.value(QStringLiteral("total")).toInt();
        const QString part = data.value(QStringLiteral("data")).toString();
        if (seq == 0) {
            videoAccum_.clear();
            videoAccumPts_ = pts;
            videoAccumTotal_ = total;
            videoAccumNext_ = 0;
        }
        if (pts != videoAccumPts_ || total != videoAccumTotal_ || seq != videoAccumNext_) {
            // 分片缺失或乱序：丢弃这一帧，等待下一帧关键帧恢复
            videoAccum_.clear();
            videoAccumNext_ = -1;
            statChunkError_.fetch_add(1);
            return;
        }
        videoAccum_.append(part.toLatin1());
        videoAccumNext_++;
        if (videoAccumNext_ >= videoAccumTotal_) {
            const QByteArray annexb = QByteArray::fromBase64(videoAccum_);
            videoAccum_.clear();
            videoAccumNext_ = -1;
            showFrame(annexb);
        }
    } else if (type == QStringLiteral("audio")) {
        const QByteArray pcm16 = QByteArray::fromBase64(
            data.value(QStringLiteral("data")).toString().toLatin1());
        statAudioRecv_.fetch_add(1);
        audioPlayer_.enqueue(pcm16);
    } else if (type == QStringLiteral("pong")) {
        const qint64 t = data.value(QStringLiteral("t")).toVariant().toLongLong();
        if (t > 0) {
            const qint64 rtt = QDateTime::currentMSecsSinceEpoch() - t;
            if (remoteWindow_) remoteWindow_->setPingMs(static_cast<int>(rtt < 0 ? 0 : rtt));
        }
    } else if (type == QStringLiteral("clipboard")) {
        const QString action = data.value(QStringLiteral("action")).toString();
        if (action == QStringLiteral("data")) {
            QString text = data.value(QStringLiteral("text")).toString();
            constexpr int kMaxClipboardChars = 30000;
            if (text.size() > kMaxClipboardChars) text.truncate(kMaxClipboardChars);
            QApplication::clipboard()->setText(text);
            Log::info(QStringLiteral("Controller"), QStringLiteral("已获取被控端剪贴板：%1 字符（req=%2）")
                                                       .arg(text.size()).arg(data.value(QStringLiteral("reqId")).toInt()));
            appendLog(QStringLiteral("已获取被控端剪贴板：%1 字符").arg(text.size()));
            if (remoteWindow_) remoteWindow_->setStatusText(QStringLiteral("● 已连接 · 已获取剪贴板"));
        }
    }
}

void MainWindow::logMediaStats() {
    const int vSent = statVideoSent_.exchange(0);
    const int vDrop = statVideoDropped_.exchange(0);
    const int vWait = statVideoKeyWait_.exchange(0);
    const qint64 vBytes = statVideoBytes_.exchange(0);
    const int aSent = statAudioSent_.exchange(0);
    const int aDrop = statAudioDropped_.exchange(0);
    const qint64 aBytes = statAudioBytes_.exchange(0);
    const int vRecv = statVideoRecv_.exchange(0);
    const qint64 vRecvBytes = statVideoRecvBytes_.exchange(0);
    const int aRecv = statAudioRecv_.exchange(0);
    const int decFail = statDecodeFail_.exchange(0);
    const int chunkErr = statChunkError_.exchange(0);
    const int mv = statInputMove_.exchange(0);
    const int bt = statInputButton_.exchange(0);
    const int wh = statInputWheel_.exchange(0);
    const int ky = statInputKey_.exchange(0);
    const qint64 backlog = host_ ? host_->bytesToWrite() : 0;
    if (vSent || vDrop || vWait || vBytes || aSent || aDrop || aBytes || vRecv || vRecvBytes || aRecv || decFail || chunkErr || mv || bt || wh || ky || backlog > 4096) {
        Log::info(QStringLiteral("Stats"),
                  QStringLiteral("5s 统计 · 发送[视频 %1 帧/%2 KB 丢%3 等关键帧%4；音频 %5 帧/%6 KB 丢%7；当前发送积压 %8 KB] · 接收[视频 %9 帧/%10 KB；音频 %11 帧；解码失败 %12；分片错误 %13] · 输入[移动 %14 按键 %15 滚轮 %16 键盘 %17]")
                      .arg(vSent).arg(vBytes / 1024).arg(vDrop).arg(vWait)
                      .arg(aSent).arg(aBytes / 1024).arg(aDrop).arg(backlog / 1024)
                      .arg(vRecv).arg(vRecvBytes / 1024).arg(aRecv).arg(decFail).arg(chunkErr)
                      .arg(mv).arg(bt).arg(wh).arg(ky));
    }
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
