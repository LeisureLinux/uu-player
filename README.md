# UU-Player

轻量 IPTV / 影视 Web 播放器，单文件可执行，内嵌全部 Web 资源，启动本地 HTTP 服务并自动打开浏览器。

## 发布产物

| 平台 | 产物（Rust target triple 命名） | 说明 |
|------|------|------|
| Windows 7 x64 | `UU-Player-x86_64-win7-windows-gnu.exe` (+ `.zst`) | C `launcher.c` + mingw-w64，WinHTTP，兼容 Win7 SP1 |
| Windows x64 | `UU-Player-x86_64-pc-windows-msvc.exe` (+ `.zst`) | Rust 版，Win10+ |
| macOS arm64 | `UU-Player-aarch64-apple-darwin` (+ `.zst`) | Apple Silicon, `macos-15` runner |
| Linux x86_64 | `UU-Player-x86_64-unknown-linux-musl` (+ `.zst`) | musl 静态链接 |
| Linux aarch64 | `UU-Player-aarch64-unknown-linux-musl` (+ `.zst`) | musl 静态链接，原生 ARM runner |

## 使用

```bash
./UU-Player-Linux-x86_64   # Linux x86_64
```

双击 Windows `.exe` 或 macOS 可执行文件即可启动。程序监听 `127.0.0.1:8099` 并自动打开浏览器；桌面环境闲置 180 秒后自动退出（设置 `IPTV_NO_IDLE=1` 可常驻）。

## 构建

所有平台由 `.github/workflows/build.yml` 在 GitHub Actions 上构建。本地构建：

```bash
cargo build --release --target x86_64-unknown-linux-musl
```
