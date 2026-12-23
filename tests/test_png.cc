/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* overlay::decode_png: every non-interlaced 8-bit-or-less colour type to RGBA8 (T1.6 §3.2). The
 * fixtures are written by ovtest::encode_png_lines with every filter type, at an odd width so
 * the low bit depths end rows on a partial byte. */

#include "doctest.h"

#include "overlay_test_util.h"

#include <cstdint>
#include <vector>

namespace {

constexpr int kW = 7, kH = 5;

/* Pack `idx` (one value per pixel, < 2^depth) into scanlines of `depth`-bit samples. */
std::vector<uint8_t> pack(const std::vector<int> &idx, int depth) {
    const size_t stride = (size_t(kW) * size_t(depth) + 7) / 8;
    std::vector<uint8_t> out(stride * kH, 0);
    for (int y = 0; y < kH; ++y)
        for (int x = 0; x < kW; ++x) {
            const size_t bit = size_t(x) * size_t(depth);
            out[size_t(y) * stride + bit / 8] |=
                uint8_t(idx[size_t(y) * kW + x] << (8 - depth - int(bit % 8)));
        }
    return out;
}

std::vector<uint8_t> decode(const std::vector<uint8_t> &png, int *w, int *h) {
    std::vector<uint8_t> rgba;
    REQUIRE(ovtest::decode_png(png, rgba, w, h));
    REQUIRE(*w == kW);
    REQUIRE(*h == kH);
    REQUIRE(rgba.size() == size_t(kW) * kH * 4);
    return rgba;
}

} // namespace

TEST_CASE("png: decodes grey, RGB, palette 1/2/4/8 bit and grey+alpha to RGBA") {
    int w = 0, h = 0;

    SUBCASE("RGBA 8 with every filter") {
        std::vector<uint8_t> rgba(size_t(kW) * kH * 4);
        for (size_t i = 0; i < rgba.size(); ++i)
            rgba[i] = uint8_t(i * 37 + 11);
        ovtest::PngSpec s;
        s.filters = true;
        CHECK(decode(ovtest::encode_png_lines(rgba, kW, kH, s), &w, &h) == rgba);
        /* the plain writer (filter 0) too */
        CHECK(decode(ovtest::encode_png(rgba.data(), kW, kH), &w, &h) == rgba);
    }

    SUBCASE("RGB 8") {
        std::vector<uint8_t> rgb(size_t(kW) * kH * 3), want;
        for (size_t i = 0; i < rgb.size(); ++i)
            rgb[i] = uint8_t(i * 53 + 7);
        for (size_t i = 0; i < size_t(kW) * kH; ++i)
            want.insert(want.end(), {rgb[i * 3], rgb[i * 3 + 1], rgb[i * 3 + 2], 255});
        ovtest::PngSpec s;
        s.ctype = 2;
        s.filters = true;
        CHECK(decode(ovtest::encode_png_lines(rgb, kW, kH, s), &w, &h) == want);

        /* tRNS colour key: the pixel equal to the key is transparent */
        s.trns = {0, rgb[3], 0, rgb[4], 0, rgb[5]};
        want[4 + 3] = 0;
        CHECK(decode(ovtest::encode_png_lines(rgb, kW, kH, s), &w, &h) == want);
    }

    SUBCASE("grey 1/2/4/8") {
        for (int depth : {1, 2, 4, 8}) {
            CAPTURE(depth);
            const int maxv = (1 << depth) - 1;
            std::vector<int> v(size_t(kW) * kH);
            std::vector<uint8_t> want;
            for (size_t i = 0; i < v.size(); ++i) {
                v[i] = int((i * 5 + 3) % size_t(maxv + 1));
                const uint8_t g = uint8_t(v[i] * 255 / maxv);
                want.insert(want.end(), {g, g, g, 255});
            }
            ovtest::PngSpec s;
            s.ctype = 0;
            s.depth = depth;
            s.filters = true;
            CHECK(decode(ovtest::encode_png_lines(pack(v, depth), kW, kH, s), &w, &h) == want);
        }
    }

    SUBCASE("grey + alpha 8") {
        std::vector<uint8_t> ga(size_t(kW) * kH * 2), want;
        for (size_t i = 0; i < ga.size(); ++i)
            ga[i] = uint8_t(i * 29 + 1);
        for (size_t i = 0; i < size_t(kW) * kH; ++i)
            want.insert(want.end(), {ga[i * 2], ga[i * 2], ga[i * 2], ga[i * 2 + 1]});
        ovtest::PngSpec s;
        s.ctype = 4;
        s.filters = true;
        CHECK(decode(ovtest::encode_png_lines(ga, kW, kH, s), &w, &h) == want);
    }

    SUBCASE("palette 1/2/4/8, with and without tRNS") {
        for (int depth : {1, 2, 4, 8}) {
            CAPTURE(depth);
            const int n = depth == 8 ? 200 : (1 << depth); /* 8 bit: a partial palette */
            std::vector<uint8_t> plte;
            for (int k = 0; k < n; ++k)
                plte.insert(plte.end(), {uint8_t(k * 7), uint8_t(255 - k), uint8_t(k * 3 + 1)});
            std::vector<int> v(size_t(kW) * kH);
            std::vector<uint8_t> want;
            for (size_t i = 0; i < v.size(); ++i) {
                v[i] = int((i * 11 + 2) % size_t(n));
                const uint8_t *c = &plte[size_t(v[i]) * 3];
                want.insert(want.end(), {c[0], c[1], c[2], 255});
            }
            ovtest::PngSpec s;
            s.ctype = 3;
            s.depth = depth;
            s.plte = plte;
            s.filters = true;
            CHECK(decode(ovtest::encode_png_lines(pack(v, depth), kW, kH, s), &w, &h) == want);

            /* tRNS shorter than the palette: listed entries get its alpha, the rest 255 */
            s.trns = {0, 128};
            for (size_t i = 0; i < v.size(); ++i)
                want[i * 4 + 3] = v[i] == 0 ? 0 : (v[i] == 1 ? 128 : 255);
            CHECK(decode(ovtest::encode_png_lines(pack(v, depth), kW, kH, s), &w, &h) == want);
        }
    }
}

TEST_CASE("png: refuses interlaced, 16-bit and broken palette files") {
    std::vector<uint8_t> rgba(size_t(kW) * kH * 4, 200), out;
    int w = 0, h = 0;
    ovtest::PngSpec s;
    REQUIRE(ovtest::decode_png(ovtest::encode_png_lines(rgba, kW, kH, s), out, &w, &h));

    SUBCASE("interlaced") {
        s.interlace = 1;
        CHECK_FALSE(ovtest::decode_png(ovtest::encode_png_lines(rgba, kW, kH, s), out, &w, &h));
    }
    SUBCASE("16-bit RGBA and grey") {
        s.depth = 16; /* rows of 8 bytes per pixel: the same buffer twice over */
        std::vector<uint8_t> wide(rgba.size() * 2, 7);
        CHECK_FALSE(ovtest::decode_png(ovtest::encode_png_lines(wide, kW, kH, s), out, &w, &h));
        s.ctype = 0;
        CHECK_FALSE(ovtest::decode_png(ovtest::encode_png_lines(wide, kW, kH, s), out, &w, &h));
    }
    SUBCASE("palette without PLTE, and an index past its end") {
        s.ctype = 3;
        std::vector<uint8_t> idx(size_t(kW) * kH, 3);
        CHECK_FALSE(ovtest::decode_png(ovtest::encode_png_lines(idx, kW, kH, s), out, &w, &h));
        s.plte = {1, 2, 3, 4, 5, 6}; /* two entries; index 3 is past the end */
        CHECK_FALSE(ovtest::decode_png(ovtest::encode_png_lines(idx, kW, kH, s), out, &w, &h));
        std::vector<uint8_t> ok(size_t(kW) * kH, 1);
        CHECK(ovtest::decode_png(ovtest::encode_png_lines(ok, kW, kH, s), out, &w, &h));
        CHECK(out[0] == 4);
    }
    SUBCASE("RGB at bit depth 4") {
        s.ctype = 2;
        s.depth = 4;
        CHECK_FALSE(ovtest::decode_png(ovtest::encode_png_lines(rgba, kW, kH, s), out, &w, &h));
    }
}
