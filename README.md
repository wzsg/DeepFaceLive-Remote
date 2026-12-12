# DeepFaceLive Remote

Cross-platform C++20 + Qt 6 Quick (QML) LAN video streaming client with **mDNS auto-discovery**, **TCP JSON control**, and **single-port bidirectional UDP raw H.264 (OpenH264)** transport.

Includes a standalone Python mock server (`tools/mock_dfl_server/`) for end-to-end verification of real-time video reception, frame modification, and low-latency H.264 return streaming before integrating into `DeepFaceLive`.

## Architecture

- **Service Discovery (`mDNS`)**: `_dflremote._tcp.local.` (`zeroconf` on Python server, `mjansson/mdns` across active LAN interfaces on C++ client)
- **Control Channel (`TCP`, default `9000`)**: Newline-delimited JSON handshake, session binding, stream config (`width`, `height`, `fps`, `bitrate_kbps`), live effect switching, 1s `ping`/`pong` RTT measurement, and `request_idr` recovery
- **Media Channel (`UDP`, default `9001`, single-port bidirectional)**:
  - 20-byte Big-Endian packet header + `<= 1380`-byte H.264 Annex-B slice chunks (`<= 1400` bytes total, no IP fragmentation)
  - Zero-B-frame Constrained Baseline H.264 (`OpenH264` on C++ client, `PyAV / libx264 zerolatency` on Python server)
  - 3-slot sliding-window frame reassembler with gap detection and immediate PLI (`UDP_REQ_IDR`) keyframe recovery (zero mosaic/corruption on packet loss)

## Prerequisites

- **CMake** >= 3.21
- **C++20 compiler** (MSVC 2022/2026 on Windows, GCC/Clang on Linux, Apple Clang on macOS)
- **Qt 6.8+** with `Quick`, `QuickControls2`, `Multimedia`, `Network`
- **vcpkg** (`VCPKG_ROOT` set; installs `openh264`, `mdns`, `nlohmann-json` automatically via manifest mode)
- **uv** (for running the Python mock server in `tools/mock_dfl_server`)

## Build C++ Qt Quick Client

### Windows (Visual Studio 2026)

```powershell
cmake --preset windows-vs2026
cmake --build --preset windows-vs2026-release
```

### Linux / macOS

```bash
cmake --preset linux-release   # or macos-release
cmake --build --preset linux-release
```

## Run End-to-End Streaming Demo

1. **Start the Python Mock Server**:
   ```powershell
   uv run --project tools/mock_dfl_server python tools/mock_dfl_server/server.py
   ```
2. **Launch the Qt Quick Client**:
   ```powershell
   .\build\windows-vs2026\Release\DeepFaceLiveRemote.exe
   ```
   - The client automatically discovers `DeepFaceLive-MockServer` over mDNS and fills in the LAN IP & port.
   - Choose **Synthetic Test Pattern** or any physical **Webcam**, click **Connect & Stream**, and switch **Server Effect** (`hud_swap_sim`, `split_compare`, `neon_edges`) live!

3. **Automated CLI Self-Test**:
   ```powershell
   .\build\windows-vs2026\Release\DeepFaceLiveRemote.exe --self-test --log-file self-test.log
   ```

## Multi-Language & Cross-Platform Auto-Update

- **Runtime Localization**: Instant switching between **English (`en_US`)**, **简体中文 (`zh_CN`)**, and **한국어 (`ko_KR`)** embedded via `Qt6::LinguistTools`.
- **CI/CD & Auto-Update (`latest.json`)**:
  - Pushing a semantic version tag (`git tag v0.2.0 && git push origin v0.2.0`) triggers [`.github/workflows/build-and-release.yml`](.github/workflows/build-and-release.yml) to build 5 installers across Windows (`.exe` NSIS Setup & `.zip` Portable), macOS (`.dmg`), and Linux (`.AppImage` & `.deb`), generate `latest.json` with file sizes and SHA-256 checksums via [`packaging/generate_manifest.py`](packaging/generate_manifest.py), and publish everything to GitHub Releases.
  - On startup (and via the bottom-bar **Check Update** button), `dfl::AutoUpdater` checks `releases/latest/download/latest.json` over HTTPS, compares versions via `QVersionNumber`, streams and verifies the platform package with `QCryptographicHash::Sha256`, and applies silent self-replacement & restart.
  - **Developer Documentation**: See [`docs/auto-update.md`](docs/auto-update.md) for the complete `latest.json` manifest specification, client state machine, per-OS self-replacement flow, release guide, and local debugging instructions.
