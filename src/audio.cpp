// 播放引擎：WinHTTP 边下边播临时文件 + dr_mp3 / dr_flac 解码 + waveOut 输出。
#include "common.h"

#define DR_MP3_IMPLEMENTATION
#define DR_MP3_NO_STDIO
#include "../third_party/dr_mp3.h"
#define DR_FLAC_IMPLEMENTATION
#define DR_FLAC_NO_STDIO
#include "../third_party/dr_flac.h"

#include <cstdio>
#include <cstring>
#include <algorithm>

// ---------------- 播放上下文 ----------------

struct PlayCtx {
    Song song;
    std::wstring url, ext, tmpPath, localPath;   // localPath 非空 = 播放本地已下载文件
    int idx = -1;
    uint64_t gen = 0;
    int64_t startMs = 0;
    int64_t startByte = 0;

    std::atomic<int64_t> written{0};
    std::atomic<int64_t> total{0};      // 原始文件总字节（含 range 偏移），0=未知
    std::atomic<int64_t> fileLen{0};    // 临时文件最终长度 = total - startByte（下载打开后写入；0=未知）
    std::atomic<int64_t> rangeBase{0};  // 本文件 0 字节对应的原始偏移
    std::atomic<bool> rangeOk{false};
    std::atomic<bool> dlDone{false};
    std::atomic<bool> dlErr{false};
    std::atomic<bool> cancel{false};
    HANDLE hData = NULL;      // 新数据 / 下载结束（手动重置）
    HANDLE hCancel = NULL;    // 取消
    HANDLE hBlock = NULL;     // waveOut 块完成（自动重置）
    HANDLE hRead = INVALID_HANDLE_VALUE;
    std::atomic<void*> hwo{nullptr};
    std::atomic<int> blockState[4];
    WAVEHDR hdrs[4];
    std::vector<short> pcm;   // 4 块 * 4096 帧 * 2 声道

    PlayCtx() {
        for (int i = 0; i < 4; i++) blockState[i].store(0);
        memset(hdrs, 0, sizeof(hdrs));
        pcm.resize(4 * 4096 * 2, 0);
    }
    ~PlayCtx() {
        if (hData) CloseHandle(hData);
        if (hCancel) CloseHandle(hCancel);
        if (hBlock) CloseHandle(hBlock);
        if (hRead != INVALID_HANDLE_VALUE) CloseHandle(hRead);
        if (!tmpPath.empty()) DeleteFileW(tmpPath.c_str());
    }
};

static const int kBlockFrames = 4096;

// ---------------- 下载线程：写入临时文件 ----------------

static void DownloadMain(std::shared_ptr<PlayCtx> ctx) {
    HttpStream hs;
    if (!hs.Open(ctx->url, ctx->startByte, L"kwplayerhd_ar_4.3.0.9")) {
        Log(L"[dl] open failed url=%ls", ctx->url.c_str());
        ctx->dlErr = true;
        ctx->dlDone = true;
        SetEvent(ctx->hData);
        return;
    }
    bool rangeOk = (hs.status == 206 && ctx->startByte > 0);
    int64_t base = rangeOk ? ctx->startByte : 0;
    ctx->rangeBase = base;
    ctx->rangeOk = rangeOk;
    if (hs.contentLen > 0) ctx->total = hs.contentLen + base;
    {
        int64_t fl = ctx->total.load() > 0 ? ctx->total.load() - ctx->startByte : 0;
        if (fl < 0) fl = 0;
        ctx->fileLen = fl;
    }
    Log(L"[dl] open status=%lu rangeOk=%d contentLen=%lld startByte=%lld fileLen=%lld", (unsigned long)hs.status,
        rangeOk ? 1 : 0, (long long)hs.contentLen, (long long)ctx->startByte, (long long)ctx->fileLen.load());

    HANDLE fw = CreateFileW(ctx->tmpPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, NULL);
    if (fw == INVALID_HANDLE_VALUE) {
        ctx->dlErr = true;
        ctx->dlDone = true;
        hs.Close();
        SetEvent(ctx->hData);
        return;
    }
    int64_t skip = (ctx->startByte > 0 && !rangeOk) ? ctx->startByte : 0;
    std::vector<char> buf(65536);
    int64_t written = 0;
    for (;;) {
        if (ctx->cancel.load()) break;
        int n = hs.Read(buf.data(), (int)buf.size());
        if (n < 0) {
            if (!ctx->cancel.load()) ctx->dlErr = true;
            break;
        }
        if (n == 0) break;
        char* p = buf.data();
        int len = n;
        if (skip > 0) {
            if (len <= skip) {
                skip -= len;
                continue;
            }
            p += skip;
            len -= (int)skip;
            skip = 0;
        }
        if (len > 0) {
            DWORD w = 0;
            if (!WriteFile(fw, p, (DWORD)len, &w, NULL) || (int)w != len) {
                ctx->dlErr = true;
                break;
            }
            written += (int64_t)w;
            ctx->written = written;
            SetEvent(ctx->hData);
        }
    }
    CloseHandle(fw);
    hs.Close();
    ctx->dlDone = true;
    SetEvent(ctx->hData);
    Log(L"[dl] done written=%lld dlErr=%d cancel=%d", (long long)written, ctx->dlErr.load() ? 1 : 0,
        ctx->cancel.load() ? 1 : 0);
}

// ---------------- 解码回调（可阻塞等待文件增长） ----------------

struct ReaderState {
    PlayCtx* c;
    int64_t pos;
};

static int64_t ReaderReadAt(PlayCtx* c, int64_t off, void* buf, size_t n) {
    char* out = (char*)buf;
    size_t done = 0;
    while (done < n) {
        if (c->cancel.load()) return (int64_t)done;
        int64_t avail = c->written.load();
        int64_t cur = off + (int64_t)done;
        if (cur < avail) {
            int64_t want = avail - cur;
            if (want > (int64_t)(n - done)) want = (int64_t)(n - done);
            LARGE_INTEGER li;
            li.QuadPart = cur;
            SetFilePointerEx(c->hRead, li, NULL, FILE_BEGIN);
            DWORD got = 0;
            if (!ReadFile(c->hRead, out + done, (DWORD)want, &got, NULL) || got == 0) break;
            done += got;
            continue;
        }
        if (c->dlDone.load()) break;
        HANDLE hs[2] = {c->hData, c->hCancel};
        WaitForMultipleObjects(2, hs, FALSE, 100);
    }
    return (int64_t)done;
}

static size_t Mp3Read(void* u, void* out, size_t bytes) {
    ReaderState* r = (ReaderState*)u;
    int64_t got = ReaderReadAt(r->c, r->pos, out, bytes);
    r->pos += got;
    return (size_t)got;
}
// SEEK_END 说明：解码器初始化时会用 SEEK_END 探测文件长度去读尾部 ID3v1/APE 标签。
// 边下边播时临时文件还没写完，若报告长度，它会阻塞等到文件末尾下完；Range 续播时临时文件只是
// 原文件的后半段，用绝对总长会去读不存在的尾部。更关键的是 dr_mp3 拿到长度后会按它截断读取，
// 长度报 0 或流已从中间开始时会让它认为「已到文件尾」。所以未下载完时直接返回 FALSE（长度未知），
// 只有整个文件都落盘（dlDone）才按临时文件真实长度 fileLen 处理。
static drmp3_bool32 Mp3Seek(void* u, int offset, drmp3_seek_origin origin) {
    ReaderState* r = (ReaderState*)u;
    if (origin == DRMP3_SEEK_SET)
        r->pos = offset;
    else if (origin == DRMP3_SEEK_CUR)
        r->pos += offset;
    else {
        if (!r->c->dlDone.load()) return 0;
        r->pos = r->c->fileLen.load() + offset;
    }
    if (r->pos < 0) r->pos = 0;
    return 1;
}
static drmp3_bool32 Mp3Tell(void* u, drmp3_int64* cursor) {
    ReaderState* r = (ReaderState*)u;
    *cursor = r->pos;
    return 1;
}

static size_t FlacRead(void* u, void* out, size_t bytes) {
    ReaderState* r = (ReaderState*)u;
    int64_t got = ReaderReadAt(r->c, r->pos, out, bytes);
    r->pos += got;
    return (size_t)got;
}
static drflac_bool32 FlacSeek(void* u, int offset, drflac_seek_origin origin) {
    ReaderState* r = (ReaderState*)u;
    if (origin == DRFLAC_SEEK_SET)
        r->pos = offset;
    else if (origin == DRFLAC_SEEK_CUR)
        r->pos += offset;
    else {
        if (!r->c->dlDone.load()) return 0;
        r->pos = r->c->fileLen.load() + offset;
    }
    if (r->pos < 0) r->pos = 0;
    return 1;
}
static drflac_bool32 FlacTell(void* u, drflac_int64* cursor) {
    ReaderState* r = (ReaderState*)u;
    *cursor = r->pos;
    return 1;
}

// ---------------- waveOut 回调 ----------------

static void CALLBACK WaveCb(HWAVEOUT hwo, UINT msg, DWORD_PTR inst, DWORD_PTR p1, DWORD_PTR p2) {
    (void)hwo;
    (void)p2;
    if (msg != WOM_DONE) return;
    PlayCtx* c = (PlayCtx*)inst;
    WAVEHDR* hdr = (WAVEHDR*)p1;
    int bi = (int)hdr->dwUser;
    if (bi >= 0 && bi < 4) {
        c->blockState[bi].store(2);
        SetEvent(c->hBlock);
    }
}

static DWORD VolumePacked(int v) {
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    DWORD x = (DWORD)(v * 65535 / 100);
    return (x & 0xFFFF) | (x << 16);
}

static std::wstring TempPlayPath() {
    wchar_t dir[MAX_PATH] = {0};
    GetTempPathW(MAX_PATH, dir);
    wchar_t name[64];
    swprintf(name, 64, L"beibei-play-%lu.tmp", (unsigned long)GetCurrentProcessId());
    return std::wstring(dir) + name;
}

// ---------------- Player ----------------

Player g_player;

void Player::Init(HWND notify) {
    notify_ = notify;
    std::wstring v = LoadSetting(L"Volume");
    int vol = v.empty() ? 100 : _wtoi(v.c_str());
    if (vol < 0) vol = 0;
    if (vol > 100) vol = 100;
    Log(L"[init] volume setting='%ls' -> %d", v.c_str(), vol);
    std::lock_guard lk(mu_);
    st_.volume = vol;
}

void Player::Shutdown() {
    int vol;
    {
        std::lock_guard lk(mu_);
        vol = st_.volume;
    }
    SaveSetting(L"Volume", std::to_wstring(vol));
    Kill();
}

void Player::PlayIndex(int idx) {
    if (idx < 0 || idx >= (int)g_playList.size()) return;
    Start(idx, 0);
}

// 播放本地已下载文件：g_playList[idx] 优先读磁盘文件，省流量、离线可听。
void Player::PlayLocal(int idx, const std::wstring& filePath, int64_t startMs) {
    if (idx < 0 || idx >= (int)g_playList.size()) return;
    Kill();
    gen_++;
    uint64_t gen = gen_;
    idx_ = idx;

    auto ctx = std::make_shared<PlayCtx>();
    ctx->gen = gen;
    ctx->idx = idx;
    ctx->song = g_playList[idx];
    ctx->localPath = filePath;
    ctx->startMs = startMs > 0 ? startMs : 0;
    ctx->hData = CreateEventW(NULL, TRUE, FALSE, NULL);
    ctx->hCancel = CreateEventW(NULL, TRUE, FALSE, NULL);
    ctx->hBlock = CreateEventW(NULL, FALSE, FALSE, NULL);
    ctx_ = ctx;
    {
        std::lock_guard lk(mu_);
        st_.active = true;
        st_.playing = true;
        st_.paused = false;
        st_.title = ctx->song.title;
        st_.artist = ctx->song.artist;
        st_.durMs = (int64_t)ctx->song.durationSec * 1000;
        st_.posMs = ctx->startMs;
        st_.err.clear();
        st_.trackIndex = idx;
        st_.localPath = ctx->localPath;
    }
    th_ = std::thread([this, ctx]() { PlayThread(ctx); });
}

void Player::Next() {
    if (g_playList.empty()) return;
    int n = (int)g_playList.size();
    int nxt = (idx_ + 1) % n;
    PlayIndex(nxt);
}

void Player::Prev() {
    if (g_playList.empty()) return;
    int n = (int)g_playList.size();
    int p = (idx_ - 1 + n) % n;
    PlayIndex(p);
}

void Player::Stop() {
    Kill();
    {
        std::lock_guard lk(mu_);
        st_.posMs = 0;
        st_.active = false;
        st_.playing = false;
        st_.paused = false;
        st_.trackIndex = -1;
        st_.localPath.clear();
    }
}

void Player::TogglePause() {
    std::lock_guard lk(mu_);
    if (!st_.active) return;
    if (!st_.paused) {
        st_.paused = true;
        st_.playing = false;
        if (ctx_) {
            HWAVEOUT h = (HWAVEOUT)ctx_->hwo.load();
            if (h) waveOutPause(h);
        }
    } else {
        st_.paused = false;
        st_.playing = true;
        if (ctx_) {
            HWAVEOUT h = (HWAVEOUT)ctx_->hwo.load();
            if (h) waveOutRestart(h);
        }
    }
}

void Player::SeekMs(int64_t ms) {
    int64_t dur = 0;
    {
        std::lock_guard lk(mu_);
        dur = st_.durMs;
    }
    if (!ctx_ || idx_ < 0 || dur <= 0) return;
    if (ms < 0) ms = 0;
    if (ms > dur - 300) ms = dur - 300;
    if (ms < 0) ms = 0;
    // 本地播放必须留在本地文件上重新起播，不能走网络取流重载
    std::wstring localPath = ctx_->localPath;
    int idx = idx_;
    if (!localPath.empty())
        PlayLocal(idx, localPath, ms);
    else
        Start(idx, ms);
}

void Player::SetVolume(int v) {
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    std::lock_guard lk(mu_);
    st_.volume = v;
    if (ctx_) {
        HWAVEOUT h = (HWAVEOUT)ctx_->hwo.load();
        if (h) waveOutSetVolume(h, VolumePacked(v));
    }
}

PlayerState Player::State() {
    std::lock_guard lk(mu_);
    return st_;
}

void Player::Kill() {
    gen_++;
    auto ctx = ctx_;
    ctx_.reset();
    if (ctx) {
        ctx->cancel = true;
        if (ctx->hCancel) SetEvent(ctx->hCancel);
        if (ctx->hData) SetEvent(ctx->hData);
        HWAVEOUT h = (HWAVEOUT)ctx->hwo.load();
        if (h) waveOutReset(h);
    }
    if (th_.joinable()) th_.join();
    std::lock_guard lk(mu_);
    st_.active = false;
    st_.playing = false;
    st_.paused = false;
}

void Player::Start(int idx, int64_t startMs) {
    if (idx < 0 || idx >= (int)g_playList.size()) return;
    Kill();
    gen_++;
    uint64_t gen = gen_;
    idx_ = idx;

    auto ctx = std::make_shared<PlayCtx>();
    ctx->gen = gen;
    ctx->idx = idx;
    ctx->song = g_playList[idx];
    ctx->startMs = startMs;
    ctx->hData = CreateEventW(NULL, TRUE, FALSE, NULL);
    ctx->hCancel = CreateEventW(NULL, TRUE, FALSE, NULL);
    ctx->hBlock = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (startMs > 0) {
        // 拖进度：按字节比例估算目标偏移，再往前多要 kSeekPreroll 字节（约 6~15 秒音频），
        // 保证中途起播时能落在帧边界之前，随后靠「丢弃解码帧」精确落到 startMs。
        const int64_t kSeekPreroll = 262144;
        int64_t dur = (int64_t)ctx->song.durationSec * 1000;
        if (dur > 0 && lastTotal_ > 0 && dur > startMs) {
            int64_t want = (int64_t)((double)lastTotal_ * (double)startMs / (double)dur);
            ctx->startByte = want > kSeekPreroll ? want - kSeekPreroll : 0;
        }
    }
    ctx_ = ctx;
    {
        std::lock_guard lk(mu_);
        st_.active = true;
        st_.playing = true;
        st_.paused = false;
        st_.title = ctx->song.title;
        st_.artist = ctx->song.artist;
        st_.durMs = (int64_t)ctx->song.durationSec * 1000;
        st_.posMs = startMs;
        st_.err.clear();
        st_.trackIndex = idx;
        st_.localPath.clear();
    }
    th_ = std::thread([this, ctx]() { PlayThread(ctx); });
}

void Player::PlayThread(std::shared_ptr<PlayCtx> ctx) {
    std::wstring failErr;
    std::wstring url, ext, err;
    int64_t finalPosMs = ctx->startMs;
    int64_t localSeekMs = 0;
    bool cancelledByUser = false;
    Log(L"[play] start gen=%llu idx=%d id=%ls title=%ls dur=%d local=%d", (unsigned long long)ctx->gen, ctx->idx,
        ctx->song.id.c_str(), ctx->song.title.c_str(), ctx->song.durationSec, ctx->localPath.empty() ? 0 : 1);

    bool isLocal = !ctx->localPath.empty();
    std::thread dl;

    // 1. 取流地址（本地文件跳过）
    if (!isLocal) {
        int quality = 0;
        {
            std::wstring q = LoadSetting(L"PlayQuality");
            if (!q.empty()) quality = _wtoi(q.c_str());
        }
        // 取流失败自动降档重试：flac -> 320k -> 128k -> 自动
        std::vector<int> tries;
        tries.push_back(quality);
        if (quality == 3) tries.push_back(1);
        if (quality != 2) tries.push_back(2);
        if (quality != 0) tries.push_back(0);
        for (int q : tries) {
            if (ctx->cancel.load()) break;
            err.clear();
            if (KwGetStreamURL(ctx->song, q, url, ext, err)) { err.clear(); break; }
        }
        if (!err.empty()) failErr = err;
        else if (url.empty()) failErr = L"取流失败";
        if (!failErr.empty() || ctx->cancel.load()) {
            Log(L"[play] stream fail err=%ls cancel=%d", failErr.c_str(), ctx->cancel.load() ? 1 : 0);
            goto done;
        }
        Log(L"[play] stream url=%ls ext=%ls", url.c_str(), ext.c_str());
        ctx->url = url;
        ctx->ext = ext;
        ctx->tmpPath = TempPlayPath();
    } else {
        ext = ctx->localPath;
        for (auto& c : ext) c = (wchar_t)towlower(c);
        ext = (ext.find(L".flac") != std::wstring::npos) ? L"flac" : L"mp3";
        ctx->ext = ext;
    }
    {
        bool isFlac = (ext == L"flac");
        drmp3 mp3;
        drflac* flac = nullptr;
        int rate = 44100, ch = 2;
        ReaderState rd{ctx.get(), 0};

        if (isLocal) {
            ctx->hRead = CreateFileW(ctx->localPath.c_str(), GENERIC_READ,
                                     FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                                     FILE_FLAG_SEQUENTIAL_SCAN, NULL);
            if (ctx->hRead == INVALID_HANDLE_VALUE) {
                failErr = L"无法打开本地文件";
                goto done;
            }
            LARGE_INTEGER sz;
            memset(&sz, 0, sizeof(sz));
            GetFileSizeEx(ctx->hRead, &sz);
            ctx->total = sz.QuadPart;
            ctx->fileLen = sz.QuadPart;
            ctx->written = sz.QuadPart;
            ctx->dlDone = true;
        } else {
            {
                HANDLE fc = CreateFileW(ctx->tmpPath.c_str(), GENERIC_WRITE,
                                        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, CREATE_ALWAYS,
                                        FILE_ATTRIBUTE_TEMPORARY, NULL);
                if (fc == INVALID_HANDLE_VALUE) {
                    failErr = L"无法创建播放缓存文件";
                    goto done;
                }
                CloseHandle(fc);
            }
            ctx->hRead = CreateFileW(ctx->tmpPath.c_str(), GENERIC_READ,
                                     FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                                     FILE_FLAG_SEQUENTIAL_SCAN, NULL);
            if (ctx->hRead == INVALID_HANDLE_VALUE) {
                ctx->cancel = true;
                ctx->dlDone = true;
                SetEvent(ctx->hCancel);
                SetEvent(ctx->hData);
                if (dl.joinable()) dl.join();
                failErr = L"无法打开播放缓存文件";
                goto done;
            }
            dl = std::thread(DownloadMain, ctx);
        }

        if (isFlac) {
            flac = drflac_open(FlacRead, FlacSeek, FlacTell, &rd, NULL);
            Log(L"[play] flac init=%d", flac ? 1 : 0);
            if (!flac) {
                ctx->cancel = true;
                ctx->dlDone = true;
                SetEvent(ctx->hCancel);
                SetEvent(ctx->hData);
                if (dl.joinable()) dl.join();
                if (ctx->cancel.load() && ctx->dlErr.load())
                    failErr = L"网络中断，无法播放";
                else
                    failErr = L"FLAC 解码失败";
                goto done;
            }
            rate = (int)flac->sampleRate;
            ch = (int)flac->channels;
        } else {
            drmp3_bool32 minit = drmp3_init(&mp3, Mp3Read, Mp3Seek, Mp3Tell, NULL, &rd, NULL);
            Log(L"[play] mp3 init=%d rate=%u ch=%u written=%lld total=%lld dlErr=%d rdpos=%lld", (int)minit,
                (unsigned)mp3.sampleRate, (unsigned)mp3.channels, (long long)ctx->written.load(),
                (long long)ctx->total.load(), ctx->dlErr.load() ? 1 : 0, (long long)rd.pos);
            if (!minit) {
                ctx->cancel = true;
                ctx->dlDone = true;
                SetEvent(ctx->hCancel);
                SetEvent(ctx->hData);
                if (dl.joinable()) dl.join();
                if (ctx->dlErr.load())
                    failErr = L"音频流打开失败（网络错误或格式不支持）";
                else
                    failErr = L"MP3 解码失败";
                goto done;
            }
            rate = (int)mp3.sampleRate;
            ch = (int)mp3.channels;
        }
        if (rate <= 0) rate = 44100;
        if (ch <= 0 || ch > 2) ch = 2;
        // 本地文件：从解码器拿真实 PCM 帧数算总时长（从文件名起播时 Song.durationSec 为 0）
        if (isLocal && rate > 0) {
            int64_t fileDurMs = 0;
            if (isFlac && flac && flac->totalPCMFrameCount > 0)
                fileDurMs = (int64_t)((double)flac->totalPCMFrameCount * 1000.0 / (double)rate);
            else if (!isFlac) {
                drmp3_uint64 fc = drmp3_get_pcm_frame_count(&mp3);
                if (fc > 0 && fc != DRMP3_UINT64_MAX)
                    fileDurMs = (int64_t)((double)fc * 1000.0 / (double)rate);
            }
            if (fileDurMs > 0) {
                std::lock_guard lk(mu_);
                if (ctx->gen == gen_) st_.durMs = fileDurMs;
            }
            Log(L"[play] local durMs=%lld rate=%d", (long long)fileDurMs, rate);
        }
        // 本地文件直接按帧 seek，不必像网络流那样靠字节估算 + 预卷丢帧
        if (isLocal && ctx->startMs > 0) {
            int64_t targetFrame = ctx->startMs * rate / 1000;
            bool seekOk = isFlac ? (drflac_seek_to_pcm_frame(flac, (drflac_uint64)targetFrame) != 0)
                                 : (drmp3_seek_to_pcm_frame(&mp3, (drmp3_uint64)targetFrame) != 0);
            Log(L"[play] local seek ms=%lld frame=%lld ok=%d", (long long)ctx->startMs,
                (long long)targetFrame, seekOk ? 1 : 0);
            if (seekOk) {
                localSeekMs = ctx->startMs;
                ctx->startMs = 0;   // 已精确跳转，跳过后面的丢帧逻辑
            }
        }
        {
            std::lock_guard lk(mu_);
            if (ctx->gen == gen_) {
                if (ctx->total.load() > 0)
                    lastTotal_ = ctx->total.load();
                if (ctx->song.durationSec <= 0 && rate > 0) {
                    // 时长未知时保持 0，进度条不可拖
                }
            } else {
                lastTotal_ = ctx->total.load() > 0 ? ctx->total.load() : lastTotal_;
            }
        }

        WAVEFORMATEX wf;
        memset(&wf, 0, sizeof(wf));
        wf.wFormatTag = WAVE_FORMAT_PCM;
        wf.nChannels = (WORD)ch;
        wf.nSamplesPerSec = (DWORD)rate;
        wf.wBitsPerSample = 16;
        wf.nBlockAlign = (WORD)(ch * 2);
        wf.nAvgBytesPerSec = (DWORD)rate * wf.nBlockAlign;

        HWAVEOUT hwo = NULL;
        MMRESULT mr = waveOutOpen(&hwo, WAVE_MAPPER, &wf, (DWORD_PTR)WaveCb, (DWORD_PTR)ctx.get(), CALLBACK_FUNCTION);
        Log(L"[play] waveOutOpen mr=%lu devs=%u rate=%d ch=%d", (unsigned long)mr, (unsigned)waveOutGetNumDevs(), rate,
            ch);
        if (mr != MMSYSERR_NOERROR) {
            ctx->cancel = true;
            SetEvent(ctx->hCancel);
            SetEvent(ctx->hData);
            if (flac) drflac_close(flac);
            if (dl.joinable()) dl.join();
            failErr = L"打开声卡失败";
            goto done;
        }
        ctx->hwo.store((void*)hwo);
        {
            std::lock_guard lk(mu_);
            waveOutSetVolume(hwo, VolumePacked(st_.volume));
        }

        {
            // 起播时间基准：临时文件内容从原文件 startByte 处开始（206 直接从该字节续传；
            // 200 被服务端忽略 Range 时下载线程丢弃前 startByte 字节，结果一致）。
            int64_t total = ctx->total.load();
            int64_t durMs = (int64_t)ctx->song.durationSec * 1000;
            int64_t baseMs = localSeekMs;
            int64_t skipFrames = 0;
            if (ctx->startMs > 0) {
                if (total > 0 && durMs > 0) baseMs = (int64_t)((double)ctx->startByte * (double)durMs / (double)total);
                int64_t skipMs = ctx->startMs - baseMs;
                if (skipMs < 0) skipMs = 0;
                skipFrames = skipMs * rate / 1000;
            }
            int64_t decodedFrames = 0;
            int next = 0;
            bool eof = false;
            // 丢弃预卷帧：字节偏移落点不精确对应帧边界，多取的那段在这里解掉并丢掉，使播放精确从目标时间开始。
            if (skipFrames > 0) {
                std::vector<short> tmpPcm((size_t)kBlockFrames * 2);
                while (skipFrames > 0 && !ctx->cancel.load()) {
                    drmp3_uint64 g = isFlac ? drflac_read_pcm_frames_s16(flac, kBlockFrames, tmpPcm.data())
                                            : drmp3_read_pcm_frames_s16(&mp3, kBlockFrames, tmpPcm.data());
                    if (g == 0) {
                        eof = true;
                        break;
                    }
                    decodedFrames += (int64_t)g;
                    skipFrames -= (int64_t)g;
                    int64_t pos = baseMs + decodedFrames * 1000 / rate;
                    std::lock_guard lk(mu_);
                    if (ctx->gen == gen_) st_.posMs = pos;
                    finalPosMs = pos;
                }
            }
            for (;;) {
                if (ctx->cancel.load()) break;
                int bi = -1;
                for (int k = 0; k < 4; k++) {
                    int i = (next + k) % 4;
                    if (ctx->blockState[i].load() != 1) {
                        bi = i;
                        next = (i + 1) % 4;
                        break;
                    }
                }
                if (bi < 0) {
                    WaitForSingleObject(ctx->hBlock, 50);
                    continue;
                }
                if (ctx->blockState[bi].load() == 2) {
                    waveOutUnprepareHeader(hwo, &ctx->hdrs[bi], sizeof(WAVEHDR));
                    ctx->blockState[bi].store(0);
                }
                short* out = ctx->pcm.data() + (size_t)bi * kBlockFrames * 2;
                drmp3_uint64 got = 0;
                if (isFlac)
                    got = drflac_read_pcm_frames_s16(flac, kBlockFrames, out);
                else
                    got = drmp3_read_pcm_frames_s16(&mp3, kBlockFrames, out);
                if (ctx->cancel.load()) break;
                if (got == 0) {
                    eof = true;
                    break;
                }
                memset(&ctx->hdrs[bi], 0, sizeof(WAVEHDR));
                ctx->hdrs[bi].lpData = (LPSTR)out;
                ctx->hdrs[bi].dwBufferLength = (DWORD)(got * (drmp3_uint64)ch * 2);
                ctx->hdrs[bi].dwUser = (DWORD_PTR)bi;
                ctx->blockState[bi].store(1);
                if (waveOutPrepareHeader(hwo, &ctx->hdrs[bi], sizeof(WAVEHDR)) != MMSYSERR_NOERROR ||
                    waveOutWrite(hwo, &ctx->hdrs[bi], sizeof(WAVEHDR)) != MMSYSERR_NOERROR) {
                    ctx->blockState[bi].store(0);
                    break;
                }
                decodedFrames += (int64_t)got;
                int64_t pos = baseMs + decodedFrames * 1000 / rate;
                {
                    std::lock_guard lk(mu_);
                    if (ctx->gen == gen_) st_.posMs = pos;
                    if (ctx->gen == gen_ && ctx->total.load() > 0) lastTotal_ = ctx->total.load();
                }
                finalPosMs = pos;
            }
            // 等队列里剩余缓冲播完（自然结束且未取消）
            if (eof && !ctx->cancel.load()) {
                for (int t = 0; t < 100; t++) {
                    bool busy = false;
                    for (int i = 0; i < 4; i++)
                        if (ctx->blockState[i].load() == 1) busy = true;
                    if (!busy) break;
                    WaitForSingleObject(ctx->hBlock, 50);
                }
            }
            if (!ctx->cancel.load() && ctx->dlErr.load() && !eof) {
                failErr = L"网络中断，播放失败";
            }
            Log(L"[play] loop end cancel=%d eof=%d dlErr=%d written=%lld total=%lld frames=%lld pos=%lld fail=%ls",
                ctx->cancel.load() ? 1 : 0, eof ? 1 : 0, ctx->dlErr.load() ? 1 : 0, (long long)ctx->written.load(),
                (long long)ctx->total.load(), (long long)decodedFrames, (long long)finalPosMs, failErr.c_str());
        }

        // 清理 waveOut
        cancelledByUser = ctx->cancel.load();
        ctx->cancel = true;
        SetEvent(ctx->hCancel);
        SetEvent(ctx->hData);
        HWAVEOUT h = (HWAVEOUT)ctx->hwo.exchange(nullptr);
        if (h) {
            waveOutReset(h);
            for (int i = 0; i < 4; i++) {
                if (ctx->blockState[i].load() == 2) waveOutUnprepareHeader(h, &ctx->hdrs[i], sizeof(WAVEHDR));
            }
            waveOutClose(h);
        }
        if (flac) drflac_close(flac);
        if (dl.joinable()) dl.join();
        if (ctx->hRead != INVALID_HANDLE_VALUE) {
            CloseHandle(ctx->hRead);
            ctx->hRead = INVALID_HANDLE_VALUE;
        }
        if (!ctx->tmpPath.empty()) DeleteFileW(ctx->tmpPath.c_str());
    }

done:
    bool stale = cancelledByUser || ctx->gen != gen_.load();
    Log(L"[play] done gen=%llu stale=%d cancel=%d err=%ls pos=%lld", (unsigned long long)ctx->gen, stale ? 1 : 0,
        cancelledByUser ? 1 : 0, failErr.c_str(), (long long)finalPosMs);
    if (!stale) {
        bool naturalEnd = failErr.empty();
        {
            std::lock_guard lk(mu_);
            if (ctx->gen == gen_) {
                st_.posMs = naturalEnd ? (st_.durMs > 0 ? st_.durMs : finalPosMs) : finalPosMs;
                st_.active = false;
                st_.playing = false;
                st_.paused = false;
                st_.err = failErr;
                st_.localPath.clear();
            }
        }
        if (naturalEnd) {
            uint64_t g = ctx->gen;
            int idx = ctx->idx;
            int n = (int)g_playList.size();
            if (idx >= 0 && n >= 1) {
                PostJob([g, idx, n]() {
                    if (g_player.Gen() != g) return;
                    if ((int)g_playList.size() != n) return;
                    if (g_player.State().active) return;
                    if (g_playMode == 1) {   // 单曲循环
                        g_player.PlayIndex(idx);
                        return;
                    }
                    int nxt = (idx + 1) % n;
                    if (g_playMode == 2 && n > 1) {   // 随机
                        int r = nxt;
                        for (int t = 0; t < 8 && r == idx; t++) r = (int)((unsigned)rand() % (unsigned)n);
                        if (r == idx) r = nxt;
                        nxt = r;
                    }
                    g_player.PlayIndex(nxt);
                });
            }
        }
    }
}
