/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "overlay_test_util.h"

using namespace fgp::overlay;

TEST_CASE("drawlist: publish copies pending, clears it, and tracks generation") {
    DrawList dl;
    fgp_draw_list out;
    std::memset(&out, 0, sizeof out);
    dl.publish(out);
    CHECK(out.generation == 0);
    CHECK(out.cmd_count == 0);
    CHECK(out.cmd_stride == sizeof(fgp_draw_cmd));

    dl.rect_fill(FGP_SPACE_LOGICAL, {1, 2, 3, 4}, 0xFF0000FF);
    dl.publish(out);
    CHECK(out.generation == 1);
    REQUIRE(out.cmd_count == 1);
    CHECK(out.cmds[0].op == FGP_DRAW_RECT_FILL);
    CHECK(dl.pending_count() == 0);

    /* identical content: same generation; different content: bumped */
    dl.rect_fill(FGP_SPACE_LOGICAL, {1, 2, 3, 4}, 0xFF0000FF);
    dl.publish(out);
    CHECK(out.generation == 1);
    dl.rect_fill(FGP_SPACE_LOGICAL, {1, 2, 3, 5}, 0xFF0000FF);
    dl.publish(out);
    CHECK(out.generation == 2);
    dl.publish(out); /* back to empty is a change too */
    CHECK(out.generation == 3);
    CHECK(out.cmd_count == 0);
}

TEST_CASE("drawlist: all ops are recorded with their operands") {
    DrawList dl;
    fgp_point pts[3] = {{0, 0}, {5, 5}, {10, 0}};
    dl.rect_outline(FGP_SPACE_OUTPUT, {1, 1, 8, 8}, 0x11223344, 2);
    dl.line(FGP_SPACE_LOGICAL, 1, 2, 11, 12, 0xFFFFFFFF, 3);
    dl.polyline(FGP_SPACE_LOGICAL, pts, 3, 0xFFFFFFFF);
    dl.polyline(FGP_SPACE_LOGICAL, pts, 1, 0xFFFFFFFF); /* too short: ignored */
    dl.hex_outline(FGP_SPACE_LOGICAL, {0, 0, 32, 16}, 0xFFFFFFFF);
    dl.arc(FGP_SPACE_LOGICAL, {0, 0, 16, 16}, 0, 90000, 0xFFFFFFFF, 2);
    dl.clip_push(FGP_SPACE_LOGICAL, {0, 0, 4, 4});
    dl.image(FGP_SPACE_LOGICAL, 7, {0, 0, 2, 2}, {0, 0, 4, 4});
    dl.clip_pop();
    dl.clip_pop(); /* unbalanced: ignored */
    fgp_draw_list out;
    dl.publish(out);
    REQUIRE(out.cmd_count == 8);
    CHECK(out.cmds[0].space == FGP_SPACE_OUTPUT);
    CHECK(out.cmds[0].thickness == 2);
    CHECK(out.cmds[1].rect.w == 10);
    CHECK(out.cmds[1].rect.h == 10);
    CHECK(out.cmds[2].a0 == 0);
    CHECK(out.cmds[2].a1 == 3);
    CHECK(out.point_count == 3);
    CHECK(out.cmds[4].a1 == 90000);
    CHECK(out.cmds[6].image_id == 7);
    CHECK(out.cmds[7].op == FGP_DRAW_CLIP_POP);
}

TEST_CASE("drawlist: unclosed clips are closed at publish") {
    DrawList dl;
    dl.clip_push(FGP_SPACE_LOGICAL, {0, 0, 4, 4});
    fgp_draw_list out;
    dl.publish(out);
    REQUIRE(out.cmd_count == 2);
    CHECK(out.cmds[1].op == FGP_DRAW_CLIP_POP);
}

TEST_CASE("drawlist: image registry bumps generation only when pixels change") {
    DrawList dl;
    uint8_t a[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    CHECK(dl.set_image(5, 2, 2, a) == 1);
    CHECK(dl.set_image(5, 2, 2, a) == 1);
    a[3] = 99;
    CHECK(dl.set_image(5, 2, 2, a) == 2);
    CHECK(dl.set_image(5, 1, 1, a) == 3);
    fgp_draw_list out;
    dl.publish(out);
    REQUIRE(out.image_count == 1);
    CHECK(out.images[0].id == 5);
    CHECK(out.images[0].generation == 3);
    CHECK(out.images[0].w == 1);
    CHECK(static_cast<const uint8_t *>(out.images[0].rgba)[3] == 99);
    int g = static_cast<int>(out.generation);
    dl.set_image(5, 1, 1, a);
    dl.publish(out);
    CHECK(static_cast<int>(out.generation) == g); /* nothing changed */
    a[0] = 0;
    dl.set_image(5, 1, 1, a);
    dl.publish(out);
    CHECK(static_cast<int>(out.generation) == g + 1); /* image change alone bumps the list */
}

TEST_CASE("font: atlas has glyph pixels, blank space, and '?' fallback") {
    std::vector<uint8_t> px;
    int w = 0, h = 0;
    font_atlas_rgba(px, &w, &h);
    CHECK(w == 96);
    CHECK(h == 60);
    auto ink = [&](fgp_rect r) {
        int n = 0;
        for (int y = r.y; y < r.y + r.h; ++y)
            for (int x = r.x; x < r.x + r.w; ++x)
                n += px[(size_t(y) * w + x) * 4 + 3] != 0;
        return n;
    };
    CHECK(ink(font_glyph_src(' ')) == 0);
    for (int c = 0x21; c <= 0x7E; ++c)
        CHECK_MESSAGE(ink(font_glyph_src(static_cast<unsigned char>(c))) > 0, "char " << c);
    fgp_rect q = font_glyph_src('?'), bad = font_glyph_src(0xE9);
    CHECK(q.x == bad.x);
    CHECK(q.y == bad.y);
    /* descenders reach rows 8-9, caps stay within rows 1-7 */
    auto ink_rows = [&](unsigned char c, int r0, int r1) {
        fgp_rect r = font_glyph_src(c);
        return ink({r.x, r.y + r0, r.w, r1 - r0 + 1});
    };
    CHECK(ink_rows('g', 8, 9) > 0);
    CHECK(ink_rows('H', 8, 9) == 0);
    CHECK(ink_rows('H', 0, 0) == 0);
}

TEST_CASE("drawlist: text emits one glyph per non-space char and registers the font") {
    DrawList dl;
    int w = dl.text(FGP_SPACE_LOGICAL, 10, 20, "Hi x", 0xFFFFFFFF, 2);
    CHECK(w == 4 * kFontCellW * 2);
    fgp_draw_list out;
    dl.publish(out);
    CHECK(out.cmd_count == 3);
    CHECK(out.cmds[2].rect.x == 10 + 3 * 12);
    CHECK(out.cmds[0].rect.h == kFontCellH * 2);
    REQUIRE(out.image_count == 1);
    CHECK(out.images[0].id == kFontImageId);
}

TEST_CASE("focus frame: nudge offset ramps 0 -> 2 -> 0 over 120 ms") {
    FocusFrame f;
    CHECK(f.offset(0) == 0);
    f.nudge(NudgeDir::Right, 1000000);
    CHECK(f.offset(1000000) == 0);
    CHECK(f.offset(1000000 + 30000) == 1);
    CHECK(f.offset(1000000 + 60000) == 2);
    CHECK(f.offset(1000000 + 90000) == 1);
    CHECK(f.offset(1000000 + 120000) == 0);
    CHECK(!f.nudging(1000000 + 120000));
    CHECK(f.offset(999999) == 0);
}

namespace {
std::string frame_json(const FocusFrame &f, fgp_rect e, uint64_t t) {
    DrawList dl;
    f.emit(dl, e, t);
    fgp_draw_list out;
    dl.publish(out);
    return to_json(out);
}
} // namespace

TEST_CASE("focus frame: golden draw lists") {
    FocusFrame f;
    fgp_rect e = {100, 80, 64, 20};
    ovtest::check_text_golden("focusframe_rest.json", frame_json(f, e, 0));

    f.nudge(NudgeDir::Right, 5000000);
    std::string all;
    for (uint64_t ms : {0, 60, 120}) {
        all += "// t = " + std::to_string(ms) + " ms\n";
        all += frame_json(f, e, 5000000 + ms * 1000);
    }
    ovtest::check_text_golden("focusframe_nudge.json", all);
}

TEST_CASE("focus frame: nudge direction moves the frame") {
    FocusFrame f;
    fgp_rect e = {100, 100, 10, 10};
    f.nudge(NudgeDir::Up, 0);
    DrawList dl;
    f.emit(dl, e, 60000);
    fgp_draw_list out;
    dl.publish(out);
    REQUIRE(out.cmd_count == 2);
    CHECK(out.cmds[1].rect.x == 98);
    CHECK(out.cmds[1].rect.y == 96); /* 100 - 2 (frame) - 2 (nudge) */
}

TEST_CASE("overlay module: tick publishes into the context's draw list") {
    fgp::Ctx *ctx = ovtest::make_ctx();
    REQUIRE(ctx);
    OverlayState *st = state(*ctx);
    REQUIRE(st);
    CHECK(fgp_get_draw_list(ctx)->cmd_count == 0);
    st->frame.emit(st->list, {10, 10, 20, 20}, 0);
    fgp_tick(ctx, 1000);
    const fgp_draw_list *dl = fgp_get_draw_list(ctx);
    CHECK(dl->cmd_count == 2);
    CHECK(dl->generation == 1);
    fgp_tick(ctx, 2000); /* nothing emitted: list is empty again */
    CHECK(fgp_get_draw_list(ctx)->cmd_count == 0);
    fgp_destroy(ctx);
}

TEST_CASE("drawlist: hex_outline_at emits a 32x16 box centred on the point") {
    DrawList dl;
    fgp_draw_list out;
    std::memset(&out, 0, sizeof out);
    dl.hex_outline_at(FGP_SPACE_LOGICAL, 100, 50, 0xFFFFFFFF);
    dl.publish(out);
    REQUIRE(out.cmd_count == 1);
    CHECK(out.cmds[0].op == FGP_DRAW_HEX_OUTLINE);
    CHECK(out.cmds[0].rect.x == 84);
    CHECK(out.cmds[0].rect.y == 42);
    CHECK(out.cmds[0].rect.w == 32);
    CHECK(out.cmds[0].rect.h == 16);
}
