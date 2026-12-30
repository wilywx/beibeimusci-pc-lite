// 贝贝音乐 · 轻量版 —— 纯 Win32 + GDI，C++17，静态链接。
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winhttp.h>
#include <mmsystem.h>

#include <string>
#include <vector>
#include <memory>
#include <functional>
#include <mutex>
#include <atomic>
#include <thread>
#include <cstdint>

// ---------------- 数据模型 ----------------

struct Song {
    std::wstring id;        // 曲目 rid
    std::wstring title;
    std::wstring artist;
    std::wstring album;
    int durationSec = 0;
};

struct PlaylistInfo {
    std::wstring id;
    std::wstring name;
    std::wstring nickname;
    int trackCount = 0;
    long long playCount = 0;
};

struct RankInfo {
    std::wstring id;
    std::wstring name;
};

struct PlayCtx;   // audio.cpp 内的播放上下文

// ---------------- 全局（UI 线程独占） ----------------

extern HWND g_hwnd;
extern HINSTANCE g_inst;

// 自定义消息：把闭包投递到 UI 线程执行
#define WM_APP_JOB (WM_APP + 1)

// 当前播放队列（UI 线程维护）
extern std::vector<Song> g_playList;
extern int g_playIndex;
extern int g_playMode;      // 0 顺序循环 1 单曲循环 2 随机播放
extern bool g_closeToTray;  // 点关闭按钮时最小化到托盘

// ---------------- 工具函数 (util.cpp) ----------------

std::wstring Utf8ToWide(const std::string& s);
std::string WideToUtf8(const std::wstring& s);
std::string WideToGbk(const std::wstring& s);
std::wstring GbkToWide(const std::string& s);
std::wstring TrimW(const std::wstring& s);
std::string TrimA(const std::string& s);
std::vector<std::string> SplitLines(const std::string& s);
std::wstring FormatTime(int64_t ms);            // mm:ss
std::string FormatSize(int64_t bytes);
std::wstring SanitizeFileName(const std::wstring& s);
std::string UrlEncodeJava(const std::string& utf8);   // 与 Go/Java 版本逐字节一致
std::wstring HttpGetW(const std::wstring& url, const char* ua = nullptr, int timeoutMs = 15000, DWORD* status = nullptr);
std::string HttpGetA(const std::wstring& url, const char* ua = nullptr, int timeoutMs = 15000, DWORD* status = nullptr);
std::string Base64Encode(const std::string& in);
std::string Base64Decode(const std::string& in);
bool ZlibInflate(const std::string& in, std::string& out);
std::wstring DefaultMusicDir();   // 系统「我的音乐」目录（CSIDL_MYMUSIC）

// 标准 LRC 解析（支持 offset、多时间戳、[mm:ss.x] 小数）
struct LrcLine {
    int64_t timeMs = 0;
    std::wstring text;
};
std::vector<LrcLine> ParseLrc(const std::wstring& lrc);

// 流式 HTTP GET（支持 Range 续传）
struct HttpStream {
    HINTERNET ses = nullptr, con = nullptr, req = nullptr;
    DWORD status = 0;
    int64_t contentLen = 0;
    bool Open(const std::wstring& url, int64_t rangeStart, const wchar_t* ua);
    int Read(char* buf, int n);   // >0 字节数，0 EOF，<0 错误
    void Close();
};

// ---------------- 在线曲库协议 (kw.cpp) ----------------

// 搜索歌曲；返回 false 时 error 为中文说明
bool KwSearch(const std::wstring& keyword, int page, int size, std::vector<Song>& out, std::wstring& error);
// 搜索歌单
bool KwSearchPlaylists(const std::wstring& keyword, std::vector<PlaylistInfo>& out, std::wstring& error);
// 榜单歌曲
bool KwRankSongs(const std::wstring& rankId, int page, int size, std::vector<Song>& out, std::wstring& error);
// 歌单歌曲（分页：page 从 1 开始，每页 size 首）
bool KwPlaylistSongs(const std::wstring& playlistId, int page, int size, std::vector<Song>& out, std::wstring& error);
// 取流地址；quality: 0 自动(320k→128k) 1 320k 2 128k 3 无损FLAC(2000kflac→320k)
bool KwGetStreamURL(const Song& s, int quality, std::wstring& url, std::wstring& ext, std::wstring& error);
// 歌词：mobi.s type=lyric → zlib + base64 + XOR "yeelion" → 标准 LRC 文本
bool KwGetLyric(const Song& s, std::wstring& lrcOut, std::wstring& error);
// 热搜词（mobi.s type=hot_words）
std::vector<std::wstring> KwHotWords();
// VIP 热门歌单：carSongList 接口，1-100 页随机取 20 个
std::vector<PlaylistInfo> KwVipPlaylists(int count);
// 每日推荐：飙升榜(93) 前 150 首按当天日期种子洗牌取 30（同一天固定）
std::vector<Song> KwDailyRecommend();
const std::vector<RankInfo>& KwRanks();

// ---------------- 播放器 (audio.cpp) ----------------

struct PlayerState {
    bool playing = false;   // 正在播放（未暂停）
    bool paused = false;
    bool active = false;    // 有歌曲加载/播放中
    int64_t posMs = 0;
    int64_t durMs = 0;
    std::wstring title;
    std::wstring artist;
    std::wstring err;
    int volume = 80;        // 0..100
    int trackIndex = -1;
    std::wstring localPath; // 正在播放的本地文件完整路径（空=网络播放/未播放）
};

class Player {
public:
    void Init(HWND notify);
    void Shutdown();
    // 播放 g_playList[idx]
    void PlayIndex(int idx);
    // 播放本地已下载文件（g_playList[idx]，省流量、离线可听）
    void PlayLocal(int idx, const std::wstring& filePath, int64_t startMs = 0);
    void TogglePause();
    void Stop();
    void Next();
    void Prev();
    void SeekMs(int64_t ms);
    void SetVolume(int v);
    PlayerState State();
    uint64_t Gen() const { return gen_.load(); }

private:
    void Start(int idx, int64_t startMs);
    void Kill();
    void PlayThread(std::shared_ptr<PlayCtx> ctx);
    HWND notify_ = nullptr;
    std::shared_ptr<PlayCtx> ctx_;
    std::thread th_;
    std::atomic<uint64_t> gen_{0};
    int idx_ = -1;
    int64_t lastTotal_ = 0;
    std::mutex mu_;
    PlayerState st_;
};
extern Player g_player;

// 投递闭包到 UI 线程（ui.cpp 实现）
void PostJob(std::function<void()> fn);
void RepaintAsync();

// ---------------- 下载 (download.cpp) ----------------

struct DownloadTask {
    Song song;
    int quality = 0;         // 0 自动 1 320k 2 128k 3 flac（入队时锁定）
    std::wstring source;     // 来源页：搜索 / 榜单 / 歌单
    std::atomic<int> state{0};   // 0 排队 1 下载中 2 完成 3 失败 4 已暂停
    std::atomic<int64_t> done{0};
    std::atomic<int64_t> total{0};
    std::atomic<int64_t> speed{0};   // 字节/秒
    std::atomic<bool> stop{false};       // 请求暂停或取消，下载线程轮询
    std::atomic<bool> wantPause{false};  // true=暂停，false=取消
    std::atomic<bool> running{false};    // 下载线程是否存活
    std::atomic<bool> canceled{false};
    std::wstring name;           // 由 Downloads::mu_ 保护：显示文件名
    std::wstring err;            // 由 Downloads::mu_ 保护
    int64_t lastBytes = 0;
    DWORD lastTick = 0;
};

class Downloads {
public:
    void Init(const std::wstring& dir);
    void SetDir(const std::wstring& dir);
    std::wstring Dir();
    void Add(const Song& s, int quality = 0, const wchar_t* source = nullptr);
    void ClearFinished();
    bool RemoveTask(uintptr_t token);
    void Pause(uintptr_t token);
    void Resume(uintptr_t token);
    void PauseAll();
    void ResumeAll();
    void Retry(uintptr_t token);
    void Cancel(uintptr_t token);
    // 历史记录（跨重启保存）
    struct HistoryEntry {
        std::wstring fileName;
        std::wstring source;
        int64_t size = 0;
        std::wstring time;
    };
    static std::vector<HistoryEntry> LoadHistory();
    static void SaveHistory(const std::vector<HistoryEntry>& h);
    struct View {
        uintptr_t token = 0;
        std::wstring fileName;
        std::wstring source;
        int state = 0;
        int64_t done = 0;
        int64_t total = 0;
        double speed = 0;
        std::wstring err;
    };
    std::vector<View> Snapshot();
    void Pump();   // 定时器里调用：启动排队任务、计算速度

private:
    void RunTask(std::shared_ptr<DownloadTask> t);
    std::wstring dir_;
    std::mutex mu_;
    std::vector<std::shared_ptr<DownloadTask>> tasks_;
};
extern Downloads g_downloads;

// ---------------- 配置 ----------------

std::wstring ConfigPath();
std::wstring DirOfConfig();
std::wstring LoadSetting(const wchar_t* key);
void SaveSetting(const wchar_t* key, const std::wstring& val);
void Log(const wchar_t* fmt, ...);

// ---------------- UI (ui.cpp) ----------------

void UiInit();
void UiPaint(PAINTSTRUCT& ps);
void UiOnSize(int w, int h);
void UiOnClick(int x, int y);
void UiOnRightClick(int x, int y);
void UiFocusSearch();
void UiOpenDownloadDir();
void UiOnMouseMove(int x, int y);
void UiOnMouseLeave();
void UiOnMouseUp(int x, int y);
void UiOnCaptureLost();
void UiOnWheel(int delta);
void UiOnTimer();
void UiOnJob(std::function<void()> fn);
void UiRefreshListEdit();
LRESULT UiEditProc(HWND h, UINT m, WPARAM w, LPARAM l);
void UiHandleHotkey(int vk);
void TraySetPlaying(bool playing);
