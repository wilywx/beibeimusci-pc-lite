// 界面：纯 Win32 + GDI 自绘（无第三方 UI 库）。
#include "common.h"

#include <shlobj.h>
#include <shellapi.h>
#include <cstdio>
#include <cstdarg>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <map>

// ---------------- 全局 ----------------

HWND g_hwnd = nullptr;
HINSTANCE g_inst = nullptr;
std::vector<Song> g_playList;
int g_playIndex = -1;
int g_playMode = 0;
bool g_closeToTray = true;

// ---------------- 配色与尺寸 ----------------

static const COLORREF C_BG = RGB(246, 247, 249);
static const COLORREF C_CARD = RGB(255, 255, 255);
static const COLORREF C_BORDER = RGB(228, 231, 236);
static const COLORREF C_ACCENT = RGB(45, 104, 230);
static const COLORREF C_ACCENT_SOFT = RGB(232, 240, 254);
static const COLORREF C_TEXT = RGB(28, 33, 43);
static const COLORREF C_SUB = RGB(115, 124, 140);
static const COLORREF C_TRACK = RGB(226, 230, 236);
static const COLORREF C_RED = RGB(220, 60, 60);
static const COLORREF C_GREEN = RGB(28, 150, 85);
static const COLORREF C_HEADBG = RGB(249, 250, 251);
static const COLORREF C_HOVER = RGB(233, 237, 245);
static const COLORREF C_TOAST = RGB(32, 36, 44);

static const int TOP_H = 40;
static const int BAR_H = 64;
static const int LYRIC_H = 42;

// ---------------- 状态数据（UI 线程独占） ----------------

static int g_page = 0;

static std::vector<Song> g_searchSongs;
static std::wstring g_searchNotice;
static bool g_searchLoading = false;
static int g_searchScroll = 0;
static int g_searchSeq = 0;
static std::wstring g_searchQuery;

static std::vector<Song> g_rankSongs;
static std::wstring g_rankSelId, g_rankSelName, g_rankNotice;
static bool g_rankLoading = false;
static int g_rankScroll = 0, g_rankListScroll = 0, g_rankSeq = 0;

static std::vector<Song> g_plSongs;
static std::vector<PlaylistInfo> g_pls;
static std::wstring g_plNotice, g_plSelName;
static bool g_plLoading = false, g_plsLoading = false;
static int g_plScroll = 0, g_plsScroll = 0, g_plSeq = 0, g_plsSeq = 0;

static std::wstring g_setNotice;
static std::wstring g_dlInfo;
static int g_dlScroll = 0;

static int g_nowTag = 0;   // 播放队列来自哪个列表：1 搜索 2 榜单 3 歌单

// 控件
static HWND g_editSearch = nullptr, g_editPl = nullptr, g_editDir = nullptr;
static WNDPROC g_oldEditProc = nullptr;

// 绘图对象
static HFONT g_fontBody = nullptr, g_fontSmall = nullptr, g_fontBold = nullptr, g_fontTitle = nullptr;

// 交互
struct Hit {
    RECT r;
    int id;
    int arg;
    int tag;
};
static std::vector<Hit> g_hits;
enum {
    HIT_NAV = 1,
    HIT_SEARCH_BTN,
    HIT_RANK_ITEM,
    HIT_SONG_ROW,
    HIT_SONG_DL,
    HIT_PL_SEARCH,
    HIT_PL_OPEN,
    HIT_PL_ITEM,
    HIT_PLAY,
    HIT_PREV,
    HIT_NEXT,
    HIT_PROGRESS,
    HIT_VOLUME,
    HIT_DL_CLEAR,
    HIT_DL_OPENDIR,
    HIT_DL_PAUSE_ALL,
    HIT_DL_PAUSE,
    HIT_DL_ROW,
    HIT_SET_APPLY,
    HIT_SET_BROWSE,
    HIT_SET_TRAY,
    HIT_SET_LYRICS,
    HIT_MODE,
    HIT_PAGE_ALLDL,
    HIT_SET_PLAYBR,
    HIT_SET_DLBR,
    HIT_SET_REPO
};
static RECT g_rcProgress = {0, 0, 0, 0};
static RECT g_rcVolume = {0, 0, 0, 0};
static RECT g_rcRankList = {0, 0, 0, 0};
static RECT g_rcPlsList = {0, 0, 0, 0};
static bool g_seeking = false;
static int64_t g_seekMs = 0;
static bool g_dragVol = false;
static int g_hoverId = 0;

// 滚动加载（无限滚动）：滚到底自动加载下一页，无上限
static bool g_searchMoreLoading = false, g_rankMoreLoading = false, g_plMoreLoading = false;
static bool g_searchHasMore = true, g_rankHasMore = true, g_plHasMore = true;
static int g_searchNextPage = 1, g_rankNextPage = 1, g_plNextPage = 1;
static std::wstring g_plCurId, g_plCurName;   // 当前打开的歌单
static int g_maxScroll[6] = {0, 0, 0, 0, 0, 0};     // 各列表最大滚动值（绘制时更新）

// 音质设置（0 自动 1 320k 2 128k 3 flac）
static int g_playQuality = 0;
static int g_dlQuality = 0;
static bool g_dlLyrics = true;   // 下载歌词（默认开）

// 歌词
static std::vector<LrcLine> g_lyric;
static std::wstring g_lyricSongId;
static int g_lyricState = 0;   // 0 无 1 加载中 2 已有结果（可能为空=暂无歌词）
static int g_lyricCur = -1;

// 推荐（空态展示）：今日推荐歌曲 + 推荐歌单（跟热搜走）
static std::vector<Song> g_recSongs;
static std::vector<PlaylistInfo> g_recPls;
static bool g_recSongsLoading = false;
static bool g_recPlLoading = false;
static int g_recScroll = 0, g_recPlScroll = 0;

// 下载历史（跨重启）
static std::vector<Downloads::HistoryEntry> g_dlHistory;
struct DlUiRow {
    uintptr_t token = 0;
    std::wstring fileName, source, sizeText, statusText, time;
    int state = 2, pct = 100;
    COLORREF statusColor = C_GREEN;
    bool isHist = false;
};
static std::vector<DlUiRow> g_dlRows;

// 已下载文件名集合（定时器刷新，绘制时 O(1) 查）
#include <set>
static std::set<std::wstring> g_downloadedFiles;
static DWORD g_dlCacheTick = 0;

// ---------------- 小工具 ----------------

static void FillC(HDC dc, int x, int y, int w, int h, COLORREF c) {
    if (w <= 0 || h <= 0) return;
    RECT r = {x, y, x + w, y + h};
    HBRUSH b = CreateSolidBrush(c);
    FillRect(dc, &r, b);
    DeleteObject(b);
}

static void DrawLine(HDC dc, int x1, int y1, int x2, int y2, COLORREF c) {
    HPEN p = CreatePen(PS_SOLID, 1, c);
    HPEN old = (HPEN)SelectObject(dc, p);
    MoveToEx(dc, x1, y1, NULL);
    LineTo(dc, x2, y2);
    SelectObject(dc, old);
    DeleteObject(p);
}

static void DrawBorder(HDC dc, RECT r, COLORREF c) {
    DrawLine(dc, r.left, r.top, r.right - 1, r.top, c);
    DrawLine(dc, r.left, r.bottom - 1, r.right - 1, r.bottom - 1, c);
    DrawLine(dc, r.left, r.top, r.left, r.bottom - 1, c);
    DrawLine(dc, r.right - 1, r.top, r.right - 1, r.bottom - 1, c);
}

static void DrawTxt(HDC dc, const std::wstring& s, int x, int y, int w, int h, COLORREF c, HFONT f,
                    UINT fmt = DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS) {
    if (w <= 0 || h <= 0) return;
    HFONT old = (HFONT)SelectObject(dc, f);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, c);
    RECT r = {x, y, x + w, y + h};
    DrawTextW(dc, s.c_str(), (int)s.size(), &r, fmt);
    SelectObject(dc, old);
}

static std::wstring StatusText(int state) {
    switch (state) {
        case 0: return L"排队中";
        case 1: return L"下载中";
        case 2: return L"已完成";
        case 3: return L"失败";
        case 4: return L"已暂停";
    }
    return L"";
}

// ---------------- 异步动作 ----------------

static void InvalidateAll() {
    if (g_hwnd) InvalidateRect(g_hwnd, NULL, FALSE);
}

// 临时提示（toast）：3 秒自动消失
static std::wstring g_toastText;
static DWORD g_toastUntil = 0;

static void ShowToast(const std::wstring& text) {
    g_toastText = text;
    g_toastUntil = GetTickCount() + 5000;
    InvalidateAll();
}

// 后台取一页搜索结果（第 page 页，seq 防串页）
static void SearchPage(const std::wstring& q, int page, int seq) {
    std::thread([q, page, seq]() {
        std::vector<Song> songs;
        std::wstring err;
        bool ok = KwSearch(q, page, 50, songs, err);
        PostJob([songs, err, ok, seq, page, q]() {
            if (seq != g_searchSeq) return;
            if (page <= 1)
                g_searchLoading = false;
            else
                g_searchMoreLoading = false;
            g_searchHasMore = (int)songs.size() >= 50;
            g_searchNextPage = page + 1;
            if (!ok) {
                if (page <= 1) g_searchNotice = err;
            } else {
                if (page <= 1)
                    g_searchSongs = songs;
                else
                    g_searchSongs.insert(g_searchSongs.end(), songs.begin(), songs.end());
                if (page <= 1) g_searchNotice = L"「" + q + L"」：找到 " + std::to_wstring(songs.size()) + L" 首";
            }
            InvalidateAll();
        });
    }).detach();
}

static void DoSearch() {
    if (g_searchLoading || g_searchMoreLoading) return;
    wchar_t buf[256] = {0};
    GetWindowTextW(g_editSearch, buf, 256);
    std::wstring q = TrimW(buf);
    if (q.empty()) {
        // 清空搜索：回到今日推荐空态
        g_searchSongs.clear();
        g_searchScroll = 0;
        g_searchNotice.clear();
        InvalidateAll();
        return;
    }
    g_searchQuery = q;
    g_searchLoading = true;
    g_searchNotice = L"正在搜索…";
    g_searchSongs.clear();
    g_searchScroll = 0;
    g_searchNextPage = 1;
    g_searchHasMore = true;
    g_searchMoreLoading = false;
    g_nowTag = 0;
    InvalidateAll();
    SearchPage(q, 1, ++g_searchSeq);
}

// 滚动到底：加载下一页（追加）
static void LoadMoreSearch() {
    if (g_searchMoreLoading || g_searchLoading || !g_searchHasMore || g_searchQuery.empty()) return;
    g_searchMoreLoading = true;
    InvalidateAll();
    SearchPage(g_searchQuery, g_searchNextPage, ++g_searchSeq);
}

// 后台取一页榜单结果
static void RankPage(const std::wstring& id, const std::wstring& name, int page, int seq) {
    std::thread([id, name, page, seq]() {
        std::vector<Song> songs;
        std::wstring err;
        bool ok = KwRankSongs(id, page, 50, songs, err);
        PostJob([songs, err, ok, seq, page, name]() {
            if (seq != g_rankSeq) return;
            if (page <= 1)
                g_rankLoading = false;
            else
                g_rankMoreLoading = false;
            g_rankHasMore = (int)songs.size() >= 50;
            g_rankNextPage = page + 1;
            if (!ok) {
                if (page <= 1) g_rankNotice = name + L"：" + err;
            } else {
                if (page <= 1)
                    g_rankSongs = songs;
                else
                    g_rankSongs.insert(g_rankSongs.end(), songs.begin(), songs.end());
                if (page <= 1) g_rankNotice = name + L" · " + std::to_wstring(songs.size()) + L" 首";
            }
            InvalidateAll();
        });
    }).detach();
}

static void SelectRank(int idx) {
    const auto& ranks = KwRanks();
    if (idx < 0 || idx >= (int)ranks.size()) return;
    std::wstring id = ranks[idx].id;
    std::wstring name = ranks[idx].name;
    if (g_rankLoading && g_rankSelId == id) return;
    g_rankSelId = id;
    g_rankSelName = name;
    g_rankLoading = true;
    g_rankNotice = L"正在加载「" + name + L"」…";
    g_rankSongs.clear();
    g_rankScroll = 0;
    g_rankNextPage = 1;
    g_rankHasMore = true;
    g_rankMoreLoading = false;
    g_nowTag = 0;
    InvalidateAll();
    RankPage(id, name, 1, ++g_rankSeq);
}

// 滚动到底：加载下一页
static void LoadMoreRank() {
    if (g_rankMoreLoading || g_rankLoading || !g_rankHasMore || g_rankSelId.empty()) return;
    g_rankMoreLoading = true;
    InvalidateAll();
    RankPage(g_rankSelId, g_rankSelName, g_rankNextPage, ++g_rankSeq);
}

// 后台取一页歌单歌曲
static void PlaylistPage(const std::wstring& id, const std::wstring& name, int page, int seq) {
    std::thread([id, name, page, seq]() {
        std::vector<Song> songs;
        std::wstring err;
        bool ok = KwPlaylistSongs(id, page, 50, songs, err);
        PostJob([songs, err, ok, seq, page, name]() {
            if (seq != g_plSeq) return;
            if (page <= 1)
                g_plLoading = false;
            else
                g_plMoreLoading = false;
            g_plHasMore = (int)songs.size() >= 50;
            g_plNextPage = page + 1;
            if (!ok) {
                if (page <= 1) g_plNotice = err;
            } else {
                if (page <= 1)
                    g_plSongs = songs;
                else
                    g_plSongs.insert(g_plSongs.end(), songs.begin(), songs.end());
                if (page <= 1)
                    g_plNotice = ((name.empty() ? L"歌单" : (L"歌单：" + name)) + L" · " +
                                std::to_wstring(songs.size()) + L" 首");
            }
            InvalidateAll();
        });
    }).detach();
}

static void LoadPlaylistSongs(const std::wstring& id, const std::wstring& name) {
    if (g_plLoading || g_plMoreLoading) return;
    if (id.empty()) {
        g_plNotice = L"歌单编号无效";
        InvalidateAll();
        return;
    }
    g_plCurId = id;
    g_plCurName = name;
    g_plLoading = true;
    g_plSelName = name;
    g_plNotice = L"正在加载歌单…";
    g_plSongs.clear();
    g_plScroll = 0;
    g_plNextPage = 1;
    g_plHasMore = true;
    g_plMoreLoading = false;
    g_nowTag = 0;
    InvalidateAll();
    PlaylistPage(id, name, 1, ++g_plSeq);
}

// 滚动到底：加载下一页
static void LoadMorePlaylist() {
    if (g_plMoreLoading || g_plLoading || !g_plHasMore || g_plCurId.empty()) return;
    g_plMoreLoading = true;
    InvalidateAll();
    PlaylistPage(g_plCurId, g_plCurName, g_plNextPage, ++g_plSeq);
}

static void LoadRecPls();   // forward decl

static void DoPlSearch() {
    if (g_plsLoading) return;
    wchar_t buf[256] = {0};
    GetWindowTextW(g_editPl, buf, 256);
    std::wstring q = TrimW(buf);
    if (q.empty()) {
        // 清空搜索：回到推荐空态
        g_pls.clear();
        g_plsScroll = 0;
        g_plNotice.clear();
        if (g_recPls.empty() && !g_recPlLoading) LoadRecPls();
        InvalidateAll();
        return;
    }
    g_plsLoading = true;
    g_plNotice = L"正在搜索歌单…";
    g_pls.clear();
    g_plsScroll = 0;
    int seq = ++g_plsSeq;
    InvalidateAll();
    std::thread([q, seq]() {
        std::vector<PlaylistInfo> pls;
        std::wstring err;
        bool ok = KwSearchPlaylists(q, pls, err);
        PostJob([pls, err, ok, seq]() {
            if (seq != g_plsSeq) return;
            g_plsLoading = false;
            if (!ok) {
                g_plNotice = err;
            } else {
                g_pls = pls;
                g_plNotice = L"歌单搜索：找到 " + std::to_wstring(pls.size()) + L" 个";
            }
            InvalidateAll();
        });
    }).detach();
}

static void DoPlOpenByInput() {
    wchar_t buf[256] = {0};
    GetWindowTextW(g_editPl, buf, 256);
    std::wstring q = TrimW(buf);
    LoadPlaylistSongs(q, L"");
}

static std::wstring LocalFileFor(const Song& s);   // 定义在下方（音质/本地文件区）

static void PlayFrom(int tag, int row) {
    const std::vector<Song>* list = nullptr;
    if (tag == 1)
        list = &g_searchSongs;
    else if (tag == 2)
        list = &g_rankSongs;
    else if (tag == 3)
        list = &g_plSongs;
    else if (tag == 4)
        list = &g_recSongs;
    if (!list || row < 0 || row >= (int)list->size()) return;
    g_playList = *list;
    g_playIndex = row;
    g_nowTag = tag;
    std::wstring local = LocalFileFor((*list)[row]);
    if (!local.empty())
        g_player.PlayLocal(row, local);   // 已下载：优先播本地文件
    else
        g_player.PlayIndex(row);
    InvalidateAll();
}

static void DownloadFrom(int tag, int row) {
    const std::vector<Song>* list = nullptr;
    if (tag == 1)
        list = &g_searchSongs;
    else if (tag == 2)
        list = &g_rankSongs;
    else if (tag == 3)
        list = &g_plSongs;
    else if (tag == 4)
        list = &g_recSongs;
    if (!list || row < 0 || row >= (int)list->size()) return;
    const Song& s = (*list)[row];
    if (LocalFileFor(s).empty()) {
        g_downloads.Add(s, g_dlQuality, (tag == 1) ? L"搜索" : (tag == 2 ? L"榜单" : (tag == 3 ? L"歌单" : L"推荐")));
        ShowToast(L"已加入下载队列：" + s.title);
    } else {
        ShowToast(L"已下载过：" + s.title);
    }
}

static void ApplyDir() {
    wchar_t buf[512] = {0};
    GetWindowTextW(g_editDir, buf, 512);
    std::wstring dir = TrimW(buf);
    if (dir.empty()) {
        ShowToast(L"下载目录不能为空");
        return;
    }
    while (dir.size() > 3 && (dir.back() == L'\\' || dir.back() == L'/')) dir.pop_back();
    g_downloads.SetDir(dir);
    ShowToast(L"下载目录已保存：" + dir);
}

static int CALLBACK BrowseDirCb(HWND hwnd, UINT msg, LPARAM, LPARAM data) {
    if (msg == BFFM_INITIALIZED && data) SendMessageW(hwnd, BFFM_SETSELECTIONW, TRUE, data);
    return 0;
}

// 系统目录选择对话框（SHBrowseForFolderW，Win7 可用）
static void BrowseDir() {
    wchar_t cur[512] = {0};
    GetWindowTextW(g_editDir, cur, 512);
    HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    BROWSEINFOW bi;
    memset(&bi, 0, sizeof(bi));
    bi.hwndOwner = g_hwnd;
    bi.lpszTitle = L"选择下载目录";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    bi.lpfn = BrowseDirCb;
    bi.lParam = (LPARAM)cur;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (pidl) {
        wchar_t out[MAX_PATH] = {0};
        if (SHGetPathFromIDListW(pidl, out) && out[0]) {
            SetWindowTextW(g_editDir, out);
            ApplyDir();
        }
        CoTaskMemFree(pidl);
    }
    if (SUCCEEDED(hr)) CoUninitialize();
    InvalidateAll();
}

static void CyclePlayMode() {
    g_playMode = (g_playMode + 1) % 3;
    SaveSetting(L"PlayMode", std::to_wstring(g_playMode));
    InvalidateAll();
}

static void ToggleTraySetting() {
    g_closeToTray = !g_closeToTray;
    SaveSetting(L"CloseToTray", g_closeToTray ? L"1" : L"0");
    ShowToast(g_closeToTray ? L"关闭按钮：最小化到托盘" : L"关闭按钮：直接退出");
}

static void ToggleLyricsSetting() {
    g_dlLyrics = !g_dlLyrics;
    SaveSetting(L"DownloadLyrics", g_dlLyrics ? L"1" : L"0");
    ShowToast(g_dlLyrics ? L"下载歌曲时同时保存歌词（.lrc）" : L"不再保存歌词");
}

static void NextTrack() {
    if (g_playList.empty()) return;
    if (g_playMode == 2 && g_playList.size() > 1) {
        int n = (int)g_playList.size();
        int cur = g_playIndex < 0 ? 0 : g_playIndex;
        int r = cur;
        for (int t = 0; t < 8 && r == cur; t++) r = (int)((unsigned)rand() % (unsigned)n);
        if (r == cur) r = (cur + 1) % n;
        g_playIndex = r;
        g_player.PlayIndex(r);
    } else {
        g_player.Next();
    }
    InvalidateAll();
}

static void PrevTrack() {
    if (g_playList.empty()) return;
    g_player.Prev();
    InvalidateAll();
}

// ---------------- 音质 / 本地文件 ----------------

static const wchar_t* QualityText(int q) {
    switch (q) {
        case 1: return L"320k MP3";
        case 2: return L"128k MP3";
        case 3: return L"无损 FLAC";
    }
    return L"自动（320k 优先）";
}

static int CycleQuality(int* slot, const wchar_t* key, const wchar_t* label) {
    *slot = (*slot + 1) % 4;
    SaveSetting(key, std::to_wstring(*slot));
    ShowToast(std::wstring(label) + L"音质：" + QualityText(*slot));
    return *slot;
}

// 本地已下载文件路径（mp3 / flac 任一存在即算已下载）
static std::wstring LocalFileFor(const Song& s) {
    std::wstring dir = g_downloads.Dir();
    std::wstring base = SanitizeFileName(s.artist) + L" - " + SanitizeFileName(s.title);
    std::wstring mp3 = dir + L"\\" + base + L".mp3";
    std::wstring flac = dir + L"\\" + base + L".flac";
    DWORD a = GetFileAttributesW(mp3.c_str());
    DWORD b = GetFileAttributesW(flac.c_str());
    if (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY)) return mp3;
    if (b != INVALID_FILE_ATTRIBUTES && !(b & FILE_ATTRIBUTE_DIRECTORY)) return flac;
    return L"";
}

static void RefreshDownloadedCache() {
    DWORD now = GetTickCount();
    if (now - g_dlCacheTick < 2000) return;
    g_dlCacheTick = now;
    std::wstring dir = g_downloads.Dir();
    std::set<std::wstring> files;
    std::wstring pattern = dir + L"\\*";
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pattern.c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) files.insert(fd.cFileName);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    g_downloadedFiles.swap(files);
}

static const std::vector<Song>* SongListForTag(int tag) {
    if (tag == 1) return &g_searchSongs;
    if (tag == 2) return &g_rankSongs;
    if (tag == 3) return &g_plSongs;
    if (tag == 4) return &g_recSongs;
    return nullptr;
}

static const wchar_t* SourceForTag(int tag) {
    if (tag == 1) return L"搜索";
    if (tag == 2) return L"榜单";
    if (tag == 3) return L"歌单";
    return L"推荐";
}

static void ShellShowInFolder(const std::wstring& path) {
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        ShowToast(L"文件不存在：" + path);
        return;
    }
    std::wstring args = L"/select,\"" + path + L"\"";
    ShellExecuteW(NULL, L"open", L"explorer.exe", args.c_str(), NULL, SW_SHOWNORMAL);
}

static void CopyPlainText(const std::wstring& text) {
    if (OpenClipboard(g_hwnd)) {
        EmptyClipboard();
        size_t n = (text.size() + 1) * 2;
        HGLOBAL hg = GlobalAlloc(GMEM_FIXED, n);
        if (hg) {
            memcpy(GlobalLock(hg), text.c_str(), n);
            GlobalUnlock(hg);
            SetClipboardData(CF_UNICODETEXT, hg);
        }
        CloseClipboard();
    }
    ShowToast(L"已复制歌名：" + text);
}

static void PlayLocalFileByName(const std::wstring& fileName) {
    std::wstring fp = g_downloads.Dir() + L"\\" + fileName;
    if (GetFileAttributesW(fp.c_str()) == INVALID_FILE_ATTRIBUTES) {
        ShowToast(L"文件已丢失：" + fileName);
        return;
    }
    for (int i = 0; i < (int)g_playList.size(); i++) {
        std::wstring local = LocalFileFor(g_playList[i]);
        if (!local.empty() && _wcsicmp(local.c_str(), fp.c_str()) == 0) {
            g_playIndex = i;
            g_player.PlayLocal(i, local);
            InvalidateAll();
            return;
        }
    }
    std::wstring base = fileName;
    size_t dot = base.rfind(L'.');
    if (dot != std::wstring::npos) base = base.substr(0, dot);
    Song s;
    size_t sep = base.find(L" - ");
    if (sep != std::wstring::npos) { s.artist = base.substr(0, sep); s.title = base.substr(sep + 3); }
    else s.title = base;
    g_playList.push_back(s);
    g_playIndex = (int)g_playList.size() - 1;
    g_player.PlayLocal(g_playIndex, fp);
    InvalidateAll();
}

static std::wstring FileNameOfPath(const std::wstring& path) {
    size_t slash = path.rfind(L'\\');
    return (slash == std::wstring::npos) ? path : path.substr(slash + 1);
}

static bool DeleteFilesToBin(const std::vector<std::wstring>& files, std::wstring& err) {
    if (files.empty()) return true;
    std::wstring buf;
    for (const auto& f : files) {
        buf += f;
        buf.push_back(L'\0');
    }
    buf.push_back(L'\0');
    SHFILEOPSTRUCTW op;
    memset(&op, 0, sizeof(op));
    op.hwnd = g_hwnd;
    op.wFunc = FO_DELETE;
    op.pFrom = buf.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
    int rc = SHFileOperationW(&op);
    if (rc != 0 || op.fAnyOperationsAborted) {
        err = L"删除失败（回收站错误码 " + std::to_wstring(rc) + L"）";
        return false;
    }
    return true;
}

static void ClearDownloadRecords(const std::wstring& fileName, bool alsoHistory) {
    for (const auto& v : g_downloads.Snapshot()) {
        if (v.fileName != fileName) continue;
        if (v.state == 0 || v.state == 1) g_downloads.Cancel(v.token);
        g_downloads.RemoveTask(v.token);
    }
    if (alsoHistory) {
        std::vector<Downloads::HistoryEntry> keep;
        for (const auto& e : g_dlHistory) if (e.fileName != fileName) keep.push_back(e);
        g_dlHistory.swap(keep);
        Downloads::SaveHistory(g_dlHistory);
    }
}

// 删除已下载歌曲（进回收站）：同步清任务、历史、播放队列；若正在播放则先停播。
// 返回 false = 磁盘删除失败，调用方不要继续入队重下。
static bool DeleteLocalDownload(const std::wstring& fileName, bool alsoHistory) {
    std::wstring fp = g_downloads.Dir() + L"\\" + fileName;
    std::wstring base = fileName;
    size_t dot = base.rfind(L'.');
    if (dot != std::wstring::npos) base = base.substr(0, dot);
    std::wstring lrc = g_downloads.Dir() + L"\\" + base + L".lrc";

    bool mp3Exists = GetFileAttributesW(fp.c_str()) != INVALID_FILE_ATTRIBUTES;
    bool lrcExists = GetFileAttributesW(lrc.c_str()) != INVALID_FILE_ATTRIBUTES;
    if (!mp3Exists && !lrcExists) {
        ClearDownloadRecords(fileName, alsoHistory);
        g_dlCacheTick = 0;
        RefreshDownloadedCache();
        ShowToast(L"文件已不存在，已清理记录：" + base);
        InvalidateAll();
        return true;
    }

    // 正在播放该文件：先停播，避免之后 seek 用已删路径重开而报错
    std::wstring playing = g_player.State().localPath;
    bool wasPlaying = mp3Exists && !playing.empty() && _wcsicmp(playing.c_str(), fp.c_str()) == 0;
    if (wasPlaying) g_player.Stop();

    // 删前从播放队列摘掉对应项，防止切歌切回时走网络重放
    if (mp3Exists) {
        for (int i = 0; i < (int)g_playList.size(); ) {
            std::wstring local = LocalFileFor(g_playList[i]);
            if (!local.empty() && _wcsicmp(local.c_str(), fp.c_str()) == 0) {
                g_playList.erase(g_playList.begin() + i);
                if (g_playIndex > i) g_playIndex--;
                else if (g_playIndex == i) g_playIndex = -1;
            } else ++i;
        }
    }

    std::vector<std::wstring> files;
    if (mp3Exists) files.push_back(fp);
    if (lrcExists) files.push_back(lrc);
    std::wstring err;
    if (!DeleteFilesToBin(files, err)) {
        ShowToast(err);
        return false;
    }
    ClearDownloadRecords(fileName, alsoHistory);
    g_dlCacheTick = 0;
    RefreshDownloadedCache();
    ShowToast((wasPlaying ? L"已停止播放并删除：" : L"已删除（含歌词）：") + base);
    InvalidateAll();
    return true;
}

static void RedownloadSong(int tag, int row) {
    const std::vector<Song>* list = SongListForTag(tag);
    if (!list || row < 0 || row >= (int)list->size()) return;
    const Song& s = (*list)[row];
    std::wstring local = LocalFileFor(s);
    if (!local.empty() && !DeleteLocalDownload(FileNameOfPath(local), true)) return;
    g_downloads.Add(s, g_dlQuality, SourceForTag(tag));
    ShowToast(L"已重新加入下载队列：" + s.title);
}

static void RedownloadByFileName(const std::wstring& fileName, const std::wstring& source) {
    std::wstring base = fileName;
    size_t dot = base.rfind(L'.');
    if (dot != std::wstring::npos) base = base.substr(0, dot);
    Song s;
    size_t sep = base.find(L" - ");
    if (sep != std::wstring::npos) { s.artist = base.substr(0, sep); s.title = base.substr(sep + 3); }
    else s.title = base;
    g_downloads.Add(s, g_dlQuality, source.empty() ? L"历史" : source.c_str());
    ShowToast(L"已重新加入下载队列：" + s.title);
}

// 把某列表全部歌曲入队下载（已有成品自动跳过）
// tag==3（歌单）：自动翻页取完整个歌单再入队；其它：当前分页
static void DownloadAll(int tag) {
    if (tag == 3 && !g_plCurId.empty()) {
        g_setNotice = L"正在读取整个歌单…";
        InvalidateAll();
        std::thread([id = g_plCurId]() {
            std::vector<Song> all;
            for (int p = 1; p <= 20; p++) {   // 最多 20 页 = 1000 首
                std::vector<Song> page;
                std::wstring err;
                if (!KwPlaylistSongs(id, p, 50, page, err)) break;
                for (auto& s : page) all.push_back(s);
                if ((int)page.size() < 50) break;
            }
            int added = 0, skipped = 0;
            for (const auto& s : all) {
                if (!LocalFileFor(s).empty()) {
                    skipped++;
                    continue;
                }
                g_downloads.Add(s, g_dlQuality, L"歌单");
                added++;
            }
            PostJob([added, skipped]() {
                ShowToast(L"歌单全部歌曲已加入 " + std::to_wstring(added) + L" 个下载任务（跳过已下载 " +
                          std::to_wstring(skipped) + L" 首）");
            });
        }).detach();
        return;
    }
    const std::vector<Song>* list = nullptr;
    if (tag == 1)
        list = &g_searchSongs;
    else if (tag == 2)
        list = &g_rankSongs;
    else if (tag == 3)
        list = &g_plSongs;
    else if (tag == 4)
        list = &g_recSongs;
    if (!list || list->empty()) {
        ShowToast(L"当前列表没有歌曲");
        return;
    }
    int added = 0, skipped = 0;
    const wchar_t* src = (tag == 1) ? L"搜索" : ((tag == 2) ? L"榜单" : L"推荐");
    for (const auto& s : *list) {
        if (!LocalFileFor(s).empty()) {
            skipped++;
            continue;
        }
        g_downloads.Add(s, g_dlQuality, src);
        added++;
    }
    ShowToast(L"已加入 " + std::to_wstring(added) + L" 个下载任务（" + src +
              L"，跳过已下载 " + std::to_wstring(skipped) + L" 首）");
}

// ---------------- 歌词加载 ----------------

// 严格 UTF-8 解码：非法字节直接失败，避免 GBK 中文被解成 U+FFFD 菱形乱码
static bool StrictUtf8ToWide(const std::string& s, std::wstring& out) {
    if (s.empty()) { out.clear(); return true; }
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.c_str(), (int)s.size(), nullptr, 0);
    if (n <= 0) return false;
    out.resize((size_t)n);
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.c_str(), (int)s.size(), &out[0], n);
    return true;
}

static int BadCharCount(const std::wstring& w) {
    int bad = 0;
    for (wchar_t c : w)
        if (c == 0xFFFD) bad++;
    return bad;
}

// 跟踪当前曲目：切歌时异步取歌词；按播放进度定位当前句。
static void UpdateLyricFor(const PlayerState& st) {
    int ti = st.trackIndex;
    if (ti < 0 || ti >= (int)g_playList.size() || st.title.empty()) {
        if (g_lyricSongId != L"__none__") {
            g_lyricSongId = L"__none__";
            g_lyric.clear();
            g_lyricState = 0;
            g_lyricCur = -1;
        }
        return;
    }
    const Song song = g_playList[ti];
    if (song.id != g_lyricSongId) {
        g_lyricSongId = song.id;
        g_lyric.clear();
        g_lyricState = 1;
        g_lyricCur = -1;
        std::thread([song]() {
            // 优先读本地已下载的 .lrc（与歌曲同名同目录）
            std::wstring base = SanitizeFileName(song.artist) + L" - " + SanitizeFileName(song.title);
            std::wstring lrcPath = g_downloads.Dir() + L"\\" + base + L".lrc";
            bool local = false;
            if (GetFileAttributesW(lrcPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
                FILE* lf = _wfopen(lrcPath.c_str(), L"rb");
                if (lf) {
                    std::vector<char> raw(131072);
                    size_t got = fread(raw.data(), 1, raw.size(), lf);
                    fclose(lf);
                    raw.resize(got);
                    std::string bytes(raw.data(), raw.size());
                    // 各编码分别解码，按 U+FFFD 数量最少、有效歌词行最多选优
                    std::vector<LrcLine> lines;
                    int bestBad = INT_MAX;
                    auto consider = [&](const std::wstring& text) {
                        auto cand = ParseLrc(text);
                        if (cand.empty()) return;
                        int bad = BadCharCount(text);
                        if (bad > bestBad) return;
                        if (bad == bestBad && cand.size() <= lines.size()) return;
                        bestBad = bad;
                        lines = std::move(cand);
                    };
                    // 1) UTF-16（BOM 或旧版无 BOM 的 UTF-16LE）
                    if (bytes.size() >= 4) {
                        bool le = (unsigned char)bytes[0] == 0xFF && (unsigned char)bytes[1] == 0xFE;
                        bool be = (unsigned char)bytes[0] == 0xFE && (unsigned char)bytes[1] == 0xFF;
                        bool legacyLe = false;
                        if (!le && !be && bytes.size() % 2 == 0) {
                            legacyLe = true;
                            for (size_t i = 1; i < bytes.size() && i < 64; i += 2)
                                if ((unsigned char)bytes[i] != 0) { legacyLe = false; break; }
                        }
                        if (le || be || legacyLe) {
                            size_t off = (le || be) ? 2 : 0;
                            size_t n = (bytes.size() - off) / 2;
                            std::wstring w(n, 0);
                            for (size_t i = 0; i < n; i++) {
                                unsigned char a = (unsigned char)bytes[off + i * 2];
                                unsigned char b = (unsigned char)bytes[off + i * 2 + 1];
                                w[i] = (wchar_t)(le || legacyLe ? (a | (b << 8)) : ((a << 8) | b));
                            }
                            consider(w);
                        }
                    }
                    // 2) 去 UTF-8 BOM
                    std::string u8 = bytes;
                    if (u8.size() >= 3 && (unsigned char)u8[0] == 0xEF &&
                        (unsigned char)u8[1] == 0xBB && (unsigned char)u8[2] == 0xBF)
                        u8.erase(0, 3);
                    // 3) 严格 UTF-8（合法即优先，坏字节直接判失败）
                    std::wstring strict;
                    if (StrictUtf8ToWide(u8, strict)) consider(strict);
                    // 4) GBK（当前下载的 .lrc 编码）
                    consider(GbkToWide(u8));
                    // 5) 兜底：松散 UTF-8
                    if (lines.empty()) consider(Utf8ToWide(u8));
                    if (!lines.empty()) {
                        int ls = 2;
                        PostJob([song, lines, ls]() {
                            if (g_lyricSongId != song.id) return;
                            g_lyric = lines;
                            g_lyricState = ls;
                            g_lyricCur = -1;
                            InvalidateAll();
                        });
                        local = true;
                    }
                }
            }
            if (local) return;
            std::wstring lrc, err;
            bool ok = KwGetLyric(song, lrc, err);
            auto lines = ok ? ParseLrc(lrc) : std::vector<LrcLine>();
            int ls = ok ? 2 : 3;   // 2 有歌词 3 无歌词/失败
            PostJob([song, lines, ls]() {
                if (g_lyricSongId != song.id) return;
                g_lyric = lines;
                g_lyricState = ls;
                g_lyricCur = -1;
                InvalidateAll();
            });
        }).detach();
    }
    if (!g_lyric.empty() && st.posMs >= 0) {
        int cur = -1;
        for (int i = 0; i < (int)g_lyric.size(); i++) {
            if (g_lyric[i].timeMs <= st.posMs)
                cur = i;
            else
                break;
        }
        g_lyricCur = cur;
    }
}

// ---------------- 推荐（空态） ----------------

// 每日推荐歌曲（启动加载，搜索页空态显示）
static void LoadRecSongs() {
    if (g_recSongsLoading) return;
    g_recSongsLoading = true;
    InvalidateAll();
    std::thread([]() {
        std::vector<Song> songs = KwDailyRecommend();
        PostJob([songs]() {
            g_recSongs = songs;
            g_recSongsLoading = false;
            InvalidateAll();
        });
    }).detach();
}

// 热门歌单（VIP carSongList 随机 20 条）：首次进入歌单页才加载
static void LoadRecPls() {
    if (g_recPlLoading || !g_recPls.empty()) return;
    g_recPlLoading = true;
    InvalidateAll();
    std::thread([]() {
        std::vector<PlaylistInfo> pls = KwVipPlaylists(20);
        PostJob([pls]() {
            g_recPls = pls;
            g_recPlLoading = false;
            InvalidateAll();
        });
    }).detach();
}

// ---------------- 列表绘制 ----------------

static void DrawSongTable(HDC dc, RECT area, const std::vector<Song>& songs, int tag, int& scroll,
                          const std::wstring& emptyHint, bool loading, bool moreLoading = false,
                          bool hasMore = true) {
    int w = area.right - area.left, h = area.bottom - area.top;
    if (w <= 10 || h <= 10) return;
    FillC(dc, area.left, area.top, w, h, C_CARD);
    DrawBorder(dc, area, C_BORDER);
    int hdrH = 26, rowH = 26;
    int innerX = area.left + 1, innerW = w - 2;
    int x0 = innerX + 8;
    int xTitle = innerX + 40;
    int dlW = 46, durW = 46, allW = 84;
    // 表头「时长」右边留「全部下载」的位置（右侧宽度不够就从标题/歌手/专辑列挤）
    int xDl = innerX + innerW - allW - 8;
    int xDur = xDl - durW - 4;
    int avail = xDur - xTitle - 10;
    if (avail < 180) avail = 180;
    int titleW = (int)(avail * 0.45);
    int artistW = (int)(avail * 0.27);
    int albumW = avail - titleW - artistW;
    int xArt = xTitle + titleW;
    int xAlb = xArt + artistW;

    int hy = area.top + 1;
    FillC(dc, innerX, hy, innerW, hdrH - 1, C_HEADBG);
    DrawTxt(dc, L"#", x0, hy, 30, hdrH, C_SUB, g_fontSmall);
    DrawTxt(dc, L"标题", xTitle, hy, titleW - 6, hdrH, C_SUB, g_fontSmall);
    DrawTxt(dc, L"歌手", xArt, hy, artistW - 6, hdrH, C_SUB, g_fontSmall);
    DrawTxt(dc, L"专辑", xAlb, hy, albumW - 4, hdrH, C_SUB, g_fontSmall);
    DrawTxt(dc, L"时长", xDur, hy, durW, hdrH, C_SUB, g_fontSmall);
    {
        RECT ab = {xDl, hy + 2, xDl + allW, hy + hdrH - 2};
        FillC(dc, ab.left, ab.top, allW, ab.bottom - ab.top, C_ACCENT_SOFT);
        DrawBorder(dc, ab, C_ACCENT);
        DrawTxt(dc, L"全部下载", ab.left, ab.top, allW, ab.bottom - ab.top, C_ACCENT, g_fontSmall,
                DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        g_hits.push_back({ab, HIT_PAGE_ALLDL, tag, 0});
    }
    DrawLine(dc, innerX, hy + hdrH - 1, innerX + innerW, hy + hdrH - 1, C_BORDER);

    int rowsTop = area.top + hdrH;
    int visible = (area.bottom - rowsTop - 2) / rowH;
    if (visible < 1) visible = 1;
    int n = (int)songs.size();
    int maxScroll = n > visible ? n - visible : 0;
    if (tag >= 1 && tag <= 4) g_maxScroll[tag] = maxScroll;
    if (scroll > maxScroll) scroll = maxScroll;
    if (scroll < 0) scroll = 0;
    if (n == 0) {
        DrawTxt(dc, loading ? L"正在加载…" : emptyHint, area.left, rowsTop, w, area.bottom - rowsTop - 2, C_SUB,
                g_fontBody, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        return;
    }
    for (int k = 0; k < visible; k++) {
        int i = scroll + k;
        if (i >= n) break;
        int ry = rowsTop + k * rowH;
        const Song& s = songs[i];
        bool nowPlaying = (g_nowTag == tag && g_playIndex == i && !g_playList.empty());
        if (nowPlaying) {
            FillC(dc, innerX, ry, innerW, rowH, C_ACCENT_SOFT);
            FillC(dc, innerX, ry, 3, rowH, C_ACCENT);
        } else if (k & 1) {
            FillC(dc, innerX, ry, innerW, rowH, RGB(252, 252, 253));
        }
        DrawTxt(dc, std::to_wstring(i + 1), x0, ry, 30, rowH, C_SUB, g_fontSmall);
        DrawTxt(dc, s.title, xTitle, ry, titleW - 6, rowH, nowPlaying ? C_ACCENT : C_TEXT,
                nowPlaying ? g_fontBold : g_fontBody);
        DrawTxt(dc, s.artist, xArt, ry, artistW - 6, rowH, C_SUB, g_fontBody);
        DrawTxt(dc, s.album, xAlb, ry, albumW - 4, rowH, C_SUB, g_fontBody);
        DrawTxt(dc, FormatTime((int64_t)s.durationSec * 1000), xDur, ry, durW, rowH, C_SUB, g_fontSmall);
        RECT br = {xDl + (allW - dlW) / 2, ry + 3, xDl + (allW + dlW) / 2, ry + rowH - 3};
        bool downloaded = false;
        {
            std::wstring base = SanitizeFileName(s.artist) + L" - " + SanitizeFileName(s.title);
            std::wstring mp3 = base + L".mp3", flac = base + L".flac";
            if (g_downloadedFiles.count(mp3) || g_downloadedFiles.count(flac)) downloaded = true;
        }
        FillC(dc, br.left, br.top, dlW, br.bottom - br.top, C_CARD);
        DrawBorder(dc, br, C_BORDER);
        DrawTxt(dc, downloaded ? L"已下载" : L"下载", br.left, br.top, dlW, br.bottom - br.top,
               downloaded ? C_GREEN : C_ACCENT, g_fontSmall, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        Hit hrow;
        hrow.r = {innerX, ry, xDl - 2, ry + rowH};
        hrow.id = HIT_SONG_ROW;
        hrow.arg = i;
        hrow.tag = tag;
        g_hits.push_back(hrow);
        Hit hdl;
        hdl.r = br;
        hdl.id = HIT_SONG_DL;
        hdl.arg = i;
        hdl.tag = tag;
        g_hits.push_back(hdl);
    }

    // 滚动加载提示
    if (n > 0) {
        if (moreLoading) {
            DrawTxt(dc, L"加载更多…", area.left, area.bottom - 22, w, 20, C_SUB, g_fontSmall,
                    DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        } else if (!hasMore) {
            DrawTxt(dc, L"— 已加载全部 —", area.left, area.bottom - 22, w, 20, RGB(190, 196, 206),
                    g_fontSmall, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
    }
}

// ---------------- 各页面 ----------------

static void DrawSearchPage(HDC dc, RECT b) {
    int W = b.right;
    // 输入框是子控件；按钮画在它右边
    int btnX = W - 16 - 76;
    int by = b.top + 10;
    FillC(dc, btnX - 2, by - 2, 80, 32, C_BG);   // 清掉残留
    RECT br = {btnX, by, btnX + 76, by + 28};
    FillC(dc, br.left, br.top, 76, 28, C_ACCENT);
    DrawTxt(dc, L"搜索", br.left, br.top, 76, 28, RGB(255, 255, 255), g_fontBold,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    g_hits.push_back({br, HIT_SEARCH_BTN, 0, 0});

    std::wstring notice = g_searchNotice.empty() ? L"输入歌名 / 歌手，回车或点搜索；点歌曲播放，点右侧「下载」保存" : g_searchNotice;
    DrawTxt(dc, notice, 16, b.top + 44, W - 32, 18, C_SUB, g_fontSmall);

    RECT list = {16, b.top + 68, W - 16, b.bottom - 8};
    if (g_searchSongs.empty() && !g_searchLoading && g_searchQuery.empty()) {
        // 空态：今日推荐
        DrawTxt(dc, L"今日推荐 · 每天更新（点歌曲播放）", 16, b.top + 68, W - 32, 20, C_TEXT, g_fontBold);
        RECT recList = {16, b.top + 92, W - 16, b.bottom - 8};
        DrawSongTable(dc, recList, g_recSongs, 4, g_recScroll, g_recSongsLoading ? L"正在生成今日推荐…" : L"", g_recSongsLoading);
    } else {
        DrawSongTable(dc, list, g_searchSongs, 1, g_searchScroll, L"还没有搜索结果", g_searchLoading,
                      g_searchMoreLoading, g_searchHasMore);
    }
}

static void DrawRankPage(HDC dc, RECT b) {
    const auto& ranks = KwRanks();
    RECT left = {16, b.top + 10, 16 + 168, b.bottom - 8};
    g_rcRankList = left;
    FillC(dc, left.left, left.top, left.right - left.left, left.bottom - left.top, C_CARD);
    DrawBorder(dc, left, C_BORDER);
    int rowH = 26;
    int innerX = left.left + 1, innerW = left.right - left.left - 2;
    int visible = (left.bottom - left.top - 4) / rowH;
    if (visible < 1) visible = 1;
    int n = (int)ranks.size();
    int maxScroll = n > visible ? n - visible : 0;
    if (g_rankListScroll > maxScroll) g_rankListScroll = maxScroll;
    if (g_rankListScroll < 0) g_rankListScroll = 0;
    for (int k = 0; k < visible; k++) {
        int i = g_rankListScroll + k;
        if (i >= n) break;
        int ry = left.top + 1 + k * rowH;
        bool sel = (ranks[i].id == g_rankSelId);
        if (sel) FillC(dc, innerX, ry, innerW, rowH, C_ACCENT_SOFT);
        DrawTxt(dc, ranks[i].name, innerX + 10, ry, innerW - 14, rowH, sel ? C_ACCENT : C_TEXT,
                sel ? g_fontBold : g_fontBody);
        g_hits.push_back({{innerX, ry, innerX + innerW, ry + rowH}, HIT_RANK_ITEM, i, 0});
    }
    int rx = left.right + 10;
    std::wstring notice = g_rankNotice.empty() ? L"选择左侧榜单" : g_rankNotice;
    DrawTxt(dc, notice, rx, b.top + 10, b.right - rx - 16, 20, C_SUB, g_fontSmall);
    RECT list = {rx, b.top + 34, b.right - 16, b.bottom - 8};
    DrawSongTable(dc, list, g_rankSongs, 2, g_rankScroll, L"选择左侧榜单查看歌曲", g_rankLoading,
                  g_rankMoreLoading, g_rankHasMore);
}

static void DrawPlaylistPage(HDC dc, RECT b) {
    int W = b.right;
    int by = b.top + 10;
    int btn2W = 56, btn1W = 84;
    int btn2X = W - 16 - btn2W;
    int btn1X = btn2X - 8 - btn1W;
    std::wstring notice = g_plNotice.empty() ? L"输入关键词搜歌单，或粘贴歌单编号后点「打开」；点歌单或歌曲即可播放" : g_plNotice;
    DrawTxt(dc, notice, 16, b.top + 44, W - 32, 18, C_SUB, g_fontSmall);

    // 歌单搜索 / 打开按钮
    RECT b1 = {btn1X, by, btn1X + btn1W, by + 28};
    FillC(dc, b1.left, b1.top, btn1W, 28, C_ACCENT);
    DrawTxt(dc, L"搜索歌单", b1.left, b1.top, btn1W, 28, RGB(255, 255, 255), g_fontBold,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    g_hits.push_back({b1, HIT_PL_SEARCH, 0, 0});
    RECT b2 = {btn2X, by, btn2X + btn2W, by + 28};
    FillC(dc, b2.left, b2.top, btn2W, 28, C_CARD);
    DrawBorder(dc, b2, C_BORDER);
    DrawTxt(dc, L"打开", b2.left, b2.top, btn2W, 28, C_TEXT, g_fontBody, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    g_hits.push_back({b2, HIT_PL_OPEN, 0, 0});

    // 歌单列表
    int plTop = b.top + 68;
    int plH = 200;
    if (plTop + plH > b.bottom - 120) plH = std::max<int>(60, (int)(b.bottom - 120 - plTop));
    RECT plArea = {16, plTop, W - 16, plTop + plH};
    g_rcPlsList = plArea;
    FillC(dc, plArea.left, plArea.top, plArea.right - plArea.left, plArea.bottom - plArea.top, C_CARD);
    DrawBorder(dc, plArea, C_BORDER);
    {
        int rowH = 26;
        int innerX = plArea.left + 1, innerW = plArea.right - plArea.left - 2;
        int n = (int)g_pls.size();
        int visible = (plArea.bottom - plArea.top - 2) / rowH;
        if (visible < 1) visible = 1;
        int maxScroll = n > visible ? n - visible : 0;
        if (g_plsScroll > maxScroll) g_plsScroll = maxScroll;
        if (g_plsScroll < 0) g_plsScroll = 0;
        if (n == 0) {
            const std::vector<PlaylistInfo>* src = nullptr;
            if (g_recPlLoading && g_pls.empty())
                DrawTxt(dc, L"正在加载热门歌单…", plArea.left, plArea.top, plArea.right - plArea.left,
                        plArea.bottom - plArea.top, C_SUB, g_fontBody, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            else if (g_recPls.empty())
                DrawTxt(dc, L"还没有歌单，输入关键词后点「搜索歌单」", plArea.left, plArea.top,
                        plArea.right - plArea.left, plArea.bottom - plArea.top, C_SUB, g_fontBody,
                        DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            else
                src = &g_recPls;
            if (src) {
                int recN = (int)src->size();
                int maxRec = recN > visible ? recN - visible : 0;
                if (g_recPlScroll > maxRec) g_recPlScroll = maxRec;
                if (g_recPlScroll < 0) g_recPlScroll = 0;
                for (int k = 0; k < visible; k++) {
                    int i = g_recPlScroll + k;
                    if (i >= recN) break;
                    int ry = plArea.top + 1 + k * rowH;
                    if (k & 1) FillC(dc, innerX, ry, innerW, rowH, RGB(252, 252, 253));
                    const PlaylistInfo& p = (*src)[i];
                    DrawTxt(dc, p.name, innerX + 10, ry, innerW - 240, rowH, C_TEXT, g_fontBody);
                    if (p.nickname.size()) DrawTxt(dc, p.nickname, innerX + innerW - 320, ry, 120, rowH, C_SUB, g_fontSmall);
                    if (p.playCount > 0) {
                        std::wstring pc;
                        if (p.playCount >= 10000)
                            pc = std::to_wstring(p.playCount / 10000) + L"万";
                        else
                            pc = std::to_wstring(p.playCount);
                        DrawTxt(dc, pc + L" 播放", innerX + innerW - 190, ry, 100, rowH, C_SUB,
                                g_fontSmall);
                    }
                    if (p.trackCount > 0)
                        DrawTxt(dc, std::to_wstring(p.trackCount) + L" 首", innerX + innerW - 84, ry, 70, rowH, C_SUB,
                                g_fontSmall);
                    g_hits.push_back({{innerX, ry, innerX + innerW, ry + rowH}, HIT_PL_ITEM, i, 5});
                }
            }
        }
        for (int k = 0; k < visible && g_pls.empty() == false; k++) {
            int i = g_plsScroll + k;
            if (i >= n) break;
            int ry = plArea.top + 1 + k * rowH;
            if (k & 1) FillC(dc, innerX, ry, innerW, rowH, RGB(252, 252, 253));
            const PlaylistInfo& p = g_pls[i];
            DrawTxt(dc, p.name, innerX + 10, ry, innerW - 240, rowH, C_TEXT, g_fontBody);
            if (p.nickname.size()) DrawTxt(dc, p.nickname, innerX + innerW - 320, ry, 120, rowH, C_SUB, g_fontSmall);
            if (p.playCount > 0) {
                std::wstring pc;
                if (p.playCount >= 10000)
                    pc = std::to_wstring(p.playCount / 10000) + L"万";
                else
                    pc = std::to_wstring(p.playCount);
                DrawTxt(dc, pc + L" 播放", innerX + innerW - 190, ry, 100, rowH, C_SUB,
                        g_fontSmall);
            }
            if (p.trackCount > 0)
                DrawTxt(dc, std::to_wstring(p.trackCount) + L" 首", innerX + innerW - 84, ry, 70, rowH, C_SUB,
                        g_fontSmall);
            g_hits.push_back({{innerX, ry, innerX + innerW, ry + rowH}, HIT_PL_ITEM, i, 0});
        }
    }

    RECT list = {16, plArea.bottom + 8, W - 16, b.bottom - 8};
    DrawSongTable(dc, list, g_plSongs, 3, g_plScroll, L"点歌单或粘贴编号打开歌曲列表", g_plLoading,
                  g_plMoreLoading, g_plHasMore);
}

static void DrawDownloadPage(HDC dc, RECT b) {
    int W = b.right;
    std::wstring dir = g_downloads.Dir();
    auto tasks = g_downloads.Snapshot();
    bool anyActive = false;
    for (const auto& t : tasks) if (t.state == 0 || t.state == 1) { anyActive = true; break; }

    int totalTasks = (int)tasks.size(), doneTasks = 0;
    for (const auto& t : tasks) if (t.state == 2) doneTasks++;
    std::wstring progText;
    if (totalTasks > 0)
        progText = (doneTasks >= totalTasks)
            ? (L"已完成 " + std::to_wstring(doneTasks) + L" / " + std::to_wstring(totalTasks))
            : (L"下载中 " + std::to_wstring(doneTasks) + L" / " + std::to_wstring(totalTasks));
    DrawTxt(dc, L"下载目录：" + dir, 16, b.top + 10, W - 16 - 452, 24, C_SUB, g_fontSmall);
    if (!progText.empty())
        DrawTxt(dc, progText, W - 16 - 320 - 112, b.top + 10, 104, 24, C_ACCENT, g_fontSmall,
                DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    RECT br2 = {W - 16 - 96, b.top + 8, W - 16, b.top + 34};
    FillC(dc, br2.left, br2.top, 96, 26, C_CARD);
    DrawBorder(dc, br2, C_BORDER);
    DrawTxt(dc, L"清空已完成", br2.left, br2.top, 96, 26, C_TEXT, g_fontSmall,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    g_hits.push_back({br2, HIT_DL_CLEAR, 0, 0});
    RECT pa = {br2.left - 8 - 96, b.top + 8, br2.left - 8, b.top + 34};
    FillC(dc, pa.left, pa.top, 96, 26, C_ACCENT_SOFT);
    DrawBorder(dc, pa, C_ACCENT);
    DrawTxt(dc, anyActive ? L"全部暂停" : L"全部继续", pa.left, pa.top, 96, 26, C_ACCENT, g_fontSmall,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    g_hits.push_back({pa, HIT_DL_PAUSE_ALL, 0, 0});
    RECT od = {pa.left - 8 - 96, b.top + 8, pa.left - 8, b.top + 34};
    FillC(dc, od.left, od.top, 96, 26, C_CARD);
    DrawBorder(dc, od, C_BORDER);
    DrawTxt(dc, L"打开目录", od.left, od.top, 96, 26, C_TEXT, g_fontSmall,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    g_hits.push_back({od, HIT_DL_OPENDIR, 0, 0});

    RECT area = {16, b.top + 44, W - 16, b.bottom - 8};
    int w = area.right - area.left, h = area.bottom - area.top;
    if (w <= 10 || h <= 10) { g_dlRows.clear(); return; }
    FillC(dc, area.left, area.top, w, h, C_CARD);
    DrawBorder(dc, area, C_BORDER);

    // 单栏列表：当前任务 + 持久化的历史记录（按文件名去重），共用一套行与滚轮
    g_dlRows.clear();
    std::set<std::wstring> inTasks;
    for (const auto& t : tasks) {
        DlUiRow r;
        r.token = t.token;
        r.fileName = t.fileName;
        r.source = t.source;
        r.state = t.state;
        int pct = 0;
        if (t.total > 0) pct = (int)((double)t.done * 100.0 / (double)t.total);
        if (pct < 0) pct = 0;
        if (pct > 100) pct = 100;
        if (t.state == 2) pct = 100;
        r.pct = pct;
        if (t.state == 1) {
            r.sizeText = Utf8ToWide(FormatSize(t.done));
            if (t.total > 0) r.sizeText += L" / " + Utf8ToWide(FormatSize(t.total));
            if (t.speed > 0) r.sizeText += L"  " + Utf8ToWide(FormatSize((int64_t)t.speed)) + L"/s";
        } else if (t.state == 2) {
            r.sizeText = Utf8ToWide(FormatSize(t.done));
        }
        r.statusText = (t.state == 3) ? (t.err.empty() ? L"失败" : t.err) : StatusText(t.state);
        r.statusColor = (t.state == 2) ? C_GREEN : (t.state == 3 ? C_RED :
                        (t.state == 4 ? RGB(150, 110, 30) : C_ACCENT));
        inTasks.insert(r.fileName);
        g_dlRows.push_back(std::move(r));
    }
    for (const auto& e : g_dlHistory) {
        if (inTasks.count(e.fileName)) continue;
        bool exists = GetFileAttributesW((g_downloads.Dir() + L"\\" + e.fileName).c_str()) != INVALID_FILE_ATTRIBUTES;
        DlUiRow r;
        r.fileName = e.fileName;
        r.source = e.source;
        r.state = exists ? 2 : 3;
        r.pct = exists ? 100 : 0;
        r.sizeText = exists ? Utf8ToWide(FormatSize(e.size)) : L"";
        r.statusText = exists ? L"已完成" : L"文件已丢失";
        r.statusColor = exists ? C_GREEN : C_RED;
        r.time = e.time;
        r.isHist = true;
        g_dlRows.push_back(std::move(r));
    }

    int rowH = 40;
    int innerX = area.left + 1, innerW = w - 2;
    int visible = (h - 4) / rowH;
    if (visible < 1) visible = 1;
    if (g_dlRows.empty()) {
        g_maxScroll[5] = 0;
        g_dlScroll = 0;
        DrawTxt(dc, L"暂无下载任务：在搜索 / 榜单 / 歌单列表点「下载」", area.left, area.top, w, h, C_SUB, g_fontBody,
                DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        return;
    }
    int n = (int)g_dlRows.size();
    int maxScroll = n > visible ? n - visible : 0;
    g_maxScroll[5] = maxScroll;
    if (g_dlScroll > maxScroll) g_dlScroll = maxScroll;
    if (g_dlScroll < 0) g_dlScroll = 0;
    int right = innerX + innerW;
    int nameW = innerW - 642;
    if (nameW < 40) nameW = 40;
    for (int k = 0; k < visible; k++) {
        int i = g_dlScroll + k;
        if (i >= n) break;
        const DlUiRow& r = g_dlRows[i];
        int ry = area.top + 2 + k * rowH;
        if (k & 1) FillC(dc, innerX, ry, innerW, rowH, RGB(250, 251, 253));
        // 文件名（加粗）
        DrawTxt(dc, r.fileName, innerX + 12, ry, nameW, rowH, C_TEXT, g_fontBold);
        // 来源
        if (!r.source.empty())
            DrawTxt(dc, r.source, right - 634, ry, 62, rowH, RGB(150, 158, 172), g_fontSmall,
                    DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        // 进度条
        int px = right - 566, pw = 108;
        int py = ry + rowH / 2 - 4;
        FillC(dc, px, py, pw, 8, C_TRACK);
        FillC(dc, px, py, pw * r.pct / 100, 8, r.state == 3 ? C_RED : C_ACCENT);
        // 百分比
        std::wstring pctText = (r.state == 3) ? L"失败" : (std::to_wstring(r.pct) + L"%");
        DrawTxt(dc, pctText, right - 452, ry, 52, rowH, r.state == 3 ? C_RED : (r.state == 2 ? C_GREEN : C_ACCENT),
                g_fontBold);
        // 大小 / 速度
        DrawTxt(dc, r.sizeText, right - 396, ry, 142, rowH, C_SUB, g_fontSmall);
        // 状态
        DrawTxt(dc, r.statusText, right - 250, ry, 96, rowH, r.statusColor, g_fontBold,
                DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        // 时间
        if (!r.time.empty())
            DrawTxt(dc, r.time, right - 150, ry, 74, rowH, RGB(150, 158, 172), g_fontSmall,
                    DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        // 行操作按钮：暂停 / 继续 / 重试
        std::wstring action;
        if (!r.isHist) {
            if (r.state == 0 || r.state == 1) action = L"暂停";
            else if (r.state == 4) action = L"继续";
            else if (r.state == 3) action = L"重试";
        }
        RECT ab = {right - 72, ry + 6, right - 8, ry + rowH - 6};
        if (!action.empty()) {
            FillC(dc, ab.left, ab.top, ab.right - ab.left, ab.bottom - ab.top, C_ACCENT_SOFT);
            DrawBorder(dc, ab, C_ACCENT);
            DrawTxt(dc, action, ab.left, ab.top, ab.right - ab.left, ab.bottom - ab.top, C_ACCENT, g_fontSmall,
                    DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            g_hits.push_back({ab, HIT_DL_PAUSE, i, 0});
        }
        g_hits.push_back({{innerX, ry, ab.left - 2, ry + rowH}, HIT_DL_ROW, i, 0});
    }
}

static void DrawSettingsPage(HDC dc, RECT b) {
    int W = b.right;
    int y = b.top + 12;
    DrawTxt(dc, L"下载目录", 16, y, 70, 26, C_TEXT, g_fontBold);
    // 按钮：应用 / 浏览…（EDIT 子控件在两者之间）
    int applyX = W - 16 - 56;
    int browseX = applyX - 8 - 68;
    RECT br = {applyX, y, applyX + 56, y + 26};
    FillC(dc, br.left, br.top, 56, 26, C_ACCENT);
    DrawTxt(dc, L"应用", br.left, br.top, 56, 26, RGB(255, 255, 255), g_fontBody,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    g_hits.push_back({br, HIT_SET_APPLY, 0, 0});
    RECT bb = {browseX, y, browseX + 68, y + 26};
    FillC(dc, bb.left, bb.top, 68, 26, C_CARD);
    DrawBorder(dc, bb, C_BORDER);
    DrawTxt(dc, L"浏览…", bb.left, bb.top, 68, 26, C_TEXT, g_fontBody, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    g_hits.push_back({bb, HIT_SET_BROWSE, 0, 0});
    y += 40;

    // 关闭行为
    DrawTxt(dc, L"关闭按钮", 16, y, 70, 26, C_TEXT, g_fontBold);
    {
        std::wstring txt = g_closeToTray ? L"最小化到托盘，继续播放" : L"直接退出程序";
        int tw = 176;
        RECT tb = {86, y, 86 + tw, y + 26};
        FillC(dc, tb.left, tb.top, tw, 26, C_CARD);
        DrawBorder(dc, tb, C_BORDER);
        DrawTxt(dc, txt, tb.left, tb.top, tw, 26, C_TEXT, g_fontSmall, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        g_hits.push_back({tb, HIT_SET_TRAY, 0, 0});
    }
    y += 34;
    DrawTxt(dc, L"下载歌词", 16, y, 70, 26, C_TEXT, g_fontBold);
    {
        std::wstring txt = g_dlLyrics ? L"是（.lrc 与歌曲同名）" : L"否";
        int tw = 176;
        RECT tb = {86, y, 86 + tw, y + 26};
        FillC(dc, tb.left, tb.top, tw, 26, C_CARD);
        DrawBorder(dc, tb, C_BORDER);
        DrawTxt(dc, txt, tb.left, tb.top, tw, 26, C_TEXT, g_fontSmall, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        g_hits.push_back({tb, HIT_SET_LYRICS, 0, 0});
    }
    y += 40;

    // 播放音质 / 下载音质（点按钮循环切换）
    DrawTxt(dc, L"播放音质", 16, y, 70, 26, C_TEXT, g_fontBold);
    {
        std::wstring txt = std::wstring(QualityText(g_playQuality)) + L"  ▸";
        RECT pb = {86, y, 262, y + 26};
        FillC(dc, pb.left, pb.top, 176, 26, C_CARD);
        DrawBorder(dc, pb, C_BORDER);
        DrawTxt(dc, txt, pb.left, pb.top, 176, 26, C_TEXT, g_fontSmall, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        g_hits.push_back({pb, HIT_SET_PLAYBR, 0, 0});
    }
    y += 34;
    DrawTxt(dc, L"下载音质", 16, y, 70, 26, C_TEXT, g_fontBold);
    {
        std::wstring txt = std::wstring(QualityText(g_dlQuality)) + L"  ▸";
        RECT pb = {86, y, 262, y + 26};
        FillC(dc, pb.left, pb.top, 176, 26, C_CARD);
        DrawBorder(dc, pb, C_BORDER);
        DrawTxt(dc, txt, pb.left, pb.top, 176, 26, C_TEXT, g_fontSmall, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        g_hits.push_back({pb, HIT_SET_DLBR, 0, 0});
    }
    y += 40;

    // 开源地址（可点击打开）+ 版本号，放在说明文字之前确保默认窗口可见
    {
        RECT lr = {16, y, 436, y + 22};
        DrawTxt(dc, L"开源地址：github.com/wilywx/beibeimusci-pc-lite", lr.left, lr.top,
                lr.right - lr.left, lr.bottom - lr.top, C_ACCENT, g_fontSmall,
                DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        g_hits.push_back({lr, HIT_SET_REPO, 0, 0});
        DrawTxt(dc, L"贝贝音乐 · 轻量版 V5", W - 16 - 150, y, 150, 22, RGB(170, 175, 185),
                g_fontSmall, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        y += 28;
    }

    if (!g_setNotice.empty()) {
        DrawTxt(dc, g_setNotice, 16, y, W - 32, 18, C_SUB, g_fontSmall);
        y += 24;
    }
    const wchar_t* lines[] = {
        L"默认下载目录：系统「我的音乐」；下载文件名「歌手 - 标题.ext」。",
        L"音质：播放 / 下载各可设「自动 / 320k / 128k / 无损 FLAC」，点按钮循环切换。",
        L"歌词：下载歌曲时默认同时保存 .lrc（与歌曲同名同目录），可在上方开关。",
        L"列表滚动到底自动加载下一页；表头「全部下载」把当前列表全部歌曲入队。",
        L"已下载的歌显示绿色「已下载」；右键歌曲：本地播放 / 打开文件夹 / 删除本地文件 / 重新下载 / 复制歌名。",
        L"下载页：每行可暂停 / 继续 / 重试，顶部可全部暂停或继续、清空已完成、打开目录，右键行可打开文件夹 / 删除 / 取消。",
        L"快捷键：空格 播放/暂停，← → 快退/快进 5 秒，Alt+← → 切歌，↑ ↓ 音量，Ctrl+F 搜索，Ctrl+L 下载目录。",
        L"播放器栏滚轮调音量；点关闭最小化到托盘，左键恢复、右键退出；窗口位置自动记忆。",
        L"在线曲库：搜索 / 榜单 / 歌单 / 播放 / 歌词，无需登录；单 exe 无运行时。",
    };
    for (auto* line : lines) {
        DrawTxt(dc, line, 16, y, W - 32, 20, C_SUB, g_fontSmall);
        y += 26;
    }
}

// ---------------- 顶栏 / 播放条 ----------------

static void DrawTopBar(HDC dc, int W) {
    FillC(dc, 0, 0, W, TOP_H, C_CARD);
    DrawLine(dc, 0, TOP_H - 1, W, TOP_H - 1, C_BORDER);
    DrawTxt(dc, L"贝贝音乐", 14, 0, 92, TOP_H, C_ACCENT, g_fontTitle);
    static const wchar_t* names[5] = {L"搜索", L"榜单", L"歌单", L"下载", L"设置"};
    int x = 128, itemW = 62;
    for (int i = 0; i < 5; i++) {
        bool active = (g_page == i);
        DrawTxt(dc, names[i], x, 0, itemW, TOP_H, active ? C_ACCENT : C_SUB, active ? g_fontBold : g_fontBody,
                DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        if (active) FillC(dc, x + 14, TOP_H - 3, itemW - 28, 3, C_ACCENT);
        g_hits.push_back({{x, 0, x + itemW, TOP_H}, HIT_NAV, i, 0});
        x += itemW;
    }
    DrawTxt(dc, L"在线音乐 · 轻量版", W - 172, 0, 156, TOP_H, RGB(175, 180, 190), g_fontSmall,
            DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
}

// ---------------- 歌词栏 ----------------

static const wchar_t* PlayModeText() {
    switch (g_playMode) {
        case 1: return L"单曲";
        case 2: return L"随机";
    }
    return L"顺序";
}

static void DrawLyricBar(HDC dc, int ly, int W, const PlayerState& st) {
    FillC(dc, 0, ly, W, LYRIC_H, RGB(250, 251, 253));
    DrawLine(dc, 0, ly, W, ly, C_BORDER);
    std::wstring l1, l2;
    COLORREF c1 = C_SUB;
    bool active = !st.title.empty();
    if (active) {
        if (g_lyricState == 1) {
            l1 = L"歌词加载中…";
        } else if (g_lyric.empty()) {
            l1 = L"暂无歌词";
        } else {
            int cur = g_lyricCur;
            if (cur < 0) {
                l1 = g_lyric[0].text;
                if (g_lyric.size() > 1) l2 = g_lyric[1].text;
            } else {
                l1 = g_lyric[cur].text;
                if (cur + 1 < (int)g_lyric.size()) l2 = g_lyric[cur + 1].text;
            }
            c1 = C_ACCENT;
        }
    }
    int cx = 16, cw = W - 32;
    DrawTxt(dc, l1, cx, ly + 1, cw, 21, c1, (active && !g_lyric.empty()) ? g_fontBold : g_fontSmall,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    DrawTxt(dc, l2, cx, ly + 21, cw, 19, C_SUB, g_fontSmall,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
}

// ---------------- 播放条 ----------------

// 4 倍超采样绘制上一首 / 播放暂停 / 下一首（GDI 无抗锯齿，画大到 4 倍位图再 HALFTONE 缩小）
static void DrawControlsAA(HDC dc, int x0, int y0, int w, int h, const PlayerState& st, int cxMode, int cxPrev,
                           int cxPlay, int cxNext) {
    const int S = 4;
    HDC scr = GetDC(NULL);
    HDC m = CreateCompatibleDC(scr);
    HBITMAP bmp = CreateCompatibleBitmap(scr, w * S, h * S);
    ReleaseDC(NULL, scr);
    if (!m || !bmp) {
        if (bmp) DeleteObject(bmp);
        if (m) DeleteDC(m);
        return;
    }
    HGDIOBJ old = SelectObject(m, bmp);
    FillC(m, 0, 0, w * S, h * S, C_CARD);
    int cy = y0 + h / 2;
    auto X = [&](int x) { return (x - x0) * S; };
    auto Y = [&](int y) { return (y - y0) * S; };
    auto circle = [&](int cx, int cyy, int r, COLORREF c) {
        HBRUSH b = CreateSolidBrush(c);
        HGDIOBJ ob = SelectObject(m, b);
        HGDIOBJ op = SelectObject(m, GetStockObject(NULL_PEN));
        Ellipse(m, X(cx - r), Y(cyy - r), X(cx + r), Y(cyy + r));
        SelectObject(m, ob);
        SelectObject(m, op);
        DeleteObject(b);
    };
    auto roundRect = [&](int x, int y, int ww, int hh, int r, COLORREF c) {
        HBRUSH b = CreateSolidBrush(c);
        HGDIOBJ ob = SelectObject(m, b);
        HGDIOBJ op = SelectObject(m, GetStockObject(NULL_PEN));
        RoundRect(m, X(x), Y(y), X(x + ww), Y(y + hh), r * S, r * S);
        SelectObject(m, ob);
        SelectObject(m, op);
        DeleteObject(b);
    };
    auto tri = [&](int ax, int ay, int bx, int by, int cx, int cyy, COLORREF c) {
        HBRUSH b = CreateSolidBrush(c);
        HGDIOBJ ob = SelectObject(m, b);
        HGDIOBJ op = SelectObject(m, GetStockObject(NULL_PEN));
        POINT p[3] = {{X(ax), Y(ay)}, {X(bx), Y(by)}, {X(cx), Y(cyy)}};
        Polygon(m, p, 3);
        SelectObject(m, ob);
        SelectObject(m, op);
        DeleteObject(b);
    };

    if (g_hoverId == HIT_MODE) roundRect(cxMode - 22, cy - 13, 44, 26, 6, C_HOVER);
    if (g_hoverId == HIT_PREV) circle(cxPrev, cy, 18, C_HOVER);
    if (g_hoverId == HIT_NEXT) circle(cxNext, cy, 18, C_HOVER);

    COLORREF icon = RGB(80, 88, 104);
    // 上一首：竖条 + 左向三角
    roundRect(cxPrev - 11, cy - 8, 3, 16, 1, icon);
    tri(cxPrev + 10, cy - 8, cxPrev + 10, cy + 8, cxPrev - 5, cy, icon);
    // 下一首：右向三角 + 竖条
    tri(cxNext - 10, cy - 8, cxNext - 10, cy + 8, cxNext + 5, cy, icon);
    roundRect(cxNext + 8, cy - 8, 3, 16, 1, icon);

    // 播放 / 暂停圆钮
    bool has = st.active || st.playing || st.paused;
    COLORREF cPlay = has ? C_ACCENT : RGB(206, 211, 220);
    if (g_hoverId == HIT_PLAY && has) cPlay = RGB(36, 90, 208);
    circle(cxPlay, cy, 19, cPlay);
    if (st.playing && !st.paused) {
        roundRect(cxPlay - 7, cy - 8, 5, 16, 2, RGB(255, 255, 255));
        roundRect(cxPlay + 2, cy - 8, 5, 16, 2, RGB(255, 255, 255));
    } else {
        tri(cxPlay - 5, cy - 9, cxPlay - 5, cy + 9, cxPlay + 9, cy, RGB(255, 255, 255));
    }

    SetStretchBltMode(dc, HALFTONE);
    SetBrushOrgEx(dc, 0, 0, NULL);
    StretchBlt(dc, x0, y0, w, h, m, 0, 0, w * S, h * S, SRCCOPY);
    SelectObject(m, old);
    DeleteObject(bmp);
    DeleteDC(m);
}

// 圆点滑块（进度 / 音量）
static void DrawKnob(HDC dc, int cx, int cy, int r, COLORREF ring) {
    HBRUSH wb = CreateSolidBrush(RGB(255, 255, 255));
    HPEN p = CreatePen(PS_SOLID, 2, ring);
    HPEN op = (HPEN)SelectObject(dc, p);
    HBRUSH ob = (HBRUSH)SelectObject(dc, wb);
    Ellipse(dc, cx - r, cy - r, cx + r, cy + r);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(wb);
    DeleteObject(p);
}

static void DrawPlayerBar(HDC dc, int W, int H) {
    int y = H - BAR_H;
    PlayerState st = g_player.State();

    DrawLyricBar(dc, y - LYRIC_H, W, st);

    FillC(dc, 0, y, W, BAR_H, C_CARD);
    DrawLine(dc, 0, y, W, y, C_BORDER);

    // 曲目信息
    std::wstring title = st.title.empty() ? L"未在播放" : st.title;
    DrawTxt(dc, title, 16, y + 8, 200, 24, C_TEXT, g_fontBold);
    std::wstring sub = st.title.empty() ? L"点列表里的歌曲开始播放" : st.artist;
    COLORREF subc = C_SUB;
    if (!st.err.empty()) {
        sub = st.err;
        subc = C_RED;
    }
    DrawTxt(dc, sub, 16, y + 33, 200, 20, subc, g_fontSmall);

    // 模式 + 控制按钮
    int cxMode = 244, cxPrev = 300, cxPlay = 344, cxNext = 388;
    DrawControlsAA(dc, 212, y + 6, 212, 52, st, cxMode, cxPrev, cxPlay, cxNext);
    DrawTxt(dc, PlayModeText(), cxMode - 24, y + 21, 48, 22, g_hoverId == HIT_MODE ? C_TEXT : C_SUB, g_fontSmall,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    g_hits.push_back({{cxMode - 24, y + 19, cxMode + 24, y + 45}, HIT_MODE, 0, 0});
    g_hits.push_back({{cxPrev - 18, y + 14, cxPrev + 18, y + 50}, HIT_PREV, 0, 0});
    g_hits.push_back({{cxPlay - 21, y + 11, cxPlay + 21, y + 53}, HIT_PLAY, 0, 0});
    g_hits.push_back({{cxNext - 18, y + 14, cxNext + 18, y + 50}, HIT_NEXT, 0, 0});

    // 进度条
    int bx = 436, x2 = W - 128;
    if (x2 < bx + 80) x2 = bx + 80;
    int bw = x2 - bx;
    int by = y + 38;
    int64_t dur = st.durMs;
    int64_t pos = g_seeking ? g_seekMs : st.posMs;
    if (dur > 0 && pos > dur) pos = dur;
    FillC(dc, bx, by, bw, 6, C_TRACK);
    double ratio = dur > 0 ? (double)pos / (double)dur : 0.0;
    if (ratio < 0) ratio = 0;
    if (ratio > 1) ratio = 1;
    int fillW = (int)(bw * ratio);
    if (fillW > 0) FillC(dc, bx, by, fillW, 6, C_ACCENT);
    if (dur > 0) DrawKnob(dc, bx + fillW, by + 3, 6, C_ACCENT);
    DrawTxt(dc, FormatTime(pos), bx, y + 12, 90, 18, C_SUB, g_fontSmall);
    DrawTxt(dc, FormatTime(dur), x2 - 90, y + 12, 90, 18, C_SUB, g_fontSmall,
            DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    g_rcProgress = {bx - 8, by - 12, x2 + 8, by + 20};
    g_hits.push_back({g_rcProgress, HIT_PROGRESS, 0, 0});

    // 音量
    int vx = W - 112, vw = 96;
    DrawTxt(dc, L"音量 " + std::to_wstring(st.volume), vx, y + 12, 96, 18, C_SUB, g_fontSmall);
    FillC(dc, vx, by, vw, 6, C_TRACK);
    int vfill = vw * st.volume / 100;
    if (vfill > 0) FillC(dc, vx, by, vfill, 6, C_ACCENT);
    DrawKnob(dc, vx + vfill, by + 3, 5, C_ACCENT);
    g_rcVolume = {vx - 8, by - 12, vx + vw + 8, by + 20};
    g_hits.push_back({g_rcVolume, HIT_VOLUME, 0, 0});
}

// ---------------- 双缓冲与绘制入口 ----------------

static void DrawAll(HDC dc, int W, int H) {
    g_hits.clear();
    FillC(dc, 0, 0, W, H, C_BG);
    DrawTopBar(dc, W);
    RECT body = {0, TOP_H, W, H - BAR_H - LYRIC_H};
    switch (g_page) {
        case 0: DrawSearchPage(dc, body); break;
        case 1: DrawRankPage(dc, body); break;
        case 2: DrawPlaylistPage(dc, body); break;
        case 3: DrawDownloadPage(dc, body); break;
        case 4: DrawSettingsPage(dc, body); break;
    }
    DrawPlayerBar(dc, W, H);

    // toast（5 秒：歌词栏正上方居中小黑块，纯黑底 + 2px 黄边 + 18px 加粗白字）
    if (g_toastUntil && GetTickCount() < g_toastUntil && !g_toastText.empty()) {
        int dpi = 96;
        {
            HDC dc0 = GetDC(NULL);
            int d = GetDeviceCaps(dc0, LOGPIXELSY);
            ReleaseDC(NULL, dc0);
            if (d > 0) dpi = d;
        }
        int hh = -MulDiv(18, dpi, 72);
        HFONT fToast = CreateFontW(hh, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                  CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei");
        if (fToast) {
            SIZE ts = {0, 0};
            HFONT old = (HFONT)SelectObject(dc, fToast);
            GetTextExtentPoint32W(dc, g_toastText.c_str(), (int)g_toastText.size(), &ts);
            SelectObject(dc, old);
            int th = 32;
            int tw = ts.cx + 36;
            int maxW = W - 16;
            if (tw > maxW) tw = maxW;
            if (tw < 90) tw = 90;
            int tx = (W - tw) / 2;
            int ty = H - BAR_H - LYRIC_H - th - 4;
            if (ty < TOP_H + 4) ty = TOP_H + 4;
            // 纯黑底 + 四条 2px 黄边：直接 FillRect/FillC，不使用依赖 DC 当前画刷的 RoundRect
            FillC(dc, tx, ty, tw, th, RGB(0, 0, 0));
            COLORREF edge = RGB(255, 200, 60);
            FillC(dc, tx, ty, tw, 2, edge);
            FillC(dc, tx, ty + th - 2, tw, 2, edge);
            FillC(dc, tx, ty, 2, th, edge);
            FillC(dc, tx + tw - 2, ty, 2, th, edge);
            DrawTxt(dc, g_toastText, tx + 18, ty, tw - 36, th, RGB(255, 255, 255), fToast,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            DeleteObject(fToast);
        }
    }
}

void UiPaint(PAINTSTRUCT& ps) {
    RECT rc;
    GetClientRect(g_hwnd, &rc);
    int W = rc.right, H = rc.bottom;
    if (W <= 0 || H <= 0) return;
    HDC screen = GetDC(NULL);
    HDC mem = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateCompatibleBitmap(screen, W, H);
    ReleaseDC(NULL, screen);
    if (!mem || !bmp) {
        if (bmp) DeleteObject(bmp);
        if (mem) DeleteDC(mem);
        return;
    }
    HGDIOBJ old = SelectObject(mem, bmp);
    DrawAll(mem, W, H);
    BitBlt(ps.hdc, 0, 0, W, H, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
}

void UiSaveShot(const wchar_t* path) {
    RECT rc;
    GetClientRect(g_hwnd, &rc);
    int W = rc.right, H = rc.bottom;
    if (W <= 0 || H <= 0) return;
    HDC screen = GetDC(NULL);
    HDC mem = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateCompatibleBitmap(screen, W, H);
    ReleaseDC(NULL, screen);
    if (!mem || !bmp) return;
    HGDIOBJ old = SelectObject(mem, bmp);
    DrawAll(mem, W, H);
    if (!PrintWindow(g_hwnd, mem, 1 /*PW_CLIENTONLY*/ | 2 /*PW_RENDERFULLCONTENT*/)) DrawAll(mem, W, H);
    SelectObject(mem, old);

    BITMAPINFO bi;
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = W;
    bi.bmiHeader.biHeight = -H;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 24;
    bi.bmiHeader.biCompression = BI_RGB;
    int stride = (W * 3 + 3) & ~3;
    std::vector<unsigned char> bits((size_t)stride * (size_t)H);
    GetDIBits(mem, bmp, 0, (UINT)H, bits.data(), &bi, DIB_RGB_COLORS);
    DeleteObject(bmp);
    DeleteDC(mem);

    BITMAPFILEHEADER fh;
    memset(&fh, 0, sizeof(fh));
    fh.bfType = 0x4D42;
    fh.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
    fh.bfSize = fh.bfOffBits + (DWORD)bits.size();
    BITMAPINFOHEADER ih = bi.bmiHeader;
    ih.biSizeImage = (DWORD)bits.size();
    FILE* f = _wfopen(path, L"wb");
    if (!f) return;
    fwrite(&fh, sizeof(fh), 1, f);
    fwrite(&ih, sizeof(ih), 1, f);
    fwrite(bits.data(), 1, bits.size(), f);
    fclose(f);
}

void UiStartDemo(const std::wstring& shotPath, const std::wstring& statePath) {
    SetWindowTextW(g_editSearch, L"晴天");
    DoSearch();
    std::thread([shotPath, statePath]() {
        Sleep(2500);
        PostJob([shotPath, statePath]() {
            int n = (int)g_searchSongs.size();
            if (n > 0) PlayFrom(1, 0);
            std::thread([shotPath, statePath, n]() {
                Sleep(9000);
                PostJob([shotPath, statePath, n]() {
                    UiSaveShot(shotPath.c_str());
                    PlayerState st = g_player.State();
                    auto ds = g_downloads.Snapshot();
                    FILE* f = _wfopen(statePath.c_str(), L"w, ccs=UTF-8");
                    if (f) {
                        fwprintf(f, L"searchSongs=%d active=%d playing=%d paused=%d posMs=%lld durMs=%lld err=%ls downloads=%d\n",
                                 n, st.active ? 1 : 0, st.playing ? 1 : 0, st.paused ? 1 : 0, (long long)st.posMs,
                                 (long long)st.durMs, st.err.c_str(), (int)ds.size());
                        fclose(f);
                    }
                    PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
                });
            }).detach();
        });
    }).detach();
}

// ---------------- EDIT 子控件与布局 ----------------

static void LayoutEdits() {
    if (!g_hwnd) return;
    RECT rc;
    GetClientRect(g_hwnd, &rc);
    int W = rc.right;
    ShowWindow(g_editSearch, g_page == 0 ? SW_SHOW : SW_HIDE);
    ShowWindow(g_editPl, g_page == 2 ? SW_SHOW : SW_HIDE);
    ShowWindow(g_editDir, g_page == 4 ? SW_SHOW : SW_HIDE);
    if (g_page == 0) MoveWindow(g_editSearch, 16, TOP_H + 10, W - 16 - 76 - 8 - 16, 28, TRUE);
    if (g_page == 2) {
        int btn2X = W - 16 - 56;
        int btn1X = btn2X - 8 - 84;
        MoveWindow(g_editPl, 16, TOP_H + 10, btn1X - 8 - 16, 28, TRUE);
    }
    if (g_page == 4) {
        int applyX = W - 16 - 56;
        int browseX = applyX - 8 - 68;
        int ex = 16 + 72;
        int ew = browseX - 8 - ex;
        if (ew < 120) ew = 120;
        MoveWindow(g_editDir, ex, TOP_H + 12, ew, 26, TRUE);
    }
}

void UiRefreshListEdit() {
    LayoutEdits();
    InvalidateAll();
}

LRESULT UiEditProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_KEYDOWN && w == VK_RETURN) {
        int id = GetDlgCtrlID(h);
        if (id == 101) {
            DoSearch();
            return 0;
        }
        if (id == 102) {
            DoPlSearch();
            return 0;
        }
        if (id == 103) {
            ApplyDir();
            return 0;
        }
    }
    return CallWindowProcW(g_oldEditProc, h, m, w, l);
}

static HWND MakeEdit(int id, const wchar_t* text) {
    HWND h = CreateWindowExW(0, L"EDIT", text, WS_CHILD | WS_BORDER | ES_AUTOHSCROLL, 0, 0, 10, 10, g_hwnd,
                             (HMENU)(INT_PTR)id, g_inst, NULL);
    SendMessageW(h, WM_SETFONT, (WPARAM)g_fontBody, TRUE);
    if (!g_oldEditProc) {
        g_oldEditProc = (WNDPROC)SetWindowLongPtrW(h, GWLP_WNDPROC, (LONG_PTR)UiEditProc);
    } else {
        SetWindowLongPtrW(h, GWLP_WNDPROC, (LONG_PTR)UiEditProc);
    }
    return h;
}

void UiInit() {
    HDC dc = GetDC(NULL);
    int dpi = GetDeviceCaps(dc, LOGPIXELSY);
    int h = -MulDiv(10, dpi, 72);   // 10pt ≈ 13px @96dpi
    ReleaseDC(NULL, dc);
    if (h >= 0) h = -13;
    g_fontBody = CreateFontW(h, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                             CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei");
    g_fontBold = CreateFontW(h, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                             CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei");
    g_fontSmall = CreateFontW(h + 2, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                              CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei");
    g_fontTitle = CreateFontW(h - 4, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                              CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei");
    if (!g_fontBody) g_fontBody = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    if (!g_fontBold) g_fontBold = g_fontBody;
    if (!g_fontSmall) g_fontSmall = g_fontBody;
    if (!g_fontTitle) g_fontTitle = g_fontBold;

    {
        std::wstring pm = LoadSetting(L"PlayMode");
        if (!pm.empty()) g_playMode = _wtoi(pm.c_str());
        if (g_playMode < 0 || g_playMode > 2) g_playMode = 0;
        g_closeToTray = (LoadSetting(L"CloseToTray") != L"0");
        g_dlLyrics = (LoadSetting(L"DownloadLyrics") != L"0");   // 默认开启
        std::wstring q = LoadSetting(L"PlayQuality");
        if (!q.empty()) g_playQuality = _wtoi(q.c_str());
        if (g_playQuality < 0 || g_playQuality > 3) g_playQuality = 0;
        q = LoadSetting(L"DlQuality");
        if (!q.empty()) g_dlQuality = _wtoi(q.c_str());
        if (g_dlQuality < 0 || g_dlQuality > 3) g_dlQuality = 0;
    }

    g_editSearch = MakeEdit(101, L"");
    g_editPl = MakeEdit(102, L"");
    g_editDir = MakeEdit(103, g_downloads.Dir().c_str());
    LayoutEdits();
    LoadRecSongs();
    g_dlHistory = Downloads::LoadHistory();
}

// ---------------- 定时刷新与消息 ----------------

void PostJob(std::function<void()> fn) {
    if (!g_hwnd) return;
    struct Job {
        std::function<void()> fn;
    };
    Job* j = new Job{std::move(fn)};
    if (!PostMessageW(g_hwnd, WM_APP_JOB, 0, (LPARAM)j)) delete j;
}

void RepaintAsync() {
    if (g_hwnd) InvalidateRect(g_hwnd, NULL, FALSE);
}

void UiOnJob(std::function<void()> fn) {
    if (fn) fn();
}

void UiOnTimer() {
    g_downloads.Pump();
    // 下载历史：5 秒轮询文件变化（新下载完成即刷新）
    {
        static DWORD lastHist = 0;
        DWORD now = GetTickCount();
        FILE* hf = _wfopen((DirOfConfig() + L"\\history.ini").c_str(), L"r");
        if (hf) {
            fclose(hf);
            if (now - lastHist > 5000) {
                lastHist = now;
                g_dlHistory = Downloads::LoadHistory();
                if (g_page == 3) InvalidateAll();
            }
        }
    }
    RefreshDownloadedCache();
    static PlayerState last;
    static bool first = true;
    PlayerState now = g_player.State();
    if (now.trackIndex >= 0 && now.trackIndex != g_playIndex) g_playIndex = now.trackIndex;
    UpdateLyricFor(now);
    static bool lastPlaying = false;
    if ((now.playing && !now.paused) != lastPlaying) {
        lastPlaying = (now.playing && !now.paused);
        TraySetPlaying(lastPlaying);
    }
    bool need = first;
    if (g_toastUntil && GetTickCount() >= g_toastUntil) {
        g_toastUntil = 0;
        g_toastText.clear();
        need = true;
    }
    first = false;
    if (now.active != last.active || now.playing != last.playing || now.paused != last.paused ||
        now.posMs != last.posMs || now.volume != last.volume || now.trackIndex != last.trackIndex ||
        now.err != last.err || now.title != last.title || now.durMs != last.durMs)
        need = true;
    last = now;
    auto tasks = g_downloads.Snapshot();
    {
        struct DoneItem { std::wstring name; bool ok; };
        static std::map<uintptr_t, int> lastState;
        static std::vector<DoneItem> pending;
        static DWORD pendingSince = 0;
        static bool initialized = false;
        std::set<uintptr_t> alive;
        for (const auto& v : tasks) {
            alive.insert(v.token);
            auto it = lastState.find(v.token);
            if (initialized && it != lastState.end()) {
                if (it->second != 2 && v.state == 2) pending.push_back({v.fileName, true});
                if (it->second != 3 && v.state == 3) pending.push_back({v.fileName, false});
            }
            lastState[v.token] = v.state;
        }
        for (auto it = lastState.begin(); it != lastState.end(); )
            if (!alive.count(it->first)) it = lastState.erase(it); else ++it;
        initialized = true;
        DWORD nowTick = GetTickCount();
        if (!pending.empty()) {
            if (!pendingSince) pendingSince = nowTick;
            // 1.2 秒合并窗口：批量完成不连跳，静默后弹一条带歌名的提示
            if (nowTick - pendingSince >= 1200) {
                auto stripExt = [](std::wstring s) {
                    size_t dot = s.rfind(L'.');
                    if (dot != std::wstring::npos && dot > 0) s.resize(dot);
                    return s;
                };
                int doneCnt = 0, failCnt = 0;
                std::wstring firstDone, firstFail;
                for (const auto& p : pending) {
                    std::wstring nm = stripExt(p.name);
                    if (p.ok) { doneCnt++; if (firstDone.empty()) firstDone = nm; }
                    else { failCnt++; if (firstFail.empty()) firstFail = nm; }
                }
                std::wstring msg;
                if (doneCnt == 1) msg = L"下载完成：" + firstDone;
                else if (doneCnt > 1) msg = L"下载完成 " + std::to_wstring(doneCnt) + L" 首：" + firstDone + L" 等";
                if (failCnt) {
                    if (!msg.empty()) msg += L"；";
                    if (failCnt == 1) msg += L"下载失败：" + firstFail;
                    else msg += L"下载失败 " + std::to_wstring(failCnt) + L" 首：" + firstFail + L" 等";
                }
                ShowToast(msg);
                pending.clear();
                pendingSince = 0;
                need = true;
            } else if (g_toastUntil) {
                g_toastUntil = nowTick + 300;
            }
        }
    }
    for (auto& v : tasks) {
        if (v.state == 0 || v.state == 1) {
            need = true;
            break;
        }
    }
    if (need || g_seeking) InvalidateAll();
}

// ---------------- 鼠标 ----------------

static Hit* FindHit(int x, int y) {
    for (int i = (int)g_hits.size() - 1; i >= 0; i--) {
        const RECT& r = g_hits[i].r;
        if (x >= r.left && x < r.right && y >= r.top && y < r.bottom) return &g_hits[i];
    }
    return nullptr;
}

static void SwitchPage(int p) {
    if (p < 0 || p > 4) return;
    bool changed = (g_page != p);
    g_page = p;
    LayoutEdits();
    if (p == 2 && g_recPls.empty() && !g_recPlLoading) LoadRecPls();   // 进歌单页才加载热门歌单
    if (p == 1 && g_rankSelId.empty() && g_rankSongs.empty() && !g_rankLoading) SelectRank(0);
    if (!changed) return;
    InvalidateAll();
}

static int64_t ProgressMsFromX(int x) {
    int w = g_rcProgress.right - g_rcProgress.left;
    if (w <= 0) return 0;
    double r = (double)(x - g_rcProgress.left) / (double)w;
    if (r < 0) r = 0;
    if (r > 1) r = 1;
    PlayerState st = g_player.State();
    return (int64_t)((double)st.durMs * r);
}

static int VolumeFromX(int x) {
    int w = g_rcVolume.right - g_rcVolume.left;
    if (w <= 0) return 0;
    double r = (double)(x - g_rcVolume.left) / (double)w;
    if (r < 0) r = 0;
    if (r > 1) r = 1;
    return (int)(r * 100.0 + 0.5);
}

void UiOnClick(int x, int y) {
    SetFocus(g_hwnd);
    Hit* h = FindHit(x, y);
    if (!h) return;
    switch (h->id) {
        case HIT_NAV: SwitchPage(h->arg); break;
        case HIT_SEARCH_BTN: DoSearch(); break;
        case HIT_RANK_ITEM: SelectRank(h->arg); break;
        case HIT_SONG_ROW: PlayFrom(h->tag, h->arg); break;
        case HIT_SONG_DL: DownloadFrom(h->tag, h->arg); break;
        case HIT_PL_SEARCH: DoPlSearch(); break;
        case HIT_PL_OPEN: DoPlOpenByInput(); break;
        case HIT_PL_ITEM:
            if (h->tag == 5) {
                if (h->arg >= 0 && h->arg < (int)g_recPls.size())
                    LoadPlaylistSongs(g_recPls[h->arg].id, g_recPls[h->arg].name);
            } else if (h->arg >= 0 && h->arg < (int)g_pls.size()) {
                LoadPlaylistSongs(g_pls[h->arg].id, g_pls[h->arg].name);
            }
            break;
        case HIT_PLAY: g_player.TogglePause(); break;
        case HIT_PREV: PrevTrack(); break;
        case HIT_NEXT: NextTrack(); break;
        case HIT_MODE: CyclePlayMode(); break;
        case HIT_PROGRESS: {
            PlayerState st = g_player.State();
            if (st.durMs > 0) {
                g_seeking = true;
                g_seekMs = ProgressMsFromX(x);
                SetCapture(g_hwnd);
                InvalidateAll();
            }
            break;
        }
        case HIT_VOLUME:
            g_dragVol = true;
            g_player.SetVolume(VolumeFromX(x));
            InvalidateAll();
            break;
        case HIT_DL_CLEAR: {
            g_downloads.ClearFinished();
            g_dlHistory.clear();
            Downloads::SaveHistory(g_dlHistory);
            ShowToast(L"已清空已完成记录");
            break;
        }
        case HIT_DL_OPENDIR: UiOpenDownloadDir(); break;
        case HIT_DL_PAUSE_ALL: {
            bool anyActive = false;
            for (const auto& v : g_downloads.Snapshot())
                if (v.state == 0 || v.state == 1) { anyActive = true; break; }
            if (anyActive) { g_downloads.PauseAll(); ShowToast(L"已暂停全部下载任务"); }
            else { g_downloads.ResumeAll(); ShowToast(L"已继续全部下载任务"); }
            break;
        }
        case HIT_DL_PAUSE: {
            if (h->arg >= 0 && h->arg < (int)g_dlRows.size()) {
                const DlUiRow& r = g_dlRows[h->arg];
                if (r.state == 0 || r.state == 1) { g_downloads.Pause(r.token); ShowToast(L"已暂停：" + r.fileName); }
                else if (r.state == 4) { g_downloads.Resume(r.token); ShowToast(L"已继续：" + r.fileName); }
                else if (r.state == 3) { g_downloads.Retry(r.token); ShowToast(L"已重试：" + r.fileName); }
            }
            break;
        }
        case HIT_DL_ROW: {
            if (h->arg >= 0 && h->arg < (int)g_dlRows.size()) {
                const DlUiRow& r = g_dlRows[h->arg];
                if (r.state == 2) PlayLocalFileByName(r.fileName);
            }
            break;
        }
        case HIT_SET_APPLY: ApplyDir(); break;
        case HIT_SET_BROWSE: BrowseDir(); break;
        case HIT_SET_TRAY: ToggleTraySetting(); break;
        case HIT_SET_PLAYBR: CycleQuality(&g_playQuality, L"PlayQuality", L"播放"); break;
        case HIT_SET_DLBR: CycleQuality(&g_dlQuality, L"DlQuality", L"下载"); break;
        case HIT_SET_LYRICS: ToggleLyricsSetting(); break;
        case HIT_SET_REPO:
            ShellExecuteW(NULL, L"open", L"https://github.com/wilywx/beibeimusci-pc-lite",
                          NULL, NULL, SW_SHOWNORMAL);
            break;
        case HIT_PAGE_ALLDL: DownloadAll(h->arg); break;
    }
}

// 右键：歌曲行（按已下载状态）/ 下载页行
void UiOnRightClick(int x, int y) {
    Hit* h = FindHit(x, y);
    if (!h) return;
    if (h->id == HIT_SONG_ROW || h->id == HIT_SONG_DL) {
        int tag = h->tag, row = h->arg;
        const std::vector<Song>* list = SongListForTag(tag);
        if (!list || row < 0 || row >= (int)list->size()) return;
        const Song& s = (*list)[row];
        std::wstring local = LocalFileFor(s);
        HMENU m = CreatePopupMenu();
        if (!m) return;
        if (!local.empty()) {
            AppendMenuW(m, MF_STRING, 1, L"本地播放");
            AppendMenuW(m, MF_STRING, 2, L"打开所在文件夹");
            AppendMenuW(m, MF_STRING, 3, L"重新下载");
            AppendMenuW(m, MF_STRING, 4, L"复制歌名");
            AppendMenuW(m, MF_STRING, 5, L"删除本地文件");
        } else {
            AppendMenuW(m, MF_STRING, 1, L"播放");
            AppendMenuW(m, MF_STRING, 2, L"下载");
            AppendMenuW(m, MF_STRING, 4, L"复制歌名");
        }
        POINT pt;
        GetCursorPos(&pt);
        SetForegroundWindow(g_hwnd);
        int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hwnd, NULL);
        DestroyMenu(m);
        if (cmd == 1) {
            PlayFrom(tag, row);
        } else if (cmd == 2) {
            if (!local.empty()) ShellShowInFolder(local);
            else {
                g_downloads.Add(s, g_dlQuality, SourceForTag(tag));
                ShowToast(L"已加入下载队列：" + s.title);
            }
        } else if (cmd == 3) {
            RedownloadSong(tag, row);
        } else if (cmd == 4) {
            CopyPlainText(s.title);
        } else if (cmd == 5) {
            DeleteLocalDownload(FileNameOfPath(local), true);
        }
        return;
    }
    if (h->id == HIT_DL_ROW) {
        int idx = h->arg;
        if (idx < 0 || idx >= (int)g_dlRows.size()) return;
        DlUiRow r = g_dlRows[idx];
        std::wstring fp = g_downloads.Dir() + L"\\" + r.fileName;
        bool exists = GetFileAttributesW(fp.c_str()) != INVALID_FILE_ATTRIBUTES;
        HMENU m = CreatePopupMenu();
        if (!m) return;
        if (r.isHist) {
            if (exists) {
                AppendMenuW(m, MF_STRING, 1, L"本地播放");
                AppendMenuW(m, MF_STRING, 2, L"打开所在文件夹");
                AppendMenuW(m, MF_STRING, 3, L"删除本地文件并清除记录");
                AppendMenuW(m, MF_STRING, 4, L"仅删除本地文件");
            } else {
                AppendMenuW(m, MF_STRING, 3, L"清除该条历史");
                AppendMenuW(m, MF_STRING, 5, L"重新下载");
            }
        } else {
            if (r.state == 0 || r.state == 1) AppendMenuW(m, MF_STRING, 1, L"暂停任务");
            else if (r.state == 4) AppendMenuW(m, MF_STRING, 1, L"继续任务");
            else if (r.state == 3) AppendMenuW(m, MF_STRING, 1, L"重试任务");
            if (r.state == 2 && exists) AppendMenuW(m, MF_STRING, 5, L"本地播放");
            if (exists) AppendMenuW(m, MF_STRING, 2, L"打开所在文件夹");
            if (r.state != 2) AppendMenuW(m, MF_STRING, 6, L"取消任务");
            if (r.state == 2 && exists) AppendMenuW(m, MF_STRING, 3, L"删除本地文件");
        }
        POINT pt;
        GetCursorPos(&pt);
        SetForegroundWindow(g_hwnd);
        int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hwnd, NULL);
        DestroyMenu(m);
        if (cmd == 1) {
            if (r.isHist) PlayLocalFileByName(r.fileName);
            else if (r.state == 0 || r.state == 1) { g_downloads.Pause(r.token); ShowToast(L"已暂停：" + r.fileName); }
            else if (r.state == 4) { g_downloads.Resume(r.token); ShowToast(L"已继续：" + r.fileName); }
            else if (r.state == 3) { g_downloads.Retry(r.token); ShowToast(L"已重试：" + r.fileName); }
        } else if (cmd == 2) {
            ShellShowInFolder(fp);
        } else if (cmd == 3) {
            DeleteLocalDownload(r.fileName, true);
        } else if (cmd == 4) {
            DeleteLocalDownload(r.fileName, false);
        } else if (cmd == 5) {
            if (r.isHist) RedownloadByFileName(r.fileName, r.source);
            else PlayLocalFileByName(r.fileName);
        } else if (cmd == 6) {
            g_downloads.Cancel(r.token);
            ShowToast(L"已取消任务：" + r.fileName);
        }
    }
}

// Ctrl+F 聚焦搜索框
void UiFocusSearch() {
    if (!g_editSearch) return;
    ShowWindow(g_hwnd, SW_SHOW);
    SetForegroundWindow(g_hwnd);
    SetFocus(g_editSearch);
}

// Ctrl+L 打开下载目录
void UiOpenDownloadDir() {
    std::wstring dir = g_downloads.Dir();
    if (GetFileAttributesW(dir.c_str()) == INVALID_FILE_ATTRIBUTES) {
        ShowToast(L"下载目录不存在：" + dir);
        return;
    }
    ShellExecuteW(NULL, L"open", dir.c_str(), NULL, NULL, SW_SHOWNORMAL);
}

void UiOnMouseMove(int x, int y) {
    if (g_seeking) {
        g_seekMs = ProgressMsFromX(x);
        InvalidateAll();
    } else if (g_dragVol) {
        g_player.SetVolume(VolumeFromX(x));
        InvalidateAll();
    }
    // hover 高亮（仅播放条按钮）
    int nh = 0;
    for (int i = (int)g_hits.size() - 1; i >= 0; i--) {
        const RECT& r = g_hits[i].r;
        if (x >= r.left && x < r.right && y >= r.top && y < r.bottom) {
            int id = g_hits[i].id;
            if (id == HIT_PLAY || id == HIT_PREV || id == HIT_NEXT || id == HIT_MODE) nh = id;
            break;
        }
    }
    if (nh != g_hoverId) {
        g_hoverId = nh;
        InvalidateAll();
    }
}

void UiOnMouseLeave() {
    if (g_hoverId) {
        g_hoverId = 0;
        InvalidateAll();
    }
}

void UiOnCaptureLost() {
    if (g_seeking) {
        g_seeking = false;
        InvalidateAll();
    }
}

void UiOnMouseUp(int x, int y) {
    if (g_seeking) {
        g_seeking = false;
        if (GetCapture() == g_hwnd) ReleaseCapture();
        int64_t ms = ProgressMsFromX(x);
        g_player.SeekMs(ms);
        InvalidateAll();
    }
    g_dragVol = false;
}

void UiOnWheel(int delta) {
    // 鼠标在播放器栏区域时，滚轮调音量（±5）
    RECT rc;
    if (GetClientRect(g_hwnd, &rc)) {
        POINT pt;
        GetCursorPos(&pt);
        ScreenToClient(g_hwnd, &pt);
        if (pt.y >= rc.bottom - BAR_H) {
            int v = g_player.State().volume + (delta > 0 ? 5 : -5);
            if (v < 0) v = 0;
            if (v > 100) v = 100;
            g_player.SetVolume(v);
            InvalidateAll();
            return;
        }
    }
    int step = (delta > 0) ? -3 : 3;
    switch (g_page) {
        case 0:
            if (g_searchSongs.empty() && !g_searchLoading && g_searchQuery.empty()) {
                // 空态：今日推荐列表
                g_recScroll += step;
                if (g_recScroll > g_maxScroll[4]) g_recScroll = g_maxScroll[4];
                if (g_recScroll < 0) g_recScroll = 0;
            } else {
                g_searchScroll += step;
                if (g_searchScroll > g_maxScroll[1]) g_searchScroll = g_maxScroll[1];
                if (g_searchScroll < 0) g_searchScroll = 0;
                if (g_maxScroll[1] > 0 && g_searchScroll >= g_maxScroll[1] && g_searchHasMore &&
                    !g_searchMoreLoading && !g_searchLoading)
                    LoadMoreSearch();
            }
            break;
        case 1: {
            POINT pt;
            GetCursorPos(&pt);
            ScreenToClient(g_hwnd, &pt);
            if (pt.x < 195) {
                g_rankListScroll += step;
            } else {
                g_rankScroll += step;
                if (g_rankScroll > g_maxScroll[2]) g_rankScroll = g_maxScroll[2];
                if (g_rankScroll < 0) g_rankScroll = 0;
                if (g_maxScroll[2] > 0 && g_rankScroll >= g_maxScroll[2] && g_rankHasMore &&
                    !g_rankMoreLoading && !g_rankLoading)
                    LoadMoreRank();
            }
            break;
        }
        case 2: {
            POINT pt;
            GetCursorPos(&pt);
            ScreenToClient(g_hwnd, &pt);
            if (pt.y < g_rcPlsList.bottom) {
                if (g_pls.empty() && !g_recPls.empty()) {
                    // 推荐歌单区滚轮
                    g_recPlScroll += step;
                    int maxRec = (int)g_recPls.size() - (g_rcPlsList.bottom - g_rcPlsList.top - 2) / 26;
                    if (maxRec < 0) maxRec = 0;
                    if (g_recPlScroll > maxRec) g_recPlScroll = maxRec;
                    if (g_recPlScroll < 0) g_recPlScroll = 0;
                } else {
                    g_plsScroll += step;
                }
            } else {
                g_plScroll += step;
                if (g_plScroll > g_maxScroll[3]) g_plScroll = g_maxScroll[3];
                if (g_plScroll < 0) g_plScroll = 0;
                if (g_maxScroll[3] > 0 && g_plScroll >= g_maxScroll[3] && g_plHasMore && !g_plMoreLoading &&
                    !g_plLoading)
                    LoadMorePlaylist();
            }
            break;
        }
        case 3: {
            g_dlScroll += step;
            if (g_dlScroll > g_maxScroll[5]) g_dlScroll = g_maxScroll[5];
            if (g_dlScroll < 0) g_dlScroll = 0;
            break;
        }
        default: break;
    }
    InvalidateAll();
}

void UiOnSize(int w, int h) {
    (void)w;
    (void)h;
}

// 主窗口快捷键（焦点不在输入框时）
void UiHandleHotkey(int vk) {
    if ((GetKeyState(VK_MENU) & 0x8000) && (vk == VK_LEFT || vk == VK_RIGHT)) {
        if (vk == VK_LEFT) g_player.Prev(); else g_player.Next();
        InvalidateAll();
        return;
    }
    if (vk == VK_SPACE) {
        g_player.TogglePause();
        InvalidateAll();
        return;
    }
    if (vk == VK_UP || vk == VK_DOWN) {
        int v = g_player.State().volume + (vk == VK_UP ? 5 : -5);
        if (v < 0) v = 0;
        if (v > 100) v = 100;
        g_player.SetVolume(v);
        InvalidateAll();
        return;
    }
    if (vk == VK_LEFT || vk == VK_RIGHT) {
        PlayerState st = g_player.State();
        if (!st.active || st.durMs <= 0) return;
        int64_t ms = st.posMs + (vk == VK_LEFT ? -5000 : 5000);
        if (ms < 0) ms = 0;
        if (ms > st.durMs - 1000) ms = st.durMs - 1000;
        if (ms < 0) ms = 0;
        g_player.SeekMs(ms);
        InvalidateAll();
    }
}

// 下载端到端自测（--dltest）：搜索 3 首并发下载 + Range 断点续传，结果写 outPath。
void UiStartDlTest(const std::wstring& outPath) {
    std::thread([outPath]() {
        FILE* f = _wfopen(outPath.c_str(), L"w, ccs=UTF-8");
        auto P = [&](const wchar_t* fmt, ...) {
            if (!f) return;
            va_list ap;
            va_start(ap, fmt);
            vfwprintf(f, fmt, ap);
            va_end(ap);
            fflush(f);
        };
        wchar_t tmp[MAX_PATH] = {0};
        GetTempPathW(MAX_PATH, tmp);
        std::wstring dir = std::wstring(tmp) + L"beibei-lite-dltest";
        CreateDirectoryW(dir.c_str(), NULL);
        g_downloads.Init(dir);
        std::vector<Song> songs;
        std::wstring err;
        bool ok = KwSearch(L"晴天", 1, 10, songs, err);
        P(L"search ok=%d n=%d err=%ls\n", ok ? 1 : 0, (int)songs.size(), err.c_str());
        if (!ok || songs.empty()) {
            P(L"FAIL\n");
            if (f) fclose(f);
            PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
            return;
        }
        int cnt = (int)songs.size() < 3 ? (int)songs.size() : 3;
        for (int i = 0; i < cnt; i++) g_downloads.Add(songs[i]);
        DWORD t0 = GetTickCount();
        int maxRunning = 0;
        for (;;) {
            Sleep(300);
            auto vs = g_downloads.Snapshot();
            int running = 0, done = 0, failed = 0;
            for (int i = 0; i < cnt && i < (int)vs.size(); i++) {
                int s = vs[i].state;
                if (s == 1) running++;
                else if (s == 2) done++;
                else if (s == 3) failed++;
            }
            if (running > maxRunning) maxRunning = running;
            if (done + failed >= cnt) break;
            if (GetTickCount() - t0 > 180000) {
                P(L"TIMEOUT\n");
                break;
            }
        }
        P(L"elapsedMs=%lu maxRunning=%d\n", GetTickCount() - t0, maxRunning);
        auto vs = g_downloads.Snapshot();
        long long fsz0 = -1;
        for (int i = 0; i < cnt && i < (int)vs.size(); i++) {
            auto& v = vs[i];
            std::wstring fp = dir + L"\\" + v.fileName;
            WIN32_FILE_ATTRIBUTE_DATA fa;
            long long fsz = -1;
            if (GetFileAttributesExW(fp.c_str(), GetFileExInfoStandard, &fa))
                fsz = ((long long)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
            if (i == 0) fsz0 = fsz;
            P(L"task%d state=%d name=%ls done=%lld total=%lld fileSize=%lld err=%ls\n", i, v.state, v.fileName.c_str(),
              (long long)v.done, (long long)v.total, fsz, v.err.c_str());
        }
        // 断点续传验证：把第 1 首下载成果的前 1MB 预置为 .part，删掉成品，再加入队列
        if (cnt > 0 && !vs.empty() && vs[0].state == 2 && fsz0 > 2 * 1024 * 1024) {
            std::wstring finalPath = dir + L"\\" + vs[0].fileName;
            std::wstring partPath = finalPath + L".part";
            long long pre = fsz0 / 3;
            if (pre > 1024 * 1024) pre = 1024 * 1024;
            HANDLE hs = CreateFileW(finalPath.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
            HANDLE hd = CreateFileW(partPath.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
            long long left = pre;
            std::vector<char> b(65536);
            while (hs != INVALID_HANDLE_VALUE && hd != INVALID_HANDLE_VALUE && left > 0) {
                DWORD want = (DWORD)(left > (long long)b.size() ? (long long)b.size() : left), rd = 0, wr = 0;
                if (!ReadFile(hs, b.data(), want, &rd, NULL) || rd == 0) break;
                if (!WriteFile(hd, b.data(), rd, &wr, NULL) || wr != rd) break;
                left -= rd;
            }
            if (hs != INVALID_HANDLE_VALUE) CloseHandle(hs);
            if (hd != INVALID_HANDLE_VALUE) CloseHandle(hd);
            DeleteFileW(finalPath.c_str());
            P(L"resume preload=%lld/%lld\n", pre - left, fsz0);
            g_downloads.Add(songs[0]);
            DWORD t1 = GetTickCount();
            int finalState = -1;
            std::wstring finalErr;
            for (;;) {
                Sleep(300);
                auto v2 = g_downloads.Snapshot();
                if (!v2.empty()) {
                    auto& last = v2.back();
                    if (last.state == 2 || last.state == 3) {
                        finalState = last.state;
                        finalErr = last.err;
                        break;
                    }
                }
                if (GetTickCount() - t1 > 180000) break;
            }
            WIN32_FILE_ATTRIBUTE_DATA fa;
            long long fsz2 = -1;
            if (GetFileAttributesExW(finalPath.c_str(), GetFileExInfoStandard, &fa))
                fsz2 = ((long long)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
            P(L"resume state=%d elapsedMs=%lu fileSize=%lld expect=%lld partLeft=%d err=%ls\n", finalState,
              GetTickCount() - t1, fsz2, fsz0, GetFileAttributesW(partPath.c_str()) != INVALID_FILE_ATTRIBUTES ? 1 : 0,
              finalErr.c_str());
        }
        P(L"DONE\n");
        if (f) fclose(f);
        PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
    }).detach();
}

// 真实点击自测（--clicktest）：在热区表里找目标并发送 WM_LBUTTONDOWN 到其中心，
// 覆盖 导航 / 搜索 / 播放 / 暂停 / 上下首 / 拖动进度 / 榜单 / 歌单 / 设置 / 下载 / 清空。
static bool UiRunOnUi(const std::function<void()>& fn) {
    std::atomic<int> done{0};
    PostJob([&fn, &done]() {
        fn();
        done.store(1);
    });
    for (int i = 0; i < 500 && !done.load(); i++) Sleep(10);
    return done.load() != 0;
}

void UiStartClickTest(const std::wstring& outPath) {
    std::thread([outPath]() {
        FILE* f = _wfopen(outPath.c_str(), L"w, ccs=UTF-8");
        auto P = [&](const wchar_t* fmt, ...) {
            if (!f) return;
            va_list ap;
            va_start(ap, fmt);
            vfwprintf(f, fmt, ap);
            va_end(ap);
            fflush(f);
        };
        auto paint = []() { RedrawWindow(g_hwnd, NULL, NULL, RDW_INVALIDATE | RDW_UPDATENOW | RDW_NOERASE); };
        auto clickId = [&](int id, int arg, const wchar_t* label) -> bool {
            bool ok = false;
            UiRunOnUi([&]() {
                paint();
                Hit* target = nullptr;
                for (auto& h : g_hits)
                    if (h.id == id && (arg < 0 || h.arg == arg)) {
                        target = &h;
                        break;
                    }
                if (!target) {
                    P(L"[%ls] HIT NOT FOUND id=%d arg=%d hits=%d\n", label, id, arg, (int)g_hits.size());
                    return;
                }
                RECT r = target->r;
                if (r.right <= r.left || r.bottom <= r.top) {
                    P(L"[%ls] BAD RECT %ld,%ld,%ld,%ld\n", label, r.left, r.top, r.right, r.bottom);
                    return;
                }
                int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
                SendMessageW(g_hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(cx, cy));
                ok = true;
                P(L"[%ls] click id=%d arg=%d at %d,%d rect=%ld,%ld,%ld,%ld\n", label, id, arg, cx, cy, r.left, r.top,
                  r.right, r.bottom);
            });
            return ok;
        };
        auto waitFlag = [&](const std::function<bool()>& isLoading, int maxMs) {
            for (int i = 0; i < maxMs / 150; i++) {
                Sleep(150);
                bool loading = true;
                UiRunOnUi([&]() { loading = isLoading(); });
                if (!loading) break;
            }
        };
        auto stNow = [&]() {
            PlayerState st;
            UiRunOnUi([&]() { st = g_player.State(); });
            return st;
        };
        int tag = 0, idx = -1;
        auto syncTag = [&]() {
            UiRunOnUi([&]() {
                tag = g_nowTag;
                idx = g_playIndex;
            });
        };
        auto fmtState = [](const PlayerState& st) {
            return std::wstring(L"active=") + std::to_wstring(st.active ? 1 : 0) + L" playing=" +
                   std::to_wstring(st.playing ? 1 : 0) + L" paused=" + std::to_wstring(st.paused ? 1 : 0) +
                   L" posMs=" + std::to_wstring((long long)st.posMs) + L" durMs=" +
                   std::to_wstring((long long)st.durMs) + L" title=" + st.title + L" err=" + st.err;
        };

        Sleep(300);
        // 0. 推荐加载（启动后台）
        {
            for (int i = 0; i < 40; i++) {
                Sleep(150);
                int rs = 0, rp = 0;
                UiRunOnUi([&]() {
                    rs = (int)g_recSongs.size();
                    rp = (int)g_recPls.size();
                });
                if (rs > 0 && rp > 0) break;
            }
            int rs = 0, rp = 0;
            UiRunOnUi([&]() {
                rs = (int)g_recSongs.size();
                rp = (int)g_recPls.size();
            });
            P(L"recommend songs=%d playlists=%d\n", rs, rp);
        }
        // 0b. 点推荐歌曲播放
        clickId(HIT_SONG_ROW, 0, L"rec-play");
        Sleep(3500);
        {
            PlayerState st = stNow();
            P(L"rec play %ls\n", fmtState(st).c_str());
        }
        // 1. 搜索
        UiRunOnUi([]() { SetWindowTextW(g_editSearch, L"晴天"); });
        clickId(HIT_SEARCH_BTN, -1, L"search-btn");
        waitFlag([]() { return g_searchLoading; }, 20000);
        int nSearch = 0;
        std::wstring notice;
        UiRunOnUi([&]() {
            nSearch = (int)g_searchSongs.size();
            notice = g_searchNotice;
        });
        P(L"search songs=%d notice=%ls\n", nSearch, notice.c_str());

        // 1b. 滚动加载：模拟滚到底加载下一页（追加）
        {
            UiRunOnUi(LoadMoreSearch);
            for (int i = 0; i < 60; i++) {
                Sleep(150);
                int ns = 0;
                UiRunOnUi([&]() { ns = (int)g_searchSongs.size(); });
                if (ns != 50) break;
            }
            int ns = 0;
            UiRunOnUi([&]() { ns = (int)g_searchSongs.size(); });
            P(L"scroll-load search songs=%d\n", ns);
        }

        // 2. 点行播放
        clickId(HIT_SONG_ROW, 0, L"play-row0");
        Sleep(4000);
        PlayerState st = stNow();
        syncTag();
        P(L"play %ls tag=%d idx=%d\n", fmtState(st).c_str(), tag, idx);

        // 2b. 歌词异步加载
        {
            int lyN = 0, lyCur = -1, lyState = 0;
            std::wstring lyFirst, lyNow;
            for (int i = 0; i < 40; i++) {
                Sleep(150);
                UiRunOnUi([&]() {
                    lyN = (int)g_lyric.size();
                    lyCur = g_lyricCur;
                    lyState = g_lyricState;
                    lyFirst = g_lyric.empty() ? L"" : g_lyric[0].text;
                    lyNow = (lyCur >= 0 && lyCur < (int)g_lyric.size()) ? g_lyric[lyCur].text : L"";
                });
                if (lyState != 1) break;
            }
            P(L"lyric state=%d lines=%d cur=%d first=%ls now=%ls\n", lyState, lyN, lyCur, lyFirst.c_str(),
              lyNow.c_str());
        }

        // 3. 暂停 / 继续
        clickId(HIT_PLAY, -1, L"pause");
        Sleep(600);
        st = stNow();
        P(L"pause %ls\n", fmtState(st).c_str());
        clickId(HIT_PLAY, -1, L"resume");
        Sleep(1500);
        st = stNow();
        P(L"resume %ls\n", fmtState(st).c_str());

        // 4. 拖进度到中间
        int px = 0;
        UiRunOnUi([&]() {
            paint();
            px = (g_rcProgress.left + g_rcProgress.right) / 2;
        });
        clickId(HIT_PROGRESS, -1, L"progress");
        UiRunOnUi([&]() { SendMessageW(g_hwnd, WM_LBUTTONUP, 0, MAKELPARAM(px, 0)); });
        Sleep(4500);
        st = stNow();
        P(L"seek %ls\n", fmtState(st).c_str());

        // 4b. 快捷键：空格暂停/继续、→ 快进 5 秒
        UiRunOnUi([&]() { SendMessageW(g_hwnd, WM_KEYDOWN, VK_SPACE, 0); });
        Sleep(500);
        st = stNow();
        P(L"key-space paused=%d\n", st.paused ? 1 : 0);
        UiRunOnUi([&]() { SendMessageW(g_hwnd, WM_KEYDOWN, VK_SPACE, 0); });
        Sleep(800);
        {
            int64_t posBefore = stNow().posMs;
            UiRunOnUi([&]() { SendMessageW(g_hwnd, WM_KEYDOWN, VK_RIGHT, 0); });
            Sleep(2500);
            st = stNow();
            P(L"key-right posBefore=%lld posAfter=%lld err=%ls\n", (long long)posBefore, (long long)st.posMs,
              st.err.c_str());
        }

        // 4c. 播放模式：顺序 → 单曲 → 随机 → 顺序（回原值）
        {
            int m0 = 0, m1 = 0, m2 = 0, m3 = 0;
            clickId(HIT_MODE, -1, L"mode");
            UiRunOnUi([&]() { m0 = g_playMode; });
            clickId(HIT_MODE, -1, L"mode");
            UiRunOnUi([&]() { m1 = g_playMode; });
            clickId(HIT_MODE, -1, L"mode");
            UiRunOnUi([&]() { m2 = g_playMode; });
            clickId(HIT_MODE, -1, L"mode");
            UiRunOnUi([&]() { m3 = g_playMode; });
            P(L"mode seq=%d,%d,%d,%d\n", m0, m1, m2, m3);
        }

        // 5. 下一首 / 上一首
        clickId(HIT_NEXT, -1, L"next");
        Sleep(3500);
        st = stNow();
        syncTag();
        P(L"next %ls trackIndex=%d idx=%d\n", fmtState(st).c_str(), st.trackIndex, idx);
        clickId(HIT_PREV, -1, L"prev");
        Sleep(3500);
        st = stNow();
        syncTag();
        P(L"prev %ls trackIndex=%d idx=%d\n", fmtState(st).c_str(), st.trackIndex, idx);

        // 6. 榜单页：导航 → 自动选榜 → 点第 4 个榜 → 点歌曲播放
        clickId(HIT_NAV, 1, L"nav-rank");
        waitFlag([]() { return g_rankLoading; }, 20000);
        int rankN = 0;
        UiRunOnUi([&]() {
            rankN = (int)g_rankSongs.size();
            notice = g_rankNotice;
        });
        P(L"rank auto songs=%d notice=%ls\n", rankN, notice.c_str());
        clickId(HIT_RANK_ITEM, 3, L"rank-item3");
        waitFlag([]() { return g_rankLoading; }, 20000);
        UiRunOnUi([&]() {
            rankN = (int)g_rankSongs.size();
            notice = g_rankNotice;
        });
        P(L"rank item3 songs=%d notice=%ls\n", rankN, notice.c_str());
        clickId(HIT_SONG_ROW, 0, L"rank-play");
        Sleep(3500);
        st = stNow();
        syncTag();
        P(L"rank play %ls tag=%d idx=%d\n", fmtState(st).c_str(), tag, idx);

        // 7. 歌单页：导航 → 搜歌单 → 点歌单 → 点歌曲播放
        clickId(HIT_NAV, 2, L"nav-playlist");
        UiRunOnUi([]() { SetWindowTextW(g_editPl, L"周杰伦"); });
        clickId(HIT_PL_SEARCH, -1, L"pl-search");
        waitFlag([]() { return g_plsLoading; }, 20000);
        int plsN = 0;
        UiRunOnUi([&]() {
            plsN = (int)g_pls.size();
            notice = g_plNotice;
        });
        P(L"pl search n=%d notice=%ls\n", plsN, notice.c_str());
        clickId(HIT_PL_ITEM, 0, L"pl-item0");
        waitFlag([]() { return g_plLoading; }, 20000);
        int plSongs = 0;
        UiRunOnUi([&]() {
            plSongs = (int)g_plSongs.size();
            notice = g_plNotice;
        });
        P(L"pl songs n=%d notice=%ls\n", plSongs, notice.c_str());

        // 7b. 歌单滚动加载：模拟滚到底加载下一页（追加）
        {
            UiRunOnUi(LoadMorePlaylist);
            int ns = 50;
            for (int i = 0; i < 120 && ns == 50; i++) {
                Sleep(150);
                UiRunOnUi([&]() { ns = (int)g_plSongs.size(); });
            }
            P(L"pl scroll-load songs=%d\n", ns);
        }
        // 7c. 歌单「全部下载」：整个歌单所有歌曲入队（结果走 toast）
        clickId(HIT_PAGE_ALLDL, 3, L"pl-all-dl");
        {
            std::wstring toast;
            for (int i = 0; i < 80; i++) {
                Sleep(500);
                UiRunOnUi([&]() { toast = g_toastText; });
                if (toast.find(L"已加入") != std::wstring::npos) break;
            }
            int qn = 0;
            UiRunOnUi([&]() { qn = (int)g_downloads.Snapshot().size(); });
            P(L"pl-all-dl toast=%ls queue=%d\n", toast.c_str(), qn);
        }
        clickId(HIT_SONG_ROW, 0, L"pl-play");
        Sleep(3500);
        st = stNow();
        syncTag();
        P(L"pl play %ls tag=%d idx=%d\n", fmtState(st).c_str(), tag, idx);

        // 8. 设置页：改下载目录到临时目录并应用
        wchar_t tmp[MAX_PATH] = {0};
        GetTempPathW(MAX_PATH, tmp);
        std::wstring testDir = std::wstring(tmp) + L"beibei-lite-clicktest";
        CreateDirectoryW(testDir.c_str(), NULL);
        clickId(HIT_NAV, 4, L"nav-settings");
        UiRunOnUi([&]() { SetWindowTextW(g_editDir, testDir.c_str()); });
        clickId(HIT_SET_APPLY, -1, L"set-apply");
        std::wstring dirNow, toastTxt;
        UiRunOnUi([&]() {
            dirNow = g_downloads.Dir();
            toastTxt = g_toastText;
        });
        P(L"settings toast=%ls dir=%ls expect=%ls\n", toastTxt.c_str(), dirNow.c_str(), testDir.c_str());
        {
            std::wstring md = DefaultMusicDir();
            P(L"defaultMusicDir=%ls\n", md.c_str());
            bool trayBefore = false, trayAfter = false;
            UiRunOnUi([&]() { trayBefore = g_closeToTray; });
            clickId(HIT_SET_TRAY, -1, L"set-tray");
            UiRunOnUi([&]() { trayAfter = g_closeToTray; });
            clickId(HIT_SET_TRAY, -1, L"set-tray-back");
            P(L"tray toggle %d->%d\n", trayBefore ? 1 : 0, trayAfter ? 1 : 0);
        }

        // 9. 下载页：回搜索页点第 2 行「下载」→ 等完成 → 下载页「清空已完成」
        clickId(HIT_NAV, 0, L"nav-search");
        clickId(HIT_SONG_DL, 1, L"dl-row1");
        {
            std::wstring dlToast;
            for (int i = 0; i < 20; i++) {
                Sleep(100);
                UiRunOnUi([&]() { dlToast = g_toastText; });
                if (!dlToast.empty()) break;
            }
            P(L"download toast=%ls\n", dlToast.c_str());
        }
        int dstate = -1;
        long long dsize = 0;
        std::wstring dname, derr;
        for (int i = 0; i < 400; i++) {
            Sleep(200);
            UiRunOnUi([&]() {
                auto vs = g_downloads.Snapshot();
                if (!vs.empty()) {
                    dstate = vs[0].state;
                    dsize = vs[0].done;
                    dname = vs[0].fileName;
                    derr = vs[0].err;
                }
            });
            if (dstate == 2 || dstate == 3) break;
        }
        P(L"download state=%d done=%lld name=%ls err=%ls\n", dstate, dsize, dname.c_str(), derr.c_str());
        // 8b2. 下载历史已写入
        {
            int hn = 0;
            UiRunOnUi([&]() { hn = (int)g_dlHistory.size(); });
            P(L"history entries=%d\n", hn);
        }
        bool fileOk = false;
        {
            WIN32_FILE_ATTRIBUTE_DATA fa;
            if (GetFileAttributesExW((dirNow + L"\\" + dname).c_str(), GetFileExInfoStandard, &fa)) {
                long long fsz = ((long long)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
                fileOk = fsz > 100000 && (dsize == 0 || fsz == dsize);   // 文件已存在时任务直接算完成（done=0）
            }
        }
        P(L"download fileOk=%d\n", fileOk ? 1 : 0);
        // 8b. 已下载缓存 + 点已下载行直接播本地文件
        {
            Sleep(2500);
            bool hasFile = false;
            UiRunOnUi([&]() { hasFile = g_downloadedFiles.count(dname) > 0; });
            P(L"downloaded cache has=%d name=%ls\n", hasFile ? 1 : 0, dname.c_str());
            clickId(HIT_SONG_ROW, 1, L"play-local-row1");
            Sleep(3500);
            st = stNow();
            P(L"local play %ls\n", fmtState(st).c_str());
        }
        // 8c. 音质设置循环（先到设置页）
        clickId(HIT_NAV, 4, L"nav-settings2");
        {
            int q0 = 0, q1 = 0, q2 = 0, q3 = 0, dq = 0;
            UiRunOnUi([&]() { q0 = g_playQuality; });
            clickId(HIT_SET_PLAYBR, -1, L"play-quality");
            UiRunOnUi([&]() { q1 = g_playQuality; });
            clickId(HIT_SET_PLAYBR, -1, L"play-quality");
            UiRunOnUi([&]() { q2 = g_playQuality; });
            clickId(HIT_SET_PLAYBR, -1, L"play-quality");
            UiRunOnUi([&]() { q3 = g_playQuality; });
            clickId(HIT_SET_DLBR, -1, L"dl-quality");
            UiRunOnUi([&]() { dq = g_dlQuality; });
            std::wstring qToast;
            UiRunOnUi([&]() { qToast = g_toastText; });
            P(L"quality play seq=%d,%d,%d,%d dlNow=%d toast=%ls\n", q0, q1, q2, q3, dq, qToast.c_str());
        }
        // 8d. 榜单页「全部下载」
        clickId(HIT_NAV, 1, L"nav-rank2");
        waitFlag([]() { return g_rankLoading; }, 20000);
        clickId(HIT_PAGE_ALLDL, 2, L"all-dl-rank");
        std::wstring allToast;
        for (int i = 0; i < 40; i++) {
            Sleep(150);
            UiRunOnUi([&]() { allToast = g_toastText; });
            if (allToast.find(L"已加入") != std::wstring::npos) break;
        }
        P(L"all-dl toast=%ls\n", allToast.c_str());
        {
            int qn = 0;
            UiRunOnUi([&]() { qn = (int)g_downloads.Snapshot().size(); });
            P(L"all-dl queue=%d\n", qn);
        }

        std::wstring shot = outPath + L".bmp";
        UiRunOnUi([&]() { UiSaveShot(shot.c_str()); });
        P(L"DONE\n");
        if (f) fclose(f);
        PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
    }).detach();
}
