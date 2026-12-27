# UU-Player

<p align="center">
  <img src="assets/logo.png" alt="UU-Player Logo" width="128" height="128">
</p>

**单二进制、免安装的轻量 IPTV / 影视 Web 播放器** —— 一个可执行文件双击即用，内嵌全部网页资源与默认频道列表，启动本地 HTTP 服务（`127.0.0.1:8099`）并自动打开浏览器。

> **Win7 特别支持**：提供由 **C 语言 + WinHTTP** 编译的 64 位 Win7 专用单文件 `UU-Player-x86_64-win7-windows-gnu.exe`，不依赖 Python、PowerShell、.NET、WebView2 或任何第三方运行时。Win7 浏览器推荐 **Firefox 115 ESR**（支持到 2027-03）或 Chrome/Edge 109。

## ⚠️ Win7 必装：TLS 1.2 支持（KB3140245）

Win7 SP1 默认 WinHTTP 最高仅支持 TLS 1.0，部分影视采集站要求 TLS 1.2；未安装时会出现「502 Bad Gateway」或影视一直转圈。

1. 安装微软官方更新 **Windows6.1-KB3140245-x64.msu**（x64 系统）。
2. 确认注册表项
   `HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Internet Settings\WinHttp`
   的 `DefaultSecureProtocols = 0xA00`（十进制 2560，即启用 TLS 1.2 + TLS 1.3）。
3. **安装后必须重启电脑才会生效。**

播放器启动时会检测该项，未就绪时在影视栏给出提示，但不会自动安装或强制重启。

## 下载

最新 release：https://github.com/LeisureLinux/uu-player/releases

| 产物 | 平台 | 说明 |
|------|------|------|
| `UU-Player-x86_64-win7-windows-gnu.exe.zip` | Windows 7 x64 | **C 编译**，WinHTTP，兼容 Win7 SP1 |
| `UU-Player-x86_64-pc-windows-msvc.exe.zip` | Windows 10+ x64 | Rust 版 |
| `UU-Player-aarch64-apple-darwin.zip` | macOS Apple Silicon | Rust 版 |
| `UU-Player-aarch64-linux-android.apk.zip` | Android arm64-v8a | Rust JNI 本地服务 + WebView，与 PC 同一套 UI/功能 |
| `com.leisurelinux.uuplayer.ipa` | iOS / iPadOS arm64 | unsigned IPA，Rust staticlib + WKWebView，可用 Sideloadly/SideStore 侧载（文件名与 bundle ID 一致） |
| `UU-Player-x86_64-unknown-linux-musl.zst` | Linux x86_64 | musl 静态链接 |
| `UU-Player-aarch64-unknown-linux-musl.zst` | Linux aarch64 | musl 静态链接 |

文件名遵循 Rust target triple 语义；Linux 用 `.zst` 压缩，其余用 `.zip`。解压后直接运行即可。

## 功能

- **单文件**：网页（HTML/CSS/JS + hls.js）、默认播放列表 `leisurelinux.m3u`、说明文档全部内嵌在可执行文件中，无需解压安装、无需额外文件。
- **IPTV 直播**：自动加载内置列表；也可粘贴 `.m3u` / `.m3u8` 订阅 URL 追加并去重；收藏置顶、历史列表、频道可用性检测（Win7 C 版使用系统 WinHTTP 校验 m3u8 清单与首个 TS 分片）。
- **影视点播**：按片名并发查询 7 个公开采集站（Apple CMS v10），同名合并，内置代理 `/api/vod/proxy` 注入 UA/Referer 并改写 m3u8 分片地址，规避防盗链。
- **快捷键 / 手柄**：`L` 选列表、`↑↓` 选台、`Enter` 播放、`Space` 暂停、`+/-` 音量、`M` 静音、`F` 全屏、`P` 画中画。
- **色系切换**：右上角圆点切换红 / 橙 / 紫 / 白 / 黑五种色系，自动记住选择。

## 使用

```bash
./UU-Player-x86_64-unknown-linux-musl   # Linux x86_64
```

Windows 双击 `.exe`、macOS 双击可执行文件即可。程序监听 `127.0.0.1:8099` 并自动打开浏览器；桌面环境闲置 180 秒后自动退出（`IPTV_NO_IDLE=1` 可常驻）。若端口已被占用，会直接打开已有页面。

Android 版通过 JNI 在 App 内启动同一个 Rust 本地服务，再由 WebView 加载 `http://127.0.0.1:8099/`，因此搜索影视、看影视、上传 m3u 看直播与 PC 端体验完全一致。

Windows 防火墙首次弹窗时，仅本机观看可不放行外网。

## 常见播放失败原因

- 流地址是 `http://` 而页面是 `https://`：浏览器拦截混合内容
- 直播源未返回 CORS 头：HLS.js 用 XHR 拉取 m3u8 会失败
- 源站需要鉴权 header / Referer：本播放器不支持配置
- Win7 浏览器太老：升级到 Firefox 115 ESR

## 构建

所有平台由 GitHub Actions 构建（`.github/workflows/build.yml`）：Win7 用 `x86_64-w64-mingw32-gcc` 编译 `win7/launcher.c`，其他平台用 Rust `cargo build --release`；Android 额外把 Rust 编成 `libuu_player.so`（`aarch64-linux-android`）+ Kotlin WebView 壳，由 Gradle 打成 APK。Web 资源只维护 `assets/` 一份，Win7 C 构建通过 `win7/gen_assets.py` 从 `../assets` 生成 `assets.h`，Rust 侧直接 `include_bytes!`。

Rust 核心逻辑在 `src/lib.rs` / `src/lib_impl.rs`，桌面入口 `src/main.rs` 与 Android JNI 入口 `Java_com_leisurelinux_uuplayer_MainActivity_startServer` 共用同一个 axum router。

原始项目：https://github.com/bocaletto-luca/IPTV-Web-Player (GPLv3)
