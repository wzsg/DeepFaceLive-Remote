#pragma once

#include <QByteArray>
#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace dfl {

inline constexpr uint8_t kMagic0 = 'D';
inline constexpr uint8_t kMagic1 = 'F';
inline constexpr int kProtocolVersion = 1;
inline constexpr const char *kMdnsServiceName = "_dflremote._tcp.local.";

inline constexpr uint8_t kPktUpstreamH264 = 0x01;
inline constexpr uint8_t kPktDownstreamH264 = 0x02;
inline constexpr uint8_t kPktUdpBindPing = 0x03;
inline constexpr uint8_t kPktUdpReqIdr = 0x04;

inline constexpr uint8_t kFlagNone = 0x00;
inline constexpr uint8_t kFlagKeyframe = 0x01;

inline constexpr int kHeaderSize = 20;
inline constexpr int kMaxChunkPayload = 1380; // 20 + 1380 = 1400 (< 1500 MTU)

struct PacketHeader
{
    uint8_t pktType = 0;
    uint8_t flags = 0;
    uint32_t sessionId = 0;
    uint32_t frameId = 0;
    uint32_t timestampMs = 0;
    uint16_t chunkIdx = 0;
    uint16_t chunkCnt = 0;

    bool isKeyframe() const { return (flags & kFlagKeyframe) != 0; }
};

uint32_t monotonicMs32();

QByteArray packHeader(const PacketHeader &hdr);
std::optional<PacketHeader> unpackHeader(const uint8_t *data, int size);

std::vector<QByteArray> chunkFrame(const uint8_t *payload,
                                   int payloadSize,
                                   uint8_t pktType,
                                   bool isKeyframe,
                                   uint32_t sessionId,
                                   uint32_t frameId,
                                   uint32_t timestampMs);

struct AssembledFrame
{
    uint32_t frameId = 0;
    uint32_t timestampMs = 0;
    bool isKeyframe = false;
    QByteArray data;
};

class H264FrameReassembler
{
public:
    explicit H264FrameReassembler(size_t maxSlots = 3, int maxAgeMs = 50);

    void reset();
    bool waitingForIdr() const { return m_waitingForIdr; }
    uint64_t droppedFrames() const { return m_droppedFrames; }

    struct PushResult
    {
        std::optional<AssembledFrame> frame;
        bool needIdr = false;
    };

    PushResult pushPacket(const PacketHeader &hdr, const uint8_t *payload, int payloadSize);

private:
    struct FrameSlot
    {
        uint32_t frameId = 0;
        uint32_t timestampMs = 0;
        bool isKeyframe = false;
        uint16_t chunkCnt = 0;
        std::chrono::steady_clock::time_point createdAt;
        std::vector<QByteArray> chunks;
        uint16_t receivedCount = 0;
    };

    size_t m_maxSlots;
    int m_maxAgeMs;
    std::map<uint32_t, FrameSlot> m_slots;
    std::optional<uint32_t> m_lastDeliveredId;
    bool m_waitingForIdr = true;
    uint64_t m_droppedFrames = 0;
};

} // namespace dfl
