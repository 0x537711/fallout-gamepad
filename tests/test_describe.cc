/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Item description box (overlay/describe.h) on the shipped inventory graph and its live
 * snapshot (snapshots/fo2/inventory-1.json: window 390,121 499x377 on 1280x720, interface bar
 * at y 620). The fake host's text raster is 6 px per byte, 10 px high. */

#include "doctest.h"

#include "bind_rig.h"
#include "cJSON.h"
#include "fake_host/snapshot.h"
#include "focus/runtime.h"

#include <string>

using bindtest::Rig;
namespace focus = fgp::focus;

namespace {

struct DescRig {
    Rig r;
    explicit DescRig(const char *snapshot = "inventory-1.json") {
        std::string err;
        REQUIRE_MESSAGE(
            fgp_test::load_snapshot_file(
                r.fh, std::string(FGP_FIXTURE_DIR) + "/../../snapshots/fo2/" + snapshot, &err),
            err);
        r.tick();
        r.tick();
    }
    void pad_mode() { r.click(FGP_BTN_GUIDE); }
    void answer(int32_t code, const std::string &text) {
        r.fh.text_queries_arg[std::make_pair(std::string("inv.describe"), code)] = text;
    }
    std::string focused() {
        focus::FocusInfo fi;
        if (!focus::current(*r.ctx, &fi) || !fi.screen || fi.node < 0)
            return "";
        return fi.screen->nodes[static_cast<size_t>(fi.node)].id;
    }
    /* modules.describe of the state JSON */
    struct Out {
        bool shown = false;
        std::string text, placement;
        int arg = -1, x = 0, y = 0, w = 0, h = 0, lines = 0;
        bool cut = false;
    };
    Out out() {
        Out o;
        char *j = nullptr;
        REQUIRE(fgp_debug_state_json(r.ctx, &j) == FGP_OK);
        cJSON *root = cJSON_Parse(j);
        fgp_free(j);
        REQUIRE(root);
        const cJSON *d = cJSON_GetObjectItem(cJSON_GetObjectItem(root, "modules"), "describe");
        REQUIRE(d);
        o.shown = cJSON_IsTrue(cJSON_GetObjectItem(d, "shown"));
        o.text = cJSON_GetObjectItem(d, "text")->valuestring;
        o.placement = cJSON_GetObjectItem(d, "placement")->valuestring;
        o.arg = cJSON_GetObjectItem(d, "arg")->valueint;
        o.lines = cJSON_GetObjectItem(d, "lines")->valueint;
        o.cut = cJSON_IsTrue(cJSON_GetObjectItem(d, "cut"));
        const cJSON *b = cJSON_GetObjectItem(d, "box");
        o.x = cJSON_GetObjectItem(b, "x")->valueint;
        o.y = cJSON_GetObjectItem(b, "y")->valueint;
        o.w = cJSON_GetObjectItem(b, "w")->valueint;
        o.h = cJSON_GetObjectItem(b, "h")->valueint;
        cJSON_Delete(root);
        return o;
    }
    /* a fill command with exactly this rect in the published list */
    bool has_fill(int x, int y, int w, int h) {
        const fgp_draw_list *dl = fgp_get_draw_list(r.ctx);
        for (int i = 0; i < dl->cmd_count; ++i) {
            const fgp_draw_cmd &c = dl->cmds[i];
            if (c.op == FGP_DRAW_RECT_FILL && c.rect.x == x && c.rect.y == y && c.rect.w == w &&
                c.rect.h == h)
                return true;
        }
        return false;
    }
    void move_window(int x) {
        for (auto &w : r.fh.windows)
            if (w.rect.w == 499)
                w.rect.x = x;
        r.tick();
    }
};

} // namespace

TEST_CASE("describe: the focused list item's text in a box left of the inventory window") {
    DescRig d;
    d.answer(1000, "Knife\nA sharp knife.\nIt weighs 1 pound.");
    d.r.tick();
    CHECK_FALSE(d.out().shown); /* nothing before the pad was used */
    d.pad_mode();
    REQUIRE(d.focused() == "items");
    DescRig::Out o = d.out();
    REQUIRE(o.shown);
    CHECK(o.arg == 1000); /* the slot's element code, not its item_key identity */
    CHECK(o.text == "Knife\nA sharp knife.\nIt weighs 1 pound.");
    CHECK(o.placement == "left");
    CHECK(o.w == 180);
    CHECK(o.x == 390 - 6 - 180);
    CHECK(o.y == 121);
    CHECK(o.lines == 3);
    /* 3 lines of 10 px, the separator (3 + 1 + 3) and 5 px padding top and bottom */
    CHECK(o.h == 30 + 7 + 10);
    CHECK(d.has_fill(o.x, o.y, o.w, o.h));
}

TEST_CASE("describe: slots ask with their code; no answer, no box") {
    DescRig d;
    d.answer(2602, "Leather Armor\nWorn leather.");
    d.pad_mode();
    REQUIRE(d.focused() == "items");
    CHECK_FALSE(d.out().shown); /* the first row has no answer here */
    d.r.click(FGP_BTN_DPAD_RIGHT);
    REQUIRE(d.focused() == "armor");
    DescRig::Out o = d.out();
    CHECK(o.shown);
    CHECK(o.arg == 2602);
    CHECK(o.text == "Leather Armor\nWorn leather.");
    d.r.click(FGP_BTN_DPAD_RIGHT);
    REQUIRE(d.focused() == "item1");
    CHECK_FALSE(d.out().shown);
    CHECK(d.out().arg == 2601);
    d.r.click(FGP_BTN_DPAD_RIGHT);
    d.r.click(FGP_BTN_DPAD_RIGHT);
    REQUIRE(d.focused() == "done"); /* no describe on Done */
    CHECK_FALSE(d.out().shown);
    CHECK(d.out().arg == -1);
}

TEST_CASE("describe: word wrap to the inner width, long words broken") {
    DescRig d;
    /* inner width 170 px = 28 fake glyphs */
    d.answer(1000, "Title\n" + std::string(20, 'a') + " " + std::string(10, 'b') + " " +
                       std::string(40, 'c'));
    d.pad_mode();
    DescRig::Out o = d.out();
    REQUIRE(o.shown);
    /* "aaaa..." (20) | "bbbbbbbbbb" (10, 31 with the a's is too wide) | c x28 | c x12 */
    CHECK(o.lines == 1 + 4);
    CHECK_FALSE(o.cut);
}

TEST_CASE("describe: right of the window when the left has no room; over it when neither has") {
    DescRig d;
    d.answer(1000, "Knife\nA sharp knife.");
    d.pad_mode();
    d.move_window(40); /* left room 40 - 6 - 2 < 100 */
    DescRig::Out o = d.out();
    REQUIRE(o.shown);
    CHECK(o.placement == "right");
    CHECK(o.x == 40 + 499 + 6);
    CHECK(o.w == 180);
    d.r.fh.state.screen_w = 640;
    d.move_window(70); /* 640 wide: 62 px on either side */
    o = d.out();
    REQUIRE(o.shown);
    CHECK(o.placement == "left_over");
    CHECK(o.w == 100);
    CHECK(o.x == 2);
    /* the preferred side is a tunable */
    d.r.fh.state.screen_w = 1280;
    REQUIRE(fgp_tunable_set(d.r.ctx, "overlay.describe_side", 1) == FGP_OK);
    d.move_window(390);
    o = d.out();
    CHECK(o.placement == "right");
    CHECK(o.x == 390 + 499 + 6);
    REQUIRE(fgp_tunable_set(d.r.ctx, "overlay.describe_width_px", 120) == FGP_OK);
    d.r.tick();
    CHECK(d.out().w == 120);
    REQUIRE(fgp_tunable_set(d.r.ctx, "overlay.describe", 0) == FGP_OK);
    d.r.tick();
    CHECK_FALSE(d.out().shown);
}

TEST_CASE("describe: stays above the interface bar, cutting lines that do not fit") {
    DescRig d;
    std::string body;
    for (int i = 0; i < 60; ++i)
        body += "\nline";
    d.answer(1000, "Title" + body);
    d.pad_mode();
    DescRig::Out o = d.out();
    REQUIRE(o.shown);
    CHECK(o.y + o.h <= 620 - 2);
    CHECK(o.y >= 2);
    CHECK(o.cut);
    CHECK(o.lines < 61);
}

TEST_CASE("describe: the item picker (use item on) shows the box left of its window") {
    DescRig d("itempicker-1.json"); /* window 494,122 292x376 */
    d.answer(1000, "Rope\nA length of rope.");
    d.pad_mode();
    REQUIRE(d.focused() == "items");
    DescRig::Out o = d.out();
    REQUIRE(o.shown);
    CHECK(o.arg == 1000);
    CHECK(o.placement == "left");
    CHECK(o.x == 494 - 6 - 180);
    CHECK(o.y == 122);
}
