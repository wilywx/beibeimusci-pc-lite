// 下载队列：最多 2 个并发，Range 断点续传（.part），文件名 "歌手 - 标题.ext"。
#include "common.h"

#include <algorithm>
#include <cstdio>
#include <vector>

Downloads g_downloads;

void Downloads::Init(const std::wstring& dir) {
    std::lock_guard lk(mu_);
    dir_ = dir;
}

void Downloads::SetDir(const std::wstring& dir) {
    {
        std::lock_guard lk(mu_);
        dir_ = dir;
    }
    SaveSetting(L"DownloadDir", dir);
}

std::wstring Downloads::Dir() {
    std::lock_guard lk(mu_);
    return dir_;
}

// ---------------- 下载历史（跨重启保存） ----------------

static std::wstring HistoryPath() {
    std::wstring dir = DirOfConfig();
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir + L"\\history.ini";
}

std::vector<Downloads::HistoryEntry> Downloads::LoadHistory() {
    std::vector<HistoryEntry> out;
    FILE* f = _wfopen(HistoryPath().c_str(), L"r, ccs=UTF-8");
    if (!f) return out;
    wchar_t line[1024];
    while (fgetws(line, 1024, f)) {
        std::wstring s = line;
        while (!s.empty() && (s.back() == L'\n' || s.back() == L'\r')) s.pop_back();
        if (s.empty()) continue;
        // 格式：文件名|大小|来源|时间
        std::vector<std::wstring> parts;
        size_t start = 0;
        for (size_t i = 0; i <= s.size(); i++) {
            if (i == s.size() || s[i] == L'|') {
                parts.push_back(s.substr(start, i - start));
                start = i + 1;
            }
        }
        if (parts.size() == 4) {
            HistoryEntry h;
            h.fileName = parts[0];
            h.size = _wtoi64(parts[1].c_str());
            h.source = parts[2];
            h.time = parts[3];
            out.push_back(h);
        }
    }
    fclose(f);
    return out;
}

void Downloads::SaveHistory(const std::vector<HistoryEntry>& h) {
    FILE* f = _wfopen(HistoryPath().c_str(), L"w, ccs=UTF-8");
    if (!f) return;
    for (const auto& e : h) {
        fwprintf(f, L"%ls|%lld|%ls|%ls\n", e.fileName.c_str(), (long long)e.size, e.source.c_str(),
                 e.time.c_str());
    }
    fclose(f);
}

void Downloads::Add(const Song& s, int quality, const wchar_t* source) {
    if (s.id.empty()) return;
    auto t = std::make_shared<DownloadTask>();
    t->song = s;
    t->quality = quality;
    if (source) t->source = source;
    {
        std::lock_guard lk(mu_);
        tasks_.push_back(t);
    }
    Pump();
}

void Downloads::ClearFinished() {
    std::lock_guard lk(mu_);
    std::vector<std::shared_ptr<DownloadTask>> keep;
    for (auto& t : tasks_) {
        int st = t->state.load();
        if (st == 2 || st == 3) continue;
        keep.push_back(t);
    }
    tasks_.swap(keep);
}

bool Downloads::RemoveTask(uintptr_t token) {
    std::lock_guard lk(mu_);
    for (auto it = tasks_.begin(); it != tasks_.end(); ++it) {
        if ((uintptr_t)it->get() != token) continue;
        if ((*it)->running.load()) return false;
        tasks_.erase(it);
        return true;
    }
    return false;
}

std::vector<Downloads::View> Downloads::Snapshot() {
    std::lock_guard lk(mu_);
    std::vector<View> out;
    out.reserve(tasks_.size());
    for (auto& t : tasks_) {
        if (t->canceled.load()) continue;
        View v;
        v.token = (uintptr_t)t.get();
        v.state = t->state.load();
        v.done = t->done.load();
        v.total = t->total.load();
        v.err = t->err;
        v.fileName = t->name.empty() ? (t->song.artist + L" - " + t->song.title) : t->name;
        v.source = t->source;
        v.speed = (double)t->speed.load();
        out.push_back(v);
    }
    return out;
}

static std::shared_ptr<DownloadTask> FindTask(std::vector<std::shared_ptr<DownloadTask>>& tasks, uintptr_t token) {
    for (auto& t : tasks)
        if ((uintptr_t)t.get() == token) return t;
    return nullptr;
}

void Downloads::Pause(uintptr_t token) {
    std::shared_ptr<DownloadTask> t;
    {
        std::lock_guard lk(mu_);
        t = FindTask(tasks_, token);
    }
    if (!t) return;
    int st = t->state.load();
    if (st == 0 || st == 1) {
        t->stop = true;
        t->wantPause = true;
        t->speed = 0;
        if (!t->running.load()) t->state = 4;
    }
}

void Downloads::Resume(uintptr_t token) {
    std::shared_ptr<DownloadTask> t;
    {
        std::lock_guard lk(mu_);
        t = FindTask(tasks_, token);
    }
    if (!t) return;
    if (t->state.load() == 4) {
        t->stop = false;
        t->wantPause = false;
        t->state = 0;
        Pump();
    }
}

void Downloads::PauseAll() {
    std::vector<std::shared_ptr<DownloadTask>> list;
    {
        std::lock_guard lk(mu_);
        list = tasks_;
    }
    for (auto& t : list) {
        if (t->state.load() == 0 || t->state.load() == 1) {
            t->stop = true;
            t->wantPause = true;
            t->speed = 0;
            if (!t->running.load()) t->state = 4;
        }
    }
}

void Downloads::ResumeAll() {
    {
        std::lock_guard lk(mu_);
        for (auto& t : tasks_) {
            if (t->state.load() == 4) {
                t->stop = false;
                t->wantPause = false;
                t->state = 0;
            }
        }
    }
    Pump();
}

void Downloads::Retry(uintptr_t token) {
    std::shared_ptr<DownloadTask> t;
    {
        std::lock_guard lk(mu_);
        t = FindTask(tasks_, token);
    }
    if (!t) return;
    if (t->state.load() == 3 || t->state.load() == 4) {
        {
            std::lock_guard lk(mu_);
            t->err.clear();
        }
        t->stop = false;
        t->wantPause = false;
        t->state = 0;
        Pump();
    }
}

void Downloads::Cancel(uintptr_t token) {
    std::shared_ptr<DownloadTask> t;
    {
        std::lock_guard lk(mu_);
        t = FindTask(tasks_, token);
    }
    if (!t) return;
    if (t->state.load() == 2 || t->state.load() == 3) return;
    t->canceled = true;
    t->stop = true;
    t->wantPause = false;
    t->speed = 0;
    if (!t->running.load()) {
        std::lock_guard lk(mu_);
        tasks_.erase(std::remove(tasks_.begin(), tasks_.end(), t), tasks_.end());
    }
    Pump();
}

void Downloads::Pump() {
    std::vector<std::shared_ptr<DownloadTask>> toStart;
    {
        std::lock_guard lk(mu_);
        int running = 0;
        for (auto& t : tasks_)
            if (t->state.load() == 1 && t->running.load()) running++;
        DWORD now = GetTickCount();
        for (auto& t : tasks_) {
            if (t->state.load() == 1 && t->running.load()) {
                // 计算速度
                if (t->lastTick == 0) {
                    t->lastTick = now;
                    t->lastBytes = t->done.load();
                } else {
                    DWORD dt = now - t->lastTick;
                    if (dt >= 1000) {
                        int64_t d = t->done.load();
                        t->speed = dt > 0 ? ((d - t->lastBytes) * 1000 / (int64_t)dt) : 0;
                        t->lastBytes = d;
                        t->lastTick = now;
                    }
                }
            }
            if (running < 2 && t->state.load() == 0 && !t->stop.load() && !t->running.load() &&
                !t->canceled.load()) {
                t->state = 1;
                t->stop = false;
                t->wantPause = false;
                t->running = true;
                t->lastTick = now;
                t->lastBytes = t->done.load();
                running++;
                toStart.push_back(t);
            }
        }
    }
    for (auto& t : toStart) {
        std::thread([this, t]() { RunTask(t); }).detach();
    }
}

static std::mutex g_histMu;

void Downloads::RunTask(std::shared_ptr<DownloadTask> t) {
    struct ExitGuard {
        Downloads* self;
        std::shared_ptr<DownloadTask> t;
        ~ExitGuard() {
            t->running = false;
            t->speed = 0;
            bool canceled = t->canceled.load();
            bool pause = t->stop.load() && t->wantPause.load();
            if (canceled) {
                std::lock_guard lk(self->mu_);
                self->tasks_.erase(std::remove(self->tasks_.begin(), self->tasks_.end(), t), self->tasks_.end());
            } else if (pause && t->state.load() == 1) {
                t->state = 4;
            }
            self->Pump();
        }
    } guard{this, t};

    auto fail = [&](const std::wstring& msg) {
        if (t->canceled.load() || t->stop.load()) return;
        {
            std::lock_guard lk(mu_);
            t->err = msg;
        }
        t->state = 3;
    };
    auto sleepCheck = [&](DWORD ms) {
        while (ms > 0 && !t->stop.load()) {
            DWORD step = ms > 50 ? 50 : ms;
            Sleep(step);
            ms -= step;
        }
        return t->stop.load();
    };
    if (t->stop.load()) return;
    std::wstring dir;
    {
        std::lock_guard lk(mu_);
        dir = dir_;
    }
    CreateDirectoryW(dir.c_str(), NULL);

    std::wstring url, ext, err;
    if (!KwGetStreamURL(t->song, t->quality, url, ext, err)) {
        fail(err);
        return;
    }
    if (t->stop.load()) return;
    std::wstring base = SanitizeFileName(t->song.artist) + L" - " + SanitizeFileName(t->song.title);
    std::wstring fileName = base + L"." + ext;
    std::wstring finalPath = dir + L"\\" + fileName;
    std::wstring partPath = finalPath + L".part";
    {
        std::lock_guard lk(mu_);
        t->name = fileName;
    }
    // 已存在同名成品：直接算完成
    if (GetFileAttributesW(finalPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
        t->state = 2;
        return;
    }

    int64_t resume = 0;
    {
        WIN32_FILE_ATTRIBUTE_DATA fa;
        if (GetFileAttributesExW(partPath.c_str(), GetFileExInfoStandard, &fa))
            resume = ((int64_t)fa.nFileSizeHigh << 32) | (int64_t)fa.nFileSizeLow;
    }
    t->done = resume;

    std::vector<char> buf(65536);
    int failures = 0;
    bool finished = false;
    for (int round = 0; round < 16 && !finished; round++) {
        if (t->stop.load()) return;
        HttpStream hs;
        if (!hs.Open(url, resume, L"kwplayerhd_ar_4.3.0.9")) {
            failures++;
            if (sleepCheck(400 * failures)) return;
            continue;
        }
        if (hs.status != 200 && hs.status != 206) {
            hs.Close();
            fail(L"下载失败：HTTP " + std::to_wstring(hs.status));
            return;
        }
        bool rangeOk = hs.status == 206;
        if (resume > 0) Log(L"[dl] resume %ls from=%lld status=%lu rangeOk=%d", fileName.c_str(), (long long)resume, hs.status, rangeOk ? 1 : 0);
        if (resume > 0 && !rangeOk) {
            // 服务器忽略 Range，从头下载
            resume = 0;
            DeleteFileW(partPath.c_str());
            t->done = 0;
        }
        t->total = hs.contentLen > 0 ? hs.contentLen + (rangeOk ? resume : 0) : 0;
        HANDLE h = CreateFileW(partPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, NULL,
                               resume > 0 ? OPEN_ALWAYS : CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h == INVALID_HANDLE_VALUE) {
            hs.Close();
            fail(L"无法创建下载文件（目录不可写？）");
            return;
        }
        if (resume > 0) {
            LARGE_INTEGER li;
            li.QuadPart = resume;
            SetFilePointerEx(h, li, NULL, FILE_BEGIN);
            SetEndOfFile(h);
        }
        int64_t done = resume;
        bool ioErr = false;
        bool stopped = false;
        for (;;) {
            if (t->stop.load()) { stopped = true; break; }
            int n = hs.Read(buf.data(), (int)buf.size());
            if (n < 0) {
                ioErr = true;
                break;
            }
            if (n == 0) break;
            DWORD w = 0;
            if (!WriteFile(h, buf.data(), (DWORD)n, &w, NULL) || (int)w != n) {
                ioErr = true;
                break;
            }
            done += n;
            t->done = done;
        }
        CloseHandle(h);
        hs.Close();
        resume = done;
        if (stopped) return;
        if (ioErr) {
            failures++;
            if (failures > 5) {
                fail(L"下载中断（网络错误），已保留断点");
                return;
            }
            if (sleepCheck(300 * failures)) return;
            continue;
        }
        int64_t total = t->total.load();
        if (total > 0 && done < total) {
            // 连接提前断开，续传
            failures++;
            if (failures > 5) {
                fail(L"下载不完整，已保留断点");
                return;
            }
            if (sleepCheck(200)) return;
            continue;
        }
        finished = true;
    }
    if (!finished) {
        fail(L"下载失败（重试次数过多）");
        return;
    }
    if (t->stop.load()) return;
    if (!MoveFileExW(partPath.c_str(), finalPath.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        fail(L"重命名失败（文件被占用？）");
        return;
    }
    // 下载歌词（设置默认开启）：lrc 与歌曲同名放在同目录
    if (LoadSetting(L"DownloadLyrics") != L"0") {
        std::wstring lrcPath = dir + L"\\" + base + L".lrc";
        if (GetFileAttributesW(lrcPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
            std::wstring lrc, lerr;
            if (KwGetLyric(t->song, lrc, lerr) && !TrimW(lrc).empty()) {
                // GBK 编码写入：千千静听等老播放器按 ANSI/GBK 读取
                std::string gbk = WideToGbk(lrc);
                FILE* lf = _wfopen(lrcPath.c_str(), L"wb");
                if (lf) {
                    fwrite(gbk.data(), 1, gbk.size(), lf);
                    fclose(lf);
                }
            }
        }
    }
    t->state = 2;
    // 写入下载历史（跨重启保存）
    {
        std::lock_guard hl(g_histMu);
        // 每次从磁盘重读，避免清空历史后旧缓存把记录写回来
        std::vector<HistoryEntry> hist = LoadHistory();
        HistoryEntry e;
        e.fileName = fileName;
        e.size = t->total.load() > 0 ? t->total.load() : t->done.load();
        e.source = t->source;
        SYSTEMTIME st;
        GetLocalTime(&st);
        wchar_t tb[32];
        swprintf(tb, 32, L"%02d:%02d", st.wHour, st.wMinute);
        e.time = tb;
        hist.push_back(e);
        SaveHistory(hist);
    }
}
