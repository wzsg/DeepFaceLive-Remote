"""
Zero-latency in-memory H.264 Annex-B Encoder & Decoder built on PyAV (libavcodec).
- No subprocesses, no container muxing.
- Constrained Baseline / Baseline profile, zero B-frames, SLICE threading for 0-frame decoding latency.
- Supports immediate on-demand IDR keyframe generation (`force_idr()`).
"""

from __future__ import annotations

from fractions import Fraction
from typing import List, Optional, Tuple

import av
import numpy as np


def _contains_nal_type(annexb: bytes, targets: set[int]) -> bool:
    """Fast scan of Annex-B byte stream for specific H.264 NAL unit types."""
    n = len(annexb)
    i = 0
    while i < n - 4:
        if annexb[i] == 0 and annexb[i + 1] == 0:
            if annexb[i + 2] == 1:
                nal_type = annexb[i + 3] & 0x1F
                if nal_type in targets:
                    return True
                i += 4
                continue
            if annexb[i + 2] == 0 and annexb[i + 3] == 1 and i + 4 < n:
                nal_type = annexb[i + 4] & 0x1F
                if nal_type in targets:
                    return True
                i += 5
                continue
        i += 1
    return False


class H264Decoder:
    """Zero-frame-delay H.264 Annex-B -> BGR24 numpy decoder."""

    def __init__(self) -> None:
        self._ctx = self._create_ctx()

    @staticmethod
    def _create_ctx() -> av.VideoCodecContext:
        ctx = av.CodecContext.create("h264", "r")
        # CRITICAL: Use SLICE threading (not FRAME threading!) so decoded frames exit immediately
        # without waiting N frames in a multi-frame thread queue.
        ctx.thread_type = "SLICE"
        ctx.thread_count = 4
        ctx.options = {"flags": "low_delay", "flags2": "fast"}
        ctx.open()
        return ctx

    def reset(self) -> None:
        self._ctx = self._create_ctx()

    def decode(self, annexb_bytes: bytes) -> List[np.ndarray]:
        pkt = av.Packet(annexb_bytes)
        frames_bgr: List[np.ndarray] = []
        try:
            decoded = self._ctx.decode(pkt)
            for vf in decoded:
                frames_bgr.append(vf.to_ndarray(format="bgr24"))
        except av.AVError:
            # Decoder state desynced; caller will request an IDR keyframe.
            pass
        return frames_bgr


class H264Encoder:
    """
    Zero-latency BGR24 numpy -> H.264 Annex-B encoder.
    Automatically re-initializes if input frame dimensions change.
    """

    def __init__(
        self,
        fps: int = 30,
        bitrate_kbps: int = 4000,
        gop_size: int = 60,
    ) -> None:
        self._fps = max(1, fps)
        self._bitrate_kbps = max(500, bitrate_kbps)
        self._gop_size = max(1, gop_size)
        self._width = 0
        self._height = 0
        self._pts = 0
        self._force_next_idr = True
        self._ctx: Optional[av.VideoCodecContext] = None
        self.encoder_name: str = "uninitialized"

    def force_idr(self) -> None:
        self._force_next_idr = True

    def update_params(
        self, fps: Optional[int] = None, bitrate_kbps: Optional[int] = None
    ) -> None:
        changed = False
        if fps is not None and fps > 0 and fps != self._fps:
            self._fps = fps
            changed = True
        if (
            bitrate_kbps is not None
            and bitrate_kbps >= 300
            and bitrate_kbps != self._bitrate_kbps
        ):
            self._bitrate_kbps = bitrate_kbps
            changed = True
        if changed and self._ctx is not None:
            self._open_encoder(self._width, self._height)

    def _open_encoder(self, width: int, height: int) -> None:
        # Ensure even dimensions required by YUV420P H.264
        width = width - (width % 2)
        height = height - (height % 2)
        self._width = width
        self._height = height
        self._pts = 0
        self._force_next_idr = True

        # Use libx264 ultrafast + zerolatency + baseline for universal, deterministic
        # compatibility with OpenH264 & hardware decoders across Windows/macOS/Linux.
        ctx = av.CodecContext.create("libx264", "w")
        ctx.width = width
        ctx.height = height
        ctx.pix_fmt = "yuv420p"
        ctx.time_base = Fraction(1, self._fps)
        ctx.framerate = Fraction(self._fps, 1)
        ctx.bit_rate = self._bitrate_kbps * 1000
        ctx.gop_size = self._gop_size
        ctx.max_b_frames = 0
        ctx.options = {
            "preset": "ultrafast",
            "tune": "zerolatency",
            "profile": "baseline",
            "x264-params": f"keyint={self._gop_size}:min-keyint=1:scenecut=0:bframes=0:rc-lookahead=0:repeat-headers=1:annexb=1",
        }
        ctx.open()
        self._ctx = ctx
        self.encoder_name = "libx264 (zerolatency baseline)"

    def encode(self, bgr_img: np.ndarray) -> Optional[Tuple[bytes, bool]]:
        """
        Encodes a single BGR24 frame and returns `(annexb_bytes, is_keyframe)` immediately.
        """
        h, w = bgr_img.shape[:2]
        even_w = w - (w % 2)
        even_h = h - (h % 2)
        if even_w <= 0 or even_h <= 0:
            return None
        if even_w != w or even_h != h:
            bgr_img = bgr_img[:even_h, :even_w]

        if self._ctx is None or even_w != self._width or even_h != self._height:
            self._open_encoder(even_w, even_h)

        assert self._ctx is not None
        vf = av.VideoFrame.from_ndarray(bgr_img, format="bgr24")
        vf = vf.reformat(format="yuv420p")
        vf.pts = self._pts
        self._pts += 1

        if self._force_next_idr:
            vf.pict_type = 1  # AV_PICTURE_TYPE_I (compatible across PyAV 12..19+)
            self._force_next_idr = False

        packets = self._ctx.encode(vf)
        if not packets:
            return None

        payload = b"".join(bytes(p) for p in packets)
        is_key = any(p.is_keyframe for p in packets) or _contains_nal_type(
            payload, {5}
        )
        if is_key and self._ctx.extradata and not _contains_nal_type(payload, {7}):
            payload = bytes(self._ctx.extradata) + payload

        return payload, is_key
