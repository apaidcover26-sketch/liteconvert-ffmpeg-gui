// Copyright (C) 2026 apaidcover26-sketch
// SPDX-License-Identifier: GPL-3.0-or-later
// 轻转 LiteConvert —— 轻量格式转换工具（纯 Win32 + FFmpeg）
// 构建：运行项目根目录的 build.bat
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <uxtheme.h>
#include <string>
#include <vector>
#include <memory>
#include <thread>
#include <mutex>
#include <atomic>
#include <deque>
#include <set>
#include <map>
#include <functional>
#include <algorithm>
#include <cstdint>
#include <cwchar>
#include <cstdio>
#include <cstdlib>
#include "resource.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "uxtheme.lib")

using std::wstring;
using std::string;

// ───────────────────────── 基础工具 ─────────────────────────
static const wchar_t* kAppTitle = L"轻转 · 格式转换";

static wstring Lower(wstring s) { if (!s.empty()) CharLowerBuffW(s.data(), (DWORD)s.size()); return s; }
static wstring Trim(const wstring& s) {
    size_t a = s.find_first_not_of(L" \t\r\n"), b = s.find_last_not_of(L" \t\r\n");
    return a == wstring::npos ? wstring() : s.substr(a, b - a + 1);
}
static size_t LastSep(const wstring& p) { return p.find_last_of(L"\\/"); }
static wstring DirOf(const wstring& p) { size_t s = LastSep(p); return s == wstring::npos ? L"." : p.substr(0, s); }
static wstring NameOf(const wstring& p) { size_t s = LastSep(p); return s == wstring::npos ? p : p.substr(s + 1); }
static wstring StemOf(const wstring& p) { wstring n = NameOf(p); size_t d = n.find_last_of(L'.'); return d == wstring::npos ? n : n.substr(0, d); }
static wstring ExtOf(const wstring& p) { wstring n = NameOf(p); size_t d = n.find_last_of(L'.'); return d == wstring::npos ? L"" : Lower(n.substr(d + 1)); }
static wstring Q(const wstring& p) { return L"\"" + p + L"\""; }
static bool FileExists(const wstring& p) { DWORD a = GetFileAttributesW(p.c_str()); return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY); }
static bool DirExists(const wstring& p) { DWORD a = GetFileAttributesW(p.c_str()); return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY); }
static uint64_t FileSize(const wstring& p) {
    WIN32_FILE_ATTRIBUTE_DATA d; if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &d)) return 0;
    return ((uint64_t)d.nFileSizeHigh << 32) | d.nFileSizeLow;
}
static wstring Utf8ToW(const string& s) {
    if (s.empty()) return L""; int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    wstring w(n, 0); MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n); return w;
}
static string WToUtf8(const wstring& w) {
    if (w.empty()) return ""; int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    string s(n, 0); WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr); return s;
}
static wstring Fmt(const wchar_t* f, ...) {
    wchar_t b[1024]; va_list a; va_start(a, f); _vsnwprintf_s(b, _countof(b), _TRUNCATE, f, a); va_end(a); return b;
}
static wstring FmtSize(uint64_t n) {
    if (n < 1024) return Fmt(L"%llu B", n);
    double v = (double)n; const wchar_t* u[] = { L"KB", L"MB", L"GB", L"TB" }; int i = -1;
    while (v >= 1024 && i < 3) { v /= 1024; ++i; }
    return Fmt(v < 100 ? L"%.1f %ls" : L"%.0f %ls", v, u[i]);
}
static wstring FmtDur(double s) {
    if (s < 0) return L"";
    int t = (int)(s + 0.5), h = t / 3600, m = t / 60 % 60, x = t % 60;
    return h ? Fmt(L"%d:%02d:%02d", h, m, x) : Fmt(L"%d:%02d", m, x);
}
// 解析 "1:23"、"00:01:23.5"、"83"；空返回 -1，非法返回 -2
static double ParseTime(wstring s) {
    s = Trim(s); if (s.empty()) return -1;
    for (auto& c : s) if (c == L'：') c = L':';
    double total = 0; size_t pos = 0; int parts = 0;
    while (true) {
        size_t c = s.find(L':', pos); wstring part = s.substr(pos, c == wstring::npos ? wstring::npos : c - pos);
        if (part.empty()) return -2;
        wchar_t* end = nullptr; double v = wcstod(part.c_str(), &end);
        if (!end || *end || v < 0) return -2;
        total = total * 60 + v; ++parts;
        if (c == wstring::npos) break; pos = c + 1;
    }
    return parts > 3 ? -2 : total;
}
static wstring Secs(double s) { return Fmt(L"%.3f", s); }

// ───────────────────────── 数据 ─────────────────────────
enum class St { Waiting, Running, Done, Failed, Canceled };
struct Item {
    wstring path, name; uint64_t size = 0;
    double dur = -1; int w = 0, h = 0; wstring vcodec, acodec; bool hasVideo = false, hasAudio = false; bool probed = false;
    St st = St::Waiting; double prog = 0; wstring speed; wstring out; wstring err; uint64_t outSize = 0;
};
using ItemP = std::shared_ptr<Item>;
static std::vector<ItemP> g_items;
static std::mutex g_mx;   // 保护 g_items 及 Item 字段

enum Op { OP_VIDEO, OP_AUDIO, OP_IMAGE, OP_CUT, OP_MERGE, OP_EXTRACT, OP_GIF, OP_COUNT };
static const wchar_t* kOpNames[OP_COUNT] = { L"视频转换", L"音频转换", L"图片转换", L"视频剪切", L"视频合并", L"提取音频", L"视频转 GIF" };
static const wchar_t* kOpDesc[OP_COUNT] = {
    L"批量转换视频格式、压缩体积。有 NVIDIA / Intel / AMD 显卡时自动用显卡编码，速度快数倍；「不重编码」只换封装，几乎瞬间完成。",
    L"批量转换音频格式，视频文件也可以直接转成音频。FLAC / WAV 为无损格式，码率设置对它们无效。",
    L"批量转换图片格式、压缩、缩小尺寸。转成 JPG / BMP 时透明背景会填成白色；ICO 图标最大 256×256。",
    L"截取视频片段。时间格式如 1:30 或 00:01:30.5，结束时间留空表示到结尾。快速模式不重编码、秒出，但切点会对齐到附近关键帧。",
    L"按列表顺序把所有文件合并成一个（可用「上移 / 下移」调顺序）。格式参数一致时直接拼接，不一致时自动统一重编码。",
    L"从视频中提取音轨。「原始音轨」不重编码，最快且无损。",
    L"把视频（或其中一段）转成 GIF 动图，自动生成最佳调色板。时长越长、尺寸越大，GIF 文件越大。",
};

enum {
    F_VFMT, F_VCODEC, F_ENC, F_VQ, F_RES, F_FPS, F_VAUDIO,
    F_AFMT, F_ABR, F_ASR, F_ACH,
    F_IFMT, F_IQ, F_ISIZE,
    F_START, F_END, F_CUTMODE, F_MERGEMODE, F_EXFMT, F_GIFFPS, F_GIFW, F_COUNT
};
struct FieldDef { const wchar_t* label; int width; bool edit; std::vector<const wchar_t*> opts; int def; };
static const FieldDef g_fd[F_COUNT] = {
    { L"输出格式", 110, false, { L"MP4", L"MKV", L"MOV", L"WEBM", L"AVI", L"FLV", L"TS" }, 0 },
    { L"视频编码", 190, false, { L"H.264（兼容性最好）", L"H.265 / HEVC（体积更小）", L"AV1（最新、最小）", L"不重编码（最快，只换封装）" }, 0 },
    { L"编码加速", 160, false, { L"自动（优先显卡）", L"仅 CPU", L"NVIDIA NVENC", L"Intel QSV", L"AMD AMF" }, 0 },
    { L"画质", 130, false, { L"近无损", L"高", L"标准（推荐）", L"小体积", L"极小" }, 2 },
    { L"分辨率", 130, false, { L"保持原始", L"4K (2160p)", L"2K (1440p)", L"1080p", L"720p", L"480p", L"360p" }, 0 },
    { L"帧率", 90, false, { L"原始", L"60", L"30", L"25", L"24" }, 0 },
    { L"声音", 150, false, { L"AAC 192k", L"AAC 128k", L"AAC 320k", L"复制原音轨", L"去除声音" }, 0 },
    { L"输出格式", 120, false, { L"MP3", L"AAC (M4A)", L"FLAC 无损", L"WAV 无损", L"OGG", L"OPUS", L"WMA" }, 0 },
    { L"码率", 100, false, { L"128 kbps", L"192 kbps", L"256 kbps", L"320 kbps" }, 3 },
    { L"采样率", 110, false, { L"原始", L"44100 Hz", L"48000 Hz" }, 0 },
    { L"声道", 100, false, { L"原始", L"立体声", L"单声道" }, 0 },
    { L"输出格式", 110, false, { L"JPG", L"PNG", L"WEBP", L"AVIF", L"BMP", L"TIFF", L"ICO 图标", L"GIF" }, 0 },
    { L"质量", 120, false, { L"高 (95)", L"标准 (85)", L"小体积 (70)", L"极小 (50)" }, 1 },
    { L"尺寸", 140, false, { L"保持原始", L"最长边 3840", L"最长边 2560", L"最长边 1920", L"最长边 1280", L"最长边 800", L"缩小一半" }, 0 },
    { L"开始时间", 160, true, {}, 0 },
    { L"结束时间", 160, true, {}, 0 },
    { L"剪切方式", 200, false, { L"快速（不重编码）", L"精确（重编码）" }, 0 },
    { L"合并方式", 230, false, { L"自动（能直接拼接就不重编码）", L"统一重编码（兼容性最好）" }, 0 },
    { L"输出格式", 170, false, { L"原始音轨（不重编码）", L"MP3", L"AAC (M4A)", L"FLAC", L"WAV" }, 0 },
    { L"帧率", 90, false, { L"10", L"12", L"15", L"20", L"25" }, 2 },
    { L"宽度", 110, false, { L"320", L"480", L"640", L"800", L"原始宽度" }, 1 },
};
static const std::vector<int> g_tabFields[OP_COUNT] = {
    { F_VFMT, F_VCODEC, F_ENC, F_VQ, F_RES, F_FPS, F_VAUDIO },
    { F_AFMT, F_ABR, F_ASR, F_ACH },
    { F_IFMT, F_IQ, F_ISIZE },
    { F_START, F_END, F_CUTMODE, F_ENC, F_VQ },
    { F_MERGEMODE, F_ENC, F_VQ },
    { F_EXFMT, F_ABR },
    { F_START, F_END, F_GIFFPS, F_GIFW },
};
static const wchar_t* kVExt[] = { L"mp4", L"mkv", L"mov", L"webm", L"avi", L"flv", L"ts" };
static const wchar_t* kAExt[] = { L"mp3", L"m4a", L"flac", L"wav", L"ogg", L"opus", L"wma" };
static const wchar_t* kIExt[] = { L"jpg", L"png", L"webp", L"avif", L"bmp", L"tif", L"ico", L"gif" };
static const int kAbr[] = { 128, 192, 256, 320 };

static const wchar_t* kVideoExts = L"mp4 mkv mov avi wmv flv webm m4v ts mts m2ts mpg mpeg 3gp vob ogv rm rmvb f4v asf divx";
static const wchar_t* kAudioExts = L"mp3 aac m4a flac wav ogg opus wma ape alac aiff aif amr ac3 dts mka wv";
static const wchar_t* kImageExts = L"jpg jpeg png webp bmp gif tif tiff avif ico tga heic heif jfif jxl";
static bool ExtIn(const wstring& ext, const wchar_t* list) {
    if (ext.empty()) return false; wstring l = wstring(L" ") + list + L" "; return l.find(L" " + ext + L" ") != wstring::npos;
}
static bool IsMediaExt(const wstring& e) { return ExtIn(e, kVideoExts) || ExtIn(e, kAudioExts) || ExtIn(e, kImageExts); }

struct Opts { int op = 0; int v[F_COUNT] = {}; double start = -1, end = -1; wstring outDir; bool srcDir = true; int par = 0; };

// ───────────────────────── 全局 UI ─────────────────────────
static HINSTANCE g_hInst;
static HWND g_hWnd, g_hTab, g_hList, g_hStatus, g_hDesc, g_hHint;
static HWND g_btnAdd, g_btnAddDir, g_btnRemove, g_btnClear, g_btnUp, g_btnDown;
static HWND g_lblOut, g_editOut, g_btnBrowse, g_chkSrc, g_btnOpenOut, g_lblPar, g_cbPar, g_btnStart, g_btnStop;
struct FieldUI { HWND lbl = nullptr, ctl = nullptr; };
static FieldUI g_f[F_COUNT];
static HFONT g_font;
static UINT g_dpi = 96;
static int g_op = OP_VIDEO;
static wstring g_ffmpeg, g_ffprobe, g_iniPath, g_ffver;
static HANDLE g_job;
static ITaskbarList3* g_taskbar;

enum {
    ID_TAB = 100, ID_LIST, ID_ADD, ID_ADDDIR, ID_REMOVE, ID_CLEAR, ID_UP, ID_DOWN,
    ID_EDITOUT, ID_BROWSE, ID_CHKSRC, ID_OPENOUT, ID_PAR, ID_START, ID_STOP,
    ID_FIELD0 = 300,
    ID_M_OPEN = 500, ID_M_SHOW, ID_M_SRC, ID_M_ERR, ID_M_RESET, ID_M_REMOVE,
};
enum { COL_NAME, COL_INFO, COL_SIZE, COL_DUR, COL_ST, COL_PROG, COL_OUT, COL_COUNT };
static const wchar_t* kColNames[COL_COUNT] = { L"文件名", L"信息", L"大小", L"时长", L"状态", L"进度", L"输出 / 说明" };
static const int kColW[COL_COUNT] = { 260, 180, 80, 70, 70, 130, 200 };

#define WM_APP_ALLDONE   (WM_APP + 1)
#define WM_APP_HWINFO    (WM_APP + 2)
#define WM_APP_REFRESH   (WM_APP + 3)
#define TIMER_PROGRESS   1

static int S(int x) { return MulDiv(x, (int)g_dpi, 96); }

// ───────────────────────── 子进程 ─────────────────────────
static std::atomic<bool> g_stop{ false };
static std::mutex g_procMx;
static std::set<HANDLE> g_procs;

static DWORD RunProc(const wstring& exe, const wstring& args, const std::function<void(const string&)>& onLine) {
    SECURITY_ATTRIBUTES sa{ sizeof(sa), nullptr, TRUE };
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 1 << 16)) return 0xFFFFFFFF;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    // 只让子进程继承本管道的写端，避免多线程并发启动时句柄串进别的子进程
    SIZE_T sz = 0; InitializeProcThreadAttributeList(nullptr, 1, 0, &sz);
    std::vector<char> ab(sz); auto al = (LPPROC_THREAD_ATTRIBUTE_LIST)ab.data();
    InitializeProcThreadAttributeList(al, 1, 0, &sz);
    HANDLE inh[1] = { wr };
    UpdateProcThreadAttribute(al, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inh, sizeof(inh), nullptr, nullptr);
    STARTUPINFOEXW si{}; si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES; si.StartupInfo.hStdOutput = wr; si.StartupInfo.hStdError = wr;
    si.lpAttributeList = al;
    wstring cmd = Q(exe) + L" " + args; std::vector<wchar_t> cb(cmd.begin(), cmd.end()); cb.push_back(0);
    PROCESS_INFORMATION pi{};
    BOOL ok = CreateProcessW(exe.c_str(), cb.data(), nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT | CREATE_SUSPENDED, nullptr, nullptr, &si.StartupInfo, &pi);
    DeleteProcThreadAttributeList(al);
    CloseHandle(wr);
    if (!ok) { CloseHandle(rd); return 0xFFFFFFFE; }
    if (g_job) AssignProcessToJobObject(g_job, pi.hProcess);
    { std::lock_guard<std::mutex> l(g_procMx); g_procs.insert(pi.hProcess); if (g_stop) TerminateProcess(pi.hProcess, 1); }
    ResumeThread(pi.hThread); CloseHandle(pi.hThread);
    string acc; char buf[8192]; DWORD n = 0;
    while (ReadFile(rd, buf, sizeof(buf), &n, nullptr) && n) {
        for (DWORD i = 0; i < n; ++i) {
            char c = buf[i];
            if (c == '\n' || c == '\r') { if (!acc.empty()) { if (onLine) onLine(acc); acc.clear(); } }
            else acc += c;
        }
    }
    if (!acc.empty() && onLine) onLine(acc);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1; GetExitCodeProcess(pi.hProcess, &code);
    { std::lock_guard<std::mutex> l(g_procMx); g_procs.erase(pi.hProcess); }
    CloseHandle(pi.hProcess); CloseHandle(rd);
    return code;
}
static void KillAllProcs() {
    std::lock_guard<std::mutex> l(g_procMx);
    for (HANDLE h : g_procs) TerminateProcess(h, 1);
}

// ───────────────────────── 探测文件信息 ─────────────────────────
static void Probe(const ItemP& it) {
    struct Strm { wstring type, codec; int w = 0, h = 0; bool pic = false; };
    std::map<int, Strm> ss; double dur = -1;
    DWORD code = RunProc(g_ffprobe,
        L"-v error -show_entries format=duration:stream=codec_type,codec_name,width,height:stream_disposition=attached_pic -of flat " + Q(it->path),
        [&](const string& line) {
            size_t eq = line.find('='); if (eq == string::npos) return;
            string k = line.substr(0, eq), v = line.substr(eq + 1);
            if (v.size() >= 2 && v.front() == '"' && v.back() == '"') v = v.substr(1, v.size() - 2);
            if (k == "format.duration") { dur = atof(v.c_str()); if (dur <= 0) dur = -1; return; }
            if (k.rfind("streams.stream.", 0) == 0) {
                size_t p = 15; int idx = atoi(k.c_str() + p); size_t d = k.find('.', p); if (d == string::npos) return;
                string f = k.substr(d + 1); Strm& s = ss[idx];
                if (f == "codec_type") s.type = Utf8ToW(v);
                else if (f == "codec_name") s.codec = Utf8ToW(v);
                else if (f == "width") s.w = atoi(v.c_str());
                else if (f == "height") s.h = atoi(v.c_str());
                else if (f == "disposition.attached_pic") s.pic = atoi(v.c_str()) != 0;
            }
        });
    std::lock_guard<std::mutex> l(g_mx);
    if (code != 0 && ss.empty()) { it->probed = true; return; }
    it->dur = dur; it->hasVideo = it->hasAudio = false;
    for (auto& [i, s] : ss) {
        if (s.type == L"video" && !s.pic && !it->hasVideo) { it->hasVideo = true; it->vcodec = s.codec; it->w = s.w; it->h = s.h; }
        else if (s.type == L"audio" && !it->hasAudio) { it->hasAudio = true; it->acodec = s.codec; }
    }
    if (!it->hasVideo) for (auto& [i, s] : ss) if (s.type == L"video") { it->w = s.w; it->h = s.h; it->vcodec = s.codec; break; }
    it->probed = true;
}

static std::mutex g_probeMx; static std::deque<ItemP> g_probeQ; static int g_probeThreads = 0;
static void ProbeWorker() {
    for (;;) {
        ItemP it;
        { std::lock_guard<std::mutex> l(g_probeMx); if (g_probeQ.empty()) { --g_probeThreads; return; } it = g_probeQ.front(); g_probeQ.pop_front(); }
        bool need; { std::lock_guard<std::mutex> l(g_mx); need = !it->probed; }
        if (need) { Probe(it); PostMessageW(g_hWnd, WM_APP_REFRESH, 0, 0); }
    }
}
static void QueueProbe(const std::vector<ItemP>& v) {
    std::lock_guard<std::mutex> l(g_probeMx);
    for (auto& i : v) g_probeQ.push_back(i);
    while (g_probeThreads < 4 && !g_probeQ.empty()) { ++g_probeThreads; std::thread(ProbeWorker).detach(); }
}

// ───────────────────────── 显卡编码器检测 ─────────────────────────
enum { VC_H264, VC_HEVC, VC_AV1, VC_COPY, VC_VP9 };
static std::atomic<int> g_hw[3][3];          // [厂商 nv/qsv/amf][h264/hevc/av1]
static std::atomic<bool> g_hwReady{ false };
static const wchar_t* kHwEnc[3][3] = {
    { L"h264_nvenc", L"hevc_nvenc", L"av1_nvenc" },
    { L"h264_qsv", L"hevc_qsv", L"av1_qsv" },
    { L"h264_amf", L"hevc_amf", L"av1_amf" },
};
static void DetectHw() {
    string enc;
    RunProc(g_ffmpeg, L"-hide_banner -encoders", [&](const string& l) { enc += l + "\n"; });
    RunProc(g_ffmpeg, L"-hide_banner -version", [&](const string& l) {
        if (g_ffver.empty() && l.rfind("ffmpeg version ", 0) == 0) {
            string v = l.substr(15); size_t sp = v.find_first_of(" -"); g_ffver = Utf8ToW(v.substr(0, sp));
        }
    });
    std::vector<std::thread> th;
    for (int v = 0; v < 3; ++v) for (int c = 0; c < 3; ++c) {
        g_hw[v][c] = 0;
        if (enc.find(WToUtf8(kHwEnc[v][c])) == string::npos) continue;
        th.emplace_back([v, c] {
            DWORD r = RunProc(g_ffmpeg, Fmt(L"-hide_banner -nostdin -loglevel error -f lavfi -i color=black:s=320x240:r=30 -frames:v 5 -pix_fmt %ls -c:v %ls -f null -",
                v == 1 ? L"nv12" : L"yuv420p", kHwEnc[v][c]), nullptr);
            g_hw[v][c] = (r == 0) ? 1 : 0;
        });
    }
    for (auto& t : th) t.join();
    g_hwReady = true;
    PostMessageW(g_hWnd, WM_APP_HWINFO, 0, 0);
}
// 编码器尝试顺序：返回厂商列表（-1 = CPU）
static std::vector<int> EncChain(int vc, int req) {
    std::vector<int> r;
    if (vc == VC_VP9) return { -1 };
    int c = vc == VC_HEVC ? 1 : vc == VC_AV1 ? 2 : 0;
    if (req == 0) { for (int v = 0; v < 3; ++v) if (g_hw[v][c]) { r.push_back(v); break; } }
    else if (req >= 2) { if (g_hw[req - 2][c]) r.push_back(req - 2); }
    r.push_back(-1);
    return r;
}

// ───────────────────────── 构建 FFmpeg 参数 ─────────────────────────
static const wchar_t* kCommon = L"-hide_banner -nostdin -y -loglevel error -progress pipe:1 -nostats ";
static const int kCrf264[5] = { 16, 20, 23, 27, 31 }, kCrf265[5] = { 18, 22, 26, 30, 34 }, kCrfAv1[5] = { 22, 28, 34, 40, 46 },
                 kCrfVp9[5] = { 20, 28, 33, 38, 44 }, kCq[5] = { 18, 22, 25, 29, 33 }, kQsv[5] = { 16, 20, 23, 27, 31 };

static wstring EncArgs(int vc, int vendor, int q, const wstring& ext) {
    wstring a;
    if (vendor < 0) {
        switch (vc) {
        case VC_HEVC: a = Fmt(L"-c:v libx265 -preset fast -crf %d -pix_fmt yuv420p -x265-params log-level=error ", kCrf265[q]); break;
        case VC_AV1:  a = Fmt(L"-c:v libaom-av1 -cpu-used 6 -row-mt 1 -tiles 2x2 -crf %d -b:v 0 -pix_fmt yuv420p ", kCrfAv1[q]); break;
        case VC_VP9:  a = Fmt(L"-c:v libvpx-vp9 -deadline good -cpu-used 4 -row-mt 1 -crf %d -b:v 0 -pix_fmt yuv420p ", kCrfVp9[q]); break;
        default:      a = Fmt(L"-c:v libx264 -preset faster -crf %d -pix_fmt yuv420p ", kCrf264[q]); break;
        }
    } else {
        int c = vc == VC_HEVC ? 1 : vc == VC_AV1 ? 2 : 0;
        if (vendor == 0) a = Fmt(L"-c:v %ls -preset p4 -rc vbr -cq %d -b:v 0 -pix_fmt yuv420p ", kHwEnc[0][c], kCq[q]);
        else if (vendor == 1) a = Fmt(L"-c:v %ls -preset faster -global_quality %d -pix_fmt nv12 ", kHwEnc[1][c], kQsv[q]);
        else a = Fmt(L"-c:v %ls -quality speed -rc cqp -qp_i %d -qp_p %d -pix_fmt nv12 ", kHwEnc[2][c], kCrf264[q], kCrf264[q] + 2);
    }
    if (vc == VC_HEVC && (ext == L"mp4" || ext == L"mov")) a += L"-tag:v hvc1 ";
    return a;
}
static wstring AudioEnc(const wstring& ext, int kbps) {
    if (ext == L"webm") return Fmt(L"-c:a libopus -b:a %dk ", kbps);
    if (ext == L"avi") return Fmt(L"-c:a libmp3lame -b:a %dk ", std::min(kbps, 320));
    return Fmt(L"-c:a aac -b:a %dk ", kbps);
}
static wstring Muxer(const wstring& ext) {
    return (ext == L"mp4" || ext == L"mov" || ext == L"m4a") ? L"-movflags +faststart " : L"";
}
// 等比缩放到短边不超过 sh，保证宽高为偶数
static wstring ScaleShort(int sh) {
    return Fmt(L"scale='if(gte(iw,ih),-2,trunc(min(%d,iw)/2)*2)':'if(gte(iw,ih),trunc(min(%d,ih)/2)*2,-2)'", sh, sh);
}
static wstring SeekArgs(const Opts& o) {
    wstring a;
    if (o.start > 0) a += L"-ss " + Secs(o.start) + L" ";
    if (o.end > 0) a += L"-to " + Secs(o.end) + L" ";
    return a;
}
static wstring VideoFilters(const Item& it, int res, int fps) {
    static const int kRes[] = { 0, 2160, 1440, 1080, 720, 480, 360 };
    static const int kFps[] = { 0, 60, 30, 25, 24 };
    std::vector<wstring> f;
    if (kRes[res]) f.push_back(ScaleShort(kRes[res]));
    else if ((it.w & 1) || (it.h & 1)) f.push_back(L"scale=trunc(iw/2)*2:trunc(ih/2)*2");
    if (kFps[fps]) f.push_back(Fmt(L"fps=%d", kFps[fps]));
    if (f.empty()) return L"";
    wstring s = L"-vf \""; for (size_t i = 0; i < f.size(); ++i) { if (i) s += L","; s += f[i]; } return s + L"\" ";
}
static bool AudioCopyOk(const wstring& ext, const wstring& ac) {
    if (ext == L"mp4" || ext == L"mov") return ac == L"aac" || ac == L"mp3" || ac == L"ac3" || ac == L"eac3" || ac == L"alac" || ac == L"opus" || ac == L"flac";
    if (ext == L"webm") return ac == L"opus" || ac == L"vorbis";
    if (ext == L"avi") return ac == L"mp3" || ac == L"ac3" || ac == L"pcm_s16le";
    if (ext == L"flv") return ac == L"aac" || ac == L"mp3";
    if (ext == L"ts") return ac == L"aac" || ac == L"mp3" || ac == L"ac3" || ac == L"eac3" || ac == L"opus";
    return true;
}
static wstring ExtractExtFor(const wstring& ac) {
    if (ac == L"aac" || ac == L"alac") return L"m4a";
    if (ac == L"mp3") return L"mp3";
    if (ac == L"opus") return L"opus";
    if (ac == L"vorbis") return L"ogg";
    if (ac == L"flac") return L"flac";
    if (ac == L"ac3") return L"ac3";
    if (ac == L"eac3") return L"eac3";
    if (ac == L"wmav2" || ac == L"wmav1") return L"wma";
    if (ac.rfind(L"pcm_", 0) == 0) return L"wav";
    return L"mka";
}
static wstring AudioCodecArgs(int fmt, int kbps) {   // fmt 对应 kAExt
    switch (fmt) {
    case 0: return Fmt(L"-c:a libmp3lame -b:a %dk ", kbps);
    case 1: return Fmt(L"-c:a aac -b:a %dk ", kbps);
    case 2: return L"-c:a flac ";
    case 3: return L"-c:a pcm_s16le ";
    case 4: return Fmt(L"-c:a libvorbis -q:a %d ", kbps >= 320 ? 9 : kbps >= 256 ? 8 : kbps >= 192 ? 6 : 4);   // vorbis 用质量等级更稳
    case 5: return Fmt(L"-c:a libopus -b:a %dk ", std::min(kbps, 256));
    default: return Fmt(L"-c:a wmav2 -b:a %dk ", std::min(kbps, 256));
    }
}

struct Plan { wstring ext, suffix; double dur = -1; std::vector<wstring> attempts; wstring err; };

// 为单个文件生成输出扩展名和若干次尝试的参数（前面失败时自动退到更保守的方案）
static Plan BuildPlan(const Item& it, const Opts& o, const wstring& outPh) {
    Plan p; const int* v = o.v; wstring in = L"-i " + Q(it.path) + L" ";
    switch (o.op) {
    case OP_VIDEO: {
        p.ext = kVExt[v[F_VFMT]]; p.dur = it.dur;
        int vc = v[F_VCODEC];
        if (p.ext == L"webm" && (vc == VC_H264 || vc == VC_HEVC)) vc = VC_VP9;
        int ab = v[F_VAUDIO]; wstring aud;
        if (ab <= 2) { static const int k[] = { 192, 128, 320 }; aud = AudioEnc(p.ext, k[ab]); }
        else if (ab == 3) aud = AudioCopyOk(p.ext, it.acodec) ? L"-c:a copy " : AudioEnc(p.ext, 192);
        else aud = L"-an ";
        wstring tail = L"-sn -dn " + Muxer(p.ext) + outPh;
        if (vc == VC_COPY) {
            wstring tag = (it.vcodec == L"hevc" && (p.ext == L"mp4" || p.ext == L"mov")) ? L"-tag:v hvc1 " : L"";
            p.attempts.push_back(kCommon + in + L"-c:v copy " + tag + aud + tail);
            vc = p.ext == L"webm" ? VC_VP9 : VC_H264;   // 封装不支持原编码时退回重编码
        }
        wstring vf = VideoFilters(it, v[F_RES], v[F_FPS]);
        for (int vend : EncChain(vc, v[F_ENC])) {
            wstring enc = EncArgs(vc, vend, v[F_VQ], p.ext);
            if (vend >= 0) p.attempts.push_back(kCommon + wstring(L"-hwaccel auto ") + in + vf + enc + aud + tail);
            p.attempts.push_back(kCommon + in + vf + enc + aud + tail);
        }
        if (ab == 3) p.attempts.push_back(kCommon + in + vf + EncArgs(vc == VC_VP9 ? VC_VP9 : VC_H264, -1, v[F_VQ], p.ext) + AudioEnc(p.ext, 192) + tail);
        break;
    }
    case OP_AUDIO: {
        p.ext = kAExt[v[F_AFMT]]; p.dur = it.dur;
        wstring a;
        if (v[F_ASR] == 1) a += L"-ar 44100 "; else if (v[F_ASR] == 2) a += L"-ar 48000 ";
        if (v[F_ACH] == 1) a += L"-ac 2 "; else if (v[F_ACH] == 2) a += L"-ac 1 ";
        if (!it.hasAudio && it.probed) { p.err = L"文件里没有音轨"; break; }
        p.attempts.push_back(kCommon + in + L"-map 0:a:0 -vn -sn -dn " + a + AudioCodecArgs(v[F_AFMT], kAbr[v[F_ABR]]) + L"-map_metadata 0 " + Muxer(p.ext) + outPh);
        break;
    }
    case OP_EXTRACT: {
        if (!it.hasAudio && it.probed) { p.err = L"文件里没有音轨"; break; }
        p.dur = it.dur; int f = v[F_EXFMT]; wstring base = kCommon + in + L"-map 0:a:0 -vn -sn -dn ";
        if (f == 0) {
            p.ext = ExtractExtFor(it.acodec);
            p.attempts.push_back(base + L"-c:a copy " + Muxer(p.ext) + outPh);
            p.attempts.push_back(base + L"-c:a flac " + outPh);   // 兜底：无损重编码（扩展名仍沿用，见下方修正）
        } else {
            static const int map[] = { 0, 0, 1, 2, 3 };
            p.ext = kAExt[map[f]];
            p.attempts.push_back(base + AudioCodecArgs(map[f], kAbr[v[F_ABR]]) + Muxer(p.ext) + outPh);
        }
        break;
    }
    case OP_IMAGE: {
        int f = v[F_IFMT]; p.ext = kIExt[f];
        static const int kLong[] = { 0, 3840, 2560, 1920, 1280, 800 };
        std::vector<wstring> chain;
        int sz = v[F_ISIZE];
        if (f == 6) chain.push_back(L"scale=256:256:force_original_aspect_ratio=decrease");
        else if (sz >= 1 && sz <= 5) chain.push_back(Fmt(L"scale='if(gte(iw,ih),min(%d,iw),-1)':'if(gte(iw,ih),-1,min(%d,ih))'", kLong[sz], kLong[sz]));
        else if (sz == 6) chain.push_back(L"scale=trunc(iw/2):trunc(ih/2)");
        bool flatten = (f == 0 || f == 3 || f == 4);   // 不支持透明的格式：铺白底
        wstring vf;
        for (size_t i = 0; i < chain.size(); ++i) { if (i) vf += L","; vf += chain[i]; }
        if (flatten) {
            if (!vf.empty()) vf += L",";
            // 先锁定 rgba，否则前面有缩放时格式协商会把透明通道丢掉
            vf += L"format=rgba,split[a][b];[a]format=rgb24,drawbox=c=white:t=fill[bg];[bg][b]overlay=format=auto";
        }
        if (f == 7) { if (!vf.empty()) vf += L","; vf += L"split[a][b];[a]palettegen=reserve_transparent=1[p];[b][p]paletteuse"; }
        static const int kJpgQ[] = { 2, 4, 7, 12 }, kWebpQ[] = { 95, 85, 70, 50 }, kAvifQ[] = { 18, 28, 36, 45 };
        int q = v[F_IQ]; wstring c;
        switch (f) {
        case 0: c = Fmt(L"-c:v mjpeg -q:v %d -pix_fmt yuvj420p ", kJpgQ[q]); break;
        case 1: c = L"-c:v png "; break;
        case 2: c = Fmt(L"-c:v libwebp -quality %d ", kWebpQ[q]); break;
        case 3: c = Fmt(L"-c:v libaom-av1 -still-picture 1 -cpu-used 6 -row-mt 1 -crf %d -pix_fmt yuv420p ", kAvifQ[q]); break;
        case 4: c = L"-c:v bmp -pix_fmt bgr24 "; break;
        case 5: c = L"-c:v tiff -compression_algo lzw "; break;
        case 6: c = L"-c:v png -pix_fmt rgba "; break;
        default: c = L"-c:v gif "; break;
        }
        wstring pin = (it.path.find(L'%') != wstring::npos && ExtIn(ExtOf(it.path), kImageExts)) ? L"-pattern_type none " : L"";
        // jpg/png/bmp/tif 走 image2 封装，需要 -update 1 才能写单个文件；GIF 保留动画
        wstring frames = f == 7 ? L"" : (f == 0 || f == 1 || f == 4 || f == 5) ? L"-frames:v 1 -update 1 " : L"-frames:v 1 ";
        p.attempts.push_back(kCommon + pin + in + L"-an " + (vf.empty() ? L"" : L"-vf \"" + vf + L"\" ") + c + frames + outPh);
        break;
    }
    case OP_CUT: {
        double st = std::max(0.0, o.start), en = o.end > 0 ? o.end : it.dur;
        p.dur = en > st ? en - st : -1;
        if (it.dur > 0 && st >= it.dur) { p.err = L"开始时间超过了视频长度"; break; }
        wstring src = ExtOf(it.path);
        bool known = ExtIn(src, L"mp4 mkv mov webm avi flv ts m4v mpg mpeg mp3 m4a flac wav aac ogg opus m2ts mts 3gp");
        p.suffix = L"_剪切";
        wstring seek = SeekArgs(o);
        if (v[F_CUTMODE] == 0 || !it.hasVideo) {
            p.ext = known ? src : L"mkv";
            p.attempts.push_back(kCommon + seek + in + L"-map 0:v? -map 0:a? -c copy -avoid_negative_ts make_zero " + Muxer(p.ext) + outPh);
        } else {
            p.ext = L"mp4";
            wstring vf = VideoFilters(it, 0, 0);
            for (int vend : EncChain(VC_H264, v[F_ENC])) {
                wstring enc = EncArgs(VC_H264, vend, v[F_VQ], p.ext);
                p.attempts.push_back(kCommon + seek + in + vf + enc + L"-c:a aac -b:a 192k -sn -dn " + Muxer(p.ext) + outPh);
            }
        }
        break;
    }
    case OP_GIF: {
        static const int kGf[] = { 10, 12, 15, 20, 25 }, kGw[] = { 320, 480, 640, 800, 0 };
        double st = std::max(0.0, o.start), en = o.end > 0 ? o.end : it.dur; p.dur = en > st ? en - st : -1;
        p.ext = L"gif";
        wstring sc = kGw[v[F_GIFW]] ? Fmt(L",scale='min(%d,iw)':-1:flags=lanczos", kGw[v[F_GIFW]]) : L"";
        p.attempts.push_back(kCommon + SeekArgs(o) + in + L"-an -sn -vf \"" + Fmt(L"fps=%d", kGf[v[F_GIFFPS]]) + sc +
            L",split[a][b];[a]palettegen=stats_mode=diff[p];[b][p]paletteuse=dither=bayer:bayer_scale=4\" -loop 0 " + outPh);
        break;
    }
    }
    return p;
}

// ───────────────────────── 任务调度 ─────────────────────────
static std::vector<ItemP> g_queue;
static std::atomic<size_t> g_next{ 0 };
static std::atomic<int> g_alive{ 0 };
static std::vector<std::thread> g_workers;
static bool g_running = false;
static Opts g_runOpts;
static ULONGLONG g_runStart = 0;
static std::mutex g_outMx; static std::set<wstring> g_reserved;

static wstring ReserveOut(const wstring& dir, const wstring& base, const wstring& ext, const wstring& input) {
    std::lock_guard<std::mutex> l(g_outMx);
    wstring li = Lower(input);
    for (int n = 0; n < 100000; ++n) {
        wstring full = dir + L"\\" + base + (n ? Fmt(L" (%d)", n) : L"") + L"." + ext;
        wstring lf = Lower(full);
        if (lf == li || g_reserved.count(lf) || FileExists(full)) continue;
        g_reserved.insert(lf); return full;
    }
    return dir + L"\\" + base + L"_out." + ext;
}
static bool IsProgKey(const string& l) {
    static const char* keys[] = { "frame=", "fps=", "stream_", "bitrate=", "total_size=", "out_time", "dup_frames=", "drop_frames=", "speed=", "progress=" };
    for (auto k : keys) if (l.rfind(k, 0) == 0) return true;
    return false;
}
static wstring CleanErr(const std::vector<string>& lines) {
    wstring e;
    for (auto& l : lines) { if (!e.empty()) e += L" | "; e += Utf8ToW(l); }
    if (e.size() > 300) e = e.substr(0, 300) + L"…";
    return e.empty() ? L"转换失败" : e;
}

// 执行一组尝试参数，progress 回调写入 items
static bool RunAttempts(const std::vector<wstring>& attempts, const wstring& out, double dur,
                        const std::vector<ItemP>& targets, wstring& errOut) {
    for (auto& a : attempts) {
        if (g_stop) break;
        std::vector<string> errs;
        DWORD code = RunProc(g_ffmpeg, a, [&](const string& l) {
            if (l.rfind("out_time_us=", 0) == 0) {
                double t = atof(l.c_str() + 12) / 1e6;
                if (dur > 0 && t >= 0) { std::lock_guard<std::mutex> g(g_mx); for (auto& it : targets) it->prog = std::min(0.999, t / dur); }
            } else if (l.rfind("speed=", 0) == 0) {
                string s = l.substr(6); if (s.find("N/A") == string::npos) { std::lock_guard<std::mutex> g(g_mx); for (auto& it : targets) it->speed = Utf8ToW(s); }
            } else if (!IsProgKey(l)) {
                errs.push_back(l); if (errs.size() > 3) errs.erase(errs.begin());
            }
        });
        if (code == 0 && FileSize(out) > 0) return true;
        DeleteFileW(out.c_str());
        errOut = CleanErr(errs);
        if (g_stop) break;
    }
    return false;
}

static void RunItem(const ItemP& it, const Opts& o) {
    { std::lock_guard<std::mutex> l(g_mx); it->st = St::Running; it->prog = 0; it->err.clear(); it->speed.clear(); it->outSize = 0; it->out.clear(); }
    bool probed; { std::lock_guard<std::mutex> l(g_mx); probed = it->probed; }
    if (!probed && o.op != OP_IMAGE) Probe(it);
    Item snap; { std::lock_guard<std::mutex> l(g_mx); snap = *it; }
    wstring dir = o.srcDir ? DirOf(snap.path) : o.outDir;
    if (!DirExists(dir)) SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
    Plan p = BuildPlan(snap, o, L"{OUT}");
    if (!p.err.empty() || p.attempts.empty()) {
        std::lock_guard<std::mutex> l(g_mx); it->st = St::Failed; it->err = p.err.empty() ? L"无法处理" : p.err; return;
    }
    wstring out = ReserveOut(dir, StemOf(snap.path) + p.suffix, p.ext, snap.path);
    for (auto& a : p.attempts) { size_t k = a.rfind(L"{OUT}"); if (k != wstring::npos) a.replace(k, 5, Q(out)); }
    // 原始音轨兜底方案改用 .flac 扩展名
    if (o.op == OP_EXTRACT && p.attempts.size() == 2) {
        wstring out2 = ReserveOut(dir, StemOf(snap.path), L"flac", snap.path);
        size_t k = p.attempts[1].rfind(Q(out)); if (k != wstring::npos) p.attempts[1].replace(k, out.size() + 2, Q(out2));
        wstring err;
        bool ok = RunAttempts({ p.attempts[0] }, out, p.dur, { it }, err);
        if (!ok && !g_stop) { ok = RunAttempts({ p.attempts[1] }, out2, p.dur, { it }, err); if (ok) out = out2; }
        std::lock_guard<std::mutex> l(g_mx);
        if (ok) { it->st = St::Done; it->prog = 1; it->out = out; it->outSize = FileSize(out); }
        else { it->st = g_stop ? St::Canceled : St::Failed; it->err = g_stop ? L"" : err; }
        return;
    }
    wstring err;
    bool ok = RunAttempts(p.attempts, out, p.dur, { it }, err);
    std::lock_guard<std::mutex> l(g_mx);
    if (ok) { it->st = St::Done; it->prog = 1; it->out = out; it->outSize = FileSize(out); }
    else { it->st = g_stop ? St::Canceled : St::Failed; it->err = g_stop ? L"" : err; }
}

static void RunMerge(std::vector<ItemP> items, const Opts& o) {
    for (auto& it : items) { std::lock_guard<std::mutex> l(g_mx); it->st = St::Running; it->prog = 0; it->err.clear(); it->speed.clear(); }
    for (auto& it : items) { bool pr; { std::lock_guard<std::mutex> l(g_mx); pr = it->probed; } if (!pr) Probe(it); }
    std::vector<Item> s; for (auto& it : items) { std::lock_guard<std::mutex> l(g_mx); s.push_back(*it); }
    bool anyVideo = false, same = true; double total = 0;
    for (auto& x : s) { anyVideo |= x.hasVideo; total += std::max(0.0, x.dur); }
    for (auto& x : s) if (x.vcodec != s[0].vcodec || x.acodec != s[0].acodec || x.w != s[0].w || x.h != s[0].h || x.hasAudio != s[0].hasAudio || ExtOf(x.path) != ExtOf(s[0].path)) same = false;
    wstring dir = o.srcDir ? DirOf(s[0].path) : o.outDir;
    if (!DirExists(dir)) SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
    SYSTEMTIME t; GetLocalTime(&t);
    wstring base = Fmt(L"合并_%04d%02d%02d_%02d%02d%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    bool ok = false; wstring err, out, list;
    if (o.v[F_MERGEMODE] == 0 && same) {
        wstring ext = ExtOf(s[0].path);
        out = ReserveOut(dir, base, ext, L"");
        wchar_t tmp[MAX_PATH]; GetTempPathW(MAX_PATH, tmp);
        list = Fmt(L"%lsliteconvert_concat_%llu.txt", tmp, GetTickCount64());
        string body = "ffconcat version 1.0\n";
        for (auto& x : s) {
            string pth = WToUtf8(x.path), esc;
            for (char c : pth) { if (c == '\'') esc += "'\\''"; else esc += c; }
            body += "file '" + esc + "'\n";
        }
        HANDLE f = CreateFileW(list.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, nullptr);
        if (f != INVALID_HANDLE_VALUE) { DWORD w; WriteFile(f, body.data(), (DWORD)body.size(), &w, nullptr); CloseHandle(f); }
        ok = RunAttempts({ kCommon + wstring(L"-f concat -safe 0 -i ") + Q(list) + L" -map 0:v? -map 0:a? -c copy " + Muxer(ext) + Q(out) },
                         out, total, items, err);
        DeleteFileW(list.c_str());
    }
    if (!ok && !g_stop) {
        // 统一重编码：缩放并补黑边到第一段的分辨率，音频统一 48k 立体声，没声音的段补静音
        int W = 1920, H = 1080;
        for (auto& x : s) if (x.hasVideo && x.w > 0) { W = x.w & ~1; H = x.h & ~1; break; }
        wstring ext = anyVideo ? L"mp4" : L"m4a";
        out = ReserveOut(dir, base, ext, L"");
        wstring ins, fc, cat;
        for (size_t i = 0; i < s.size(); ++i) {
            ins += L"-i " + Q(s[i].path) + L" ";
            if (anyVideo) {
                if (s[i].hasVideo)
                    fc += Fmt(L"[%zu:v:0]scale=%d:%d:force_original_aspect_ratio=decrease,pad=%d:%d:(ow-iw)/2:(oh-ih)/2,setsar=1,fps=30,format=yuv420p[v%zu];", i, W, H, W, H, i);
                else
                    fc += Fmt(L"color=c=black:s=%dx%d:r=30:d=%.3f,format=yuv420p[v%zu];", W, H, std::max(0.1, s[i].dur), i);
            }
            if (s[i].hasAudio) fc += Fmt(L"[%zu:a:0]aresample=48000,aformat=sample_fmts=fltp:channel_layouts=stereo[a%zu];", i, i);
            else fc += Fmt(L"aevalsrc=0:c=stereo:s=48000:d=%.3f,aformat=sample_fmts=fltp[a%zu];", std::max(0.1, s[i].dur), i);
            cat += anyVideo ? Fmt(L"[v%zu][a%zu]", i, i) : Fmt(L"[a%zu]", i);
        }
        fc += cat + Fmt(L"concat=n=%zu:v=%d:a=1", s.size(), anyVideo ? 1 : 0) + (anyVideo ? L"[v][a]" : L"[a]");
        std::vector<wstring> att;
        if (anyVideo) {
            for (int vend : EncChain(VC_H264, o.v[F_ENC]))
                att.push_back(kCommon + ins + L"-filter_complex \"" + fc + L"\" -map \"[v]\" -map \"[a]\" " + EncArgs(VC_H264, vend, o.v[F_VQ], ext) + L"-c:a aac -b:a 192k " + Muxer(ext) + Q(out));
        } else {
            att.push_back(kCommon + ins + L"-filter_complex \"" + fc + L"\" -map \"[a]\" -c:a aac -b:a 256k " + Muxer(ext) + Q(out));
        }
        for (auto& it : items) { std::lock_guard<std::mutex> l(g_mx); it->prog = 0; }
        ok = RunAttempts(att, out, total, items, err);
    }
    std::lock_guard<std::mutex> l(g_mx);
    for (auto& it : items) {
        if (ok) { it->st = St::Done; it->prog = 1; it->out = out; it->outSize = FileSize(out); }
        else { it->st = g_stop ? St::Canceled : St::Failed; it->err = g_stop ? L"" : err; }
    }
}

static void WorkerMain(Opts o) {
    for (int i = 0; i < 200 && !g_hwReady; ++i) Sleep(50);   // 等显卡检测完成（最多 10 秒）
    if (o.op == OP_MERGE) { if (g_next.fetch_add(1) == 0) RunMerge(g_queue, o); }
    else {
        for (;;) {
            if (g_stop) break;
            size_t i = g_next.fetch_add(1);
            if (i >= g_queue.size()) break;
            RunItem(g_queue[i], o);
        }
    }
    if (g_alive.fetch_sub(1) == 1) PostMessageW(g_hWnd, WM_APP_ALLDONE, 0, 0);
}

static int AutoPar(const Opts& o) {
    int cores = (int)std::max(1u, std::thread::hardware_concurrency());
    auto hw = [&](int vc) { auto c = EncChain(vc, o.v[F_ENC]); return c.front() >= 0; };
    switch (o.op) {
    case OP_IMAGE: return std::min(cores, 16);
    case OP_AUDIO: return std::max(2, cores / 2);
    case OP_EXTRACT: return 4;
    case OP_GIF: return std::max(1, cores / 4);
    case OP_MERGE: return 1;
    case OP_CUT: return o.v[F_CUTMODE] == 0 ? 4 : (hw(VC_H264) ? 2 : 1);
    default: {
        int vc = o.v[F_VCODEC];
        if (vc == VC_COPY) return 4;
        if (kVExt[o.v[F_VFMT]] == wstring(L"webm")) return std::max(1, cores / 8);
        return hw(vc) ? 2 : std::max(1, cores / 12);
    }
    }
}

// ───────────────────────── UI 辅助 ─────────────────────────
static void SetFontAll() {
    EnumChildWindows(g_hWnd, [](HWND h, LPARAM) -> BOOL { SendMessageW(h, WM_SETFONT, (WPARAM)g_font, TRUE); return TRUE; }, 0);
}
static void MakeFont() {
    if (g_font) DeleteObject(g_font);
    g_font = CreateFontW(-MulDiv(9, (int)g_dpi, 72), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                         CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
}
static HWND MkCtl(const wchar_t* cls, const wchar_t* text, DWORD style, int id, DWORD ex = 0) {
    return CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, g_hWnd, (HMENU)(INT_PTR)id, g_hInst, nullptr);
}
static int GetCombo(HWND h) { int i = (int)SendMessageW(h, CB_GETCURSEL, 0, 0); return i < 0 ? 0 : i; }
static wstring GetText(HWND h) { int n = GetWindowTextLengthW(h); wstring s(n, 0); GetWindowTextW(h, s.data(), n + 1); return s; }

static void UpdateButtons() {
    bool any; { std::lock_guard<std::mutex> l(g_mx); any = !g_items.empty(); }
    EnableWindow(g_btnStart, !g_running && any && !g_ffmpeg.empty());
    EnableWindow(g_btnStop, g_running);
    EnableWindow(g_btnRemove, !g_running);
    EnableWindow(g_btnClear, !g_running);
    EnableWindow(g_btnUp, !g_running);
    EnableWindow(g_btnDown, !g_running);
    EnableWindow(g_hTab, !g_running);
    EnableWindow(g_editOut, !Button_GetCheck(g_chkSrc));
    EnableWindow(g_btnBrowse, !Button_GetCheck(g_chkSrc));
}
static wstring HwText() {
    if (!g_hwReady) return L"正在检测显卡编码器…";
    static const wchar_t* vn[3] = { L"NVIDIA", L"Intel", L"AMD" };
    wstring s;
    for (int v = 0; v < 3; ++v) {
        if (!(g_hw[v][0] || g_hw[v][1] || g_hw[v][2])) continue;
        if (!s.empty()) s += L"、"; s += vn[v];
        wstring c; if (g_hw[v][0]) c += L"H.264 "; if (g_hw[v][1]) c += L"H.265 "; if (g_hw[v][2]) c += L"AV1 ";
        s += L"（" + Trim(c) + L"）";
    }
    s = s.empty() ? L"未检测到可用的显卡编码器，使用 CPU" : L"显卡加速：" + s;
    if (!g_ffver.empty()) s += L"   ·   FFmpeg " + g_ffver;
    return s;
}
static void UpdateStatus() {
    wstring msg;
    size_t n, done = 0, fail = 0, run = 0; double sum = 0;
    {
        std::lock_guard<std::mutex> l(g_mx); n = g_items.size();
        if (g_running) {
            for (auto& it : g_queue) { sum += it->st == St::Done ? 1.0 : it->prog; if (it->st == St::Done) ++done; else if (it->st == St::Failed) ++fail, sum += 1 - it->prog; else if (it->st == St::Running) ++run; }
        }
    }
    if (g_running) {
        double pct = g_queue.empty() ? 0 : sum / g_queue.size();
        ULONGLONG el = (GetTickCount64() - g_runStart) / 1000;
        msg = Fmt(L"正在处理：完成 %zu / %zu，失败 %zu，进行中 %zu   总进度 %.0f%%   已用 %ls", done, g_queue.size(), fail, run, pct * 100, FmtDur((double)el).c_str());
        if (g_taskbar) g_taskbar->SetProgressValue(g_hWnd, (ULONGLONG)(pct * 1000), 1000);
    } else msg = n ? Fmt(L"共 %zu 个文件", n) : L"就绪";
    SendMessageW(g_hStatus, SB_SETTEXTW, 0, (LPARAM)msg.c_str());
}
static void RefreshList() {
    size_t n; { std::lock_guard<std::mutex> l(g_mx); n = g_items.size(); }
    ListView_SetItemCountEx(g_hList, (int)n, LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL);
    InvalidateRect(g_hList, nullptr, FALSE);
    UpdateStatus(); UpdateButtons();
}

// ───────────────────────── 布局 ─────────────────────────
static int g_comboH = 24;
static void Layout() {
    RECT rc; GetClientRect(g_hWnd, &rc); int cw = rc.right, ch = rc.bottom;
    SendMessageW(g_hStatus, WM_SIZE, 0, 0);
    RECT sr; GetWindowRect(g_hStatus, &sr); int sbH = sr.bottom - sr.top;
    int parts[2] = { cw * 55 / 100, -1 }; SendMessageW(g_hStatus, SB_SETPARTS, 2, (LPARAM)parts);
    int m = S(12), bh = S(28);
    HDWP dw = BeginDeferWindowPos(64);
    auto mv = [&](HWND h, int x, int y, int w, int hh) { dw = DeferWindowPos(dw, h, nullptr, x, y, w, hh, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS); };
    mv(g_hTab, m, S(8), cw - 2 * m, S(30));
    int y = S(46), x = m, bw = S(92);
    HWND tb[] = { g_btnAdd, g_btnAddDir, g_btnRemove, g_btnClear, g_btnUp, g_btnDown };
    int tw[] = { bw, bw + S(8), bw, bw, S(64), S(64) };
    for (int i = 0; i < 6; ++i) { mv(tb[i], x, y, tw[i], bh); x += tw[i] + S(6); }
    mv(g_hHint, x + S(8), y + S(5), std::max(10, cw - m - x - S(8)), S(20));

    // 底部一行
    int by = ch - sbH - m - bh;
    int rx = cw - m;
    rx -= S(72); mv(g_btnStop, rx, by, S(72), bh); rx -= S(8);
    rx -= S(116); mv(g_btnStart, rx, by, S(116), bh); rx -= S(16);
    rx -= S(76); mv(g_cbPar, rx, by + (bh - g_comboH) / 2, S(76), S(300)); rx -= S(4);
    rx -= S(58); mv(g_lblPar, rx, by + S(6), S(58), S(20)); rx -= S(14);
    rx -= S(70); mv(g_btnOpenOut, rx, by, S(70), bh); rx -= S(8);
    rx -= S(128); mv(g_chkSrc, rx, by + S(4), S(128), S(22)); rx -= S(8);
    mv(g_lblOut, m, by + S(6), S(58), S(20));
    int ex = m + S(60); int bwid = S(60);
    int ew = std::max(S(80), rx - bwid - S(6) - ex);
    mv(g_editOut, ex, by + (bh - g_comboH) / 2, ew, g_comboH);
    mv(g_btnBrowse, ex + ew + S(6), by, bwid, bh);

    // 设置区：从左到右排列，放不下就换行
    const auto& fl = g_tabFields[g_op];
    int areaW = cw - 2 * m, gap = S(16), rowH = S(50);
    int rows = 1, fx = 0;
    for (int f : fl) { int w = S(g_fd[f].width); if (fx > 0 && fx + w > areaW) { ++rows; fx = 0; } fx += w + gap; }
    int descH = S(40);
    int areaH = descH + rows * rowH;
    int top = by - S(12) - areaH;
    mv(g_hDesc, m, top, areaW, descH - S(4));
    fx = 0; int fy = top + descH;
    for (int f : fl) {
        int w = S(g_fd[f].width);
        if (fx > 0 && fx + w > areaW) { fx = 0; fy += rowH; }
        mv(g_f[f].lbl, m + fx, fy, w, S(18));
        mv(g_f[f].ctl, m + fx, fy + S(20), w, g_fd[f].edit ? g_comboH : S(300));
        fx += w + gap;
    }
    int ly = S(82);
    mv(g_hList, m, ly, cw - 2 * m, std::max(S(60), top - S(10) - ly));
    EndDeferWindowPos(dw);
    // 静态文字（尤其右对齐的提示）移动后只重绘新露出的部分会留下重影，这里整块重绘
    for (HWND s : { g_hHint, g_hDesc, g_lblOut, g_lblPar, g_chkSrc }) InvalidateRect(s, nullptr, TRUE);
    for (int f : fl) InvalidateRect(g_f[f].lbl, nullptr, TRUE);
}
static void ShowFields() {
    std::vector<bool> on(F_COUNT, false);
    for (int f : g_tabFields[g_op]) on[f] = true;
    for (int f = 0; f < F_COUNT; ++f) { ShowWindow(g_f[f].lbl, on[f] ? SW_SHOW : SW_HIDE); ShowWindow(g_f[f].ctl, on[f] ? SW_SHOW : SW_HIDE); }
    SetWindowTextW(g_hDesc, kOpDesc[g_op]);
    Layout();
    InvalidateRect(g_hWnd, nullptr, TRUE);
}

// ───────────────────────── 设置读写 ─────────────────────────
static wstring IniGet(const wchar_t* k, const wchar_t* def) {
    wchar_t b[2048]; GetPrivateProfileStringW(L"main", k, def, b, 2048, g_iniPath.c_str()); return b;
}
static void IniSet(const wchar_t* k, const wstring& v) { WritePrivateProfileStringW(L"main", k, v.c_str(), g_iniPath.c_str()); }
static void SaveSettings() {
    IniSet(L"tab", std::to_wstring(g_op));
    IniSet(L"outdir", GetText(g_editOut));
    IniSet(L"srcdir", Button_GetCheck(g_chkSrc) ? L"1" : L"0");
    IniSet(L"par", std::to_wstring(GetCombo(g_cbPar)));
    for (int f = 0; f < F_COUNT; ++f)
        IniSet(Fmt(L"f%d", f).c_str(), g_fd[f].edit ? GetText(g_f[f].ctl) : std::to_wstring(GetCombo(g_f[f].ctl)));
    WINDOWPLACEMENT wp{ sizeof(wp) };
    if (GetWindowPlacement(g_hWnd, &wp)) {
        RECT& r = wp.rcNormalPosition;
        IniSet(L"win", Fmt(L"%d,%d,%d,%d,%d", r.left, r.top, r.right, r.bottom, wp.showCmd == SW_SHOWMAXIMIZED ? 1 : 0));
    }
}
static void LoadSettings() {
    g_op = std::clamp(_wtoi(IniGet(L"tab", L"0").c_str()), 0, OP_COUNT - 1);
    wchar_t desk[MAX_PATH] = L"";
    SHGetFolderPathW(nullptr, CSIDL_DESKTOPDIRECTORY, nullptr, 0, desk);
    SetWindowTextW(g_editOut, IniGet(L"outdir", (wstring(desk) + L"\\转换输出").c_str()).c_str());
    Button_SetCheck(g_chkSrc, IniGet(L"srcdir", L"1") == L"1" ? BST_CHECKED : BST_UNCHECKED);
    SendMessageW(g_cbPar, CB_SETCURSEL, std::clamp(_wtoi(IniGet(L"par", L"0").c_str()), 0, 6), 0);
    for (int f = 0; f < F_COUNT; ++f) {
        wstring v = IniGet(Fmt(L"f%d", f).c_str(), g_fd[f].edit ? L"" : std::to_wstring(g_fd[f].def).c_str());
        if (g_fd[f].edit) SetWindowTextW(g_f[f].ctl, v.c_str());
        else SendMessageW(g_f[f].ctl, CB_SETCURSEL, std::clamp(_wtoi(v.c_str()), 0, (int)g_fd[f].opts.size() - 1), 0);
    }
    TabCtrl_SetCurSel(g_hTab, g_op);
}

// ───────────────────────── 文件添加 ─────────────────────────
static void AddPaths(const std::vector<wstring>& paths) {
    std::vector<wstring> files;
    std::function<void(const wstring&)> walk = [&](const wstring& dir) {
        WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileExW((dir + L"\\*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (h == INVALID_HANDLE_VALUE) return;
        do {
            wstring n = fd.cFileName; if (n == L"." || n == L"..") continue;
            wstring full = dir + L"\\" + n;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) walk(full); }
            else if (IsMediaExt(ExtOf(n))) files.push_back(full);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    };
    for (auto& p : paths) { if (DirExists(p)) walk(p); else if (FileExists(p)) files.push_back(p); }
    std::vector<ItemP> added;
    {
        std::lock_guard<std::mutex> l(g_mx);
        std::set<wstring> have; for (auto& it : g_items) have.insert(Lower(it->path));
        for (auto& f : files) {
            if (!have.insert(Lower(f)).second) continue;
            auto it = std::make_shared<Item>(); it->path = f; it->name = NameOf(f); it->size = FileSize(f);
            g_items.push_back(it); added.push_back(it);
        }
    }
    QueueProbe(added);
    RefreshList();
}
static void PickFiles(bool folder) {
    IFileOpenDialog* d = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) return;
    DWORD fl = 0; d->GetOptions(&fl);
    if (folder) d->SetOptions(fl | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_ALLOWMULTISELECT);
    else {
        d->SetOptions(fl | FOS_ALLOWMULTISELECT | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST);
        auto pat = [](const wchar_t* exts) { wstring r, e; wstring s = exts; s += L" ";
            for (wchar_t c : s) { if (c == L' ') { if (!e.empty()) { if (!r.empty()) r += L";"; r += L"*." + e; e.clear(); } } else e += c; } return r; };
        static wstring pv = pat(kVideoExts), pa = pat(kAudioExts), pi = pat(kImageExts), pall = pv + L";" + pa + L";" + pi;
        COMDLG_FILTERSPEC spec[] = { { L"所有媒体文件", pall.c_str() }, { L"视频", pv.c_str() }, { L"音频", pa.c_str() }, { L"图片", pi.c_str() }, { L"所有文件", L"*.*" } };
        d->SetFileTypes(5, spec);
        d->SetFileTypeIndex(g_op == OP_AUDIO ? 3 : g_op == OP_IMAGE ? 4 : 1);
    }
    d->SetTitle(folder ? L"选择文件夹（会包含子文件夹里的媒体文件）" : L"选择要转换的文件");
    std::vector<wstring> paths;
    if (SUCCEEDED(d->Show(g_hWnd))) {
        IShellItemArray* arr = nullptr;
        if (SUCCEEDED(d->GetResults(&arr))) {
            DWORD n = 0; arr->GetCount(&n);
            for (DWORD i = 0; i < n; ++i) {
                IShellItem* si = nullptr; if (FAILED(arr->GetItemAt(i, &si))) continue;
                PWSTR p = nullptr; if (SUCCEEDED(si->GetDisplayName(SIGDN_FILESYSPATH, &p))) { paths.push_back(p); CoTaskMemFree(p); }
                si->Release();
            }
            arr->Release();
        }
    }
    d->Release();
    if (!paths.empty()) AddPaths(paths);
}
static void BrowseOut() {
    IFileOpenDialog* d = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) return;
    DWORD fl = 0; d->GetOptions(&fl); d->SetOptions(fl | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    d->SetTitle(L"选择输出目录");
    if (SUCCEEDED(d->Show(g_hWnd))) {
        IShellItem* si = nullptr;
        if (SUCCEEDED(d->GetResult(&si))) { PWSTR p = nullptr; if (SUCCEEDED(si->GetDisplayName(SIGDN_FILESYSPATH, &p))) { SetWindowTextW(g_editOut, p); CoTaskMemFree(p); } si->Release(); }
    }
    d->Release();
}
static std::vector<int> Selected() {
    std::vector<int> r; int i = -1;
    while ((i = ListView_GetNextItem(g_hList, i, LVNI_SELECTED)) >= 0) r.push_back(i);
    return r;
}
static void RemoveSelected() {
    auto sel = Selected(); if (sel.empty() || g_running) return;
    { std::lock_guard<std::mutex> l(g_mx); for (auto it = sel.rbegin(); it != sel.rend(); ++it) if (*it < (int)g_items.size()) g_items.erase(g_items.begin() + *it); }
    ListView_SetItemState(g_hList, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    RefreshList();
}
static void MoveSel(int d) {
    auto sel = Selected(); if (sel.size() != 1 || g_running) return;
    int i = sel[0], j = i + d;
    { std::lock_guard<std::mutex> l(g_mx); if (j < 0 || j >= (int)g_items.size()) return; std::swap(g_items[i], g_items[j]); }
    ListView_SetItemState(g_hList, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    ListView_SetItemState(g_hList, j, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    ListView_EnsureVisible(g_hList, j, FALSE);
    RefreshList();
}
static void ShowInFolder(const wstring& p) {
    ShellExecuteW(nullptr, L"open", L"explorer.exe", (L"/select," + Q(p)).c_str(), nullptr, SW_SHOWNORMAL);
}

// ───────────────────────── 开始 / 停止 ─────────────────────────
static void StartRun() {
    if (g_running || g_ffmpeg.empty()) return;
    Opts o; o.op = g_op;
    for (int f = 0; f < F_COUNT; ++f) if (!g_fd[f].edit) o.v[f] = GetCombo(g_f[f].ctl);
    o.outDir = Trim(GetText(g_editOut)); o.srcDir = Button_GetCheck(g_chkSrc) == BST_CHECKED;
    o.par = GetCombo(g_cbPar);
    if (o.op == OP_CUT || o.op == OP_GIF) {
        o.start = ParseTime(GetText(g_f[F_START].ctl)); o.end = ParseTime(GetText(g_f[F_END].ctl));
        if (o.start == -2 || o.end == -2) { MessageBoxW(g_hWnd, L"时间格式不对。可以写成 90、1:30 或 00:01:30.5", kAppTitle, MB_ICONWARNING); return; }
        if (o.end > 0 && o.end <= std::max(0.0, o.start)) { MessageBoxW(g_hWnd, L"结束时间要大于开始时间。", kAppTitle, MB_ICONWARNING); return; }
        if (o.op == OP_CUT && o.start < 0 && o.end < 0) { MessageBoxW(g_hWnd, L"请填写开始时间或结束时间。", kAppTitle, MB_ICONWARNING); return; }
    }
    if (!o.srcDir) {
        if (o.outDir.empty()) { MessageBoxW(g_hWnd, L"请先选择输出目录，或勾选「保存到源文件目录」。", kAppTitle, MB_ICONWARNING); return; }
        if (!DirExists(o.outDir) && SHCreateDirectoryExW(g_hWnd, o.outDir.c_str(), nullptr) != ERROR_SUCCESS && !DirExists(o.outDir)) {
            MessageBoxW(g_hWnd, L"无法创建输出目录。", kAppTitle, MB_ICONWARNING); return;
        }
    }
    {
        std::lock_guard<std::mutex> l(g_mx);
        g_queue.clear();
        if (o.op == OP_MERGE) {
            if (g_items.size() < 2) { MessageBoxW(g_hWnd, L"合并至少需要 2 个文件。", kAppTitle, MB_ICONWARNING); return; }
            g_queue = g_items;
        } else {
            for (auto& it : g_items) if (it->st != St::Done) g_queue.push_back(it);
            if (g_queue.empty()) {
                // 全部已完成：重新处理全部
                for (auto& it : g_items) { it->st = St::Waiting; it->prog = 0; it->err.clear(); it->out.clear(); it->outSize = 0; }
                g_queue = g_items;
            }
        }
        for (auto& it : g_queue) { it->st = St::Waiting; it->prog = 0; it->err.clear(); it->speed.clear(); }
    }
    if (g_queue.empty()) return;
    static const int kPar[] = { 0, 1, 2, 3, 4, 6, 8 };
    int n = o.par ? kPar[o.par] : AutoPar(o);
    if (o.op == OP_MERGE) n = 1;
    n = (int)std::min<size_t>(std::max(1, n), g_queue.size());
    g_stop = false; g_next = 0; { std::lock_guard<std::mutex> l(g_outMx); g_reserved.clear(); }
    g_runOpts = o; g_running = true; g_runStart = GetTickCount64();
    g_alive = n;
    for (int i = 0; i < n; ++i) g_workers.emplace_back(WorkerMain, o);
    SetTimer(g_hWnd, TIMER_PROGRESS, 250, nullptr);
    if (g_taskbar) g_taskbar->SetProgressState(g_hWnd, TBPF_NORMAL);
    SaveSettings();
    RefreshList();
}
static void StopRun() {
    if (!g_running) return;
    g_stop = true; KillAllProcs();
    SendMessageW(g_hStatus, SB_SETTEXTW, 0, (LPARAM)L"正在停止…");
}
static void OnAllDone() {
    for (auto& t : g_workers) if (t.joinable()) t.join();
    g_workers.clear();
    g_running = false; KillTimer(g_hWnd, TIMER_PROGRESS);
    size_t ok = 0, fail = 0, cancel = 0;
    { std::lock_guard<std::mutex> l(g_mx); for (auto& it : g_queue) { if (it->st == St::Done) ++ok; else if (it->st == St::Failed) ++fail; else { ++cancel; if (it->st != St::Done) it->st = St::Canceled; } } }
    RefreshList();
    ULONGLONG el = (GetTickCount64() - g_runStart) / 1000;
    wstring msg = g_runOpts.op == OP_MERGE ? (ok ? L"合并完成" : g_stop ? L"已停止" : L"合并失败")
                                          : Fmt(L"完成 %zu 个，失败 %zu 个%ls", ok, fail, cancel ? Fmt(L"，取消 %zu 个", cancel).c_str() : L"");
    msg += L"，用时 " + FmtDur((double)el);
    SendMessageW(g_hStatus, SB_SETTEXTW, 0, (LPARAM)msg.c_str());
    if (g_taskbar) g_taskbar->SetProgressState(g_hWnd, TBPF_NOPROGRESS);
    if (!g_stop) {
        MessageBeep(fail ? MB_ICONWARNING : MB_OK);
        FLASHWINFO fi{ sizeof(fi), g_hWnd, FLASHW_TRAY | FLASHW_TIMERNOFG, 3, 0 }; FlashWindowEx(&fi);
    }
}

// ───────────────────────── 列表绘制 ─────────────────────────
static const wchar_t* StName(St s) {
    switch (s) { case St::Waiting: return L"等待"; case St::Running: return L"处理中"; case St::Done: return L"完成"; case St::Failed: return L"失败"; default: return L"已取消"; }
}
static void GetDisp(NMLVDISPINFOW* di) {
    if (!(di->item.mask & LVIF_TEXT)) return;
    std::lock_guard<std::mutex> l(g_mx);
    int i = di->item.iItem; if (i < 0 || i >= (int)g_items.size()) return;
    const Item& it = *g_items[i]; wstring s;
    switch (di->item.iSubItem) {
    case COL_NAME: s = it.name; break;
    case COL_INFO:
        if (!it.probed) s = L"…";
        else {
            if (it.w > 0) s = Fmt(L"%d×%d", it.w, it.h);
            wstring c = it.hasVideo ? it.vcodec : L""; if (it.hasAudio) c += (c.empty() ? L"" : L" / ") + it.acodec;
            if (c.empty() && !it.hasVideo) c = it.vcodec;
            if (!c.empty()) s += (s.empty() ? L"" : L" · ") + c;
        }
        break;
    case COL_SIZE: s = FmtSize(it.size); break;
    case COL_DUR: s = it.hasVideo || it.hasAudio ? FmtDur(it.dur) : L""; break;
    case COL_ST: s = StName(it.st); break;
    case COL_OUT:
        if (it.st == St::Done) {
            s = FmtSize(it.outSize);
            if (it.size > 0 && g_runOpts.op != OP_MERGE) { double r = (double)it.outSize / it.size - 1; s += Fmt(L"（%+.0f%%）", r * 100); }
            s += L"  " + NameOf(it.out);
        } else if (it.st == St::Failed) s = it.err;
        break;
    }
    wcsncpy_s(di->item.pszText, di->item.cchTextMax, s.c_str(), _TRUNCATE);
}
static LRESULT ListDraw(NMLVCUSTOMDRAW* cd) {
    switch (cd->nmcd.dwDrawStage) {
    case CDDS_PREPAINT: return CDRF_NOTIFYITEMDRAW;
    case CDDS_ITEMPREPAINT: return CDRF_NOTIFYSUBITEMDRAW;
    case CDDS_ITEMPREPAINT | CDDS_SUBITEM: {
        int i = (int)cd->nmcd.dwItemSpec;
        St st = St::Waiting; double prog = 0; wstring speed;
        { std::lock_guard<std::mutex> l(g_mx); if (i >= (int)g_items.size()) return CDRF_DODEFAULT; st = g_items[i]->st; prog = g_items[i]->prog; speed = g_items[i]->speed; }
        if (cd->iSubItem != COL_PROG) {
            cd->clrText = RGB(32, 32, 32);
            if (cd->iSubItem == COL_ST || cd->iSubItem == COL_OUT) {
                if (st == St::Done) cd->clrText = RGB(16, 124, 16);
                else if (st == St::Failed) cd->clrText = RGB(196, 43, 28);
                else if (st == St::Running) cd->clrText = RGB(0, 95, 184);
                else if (st == St::Canceled) cd->clrText = RGB(120, 120, 120);
            }
            return CDRF_NEWFONT;
        }
        RECT rc; ListView_GetSubItemRect(g_hList, i, COL_PROG, LVIR_BOUNDS, &rc);
        HDC dc = cd->nmcd.hdc;
        bool sel = ListView_GetItemState(g_hList, i, LVIS_SELECTED) != 0;
        HBRUSH bg = CreateSolidBrush(sel ? RGB(204, 232, 255) : RGB(255, 255, 255)); FillRect(dc, &rc, bg); DeleteObject(bg);
        int bhh = S(14);
        RECT bar = { rc.left + S(6), rc.top + (rc.bottom - rc.top - bhh) / 2, rc.right - S(6), 0 }; bar.bottom = bar.top + bhh;
        if (bar.right > bar.left) {
            HBRUSH b0 = CreateSolidBrush(RGB(230, 230, 230)); FillRect(dc, &bar, b0); DeleteObject(b0);
            double p = st == St::Done ? 1.0 : prog;
            COLORREF fc = st == St::Done ? RGB(76, 175, 80) : st == St::Failed ? RGB(229, 115, 115) : RGB(0, 120, 215);
            RECT f = bar; f.right = bar.left + (int)((bar.right - bar.left) * std::clamp(p, 0.0, 1.0));
            if (f.right > f.left) { HBRUSH b1 = CreateSolidBrush(fc); FillRect(dc, &f, b1); DeleteObject(b1); }
            wstring t;
            if (st == St::Running) t = prog > 0 ? Fmt(L"%.0f%%", prog * 100) + (speed.empty() ? L"" : L"  " + speed) : L"…";
            else if (st == St::Done) t = L"100%";
            if (!t.empty()) {
                SetBkMode(dc, TRANSPARENT); SetTextColor(dc, p > 0.45 ? RGB(255, 255, 255) : RGB(40, 40, 40));
                HGDIOBJ of = SelectObject(dc, g_font);
                DrawTextW(dc, t.c_str(), -1, &bar, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                SelectObject(dc, of);
            }
        }
        return CDRF_SKIPDEFAULT;
    }
    }
    return CDRF_DODEFAULT;
}
static void ContextMenu() {
    auto sel = Selected(); if (sel.empty()) return;
    ItemP it; { std::lock_guard<std::mutex> l(g_mx); if (sel[0] >= (int)g_items.size()) return; it = g_items[sel[0]]; }
    St st; wstring out, err; { std::lock_guard<std::mutex> l(g_mx); st = it->st; out = it->out; err = it->err; }
    HMENU m = CreatePopupMenu();
    if (st == St::Done) { AppendMenuW(m, MF_STRING, ID_M_OPEN, L"打开输出文件"); AppendMenuW(m, MF_STRING, ID_M_SHOW, L"在文件夹中显示输出文件"); }
    AppendMenuW(m, MF_STRING, ID_M_SRC, L"在文件夹中显示源文件");
    if (st == St::Failed) AppendMenuW(m, MF_STRING, ID_M_ERR, L"查看错误详情");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | (g_running ? MF_GRAYED : 0), ID_M_RESET, L"重新排队（下次开始时重新转换）");
    AppendMenuW(m, MF_STRING | (g_running ? MF_GRAYED : 0), ID_M_REMOVE, L"从列表移除");
    POINT pt; GetCursorPos(&pt);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hWnd, nullptr);
    DestroyMenu(m);
    switch (cmd) {
    case ID_M_OPEN: ShellExecuteW(g_hWnd, L"open", out.c_str(), nullptr, nullptr, SW_SHOWNORMAL); break;
    case ID_M_SHOW: ShowInFolder(out); break;
    case ID_M_SRC: ShowInFolder(it->path); break;
    case ID_M_ERR: MessageBoxW(g_hWnd, (it->name + L"\n\n" + err).c_str(), L"错误详情", MB_ICONINFORMATION); break;
    case ID_M_RESET: { std::lock_guard<std::mutex> l(g_mx); for (int i : sel) if (i < (int)g_items.size()) { auto& x = g_items[i]; x->st = St::Waiting; x->prog = 0; x->err.clear(); x->out.clear(); } } RefreshList(); break;
    case ID_M_REMOVE: RemoveSelected(); break;
    }
}

// ───────────────────────── 创建界面 ─────────────────────────
static void SetupListColumns() {
    for (int c = 0; c < COL_COUNT; ++c) {
        LVCOLUMNW col{}; col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT; col.pszText = (LPWSTR)kColNames[c]; col.cx = S(kColW[c]);
        col.fmt = (c == COL_SIZE || c == COL_DUR) ? LVCFMT_RIGHT : LVCFMT_LEFT;
        ListView_InsertColumn(g_hList, c, &col);
    }
}
static void CreateUi() {
    g_hTab = MkCtl(WC_TABCONTROLW, L"", WS_CLIPSIBLINGS | TCS_FOCUSNEVER, ID_TAB);
    for (int i = 0; i < OP_COUNT; ++i) { TCITEMW ti{}; ti.mask = TCIF_TEXT; ti.pszText = (LPWSTR)kOpNames[i]; TabCtrl_InsertItem(g_hTab, i, &ti); }
    TabCtrl_SetPadding(g_hTab, S(14), S(5));
    g_btnAdd = MkCtl(L"BUTTON", L"添加文件", BS_PUSHBUTTON, ID_ADD);
    g_btnAddDir = MkCtl(L"BUTTON", L"添加文件夹", BS_PUSHBUTTON, ID_ADDDIR);
    g_btnRemove = MkCtl(L"BUTTON", L"移除选中", BS_PUSHBUTTON, ID_REMOVE);
    g_btnClear = MkCtl(L"BUTTON", L"清空列表", BS_PUSHBUTTON, ID_CLEAR);
    g_btnUp = MkCtl(L"BUTTON", L"上移", BS_PUSHBUTTON, ID_UP);
    g_btnDown = MkCtl(L"BUTTON", L"下移", BS_PUSHBUTTON, ID_DOWN);
    g_hHint = MkCtl(L"STATIC", L"也可以把文件或文件夹直接拖进来", SS_RIGHT | SS_NOPREFIX, 0);
    g_hList = MkCtl(WC_LISTVIEWW, L"", LVS_REPORT | LVS_OWNERDATA | LVS_SHOWSELALWAYS | WS_TABSTOP, ID_LIST, WS_EX_CLIENTEDGE);
    ListView_SetExtendedListViewStyle(g_hList, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_HEADERDRAGDROP);
    SetWindowTheme(g_hList, L"Explorer", nullptr);
    SetupListColumns();
    g_hDesc = MkCtl(L"STATIC", L"", SS_LEFT | SS_NOPREFIX, 0);
    for (int f = 0; f < F_COUNT; ++f) {
        g_f[f].lbl = MkCtl(L"STATIC", g_fd[f].label, SS_LEFT | SS_NOPREFIX, 0);
        if (g_fd[f].edit) {
            g_f[f].ctl = MkCtl(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, ID_FIELD0 + f, WS_EX_CLIENTEDGE);
            SendMessageW(g_f[f].ctl, EM_SETCUEBANNER, TRUE, (LPARAM)(f == F_START ? L"如 0:30（留空=开头）" : L"如 1:15（留空=结尾）"));
        } else {
            g_f[f].ctl = MkCtl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, ID_FIELD0 + f);
            for (auto o : g_fd[f].opts) SendMessageW(g_f[f].ctl, CB_ADDSTRING, 0, (LPARAM)o);
            SendMessageW(g_f[f].ctl, CB_SETCURSEL, g_fd[f].def, 0);
        }
    }
    g_lblOut = MkCtl(L"STATIC", L"输出目录", SS_LEFT, 0);
    g_editOut = MkCtl(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, ID_EDITOUT, WS_EX_CLIENTEDGE);
    g_btnBrowse = MkCtl(L"BUTTON", L"浏览…", BS_PUSHBUTTON, ID_BROWSE);
    g_chkSrc = MkCtl(L"BUTTON", L"保存到源文件目录", BS_AUTOCHECKBOX | WS_TABSTOP, ID_CHKSRC);
    g_btnOpenOut = MkCtl(L"BUTTON", L"打开目录", BS_PUSHBUTTON, ID_OPENOUT);
    g_lblPar = MkCtl(L"STATIC", L"同时处理", SS_RIGHT, 0);
    g_cbPar = MkCtl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, ID_PAR);
    for (auto s : { L"自动", L"1 个", L"2 个", L"3 个", L"4 个", L"6 个", L"8 个" }) SendMessageW(g_cbPar, CB_ADDSTRING, 0, (LPARAM)s);
    g_btnStart = MkCtl(L"BUTTON", L"开始", BS_DEFPUSHBUTTON | WS_TABSTOP, ID_START);
    g_btnStop = MkCtl(L"BUTTON", L"停止", BS_PUSHBUTTON, ID_STOP);
    g_hStatus = CreateWindowExW(0, STATUSCLASSNAMEW, L"", WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, 0, 0, 0, 0, g_hWnd, nullptr, g_hInst, nullptr);
    SetFontAll();
}
static void MeasureCombo() {
    RECT r; GetWindowRect(g_cbPar, &r); g_comboH = r.bottom - r.top; if (g_comboH < S(20)) g_comboH = S(24);
}

static HBRUSH g_white;
static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        g_hWnd = h; g_dpi = GetDpiForWindow(h); MakeFont();
        CreateUi(); MeasureCombo(); LoadSettings(); ShowFields(); UpdateButtons(); UpdateStatus();
        SendMessageW(g_hStatus, SB_SETTEXTW, 1, (LPARAM)HwText().c_str());
        DragAcceptFiles(h, TRUE);
        if (!g_ffmpeg.empty()) std::thread(DetectHw).detach();
        // 命令行传入的文件/文件夹直接加入列表（支持「发送到」）
        { int argc = 0; LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc); std::vector<wstring> v;
          for (int i = 1; i < argc; ++i) v.push_back(argv[i]); LocalFree(argv); if (!v.empty()) AddPaths(v); }
        return 0;
    }
    case WM_SIZE: Layout(); return 0;
    case WM_GETMINMAXINFO: { auto mm = (MINMAXINFO*)lp; mm->ptMinTrackSize = { S(900), S(600) }; return 0; }
    case WM_DPICHANGED: {
        UINT old = g_dpi; g_dpi = HIWORD(wp); MakeFont(); SetFontAll(); MeasureCombo();
        for (int c = 0; c < COL_COUNT; ++c) ListView_SetColumnWidth(g_hList, c, MulDiv(ListView_GetColumnWidth(g_hList, c), (int)g_dpi, (int)old));
        RECT* r = (RECT*)lp; SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        Layout(); return 0;
    }
    case WM_CTLCOLORSTATIC: {
        HDC dc = (HDC)wp; HWND c = (HWND)lp;
        SetBkColor(dc, RGB(255, 255, 255));
        SetTextColor(dc, (c == g_hDesc || c == g_hHint) ? RGB(110, 110, 110) : RGB(32, 32, 32));
        return (LRESULT)g_white;
    }
    case WM_DROPFILES: {
        HDROP d = (HDROP)wp; UINT n = DragQueryFileW(d, 0xFFFFFFFF, nullptr, 0); std::vector<wstring> v;
        for (UINT i = 0; i < n; ++i) { UINT len = DragQueryFileW(d, i, nullptr, 0); wstring s(len, 0); DragQueryFileW(d, i, s.data(), len + 1); v.push_back(s); }
        DragFinish(d); AddPaths(v); return 0;
    }
    case WM_COMMAND: {
        int id = LOWORD(wp), code = HIWORD(wp);
        switch (id) {
        case ID_ADD: PickFiles(false); break;
        case ID_ADDDIR: PickFiles(true); break;
        case ID_REMOVE: RemoveSelected(); break;
        case ID_CLEAR: if (!g_running) { { std::lock_guard<std::mutex> l(g_mx); g_items.clear(); } ListView_SetItemState(g_hList, -1, 0, LVIS_SELECTED); RefreshList(); } break;
        case ID_UP: MoveSel(-1); break;
        case ID_DOWN: MoveSel(1); break;
        case ID_BROWSE: BrowseOut(); break;
        case ID_CHKSRC: UpdateButtons(); break;
        case ID_OPENOUT: {
            wstring d;
            if (Button_GetCheck(g_chkSrc)) { std::lock_guard<std::mutex> l(g_mx); if (!g_items.empty()) d = g_items[0]->out.empty() ? DirOf(g_items[0]->path) : DirOf(g_items[0]->out); }
            else { d = Trim(GetText(g_editOut)); if (!d.empty() && !DirExists(d)) SHCreateDirectoryExW(h, d.c_str(), nullptr); }
            if (!d.empty()) ShellExecuteW(h, L"open", d.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            break;
        }
        case ID_START: StartRun(); break;
        case ID_STOP: StopRun(); break;
        default: if (id >= ID_FIELD0 && id < ID_FIELD0 + F_COUNT && code == CBN_SELCHANGE) SaveSettings(); break;
        }
        return 0;
    }
    case WM_NOTIFY: {
        NMHDR* n = (NMHDR*)lp;
        if (n->hwndFrom == g_hTab && n->code == TCN_SELCHANGE) { g_op = TabCtrl_GetCurSel(g_hTab); ShowFields(); SaveSettings(); return 0; }
        if (n->hwndFrom == g_hList) {
            switch (n->code) {
            case LVN_GETDISPINFOW: GetDisp((NMLVDISPINFOW*)lp); return 0;
            case NM_CUSTOMDRAW: return ListDraw((NMLVCUSTOMDRAW*)lp);
            case NM_RCLICK: ContextMenu(); return 0;
            case NM_DBLCLK: {
                auto sel = Selected(); if (sel.empty()) return 0;
                wstring p; { std::lock_guard<std::mutex> l(g_mx); if (sel[0] < (int)g_items.size()) p = g_items[sel[0]]->st == St::Done ? g_items[sel[0]]->out : g_items[sel[0]]->path; }
                if (!p.empty()) ShowInFolder(p); return 0;
            }
            case LVN_KEYDOWN: {
                auto k = (NMLVKEYDOWN*)lp;
                if (k->wVKey == VK_DELETE) RemoveSelected();
                else if (k->wVKey == 'A' && (GetKeyState(VK_CONTROL) & 0x8000)) ListView_SetItemState(g_hList, -1, LVIS_SELECTED, LVIS_SELECTED);
                return 0;
            }
            case LVN_GETEMPTYMARKUP: {
                auto em = (NMLVEMPTYMARKUP*)lp; em->dwFlags = EMF_CENTERED;
                wcscpy_s(em->szMarkup, L_MAX_URL_LENGTH, L"把视频、音频、图片文件拖到这里\n或点击上方「添加文件」");
                return TRUE;
            }
            }
        }
        return 0;
    }
    case WM_TIMER: if (wp == TIMER_PROGRESS) { InvalidateRect(g_hList, nullptr, FALSE); UpdateStatus(); } return 0;
    case WM_APP_REFRESH: InvalidateRect(g_hList, nullptr, FALSE); return 0;
    case WM_APP_ALLDONE: OnAllDone(); return 0;
    case WM_APP_HWINFO: SendMessageW(g_hStatus, SB_SETTEXTW, 1, (LPARAM)HwText().c_str()); return 0;
    case WM_CLOSE:
        if (g_running && MessageBoxW(h, L"还有任务正在处理，确定要退出吗？未完成的文件会被删除。", kAppTitle, MB_YESNO | MB_ICONQUESTION) != IDYES) return 0;
        if (g_running) { g_stop = true; KillAllProcs(); for (auto& t : g_workers) if (t.joinable()) t.join(); g_workers.clear(); g_running = false; }
        SaveSettings(); DestroyWindow(h); return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static wstring FindTool(const wchar_t* name) {
    wchar_t exe[MAX_PATH]; GetModuleFileNameW(nullptr, exe, MAX_PATH); wstring dir = DirOf(exe);
    for (auto sub : { L"\\", L"\\bin\\", L"\\ffmpeg\\", L"\\ffmpeg\\bin\\", L"\\..\\bin\\" }) {
        wstring p = dir + sub + name; if (FileExists(p)) { wchar_t full[MAX_PATH]; GetFullPathNameW(p.c_str(), MAX_PATH, full, nullptr); return full; }
    }
    wchar_t buf[MAX_PATH]; if (SearchPathW(nullptr, name, nullptr, MAX_PATH, buf, nullptr)) return buf;
    return L"";
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE, PWSTR, int show) {
    g_hInst = hi;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_LISTVIEW_CLASSES | ICC_TAB_CLASSES | ICC_BAR_CLASSES | ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);
    g_white = CreateSolidBrush(RGB(255, 255, 255));

    // 作业对象：本程序退出时自动结束所有 ffmpeg 子进程
    g_job = CreateJobObjectW(nullptr, nullptr);
    if (g_job) { JOBOBJECT_EXTENDED_LIMIT_INFORMATION li{}; li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(g_job, JobObjectExtendedLimitInformation, &li, sizeof(li)); }

    wchar_t exe[MAX_PATH]; GetModuleFileNameW(nullptr, exe, MAX_PATH);
    g_iniPath = DirOf(exe) + L"\\LiteConvert.ini";
    g_ffmpeg = FindTool(L"ffmpeg.exe"); g_ffprobe = FindTool(L"ffprobe.exe");
    if (g_ffprobe.empty()) g_ffmpeg.clear();

    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = WndProc; wc.hInstance = hi; wc.lpszClassName = L"LiteConvertMain";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW); wc.hbrBackground = g_white;
    wc.hIcon = LoadIconW(hi, MAKEINTRESOURCEW(IDI_APP)); wc.hIconSm = wc.hIcon;
    RegisterClassExW(&wc);

    // 恢复窗口位置
    int x = CW_USEDEFAULT, y = CW_USEDEFAULT, w = 1100, hh = 720; bool maxed = false;
    { wchar_t b[128]; GetPrivateProfileStringW(L"main", L"win", L"", b, 128, g_iniPath.c_str());
      int l, t, r, bt, mx; if (swscanf_s(b, L"%d,%d,%d,%d,%d", &l, &t, &r, &bt, &mx) == 5 && r - l > 300 && bt - t > 300) { x = l; y = t; w = r - l; hh = bt - t; maxed = mx != 0; }
      else { UINT d = GetDpiForSystem(); w = MulDiv(w, d, 96); hh = MulDiv(hh, d, 96); } }
    HWND hw = CreateWindowExW(0, wc.lpszClassName, kAppTitle, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, x, y, w, hh, nullptr, nullptr, hi, nullptr);
    if (!hw) return 1;
    ShowWindow(hw, maxed ? SW_SHOWMAXIMIZED : show); UpdateWindow(hw);
    CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&g_taskbar));
    if (g_taskbar && FAILED(g_taskbar->HrInit())) { g_taskbar->Release(); g_taskbar = nullptr; }

    if (g_ffmpeg.empty())
        MessageBoxW(hw, L"没有找到 ffmpeg.exe / ffprobe.exe。\n\n请把它们放到本程序同目录（或 bin 子目录），或加入系统 PATH，然后重新打开。", kAppTitle, MB_ICONWARNING);

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0)) {
        if (!IsDialogMessageW(hw, &m)) { TranslateMessage(&m); DispatchMessageW(&m); }
    }
    ExitProcess(0);
}
