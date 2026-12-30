#include "mainwindow.h"

#include "logging.h"

#include <QApplication>
#include <QSysInfo>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("HzhRemote"));
    app.setOrganizationName(QStringLiteral("Hzh"));
    app.setApplicationVersion(QStringLiteral("0.2.2"));
    Log::init();
    Log::info(QStringLiteral("App"), QStringLiteral("Hzh Remote %1 启动 · Qt %2 · %3 · 进程 %4")
                                         .arg(app.applicationVersion(), QString::fromLatin1(qVersion()),
                                              QSysInfo::prettyProductName())
                                         .arg(QCoreApplication::applicationPid()));
    app.setStyleSheet(QStringLiteral(R"(
        QMainWindow, QWidget#page { background: #05080f; color: #edf4ff; }
        QWidget { color: #edf4ff; font-family: "Microsoft YaHei UI", "Segoe UI", sans-serif; font-size: 13px; }
        QLabel#title { color: #00ffaa; font-family: Consolas, "Courier New", monospace; font-size: 22px; font-weight: 700; letter-spacing: 1px; }
        QLabel#bigCode { color: #00ffaa; font-family: Consolas, "Courier New", monospace; font-size: 30px; font-weight: 700; letter-spacing: 4px; }
        QLabel#status { color: #edf4ff; font-size: 13px; font-weight: 600; }
        QLabel#hint { color: #8c9cb6; font-size: 12px; }
        QLabel#section { color: #50a0ff; font-family: Consolas, monospace; font-size: 12px; font-weight: 700; letter-spacing: 1px; }
        QFrame#card { background: #0b1220; border: 1px solid #1e2a3f; border-radius: 12px; }
        QPushButton { background: #0b1220; color: #edf4ff; border: 1px solid #1e2a3f; border-radius: 8px; padding: 8px 14px; }
        QPushButton:hover { border-color: #00ffaa; color: #00ffaa; }
        QPushButton:disabled { color: #5b6b84; border-color: #162236; }
        QPushButton#primary { background: #00ffaa; color: #04131a; font-weight: 700; border: none; }
        QPushButton#primary:hover { background: #4dffc4; color: #04131a; }
        QPushButton#primary:disabled { background: #1b3a35; color: #5b7a72; }
        QPushButton#role { background: #0b1220; border: 1px solid #1e2a3f; border-radius: 12px; font-size: 15px; font-weight: 600; text-align: left; padding: 20px 24px; }
        QPushButton#role:hover { border-color: #00ffaa; color: #00ffaa; }
        QLineEdit, QComboBox, QPlainTextEdit, QListWidget { background: #0b1220; color: #edf4ff; border: 1px solid #1e2a3f; border-radius: 6px; padding: 7px; selection-background-color: #00ffaa; selection-color: #04131a; }
        QLineEdit:focus, QComboBox:focus, QPlainTextEdit:focus, QListWidget:focus { border-color: #00ffaa; }
        QComboBox QAbstractItemView { background: #0b1220; color: #edf4ff; selection-background-color: #00ffaa; selection-color: #04131a; }
        QScrollArea#pageScroll { background: #05080f; border: none; }
        QScrollArea#pageScroll > QWidget > QWidget { background: #05080f; }
        QWidget#remoteBar { background: #0b1220; border-bottom: 1px solid #1e2a3f; }
        QLabel#remoteStatus { color: #00ffaa; font-weight: 700; font-size: 13px; }
        QLabel#remoteStat { color: #8c9cb6; font-family: Consolas, "Courier New", monospace; font-size: 12px; }
        QWidget#remoteView { background: #000000; }
    )"));

    MainWindow window;
    window.show();
    Log::info(QStringLiteral("App"), QStringLiteral("主窗口已显示"));
    const int rc = app.exec();
    Log::info(QStringLiteral("App"), QStringLiteral("程序退出，code=%1").arg(rc));
    return rc;
}
