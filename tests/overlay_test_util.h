/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Shared helpers for the overlay tests: a minimal host, golden file access and a tiny PNG
 * codec (writer: stored deflate; reader: overlay/png.h). Set
 * FGP_UPDATE_GOLDEN=1 to rewrite goldens instead of comparing. */
#ifndef FGP_TESTS_OVERLAY_TEST_UTIL_H
#define FGP_TESTS_OVERLAY_TEST_UTIL_H

#include "core/ctx_internal.h"
#include "doctest.h"
#include "overlay/drawlist.h"
#include "overlay/png.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace ovtest {

inline void h_get_state(void *, fgp_host_state *out) {
    out->screen_w = 640;
    out->screen_h = 480;
}
inline int32_t h_resolve(void *, const char *) {
    return -1;
}
inline void h_inject_key(void *, int32_t, int32_t) {}
inline int h_perform(void *, const fgp_command *) {
    return 0;
}
inline void h_log(void *, int, const char *) {}

/* A context running only the overlay module. */
inline fgp::Ctx *make_ctx() {
    static const fgp::Module *const mods[] = {&fgp_module_overlay, nullptr};
    fgp_host h;
    fgp_host_defaults(&h);
    h.get_state = h_get_state;
    h.resolve_key = h_resolve;
    h.resolve_action = h_resolve;
    h.inject_key = h_inject_key;
    h.perform = h_perform;
    h.log = h_log;
    fgp_init in;
    fgp_init_defaults(&in);
    in.profile = "fo2";
    return fgp::create_with_modules(&h, &in, mods);
}

inline bool update_golden() {
    const char *e = std::getenv("FGP_UPDATE_GOLDEN");
    return e && *e == '1';
}

inline std::string golden_path(const char *name) {
    return std::string(FGP_GOLDEN_DIR) + "/" + name;
}

inline bool read_file(const std::string &path, std::vector<uint8_t> &out) {
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f)
        return false;
    out.clear();
    uint8_t buf[65536];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0)
        out.insert(out.end(), buf, buf + n);
    std::fclose(f);
    return true;
}

inline bool write_file(const std::string &path, const void *data, size_t n) {
    FILE *f = std::fopen(path.c_str(), "wb");
    if (!f)
        return false;
    bool ok = std::fwrite(data, 1, n, f) == n;
    std::fclose(f);
    return ok;
}

/* Compare text with tests/golden/<name>; rewrite it when FGP_UPDATE_GOLDEN=1. */
inline void check_text_golden(const char *name, const std::string &text) {
    std::string path = golden_path(name);
    if (update_golden())
        REQUIRE(write_file(path, text.data(), text.size()));
    std::vector<uint8_t> g;
    REQUIRE_MESSAGE(read_file(path, g), "missing golden " << path);
    CHECK(std::string(g.begin(), g.end()) == text);
}

/* ---- PNG ---- */

inline uint32_t crc32(const uint8_t *p, size_t n, uint32_t crc = 0) {
    static uint32_t table[256];
    static bool init = false;
    if (!init) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k)
                c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        init = true;
    }
    crc = ~crc;
    for (size_t i = 0; i < n; ++i)
        crc = table[(crc ^ p[i]) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

inline void put32(std::vector<uint8_t> &v, uint32_t x) {
    v.push_back(uint8_t(x >> 24));
    v.push_back(uint8_t(x >> 16));
    v.push_back(uint8_t(x >> 8));
    v.push_back(uint8_t(x));
}

inline void put_chunk(std::vector<uint8_t> &png, const char *type, const std::vector<uint8_t> &d) {
    put32(png, uint32_t(d.size()));
    std::vector<uint8_t> td(type, type + 4);
    td.insert(td.end(), d.begin(), d.end());
    png.insert(png.end(), td.begin(), td.end());
    put32(png, crc32(td.data(), td.size()));
}

/* How encode_png_lines writes a file: colour type and bit depth as in the PNG spec, PLTE and
 * tRNS chunk bodies (empty = no chunk), the interlace byte, and filters (false: every row
 * filter 0; true: row y uses filter y % 5, so every filter type is exercised). */
struct PngSpec {
    int ctype = 6, depth = 8;
    std::vector<uint8_t> plte, trns;
    int interlace = 0;
    bool filters = false;
};

inline std::vector<uint8_t> zlib_store(const std::vector<uint8_t> &raw) {
    std::vector<uint8_t> z = {0x78, 0x01};
    size_t pos = 0;
    do {
        size_t n = raw.size() - pos > 65535 ? 65535 : raw.size() - pos;
        bool last = pos + n == raw.size();
        z.push_back(last ? 1 : 0);
        z.push_back(uint8_t(n));
        z.push_back(uint8_t(n >> 8));
        z.push_back(uint8_t(~n));
        z.push_back(uint8_t(~n >> 8));
        z.insert(z.end(), raw.begin() + pos, raw.begin() + pos + n);
        pos += n;
    } while (pos < raw.size());
    uint32_t a = 1, b = 0;
    for (uint8_t c : raw) {
        a = (a + c) % 65521;
        b = (b + a) % 65521;
    }
    put32(z, (b << 16) | a);
    return z;
}

/* `lines`: h packed scanlines of (w * bits per pixel + 7) / 8 bytes each, unfiltered. */
inline std::vector<uint8_t> encode_png_lines(const std::vector<uint8_t> &lines, int w, int h,
                                             const PngSpec &spec) {
    static const int kChannels[7] = {1, 0, 3, 1, 2, 0, 4};
    const int bits = kChannels[spec.ctype] * spec.depth;
    const size_t stride = (size_t(w) * size_t(bits) + 7) / 8;
    const size_t bpp = size_t(bits >= 8 ? bits / 8 : 1);
    std::vector<uint8_t> raw;
    for (int y = 0; y < h; ++y) {
        const uint8_t *cur = lines.data() + size_t(y) * stride;
        const uint8_t *up = y ? cur - stride : nullptr;
        const int ft = spec.filters ? y % 5 : 0;
        raw.push_back(uint8_t(ft));
        for (size_t i = 0; i < stride; ++i) {
            const int a = i >= bpp ? cur[i - bpp] : 0, b = up ? up[i] : 0,
                      c = (up && i >= bpp) ? up[i - bpp] : 0;
            int pr = 0;
            if (ft == 1)
                pr = a;
            else if (ft == 2)
                pr = b;
            else if (ft == 3)
                pr = (a + b) / 2;
            else if (ft == 4) {
                const int pa = std::abs(b - c), pb = std::abs(a - c), pc = std::abs(a + b - 2 * c);
                pr = (pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c);
            }
            raw.push_back(uint8_t(cur[i] - pr));
        }
    }
    std::vector<uint8_t> png = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    std::vector<uint8_t> ihdr;
    put32(ihdr, uint32_t(w));
    put32(ihdr, uint32_t(h));
    ihdr.insert(ihdr.end(),
                {uint8_t(spec.depth), uint8_t(spec.ctype), 0, 0, uint8_t(spec.interlace)});
    put_chunk(png, "IHDR", ihdr);
    if (!spec.plte.empty())
        put_chunk(png, "PLTE", spec.plte);
    if (!spec.trns.empty())
        put_chunk(png, "tRNS", spec.trns);
    put_chunk(png, "IDAT", zlib_store(raw));
    put_chunk(png, "IEND", {});
    return png;
}

inline std::vector<uint8_t> encode_png(const uint8_t *rgba, int w, int h) {
    return encode_png_lines(std::vector<uint8_t>(rgba, rgba + size_t(w) * h * 4), w, h, PngSpec());
}

/* ---- decode: the library's own reader (overlay/png.h) ---- */
inline bool decode_png(const std::vector<uint8_t> &png, std::vector<uint8_t> &rgba, int *w,
                       int *h) {
    return fgp::overlay::decode_png(png.data(), png.size(), rgba, w, h);
}

/* Compare rgba against tests/golden/<name> (PNG): every channel within `tol`, and at most
 * `max_bad` pixels outside it. Rewrites the golden when FGP_UPDATE_GOLDEN=1. */
inline void check_png_golden(const char *name, const uint8_t *rgba, int w, int h, int tol = 2,
                             int max_bad = 0) {
    std::string path = golden_path(name);
    if (update_golden()) {
        std::vector<uint8_t> png = encode_png(rgba, w, h);
        REQUIRE(write_file(path, png.data(), png.size()));
    }
    std::vector<uint8_t> file, g;
    int gw = 0, gh = 0;
    REQUIRE_MESSAGE(read_file(path, file), "missing golden " << path);
    REQUIRE_MESSAGE(decode_png(file, g, &gw, &gh), "cannot decode golden " << path);
    REQUIRE(gw == w);
    REQUIRE(gh == h);
    int bad = 0;
    for (size_t i = 0; i < size_t(w) * h; ++i)
        for (int c = 0; c < 4; ++c)
            if (std::abs(int(rgba[i * 4 + c]) - int(g[i * 4 + c])) > tol) {
                ++bad;
                break;
            }
    CHECK_MESSAGE(bad <= max_bad, bad << " pixels differ from " << name);
}

} // namespace ovtest

#endif
