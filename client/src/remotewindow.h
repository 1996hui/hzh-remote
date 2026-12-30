#pragma once

#include <QElapsedTimer>
#include <QWidget>

class QLabel;
class QPushButton;
class RemoteView;

// Standalone remote-desktop window: toolbar (status / ping / elapsed / stream info /
// clipboard / fullscreen / disconnect) above the video view, so controls never cover
// the picture and fullscreen works naturally.
class RemoteWindow : public QWidget {
    Q_OBJECT
public:
    explicit RemoteWindow(QWidget* parent = nullptr);

    RemoteView* view() const { return view_; }

    void setPeerTitle(const QString& text);
    void setStatusText(const QString& text);
    void setPingMs(int ms);  // negative = unknown
    void setElapsedSeconds(qint64 seconds);
    void setStreamInfo(int width, int height, double fps, double kbps);
    void toggleFullscreen();
    void showWindowed();

signals:
    void disconnectRequested();
    void sendClipboardRequested();
    void fetchClipboardRequested();
    void userClosed();
    void deactivated();

protected:
    void closeEvent(QCloseEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    void updateFullscreenButton();

    RemoteView* view_ = nullptr;
    QLabel* statusLabel_ = nullptr;
    QLabel* pingLabel_ = nullptr;
    QLabel* timeLabel_ = nullptr;
    QLabel* streamLabel_ = nullptr;
    QPushButton* fullscreenBtn_ = nullptr;
    QPushButton* disconnectBtn_ = nullptr;
};
