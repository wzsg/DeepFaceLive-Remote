"""
Mock DeepFaceLive Server for testing mDNS discovery + TCP JSON control +
single-port bidirectional UDP raw H.264 video streaming with DeepFaceLive-Remote (C++ Qt6).

Run with:
    uv run --project tools/mock_dfl_server python tools/mock_dfl_server/server.py
"""

from __future__ import annotations

import argparse
import ipaddress
import json
import logging
import random
import socket
import threading
import time
from dataclasses import dataclass
from typing import List, Optional, Tuple

from zeroconf import IPVersion, ServiceInfo, Zeroconf

from h264_codec import H264Decoder, H264Encoder
from processor import MockDflProcessor
from protocol import (
    HEADER_SIZE,
    MDNS_SERVICE_TYPE,
    PKT_DOWNSTREAM_H264,
    PKT_UDP_BIND_PING,
    PKT_UDP_REQ_IDR,
    PKT_UPSTREAM_H264,
    PROTOCOL_VERSION,
    H264FrameReassembler,
    chunk_frame,
    pack_header,
    unpack_header,
)

logging.basicConfig(
    level=logging.INFO,
    format="%(asctime)s [%(levelname)s] %(message)s",
    datefmt="%H:%M:%S",
)
log = logging.getLogger("mock-dfl-server")


def detect_lan_ipv4_addresses(all_interfaces: bool = False) -> List[str]:
    """
    Detect non-loopback LAN IPv4 addresses.
    By default returns ONLY the primary default-route LAN IP so virtual adapters
    (WSL / Hyper-V / Docker 172.x.x.x) are not advertised to other LAN machines.
    """
    candidates: List[str] = []

    # 1. Primary outbound route interface IP (real LAN NIC)
    try:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            s.connect(("8.8.8.8", 80))
            primary = s.getsockname()[0]
            if primary and not primary.startswith("127."):
                candidates.append(primary)
                if not all_interfaces:
                    return candidates
    except OSError:
        pass

    # 2. Fallback: enumerate host interfaces
    try:
        hostname = socket.gethostname()
        for info in socket.getaddrinfo(hostname, None, socket.AF_INET):
            ip = info[4][0]
            addr = ipaddress.ip_address(ip)
            if not addr.is_loopback and not addr.is_link_local and ip not in candidates:
                candidates.append(ip)
    except OSError:
        pass

    if not candidates:
        candidates.append("127.0.0.1")
    return candidates


@dataclass
class ActiveSession:
    session_id: int
    tcp_conn: socket.socket
    tcp_peer: Tuple[str, int]
    udp_peer: Optional[Tuple[str, int]] = None
    client_name: str = "unknown"
    connected_at: float = 0.0


class MockDflServer:
    def __init__(self, server_name: str, tcp_port: int, udp_port: int) -> None:
        self.server_name = server_name
        self.tcp_port = tcp_port
        self.udp_port = udp_port

        self._stop_event = threading.Event()
        self._session_lock = threading.Lock()
        self._session: Optional[ActiveSession] = None

        # Media pipeline components
        self._reassembler = H264FrameReassembler()
        self._decoder = H264Decoder()
        self._encoder = H264Encoder(fps=30, bitrate_kbps=4000, gop_size=60)
        self._processor = MockDflProcessor()

        # Latest decoded BGR frame slot (latest-frame-wins queue of depth 1)
        self._frame_cond = threading.Condition()
        self._latest_bgr = None
        self._latest_rx_seq: int = 0

        # Telemetry
        self._rx_frames: int = 0
        self._tx_frames: int = 0
        self._tx_frame_id: int = 0
        self._fps_window_start: float = time.monotonic()
        self._fps_window_count: int = 0
        self._current_rx_fps: float = 0.0
        self._last_idr_req_time: float = 0.0

        # Sockets & mDNS
        self._tcp_sock: Optional[socket.socket] = None
        self._udp_sock: Optional[socket.socket] = None
        self._zeroconf: Optional[Zeroconf] = None
        self._service_info: Optional[ServiceInfo] = None

    def start(self) -> None:
        # 1. Bind UDP media socket with 4 MB kernel buffers
        udp_sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        udp_sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        try:
            udp_sock.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4 * 1024 * 1024)
            udp_sock.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, 4 * 1024 * 1024)
        except OSError:
            pass
        udp_sock.bind(("0.0.0.0", self.udp_port))
        udp_sock.settimeout(0.2)
        self.udp_port = udp_sock.getsockname()[1]
        self._udp_sock = udp_sock

        # 2. Bind TCP control socket
        tcp_sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        tcp_sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        tcp_sock.bind(("0.0.0.0", self.tcp_port))
        tcp_sock.listen(4)
        tcp_sock.settimeout(0.5)
        self.tcp_port = tcp_sock.getsockname()[1]
        self._tcp_sock = tcp_sock

        # 3. Register mDNS service
        lan_ips = detect_lan_ipv4_addresses()
        log.info(
            "Starting '%s' | LAN IPs=%s | TCP=%d | UDP=%d",
            self.server_name,
            lan_ips,
            self.tcp_port,
            self.udp_port,
        )
        self._register_mdns(lan_ips)

        # 4. Launch worker threads
        threads = [
            threading.Thread(target=self._tcp_accept_loop, name="tcp-accept", daemon=True),
            threading.Thread(target=self._udp_recv_loop, name="udp-recv", daemon=True),
            threading.Thread(target=self._process_and_tx_loop, name="proc-tx", daemon=True),
        ]
        for t in threads:
            t.start()

    def stop(self) -> None:
        self._stop_event.set()
        with self._frame_cond:
            self._frame_cond.notify_all()

        if self._zeroconf and self._service_info:
            try:
                self._zeroconf.unregister_service(self._service_info)
                self._zeroconf.close()
            except Exception:
                pass

        with self._session_lock:
            if self._session is not None:
                try:
                    self._session.tcp_conn.close()
                except OSError:
                    pass
                self._session = None

        for sock in (self._tcp_sock, self._udp_sock):
            if sock is not None:
                try:
                    sock.close()
                except OSError:
                    pass

        log.info("Server stopped.")

    def _register_mdns(self, lan_ips: List[str]) -> None:
        try:
            zc = Zeroconf(ip_version=IPVersion.V4Only)
            hostname = socket.gethostname()
            safe_instance = f"{self.server_name} ({hostname}).{MDNS_SERVICE_TYPE}"
            props = {
                "version": str(PROTOCOL_VERSION),
                "udp_port": str(self.udp_port),
                "name": self.server_name,
                "modes": ",".join(MockDflProcessor.MODES),
            }
            info = ServiceInfo(
                type_=MDNS_SERVICE_TYPE,
                name=safe_instance,
                addresses=[socket.inet_aton(ip) for ip in lan_ips],
                port=self.tcp_port,
                properties=props,
                server=f"{hostname}.local.",
            )
            zc.register_service(info)
            self._zeroconf = zc
            self._service_info = info
            log.info("mDNS registered: %s -> port %d (TXT=%s)", safe_instance, self.tcp_port, props)
        except Exception as exc:
            log.warning("mDNS registration warning (manual IP connection still works): %s", exc)

    def _reset_media_pipeline(self) -> None:
        self._reassembler.reset()
        self._decoder.reset()
        self._encoder.force_idr()
        self._rx_frames = 0
        self._tx_frames = 0
        self._tx_frame_id = 0
        self._current_rx_fps = 0.0
        self._fps_window_start = time.monotonic()
        self._fps_window_count = 0

    def _tcp_accept_loop(self) -> None:
        assert self._tcp_sock is not None
        while not self._stop_event.is_set():
            try:
                conn, addr = self._tcp_sock.accept()
            except socket.timeout:
                continue
            except OSError:
                break

            conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            session_id = random.randint(100_000, 0x7FFFFFFF)
            new_session = ActiveSession(
                session_id=session_id,
                tcp_conn=conn,
                tcp_peer=addr,
                connected_at=time.monotonic(),
            )

            with self._session_lock:
                if self._session is not None:
                    log.info("Replacing previous client %s with %s", self._session.tcp_peer, addr)
                    try:
                        self._session.tcp_conn.close()
                    except OSError:
                        pass
                self._session = new_session
                self._reset_media_pipeline()

            threading.Thread(
                target=self._handle_tcp_client,
                args=(new_session,),
                name=f"tcp-client-{session_id}",
                daemon=True,
            ).start()

    def _send_tcp_json(self, session: ActiveSession, obj: dict) -> bool:
        try:
            line = (json.dumps(obj, separators=(",", ":")) + "\n").encode("utf-8")
            session.tcp_conn.sendall(line)
            return True
        except OSError:
            return False

    def _handle_tcp_client(self, session: ActiveSession) -> None:
        log.info("TCP client connected from %s (session_id=%d)", session.tcp_peer, session.session_id)
        session.tcp_conn.settimeout(1.0)
        buf = b""

        # Immediately send welcome message
        self._send_tcp_json(
            session,
            {
                "type": "welcome",
                "version": PROTOCOL_VERSION,
                "session_id": session.session_id,
                "udp_port": self.udp_port,
                "server_name": self.server_name,
                "effect_mode": self._processor.mode,
                "available_modes": list(MockDflProcessor.MODES),
            },
        )

        try:
            while not self._stop_event.is_set():
                with self._session_lock:
                    if self._session is not session:
                        break
                try:
                    chunk = session.tcp_conn.recv(4096)
                except socket.timeout:
                    continue
                except OSError:
                    break
                if not chunk:
                    break
                buf += chunk
                while b"\n" in buf:
                    raw_line, buf = buf.split(b"\n", 1)
                    if not raw_line.strip():
                        continue
                    try:
                        msg = json.loads(raw_line.decode("utf-8"))
                    except Exception:
                        continue
                    self._on_tcp_message(session, msg)
        finally:
            log.info("TCP client disconnected: %s (session_id=%d)", session.tcp_peer, session.session_id)
            try:
                session.tcp_conn.close()
            except OSError:
                pass
            with self._session_lock:
                if self._session is session:
                    self._session = None

    def _on_tcp_message(self, session: ActiveSession, msg: dict) -> None:
        mtype = msg.get("type")
        if mtype == "hello":
            session.client_name = str(msg.get("client_name", "QtClient"))
            log.info("Handshake from '%s' (session=%d)", session.client_name, session.session_id)
        elif mtype == "ping":
            self._send_tcp_json(
                session,
                {
                    "type": "pong",
                    "seq": msg.get("seq", 0),
                    "client_ts_ms": msg.get("client_ts_ms", 0),
                    "server_fps": round(self._current_rx_fps, 1),
                    "rx_frames": self._rx_frames,
                    "tx_frames": self._tx_frames,
                    "dropped_frames": self._reassembler.dropped_frames,
                    "effect_mode": self._processor.mode,
                },
            )
        elif mtype == "stream_config":
            fps = int(msg.get("fps", 30))
            bitrate = int(msg.get("bitrate_kbps", 4000))
            log.info(
                "Client stream_config: %sx%s @ %dfps, %d kbps",
                msg.get("width"),
                msg.get("height"),
                fps,
                bitrate,
            )
            self._encoder.update_params(fps=fps, bitrate_kbps=bitrate)
            self._encoder.force_idr()
        elif mtype == "request_idr":
            self._encoder.force_idr()
        elif mtype == "effect_config":
            new_mode = self._processor.set_mode(str(msg.get("mode", "")))
            log.info("Switched mock processing effect mode -> %s", new_mode)
            self._encoder.force_idr()

    def _request_upstream_idr(self, session: ActiveSession) -> None:
        now = time.monotonic()
        if (now - self._last_idr_req_time) < 0.080:
            return
        self._last_idr_req_time = now
        # Send both quick UDP PLI and TCP fallback
        if session.udp_peer and self._udp_sock:
            pkt = pack_header(
                pkt_type=PKT_UDP_REQ_IDR,
                flags=0,
                session_id=session.session_id,
                frame_id=0,
                timestamp_ms=int((now * 1000)) & 0xFFFFFFFF,
                chunk_idx=0,
                chunk_cnt=0,
            )
            try:
                self._udp_sock.sendto(pkt, session.udp_peer)
            except OSError:
                pass
        self._send_tcp_json(session, {"type": "request_idr"})

    def _udp_recv_loop(self) -> None:
        assert self._udp_sock is not None
        while not self._stop_event.is_set():
            try:
                data, addr = self._udp_sock.recvfrom(2048)
            except socket.timeout:
                continue
            except OSError:
                break

            hdr = unpack_header(data)
            if hdr is None:
                continue

            with self._session_lock:
                session = self._session
            if session is None or hdr.session_id != session.session_id:
                continue

            # Bind or refresh client's UDP return address
            if session.udp_peer != addr:
                session.udp_peer = addr
                log.info("Bound client UDP return peer -> %s", addr)
                self._encoder.force_idr()

            if hdr.pkt_type == PKT_UDP_BIND_PING:
                # Echo bind ack so client knows UDP path is open
                ack = pack_header(
                    pkt_type=PKT_UDP_BIND_PING,
                    flags=0,
                    session_id=session.session_id,
                    frame_id=0,
                    timestamp_ms=hdr.timestamp_ms,
                    chunk_idx=0,
                    chunk_cnt=0,
                )
                try:
                    self._udp_sock.sendto(ack, addr)
                except OSError:
                    pass
                continue

            if hdr.pkt_type == PKT_UDP_REQ_IDR:
                self._encoder.force_idr()
                continue

            if hdr.pkt_type != PKT_UPSTREAM_H264:
                continue

            payload = data[HEADER_SIZE:]
            assembled, need_idr = self._reassembler.push_packet(hdr, payload)
            if need_idr:
                self._request_upstream_idr(session)

            if assembled is not None:
                frames_bgr = self._decoder.decode(assembled.data)
                if not frames_bgr:
                    self._request_upstream_idr(session)
                    continue

                latest_bgr = frames_bgr[-1]
                self._rx_frames += 1
                self._fps_window_count += 1
                now = time.monotonic()
                dt = now - self._fps_window_start
                if dt >= 0.5:
                    self._current_rx_fps = self._fps_window_count / dt
                    self._fps_window_count = 0
                    self._fps_window_start = now

                with self._frame_cond:
                    self._latest_bgr = (latest_bgr, assembled.timestamp_ms)
                    self._latest_rx_seq += 1
                    self._frame_cond.notify()

    def _process_and_tx_loop(self) -> None:
        last_processed_seq = 0
        while not self._stop_event.is_set():
            with self._frame_cond:
                while (
                    not self._stop_event.is_set()
                    and self._latest_rx_seq == last_processed_seq
                ):
                    self._frame_cond.wait(timeout=0.2)
                if self._stop_event.is_set():
                    break
                if self._latest_bgr is None or self._latest_rx_seq == last_processed_seq:
                    continue
                bgr, src_ts_ms = self._latest_bgr
                last_processed_seq = self._latest_rx_seq

            with self._session_lock:
                session = self._session
            if session is None or session.udp_peer is None or self._udp_sock is None:
                continue

            # 1. Real-time frame modification (simulating DFL face swap)
            processed_bgr = self._processor.process(bgr, self._current_rx_fps)

            # 2. Zero-latency H.264 encode
            encoded = self._encoder.encode(processed_bgr)
            if encoded is None:
                continue
            annexb_bytes, is_key = encoded

            # 3. Fragment & send back over the SAME UDP socket to client's UDP peer!
            self._tx_frame_id += 1
            self._tx_frames += 1
            packets = chunk_frame(
                payload=annexb_bytes,
                pkt_type=PKT_DOWNSTREAM_H264,
                is_keyframe=is_key,
                session_id=session.session_id,
                frame_id=self._tx_frame_id,
                timestamp_ms=src_ts_ms,  # Preserve origin timestamp so client measures true glass-to-glass RTT!
            )
            peer = session.udp_peer
            for pkt in packets:
                try:
                    self._udp_sock.sendto(pkt, peer)
                except OSError:
                    break


def main() -> None:
    parser = argparse.ArgumentParser(description="Mock DeepFaceLive Remote Video Server")
    parser.add_argument("--name", default="DeepFaceLive-MockServer", help="mDNS service display name")
    parser.add_argument("--tcp-port", type=int, default=9000, help="TCP JSON control port")
    parser.add_argument("--udp-port", type=int, default=9001, help="UDP H.264 media port")
    args = parser.parse_args()

    server = MockDflServer(
        server_name=args.name,
        tcp_port=args.tcp_port,
        udp_port=args.udp_port,
    )
    server.start()
    try:
        while True:
            time.sleep(0.5)
    except KeyboardInterrupt:
        log.info("Shutting down...")
    finally:
        server.stop()


if __name__ == "__main__":
    main()
