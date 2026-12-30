// 歌词接口自测：搜索 → 取歌词 → 解压/解码 → LRC 解析 → 打印前几行。
#include "common.h"

#include <cstdio>
#include <clocale>

int main() {
    std::vector<Song> songs;
    std::wstring err;
    bool ok = KwSearch(L"晴天", 1, 3, songs, err);
    printf("search ok=%d n=%d err=%s\n", ok ? 1 : 0, (int)songs.size(), WideToUtf8(err).c_str());
    for (size_t i = 0; i < songs.size(); i++) {
        const Song& s = songs[i];
        std::wstring lrc;
        bool lok = KwGetLyric(s, lrc, err);
        printf("song[%d] id=%s title=%s artist=%s lyricOK=%d err=%s lrcLen=%d\n", (int)i,
               WideToUtf8(s.id).c_str(), WideToUtf8(s.title).c_str(), WideToUtf8(s.artist).c_str(), lok ? 1 : 0,
               WideToUtf8(err).c_str(), (int)lrc.size());
        if (!lok) continue;
        auto lines = ParseLrc(lrc);
        printf("  parsed lines=%d\n", (int)lines.size());
        for (size_t k = 0; k < lines.size() && k < 5; k++)
            printf("  [%lld] %s\n", (long long)lines[k].timeMs, WideToUtf8(lines[k].text).c_str());
    }
    return 0;
}
