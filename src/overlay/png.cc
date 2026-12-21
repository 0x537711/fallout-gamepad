/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "overlay/png.h"

#include <cstdlib>
#include <cstring>

namespace fgp {
namespace overlay {
namespace {

/* ---- inflate (RFC 1951) ---- */
struct Inflater {
    const uint8_t *in;
    size_t n, pos = 0;
    int bitbuf = 0, bitcnt = 0;
    std::vector<uint8_t> out;
    bool bad = false;

    int bits(int need) {
        long v = bitbuf;
        while (bitcnt < need) {
            if (pos >= n) {
                bad = true;
                return 0;
            }
            v |= long(in[pos++]) << bitcnt;
            bitcnt += 8;
        }
        bitbuf = int(v >> need);
        bitcnt -= need;
        return int(v & ((1L << need) - 1));
    }
    struct Huff {
        short count[16], symbol[320];
    };
    static void build(Huff &h, const short *len, int n) {
        std::memset(h.count, 0, sizeof h.count);
        for (int i = 0; i < n; ++i)
            ++h.count[len[i]];
        short offs[16];
        offs[1] = 0;
        for (int l = 1; l < 15; ++l)
            offs[l + 1] = short(offs[l] + h.count[l]);
        for (int i = 0; i < n; ++i)
            if (len[i])
                h.symbol[offs[len[i]]++] = short(i);
    }
    int decode(const Huff &h) {
        int code = 0, first = 0, index = 0;
        for (int l = 1; l <= 15; ++l) {
            code |= bits(1);
            int cnt = h.count[l];
            if (code - cnt < first)
                return h.symbol[index + (code - first)];
            index += cnt;
            first += cnt;
            first <<= 1;
            code <<= 1;
            if (bad)
                return -1;
        }
        bad = true;
        return -1;
    }
    void codes(const Huff &lit, const Huff &dist) {
        static const short lbase[] = {3,  4,  5,  6,   7,   8,   9,   10,  11, 13,
                                      15, 17, 19, 23,  27,  31,  35,  43,  51, 59,
                                      67, 83, 99, 115, 131, 163, 195, 227, 258};
        static const short lext[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                     2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
        static const short dbase[] = {
            1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
            193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
        static const short dext[] = {0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
                                     6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
        for (;;) {
            int s = decode(lit);
            if (bad || s < 0)
                return;
            if (s < 256)
                out.push_back(uint8_t(s));
            else if (s == 256)
                return;
            else {
                s -= 257;
                if (s >= 29) {
                    bad = true;
                    return;
                }
                int len = lbase[s] + bits(lext[s]);
                int ds = decode(dist);
                if (ds < 0 || ds >= 30) {
                    bad = true;
                    return;
                }
                size_t d = size_t(dbase[ds] + bits(dext[ds]));
                if (d > out.size()) {
                    bad = true;
                    return;
                }
                for (int i = 0; i < len; ++i)
                    out.push_back(out[out.size() - d]);
            }
        }
    }
    bool run() {
        int last;
        do {
            last = bits(1);
            int type = bits(2);
            if (type == 0) {
                bitbuf = 0;
                bitcnt = 0;
                if (pos + 4 > n)
                    return false;
                size_t len = in[pos] | (in[pos + 1] << 8);
                pos += 4;
                if (pos + len > n)
                    return false;
                out.insert(out.end(), in + pos, in + pos + len);
                pos += len;
            } else if (type == 1) {
                short l[288];
                int i = 0;
                for (; i < 144; ++i)
                    l[i] = 8;
                for (; i < 256; ++i)
                    l[i] = 9;
                for (; i < 280; ++i)
                    l[i] = 7;
                for (; i < 288; ++i)
                    l[i] = 8;
                Huff lit, dist;
                build(lit, l, 288);
                short d[30];
                for (i = 0; i < 30; ++i)
                    d[i] = 5;
                build(dist, d, 30);
                codes(lit, dist);
            } else if (type == 2) {
                static const short order[19] = {16, 17, 18, 0, 8,  7, 9,  6, 10, 5,
                                                11, 4,  12, 3, 13, 2, 14, 1, 15};
                int nlen = bits(5) + 257, ndist = bits(5) + 1, ncode = bits(4) + 4;
                short lengths[320];
                std::memset(lengths, 0, sizeof lengths);
                for (int i = 0; i < ncode; ++i)
                    lengths[order[i]] = short(bits(3));
                Huff lencode;
                build(lencode, lengths, 19);
                short ll[320];
                std::memset(ll, 0, sizeof ll);
                int idx = 0;
                while (idx < nlen + ndist && !bad) {
                    int sym = decode(lencode);
                    if (sym < 0)
                        return false;
                    if (sym < 16)
                        ll[idx++] = short(sym);
                    else {
                        int rep, val = 0;
                        if (sym == 16) {
                            if (idx == 0)
                                return false;
                            val = ll[idx - 1];
                            rep = 3 + bits(2);
                        } else if (sym == 17)
                            rep = 3 + bits(3);
                        else
                            rep = 11 + bits(7);
                        if (idx + rep > nlen + ndist)
                            return false;
                        while (rep--)
                            ll[idx++] = short(val);
                    }
                }
                Huff lit, dist;
                build(lit, ll, nlen);
                build(dist, ll + nlen, ndist);
                codes(lit, dist);
            } else
                return false;
            if (bad)
                return false;
        } while (!last);
        return true;
    }
};

} // namespace

bool decode_png(const uint8_t *data, size_t size, std::vector<uint8_t> &rgba, int *w, int *h) {
    const std::vector<uint8_t> png(data, data + size);
    if (png.size() < 33 || std::memcmp(png.data(), "\x89PNG\r\n\x1a\n", 8) != 0)
        return false;
    std::vector<uint8_t> idat;
    size_t p = 8;
    *w = *h = 0;
    while (p + 12 <= png.size()) {
        uint32_t len =
            (uint32_t(png[p]) << 24) | (png[p + 1] << 16) | (png[p + 2] << 8) | png[p + 3];
        const uint8_t *t = &png[p + 4], *d = t + 4;
        if (p + 12 + len > png.size())
            return false;
        if (!std::memcmp(t, "IHDR", 4)) {
            *w = int((uint32_t(d[0]) << 24) | (d[1] << 16) | (d[2] << 8) | d[3]);
            *h = int((uint32_t(d[4]) << 24) | (d[5] << 16) | (d[6] << 8) | d[7]);
            if (d[8] != 8 || d[9] != 6 || d[12] != 0)
                return false;
        } else if (!std::memcmp(t, "IDAT", 4))
            idat.insert(idat.end(), d, d + len);
        p += 12 + len;
    }
    if (idat.size() < 6 || *w <= 0 || *h <= 0)
        return false;
    Inflater inf;
    inf.in = idat.data() + 2;
    inf.n = idat.size() - 2;
    if (!inf.run())
        return false;
    size_t stride = size_t(*w) * 4;
    if (inf.out.size() != (stride + 1) * size_t(*h))
        return false;
    rgba.assign(stride * size_t(*h), 0);
    for (int y = 0; y < *h; ++y) {
        const uint8_t *src = &inf.out[size_t(y) * (stride + 1)];
        uint8_t ft = src[0];
        ++src;
        uint8_t *dst = &rgba[size_t(y) * stride];
        const uint8_t *up = y ? dst - stride : nullptr;
        for (size_t i = 0; i < stride; ++i) {
            int a = i >= 4 ? dst[i - 4] : 0, b = up ? up[i] : 0, c = (up && i >= 4) ? up[i - 4] : 0;
            int pr = 0;
            switch (ft) {
            case 0:
                pr = 0;
                break;
            case 1:
                pr = a;
                break;
            case 2:
                pr = b;
                break;
            case 3:
                pr = (a + b) / 2;
                break;
            case 4: {
                int pa = std::abs(b - c), pb = std::abs(a - c), pc = std::abs(a + b - 2 * c);
                pr = (pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c);
                break;
            }
            default:
                return false;
            }
            dst[i] = uint8_t(src[i] + pr);
        }
    }
    return true;
}

} // namespace overlay
} // namespace fgp
