#include "capture.h"

#include "logging.h"

#include <QElapsedTimer>
#include <QThread>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/opt.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}

#if defined(Q_OS_WIN)
#include <windows.h>
#endif

#include <chrono>
#include <cstdio>

namespace {

struct Encoder {
    AVCodecContext* ctx = nullptr;
    SwsContext* sws = nullptr;
    AVFrame* frame = nullptr;
    AVPacket* packet = nullptr;
    uint8_t* bgra = nullptr;  // source DIB bits (managed by caller on Windows)
    int srcW = 0, srcH = 0;
    int outW = 0, outH = 0, fps = 0, crf = 0;
    int maxBitrateKbps = 0;

    void close() {
        if (ctx) { avcodec_free_context(&ctx); }
        if (sws) { sws_freeContext(sws); sws = nullptr; }
        if (frame) { av_frame_free(&frame); }
        if (packet) { av_packet_free(&packet); }
        srcW = srcH = outW = outH = fps = crf = 0;
    }
    ~Encoder() { close(); }

    bool init(int sw, int sh, const CaptureSettings& s) {
        const AVCodec* codec = avcodec_find_encoder_by_name("libx264");
        if (!codec) return false;
        ctx = avcodec_alloc_context3(codec);
        if (!ctx) return false;
        ctx->width = s.width;
        ctx->height = s.height;
        ctx->time_base = {1, s.fps};
        ctx->framerate = {s.fps, 1};
        ctx->pix_fmt = AV_PIX_FMT_YUV420P;
        ctx->gop_size = s.fps * 2;
        ctx->max_b_frames = 0;
        ctx->bit_rate = 0;
        av_opt_set(ctx->priv_data, "preset", "ultrafast", 0);
        av_opt_set(ctx->priv_data, "tune", "zerolatency", 0);
        char crfStr[16];
        std::snprintf(crfStr, sizeof(crfStr), "%d", s.crf);
        av_opt_set(ctx->priv_data, "crf", crfStr, 0);
        // VBV 码率上限：按分辨率 / 帧率 / CRF 估算，避免慢上行（云服务器 1~3 Mbps）被大帧打满导致延迟累积。
        const double resScale = (static_cast<double>(s.width) * s.height) / (1280.0 * 720.0);
        const double fpsScale = s.fps / 12.0;
        const double crfScale = s.crf <= 20 ? 1.7 : (s.crf <= 26 ? 1.0 : 0.55);
        const int maxKbps = qBound(180, static_cast<int>(800.0 * resScale * fpsScale * crfScale), 4000);
        ctx->rc_max_rate = static_cast<int64_t>(maxKbps) * 1000;
        ctx->rc_buffer_size = maxKbps * 2000;
        maxBitrateKbps = maxKbps;
        char x264Params[128];
        std::snprintf(x264Params, sizeof(x264Params), "repeat-headers=1:keyint=%d:scenecut=0", s.fps);
        av_opt_set(ctx->priv_data, "x264-params", x264Params, 0);
        ctx->flags |= AV_CODEC_FLAG_LOW_DELAY;
        if (avcodec_open2(ctx, codec, nullptr) < 0) {
            close();
            return false;
        }
        frame = av_frame_alloc();
        packet = av_packet_alloc();
        frame->format = ctx->pix_fmt;
        frame->width = ctx->width;
        frame->height = ctx->height;
        if (av_frame_get_buffer(frame, 32) < 0) { close(); return false; }
        sws = sws_getContext(sw, sh, AV_PIX_FMT_BGRA, s.width, s.height, AV_PIX_FMT_YUV420P,
                             SWS_BILINEAR, nullptr, nullptr, nullptr);
        if (!sws) { close(); return false; }
        srcW = sw; srcH = sh;
        outW = s.width; outH = s.height; fps = s.fps; crf = s.crf;
        return true;    }

    bool matches(int sw, int sh, const CaptureSettings& s) const {
        return ctx && sws && srcW == sw && srcH == sh &&
               outW == s.width && outH == s.height && fps == s.fps && crf == s.crf;
    }
};

}  // namespace

CaptureEngine::CaptureEngine(QObject* parent) : QObject(parent) {}

CaptureEngine::~CaptureEngine() { stop(); }

void CaptureEngine::start(const CaptureSettings& settings, FrameCallback callback) {
    stop();
    Log::info(QStringLiteral("Capture"), QStringLiteral("启动屏幕采集：%1×%2 @ %3fps CRF %4")
                                             .arg(settings.width).arg(settings.height).arg(settings.fps).arg(settings.crf));
    {
        std::lock_guard<std::mutex> lock(settingsMutex_);
        settings_ = settings;
        callback_ = std::move(callback);
    }
    running_.store(true);
    thread_ = std::thread(&CaptureEngine::run, this);
}

void CaptureEngine::updateSettings(const CaptureSettings& settings) {
    std::lock_guard<std::mutex> lock(settingsMutex_);
    settings_ = settings;
    Log::info(QStringLiteral("Capture"), QStringLiteral("更新采集设置：%1×%2 @ %3fps CRF %4")
                                             .arg(settings.width).arg(settings.height).arg(settings.fps).arg(settings.crf));
}

void CaptureEngine::stop() {
    const bool wasRunning = running_.load();
    running_.store(false);
    if (thread_.joinable()) thread_.join();
    if (wasRunning) Log::info(QStringLiteral("Capture"), QStringLiteral("屏幕采集已停止"));
}

void CaptureEngine::run() {
#if !defined(Q_OS_WIN)
    emit errorOccurred(QStringLiteral("屏幕采集目前仅支持 Windows"));
    running_.store(false);
    return;
#else
    HDC screenDc = GetDC(nullptr);
    if (!screenDc) {
        Log::error(QStringLiteral("Capture"), QStringLiteral("无法获取桌面 DC"));
        emit errorOccurred(QStringLiteral("无法获取桌面 DC"));
        running_.store(false);
        return;
    }
    const int srcW = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    const int srcH = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    const int srcX = GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int srcY = GetSystemMetrics(SM_YVIRTUALSCREEN);
    Log::info(QStringLiteral("Capture"), QStringLiteral("桌面尺寸：%1×%2（虚拟桌面起点 %3,%4）").arg(srcW).arg(srcH).arg(srcX).arg(srcY));
    if (srcW <= 0 || srcH <= 0) {
        ReleaseDC(nullptr, screenDc);
        Log::error(QStringLiteral("Capture"), QStringLiteral("无法获取桌面尺寸"));
        emit errorOccurred(QStringLiteral("无法获取桌面尺寸"));
        running_.store(false);
        return;
    }

    HDC memDc = CreateCompatibleDC(screenDc);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = srcW;
    bmi.bmiHeader.biHeight = -srcH;  // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(memDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ oldObj = bitmap ? SelectObject(memDc, bitmap) : nullptr;
    if (!bitmap) {
        DeleteDC(memDc);
        ReleaseDC(nullptr, screenDc);
        Log::error(QStringLiteral("Capture"), QStringLiteral("无法创建 DIB 位图"));
        emit errorOccurred(QStringLiteral("无法创建 DIB 位图"));
        running_.store(false);
        return;
    }

    Encoder enc;
    const uint8_t* srcData[4] = {static_cast<const uint8_t*>(bits), nullptr, nullptr, nullptr};
    int srcLinesize[4] = {srcW * 4, 0, 0, 0};
    QElapsedTimer timer;
    timer.start();
    QElapsedTimer statTimer;
    statTimer.start();
    int statFrames = 0;
    qint64 statBytes = 0;

    while (running_.load()) {
        CaptureSettings cfg;
        {
            std::lock_guard<std::mutex> lock(settingsMutex_);
            cfg = settings_;
        }
        if (cfg.width < 160 || cfg.height < 90 || cfg.fps < 1 || cfg.fps > 60) {
            cfg = CaptureSettings{};
        }
        cfg.width &= ~1;   // x264 requires even dimensions
        cfg.height &= ~1;
        if (!enc.matches(srcW, srcH, cfg)) {
            enc.close();
            if (!enc.init(srcW, srcH, cfg)) {
                Log::error(QStringLiteral("Capture"), QStringLiteral("H.264 编码器初始化失败（%1×%2 @ %3fps CRF %4）")
                                                          .arg(cfg.width).arg(cfg.height).arg(cfg.fps).arg(cfg.crf));
                emit errorOccurred(QStringLiteral("H.264 编码器初始化失败"));
                break;
            }
            Log::info(QStringLiteral("Capture"), QStringLiteral("H.264 编码器就绪：源 %1×%2 → 输出 %3×%4 @ %5fps CRF %6 · 码率上限 %7 kbps · 关键帧间隔 %8 帧")
                                                     .arg(srcW).arg(srcH).arg(cfg.width).arg(cfg.height).arg(cfg.fps).arg(cfg.crf)
                                                     .arg(enc.maxBitrateKbps).arg(cfg.fps));
        }

        const auto frameStart = std::chrono::steady_clock::now();
        BOOL ok = BitBlt(memDc, 0, 0, srcW, srcH, screenDc, srcX, srcY, SRCCOPY | CAPTUREBLT);
        if (!ok) {
            Log::error(QStringLiteral("Capture"), QStringLiteral("BitBlt 失败：GetLastError=%1").arg(static_cast<quint32>(GetLastError())));
            break;
        }

        av_frame_make_writable(enc.frame);
        sws_scale(enc.sws, srcData, srcLinesize, 0, srcH, enc.frame->data, enc.frame->linesize);
        static qint64 ptsCounter = 0;
        enc.frame->pts = ptsCounter++;

        if (avcodec_send_frame(enc.ctx, enc.frame) < 0) {
            Log::error(QStringLiteral("Capture"), QStringLiteral("avcodec_send_frame 失败"));
            break;
        }
        while (avcodec_receive_packet(enc.ctx, enc.packet) == 0) {
            QByteArray annexb(reinterpret_cast<const char*>(enc.packet->data), enc.packet->size);
            statFrames++;
            statBytes += annexb.size();
            av_packet_unref(enc.packet);
            FrameCallback cb;
            {
                std::lock_guard<std::mutex> lock(settingsMutex_);
                cb = callback_;
            }
            if (cb) cb(annexb, timer.elapsed());
        }

        if (statTimer.elapsed() >= 5000) {
            const double secs = statTimer.elapsed() / 1000.0;
            Log::info(QStringLiteral("Capture"), QStringLiteral("采集统计：编码 %1 帧 / %2 KB（%3 fps，%4 kbps）")
                                                     .arg(statFrames).arg(statBytes / 1024)
                                                     .arg(statFrames / secs, 0, 'f', 1)
                                                     .arg(statBytes * 8.0 / 1000.0 / secs, 0, 'f', 0));
            statFrames = 0;
            statBytes = 0;
            statTimer.restart();
        }

        const auto frameEnd = std::chrono::steady_clock::now();
        const auto budget = std::chrono::microseconds(1'000'000 / cfg.fps);
        const auto spent = std::chrono::duration_cast<std::chrono::microseconds>(frameEnd - frameStart);
        if (spent < budget) {
            QThread::usleep(static_cast<unsigned long>((budget - spent).count()));
        }
    }

    enc.close();
    if (oldObj) SelectObject(memDc, oldObj);
    if (bitmap) DeleteObject(bitmap);
    DeleteDC(memDc);
    ReleaseDC(nullptr, screenDc);
    running_.store(false);
#endif
}
