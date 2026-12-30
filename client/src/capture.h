#pragma once

#include <QByteArray>
#include <QObject>
#include <atomic>
#include <functional>
#include <mutex>
#include <thread>

struct CaptureSettings {
    int width = 1280;
    int height = 720;
    int fps = 12;
    int crf = 26;  // 18=high, 26=medium, 34=low
};

// Captures the desktop (Windows GDI) and encodes H.264 Annex-B frames with libx264.
// Emits encoded frames on the calling thread's callback from a worker thread.
class CaptureEngine : public QObject {
    Q_OBJECT
public:
    using FrameCallback = std::function<void(const QByteArray& annexb, qint64 ptsMs)>;

    explicit CaptureEngine(QObject* parent = nullptr);
    ~CaptureEngine() override;

    void start(const CaptureSettings& settings, FrameCallback callback);
    void stop();
    void updateSettings(const CaptureSettings& settings);
    bool isRunning() const { return running_.load(); }

signals:
    void errorOccurred(const QString& message);

private:
    void run();

    std::atomic<bool> running_{false};
    CaptureSettings settings_;
    FrameCallback callback_;
    std::thread thread_;
    std::mutex settingsMutex_;
};
