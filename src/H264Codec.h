#pragma once

#include <QByteArray>
#include <QVideoFrame>
#include <cstdint>
#include <optional>
#include <vector>

class ISVCEncoder;
class ISVCDecoder;

namespace dfl {

struct EncodedAccessUnit
{
    QByteArray annexB;
    bool isKeyframe = false;
};

class OpenH264Encoder
{
public:
    OpenH264Encoder();
    ~OpenH264Encoder();

    OpenH264Encoder(const OpenH264Encoder &) = delete;
    OpenH264Encoder &operator=(const OpenH264Encoder &) = delete;

    void configure(int fps, int bitrateKbps, int gopSize = 60);
    void forceIdr();

    std::optional<EncodedAccessUnit> encode(const QVideoFrame &frame);

private:
    bool ensureInitialized(int width, int height);
    void destroy();
    bool convertToI420(const QVideoFrame &frame, int &outW, int &outH);

    ISVCEncoder *m_encoder = nullptr;
    int m_width = 0;
    int m_height = 0;
    int m_fps = 30;
    int m_bitrateKbps = 4000;
    int m_gopSize = 60;
    bool m_paramDirty = false;
    bool m_forceNextIdr = true;
    int64_t m_timestampMs = 0;

    std::vector<uint8_t> m_i420Buffer;
};

class OpenH264Decoder
{
public:
    OpenH264Decoder();
    ~OpenH264Decoder();

    OpenH264Decoder(const OpenH264Decoder &) = delete;
    OpenH264Decoder &operator=(const OpenH264Decoder &) = delete;

    bool reset();
    std::optional<QVideoFrame> decode(const uint8_t *annexB, int size);

private:
    void destroy();
    ISVCDecoder *m_decoder = nullptr;
};

} // namespace dfl
