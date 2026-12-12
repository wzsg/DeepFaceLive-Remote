# DeepFaceLive Remote

Cross-platform C++20 + Qt 6 Quick (QML) desktop application using official Qt 6 binaries and `vcpkg` (manifest mode) for third-party C++ dependencies.

## Prerequisites

- **CMake** >= 3.21
- **C++20 compiler** (MSVC 2022/2026 on Windows, GCC/Clang on Linux, Apple Clang on macOS)
- **Qt 6.8+** (official prebuilt SDK with `Quick` and `QuickControls2`)
- **vcpkg** with `VCPKG_ROOT` environment variable configured

## Environment Variables

- `VCPKG_ROOT`: path to standalone `vcpkg` clone (e.g. `C:\Users\<user>\vcpkg` on Windows, `~/vcpkg` on Linux/macOS)
- `Qt6_DIR`: path to Qt6 CMake config directory (e.g. `C:\Qt\6.8.3\msvc2022_64\lib\cmake\Qt6`), or pass `-DCMAKE_PREFIX_PATH=/path/to/Qt/6.8.3/<kit>`

## Build

### Windows (Visual Studio 2026)

```powershell
cmake --preset windows-vs2026
cmake --build --preset windows-vs2026-release
```

### Windows (Ninja, from VS Developer Prompt)

```powershell
cmake --preset windows-ninja-release
cmake --build --preset windows-ninja-release
```

### Linux / macOS

```bash
cmake --preset linux-release   # or macos-release
cmake --build --preset linux-release
```

## Adding Third-Party C++ Libraries

Add dependencies to `vcpkg.json` (do **not** add `qt*` packages here; Qt 6 is provided externally):

```powershell
vcpkg add port fmt spdlog nlohmann-json
```
