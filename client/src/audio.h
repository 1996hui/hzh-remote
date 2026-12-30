#pragma once

#include <QByteArray>
#include <QObject>
#include <atomic>
#include <functional>
#include <mutex>
#include <thread>

// Captures the system output (WASAPI loopback) as 16kHz mono PCM16 frames.
class AudioCapture : public QObject {
    Q_OBJECT
public:
    using FrameCallback = std::function<void(const QByteArray& pcm16)>;

    explicit AudioCapture(QObject* parent = nullptr);
    ~AudioCapture() override;

    void start(FrameCallback callback);
    void stop();
    bool isRunning() const { return running_.load(); }

signals:
    void errorOccurred(const QString& message);

private:
    void run();

    std::atomic<bool> running_{false};
    FrameCallback callback_;
    std::thread thread_;
    std::mutex cbMutex_;
};

// Plays 16kHz mono PCM16 frames using Win32 waveOut.
class AudioPlayer : public QObject {
    Q_OBJECT
public:
    explicit AudioPlayer(QObject* parent = nullptr);
    ~AudioPlayer() override;

    void start();
    void stop();
    void enqueue(const QByteArray& pcm16);
    bool isRunning() const { return running_.load(); }

private:
    void pump();

    std::atomic<bool> running_{false};
    void* waveOut_ = nullptr;
    std::thread thread_;
    std::mutex mutex_;
    QByteArray buffer_;
    static constexpr int kFrameBytes = 1280;  // 40ms @ 16kHz mono s16
};
