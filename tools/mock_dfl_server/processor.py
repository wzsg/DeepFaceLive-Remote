"""
Real-time frame modifier simulating DeepFaceLive processing on the server.
Supports multiple visual modes switchable live from the C++ Qt Quick client!
"""

from __future__ import annotations

import math
import time

import cv2
import numpy as np


class MockDflProcessor:
    MODES = ("swapped", "merged_or_source", "split_compare", "source_only", "hud_swap_sim", "neon_edges")

    def __init__(self) -> None:
        self.mode: str = "swapped"
        self._frame_counter: int = 0
        self._start_time: float = time.monotonic()

    def set_mode(self, mode: str) -> str:
        if mode in self.MODES:
            self.mode = mode
        return self.mode

    def process(self, bgr: np.ndarray, rx_fps: float) -> np.ndarray:
        t0 = time.perf_counter()
        self._frame_counter += 1
        h, w = bgr.shape[:2]
        elapsed = time.monotonic() - self._start_time

        if self.mode == "source_only":
            out = bgr.copy()
        elif self.mode == "neon_edges":
            out = self._apply_neon_edges(bgr)
        elif self.mode == "split_compare":
            out = self._apply_split_compare(bgr, elapsed)
        else:
            out = self._apply_hud_swap_sim(bgr, elapsed)

        proc_ms = (time.perf_counter() - t0) * 1000.0
        self._draw_telemetry_banner(out, w, h, rx_fps, proc_ms)
        return out

    def _apply_hud_swap_sim(self, bgr: np.ndarray, elapsed: float) -> np.ndarray:
        out = bgr.copy()
        h, w = out.shape[:2]

        # Simulated face region box in the center with gentle breathing animation & warm stylization
        cx, cy = w // 2, h // 2
        box_h = int(min(w, h) * 0.48)
        box_w = int(box_h * 0.82)
        x1 = max(0, cx - box_w // 2)
        y1 = max(0, cy - box_h // 2)
        x2 = min(w, cx + box_w // 2)
        y2 = min(h, cy + box_h // 2)

        roi = out[y1:y2, x1:x2]
        if roi.size > 0:
            # Subtle color shift inside the "swapped face" region so modification is unmistakable
            hsv = cv2.cvtColor(roi, cv2.COLOR_BGR2HSV)
            hsv[:, :, 0] = (hsv[:, :, 0].astype(np.int32) + 18) % 180
            hsv[:, :, 1] = np.clip(hsv[:, :, 1].astype(np.int32) + 35, 0, 255).astype(
                np.uint8
            )
            out[y1:y2, x1:x2] = cv2.cvtColor(hsv, cv2.COLOR_HSV2BGR)

        # Draw corner brackets around simulated face ROI
        color = (0, 230, 140)
        corner = max(14, box_w // 6)
        thickness = 2
        cv2.line(out, (x1, y1), (x1 + corner, y1), color, thickness, cv2.LINE_AA)
        cv2.line(out, (x1, y1), (x1, y1 + corner), color, thickness, cv2.LINE_AA)
        cv2.line(out, (x2, y1), (x2 - corner, y1), color, thickness, cv2.LINE_AA)
        cv2.line(out, (x2, y1), (x2, y1 + corner), color, thickness, cv2.LINE_AA)
        cv2.line(out, (x1, y2), (x1 + corner, y2), color, thickness, cv2.LINE_AA)
        cv2.line(out, (x1, y2), (x1, y2 - corner), color, thickness, cv2.LINE_AA)
        cv2.line(out, (x2, y2), (x2 - corner, y2), color, thickness, cv2.LINE_AA)
        cv2.line(out, (x2, y2), (x2, y2 - corner), color, thickness, cv2.LINE_AA)

        # Animated scanline inside the ROI
        scan_y = y1 + int(((math.sin(elapsed * 3.2) + 1.0) * 0.5) * max(1, (y2 - y1 - 1)))
        cv2.line(out, (x1 + 2, scan_y), (x2 - 2, scan_y), (80, 255, 180), 1, cv2.LINE_AA)

        cv2.putText(
            out,
            "MOCK FACE SWAP ROI",
            (x1, max(24, y1 - 10)),
            cv2.FONT_HERSHEY_SIMPLEX,
            0.55,
            color,
            2,
            cv2.LINE_AA,
        )
        return out

    def _apply_split_compare(self, bgr: np.ndarray, elapsed: float) -> np.ndarray:
        out = bgr.copy()
        h, w = out.shape[:2]
        mid = int(w * (0.5 + 0.25 * math.sin(elapsed * 1.5)))
        mid = max(20, min(w - 20, mid))

        right = out[:, mid:]
        if right.size > 0:
            stylized = cv2.bilateralFilter(right, 5, 50, 50)
            stylized = cv2.applyColorMap(
                cv2.cvtColor(stylized, cv2.COLOR_BGR2GRAY), cv2.COLORMAP_OCEAN
            )
            out[:, mid:] = cv2.addWeighted(right, 0.45, stylized, 0.55, 0)

        cv2.line(out, (mid, 0), (mid, h), (0, 220, 255), 2, cv2.LINE_AA)
        cv2.putText(
            out,
            "ORIGINAL",
            (max(10, mid - 110), h - 20),
            cv2.FONT_HERSHEY_SIMPLEX,
            0.55,
            (240, 240, 240),
            2,
            cv2.LINE_AA,
        )
        cv2.putText(
            out,
            "PROCESSED",
            (min(w - 120, mid + 14), h - 20),
            cv2.FONT_HERSHEY_SIMPLEX,
            0.55,
            (0, 220, 255),
            2,
            cv2.LINE_AA,
        )
        return out

    def _apply_neon_edges(self, bgr: np.ndarray) -> np.ndarray:
        gray = cv2.cvtColor(bgr, cv2.COLOR_BGR2GRAY)
        edges = cv2.Canny(gray, 70, 160)
        neon = np.zeros_like(bgr)
        neon[:, :, 1] = edges
        neon[:, :, 2] = edges // 2
        dark = (bgr * 0.45).astype(np.uint8)
        return cv2.add(dark, neon)

    def _draw_telemetry_banner(
        self, out: np.ndarray, w: int, h: int, rx_fps: float, proc_ms: float
    ) -> None:
        banner_h = 40
        overlay = out[:banner_h, :].copy()
        cv2.rectangle(overlay, (0, 0), (w, banner_h), (18, 22, 30), -1)
        out[:banner_h, :] = cv2.addWeighted(overlay, 0.78, out[:banner_h, :], 0.22, 0)

        text = (
            f"PYTHON SERVER RETURN | Mode: {self.mode} | "
            f"Frame #{self._frame_counter} | {w}x{h} | "
            f"FPS: {rx_fps:.1f} | Proc: {proc_ms:.1f}ms"
        )
        cv2.putText(
            out,
            text,
            (12, 26),
            cv2.FONT_HERSHEY_SIMPLEX,
            0.55,
            (90, 235, 255),
            1,
            cv2.LINE_AA,
        )
