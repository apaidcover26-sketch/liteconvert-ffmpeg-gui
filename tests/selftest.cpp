// 自测：用真实 FFmpeg 跑遍各功能的参数组合（不打开界面）
// 构建：tests\build_test.bat；运行：build\selftest.exe <临时目录>
#include "../src/main.cpp"
#include <io.h>
#include <fcntl.h>

static int g_fail = 0;
static Opts DefOpts(int op, const wstring& outDir) {
    Opts o; o.op = op; for (int f = 0; f < F_COUNT; ++f) o.v[f] = g_fd[f].def; o.srcDir = false; o.outDir = outDir; return o;
}
static ItemP MkItem(const wstring& p) { auto it = std::make_shared<Item>(); it->path = p; it->name = NameOf(p); it->size = FileSize(p); Probe(it); return it; }
static wstring Describe(const wstring& p) {
    string s; RunProc(g_ffprobe, L"-v error -show_entries format=duration:stream=codec_name,width,height -of csv=p=0 " + Q(p), [&](const string& l) { s += l + " "; });
    return Utf8ToW(s);
}
static void Check(const wchar_t* name, const Opts& o, std::vector<ItemP> items) {
    for (auto& it : items) { it->st = St::Waiting; it->out.clear(); it->err.clear(); }
    ULONGLONG t0 = GetTickCount64();
    if (o.op == OP_MERGE) RunMerge(items, o); else for (auto& it : items) RunItem(it, o);
    double sec = (GetTickCount64() - t0) / 1000.0;
    for (auto& it : (o.op == OP_MERGE ? std::vector<ItemP>{ items[0] } : items)) {
        bool ok = it->st == St::Done;
        if (!ok) ++g_fail;
        wprintf(L"[%ls] %-28ls %-10ls %5.1fs  %ls\n", ok ? L" OK " : L"FAIL", name, it->name.c_str(), sec,
                ok ? (NameOf(it->out) + L"  →  " + Describe(it->out)).c_str() : it->err.c_str());
        if (!ok) {
            Item snap = *it; Plan p = BuildPlan(snap, o, L"OUT");
            for (auto& a : p.attempts) wprintf(L"        args: %ls\n", a.c_str());
        }
    }
}

int wmain(int argc, wchar_t** argv) {
    _setmode(_fileno(stdout), _O_U16TEXT);
    if (argc < 2) { wprintf(L"usage: selftest <dir>\n"); return 2; }
    g_ffmpeg = FindTool(L"ffmpeg.exe"); g_ffprobe = FindTool(L"ffprobe.exe");
    wprintf(L"ffmpeg: %ls\n", g_ffmpeg.c_str());
    DetectHw();
    wprintf(L"%ls\n\n", HwText().c_str());
    wstring d = argv[1], out = d + L"\\out";
    SHCreateDirectoryExW(nullptr, out.c_str(), nullptr);
    auto gen = [&](const wstring& args) { DWORD r = RunProc(g_ffmpeg, L"-hide_banner -loglevel error -y " + args, nullptr); if (r) wprintf(L"gen failed: %ls\n", args.c_str()); };
    wstring v1 = d + L"\\测试 视频'1.mp4", v2 = d + L"\\odd.mkv", v3 = d + L"\\测试 视频'1 副本.mp4", img = d + L"\\alpha.png", wav = d + L"\\tone.wav", mute = d + L"\\mute.mp4";
    gen(L"-f lavfi -i testsrc2=s=1280x720:r=30:d=6 -f lavfi -i sine=f=440:d=6 -c:v libx264 -preset ultrafast -c:a aac -shortest " + Q(v1));
    CopyFileW(v1.c_str(), v3.c_str(), FALSE);
    gen(L"-f lavfi -i testsrc=s=641x361:r=25:d=4 -f lavfi -i sine=f=660:d=4 -c:v libx265 -preset ultrafast -c:a libopus -shortest " + Q(v2));
    gen(L"-f lavfi -i testsrc=s=800x600:r=24:d=3 -c:v libx264 -preset ultrafast " + Q(mute));
    gen(L"-f lavfi -i \"color=c=red@0.5:s=300x200,format=rgba\" -frames:v 1 -update 1 " + Q(img));
    gen(L"-f lavfi -i sine=f=330:d=5 " + Q(wav));
    auto V1 = MkItem(v1), V2 = MkItem(v2), V3 = MkItem(v3), IMG = MkItem(img), WAV = MkItem(wav), MUTE = MkItem(mute);

    Opts o = DefOpts(OP_VIDEO, out);
    Check(L"视频 MP4 H.264 自动", o, { V1, V2 });
    o.v[F_VCODEC] = VC_HEVC; o.v[F_VFMT] = 1; o.v[F_ENC] = 1; Check(L"视频 MKV H.265 CPU", o, { V2 });
    o = DefOpts(OP_VIDEO, out); o.v[F_VCODEC] = VC_HEVC; Check(L"视频 MP4 H.265 自动", o, { V1 });
    o = DefOpts(OP_VIDEO, out); o.v[F_VFMT] = 3; Check(L"视频 WEBM", o, { V1 });
    o = DefOpts(OP_VIDEO, out); o.v[F_VCODEC] = VC_COPY; o.v[F_VAUDIO] = 3; Check(L"视频 不重编码 MP4", o, { V2 });
    o = DefOpts(OP_VIDEO, out); o.v[F_VCODEC] = VC_AV1; o.v[F_RES] = 5; Check(L"视频 AV1 480p", o, { V1 });
    for (int f : { 2, 4, 5, 6 }) { o = DefOpts(OP_VIDEO, out); o.v[F_VFMT] = f; o.v[F_RES] = 4; o.v[F_FPS] = 2; Check((L"视频 " + wstring(kVExt[f]) + L" 720p30").c_str(), o, { V2 }); }
    o = DefOpts(OP_VIDEO, out); o.v[F_ENC] = 2; o.v[F_VAUDIO] = 4; Check(L"视频 指定 NVENC 去声音", o, { MUTE });

    for (int f = 0; f < 7; ++f) { o = DefOpts(OP_AUDIO, out); o.v[F_AFMT] = f; o.v[F_ASR] = 2; o.v[F_ACH] = f == 6 ? 1 : 0; Check((L"音频 " + wstring(kAExt[f])).c_str(), o, { f % 2 ? WAV : V1 }); }
    o = DefOpts(OP_AUDIO, out); Check(L"音频 无音轨（应失败）", o, { MUTE }); --g_fail;

    for (int f = 0; f < 8; ++f) { o = DefOpts(OP_IMAGE, out); o.v[F_IFMT] = f; o.v[F_ISIZE] = f % 2 ? 6 : 5; Check((L"图片 " + wstring(kIExt[f])).c_str(), o, { IMG }); }
    o = DefOpts(OP_IMAGE, out); o.v[F_IFMT] = 2; Check(L"图片 视频截帧→webp", o, { V1 });

    o = DefOpts(OP_CUT, out); o.start = 1; o.end = 3; Check(L"剪切 快速", o, { V1, V2 });
    o.v[F_CUTMODE] = 1; Check(L"剪切 精确", o, { V1, V2 });
    o.start = -1; o.end = 2; Check(L"剪切 音频文件", o, { WAV });

    o = DefOpts(OP_MERGE, out); Check(L"合并 同参数（直接拼接）", o, { V1, V3 });
    Check(L"合并 不同参数（重编码）", o, { V1, V2, MUTE });
    Check(L"合并 纯音频", o, { WAV, WAV });

    o = DefOpts(OP_EXTRACT, out); Check(L"提取 原始音轨", o, { V1, V2 });
    o.v[F_EXFMT] = 1; Check(L"提取 MP3", o, { V2 });

    o = DefOpts(OP_GIF, out); o.start = 1; o.end = 3; Check(L"转 GIF", o, { V1, V2 });

    wprintf(L"\n失败 %d 项\n", g_fail);
    return g_fail ? 1 : 0;
}
