// 命令行协议自测：搜索 / 取流 / 榜单 / 歌单（不参与正式 exe）。
#include "common.h"

#include <cstdio>
#include <io.h>
#include <fcntl.h>

static void Out(const std::wstring& w) {
    std::string s = WideToUtf8(w);
    fwrite(s.data(), 1, s.size(), stdout);
}

int main() {
    SetConsoleOutputCP(65001);
    std::vector<Song> songs;
    std::wstring err;

    bool ok = KwSearch(L"晴天", 1, 5, songs, err);
    printf("search ok=%d n=%d err=", ok ? 1 : 0, (int)songs.size());
    Out(err);
    printf("\n");
    for (size_t i = 0; i < songs.size() && i < 3; i++) {
        const Song& s = songs[i];
        printf("#%d id=", (int)i);
        Out(s.id);
        printf(" | ");
        Out(s.title);
        printf(" | ");
        Out(s.artist);
        printf(" | ");
        Out(s.album);
        printf(" | %ds\n", s.durationSec);
    }
    if (ok && !songs.empty()) {
        std::wstring url, ext;
        bool got = KwGetStreamURL(songs[0], 0, url, ext, err);
        printf("stream ok=%d ext=%ls url=", got ? 1 : 0, ext.c_str());
        Out(url);
        printf(" err=");
        Out(err);
        printf("\n");
    }

    // 榜单
    {
        std::vector<Song> rs;
        bool rok = KwRankSongs(L"93", 1, 5, rs, err);
        printf("rank ok=%d n=%d err=", rok ? 1 : 0, (int)rs.size());
        Out(err);
        printf("\n");
        for (size_t i = 0; i < rs.size() && i < 2; i++) {
            printf("  rank#%d ", (int)i);
            Out(rs[i].title);
            printf(" - ");
            Out(rs[i].artist);
            printf(" (%ds)\n", rs[i].durationSec);
        }
    }

    // 歌单搜索 + 打开
    {
        std::vector<PlaylistInfo> pls;
        bool pok = KwSearchPlaylists(L"热门", pls, err);
        printf("plsearch ok=%d n=%d err=", pok ? 1 : 0, (int)pls.size());
        Out(err);
        printf("\n");
        for (size_t i = 0; i < pls.size() && i < 2; i++) {
            printf("  pl#%d ", (int)i);
            Out(pls[i].id);
            printf(" | ");
            Out(pls[i].name);
            printf(" | tracks=%d play=%lld\n", pls[i].trackCount, pls[i].playCount);
        }
        if (!pls.empty()) {
            std::vector<Song> ps;
            bool sok = KwPlaylistSongs(pls[0].id, 5, ps, err);
            printf("plsongs ok=%d n=%d err=", sok ? 1 : 0, (int)ps.size());
            Out(err);
            printf("\n");
            for (size_t i = 0; i < ps.size() && i < 2; i++) {
                printf("  pls#%d ", (int)i);
                Out(ps[i].title);
                printf(" - ");
                Out(ps[i].artist);
                printf(" (%ds)\n", ps[i].durationSec);
            }
        }
    }
    return 0;
}
