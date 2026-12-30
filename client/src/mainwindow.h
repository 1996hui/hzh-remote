#pragma once

#include "appconfig.h"
#include "audio.h"
#include "capture.h"
#include "controllersession.h"
#include "hostsession.h"
#include "inputinjector.h"
#include "keyboardhook.h"
#include "videodecoder.h"

#include <QElapsedTimer>
#include <QSet>
#include <QMainWindow>
#include <QTimer>
#include <QUrl>

#include <atomic>
#include <memory>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPlainTextEdit;
class QPushButton;
class QScrollArea;
class QStackedWidget;
class QWidget;
class RemoteWindow;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

private slots:
    void showHome();
    void showHost();
    void showController();
    void saveSettings();
    void startHost();
    void stopHost();
    void onHostStatus(const QString& text);
    void onHostOnline(bool online);
    void onHostKeyChanged(const QString& key);
    void onHostMachineIdChanged(const QString& id);
    void refreshControllers();
    void appendLog(const QString& line);
    void copyMachineId();
    void copyKey();
    void regenerateKey();
    void regenerateMachineId();
    void onAuthModeChanged(int index);
    void savePassword();
    void disconnectSelectedController();
    void startControllerConnection();
    void cancelControllerConnection();
    void onControllerStatus(const QString& text);
    void onControllerConnected(const QString& sessionId);
    void onControllerFailed(const QString& message);
    void onPlaintextFallback(const QString& suggestedUrl);
    void resetControllerUi();

    // Media / input
    void onHostSignal(const QString& sessionId, const QJsonObject& data);
    void onControllerSignal(const QJsonObject& data);
    void applyQualitySettings();
    void sendInput(const QJsonObject& data);
    void logMediaStats();
    void onRemoteWindowClosed();
    void sendClipboardToHost();
    void requestHostClipboard();
    void onRemoteDeactivated();
    void onKeyboardHookKey(int vk, bool down);
    void onSavedDeviceActivated(QListWidgetItem* item);
    void connectSavedDevice(const QString& machineId);
    void refreshSavedDevices();
    void saveCurrentAsDevice();
    void removeSelectedDevice();
    void aliasSelectedDevice();

private:
    QWidget* buildHomePage();
    QWidget* buildHostPage();
    QWidget* buildControllerPage();
    void updateHostModeUi();
    void updatePasswordHint();
    void refreshHomeStatus();
    void maybeSuggestHostPlaintext(const QString& statusText);
    CaptureSettings currentCaptureSettings() const;
    void stopHostMedia();
    void stopControllerMedia();

    AppConfig cfg_;
    HostSession* host_ = nullptr;
    ControllerSession* controller_ = nullptr;
    CaptureEngine capture_;
    InputInjector injector_;
    KeyboardHook keyboardHook_;
    QSet<int> pressedMouseButtons_;
    VideoDecoder decoder_;
    AudioCapture audioCapture_;
    AudioPlayer audioPlayer_;
    std::atomic<int> pendingVideo_{0};
    std::atomic<int> pendingAudio_{0};
    std::atomic<bool> videoWaitKeyframe_{false};
    bool hostPlaintextPrompted_ = false;
    // Reassembly buffer for chunked video frames (signaling server caps messages at 256 KB).
    QByteArray videoAccum_;
    qint64 videoAccumPts_ = -1;
    int videoAccumTotal_ = 0;
    int videoAccumNext_ = -1;

    // 5-second media / input statistics for the log file.
    QTimer statsTimer_;
    std::atomic<int> statVideoSent_{0};
    std::atomic<int> statVideoDropped_{0};
    std::atomic<int> statVideoKeyWait_{0};
    std::atomic<qint64> statVideoBytes_{0};
    std::atomic<int> statAudioSent_{0};
    std::atomic<int> statAudioDropped_{0};
    std::atomic<qint64> statAudioBytes_{0};
    std::atomic<int> statVideoRecv_{0};
    std::atomic<qint64> statVideoRecvBytes_{0};
    std::atomic<int> statAudioRecv_{0};
    std::atomic<int> statDecodeFail_{0};
    std::atomic<int> statChunkError_{0};
    std::atomic<int> statInputMove_{0};
    std::atomic<int> statInputButton_{0};
    std::atomic<int> statInputWheel_{0};
    std::atomic<int> statInputKey_{0};

    QStackedWidget* stack_ = nullptr;
    QWidget* homePage_ = nullptr;
    QWidget* hostPage_ = nullptr;
    QWidget* controllerPage_ = nullptr;
    QScrollArea* homeScroll_ = nullptr;
    QScrollArea* hostScroll_ = nullptr;
    QScrollArea* controllerScroll_ = nullptr;

    // Home
    QLineEdit* urlEdit_ = nullptr;
    QLabel* homeStatus_ = nullptr;
    QLabel* homeHostState_ = nullptr;

    // Host
    QLabel* hostIdLabel_ = nullptr;
    QLabel* hostKeyLabel_ = nullptr;
    QLabel* hostStatusLabel_ = nullptr;
    QLabel* hostModeHint_ = nullptr;
    QComboBox* authModeBox_ = nullptr;
    QWidget* passwordPanel_ = nullptr;
    QLineEdit* passwordEdit_ = nullptr;
    QLineEdit* passwordConfirmEdit_ = nullptr;
    QLabel* passwordHint_ = nullptr;
    QPushButton* hostToggleBtn_ = nullptr;
    QListWidget* controllersList_ = nullptr;
    QPushButton* disconnectBtn_ = nullptr;
    QPlainTextEdit* logView_ = nullptr;

    // Controller
    QLineEdit* targetIdEdit_ = nullptr;
    QLineEdit* secretEdit_ = nullptr;
    QPushButton* connectBtn_ = nullptr;
    QPushButton* cancelBtn_ = nullptr;
    QLabel* controllerStatus_ = nullptr;
    QLabel* controllerHint_ = nullptr;
    RemoteWindow* remoteWindow_ = nullptr;
    QComboBox* resolutionBox_ = nullptr;
    QComboBox* fpsBox_ = nullptr;
    QComboBox* qualityBox_ = nullptr;
    QPushButton* applyQualityBtn_ = nullptr;
    QLabel* streamInfo_ = nullptr;
    QCheckBox* rememberDeviceBox_ = nullptr;
    QLineEdit* aliasEdit_ = nullptr;
    QListWidget* savedDevicesList_ = nullptr;
    QPushButton* aliasDeviceBtn_ = nullptr;
    QPushButton* removeDeviceBtn_ = nullptr;

    // Remote window status timers / counters
    QTimer pingTimer_;
    QTimer clockTimer_;
    QElapsedTimer connectedTimer_;
    int lastFrameW_ = 0;
    int lastFrameH_ = 0;
    int rxFrameAccum_ = 0;
    qint64 rxBytesAccum_ = 0;
    int clipboardReqSeq_ = 0;
    SavedDevice pendingDevice_;
    bool hasPendingDevice_ = false;
};
