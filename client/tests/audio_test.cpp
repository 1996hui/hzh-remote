#include "audio.h"

#include <QCoreApplication>
#include <QTimer>

#include <atomic>
#include <cmath>
#include <cstdio>

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    AudioCapture capture;
    QObject::connect(&capture, &AudioCapture::errorOccurred, [](const QString& msg) {
        std::printf("audio error: %s\n", qPrintable(msg));
    });
    std::atomic<int> frames{0};
    capture.start([&](const QByteArray& muLaw) {
        if (muLaw.size() == 640) frames.fetch_add(1);
    });

    // 播放通路：μ-law 8bit 帧（0xFF ≈ 静音），10 帧（0.4s）送入 waveOut
    AudioPlayer player;
    player.start();
    QByteArray tone(640, static_cast<char>(0xFF));
    for (int i = 0; i < 10; ++i) player.enqueue(tone);

    QTimer::singleShot(2000, &app, [&] {
        capture.stop();
        player.stop();
        app.quit();
    });
    app.exec();
    std::printf("audio frames=%d\n", frames.load());
    // 无声卡/无播放时可能为 0，不强制失败；只要求不崩溃
    std::puts("audio capture/playback smoke passed");
    return 0;
}
