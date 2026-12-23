/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifdef FGP_TEST_SDL2

#include "overlay_test_util.h"

#include "fallout_gamepad/fallout_gamepad_sdl2.h"

#include <SDL.h>

#include <cstring>

using namespace fgp::overlay;

namespace {

struct Off {
    SDL_Surface *surf = nullptr;
    SDL_Renderer *r = nullptr;
    Off(int w, int h) {
        surf = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_RGBA32);
        if (surf)
            r = SDL_CreateSoftwareRenderer(surf);
    }
    ~Off() {
        if (r)
            SDL_DestroyRenderer(r);
        if (surf)
            SDL_FreeSurface(surf);
    }
    void clear(uint8_t cr, uint8_t cg, uint8_t cb) {
        SDL_SetRenderDrawColor(r, cr, cg, cb, 255);
        SDL_RenderClear(r);
    }
    std::vector<uint8_t> pixels() {
        std::vector<uint8_t> px(size_t(surf->w) * surf->h * 4);
        /* a read with a logical size set covers only the viewport; read the whole output */
        int lw = 0, lh = 0;
        SDL_RenderGetLogicalSize(r, &lw, &lh);
        SDL_RenderSetLogicalSize(r, 0, 0);
        SDL_RenderReadPixels(r, nullptr, SDL_PIXELFORMAT_RGBA32, px.data(), surf->w * 4);
        SDL_RenderSetLogicalSize(r, lw, lh);
        return px;
    }
    bool pixel_is(const std::vector<uint8_t> &px, int x, int y, uint8_t R, uint8_t G, uint8_t B) {
        const uint8_t *p = &px[(size_t(y) * surf->w + x) * 4];
        return p[0] == R && p[1] == G && p[2] == B;
    }
};

} // namespace

TEST_CASE("sdl2 render: pixel golden at 640x480 with logical size 320x240") {
    Off o(640, 480);
    REQUIRE(o.r);
    SDL_RenderSetLogicalSize(o.r, 320, 240);
    o.clear(40, 60, 50);

    fgp::Ctx *ctx = ovtest::make_ctx();
    REQUIRE(ctx);
    OverlayState *st = state(*ctx);
    DrawList &dl = st->list;

    dl.rect_fill(FGP_SPACE_LOGICAL, {20, 20, 80, 30}, 0x203040C0); /* translucent panel */
    st->frame.emit(dl, {20, 20, 80, 30}, 0);
    dl.text(FGP_SPACE_LOGICAL, 24, 28, "Focus gjpqy 0123", 0xE0E0E0FF);
    dl.text(FGP_SPACE_LOGICAL, 24, 60, "TWICE", 0x80FF80FF, 2);
    dl.line(FGP_SPACE_LOGICAL, 130, 20, 200, 60, 0xFFB000FF, 2);
    fgp_point pts[4] = {{130, 80}, {150, 70}, {170, 90}, {200, 75}};
    dl.polyline(FGP_SPACE_LOGICAL, pts, 4, 0x80C0FFFF, 1);
    dl.hex_outline(FGP_SPACE_LOGICAL, {210, 20, 32, 16}, 0xFFFFFFFF, 1);
    dl.arc(FGP_SPACE_LOGICAL, {250, 20, 40, 40}, 0, 270000, 0xFFB000FF, 3);
    dl.clip_push(FGP_SPACE_LOGICAL, {20, 120, 40, 20});
    dl.rect_fill(FGP_SPACE_LOGICAL, {10, 110, 100, 100}, 0xFF0000FF); /* only 40x20 shows */
    dl.clip_pop();
    uint8_t img[4 * 4 * 4];
    for (int i = 0; i < 16; ++i) {
        img[i * 4 + 0] = uint8_t((i % 4) * 80);
        img[i * 4 + 1] = uint8_t((i / 4) * 80);
        img[i * 4 + 2] = 128;
        img[i * 4 + 3] = 255;
    }
    dl.set_image(9, 4, 4, img);
    dl.image(FGP_SPACE_LOGICAL, 9, {0, 0, 4, 4}, {80, 120, 16, 16});
    dl.rect_fill(FGP_SPACE_OUTPUT, {600, 440, 30, 30}, 0xFFFFFFFF);
    dl.publish(ctx->draw_list);

    REQUIRE(fgp_sdl2_render_overlay(ctx, o.r) == FGP_OK);
    auto px = o.pixels();
    ovtest::check_png_golden("overlay_320x240_in_640x480.png", px.data(), 640, 480);

    /* the renderer's logical size is restored */
    int lw = 0, lh = 0;
    SDL_RenderGetLogicalSize(o.r, &lw, &lh);
    CHECK(lw == 320);
    CHECK(lh == 240);

    /* a second render after a generation-identical re-publish still works (texture cache) */
    o.clear(40, 60, 50);
    REQUIRE(fgp_sdl2_render_overlay(ctx, o.r) == FGP_OK);
    CHECK(o.pixels() == px);

    fgp_sdl2_shutdown(ctx);
    fgp_destroy(ctx);
}

TEST_CASE("sdl2 render: hex outline is Fallout's pointy-top hexagon") {
    Off o(64, 32);
    REQUIRE(o.r);
    o.clear(0, 0, 0);
    fgp::Ctx *ctx = ovtest::make_ctx();
    REQUIRE(ctx);
    OverlayState *st = state(*ctx);
    st->list.hex_outline(FGP_SPACE_OUTPUT, {0, 0, 32, 16}, 0xFFFFFFFF, 1);
    st->list.publish(ctx->draw_list);
    REQUIRE(fgp_sdl2_render_overlay(ctx, o.r) == FGP_OK);
    auto px = o.pixels();
    const int on[][2] = {{16, 0}, {31, 4}, {31, 12}, {16, 15}, {0, 12}, {0, 4}, {0, 8}, {31, 8}};
    for (auto &p : on)
        CHECK(o.pixel_is(px, p[0], p[1], 255, 255, 255));
    const int off[][2] = {{0, 0}, {31, 0}, {0, 15}, {31, 15}};
    for (auto &p : off)
        CHECK(o.pixel_is(px, p[0], p[1], 0, 0, 0));
    fgp_sdl2_shutdown(ctx);
    fgp_destroy(ctx);
}

TEST_CASE("sdl2 render: output-space rect lands in the letterbox margin of a 1280x800 output") {
    Off o(1280, 800);
    REQUIRE(o.r);
    SDL_RenderSetLogicalSize(o.r, 640, 480); /* scale 1.6667, 1066 px wide, ~107 px margins */
    o.clear(0, 0, 0);
    float sx, sy;
    SDL_RenderGetScale(o.r, &sx, &sy);
    int margin = (1280 - int(640 * sy)) / 2;
    REQUIRE(margin > 40);

    fgp::Ctx *ctx = ovtest::make_ctx();
    REQUIRE(ctx);
    DrawList &dl = state(*ctx)->list;
    dl.rect_fill(FGP_SPACE_OUTPUT, {10, 100, 20, 20}, 0xFF0000FF);   /* left margin */
    dl.rect_fill(FGP_SPACE_LOGICAL, {0, 0, 10, 10}, 0x00FF00FF);     /* game area, top-left */
    dl.rect_fill(FGP_SPACE_OUTPUT, {1250, 700, 20, 20}, 0x0000FFFF); /* right margin */
    dl.publish(ctx->draw_list);
    REQUIRE(fgp_sdl2_render_overlay(ctx, o.r) == FGP_OK);
    auto px = o.pixels();

    CHECK(o.pixel_is(px, 20, 110, 255, 0, 0));
    CHECK(o.pixel_is(px, 1260, 710, 0, 0, 255));
    CHECK(o.pixel_is(px, 35, 110, 0, 0, 0)); /* just outside the rect */
    /* the logical item starts where the game area starts, not at output x = 0 */
    CHECK(o.pixel_is(px, 3, 3, 0, 0, 0));
    CHECK(o.pixel_is(px, margin + 3, 3, 0, 255, 0));
    int lw = 0, lh = 0;
    SDL_RenderGetLogicalSize(o.r, &lw, &lh);
    CHECK(lw == 640);
    CHECK(lh == 480);

    fgp_sdl2_shutdown(ctx);
    fgp_destroy(ctx);
}

TEST_CASE("sdl2 render: images survive the host recreating its renderer") {
    /* The engine destroys and recreates its renderer on every window size change (fullscreen
     * and windowed toggles). The new renderer can get the old one's address, so the texture
     * cache must not be keyed on the pointer alone: the host resets it before destroying. */
    SDL_Surface *surf = SDL_CreateRGBSurfaceWithFormat(0, 64, 64, 32, SDL_PIXELFORMAT_RGBA32);
    REQUIRE(surf);
    fgp::Ctx *ctx = ovtest::make_ctx();
    REQUIRE(ctx);
    DrawList &dl = state(*ctx)->list;
    uint8_t img[4 * 4 * 4];
    for (int i = 0; i < 16; ++i) {
        img[i * 4 + 0] = 255;
        img[i * 4 + 1] = 0;
        img[i * 4 + 2] = 0;
        img[i * 4 + 3] = 255;
    }
    dl.set_image(5, 4, 4, img);
    dl.image(FGP_SPACE_LOGICAL, 5, {0, 0, 4, 4}, {8, 8, 16, 16});
    dl.publish(ctx->draw_list);

    for (int round = 0; round < 6; ++round) {
        CAPTURE(round);
        SDL_Renderer *r = SDL_CreateSoftwareRenderer(surf);
        REQUIRE(r);
        SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
        SDL_RenderClear(r);
        REQUIRE(fgp_sdl2_render_overlay(ctx, r) == FGP_OK);
        uint8_t px[4] = {0, 0, 0, 0};
        SDL_Rect at = {12, 12, 1, 1};
        REQUIRE(SDL_RenderReadPixels(r, &at, SDL_PIXELFORMAT_RGBA32, px, 4) == 0);
        CHECK(px[0] == 255);
        CHECK(px[1] == 0);
        CHECK(ctx->sdl2_render.images_drawn == 1);
        fgp_sdl2_render_reset(ctx);
        SDL_DestroyRenderer(r);
    }
    CHECK(ctx->sdl2_render.resets == 6);
    CHECK(ctx->sdl2_render.uploads == 6); /* once per renderer */
    CHECK(ctx->sdl2_render.image_failures == 0);
    fgp_sdl2_render_reset(nullptr);
    fgp_sdl2_shutdown(ctx);
    fgp_destroy(ctx);
    SDL_FreeSurface(surf);
}

TEST_CASE("sdl2 render: arguments and empty list") {
    CHECK(fgp_sdl2_render_overlay(nullptr, nullptr) == FGP_E_INVALID_ARG);
    fgp::Ctx *ctx = ovtest::make_ctx();
    REQUIRE(ctx);
    CHECK(fgp_sdl2_render_overlay(ctx, nullptr) == FGP_E_INVALID_ARG);
    Off o(64, 64);
    REQUIRE(o.r);
    CHECK(fgp_sdl2_render_overlay(ctx, o.r) == FGP_OK);
    fgp_destroy(ctx);
}

TEST_CASE("sdl2 render: a marked frame records output-px bounds and the letterbox viewport") {
    Off o(1280, 800);
    REQUIRE(o.r);
    SDL_RenderSetLogicalSize(o.r, 320, 240); /* scale 3.3333: 1066 px wide, side bars of 107 */
    o.clear(0, 0, 0);

    fgp::Ctx *ctx = ovtest::make_ctx();
    REQUIRE(ctx);
    DrawList &dl = state(*ctx)->list;
    uint8_t img[8 * 8 * 4];
    std::memset(img, 255, sizeof img);
    dl.set_image(3, 8, 8, img);
    dl.rect_fill(FGP_SPACE_LOGICAL, {10, 20, 30, 40}, 0x00FF00FF);
    dl.rect_fill(FGP_SPACE_OUTPUT, {10, 100, 20, 20}, 0xFF0000FF);
    dl.clip_push(FGP_SPACE_LOGICAL, {0, 0, 50, 50});
    dl.glyph(FGP_SPACE_LOGICAL, 3, {0, 0, 8, 8}, {40, 40, 20, 20}, 0xFFFFFFFF); /* half clipped */
    dl.clip_pop();
    dl.publish(ctx->draw_list);

    /* unmarked: nothing recorded */
    REQUIRE(fgp_sdl2_render_overlay(ctx, o.r) == FGP_OK);
    CHECK_FALSE(ctx->sdl2_render.marked.valid);

    o.clear(0, 0, 0);
    ctx->sdl2_render.mark = true;
    REQUIRE(fgp_sdl2_render_overlay(ctx, o.r) == FGP_OK);
    const auto &m = ctx->sdl2_render.marked;
    CHECK_FALSE(ctx->sdl2_render.mark);
    REQUIRE(m.valid);
    CHECK(m.frame == ctx->sdl2_render.frames);
    CHECK(m.frame == 2);
    CHECK(m.out_w == 1280);
    CHECK(m.out_h == 800);
    CHECK(m.log_w == 320);
    CHECK(m.log_h == 240);
    /* SDL: h / lh = 3.3333 (side bars), w = floor(320 * 3.3333) = 1066, x = (1280 - 1066) / 2 */
    CHECK(m.vp_out.x == 107);
    CHECK(m.vp_out.y == 0);
    CHECK(m.vp_out.w == 1066);
    CHECK(m.vp_out.h == 800);
    SDL_Rect gv;
    SDL_RenderGetViewport(o.r, &gv); /* SDL's own (floored, logical units) agrees */
    CHECK(gv.x == 32);
    CHECK(gv.w == 319);

    REQUIRE(m.bounds.size() == 3);
    /* logical {10,20,30,40}: x 107 + 10 * 3.333 = 140.3 -> 140 .. 107 + 40 * 3.333 = 240.3 -> 241;
       y 66.7 -> 66 .. 200 */
    CHECK(m.bounds[0].x == 140);
    CHECK(m.bounds[0].y == 66);
    CHECK(m.bounds[0].w == 101);
    CHECK(m.bounds[0].h == 134);
    /* output-space: as given */
    CHECK(m.bounds[1].x == 10);
    CHECK(m.bounds[1].y == 100);
    CHECK(m.bounds[1].w == 20);
    CHECK(m.bounds[1].h == 20);
    /* the glyph clipped to logical {40,40,10,10}: x 240.3 -> 240 .. 273.7 -> 274, y 133 .. 167 */
    CHECK(m.bounds[2].x == 240);
    CHECK(m.bounds[2].y == 133);
    CHECK(m.bounds[2].w == 34);
    CHECK(m.bounds[2].h == 34);

    /* every pixel the overlay drew lies inside a recorded bound */
    auto px = o.pixels();
    int drawn = 0, outside = 0;
    for (int y = 0; y < 800; ++y)
        for (int x = 0; x < 1280; ++x) {
            if (o.pixel_is(px, x, y, 0, 0, 0))
                continue;
            ++drawn;
            bool in = false;
            for (const fgp_rect &b : m.bounds)
                in = in || (x >= b.x && y >= b.y && x < b.x + b.w && y < b.y + b.h);
            outside += in ? 0 : 1;
        }
    CHECK(drawn > 100 * 130);
    CHECK(outside == 0);

    /* a marked frame with an empty draw list is still recorded, with no bounds */
    DrawList &dl2 = state(*ctx)->list;
    dl2.publish(ctx->draw_list);
    REQUIRE(ctx->draw_list.cmd_count == 0);
    ctx->sdl2_render.mark = true;
    REQUIRE(fgp_sdl2_render_overlay(ctx, o.r) == FGP_OK);
    CHECK(m.valid);
    CHECK(m.frame == 3);
    CHECK(m.bounds.empty());
    CHECK(m.vp_out.x == 107);

    fgp_sdl2_shutdown(ctx);
    fgp_destroy(ctx);
}

#endif /* FGP_TEST_SDL2 */
