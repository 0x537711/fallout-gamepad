/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Harness world probes: hex_probe and pin (C01). */

#include "doctest.h"

#include "cJSON.h"
#include "core/ctx_internal.h"
#include "fake_host/fake_host.h"
#include "fallout_gamepad/fallout_gamepad.h"
#include "harness/script.h"
#include "world/candidates.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

using namespace fgp_test;
namespace w = fgp::world;

namespace {

constexpr uint64_t kPoll = 16000; /* 16 ms per tick */

fgp_object obj(fgp_handle h, uint32_t kind, uint32_t flags, int dist, const char *name, int x = 100,
               int y = 100) {
    fgp_object o;
    std::memset(&o, 0, sizeof o);
    o.handle = h;
    o.kind = kind;
    o.flags = flags | FGP_OF_ON_SCREEN;
    o.hex_distance = dist;
    o.tile = static_cast<int32_t>(h) * 10;
    o.hot_x = x;
    o.hot_y = y;
    o.sprite_rect = {x - 10, y - 30, 20, 40};
    std::snprintf(o.name, sizeof o.name, "%s", name);
    return o;
}

constexpr uint32_t kAct = FGP_OF_HAS_DEFAULT_ACTION;

struct Rig {
    FakeHost fh;
    fgp_ctx *ctx = nullptr;
    uint64_t now = 0;

    explicit Rig(const char *script = nullptr) {
        fh.state.player_tile = 5000;
        fh.state.player_x = 320;
        fh.state.player_y = 240;
        fh.state.map_generation = 1;
        if (script) {
            fh.set_file("/s.fgps", script, 1);
        }
        fgp_host h = fh.host();
        fgp_init init;
        fgp_init_defaults(&init);
        init.profile = "fo2";
        if (script) {
            init.script_path = "/s.fgps";
            init.dump_dir = "/out";
            init.flags = FGP_IF_HARNESS_EXIT | FGP_IF_DISABLE_REAL_DEVICES;
        }
        ctx = fgp_create(&h, &init);
        REQUIRE(ctx);
    }
    ~Rig() { fgp_destroy(ctx); }
    void poll(int n = 1) {
        for (int i = 0; i < n; ++i) {
            now += kPoll;
            fgp_tick(ctx, now);
            fgp_safe_point(ctx, FGP_PHASE_WORLD);
        }
    }
    void add(const fgp_object &o) {
        FakeObject f;
        f.obj = o;
        fh.objects.push_back(f);
    }
    int run(int max_polls = 2000) {
        for (int i = 0; i < max_polls && fh.exit_codes.empty(); ++i)
            poll();
        return fh.exit_codes.empty() ? -1 : fh.exit_codes.back();
    }
    std::vector<std::string> names(w::Set s = w::Set::All) {
        std::vector<std::string> out;
        for (const fgp_object &o : w::candidates(*ctx, s))
            out.push_back(o.name);
        return out;
    }
    int enum_calls_since(uint64_t base) { return static_cast<int>(w::enum_count(*ctx) - base); }
};

using Names = std::vector<std::string>;

} // namespace

TEST_CASE("script: hex_probe and pin grammar") {
    using fgp::harness::parse;
    using fgp::harness::ParseError;
    using fgp::harness::Script;
    using fgp::harness::TileSpec;
    TileSpec t;
    CHECK(fgp::harness::parse_tile_spec("1234", &t));
    CHECK(t.kind == TileSpec::Tile);
    CHECK(t.tile == 1234);
    CHECK(fgp::harness::parse_tile_spec("@-64,32", &t));
    CHECK(t.kind == TileSpec::Player);
    CHECK(t.dx == -64);
    CHECK(t.dy == 32);
    CHECK(fgp::harness::parse_tile_spec("@0,0", &t));
    CHECK_FALSE(fgp::harness::parse_tile_spec("@3", &t));
    CHECK_FALSE(fgp::harness::parse_tile_spec("-3", &t));
    CHECK_FALSE(fgp::harness::parse_tile_spec("player", &t));

    auto ok = [](const std::string &line) {
        Script s;
        ParseError e;
        const std::string text = "# fgps v1\n" + line + "\n";
        return parse(text.c_str(), text.size(), &s, &e);
    };
    CHECK(ok("hex_probe cursor=@64,0 outline=@64,0"));
    CHECK(ok("hex_probe outline=12000"));
    CHECK(ok("hex_probe off"));
    CHECK(ok("hex_probe click=@96,0"));
    CHECK(ok("hex_probe cursor=1 outline=2 click=3"));
    CHECK_FALSE(ok("hex_probe click=1 click=2"));
    CHECK_FALSE(ok("hex_probe click=here"));
    CHECK(ok("pin \"Arroyo Villager\""));
    CHECK_FALSE(ok("hex_probe"));
    CHECK_FALSE(ok("hex_probe cursor=player cursor=1"));
    CHECK_FALSE(ok("hex_probe at=3"));
    CHECK_FALSE(ok("pin"));
}

TEST_CASE("harness: hex_probe places the pointer, shows the hex cursor and draws the outline") {
    Rig r("# fgps v1\n"
          "press a\n"
          "hex_probe cursor=@64,0 outline=@64,0\n"
          "wait 5 polls\n"
          "expect harness.hex_probe.cursor.x=352 harness.hex_probe.outline.y=240\n"
          "hex_probe off\n"
          "wait 2 polls\n"
          "exit\n");
    r.fh.hex_cols = 100;
    r.fh.hex_w = 32;
    r.fh.hex_h = 24;
    /* player tile 5000 = row 50, col 0 in the fake grid; its centre is (320, 240) */
    r.fh.tiles[5000] = FakeTile{320, 240};
    const int32_t east = (240 / 24) * 100 + (384 / 32); /* screen_to_tile(384, 240) */
    r.fh.tiles[east] = FakeTile{352, 240};
    bool saw_outline = false, saw_pointer = false;
    for (int i = 0; i < 200 && r.fh.exit_codes.empty(); ++i) {
        r.poll();
        const fgp_draw_list &dl = *fgp_get_draw_list(r.ctx);
        for (int k = 0; k < dl.cmd_count; ++k) {
            const fgp_draw_cmd &c = dl.cmds[k];
            if (c.op == FGP_DRAW_HEX_OUTLINE && c.rect.x == 352 - 16 && c.rect.y == 240 - 8 &&
                c.rect.w == 32 && c.rect.h == 16)
                saw_outline = true;
        }
        fgp_pointer p;
        std::memset(&p, 0, sizeof p);
        p.struct_size = sizeof p;
        fgp_get_pointer(r.ctx, &p);
        if (p.owned && p.x == 352 && p.y == 240)
            saw_pointer = true;
    }
    CHECK(r.fh.exit_codes == std::vector<int32_t>{0});
    CHECK(saw_outline);
    CHECK(saw_pointer);
    /* pad takeover hid the cursor, the probe showed the hex cursor, "off" hid it again */
    REQUIRE(r.fh.cursor_calls.size() == 3);
    CHECK_FALSE(r.fh.cursor_calls[0].visible);
    CHECK(r.fh.cursor_calls[1].visible);
    CHECK(r.fh.cursor_calls[1].mode == FGP_CURSOR_MOVE);
    CHECK_FALSE(r.fh.cursor_calls[2].visible);
}

TEST_CASE("harness: pin follows query_object and goes stale") {
    Rig r("# fgps v1\n"
          "wait 2 polls\n"
          "pin Villager\n"
          "expect harness.pin.valid=1\n"
          "wait_until harness.pin.valid=0 5s\n"
          "exit\n");
    r.add(obj(7, FGP_OBJ_CRITTER, kAct | FGP_OF_NEUTRAL, 3, "Villager"));
    r.add(obj(8, FGP_OBJ_CRITTER, kAct | FGP_OF_NEUTRAL, 1, "Villager"));
    r.poll(8);
    /* the nearer villager (handle 8) is pinned; the host now forgets the handle (map change) */
    r.fh.objects.erase(r.fh.objects.begin() + 1);
    r.fh.state.map_generation = 2;
    CHECK(r.run() == 0);
    char *json = nullptr;
    REQUIRE(fgp_debug_state_json(r.ctx, &json) == FGP_OK);
    const std::string s = json;
    fgp_free(json);
    CHECK(s.find("\"handle\":\"0x8\"") != std::string::npos);
}

TEST_CASE("harness: pin of a name that is not on screen fails the script") {
    Rig r("# fgps v1\n"
          "pin Nobody\n"
          "exit\n");
    r.add(obj(7, FGP_OBJ_CRITTER, kAct, 3, "Villager"));
    CHECK(r.run() == 1);
}

TEST_CASE("probe: hex_probe click= places the pointer and emits one left press/release") {
    Rig r("# fgps v1\n"
          "press a\n"
          "hex_probe click=@64,0\n"
          "wait 10 polls\n"
          "expect harness.hex_probe.clicks=1 harness.hex_probe.last_click.x=352\n"
          "exit\n");
    r.fh.hex_cols = 100;
    r.fh.hex_w = 32;
    r.fh.hex_h = 24;
    r.fh.tiles[5000] = FakeTile{320, 240};
    const int32_t east = (240 / 24) * 100 + (384 / 32);
    r.fh.tiles[east] = FakeTile{352, 240};
    int presses = 0, releases = 0;
    bool was_down = false, down_elsewhere = false;
    for (int i = 0; i < 200 && r.fh.exit_codes.empty(); ++i) {
        r.poll();
        fgp_pointer p;
        std::memset(&p, 0, sizeof p);
        p.struct_size = sizeof p;
        fgp_get_pointer(r.ctx, &p);
        const bool down = p.owned && (p.buttons & FGP_PTR_LEFT) != 0;
        if (down && !was_down)
            presses++;
        if (!down && was_down)
            releases++;
        if (down && (p.x != 352 || p.y != 240))
            down_elsewhere = true;
        CHECK((p.buttons & FGP_PTR_RIGHT) == 0);
        was_down = down;
    }
    CHECK(r.fh.exit_codes == std::vector<int32_t>{0});
    CHECK(presses == 1);
    CHECK(releases == 1);
    CHECK_FALSE(down_elsewhere);
    /* pad takeover hid the cursor; click= asked for the move cursor */
    REQUIRE(r.fh.cursor_calls.size() >= 2);
    CHECK(r.fh.cursor_calls[1].visible);
    CHECK(r.fh.cursor_calls[1].mode == FGP_CURSOR_MOVE);
}

TEST_CASE("probe: hex_probe click= outside pad mode fails the script") {
    Rig r("# fgps v1\n"
          "hex_probe click=5000\n"
          "exit\n");
    r.fh.tiles[5000] = FakeTile{320, 240};
    CHECK(r.run() == 1);
}
