#include "audio.h"

#include "logging.h"

#include <QElapsedTimer>
#include <QThread>

extern "C" {
#include <libavutil/channel_layout.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>
}

#if defined(Q_OS_WIN)
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <mmsystem.h>
#include <objbase.h>
const GUID kSubtypePcm = {0x00000001, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
const GUID kSubtypeIeeeFloat = {0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
#endif

#include <cstdio>
#include <cstring>

namespace {

constexpr int kSampleRate = 16000;
constexpr int kFrameSamples = 640;                  // 40ms @ 16kHz
constexpr int kFrameBytesMuLaw = kFrameSamples;     // 8-bit mu-law mono (128 kbps, base64 ~171 kbps)
constexpr int kFrameBytesPcm = kFrameSamples * 2;   // s16 mono (playback)

// G.711 mu-law companding (halves audio bandwidth compared to raw PCM16).
quint8 linearToMuLaw(qint16 sample) {
    int pcm = sample;
    int sign = 0;
    if (pcm < 0) {
        sign = 0x80;
        pcm = -pcm;
    }
    if (pcm > 32635) pcm = 32635;
    pcm += 0x84;
    int exponent = 7;
    for (int expMask = 0x4000; (pcm & expMask) == 0 && exponent > 0; exponent--, expMask >>= 1) {}
    const int mantissa = (pcm >> (exponent + 3)) & 0x0F;
    return static_cast<quint8>(~(sign | (exponent << 4) | mantissa));
}

qint16 muLawToLinear(quint8 mu) {
    mu = static_cast<quint8>(~mu);
    const int sign = mu & 0x80;
    const int exponent = (mu >> 4) & 0x07;
    const int mantissa = mu & 0x0F;
    int sample = ((mantissa << 3) + 0x84) << exponent;
    sample -= 0x84;
    return static_cast<qint16>(sign ? -sample : sample);
}

#if defined(Q_OS_WIN)
const CLSID CLSID_MMDeviceEnumeratorLocal = {0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}};
const IID IID_IMMDeviceEnumeratorLocal = {0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}};
const IID IID_IAudioClientLocal = {0x1CB9AD4C, 0xDBFA, 0x4C32, {0xB1, 0x78, 0xC2, 0xF5, 0x68, 0xA7, 0x03, 0xB2}};
const IID IID_IAudioCaptureClientLocal = {0xC8ADBD64, 0xE71E, 0x48A0, {0xA4, 0xDE, 0x18, 0x5C, 0x39, 0x5C, 0xD3, 0x17}};

AVSampleFormat waveFormatToSampleFormat(const WAVEFORMATEX* fmt) {
    if (fmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE) {
        const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(fmt);
        if (ext->SubFormat == kSubtypeIeeeFloat) return AV_SAMPLE_FMT_FLT;
        if (ext->SubFormat == kSubtypePcm) {
            return fmt->wBitsPerSample == 32 ? AV_SAMPLE_FMT_S32 : AV_SAMPLE_FMT_S16;
        }
    }
    if (fmt->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) return AV_SAMPLE_FMT_FLT;
    return fmt->wBitsPerSample == 32 ? AV_SAMPLE_FMT_S32 : AV_SAMPLE_FMT_S16;
}

int64_t waveChannelLayout(const WAVEFORMATEX* fmt) {
    if (fmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE) {
        const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(fmt);
        if (ext->dwChannelMask) return static_cast<int64_t>(ext->dwChannelMask);
    }
    switch (fmt->nChannels) {
        case 1: return AV_CH_LAYOUT_MONO;
        case 2: return AV_CH_LAYOUT_STEREO;
        case 4: return AV_CH_LAYOUT_QUAD;
        case 6: return AV_CH_LAYOUT_5POINT1;
        case 8: return AV_CH_LAYOUT_7POINT1;
        default: return AV_CH_LAYOUT_STEREO;
    }
}
#endif

}  // namespace

AudioCapture::AudioCapture(QObject* parent) : QObject(parent) {}
AudioCapture::~AudioCapture() { stop(); }

void AudioCapture::start(FrameCallback callback) {
    stop();
    Log::info(QStringLiteral("Audio"), QStringLiteral("启动系统声音采集"));
    {
        std::lock_guard<std::mutex> lock(cbMutex_);
        callback_ = std::move(callback);
    }
    running_.store(true);
    thread_ = std::thread(&AudioCapture::run, this);
}

void AudioCapture::stop() {
    const bool wasRunning = running_.load();
    running_.store(false);
    if (thread_.joinable()) thread_.join();
    if (wasRunning) Log::info(QStringLiteral("Audio"), QStringLiteral("系统声音采集已停止"));
}

void AudioCapture::run() {
#if !defined(Q_OS_WIN)
    emit errorOccurred(QStringLiteral("音频采集目前仅支持 Windows"));
    running_.store(false);
    return;
#else
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(hr)) {
        Log::error(QStringLiteral("Audio"), QStringLiteral("COM 初始化失败 hr=0x%1").arg(static_cast<quint32>(hr), 8, 16, QLatin1Char('0')));
        emit errorOccurred(QStringLiteral("COM 初始化失败"));
        running_.store(false);
        return;
    }

    IMMDeviceEnumerator* enumerator = nullptr;
    IMMDevice* device = nullptr;
    IAudioClient* client = nullptr;
    IAudioCaptureClient* capture = nullptr;
    WAVEFORMATEX* mixFmt = nullptr;
    SwrContext* swr = nullptr;
    uint8_t* outBuf = nullptr;

    do {
        HRESULT hrEnum = CoCreateInstance(CLSID_MMDeviceEnumeratorLocal, nullptr, CLSCTX_ALL,
                                          IID_IMMDeviceEnumeratorLocal, reinterpret_cast<void**>(&enumerator));
        if (FAILED(hrEnum)) {
            const QString detail = QStringLiteral("无法创建音频设备枚举器 (hr=0x%1)").arg(static_cast<quint32>(hrEnum), 8, 16, QLatin1Char('0'));
            Log::error(QStringLiteral("Audio"), detail);
            emit errorOccurred(detail);
            break;
        }
        HRESULT hrDevice = enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &device);
        if (FAILED(hrDevice)) {
            const QString detail = QStringLiteral("未找到默认播放设备 (hr=0x%1)").arg(static_cast<quint32>(hrDevice), 8, 16, QLatin1Char('0'));
            Log::error(QStringLiteral("Audio"), detail);
            emit errorOccurred(detail);
            break;
        }
        HRESULT hrActivate = device->Activate(IID_IAudioClientLocal, CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client));
        if (FAILED(hrActivate)) {
            const QString detail = QStringLiteral("无法激活音频客户端 (hr=0x%1)").arg(static_cast<quint32>(hrActivate), 8, 16, QLatin1Char('0'));
            Log::error(QStringLiteral("Audio"), detail);
            emit errorOccurred(detail);
            break;
        }
        HRESULT hrMix = client->GetMixFormat(&mixFmt);
        if (FAILED(hrMix)) {
            const QString detail = QStringLiteral("无法获取混音格式 (hr=0x%1)").arg(static_cast<quint32>(hrMix), 8, 16, QLatin1Char('0'));
            Log::error(QStringLiteral("Audio"), detail);
            emit errorOccurred(detail);
            break;
        }
        Log::info(QStringLiteral("Audio"), QStringLiteral("默认播放设备混音格式：%1 Hz · %2 声道 · %3 bit · tag=0x%4")
                                               .arg(mixFmt->nSamplesPerSec).arg(mixFmt->nChannels).arg(mixFmt->wBitsPerSample)
                                               .arg(mixFmt->wFormatTag, 0, 16));
        HRESULT hrInit = client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK,
                                            5000000, 0, mixFmt, nullptr);
        if (FAILED(hrInit)) {
            const QString detail = QStringLiteral("无法初始化回环采集 (hr=0x%1)").arg(static_cast<quint32>(hrInit), 8, 16, QLatin1Char('0'));
            Log::error(QStringLiteral("Audio"), detail);
            emit errorOccurred(detail);
            break;
        }
        HRESULT hrSvc = client->GetService(IID_IAudioCaptureClientLocal, reinterpret_cast<void**>(&capture));
        if (FAILED(hrSvc)) {
            const QString detail = QStringLiteral("无法获取采集服务 (hr=0x%1)").arg(static_cast<quint32>(hrSvc), 8, 16, QLatin1Char('0'));
            Log::error(QStringLiteral("Audio"), detail);
            emit errorOccurred(detail);
            break;
        }

        const AVSampleFormat inFmt = waveFormatToSampleFormat(mixFmt);
        const int64_t inLayout = waveChannelLayout(mixFmt);
        AVChannelLayout outCh = {}, inCh = {};
        av_channel_layout_default(&outCh, 1);
        av_channel_layout_from_mask(&inCh, static_cast<uint64_t>(inLayout));
        if (swr_alloc_set_opts2(&swr, &outCh, AV_SAMPLE_FMT_S16, kSampleRate,
                                &inCh, inFmt, mixFmt->nSamplesPerSec, 0, nullptr) < 0 || !swr || swr_init(swr) < 0) {
            av_channel_layout_uninit(&outCh);
            av_channel_layout_uninit(&inCh);
            Log::error(QStringLiteral("Audio"), QStringLiteral("swresample 初始化失败（inFmt=%1 layout=0x%2）")
                                                    .arg(int(inFmt)).arg(static_cast<quint64>(inLayout), 0, 16));
            emit errorOccurred(QStringLiteral("音频重采样初始化失败"));
            break;
        }
        av_channel_layout_uninit(&outCh);
        av_channel_layout_uninit(&inCh);
        av_samples_alloc(&outBuf, nullptr, 1, kFrameSamples, AV_SAMPLE_FMT_S16, 0);
        HRESULT hrStart = client->Start();
        if (FAILED(hrStart)) {
            const QString detail = QStringLiteral("启动回环采集失败 (hr=0x%1)").arg(static_cast<quint32>(hrStart), 8, 16, QLatin1Char('0'));
            Log::error(QStringLiteral("Audio"), detail);
            emit errorOccurred(detail);
            break;
        }
        Log::info(QStringLiteral("Audio"), QStringLiteral("系统声音采集已启动（WASAPI Loopback → 16kHz 单声道 μ-law 8bit，约 128 kbps）"));

        QByteArray pending;
        QElapsedTimer statTimer;
        statTimer.start();
        int statFrames = 0;
        int statSilent = 0;
        while (running_.load()) {
            UINT32 packetSize = 0;
            if (FAILED(capture->GetNextPacketSize(&packetSize)) || packetSize == 0) {
                QThread::msleep(10);
                continue;
            }
            BYTE* data = nullptr;
            UINT32 numFrames = 0;
            DWORD flags = 0;
            if (FAILED(capture->GetBuffer(&data, &numFrames, &flags, nullptr, nullptr))) continue;
            if (numFrames > 0 && !(flags & AUDCLNT_BUFFERFLAGS_SILENT)) {
                const uint8_t* in[8] = {nullptr};
                in[0] = data;
                int outCount = swr_convert(swr, &outBuf, kFrameSamples, in, static_cast<int>(numFrames));
                if (outCount > 0) {
                    const auto* samples = reinterpret_cast<const qint16*>(outBuf);
                    QByteArray encoded(outCount, Qt::Uninitialized);
                    for (int i = 0; i < outCount; ++i) {
                        encoded[i] = static_cast<char>(linearToMuLaw(samples[i]));
                    }
                    pending.append(encoded);
                }
            } else if (flags & AUDCLNT_BUFFERFLAGS_SILENT) {
                statSilent++;
            }
            capture->ReleaseBuffer(numFrames);
            while (pending.size() >= kFrameBytesMuLaw) {
                QByteArray frame = pending.left(kFrameBytesMuLaw);
                pending.remove(0, kFrameBytesMuLaw);
                statFrames++;
                FrameCallback cb;
                {
                    std::lock_guard<std::mutex> lock(cbMutex_);
                    cb = callback_;
                }
                if (cb) cb(frame);
            }
            if (statTimer.elapsed() >= 5000) {
                const double secs = statTimer.elapsed() / 1000.0;
                Log::info(QStringLiteral("Audio"), QStringLiteral("声音采集统计：%1 帧（%2 fps）· 静音包 %3")
                                                       .arg(statFrames).arg(statFrames / secs, 0, 'f', 1).arg(statSilent));
                statFrames = 0;
                statSilent = 0;
                statTimer.restart();
            }
        }
        client->Stop();
    } while (false);

    Log::info(QStringLiteral("Audio"), QStringLiteral("系统声音采集线程退出"));

    if (outBuf) av_freep(&outBuf);
    if (swr) swr_free(&swr);
    if (capture) capture->Release();
    if (client) client->Release();
    if (device) device->Release();
    if (enumerator) enumerator->Release();
    if (mixFmt) CoTaskMemFree(mixFmt);
    CoUninitialize();
    running_.store(false);
#endif
}

AudioPlayer::AudioPlayer(QObject* parent) : QObject(parent) {}
AudioPlayer::~AudioPlayer() { stop(); }

void AudioPlayer::start() {
    stop();
#if defined(Q_OS_WIN)
    WAVEFORMATEX wf{};
    wf.wFormatTag = WAVE_FORMAT_PCM;
    wf.nChannels = 1;
    wf.nSamplesPerSec = kSampleRate;
    wf.wBitsPerSample = 16;
    wf.nBlockAlign = 2;
    wf.nAvgBytesPerSec = kSampleRate * 2;
    HWAVEOUT hwo = nullptr;
    const MMRESULT res = waveOutOpen(&hwo, WAVE_MAPPER, &wf, 0, 0, CALLBACK_NULL);
    if (res != MMSYSERR_NOERROR) {
        Log::warn(QStringLiteral("Audio"), QStringLiteral("waveOutOpen 失败：code=%1，控制端将不播放声音").arg(static_cast<unsigned>(res)));
        waveOut_ = nullptr;
        return;
    }
    Log::info(QStringLiteral("Audio"), QStringLiteral("音频播放已启动（waveOut 16kHz 单声道 PCM16，输入 μ-law）"));
    waveOut_ = hwo;
    running_.store(true);
    thread_ = std::thread(&AudioPlayer::pump, this);
#endif
}

void AudioPlayer::stop() {
    const bool wasRunning = running_.load();
    running_.store(false);
    if (thread_.joinable()) thread_.join();
#if defined(Q_OS_WIN)
    if (waveOut_) {
        HWAVEOUT hwo = static_cast<HWAVEOUT>(waveOut_);
        waveOutReset(hwo);
        waveOutClose(hwo);
        waveOut_ = nullptr;
    }
#endif
    std::lock_guard<std::mutex> lock(mutex_);
    buffer_.clear();
    if (wasRunning) Log::info(QStringLiteral("Audio"), QStringLiteral("音频播放已停止"));
}

void AudioPlayer::enqueue(const QByteArray& muLaw) {
    if (!running_.load() || muLaw.isEmpty()) return;
    // 解码 μ-law → PCM16 后进入播放缓冲
    QByteArray pcm;
    pcm.resize(muLaw.size() * 2);
    auto* dst = reinterpret_cast<qint16*>(pcm.data());
    const auto* src = reinterpret_cast<const quint8*>(muLaw.constData());
    for (int i = 0; i < muLaw.size(); ++i) dst[i] = muLawToLinear(src[i]);
    std::lock_guard<std::mutex> lock(mutex_);
    buffer_.append(pcm);
    // 上限 ~0.5s，防止积压导致延迟
    if (buffer_.size() > kFrameBytesPcm * 12) buffer_.remove(0, buffer_.size() - kFrameBytesPcm * 12);
}

void AudioPlayer::pump() {
#if defined(Q_OS_WIN)
    while (running_.load()) {
        QByteArray chunk;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (buffer_.size() >= kFrameBytesPcm) {
                chunk = buffer_.left(kFrameBytesPcm);
                buffer_.remove(0, kFrameBytesPcm);
            }
        }
        if (chunk.isEmpty()) {
            QThread::msleep(10);
            continue;
        }
        HWAVEOUT hwo = static_cast<HWAVEOUT>(waveOut_);
        WAVEHDR hdr{};
        hdr.lpData = chunk.data();
        hdr.dwBufferLength = chunk.size();
        if (waveOutPrepareHeader(hwo, &hdr, sizeof(WAVEHDR)) == MMSYSERR_NOERROR) {
            if (waveOutWrite(hwo, &hdr, sizeof(WAVEHDR)) == MMSYSERR_NOERROR) {
                while (running_.load() && !(hdr.dwFlags & WHDR_DONE)) QThread::msleep(2);
            }
            waveOutUnprepareHeader(hwo, &hdr, sizeof(WAVEHDR));
        }
    }
#endif
}
