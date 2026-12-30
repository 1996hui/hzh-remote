#include "capture.h"
#include "videodecoder.h"

#include <QCoreApplication>
#include <QImage>
#include <QTimer>

#include <atomic>
#include <cstdio>
#include <cstdlib>

namespace {

void require(bool cond, const char* message) {
    if (!cond) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::exit(1);
    }
}

}  // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);

    CaptureEngine capture;
    VideoDecoder decoder;
    std::atomic<int> frames{0};
    std::atomic<int> decoded{0};
    bool sawImage = false;

    CaptureSettings s;
    s.width = 640;
    s.height = 360;
    s.fps = 10;
    s.crf = 30;

    capture.start(s, [&](const QByteArray& annexb, qint64) {
        frames.fetch_add(1);
        QImage image;
        if (decoder.decode(annexb, image) && !image.isNull() && image.width() == 640 && image.height() == 360) {
            sawImage = true;
            decoded.fetch_add(1);
        }
    });

    QTimer stopTimer;
    stopTimer.setSingleShot(true);
    stopTimer.setInterval(2500);
    QObject::connect(&stopTimer, &QTimer::timeout, &app, [&] { capture.stop(); app.quit(); });
    stopTimer.start();
    app.exec();

    std::printf("captured=%d decoded=%d sawImage=%d\n", frames.load(), decoded.load(), sawImage ? 1 : 0);
    require(frames.load() >= 3, "capture produced frames");
    require(sawImage, "decoder produced valid 640x360 image");
    std::puts("media tests passed");
    return 0;
}
