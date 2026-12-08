# 轻转 LiteConvert

**轻量、快速的 Windows 格式转换工具**：纯 C++ / Win32 原生界面，转换引擎为 [FFmpeg](https://ffmpeg.org/)。

- 程序本体是 **一个约 400 KB 的 exe**，运行内存约 **11 MB**，无需安装、没有任何运行库依赖
- 自动检测并使用 **NVIDIA NVENC / Intel QSV / AMD AMF 显卡编码**，失败自动退回 CPU
- 多文件**并行转换**，并行数按任务类型自动调整

![screenshot](docs/screenshot.png)

## 下载

到 [Releases](../../releases) 下载：

| 文件 | 说明 |
|---|---|
| `LiteConvert-vX.Y.Z-win64-with-ffmpeg.zip` | **推荐**，内含 FFmpeg，解压即用 |
| `LiteConvert-vX.Y.Z-win64.zip` | 只有程序本体，需要自备 FFmpeg |

系统要求：Windows 10 / 11 64 位。

## 功能

| 功能页 | 说明 |
|---|---|
| 视频转换 | MP4 / MKV / MOV / WEBM / AVI / FLV / TS；H.264 / H.265 / AV1 / 不重编码（只换封装，几乎瞬间完成）；5 档画质、分辨率、帧率、声音选项 |
| 音频转换 | MP3 / AAC(M4A) / FLAC / WAV / OGG / OPUS / WMA；码率、采样率、声道；视频可直接转音频 |
| 图片转换 | JPG / PNG / WEBP / AVIF / BMP / TIFF / ICO / GIF；质量、按最长边缩放；透明图转 JPG 自动铺白底 |
| 视频剪切 | 快速模式（不重编码，秒出）或精确模式（重编码） |
| 视频合并 | 按列表顺序合并；参数一致时直接拼接，不一致时自动缩放补黑边并统一重编码，无声片段自动补静音 |
| 提取音频 | 原始音轨无损提取（自动选择扩展名），或转 MP3 / AAC / FLAC / WAV |
| 视频转 GIF | 可截取片段，自动生成最佳调色板 |

### 使用细节

- 文件、文件夹可直接**拖进窗口**（文件夹会包含子目录）
- 双击列表项：在资源管理器中定位（完成后定位输出文件）
- 右键：打开输出文件、查看错误详情、重新排队、移除；`Delete` 删除、`Ctrl+A` 全选
- 输出**不会覆盖已有文件**，重名自动加 `(1)`
- 停止或退出时自动结束 FFmpeg 并清理未完成的文件
- 设置和窗口位置保存在 exe 旁边的 `LiteConvert.ini`
- 命令行参数中的文件会自动加入列表：`LiteConvert.exe a.mp4 b.mkv`，可放进「发送到」菜单使用

## FFmpeg

程序按以下顺序查找 `ffmpeg.exe` 和 `ffprobe.exe`：

1. exe 同目录
2. `bin\`
3. `ffmpeg\bin\`
4. 系统 `PATH`

自备 FFmpeg 可用 `winget install Gyan.FFmpeg.Essentials`，或从 [gyan.dev](https://www.gyan.dev/ffmpeg/builds/) 下载。

## 从源码编译

需要 Visual Studio 2022 或 Build Tools（勾选「使用 C++ 的桌面开发」）。

```bat
build.bat
```

生成 `build\LiteConvert.exe`。脚本会通过 `vswhere` 自动找到 MSVC。

### 自测

```bat
tests\build_test.bat
build\selftest.exe <一个空的临时目录>
```

自测会用 FFmpeg 生成测试素材，然后真实跑遍 7 个功能的 40 多种格式组合，包括中文和带引号的文件名、奇数分辨率、无音轨等边界情况。

## 项目结构

```
src/main.cpp        全部代码：界面、任务调度、FFmpeg 参数生成
src/app.rc          图标与清单资源
src/app.manifest    Per-Monitor 高 DPI、通用控件 v6、长路径支持
tests/selftest.cpp  命令行自测程序
```

## 许可证

本项目采用 [GPL-3.0](LICENSE) 许可证：可以自由使用、修改和分发，但分发修改版时必须同样以 GPL-3.0 开源。

Release 中附带的 FFmpeg 可执行文件来自 [gyan.dev](https://www.gyan.dev/ffmpeg/builds/) 的 essentials 构建，采用 GPL v3 许可证。本程序只以独立进程方式调用 FFmpeg，不链接其代码。FFmpeg 源码见 <https://ffmpeg.org/download.html>。
