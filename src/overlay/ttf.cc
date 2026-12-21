/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Crisp overlay text. See ttf.h. */

#include "overlay/ttf.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

/* The vendored rasteriser, compiled into this file only. */
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

/* Embedded by CMakeLists.txt (fgp_embed_files) from third_party/gofont/. */
extern const unsigned char fgp_embed_Go_Regular_ttf[];
extern const unsigned long fgp_embed_Go_Regular_ttf_len;
extern const unsigned char fgp_embed_Go_Mono_ttf[];
extern const unsigned long fgp_embed_Go_Mono_ttf_len;

namespace fgp {
namespace overlay {
namespace ttf {
namespace {

struct Font {
    bool ok = false;
    stbtt_fontinfo info;
    int ascent = 0, descent = 0, line_gap = 0; /* font units */
    int fallback = 0;                          /* glyph of '?' */
};

Font load(const unsigned char *data, unsigned long len) {
    Font f;
    std::memset(&f.info, 0, sizeof f.info);
    if (len < 12 || stbtt_GetFontOffsetForIndex(data, 0) != 0)
        return f;
    if (!stbtt_InitFont(&f.info, data, 0))
        return f;
    stbtt_GetFontVMetrics(&f.info, &f.ascent, &f.descent, &f.line_gap);
    f.fallback = stbtt_FindGlyphIndex(&f.info, '?');
    f.ok = f.ascent > 0;
    return f;
}

const Font &font(Face face) {
    static const Font sans = load(fgp_embed_Go_Regular_ttf, fgp_embed_Go_Regular_ttf_len);
    static const Font mono = load(fgp_embed_Go_Mono_ttf, fgp_embed_Go_Mono_ttf_len);
    return face == kMono ? mono : sans;
}

/* Windows-1252 0x80..0x9F; 0 = unassigned. */
const uint16_t kCp1252[32] = {0x20AC, 0,      0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
                              0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0,      0x017D, 0,
                              0,      0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
                              0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0,      0x017E, 0x0178};

/* Glyph of one text byte; -1 for bytes that draw nothing (control bytes). */
int glyph_of(const Font &f, unsigned char c) {
    int cp = c;
    if (c < 0x20 || c == 0x7F)
        return -1;
    if (c >= 0x80 && c < 0xA0)
        cp = kCp1252[c - 0x80];
    const int g = cp ? stbtt_FindGlyphIndex(&f.info, cp) : 0;
    return g ? g : f.fallback;
}

/* Calls fn(glyph, pen_x) for every drawn byte of text, pen_x in px from the line start; returns
 * the final pen position. */
template <typename Fn> float layout(const Font &f, float scale, const std::string &text, Fn fn) {
    float x = 0.0f;
    int prev = -1;
    for (unsigned char c : text) {
        const int g = glyph_of(f, c);
        if (g < 0)
            continue;
        if (prev >= 0)
            x += scale * static_cast<float>(stbtt_GetGlyphKernAdvance(&f.info, prev, g));
        fn(g, x);
        int adv = 0, lsb = 0;
        stbtt_GetGlyphHMetrics(&f.info, g, &adv, &lsb);
        x += scale * static_cast<float>(adv);
        prev = g;
    }
    return x;
}

} // namespace

bool available(Face f) {
    return font(f).ok;
}

Metrics metrics(Face face, float px) {
    Metrics m;
    const Font &f = font(face);
    if (!f.ok || px <= 0.0f)
        return m;
    const float scale = stbtt_ScaleForMappingEmToPixels(&f.info, px);
    m.ascent = static_cast<int>(std::ceil(scale * static_cast<float>(f.ascent)));
    m.descent = static_cast<int>(std::ceil(scale * static_cast<float>(-f.descent)));
    return m;
}

int measure(Face face, float px, const std::string &text) {
    const Font &f = font(face);
    if (!f.ok || px <= 0.0f)
        return 0;
    const float scale = stbtt_ScaleForMappingEmToPixels(&f.info, px);
    return static_cast<int>(std::ceil(layout(f, scale, text, [](int, float) {})));
}

bool render(Face face, float px, const std::string &text, uint32_t rgba, std::vector<uint8_t> *out,
            int *w, int *h) {
    const Font &f = font(face);
    if (!f.ok || px <= 0.0f || text.empty())
        return false;
    const float scale = stbtt_ScaleForMappingEmToPixels(&f.info, px);
    const Metrics m = metrics(face, px);
    const int iw = measure(face, px, text) + 2;
    const int ih = m.ascent + m.descent;
    if (iw <= 2 || ih <= 0)
        return false;
    std::vector<uint8_t> cov(static_cast<size_t>(iw) * static_cast<size_t>(ih), 0);
    std::vector<uint8_t> gbuf;
    layout(f, scale, text, [&](int g, float pen) {
        const float x = 1.0f + pen;
        const float fx = std::floor(x);
        const float shift = x - fx;
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        stbtt_GetGlyphBitmapBoxSubpixel(&f.info, g, scale, scale, shift, 0.0f, &x0, &y0, &x1, &y1);
        const int gw = x1 - x0, gh = y1 - y0;
        if (gw <= 0 || gh <= 0)
            return;
        gbuf.assign(static_cast<size_t>(gw) * static_cast<size_t>(gh), 0);
        stbtt_MakeGlyphBitmapSubpixel(&f.info, gbuf.data(), gw, gh, gw, scale, scale, shift, 0.0f,
                                      g);
        const int ox = static_cast<int>(fx) + x0, oy = m.ascent + y0;
        for (int yy = 0; yy < gh; ++yy) {
            const int ty = oy + yy;
            if (ty < 0 || ty >= ih)
                continue;
            for (int xx = 0; xx < gw; ++xx) {
                const int tx = ox + xx;
                if (tx < 0 || tx >= iw)
                    continue;
                uint8_t &d = cov[static_cast<size_t>(ty) * static_cast<size_t>(iw) +
                                 static_cast<size_t>(tx)];
                d = static_cast<uint8_t>(
                    std::min(255, d + gbuf[static_cast<size_t>(yy) * static_cast<size_t>(gw) +
                                           static_cast<size_t>(xx)]));
            }
        }
    });
    const uint8_t r = static_cast<uint8_t>(rgba >> 24), gg = static_cast<uint8_t>(rgba >> 16),
                  b = static_cast<uint8_t>(rgba >> 8), a = static_cast<uint8_t>(rgba);
    out->resize(cov.size() * 4);
    for (size_t i = 0; i < cov.size(); ++i) {
        uint8_t *p = out->data() + i * 4;
        p[0] = r;
        p[1] = gg;
        p[2] = b;
        p[3] = static_cast<uint8_t>((cov[i] * a + 127) / 255);
    }
    *w = iw;
    *h = ih;
    return true;
}

} // namespace ttf
} // namespace overlay
} // namespace fgp
