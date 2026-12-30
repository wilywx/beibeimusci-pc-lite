// 最小 zlib/DEFLATE 解压（RFC 1950/1951），供歌词解码使用（不引第三方库）。
#include "common.h"

#include <cstring>

namespace {

struct BitReader {
    const unsigned char* p = nullptr;
    size_t n = 0, pos = 0;
    unsigned bitbuf = 0;
    int bitcnt = 0;

    int nextBit() {
        if (bitcnt == 0) {
            if (pos >= n) return 0;
            bitbuf = p[pos++];
            bitcnt = 8;
        }
        int b = (int)(bitbuf & 1);
        bitbuf >>= 1;
        bitcnt--;
        return b;
    }
    unsigned bits(int k) {
        unsigned v = 0;
        for (int i = 0; i < k; i++) v |= (unsigned)nextBit() << i;
        return v;
    }
    void align() {
        bitcnt = 0;
        bitbuf = 0;
    }
};

const int kMaxBits = 15;

struct Huff {
    short count[kMaxBits + 1];
    short symbol[288];

    // 返回负数=码表非法（过度订阅）；0=完整；>0=不完整（允许，如单距离码）
    int build(const short* lengths, int n) {
        memset(count, 0, sizeof(count));
        for (int i = 0; i < n; i++) count[lengths[i]]++;
        if (count[0] == n) return 0;
        int left = 1;
        for (int len = 1; len <= kMaxBits; len++) {
            left <<= 1;
            left -= count[len];
            if (left < 0) return left;
        }
        short offs[kMaxBits + 1] = {0};
        for (int len = 1; len < kMaxBits; len++) offs[len + 1] = (short)(offs[len] + count[len]);
        for (int i = 0; i < n; i++)
            if (lengths[i]) symbol[offs[lengths[i]]++] = (short)i;
        return left;
    }

    int decode(BitReader& br) const {
        int code = 0, first = 0, index = 0;
        for (int len = 1; len <= kMaxBits; len++) {
            code |= br.nextBit();
            int cnt = count[len];
            if (code - cnt < first) return symbol[index + (code - first)];
            index += cnt;
            first += cnt;
            first <<= 1;
            code <<= 1;
        }
        return -1;
    }
};

bool InflateBlock(BitReader& br, const Huff& lit, const Huff& dist, std::string& out, size_t maxOut) {
    static const short kLenBase[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11, 13, 15, 17, 19, 23, 27,
                                       31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const short kLenExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                        2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const short kDistBase[30] = {1,    2,    3,    4,    5,    7,    9,    13,   17,   25,
                                        33,   49,   65,   97,   129,  193,  257,  385,  513,  769,
                                        1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static const short kDistExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
                                         6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    for (;;) {
        int sym = lit.decode(br);
        if (sym < 0) return false;
        if (sym < 256) {
            out.push_back((char)sym);
        } else if (sym == 256) {
            return true;
        } else {
            sym -= 257;
            if (sym >= 29) return false;
            int len = kLenBase[sym] + (int)br.bits(kLenExtra[sym]);
            int ds = dist.decode(br);
            if (ds < 0 || ds >= 30) return false;
            int d = kDistBase[ds] + (int)br.bits(kDistExtra[ds]);
            if ((size_t)d > out.size()) return false;
            for (int i = 0; i < len; i++) out.push_back(out[out.size() - (size_t)d]);
        }
        if (out.size() > maxOut) return false;
    }
}

}  // namespace

bool ZlibInflate(const std::string& in, std::string& out) {
    out.clear();
    if (in.size() < 6) return false;
    unsigned char cmf = (unsigned char)in[0], flg = (unsigned char)in[1];
    if ((cmf & 0x0F) != 8) return false;
    if (flg & 0x20) return false;   // 不支持预置字典
    BitReader br;
    br.p = (const unsigned char*)in.data() + 2;
    br.n = in.size() - 2;
    for (;;) {
        int last = br.nextBit();
        int type = (int)br.bits(2);
        if (type == 0) {
            br.align();
            if (br.pos + 4 > br.n) return false;
            unsigned len = (unsigned)br.p[br.pos] | ((unsigned)br.p[br.pos + 1] << 8);
            unsigned nlen = (unsigned)br.p[br.pos + 2] | ((unsigned)br.p[br.pos + 3] << 8);
            br.pos += 4;
            if ((len ^ 0xFFFFu) != nlen) return false;
            if (br.pos + len > br.n) return false;
            out.append((const char*)br.p + br.pos, len);
            br.pos += len;
        } else if (type == 1) {
            short ll[288], dl[30];
            for (int i = 0; i < 144; i++) ll[i] = 8;
            for (int i = 144; i < 256; i++) ll[i] = 9;
            for (int i = 256; i < 280; i++) ll[i] = 7;
            for (int i = 280; i < 288; i++) ll[i] = 8;
            for (int i = 0; i < 30; i++) dl[i] = 5;
            Huff lit, dist;
            if (lit.build(ll, 288) < 0 || dist.build(dl, 30) < 0) return false;
            if (!InflateBlock(br, lit, dist, out, 4u << 20)) return false;
        } else if (type == 2) {
            static const short kOrder[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
            int nlen = (int)br.bits(5) + 257;
            int ndist = (int)br.bits(5) + 1;
            int ncode = (int)br.bits(4) + 4;
            if (nlen > 286 || ndist > 30) return false;
            short clen[19] = {0};
            for (int i = 0; i < ncode; i++) clen[kOrder[i]] = (short)br.bits(3);
            Huff ch;
            if (ch.build(clen, 19) < 0) return false;
            short lens[320] = {0};
            int i = 0;
            while (i < nlen + ndist) {
                int sym = ch.decode(br);
                if (sym < 0) return false;
                if (sym < 16) {
                    lens[i++] = (short)sym;
                } else {
                    int len = 0, rep = 0;
                    if (sym == 16) {
                        if (i == 0) return false;
                        len = lens[i - 1];
                        rep = 3 + (int)br.bits(2);
                    } else if (sym == 17) {
                        rep = 3 + (int)br.bits(3);
                    } else {
                        rep = 11 + (int)br.bits(7);
                    }
                    if (i + rep > nlen + ndist) return false;
                    while (rep--) lens[i++] = (short)len;
                }
            }
            Huff lit, dist;
            if (lit.build(lens, nlen) < 0) return false;
            if (dist.build(lens + nlen, ndist) < 0) return false;
            if (!InflateBlock(br, lit, dist, out, 4u << 20)) return false;
        } else {
            return false;
        }
        if (last) break;
    }
    return !out.empty();
}
