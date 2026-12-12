"""
DFL-Remote Wire Protocol v1
- 20-byte big-endian UDP header + <= 1380-byte payload (total <= 1400 bytes < MTU)
- 2-slot low-latency frame reassembler with sequence gap detection for H.264 PLI (REQ_IDR)
"""

from __future__ import annotations

import struct
import time
from dataclasses import dataclass, field
from typing import Dict, List, Optional, Tuple

MAGIC = b"DF"
PROTOCOL_VERSION = 1
MDNS_SERVICE_TYPE = "_dflremote._tcp.local."

# Packet types
PKT_UPSTREAM_H264 = 0x01
PKT_DOWNSTREAM_H264 = 0x02
PKT_UDP_BIND_PING = 0x03
PKT_UDP_REQ_IDR = 0x04

# Flags
FLAG_NONE = 0x00
FLAG_KEYFRAME = 0x01

HEADER_STRUCT = struct.Struct("!2sBBIIIHH")
HEADER_SIZE = HEADER_STRUCT.size  # 20 bytes
MAX_CHUNK_PAYLOAD = 1380  # 20 + 1380 = 1400 bytes (< 1500 Ethernet MTU)


@dataclass
class PacketHeader:
    pkt_type: int
    flags: int
    session_id: int
    frame_id: int
    timestamp_ms: int
    chunk_idx: int
    chunk_cnt: int

    @property
    def is_keyframe(self) -> bool:
        return bool(self.flags & FLAG_KEYFRAME)


def pack_header(
    pkt_type: int,
    flags: int,
    session_id: int,
    frame_id: int,
    timestamp_ms: int,
    chunk_idx: int,
    chunk_cnt: int,
) -> bytes:
    return HEADER_STRUCT.pack(
        MAGIC,
        pkt_type & 0xFF,
        flags & 0xFF,
        session_id & 0xFFFFFFFF,
        frame_id & 0xFFFFFFFF,
        timestamp_ms & 0xFFFFFFFF,
        chunk_idx & 0xFFFF,
        chunk_cnt & 0xFFFF,
    )


def unpack_header(data: bytes) -> Optional[PacketHeader]:
    if len(data) < HEADER_SIZE:
        return None
    magic, pkt_type, flags, session_id, frame_id, ts_ms, chunk_idx, chunk_cnt = (
        HEADER_STRUCT.unpack_from(data, 0)
    )
    if magic != MAGIC:
        return None
    return PacketHeader(
        pkt_type=pkt_type,
        flags=flags,
        session_id=session_id,
        frame_id=frame_id,
        timestamp_ms=ts_ms,
        chunk_idx=chunk_idx,
        chunk_cnt=chunk_cnt,
    )


def chunk_frame(
    payload: bytes,
    pkt_type: int,
    is_keyframe: bool,
    session_id: int,
    frame_id: int,
    timestamp_ms: int,
) -> List[bytes]:
    if not payload:
        return []
    flags = FLAG_KEYFRAME if is_keyframe else FLAG_NONE
    total_len = len(payload)
    chunk_cnt = (total_len + MAX_CHUNK_PAYLOAD - 1) // MAX_CHUNK_PAYLOAD
    packets: List[bytes] = []
    for idx in range(chunk_cnt):
        start = idx * MAX_CHUNK_PAYLOAD
        end = min(start + MAX_CHUNK_PAYLOAD, total_len)
        hdr = pack_header(
            pkt_type=pkt_type,
            flags=flags,
            session_id=session_id,
            frame_id=frame_id,
            timestamp_ms=timestamp_ms,
            chunk_idx=idx,
            chunk_cnt=chunk_cnt,
        )
        packets.append(hdr + payload[start:end])
    return packets


@dataclass
class _FrameSlot:
    frame_id: int
    timestamp_ms: int
    is_keyframe: bool
    chunk_cnt: int
    created_at: float = field(default_factory=time.monotonic)
    chunks: Dict[int, bytes] = field(default_factory=dict)

    def add(self, idx: int, payload: bytes) -> bool:
        if 0 <= idx < self.chunk_cnt and idx not in self.chunks:
            self.chunks[idx] = payload
        return len(self.chunks) == self.chunk_cnt

    def assemble(self) -> bytes:
        return b"".join(self.chunks[i] for i in range(self.chunk_cnt))


@dataclass
class AssembledFrame:
    frame_id: int
    timestamp_ms: int
    is_keyframe: bool
    data: bytes


class H264FrameReassembler:
    """
    Low-latency H.264 Access Unit reassembler.
    - Tracks at most `max_slots` in-flight frames and drops stale incomplete frames (> max_age_sec).
    - Enforces strict frame continuity for P-frames: if any frame is lost/skipped, sets
      `waiting_for_idr = True` and signals `need_idr = True` so the decoder is never fed
      broken P-frames (zero visual corruption/mosaic!). Resumes immediately on the next keyframe.
    """

    def __init__(self, max_slots: int = 3, max_age_sec: float = 0.050) -> None:
        self._max_slots = max_slots
        self._max_age_sec = max_age_sec
        self._slots: Dict[int, _FrameSlot] = {}
        self._last_delivered_id: Optional[int] = None
        self._waiting_for_idr: bool = True
        self.dropped_frames: int = 0

    def reset(self) -> None:
        self._slots.clear()
        self._last_delivered_id = None
        self._waiting_for_idr = True

    @property
    def waiting_for_idr(self) -> bool:
        return self._waiting_for_idr

    def push_packet(
        self, hdr: PacketHeader, payload: bytes
    ) -> Tuple[Optional[AssembledFrame], bool]:
        """
        Returns (assembled_frame_or_None, need_idr_request).
        """
        if hdr.chunk_cnt == 0 or hdr.chunk_idx >= hdr.chunk_cnt:
            return None, False

        # Ignore packets older than or equal to an already delivered frame
        if self._last_delivered_id is not None and hdr.frame_id <= self._last_delivered_id:
            return None, False

        now = time.monotonic()
        need_idr = False

        # Expire timed-out incomplete slots
        expired_ids = [
            fid
            for fid, slot in self._slots.items()
            if (now - slot.created_at) > self._max_age_sec
        ]
        if expired_ids:
            for fid in expired_ids:
                del self._slots[fid]
                self.dropped_frames += 1
            self._waiting_for_idr = True
            need_idr = True

        slot = self._slots.get(hdr.frame_id)
        if slot is None:
            if len(self._slots) >= self._max_slots:
                oldest_fid = min(self._slots.keys())
                if hdr.frame_id < oldest_fid:
                    return None, False
                del self._slots[oldest_fid]
                self.dropped_frames += 1
                self._waiting_for_idr = True
                need_idr = True

            slot = _FrameSlot(
                frame_id=hdr.frame_id,
                timestamp_ms=hdr.timestamp_ms,
                is_keyframe=hdr.is_keyframe,
                chunk_cnt=hdr.chunk_cnt,
                created_at=now,
            )
            self._slots[hdr.frame_id] = slot

        if not slot.add(hdr.chunk_idx, payload):
            return None, need_idr

        # Frame is completely assembled! Remove it and any older incomplete slots.
        raw_h264 = slot.assemble()
        older_incomplete = [fid for fid in self._slots if fid < hdr.frame_id]
        for fid in older_incomplete:
            del self._slots[fid]
            self.dropped_frames += 1
        del self._slots[hdr.frame_id]

        if older_incomplete:
            self._waiting_for_idr = True
            need_idr = True

        # Check sequence continuity before feeding P-frames to H.264 decoder
        if slot.is_keyframe:
            self._waiting_for_idr = False
            self._last_delivered_id = hdr.frame_id
            return (
                AssembledFrame(
                    frame_id=hdr.frame_id,
                    timestamp_ms=hdr.timestamp_ms,
                    is_keyframe=True,
                    data=raw_h264,
                ),
                False,
            )

        if self._waiting_for_idr:
            return None, True

        if (
            self._last_delivered_id is not None
            and hdr.frame_id != self._last_delivered_id + 1
        ):
            # Sequence gap detected! Freeze clean frame and ask sender for immediate IDR.
            self.dropped_frames += max(1, hdr.frame_id - self._last_delivered_id - 1)
            self._waiting_for_idr = True
            return None, True

        self._last_delivered_id = hdr.frame_id
        return (
            AssembledFrame(
                frame_id=hdr.frame_id,
                timestamp_ms=hdr.timestamp_ms,
                is_keyframe=False,
                data=raw_h264,
            ),
            False,
        )
