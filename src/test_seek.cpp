// 试验：dr_mp3 从文件中段（Range 续播偏移）初始化是否可行。
#include "common.h"

#define DR_MP3_IMPLEMENTATION
#include "../third_party/dr_mp3.h"

#include <cstdio>

int main() {
    std::vector<Song> songs;
    std::wstring err;
    bool ok = KwSearch(L"晴天", 1, 5, songs, err);
    printf("search ok=%d n=%d\n", ok ? 1 : 0, (int)songs.size());
    if (!ok || songs.empty()) return 1;
    std::wstring url, ext;
    if (!KwGetStreamURL(songs[0], 0, url, ext, err)) {
        printf("stream err\n");
        return 1;
    }
    HttpStream hs;
    if (!hs.Open(url, 0, L"kwplayerhd_ar_4.3.0.9")) {
        printf("open err\n");
        return 1;
    }
    std::vector<char> data;
    char buf[65536];
    for (;;) {
        int n = hs.Read(buf, sizeof(buf));
        if (n <= 0) break;
        data.insert(data.end(), buf, buf + n);
    }
    hs.Close();
    printf("downloaded=%d ext=%ls status=%lu\n", (int)data.size(), ext.c_str(), hs.status);

    const double durMs = 269000.0;
    int offsets[] = {0, 1024 * 1024, 3335300, 5396471, 8000000};
    for (int off : offsets) {
        size_t sz = data.size() > (size_t)off ? data.size() - (size_t)off : 0;
        if (sz < 1000) continue;
        drmp3 mp3;
        drmp3_bool32 init = drmp3_init_memory(&mp3, data.data() + off, sz, NULL);
        if (!init) {
            printf("off=%d init=0\n", off);
            continue;
        }
        short pcm[4096 * 2];
        drmp3_uint64 f1 = drmp3_read_pcm_frames_s16(&mp3, 4096, pcm);
        // 解码 5 秒的数据，看是否还有效
        drmp3_uint64 total = f1;
        for (int i = 0; i < 40; i++) total += drmp3_read_pcm_frames_s16(&mp3, 4096, pcm);
        double startMs = (double)off / (double)data.size() * durMs;
        printf("off=%d init=1 rate=%u ch=%u firstFrame=%llu framesIn45k=%llu (startMs~%.0f)\n", off,
               (unsigned)mp3.sampleRate, (unsigned)mp3.channels, (unsigned long long)f1,
               (unsigned long long)total, startMs);
    }
    return 0;
}
