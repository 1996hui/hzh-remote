#include "videodecoder.h"

#include "logging.h"

#include <cstdio>
#include <cstring>

VideoDecoder::VideoDecoder(QObject* parent) : QObject(parent) {
    const AVCodec* codec = avcodec_find_decoder(AV_CODEC_ID_H264);
    if (!codec) {
        Log::error(QStringLiteral("Decoder"), QStringLiteral("找不到 H.264 解码器"));
        return;
    }
    ctx_ = avcodec_alloc_context3(codec);
    if (!ctx_) return;
    ctx_->thread_count = 2;
    if (avcodec_open2(ctx_, codec, nullptr) < 0) {
        Log::error(QStringLiteral("Decoder"), QStringLiteral("H.264 解码器打开失败"));
        avcodec_free_context(&ctx_);
        return;
    }
    frame_ = av_frame_alloc();
    packet_ = av_packet_alloc();
    Log::info(QStringLiteral("Decoder"), QStringLiteral("H.264 解码器就绪"));
}

VideoDecoder::~VideoDecoder() {
    if (sws_) sws_freeContext(sws_);
    if (frame_) av_frame_free(&frame_);
    if (packet_) av_packet_free(&packet_);
    if (ctx_) avcodec_free_context(&ctx_);
}

bool VideoDecoder::decode(const QByteArray& annexb, QImage& out) {
    if (!ctx_ || !frame_ || !packet_ || annexb.isEmpty()) return false;
    static bool loggedFirst = false;
    static int failCount = 0;
    av_new_packet(packet_, annexb.size());
    std::memcpy(packet_->data, annexb.constData(), annexb.size());
    if (avcodec_send_packet(ctx_, packet_) < 0) {
        av_packet_unref(packet_);
        failCount++;
        if (failCount == 1 || failCount % 100 == 0) {
            Log::warn(QStringLiteral("Decoder"), QStringLiteral("avcodec_send_packet 失败（累计 %1 次，%2 字节）").arg(failCount).arg(annexb.size()));
        }
        return false;
    }
    av_packet_unref(packet_);

    bool got = false;
    while (avcodec_receive_frame(ctx_, frame_) == 0) {
        const int w = frame_->width;
        const int h = frame_->height;
        if (!sws_ || swsW_ != w || swsH_ != h) {
            if (sws_) sws_freeContext(sws_);
            sws_ = sws_getContext(w, h, static_cast<AVPixelFormat>(frame_->format),
                                  w, h, AV_PIX_FMT_RGBA, SWS_BILINEAR, nullptr, nullptr, nullptr);
            swsW_ = w;
            swsH_ = h;
            if (sws_) Log::info(QStringLiteral("Decoder"), QStringLiteral("解码输出尺寸：%1×%2 fmt=%3").arg(w).arg(h).arg(frame_->format));
        }
        if (!sws_) { av_frame_unref(frame_); return false; }
        QImage img(w, h, QImage::Format_RGBA8888);
        uint8_t* dst[4] = {img.bits(), nullptr, nullptr, nullptr};
        int dstStride[4] = {w * 4, 0, 0, 0};
        sws_scale(sws_, frame_->data, frame_->linesize, 0, h, dst, dstStride);
        out = img;
        got = true;
        av_frame_unref(frame_);
        if (!loggedFirst) {
            loggedFirst = true;
            Log::info(QStringLiteral("Decoder"), QStringLiteral("首帧解码成功：%1×%2").arg(w).arg(h));
        }
    }
    return got;
}
