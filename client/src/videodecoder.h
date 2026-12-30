#pragma once

#include <QImage>
#include <QObject>
#include <QByteArray>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
}

// Decodes H.264 Annex-B frames into RGBA QImage for the controller view.
class VideoDecoder : public QObject {
    Q_OBJECT
public:
    explicit VideoDecoder(QObject* parent = nullptr);
    ~VideoDecoder() override;

    bool decode(const QByteArray& annexb, QImage& out);

private:
    AVCodecContext* ctx_ = nullptr;
    AVFrame* frame_ = nullptr;
    AVPacket* packet_ = nullptr;
    SwsContext* sws_ = nullptr;
    int swsW_ = 0, swsH_ = 0;
};
