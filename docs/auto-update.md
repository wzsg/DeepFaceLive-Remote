# 自动更新机制技术文档 (Auto-Update Architecture)

本文档面向参与 `DeepFaceLive-Remote` 开发的工程师，详细说明跨平台（Windows / macOS / Linux）自动更新系统的整体架构、清单协议、CI/CD 发布流水线、客户端校验状态机、三端自替换细节以及本地联调测试方法。

---

## 1. 整体架构概览

项目采用 **GitHub Actions 自动构建五端安装包 + 生成 `latest.json` 清单发布至 GitHub Releases + 客户端基于 HTTPS 拉取校验并原地自替换** 的无服务端（Serverless）方案：

```mermaid
flowchart LR
    subgraph CICD["GitHub Actions (Tag: vX.Y.Z)"]
        T["git push origin v0.2.0"] --> B1["Windows: .exe & .zip"]
        T --> B2["macOS: .dmg"]
        T --> B3["Linux: .AppImage & .deb"]
        B1 & B2 & B3 --> M["generate_manifest.py<br/>计算大小与 SHA-256"]
        M --> R["GitHub Releases<br/>5 个安装包 + latest.json"]
    end

    subgraph Client["Qt 6 Quick 客户端 (dfl::AutoUpdater)"]
        S["启动后 2s 静默检查<br/>或点击「检查更新」"] -->|HTTPS GET| R
        R -->|latest.json| V["QVersionNumber 语义化比对<br/>+ 平台包自动匹配"]
        V -->|用户点击立即更新| D["流式下载 .part<br/>+ 增量 SHA-256 校验"]
        D -->|校验通过| I["平台自替换脚本<br/>等待旧进程退出并重启"]
    end
```

---

## 2. 核心代码与文件职责

| 文件路径 | 职责说明 |
| :--- | :--- |
| [`CMakeLists.txt`](../CMakeLists.txt) | 支持 `-DDFL_VERSION_OVERRIDE=<tag>`，在 CI Tag 构建时覆盖 `PROJECT_VERSION` 与编译期宏 `APP_VERSION` |
| [`.github/workflows/build-and-release.yml`](../.github/workflows/build-and-release.yml) | 三端矩阵构建打包；当推送 `refs/tags/v*` 时汇总产物、生成 `latest.json` 并发布到 GitHub Releases |
| [`packaging/generate_manifest.py`](../packaging/generate_manifest.py) | 扫描构建产物目录，计算各安装包字节数与 `SHA-256`，提取 Git Tag 更新说明，输出标准 `latest.json` |
| [`src/AutoUpdater.h`](../src/AutoUpdater.h) / [`src/AutoUpdater.cpp`](../src/AutoUpdater.cpp) | `dfl::AutoUpdater` 核心实现：清单请求、版本比较、平台资产选择、流式下载、增量哈希校验及三端升级脚本拉起 |
| [`src/AppController.h`](../src/AppController.h) / [`src/AppController.cpp`](../src/AppController.cpp) | 将 `AutoUpdater` 桥接为 QML 属性与 `Q_INVOKABLE` 方法，实现启动延时静默检查、推流防打扰控制与多语言动态刷新 |
| [`qml/Main.qml`](../qml/Main.qml) | 底部状态栏右侧更新按钮/新版本高亮徽章，以及模态更新弹窗（版本对比、多语言 Release Notes、下载进度条） |
| [`src/main.cpp`](../src/main.cpp) | 提供 `--test-updater` 与 `--test-bad-updater` 命令行自动化回归测试入口 |

---

## 3. 更新清单 `latest.json` 协议规范

客户端默认访问 GitHub Releases 的固定最新清单重定向地址：

```text
https://github.com/wzsg/DeepFaceLive-Remote/releases/latest/download/latest.json
```

### 3.1 JSON 结构示例

```json
{
  "version": "0.2.0",
  "tag": "v0.2.0",
  "published_at": "2026-12-12T06:00:00Z",
  "force_update": false,
  "notes": {
    "en_US": "- Low-latency H.264 jitter buffer improvements\n- Auto-update support",
    "zh_CN": "- 优化 H.264 抖动缓冲与弱网恢复\n- 新增跨平台自动更新支持",
    "ko_KR": "- 저지연 H.264 지터 버퍼 개선\n- 자동 업데이트 지원 추가"
  },
  "assets": {
    "windows-x64-setup": {
      "name": "DeepFaceLiveRemote-windows-x64-setup.exe",
      "url": "https://github.com/wzsg/DeepFaceLive-Remote/releases/download/v0.2.0/DeepFaceLiveRemote-windows-x64-setup.exe",
      "size": 38451200,
      "sha256": "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"
    },
    "windows-x64-portable": {
      "name": "DeepFaceLiveRemote-windows-x64-portable.zip",
      "url": "https://github.com/wzsg/DeepFaceLive-Remote/releases/download/v0.2.0/DeepFaceLiveRemote-windows-x64-portable.zip",
      "size": 41290412,
      "sha256": "..."
    },
    "macos-arm64-dmg": {
      "name": "DeepFaceLiveRemote-macos-arm64.dmg",
      "url": "https://github.com/wzsg/DeepFaceLive-Remote/releases/download/v0.2.0/DeepFaceLiveRemote-macos-arm64.dmg",
      "size": 46120988,
      "sha256": "..."
    },
    "linux-x64-appimage": {
      "name": "DeepFaceLiveRemote-linux-x86_64.AppImage",
      "url": "https://github.com/wzsg/DeepFaceLive-Remote/releases/download/v0.2.0/DeepFaceLiveRemote-linux-x86_64.AppImage",
      "size": 58910234,
      "sha256": "..."
    },
    "linux-x64-deb": {
      "name": "DeepFaceLiveRemote-linux-amd64.deb",
      "url": "https://github.com/wzsg/DeepFaceLive-Remote/releases/download/v0.2.0/DeepFaceLiveRemote-linux-amd64.deb",
      "size": 44210912,
      "sha256": "..."
    }
  }
}
```

### 3.2 字段说明

- `version`：纯语义化版本号（不含前导 `v`），客户端使用 `QVersionNumber::compare` 与编译期 `APP_VERSION` 严格比较。
- `force_update`：若为 `true`，客户端在 UI 中隐藏「跳过此版本」按钮，且即使此前用户曾跳过该版本也会重新提示。
- `notes`：支持按语言代码（`en_US`、`zh_CN`、`ko_KR`）字典存储，也兼容单一字符串；用户在界面实时切换语言时，更新说明会立即切换为对应语种（缺失时自动回退至 `en_US`）。
- `assets`：固定平台键映射表，详见第 6 节平台识别规则。每个条目必须同时包含非空 `url`、`name`、`size` 以及 64 位十六进制 `sha256`。

---

## 4. 客户端状态机与交互策略

### 4.1 `dfl::AutoUpdater::State` 状态流转

```mermaid
stateDiagram-v2
    [*] --> Idle
    Idle --> Checking : checkForUpdates(silent)
    Checking --> Idle : 静默检查无更新 / 404 / 网络错误
    Checking --> UpToDate : 手动检查已是最新版 / 404
    Checking --> UpdateAvailable : remoteVersion > currentVersion
    Checking --> Error : 手动检查网络或 JSON 异常
    UpdateAvailable --> Downloading : startDownloadAndInstall()
    Downloading --> UpdateAvailable : cancelDownload()
    Downloading --> Verifying : 下载流读取完毕
    Downloading --> Error : 网络中断或 25s 无数据超时
    Verifying --> Installing : 文件大小与 SHA-256 校验通过
    Verifying --> ReadyDryRun : Dry-Run 测试模式校验通过
    Verifying --> Error : 大小不符或 SHA-256 校验失败
    Installing --> [*] : 拉起外部替换脚本并退出当前进程
```

### 4.2 用户体验与推流防打扰策略

1. **启动延时静默检查**：`AppController` 构造 2000ms 后调用 `m_updater.checkForUpdates(true)`，不阻塞主界面渲染、摄像头初始化与局域网 mDNS 扫描。
2. **首次发版前 404 容错**：当仓库尚未发布任何 GitHub Release 时，访问 `latest.json` 会返回 HTTP `404`。静默检查将其归为 `Idle`，手动检查将其提示为“当前已是最新版本”，不会弹出误导性的错误警告。
3. **推流期间绝不弹窗打断**：当客户端正处于连接或实时换脸推流状态（`connected || connecting`）时，即使后台检查发现新版本，也**不会弹出模态更新框**，仅将底部状态栏右侧按钮切换为高亮的 `新版本 vX.Y.Z` 徽章，待用户推流结束后自行点击升级。
4. **跳过版本持久化**：用户点击「跳过此版本」后，版本号写入 `QSettings("update/skippedVersion")`；下次启动静默检查遇到同一版本不再主动弹窗（手动点击检查更新仍可查看并升级，或发布更高版本后自动恢复提示）。

---

## 5. 安全性与完整性保障

- **防降级重定向**：所有网络请求均设置 `QNetworkRequest::NoLessSafeRedirectPolicy`，允许 GitHub Releases 从 `github.com` 302 重定向到 `objects.githubusercontent.com` CDN，但严禁任何 `HTTPS -> HTTP` 降级跳转。
- **流式分块落盘与增量 SHA-256**：
  - 安装包先写入临时目录中的 `<filename>.part` 文件，内存占用恒定（无需将数十 MB 安装包一次性读入内存）。
  - 每次 `readyRead` 数据块写入磁盘的同时喂入 `QCryptographicHash(QCryptographicHash::Sha256)`。
  - 下载完成后依次核对**实际字节数 == `asset.size`** 且 **实际 SHA-256 == `asset.sha256`**；任一校验失败立即删除 `.part` 残余文件并进入 `State::Error`，杜绝损坏包或篡改包被执行。
- **防假死超时看门狗**：清单拉取限时 `12s`；安装包下载配备 `25s` 活动看门狗（每次收到数据块自动续期），断网或连接挂死时自动中止清理。

---

## 6. 三端安装形态识别与自动替换机制

`AutoUpdater::detectPlatformAssetKey()` 与 `launchPlatformInstaller()` 根据当前运行环境自动选择匹配资产并执行无感替换：

### 6.1 Windows (`x64`)

- **形态识别**：检查可执行文件所在目录（`applicationDirPath()`）或上级目录是否存在 `Uninstall.exe`：
  - 存在 `Uninstall.exe` -> 选择 `windows-x64-setup`（NSIS 安装包）
  - 不存在 `Uninstall.exe` -> 选择 `windows-x64-portable`（绿色便携 `.zip` 包）
- **自替换流程**：在临时目录生成 `apply_dfl_update.ps1` 并通过 `QProcess::startDetached("powershell.exe", ...)` 隐藏窗口后台启动，随后主程序在 `150ms` 后退出：
  1. PowerShell 执行 `Wait-Process -Id <PID> -Timeout 20` 等待旧客户端彻底释放 `.exe` 与 `.dll` 文件锁。
  2. **NSIS 模式**：执行 `Start-Process -FilePath '<setup.exe>' -ArgumentList '/S /D=<原安装根目录>' -Wait`，静默覆盖原路径后重新启动客户端。
  3. **Portable 模式**：通过 `Expand-Archive` 解压 `.zip`，自动兼容 CPack 标准目录结构（`bin/` + `plugins/` + `qml/`）与扁平目录结构，调用 `robocopy` 同步新文件后重新拉起客户端。

### 6.2 macOS (`arm64`)

- **形态识别**：固定选择 `macos-arm64-dmg`。
- **自替换流程**：从 `Contents/MacOS/DeepFaceLiveRemote` 向上回溯定位 `.app` Bundle 路径：
  - 若 `.app` 所在父目录（如 `/Applications` 或用户目录）具备写权限，则生成后台 `/bin/sh` 脚本等待旧进程退出后：
    1. `hdiutil attach -nobrowse -readonly -mountpoint "$MNT" "<dmg>"` 静默挂载镜像（不在 Finder 弹出磁盘窗口）；
    2. `rm -rf` 旧 `.app` 并使用 `ditto` 完整拷贝新 `.app`；
    3. `xattr -cr` 清除下载隔离扩展属性，`hdiutil detach` 卸载镜像后执行 `open "<app>"` 重启。
  - 若父目录无写权限，则自动回退执行 `/usr/bin/open <dmg>` 打开安装镜像引导用户拖拽覆盖。

### 6.3 Linux (`x64`)

- **形态识别**：检测环境变量 `APPIMAGE`：
  - `APPIMAGE` 非空 -> 选择 `linux-x64-appimage`
  - `APPIMAGE` 为空（系统包安装） -> 选择 `linux-x64-deb`
- **自替换流程**：
  - **AppImage 模式**：若 `$APPIMAGE` 所在目录可写，直接在该目录内流式下载，校验通过后写入 `$APPIMAGE.new`、设置 `0755` 可执行权限，原子替换原 `$APPIMAGE` 文件并调用 `QProcess::startDetached` 重启。
  - **Debian/Ubuntu `.deb` 模式**：生成后台脚本等待原进程退出后，调用系统桌面 Polkit 提权 `pkexec dpkg -i "<deb>"` 完成升级并拉起 `/usr/bin/deepfacelive-remote`（若系统未安装 `pkexec` 则打开下载目录）。

---

## 7. 开发者发版操作指南

日常向 `main` 分支提交代码只会触发三端编译与安装包构建验证（Artifacts），**不会**创建 Release 或触发客户端更新。当需要发布正式更新版本时：

### 7.1 标准标签发布（自动提取 Git 提交记录作为更新说明）

```bash
git checkout main
git pull origin main

git tag v0.2.0
git push origin v0.2.0
```

### 7.2 带自定义说明的附注标签发布（推荐）

`packaging/generate_manifest.py` 会优先读取 Annotated Tag 的正文内容写入 `latest.json` 的 `notes` 字段：

```bash
git tag -a v0.2.0 -m "- 新增跨平台自动更新支持
- 优化局域网 UDP H.264 丢包关键帧恢复速度
- 完善英 / 简中 / 韩三语界面翻译"

git push origin v0.2.0
```

推送后，GitHub Actions 会在约 4 分钟内自动完成：
1. 将 `0.2.0` 注入 Windows、macOS、Linux 三端二进制的 `APP_VERSION`；
2. 构建全部 5 个安装包并汇总生成 `latest.json`；
3. 创建 `v0.2.0` GitHub Release，旧版客户端即可检测到 `0.2.0` 并一键升级。

> **Fork 仓库迁移提示**：若将项目 Fork 到其他 GitHub 仓库使用，只需修改 [`src/AutoUpdater.cpp`](../src/AutoUpdater.cpp) 顶部的 `kDefaultManifestUrl` 常量指向新仓库的 `releases/latest/download/latest.json` 即可（GitHub Actions 工作流会自动读取 `${GITHUB_REPOSITORY}`，无需额外修改）。

---

## 8. 本地联调与自动化测试

开发或修改自动更新逻辑时，无需等待真实 GitHub Release，可通过环境变量与内置 CLI 自测模式在本地完成全链路验证：

### 8.1 调试环境变量

| 环境变量 | 作用说明 |
| :--- | :--- |
| `DFL_UPDATE_MANIFEST_URL` | 覆盖默认的 GitHub `latest.json` 地址（例如指向本地 `http://127.0.0.1:8000/latest.json`） |
| `DFL_UPDATE_DRY_RUN=1` | 开启演练模式：完整执行清单解析、流式下载与 `SHA-256` 校验，校验通过后停留在 `ReadyDryRun` 状态，不触发安装脚本与进程退出 |

### 8.2 手动本地模拟 GUI 升级弹窗

```powershell
# 1. 在临时目录准备模拟安装包并生成指向本地端口的 latest.json
mkdir C:\Temp\dfl_release_mock -Force
Set-Content C:\Temp\dfl_release_mock\DeepFaceLiveRemote-windows-x64-portable.zip "mock-zip-payload"
python packaging/generate_manifest.py `
  --repo wzsg/DeepFaceLive-Remote `
  --tag v9.9.9 `
  --assets-dir C:\Temp\dfl_release_mock `
  --output C:\Temp\dfl_release_mock\latest.json `
  --base-url http://127.0.0.1:18080 `
  --notes "本地 GUI 自动更新联调测试版本"

# 2. 在该目录启动本地静态 HTTP 服务
Start-Process python -ArgumentList "-m http.server 18080 --bind 127.0.0.1 --directory C:\Temp\dfl_release_mock"

# 3. 以 Dry-Run 模式启动客户端，2 秒后即可看到自动弹出的 v9.9.9 更新窗口并体验下载校验
$env:DFL_UPDATE_MANIFEST_URL = "http://127.0.0.1:18080/latest.json"
$env:DFL_UPDATE_DRY_RUN = "1"
.\build\windows-vs2026\Release\DeepFaceLiveRemote.exe
```

### 8.3 命令行无头回归自测 (`--test-updater`)

客户端内置了针对更新状态机与防篡改校验的自动化测试入口：

```powershell
.\build\windows-vs2026\Release\DeepFaceLiveRemote.exe `
  --test-updater http://127.0.0.1:18080/latest.json `
  --test-bad-updater http://127.0.0.1:18080/latest_bad.json `
  --log-file updater-test.log
```

返回码为 `0` 表示「正常清单检测 + 流式下载 + SHA-256 校验通过」以及「篡改 SHA-256 清单自动拦截报错」两项测试全部通过。
