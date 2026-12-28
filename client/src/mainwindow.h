#pragma once

#include "appconfig.h"
#include "controllersession.h"
#include "hostsession.h"

#include <QMainWindow>

class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QStackedWidget;
class QWidget;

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
    void resetControllerUi();

private:
    QWidget* buildHomePage();
    QWidget* buildHostPage();
    QWidget* buildControllerPage();
    void updateHostModeUi();
    void updatePasswordHint();
    void refreshHomeStatus();

    AppConfig cfg_;
    HostSession* host_ = nullptr;
    ControllerSession* controller_ = nullptr;

    QStackedWidget* stack_ = nullptr;
    QWidget* homePage_ = nullptr;
    QWidget* hostPage_ = nullptr;
    QWidget* controllerPage_ = nullptr;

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
};
