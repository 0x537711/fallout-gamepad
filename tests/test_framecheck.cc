/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* harness::frame_check, the composited-vs-raw comparison (T1.6 §3.3). */

#include "doctest.h"

#include "harness/framecheck.h"

#if FGP_TEST_SDL2
#include <SDL.h>
#endif

#include <algorithm>
#include <cstdint>
#include <vector>

namespace h = fgp::harness;

namespace {

struct Img {
    int w = 0, h = 0;
    std::vector<uint8_t> px;
    Img(int w_, int h_) : w(w_), h(h_), px(size_t(w_) * h_ * 4, 0) {}
    uint8_t *at(int x, int y) { return &px[(size_t(y) * w + x) * 4]; }
};

/* A raw frame with no two horizontal or vertical neighbours alike, so a sampling slip shows. */
Img raw_frame(int w, int h) {
    Img r(w, h);
    uint32_t s = 12345;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            s = s * 1103515245u + 12345u;
            uint8_t *p = r.at(x, y);
            p[0] = uint8_t(s >> 16);
            p[1] = uint8_t(x * 8 + y);
            p[2] = uint8_t((x + y) & 1 ? 200 : 40);
            p[3] = 255;
        }
    return r;
}

/* Nearest scale of `raw` into `vp` of a black w x h output (the comparator's own sampling). */
Img composite(const Img &raw, int w, int h, fgp_rect vp) {
    Img o(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            uint8_t *p = o.at(x, y);
            p[3] = 255;
            if (x < vp.x || y < vp.y || x >= vp.x + vp.w || y >= vp.y + vp.h)
                continue;
            const int rx = int((x + 0.5 - vp.x) * raw.w / vp.w);
            const int ry = int((y + 0.5 - vp.y) * raw.h / vp.h);
            const uint8_t *s = &raw.px[(size_t(ry) * raw.w + rx) * 4];
            p[0] = s[0];
            p[1] = s[1];
            p[2] = s[2];
            p[3] = 17; /* readback alpha is backend-defined: never compared */
        }
    return o;
}

h::FrameCheckIn input(const Img &raw, const Img &out, fgp_rect vp) {
    h::FrameCheckIn in;
    in.raw = raw.px.data();
    in.raw_w = raw.w;
    in.raw_h = raw.h;
    in.out = out.px.data();
    in.out_w = out.w;
    in.out_h = out.h;
    in.vp_out = vp;
    return in;
}

} // namespace

TEST_CASE("frame check: identical scaled images at x1, x2 and a letterbox have 0 mismatches") {
    const Img raw = raw_frame(64, 36);
    struct Case {
        int w, h;
        fgp_rect vp;
    } cases[] = {
        {64, 36, {0, 0, 64, 36}},    /* 1:1 */
        {128, 72, {0, 0, 128, 72}},  /* x2 */
        {64, 48, {0, 6, 64, 36}},    /* letterbox top and bottom */
        {160, 72, {16, 0, 128, 72}}, /* x2 with side bars */
    };
    for (const Case &c : cases) {
        CAPTURE(c.w);
        CAPTURE(c.h);
        const Img out = composite(raw, c.w, c.h, c.vp);
        const h::FrameCheckOut r = h::frame_check(input(raw, out, c.vp));
        CHECK(r.mismatches == 0);
        CHECK(r.checked == uint64_t(c.w) * c.h); /* margins are checked too (black) */
        CHECK(r.excluded == 0);
        CHECK(r.integer_scale);
        CHECK(r.first.empty());
    }
}

TEST_CASE("frame check: one changed pixel outside every rect is 1 mismatch at its coordinate") {
    const Img raw = raw_frame(64, 36);
    const fgp_rect vp = {0, 0, 128, 72};
    Img out = composite(raw, 128, 72, vp);
    out.at(77, 41)[1] ^= 0x10;
    h::FrameCheckIn in = input(raw, out, vp);
    in.excluded = {{10, 10, 20, 8}};
    h::FrameCheckOut r = h::frame_check(in);
    CHECK(r.mismatches == 1);
    REQUIRE(r.first.size() == 1);
    CHECK(r.first[0].ox == 77);
    CHECK(r.first[0].oy == 41);
    CHECK(r.first[0].rx == 38);
    CHECK(r.first[0].ry == 20);
    CHECK(r.first[0].out[1] == uint8_t(raw_frame(64, 36).at(38, 20)[1] ^ 0x10));
    CHECK(r.excluded == uint64_t(20 + 4) * (8 + 4)); /* grown by kFrameCheckMarginPx = 2 */

    SUBCASE("the same pixel inside an excluded rect is not compared") {
        in.excluded = {{70, 40, 10, 4}};
        r = h::frame_check(in);
        CHECK(r.mismatches == 0);
    }
    SUBCASE("... nor inside its margin ring") {
        in.excluded = {{79, 43, 5, 5}}; /* 2 px right and below the pixel */
        r = h::frame_check(in);
        CHECK(r.mismatches == 0);
        in.margin_px = 1; /* the ring is too thin now */
        r = h::frame_check(in);
        CHECK(r.mismatches == 1);
    }
    SUBCASE("only the first kFirstMismatches are listed") {
        for (int x = 0; x < 50; ++x)
            out.at(x, 60)[0] ^= 1;
        r = h::frame_check(in);
        CHECK(r.mismatches == 51);
        CHECK(r.first.size() == size_t(h::kFirstMismatches));
    }
}

TEST_CASE("frame check: a non-black letterbox pixel fails with margins=black, not with skip") {
    const Img raw = raw_frame(64, 36);
    const fgp_rect vp = {0, 6, 64, 36};
    Img out = composite(raw, 64, 48, vp);
    out.at(5, 2)[2] = 1;
    h::FrameCheckIn in = input(raw, out, vp);
    h::FrameCheckOut r = h::frame_check(in);
    CHECK(r.mismatches == 1);
    REQUIRE(r.first.size() == 1);
    CHECK(r.first[0].rx == -1);
    CHECK(r.first[0].ry == -1);
    in.check_margins = false;
    r = h::frame_check(in);
    CHECK(r.mismatches == 0);
    CHECK(r.checked == 64u * 36u);
}

TEST_CASE("frame check: a fractional scale accepts the neighbouring source pixel") {
    const Img raw = raw_frame(64, 48);
    const fgp_rect vp = {0, 0, 80, 60}; /* x1.25 */
    /* a copy that rounds the other way at every boundary: still equal */
    Img out(80, 60);
    for (int y = 0; y < 60; ++y)
        for (int x = 0; x < 80; ++x) {
            const int rx = std::min(63, (x * 64 + 79) / 80), ry = std::min(47, (y * 48 + 59) / 60);
            const uint8_t *s = &raw.px[(size_t(ry) * 64 + rx) * 4];
            std::copy(s, s + 4, out.at(x, y));
        }
    h::FrameCheckOut r = h::frame_check(input(raw, out, vp));
    CHECK_FALSE(r.integer_scale);
    CHECK(r.mismatches == 0);
    /* a colour no source pixel has (blue is 40 or 200 in raw) is still a mismatch */
    out.at(40, 30)[2] = 3;
    r = h::frame_check(input(raw, out, vp));
    CHECK(r.mismatches == 1);

#if FGP_TEST_SDL2
    SUBCASE("against an SDL software-renderer scaled copy") {
        SDL_Surface *src = SDL_CreateRGBSurfaceWithFormatFrom(
            const_cast<uint8_t *>(raw.px.data()), 64, 48, 32, 64 * 4, SDL_PIXELFORMAT_RGBA32);
        SDL_Surface *dst = SDL_CreateRGBSurfaceWithFormat(0, 80, 60, 32, SDL_PIXELFORMAT_RGBA32);
        REQUIRE(src);
        REQUIRE(dst);
        SDL_Renderer *rr = SDL_CreateSoftwareRenderer(dst);
        REQUIRE(rr);
        SDL_Texture *t = SDL_CreateTextureFromSurface(rr, src);
        REQUIRE(t);
        SDL_SetRenderDrawColor(rr, 0, 0, 0, 255);
        SDL_RenderClear(rr);
        SDL_RenderCopy(rr, t, nullptr, nullptr);
        Img sdl(80, 60);
        REQUIRE(SDL_RenderReadPixels(rr, nullptr, SDL_PIXELFORMAT_RGBA32, sdl.px.data(), 80 * 4) ==
                0);
        SDL_DestroyTexture(t);
        SDL_DestroyRenderer(rr);
        SDL_FreeSurface(dst);
        SDL_FreeSurface(src);
        r = h::frame_check(input(raw, sdl, vp));
        CHECK_FALSE(r.integer_scale);
        CHECK(r.mismatches == 0);
    }
#endif
}
