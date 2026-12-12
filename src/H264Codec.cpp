#include "H264Codec.h"

#include <QImage>
#include <QVideoFrameFormat>
#include <algorithm>
#include <cstring>
#include <wels/codec_api.h>

namespace dfl {

namespace {

inline uint8_t clampByte(int v)
{
    return static_cast<uint8_t>(v < 0 ? 0 : (v > 255 ? 255 : v));
}

void rgbaToI420(const uint8_t *rgba,
                int srcStride,
                int width,
                int height,
                uint8_t *dstY,
                uint8_t *dstU,
                uint8_t *dstV)
{
    const int uvStride = width / 2;
    for (int y = 0; y < height; y += 2) {
        const uint8_t *row0 = rgba + static_cast<size_t>(y) * srcStride;
        const uint8_t *row1 = rgba + static_cast<size_t>(y + 1) * srcStride;
        uint8_t *yOut0 = dstY + static_cast<size_t>(y) * width;
        uint8_t *yOut1 = dstY + static_cast<size_t>(y + 1) * width;
        uint8_t *uOut = dstU + static_cast<size_t>(y / 2) * uvStride;
        uint8_t *vOut = dstV + static_cast<size_t>(y / 2) * uvStride;

        for (int x = 0; x < width; x += 2) {
            const int r00 = row0[x * 4 + 0];
            const int g00 = row0[x * 4 + 1];
            const int b00 = row0[x * 4 + 2];

            const int r01 = row0[(x + 1) * 4 + 0];
            const int g01 = row0[(x + 1) * 4 + 1];
            const int b01 = row0[(x + 1) * 4 + 2];

            const int r10 = row1[x * 4 + 0];
            const int g10 = row1[x * 4 + 1];
            const int b10 = row1[x * 4 + 2];

            const int r11 = row1[(x + 1) * 4 + 0];
            const int g11 = row1[(x + 1) * 4 + 1];
            const int b11 = row1[(x + 1) * 4 + 2];

            // BT.601 studio swing integer math
            yOut0[x] = clampByte(((66 * r00 + 129 * g00 + 25 * b00 + 128) >> 8) + 16);
            yOut0[x + 1] = clampByte(((66 * r01 + 129 * g01 + 25 * b01 + 128) >> 8) + 16);
            yOut1[x] = clampByte(((66 * r10 + 129 * g10 + 25 * b10 + 128) >> 8) + 16);
            yOut1[x + 1] = clampByte(((66 * r11 + 129 * g11 + 25 * b11 + 128) >> 8) + 16);

            const int rAvg = (r00 + r01 + r10 + r11 + 2) >> 2;
            const int gAvg = (g00 + g01 + g10 + g11 + 2) >> 2;
            const int bAvg = (b00 + b01 + b10 + b11 + 2) >> 2;

            uOut[x / 2] = clampByte(((-38 * rAvg - 74 * gAvg + 112 * bAvg + 128) >> 8) + 128);
            vOut[x / 2] = clampByte(((112 * rAvg - 94 * gAvg - 18 * bAvg + 128) >> 8) + 128);
        }
    }
}

} // namespace

// ===================== OpenH264Encoder =====================

OpenH264Encoder::OpenH264Encoder() = default;

OpenH264Encoder::~OpenH264Encoder()
{
    destroy();
}

void OpenH264Encoder::destroy()
{
    if (m_encoder) {
        m_encoder->Uninitialize();
        WelsDestroySVCEncoder(m_encoder);
        m_encoder = nullptr;
    }
    m_width = 0;
    m_height = 0;
}

void OpenH264Encoder::configure(int fps, int bitrateKbps, int gopSize)
{
    const int newFps = std::clamp(fps, 1, 120);
    const int newBitrate = std::clamp(bitrateKbps, 300, 50000);
    const int newGop = std::clamp(gopSize, 1, 300);
    if (newFps != m_fps || newBitrate != m_bitrateKbps || newGop != m_gopSize) {
        m_fps = newFps;
        m_bitrateKbps = newBitrate;
        m_gopSize = newGop;
        m_paramDirty = true;
    }
}

void OpenH264Encoder::forceIdr()
{
    m_forceNextIdr = true;
}

bool OpenH264Encoder::ensureInitialized(int width, int height)
{
    if (m_encoder && width == m_width && height == m_height && !m_paramDirty) {
        return true;
    }

    destroy();
    if (WelsCreateSVCEncoder(&m_encoder) != 0 || !m_encoder) {
        m_encoder = nullptr;
        return false;
    }

    int traceLevel = WELS_LOG_QUIET;
    m_encoder->SetOption(ENCODER_OPTION_TRACE_LEVEL, &traceLevel);

    SEncParamExt param{};
    m_encoder->GetDefaultParams(&param);

    param.iUsageType = CAMERA_VIDEO_REAL_TIME;
    param.fMaxFrameRate = static_cast<float>(m_fps);
    param.iPicWidth = width;
    param.iPicHeight = height;
    param.iTargetBitrate = m_bitrateKbps * 1000;
    param.iMaxBitrate = m_bitrateKbps * 1500;
    param.iRCMode = RC_BITRATE_MODE;
    param.iTemporalLayerNum = 1;
    param.iSpatialLayerNum = 1;
    param.uiIntraPeriod = static_cast<unsigned int>(m_gopSize);
    param.eSpsPpsIdStrategy = CONSTANT_ID;
    param.bPrefixNalAddingCtrl = false;
    param.bEnableSSEI = false;
    param.bSimulcastAVC = false;
    param.iPaddingFlag = 0;
    param.iEntropyCodingModeFlag = 0; // CAVLC Constrained Baseline for zero latency
    param.bEnableFrameSkip = false;
    param.iMaxQp = 42;
    param.iMinQp = 16;
    param.iComplexityMode = LOW_COMPLEXITY;
    param.bEnableDenoise = false;
    param.bEnableBackgroundDetection = true;
    param.bEnableAdaptiveQuant = true;
    param.bEnableSceneChangeDetect = false;
    param.iMultipleThreadIdc = 2;

    param.sSpatialLayers[0].iVideoWidth = width;
    param.sSpatialLayers[0].iVideoHeight = height;
    param.sSpatialLayers[0].fFrameRate = static_cast<float>(m_fps);
    param.sSpatialLayers[0].iSpatialBitrate = param.iTargetBitrate;
    param.sSpatialLayers[0].iMaxSpatialBitrate = param.iMaxBitrate;
    param.sSpatialLayers[0].uiProfileIdc = PRO_BASELINE;
    param.sSpatialLayers[0].sSliceArgument.uiSliceMode = SM_SINGLE_SLICE;

    if (m_encoder->InitializeExt(&param) != cmResultSuccess) {
        destroy();
        return false;
    }

    int videoFormat = videoFormatI420;
    m_encoder->SetOption(ENCODER_OPTION_DATAFORMAT, &videoFormat);

    m_width = width;
    m_height = height;
    m_paramDirty = false;
    m_forceNextIdr = true;
    m_timestampMs = 0;
    return true;
}

bool OpenH264Encoder::convertToI420(const QVideoFrame &inputFrame, int &outW, int &outH)
{
    if (!inputFrame.isValid()) {
        return false;
    }

    QVideoFrame frame(inputFrame);
    const int rawW = frame.width();
    const int rawH = frame.height();
    outW = rawW - (rawW % 2);
    outH = rawH - (rawH % 2);
    if (outW <= 0 || outH <= 0) {
        return false;
    }

    const size_t ySize = static_cast<size_t>(outW) * outH;
    const size_t uvWidth = static_cast<size_t>(outW / 2);
    const size_t uvHeight = static_cast<size_t>(outH / 2);
    const size_t uvSize = uvWidth * uvHeight;
    m_i420Buffer.resize(ySize + uvSize * 2);

    uint8_t *dstY = m_i420Buffer.data();
    uint8_t *dstU = dstY + ySize;
    uint8_t *dstV = dstU + uvSize;

    const auto pixFmt = frame.pixelFormat();
    if ((pixFmt == QVideoFrameFormat::Format_YUV420P || pixFmt == QVideoFrameFormat::Format_YV12)
        && frame.map(QVideoFrame::ReadOnly)) {
        const uint8_t *srcY = frame.bits(0);
        const int strideY = frame.bytesPerLine(0);
        const int uPlane = (pixFmt == QVideoFrameFormat::Format_YV12) ? 2 : 1;
        const int vPlane = (pixFmt == QVideoFrameFormat::Format_YV12) ? 1 : 2;
        const uint8_t *srcU = frame.bits(uPlane);
        const uint8_t *srcV = frame.bits(vPlane);
        const int strideU = frame.bytesPerLine(uPlane);
        const int strideV = frame.bytesPerLine(vPlane);

        for (int y = 0; y < outH; ++y) {
            std::memcpy(dstY + static_cast<size_t>(y) * outW, srcY + y * strideY, outW);
        }
        for (size_t y = 0; y < uvHeight; ++y) {
            std::memcpy(dstU + y * uvWidth, srcU + y * strideU, uvWidth);
            std::memcpy(dstV + y * uvWidth, srcV + y * strideV, uvWidth);
        }
        frame.unmap();
        return true;
    }

    if ((pixFmt == QVideoFrameFormat::Format_NV12 || pixFmt == QVideoFrameFormat::Format_NV21)
        && frame.map(QVideoFrame::ReadOnly)) {
        const uint8_t *srcY = frame.bits(0);
        const int strideY = frame.bytesPerLine(0);
        const uint8_t *srcUV = frame.bits(1);
        const int strideUV = frame.bytesPerLine(1);
        const bool isNv12 = (pixFmt == QVideoFrameFormat::Format_NV12);

        for (int y = 0; y < outH; ++y) {
            std::memcpy(dstY + static_cast<size_t>(y) * outW, srcY + y * strideY, outW);
        }
        for (size_t y = 0; y < uvHeight; ++y) {
            const uint8_t *row = srcUV + y * strideUV;
            uint8_t *uRow = dstU + y * uvWidth;
            uint8_t *vRow = dstV + y * uvWidth;
            if (isNv12) {
                for (size_t x = 0; x < uvWidth; ++x) {
                    uRow[x] = row[x * 2];
                    vRow[x] = row[x * 2 + 1];
                }
            } else {
                for (size_t x = 0; x < uvWidth; ++x) {
                    vRow[x] = row[x * 2];
                    uRow[x] = row[x * 2 + 1];
                }
            }
        }
        frame.unmap();
        return true;
    }

    // Universal fallback via QImage RGBA8888
    QImage img = frame.toImage();
    if (img.isNull()) {
        return false;
    }
    if (img.format() != QImage::Format_RGBA8888 && img.format() != QImage::Format_RGBX8888) {
        img = img.convertedTo(QImage::Format_RGBA8888);
    }
    rgbaToI420(img.constBits(), static_cast<int>(img.bytesPerLine()), outW, outH, dstY, dstU, dstV);
    return true;
}

std::optional<EncodedAccessUnit> OpenH264Encoder::encode(const QVideoFrame &frame)
{
    int w = 0;
    int h = 0;
    if (!convertToI420(frame, w, h)) {
        return std::nullopt;
    }
    if (!ensureInitialized(w, h)) {
        return std::nullopt;
    }

    if (m_forceNextIdr) {
        m_encoder->ForceIntraFrame(true);
        m_forceNextIdr = false;
    }

    SSourcePicture pic{};
    pic.iColorFormat = videoFormatI420;
    pic.iPicWidth = w;
    pic.iPicHeight = h;
    pic.uiTimeStamp = m_timestampMs;
    m_timestampMs += (1000 / std::max(1, m_fps));

    const size_t ySize = static_cast<size_t>(w) * h;
    const size_t uvSize = static_cast<size_t>(w / 2) * (h / 2);
    pic.iStride[0] = w;
    pic.iStride[1] = w / 2;
    pic.iStride[2] = w / 2;
    pic.pData[0] = m_i420Buffer.data();
    pic.pData[1] = pic.pData[0] + ySize;
    pic.pData[2] = pic.pData[1] + uvSize;

    SFrameBSInfo info{};
    const int ret = m_encoder->EncodeFrame(&pic, &info);
    if (ret != cmResultSuccess || info.eFrameType == videoFrameTypeSkip
        || info.eFrameType == videoFrameTypeInvalid) {
        return std::nullopt;
    }

    int totalBytes = 0;
    for (int i = 0; i < info.iLayerNum; ++i) {
        const SLayerBSInfo &layer = info.sLayerInfo[i];
        for (int j = 0; j < layer.iNalCount; ++j) {
            totalBytes += layer.pNalLengthInByte[j];
        }
    }
    if (totalBytes <= 0) {
        return std::nullopt;
    }

    QByteArray annexB;
    annexB.reserve(totalBytes);
    for (int i = 0; i < info.iLayerNum; ++i) {
        const SLayerBSInfo &layer = info.sLayerInfo[i];
        int layerSize = 0;
        for (int j = 0; j < layer.iNalCount; ++j) {
            layerSize += layer.pNalLengthInByte[j];
        }
        if (layerSize > 0 && layer.pBsBuf) {
            annexB.append(reinterpret_cast<const char *>(layer.pBsBuf), layerSize);
        }
    }

    EncodedAccessUnit au;
    au.annexB = std::move(annexB);
    au.isKeyframe = (info.eFrameType == videoFrameTypeIDR || info.eFrameType == videoFrameTypeI);
    return au;
}

// ===================== OpenH264Decoder =====================

OpenH264Decoder::OpenH264Decoder()
{
    reset();
}

OpenH264Decoder::~OpenH264Decoder()
{
    destroy();
}

void OpenH264Decoder::destroy()
{
    if (m_decoder) {
        m_decoder->Uninitialize();
        WelsDestroyDecoder(m_decoder);
        m_decoder = nullptr;
    }
}

bool OpenH264Decoder::reset()
{
    destroy();
    if (WelsCreateDecoder(&m_decoder) != 0 || !m_decoder) {
        m_decoder = nullptr;
        return false;
    }

    int traceLevel = WELS_LOG_QUIET;
    m_decoder->SetOption(DECODER_OPTION_TRACE_LEVEL, &traceLevel);

    SDecodingParam param{};
    param.sVideoProperty.eVideoBsType = VIDEO_BITSTREAM_DEFAULT;
    param.bParseOnly = false;
    param.eEcActiveIdc = ERROR_CON_SLICE_COPY;

    if (m_decoder->Initialize(&param) != cmResultSuccess) {
        destroy();
        return false;
    }
    return true;
}

std::optional<QVideoFrame> OpenH264Decoder::decode(const uint8_t *annexB, int size)
{
    if (!m_decoder || !annexB || size <= 0) {
        return std::nullopt;
    }

    uint8_t *pData[3] = {nullptr, nullptr, nullptr};
    SBufferInfo bufInfo{};
    const DECODING_STATE state = m_decoder->DecodeFrameNoDelay(annexB, size, pData, &bufInfo);
    if (state != dsErrorFree && bufInfo.iBufferStatus != 1) {
        return std::nullopt;
    }
    if (bufInfo.iBufferStatus != 1 || !pData[0] || !pData[1] || !pData[2]) {
        return std::nullopt;
    }

    const int w = bufInfo.UsrData.sSystemBuffer.iWidth;
    const int h = bufInfo.UsrData.sSystemBuffer.iHeight;
    const int strideY = bufInfo.UsrData.sSystemBuffer.iStride[0];
    const int strideUV = bufInfo.UsrData.sSystemBuffer.iStride[1];
    if (w <= 0 || h <= 0) {
        return std::nullopt;
    }

    QVideoFrameFormat fmt(QSize(w, h), QVideoFrameFormat::Format_YUV420P);
    QVideoFrame vf(fmt);
    if (!vf.map(QVideoFrame::WriteOnly)) {
        return std::nullopt;
    }

    uint8_t *dstY = vf.bits(0);
    uint8_t *dstU = vf.bits(1);
    uint8_t *dstV = vf.bits(2);
    const int dstStrideY = vf.bytesPerLine(0);
    const int dstStrideU = vf.bytesPerLine(1);
    const int dstStrideV = vf.bytesPerLine(2);

    for (int y = 0; y < h; ++y) {
        std::memcpy(dstY + y * dstStrideY, pData[0] + y * strideY, static_cast<size_t>(w));
    }
    const int uvH = h / 2;
    const int uvW = w / 2;
    for (int y = 0; y < uvH; ++y) {
        std::memcpy(dstU + y * dstStrideU, pData[1] + y * strideUV, static_cast<size_t>(uvW));
        std::memcpy(dstV + y * dstStrideV, pData[2] + y * strideUV, static_cast<size_t>(uvW));
    }

    vf.unmap();
    return vf;
}

} // namespace dfl
