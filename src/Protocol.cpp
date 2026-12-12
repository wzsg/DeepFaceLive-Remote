#include "Protocol.h"

#include <QtEndian>
#include <algorithm>
#include <cstring>

namespace dfl {

uint32_t monotonicMs32()
{
    using namespace std::chrono;
    const auto now = time_point_cast<milliseconds>(steady_clock::now()).time_since_epoch().count();
    return static_cast<uint32_t>(now & 0xFFFFFFFFULL);
}

QByteArray packHeader(const PacketHeader &hdr)
{
    QByteArray buf(kHeaderSize, Qt::Uninitialized);
    auto *p = reinterpret_cast<uint8_t *>(buf.data());
    p[0] = kMagic0;
    p[1] = kMagic1;
    p[2] = hdr.pktType;
    p[3] = hdr.flags;
    qToBigEndian<uint32_t>(hdr.sessionId, p + 4);
    qToBigEndian<uint32_t>(hdr.frameId, p + 8);
    qToBigEndian<uint32_t>(hdr.timestampMs, p + 12);
    qToBigEndian<uint16_t>(hdr.chunkIdx, p + 16);
    qToBigEndian<uint16_t>(hdr.chunkCnt, p + 18);
    return buf;
}

std::optional<PacketHeader> unpackHeader(const uint8_t *data, int size)
{
    if (!data || size < kHeaderSize) {
        return std::nullopt;
    }
    if (data[0] != kMagic0 || data[1] != kMagic1) {
        return std::nullopt;
    }

    PacketHeader hdr;
    hdr.pktType = data[2];
    hdr.flags = data[3];
    hdr.sessionId = qFromBigEndian<uint32_t>(data + 4);
    hdr.frameId = qFromBigEndian<uint32_t>(data + 8);
    hdr.timestampMs = qFromBigEndian<uint32_t>(data + 12);
    hdr.chunkIdx = qFromBigEndian<uint16_t>(data + 16);
    hdr.chunkCnt = qFromBigEndian<uint16_t>(data + 18);
    return hdr;
}

std::vector<QByteArray> chunkFrame(const uint8_t *payload,
                                   int payloadSize,
                                   uint8_t pktType,
                                   bool isKeyframe,
                                   uint32_t sessionId,
                                   uint32_t frameId,
                                   uint32_t timestampMs)
{
    std::vector<QByteArray> packets;
    if (!payload || payloadSize <= 0) {
        return packets;
    }

    const int chunkCnt = (payloadSize + kMaxChunkPayload - 1) / kMaxChunkPayload;
    packets.reserve(static_cast<size_t>(chunkCnt));

    const uint8_t flags = isKeyframe ? kFlagKeyframe : kFlagNone;
    for (int idx = 0; idx < chunkCnt; ++idx) {
        const int offset = idx * kMaxChunkPayload;
        const int len = std::min(kMaxChunkPayload, payloadSize - offset);

        PacketHeader hdr;
        hdr.pktType = pktType;
        hdr.flags = flags;
        hdr.sessionId = sessionId;
        hdr.frameId = frameId;
        hdr.timestampMs = timestampMs;
        hdr.chunkIdx = static_cast<uint16_t>(idx);
        hdr.chunkCnt = static_cast<uint16_t>(chunkCnt);

        QByteArray pkt(kHeaderSize + len, Qt::Uninitialized);
        const QByteArray hdrBytes = packHeader(hdr);
        std::memcpy(pkt.data(), hdrBytes.constData(), kHeaderSize);
        std::memcpy(pkt.data() + kHeaderSize, payload + offset, static_cast<size_t>(len));
        packets.push_back(std::move(pkt));
    }

    return packets;
}

H264FrameReassembler::H264FrameReassembler(size_t maxSlots, int maxAgeMs)
    : m_maxSlots(maxSlots)
    , m_maxAgeMs(maxAgeMs)
{
}

void H264FrameReassembler::reset()
{
    m_slots.clear();
    m_lastDeliveredId.reset();
    m_waitingForIdr = true;
}

H264FrameReassembler::PushResult H264FrameReassembler::pushPacket(const PacketHeader &hdr,
                                                                  const uint8_t *payload,
                                                                  int payloadSize)
{
    PushResult res;
    if (hdr.chunkCnt == 0 || hdr.chunkIdx >= hdr.chunkCnt || payloadSize < 0) {
        return res;
    }

    if (m_lastDeliveredId.has_value() && hdr.frameId <= *m_lastDeliveredId) {
        return res;
    }

    const auto now = std::chrono::steady_clock::now();

    // Expire stale incomplete slots
    for (auto it = m_slots.begin(); it != m_slots.end();) {
        const auto ageMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                               now - it->second.createdAt)
                               .count();
        if (ageMs > m_maxAgeMs) {
            it = m_slots.erase(it);
            ++m_droppedFrames;
            m_waitingForIdr = true;
            res.needIdr = true;
        } else {
            ++it;
        }
    }

    auto it = m_slots.find(hdr.frameId);
    if (it == m_slots.end()) {
        if (m_slots.size() >= m_maxSlots) {
            auto oldestIt = m_slots.begin();
            if (hdr.frameId < oldestIt->first) {
                return res;
            }
            m_slots.erase(oldestIt);
            ++m_droppedFrames;
            m_waitingForIdr = true;
            res.needIdr = true;
        }

        FrameSlot slot;
        slot.frameId = hdr.frameId;
        slot.timestampMs = hdr.timestampMs;
        slot.isKeyframe = hdr.isKeyframe();
        slot.chunkCnt = hdr.chunkCnt;
        slot.createdAt = now;
        slot.chunks.resize(hdr.chunkCnt);
        it = m_slots.emplace(hdr.frameId, std::move(slot)).first;
    }

    FrameSlot &slot = it->second;
    if (hdr.chunkIdx < slot.chunks.size() && slot.chunks[hdr.chunkIdx].isEmpty()) {
        slot.chunks[hdr.chunkIdx] = QByteArray(reinterpret_cast<const char *>(payload), payloadSize);
        ++slot.receivedCount;
    }

    if (slot.receivedCount < slot.chunkCnt) {
        return res;
    }

    // Complete frame assembled!
    int totalBytes = 0;
    for (const auto &c : slot.chunks) {
        totalBytes += c.size();
    }
    QByteArray fullData;
    fullData.reserve(totalBytes);
    for (const auto &c : slot.chunks) {
        fullData.append(c);
    }

    const bool isKey = slot.isKeyframe;
    const uint32_t tsMs = slot.timestampMs;

    // Purge this slot and any older incomplete slots
    bool droppedOlder = false;
    for (auto cleanIt = m_slots.begin(); cleanIt != m_slots.end();) {
        if (cleanIt->first < hdr.frameId) {
            cleanIt = m_slots.erase(cleanIt);
            ++m_droppedFrames;
            droppedOlder = true;
        } else if (cleanIt->first == hdr.frameId) {
            cleanIt = m_slots.erase(cleanIt);
        } else {
            ++cleanIt;
        }
    }

    if (droppedOlder) {
        m_waitingForIdr = true;
        res.needIdr = true;
    }

    if (isKey) {
        m_waitingForIdr = false;
        m_lastDeliveredId = hdr.frameId;
        res.frame = AssembledFrame{hdr.frameId, tsMs, true, std::move(fullData)};
        res.needIdr = false;
        return res;
    }

    if (m_waitingForIdr) {
        res.needIdr = true;
        return res;
    }

    if (m_lastDeliveredId.has_value() && hdr.frameId != (*m_lastDeliveredId + 1)) {
        m_droppedFrames += (hdr.frameId > *m_lastDeliveredId + 1)
                               ? (hdr.frameId - *m_lastDeliveredId - 1)
                               : 1;
        m_waitingForIdr = true;
        res.needIdr = true;
        return res;
    }

    m_lastDeliveredId = hdr.frameId;
    res.frame = AssembledFrame{hdr.frameId, tsMs, false, std::move(fullData)};
    return res;
}

} // namespace dfl
