// 在线曲库直连协议：与 Go 版 internal/source/kw 一致。
#include "common.h"

#include <cstdlib>
#include <cstring>
#include <random>
#include <algorithm>
#include <ctime>

extern "C" {
#include "../third_party/cJSON.h"
}

// 协议固定标识（长安 CS75 车机通道包身份，非账号凭据）
static const char* kPackageName = "cn.kuwo.kwmusiccar.coexist";
static const char* kPackageSign = "6a8ce6628aa0fb6a57e4b1227c93cc7cfecfd5dd";
static const char* kUser = "457358150793";
static const char* kProd = "kwplayerhd_ar_4.3.0.9";
static const char* kSrcAPK = "kwplayerhd_ar_4.3.0.9_ChangAn-CS75.apk";
static const char* kVipver = "4.3.0.9";
static const char* kUA = "kwplayerhd_ar_4.3.0.9";
static const char* kSearchUID = "2977785087";
static const char* kSearchVer = "kwplayerhd_ar_4.3.0.9";
static const char* kSearchVipver = "4309";

extern std::string KwDesEncryptBase64(const std::string& data);

static std::string Identity() {
    std::string s = "user=";
    s += kUser;
    s += "&prod=";
    s += kProd;
    s += "&corp=kuwo&vipver=";
    s += kVipver;
    s += "&source=";
    s += kSrcAPK;
    s += "&packageName=";
    s += kPackageName;
    s += "&packageSign=";
    s += kPackageSign;
    return s;
}

static std::string Mobi(const std::string& params, bool* ok = nullptr) {
    std::string q = KwDesEncryptBase64(Identity() + params);
    std::wstring url = L"http://mobi.kuwo.cn/mobi.s?f=kuwo&q=" + Utf8ToWide(q);
    DWORD status = 0;
    std::string body = HttpGetA(url, kUA, 15000, &status);
    if (status >= 400) {
        if (ok) *ok = false;
        return "";
    }
    if (body == "AD09") {
        if (ok) *ok = false;
        return "";
    }
    if (ok) *ok = true;
    return body;
}

static std::string KvGet(const std::string& text, const std::string& key) {
    std::string prefix = key + "=";
    for (auto& line : SplitLines(text)) {
        std::string t = TrimA(line);
        if (t.compare(0, prefix.size(), prefix) == 0) return TrimA(t.substr(prefix.size()));
    }
    return "";
}

static int ParseRid(const std::wstring& s) {
    std::wstring t = s;
    size_t p = t.find(L'_');
    if (p != std::wstring::npos) t = t.substr(p + 1);
    return _wtoi(TrimW(t).c_str());
}

// ---------------- JSON 取值 ----------------

static std::wstring JStr(cJSON* o, std::initializer_list<const char*> keys) {
    if (!o) return L"";
    for (const char* k : keys) {
        cJSON* it = cJSON_GetObjectItemCaseSensitive(o, k);
        if (!it) continue;
        std::string v;
        if (cJSON_IsString(it) && it->valuestring) {
            v = it->valuestring;
        } else if (cJSON_IsNumber(it)) {
            char buf[48];
            if (it->valuedouble == (double)(long long)it->valuedouble && it->valuedouble < 1e15)
                snprintf(buf, sizeof(buf), "%lld", (long long)it->valuedouble);
            else
                snprintf(buf, sizeof(buf), "%.0f", it->valuedouble);
            v = buf;
        } else if (cJSON_IsBool(it)) {
            v = cJSON_IsTrue(it) ? "1" : "0";
        }
        if (!v.empty() && v != "null" && v != "0") return Utf8ToWide(v);
    }
    return L"";
}

static int JInt(cJSON* o, std::initializer_list<const char*> keys) {
    std::wstring w = JStr(o, keys);
    if (w.empty()) return 0;
    return _wtoi(w.c_str());
}

// ---------------- 搜索 ----------------

static cJSON* AbsListFromBody(const std::string& body) {
    cJSON* root = cJSON_Parse(body.c_str());
    if (!root) return nullptr;
    cJSON* arr = cJSON_GetObjectItemCaseSensitive(root, "abslist");
    if (!arr || !cJSON_IsArray(arr) || cJSON_GetArraySize(arr) == 0) {
        cJSON_Delete(root);
        return nullptr;
    }
    return root;   // 调用方释放；arr 从 root 取
}

// 与 Go 版 searchRaw 一致：三个主机依次尝试；解析失败时把单引号替换成双引号重试。
static cJSON* SearchRaw(const std::wstring& kw, int page, int size, const char* ft) {
    static const char* hosts[] = {"http://search.kuwo.cn/r.s?", "https://search.kuwo.cn/r.s?", "http://mobi.kuwo.cn/r.s?"};
    int pn = page - 1;
    if (pn < 0) pn = 0;
    std::string query = "client=kt&all=" + UrlEncodeJava(WideToUtf8(kw)) + "&pn=" + std::to_string(pn) +
                        "&rn=" + std::to_string(size) + "&uid=" + kSearchUID + "&ver=" + kSearchVer +
                        "&ft=" + ft +
                        "&cluster=0&strategy=2012&encoding=utf8&rformat=json&vermerge=1&mobi=1&iscar=1&presell=1"
                        "&vipver=" +
                        kSearchVipver;
    for (const char* host : hosts) {
        std::string body = HttpGetA(Utf8ToWide(std::string(host) + query), kUA, 15000);
        body = TrimA(body);
        if (body.empty()) continue;
        cJSON* root = AbsListFromBody(body);
        if (root) return root;
        std::string fixed = body;
        for (auto& c : fixed)
            if (c == '\'') c = '"';
        root = AbsListFromBody(fixed);
        if (root) return root;
    }
    return nullptr;
}

static bool SongFromSearch(cJSON* o, Song& s) {
    std::wstring id = JStr(o, {"DC_TARGETID", "MUSICRID"});
    if (id.compare(0, 6, L"MUSIC_") == 0) id = id.substr(6);
    if (id.empty()) return false;
    s.id = id;
    s.title = JStr(o, {"SONGNAME", "NAME"});
    s.artist = JStr(o, {"ARTIST", "FARTIST"});
    s.album = JStr(o, {"ALBUM"});
    s.durationSec = JInt(o, {"DURATION"});
    return true;
}

bool KwSearch(const std::wstring& keyword, int page, int size, std::vector<Song>& out, std::wstring& error) {
    out.clear();
    std::wstring kw = TrimW(keyword);
    if (kw.empty()) {
        error = L"请输入关键词";
        return false;
    }
    cJSON* root = SearchRaw(kw, page, size, "music");
    if (!root) {
        error = L"搜索失败：没有拿到结果，请检查网络";
        return false;
    }
    cJSON* arr = cJSON_GetObjectItemCaseSensitive(root, "abslist");
    int n = cJSON_GetArraySize(arr);
    for (int i = 0; i < n; i++) {
        cJSON* o = cJSON_GetArrayItem(arr, i);
        Song s;
        if (SongFromSearch(o, s)) out.push_back(s);
    }
    cJSON_Delete(root);
    if (out.empty()) {
        error = L"没有找到歌曲";
        return false;
    }
    return true;
}

bool KwSearchPlaylists(const std::wstring& keyword, std::vector<PlaylistInfo>& out, std::wstring& error) {
    out.clear();
    std::wstring kw = TrimW(keyword);
    if (kw.empty()) {
        error = L"请输入歌单关键词或歌单编号";
        return false;
    }
    cJSON* root = SearchRaw(kw, 1, 30, "playlist");
    if (!root) {
        error = L"歌单搜索失败：没有拿到结果，请检查网络";
        return false;
    }
    cJSON* arr = cJSON_GetObjectItemCaseSensitive(root, "abslist");
    int n = cJSON_GetArraySize(arr);
    for (int i = 0; i < n; i++) {
        cJSON* o = cJSON_GetArrayItem(arr, i);
        PlaylistInfo p;
        p.id = JStr(o, {"playlistid", "DC_TARGETID"});
        if (p.id.empty()) continue;
        p.name = JStr(o, {"name"});
        p.nickname = JStr(o, {"nickname"});
        p.trackCount = JInt(o, {"songnum"});
        p.playCount = _wtoi64(JStr(o, {"playcnt"}).c_str());
        out.push_back(p);
    }
    cJSON_Delete(root);
    if (out.empty()) {
        error = L"没有找到歌单";
        return false;
    }
    return true;
}

// ---------------- 榜单 ----------------

const std::vector<RankInfo>& KwRanks() {
    static const std::vector<RankInfo> ranks = {
        {L"93", L"飙升榜"},        {L"16", L"热歌榜"},        {L"17", L"新歌榜"},       {L"145", L"畅销榜"},
        {L"104", L"先锋榜"},       {L"284", L"热评榜"},        {L"187", L"流行趋势榜"},  {L"151", L"音乐人原创榜"},
        {L"22", L"欧美榜"},        {L"182", L"粤语榜"},        {L"183", L"日语榜"},      {L"184", L"韩语榜"},
        {L"278", L"古风音乐榜"},    {L"242", L"电音榜"},        {L"329", L"说唱榜"},      {L"26", L"经典榜"},
        {L"185", L"最强翻唱榜"},    {L"296", L"车载嗨曲榜"},    {L"328", L"车载歌曲榜"},  {L"255", L"KTV热歌榜"},
        {L"297", L"跑步健身榜"},    {L"283", L"枕边轻音乐榜"},  {L"64", L"影视榜"},       {L"154", L"综艺榜"},
        {L"69", L"儿童歌曲榜"},     {L"12", L"Billboard Hot 100"}, {L"15", L"日本ORICON榜"}, {L"265", L"韩国Genie榜"},
        {L"286", L"KKbox风云榜"}};
    return ranks;
}

bool KwRankSongs(const std::wstring& rankId, int page, int size, std::vector<Song>& out, std::wstring& error) {
    out.clear();
    int pn = page - 1;
    if (pn < 0) pn = 0;
    std::wstring url = L"https://kbangserver.kuwo.cn/ksong.s?from=pc&fmt=json&pn=" + std::to_wstring(pn) +
                       L"&rn=" + std::to_wstring(size) + L"&type=bang&data=content&id=" + rankId;
    std::string body = HttpGetA(url, kUA, 15000);
    cJSON* root = cJSON_Parse(body.c_str());
    if (!root) {
        error = L"榜单数据无法解析";
        return false;
    }
    cJSON* arr = cJSON_GetObjectItemCaseSensitive(root, "musiclist");
    if (!arr || !cJSON_IsArray(arr)) {
        cJSON_Delete(root);
        error = L"该榜单暂时没有歌曲";
        return false;
    }
    int n = cJSON_GetArraySize(arr);
    for (int i = 0; i < n; i++) {
        cJSON* o = cJSON_GetArrayItem(arr, i);
        Song s;
        s.id = JStr(o, {"id"});
        s.title = JStr(o, {"name"});
        s.artist = JStr(o, {"artist"});
        s.album = JStr(o, {"album"});
        s.durationSec = JInt(o, {"song_duration", "duration"});
        if (!s.id.empty()) out.push_back(s);
    }
    cJSON_Delete(root);
    if (out.empty()) {
        error = L"该榜单暂时没有歌曲";
        return false;
    }
    return true;
}

// ---------------- 歌单 ----------------

bool KwPlaylistSongs(const std::wstring& playlistId, int page, int size, std::vector<Song>& out, std::wstring& error) {
    out.clear();
    if (playlistId.empty()) {
        error = L"歌单编号无效";
        return false;
    }
    if (size <= 0) size = 50;
    if (page < 1) page = 1;
    int pn = page - 1;
    std::wstring url = L"http://nplserver.kuwo.cn/pl.svc?op=getlistinfo&pid=" +
                       Utf8ToWide(UrlEncodeJava(WideToUtf8(TrimW(playlistId)))) + L"&pn=" + std::to_wstring(pn) +
                       L"&rn=" + std::to_wstring(size) +
                       L"&encode=utf8&keyset=pl2012&identity=kuwo&pcmp4=1&vipver=MUSIC_9.1.1.2_W1&newver=1";
    std::string body = HttpGetA(url, kUA, 15000);
    cJSON* root = cJSON_Parse(body.c_str());
    if (!root) {
        error = L"歌单数据无法解析";
        return false;
    }
    cJSON* arr = cJSON_GetObjectItemCaseSensitive(root, "musiclist");
    if (!arr || !cJSON_IsArray(arr)) {
        cJSON_Delete(root);
        error = L"歌单不存在或没有歌曲";
        return false;
    }
    int n = cJSON_GetArraySize(arr);
    for (int i = 0; i < n; i++) {
        cJSON* o = cJSON_GetArrayItem(arr, i);
        Song s;
        s.id = JStr(o, {"id"});
        s.title = JStr(o, {"displaysongname", "name"});
        s.artist = JStr(o, {"displayartistname", "artist"});
        s.album = JStr(o, {"displayalbumname", "album"});
        s.durationSec = JInt(o, {"duration"});
        if (!s.id.empty()) out.push_back(s);
    }
    cJSON_Delete(root);
    if (out.empty()) {
        error = L"歌单不存在或没有歌曲";
        return false;
    }
    return true;
}

// ---------------- 取流 ----------------

static std::wstring SongURL(int rid, const char* br, const char* format) {
    std::string params = std::string("&type=convert_url2&br=") + br + "&format=" + format + "&sig=0&rid=" +
                         std::to_string(rid) + "&priority=bitrate&loginUid=0&network=WIFI";
    bool ok = false;
    std::string body = Mobi(params, &ok);
    if (!ok) return L"";
    return Utf8ToWide(KvGet(body, "url"));
}

bool KwGetStreamURL(const Song& s, int quality, std::wstring& url, std::wstring& ext, std::wstring& error) {
    int rid = ParseRid(s.id);
    if (rid <= 0) {
        error = L"歌曲编号无效";
        return false;
    }
    struct Try {
        const char* br;
        const char* fmt;
    };
    std::vector<Try> tries;
    switch (quality) {
        case 1:   // 320k MP3（失败自动降 128k 兜底）
            tries.push_back({"320kmp3", "mp3"});
            tries.push_back({"128kmp3", "mp3"});
            break;
        case 2:   // 128k MP3
            tries.push_back({"128kmp3", "mp3"});
            break;
        case 3:   // 无损 FLAC（失败降 320k 再降 128k）
            tries.push_back({"2000kflac", "flac"});
            tries.push_back({"320kmp3", "mp3"});
            tries.push_back({"128kmp3", "mp3"});
            break;
        default:  // 自动：320k 优先，不可用降 128k
            tries.push_back({"320kmp3", "mp3"});
            tries.push_back({"128kmp3", "mp3"});
            break;
    }
    std::wstring last;
    for (auto& t : tries) {
        std::wstring u = SongURL(rid, t.br, t.fmt);
        if (u.empty()) continue;
        // 只接受 http(s) 地址
        if (u.compare(0, 7, L"http://") != 0 && u.compare(0, 8, L"https://") != 0) continue;
        url = u;
        std::wstring lower = u;
        for (auto& c : lower) c = (wchar_t)towlower(c);
        ext = (lower.find(L".flac") != std::wstring::npos) ? L"flac" : L"mp3";
        if (t.fmt == std::string("flac") && ext != L"flac") ext = L"mp3";
        return true;
    }
    error = L"未获取到播放地址（可能需要会员或已下架）";
    return false;
}

// ---------------- 歌词（KwDirect.lyric 逐行移植） ----------------

bool KwGetLyric(const Song& s, std::wstring& lrcOut, std::wstring& error) {
    lrcOut.clear();
    int rid = ParseRid(s.id);
    if (rid <= 0) {
        error = L"歌曲编号无效";
        return false;
    }
    std::string params = "&type=lyric&songname=&artist=&filename=&duration=0&req=2&lrcx=1&rid=" +
                         std::to_string(rid) + "&encode=utf8";
    bool ok = false;
    std::string raw = Mobi(params, &ok);
    if (!ok || raw.empty()) {
        error = L"歌词请求失败";
        return false;
    }
    size_t headEnd = raw.find("\r\n\r\n");
    size_t bodyAt = 0;
    if (headEnd != std::string::npos) {
        bodyAt = headEnd + 4;
    } else {
        headEnd = raw.find("\n\n");
        if (headEnd == std::string::npos) {
            error = L"歌词响应格式异常";
            return false;
        }
        bodyAt = headEnd + 2;
    }
    std::string head = raw.substr(0, headEnd);
    if (head.find("TP=none") != std::string::npos) {
        error = L"暂无歌词";
        return false;
    }
    std::string body = raw.substr(bodyAt);
    std::string unz;
    if (!ZlibInflate(body, unz)) {
        error = L"歌词解压失败";
        return false;
    }
    std::string enc = Base64Decode(TrimA(unz));
    if (enc.empty()) {
        error = L"歌词解码失败";
        return false;
    }
    static const char kKey[] = "yeelion";
    const size_t kl = 7;
    for (size_t i = 0; i < enc.size(); i++) enc[i] = (char)(enc[i] ^ kKey[i % kl]);
    // 去掉 <...> 逐字时间戳标记，还原标准 LRC
    std::string lrc;
    lrc.reserve(enc.size());
    bool inTag = false;
    for (char c : enc) {
        if (c == '<') {
            inTag = true;
            continue;
        }
        if (c == '>') {
            inTag = false;
            continue;
        }
        if (!inTag) lrc.push_back(c);
    }
    lrcOut = Utf8ToWide(lrc);
    if (TrimW(lrcOut).empty()) {
        error = L"暂无歌词";
        return false;
    }
    return true;
}

// ---------------- 热搜词 / 每日推荐 ----------------

std::vector<std::wstring> KwHotWords() {
    std::vector<std::wstring> out;
    bool ok = false;
    std::string body = Mobi("&type=hot_words&kset=dp&uid=2977785087", &ok);
    if (!ok || body.empty()) return out;
    for (const auto& line : SplitLines(body)) {
        std::wstring w = TrimW(Utf8ToWide(line));
        if (!w.empty()) {
            bool dup = false;
            for (const auto& e : out)
                if (e == w) dup = true;
            if (!dup) out.push_back(w);
        }
    }
    return out;
}

std::vector<PlaylistInfo> KwVipPlaylists(int count) {
    std::vector<PlaylistInfo> out;
    if (count <= 0) count = 20;
    // 1-100 页随机取一页（每页 30 条），打乱后取 count 个
    std::random_device rd;
    std::mt19937 rng(rd());
    int page = 1 + (int)(rng() % 100);
    std::wstring url = L"http://vip1.kuwo.cn/vip_adv/v2/vipzone/carSongList?type=hot&page=" + std::to_wstring(page) +
                       L"&pageSize=30";
    std::string body = HttpGetA(url, kUA, 10000);
    // 宽松解析：data.list[{sid,title,playNum,tag,pic}]
    size_t dp = body.find("\"list\":");
    if (dp == std::string::npos) return out;
    size_t p = body.find('[', dp);
    size_t pe = body.find(']', p);
    if (p == std::string::npos || pe == std::string::npos || pe <= p) return out;
    std::string arr = body.substr(p + 1, pe - p - 1);
    std::vector<PlaylistInfo> pool;
    size_t pos = 0;
    while (pos < arr.size()) {
        size_t ob = arr.find('{', pos);
        if (ob == std::string::npos) break;
        size_t cb = arr.find('}', ob);
        if (cb == std::string::npos) break;
        std::string o = arr.substr(ob, cb - ob + 1);
        pos = cb + 1;
        auto grabStr = [&](const char* key) -> std::wstring {
            std::string pat = std::string("\"") + key + "\":\"";
            size_t k = o.find(pat);
            if (k == std::string::npos) return L"";
            size_t vs = k + pat.size();
            size_t ve = o.find('"', vs);
            if (ve == std::string::npos) return L"";
            return Utf8ToWide(o.substr(vs, ve - vs));
        };
        auto grabNum = [&](const char* key) -> std::wstring {
            std::string pat = std::string("\"") + key + "\":";
            size_t k = o.find(pat);
            if (k == std::string::npos) return L"";
            size_t vs = k + pat.size();
            size_t ve = vs;
            while (ve < o.size() && (isdigit((unsigned char)o[ve]) || o[ve] == '-' || o[ve] == '.')) ve++;
            if (ve == vs) return L"";
            return Utf8ToWide(o.substr(vs, ve - vs));
        };
        std::wstring id = grabNum("sid");
        std::wstring name = grabStr("title");
        if (id.empty() || name.empty()) continue;
        PlaylistInfo pl;
        pl.id = id;
        pl.name = name;
        std::wstring tag = grabStr("tag");
        if (!tag.empty()) pl.nickname = tag;
        pl.playCount = _wtoi64(grabNum("playNum").c_str());
        pool.push_back(pl);
    }
    std::shuffle(pool.begin(), pool.end(), rng);
    if ((int)pool.size() > count) pool.resize(count);
    return pool;
}

std::vector<Song> KwDailyRecommend() {
    std::vector<Song> pool;
    std::wstring err;
    KwRankSongs(L"93", 1, 150, pool, err);
    if (pool.size() < 30) return pool;
    // 当天日期做种子：同一天结果固定，跨天重洗
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t key[16];
    swprintf(key, 16, L"%04d%02d%02d", st.wYear, st.wMonth, st.wDay);
    unsigned long seed = 0;
    for (const wchar_t* p = key; *p; p++) seed = seed * 131 + (unsigned long)*p;
    std::mt19937 rng(seed);
    std::shuffle(pool.begin(), pool.end(), rng);
    pool.resize(30);
    return pool;
}
