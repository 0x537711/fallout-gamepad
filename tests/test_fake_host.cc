/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "doctest.h"

#include "fake_host/fake_host.h"
#include "fake_host/snapshot.h"
#include "fallout_gamepad/fallout_gamepad.h"

#include <cstdlib>
#include <cstring>
#include <string>

using namespace fgp_test;

#ifndef FGP_FIXTURE_DIR
#define FGP_FIXTURE_DIR "tests/fixtures"
#endif

namespace {
std::string sample_path() {
    return std::string(FGP_FIXTURE_DIR) + "/snapshots/sample-menu.json";
}
} // namespace

TEST_CASE("FakeHost: vtable is complete and creates a context") {
    FakeHost fh;
    fgp_host h = fh.host();
    CHECK(h.get_state);
    CHECK(h.resolve_key);
    CHECK(h.resolve_action);
    CHECK(h.inject_key);
    CHECK(h.perform);
    CHECK(h.log);
    CHECK(h.query_int);
    CHECK(h.query_text);
    CHECK(h.query_handle);
    CHECK(h.enum_windows);
    CHECK(h.enum_elements);
    CHECK(h.enum_objects);
    CHECK(h.query_object);
    CHECK(h.query_target);
    CHECK(h.query_object_actions);
    CHECK(h.query_tile);
    CHECK(h.screen_to_tile);
    CHECK(h.query_path);
    CHECK(h.set_object_highlight);
    CHECK(h.set_engine_cursor);
    CHECK(h.query_worldmap);
    CHECK(h.enum_map_points);
    CHECK(h.rasterize_text);
    CHECK(h.fetch_icon);
    CHECK(h.free_buffer);
    CHECK(h.warp_os_cursor);
    CHECK(h.rumble);
    CHECK(h.read_file);
    CHECK(h.write_file);
    CHECK(h.file_mtime);
    CHECK(h.capture_frame);
    CHECK(h.dump_host_json);
    CHECK(h.request_exit);
    CHECK(h.intercept_actions);

    fgp_init init;
    fgp_init_defaults(&init);
    fgp_ctx *ctx = fgp_create(&h, &init);
    REQUIRE(ctx != nullptr);
    fgp_destroy(ctx);
}

TEST_CASE("FakeHost: get_state keeps the library's struct_size and defaults") {
    FakeHost fh;
    fh.screen_tag = "inventory";
    fh.state.conditions = 5;
    fh.state.cursor_x = 12;
    fgp_host h = fh.host();

    fgp_host_state st;
    std::memset(&st, 0, sizeof st);
    st.struct_size = (uint32_t)sizeof st;
    h.get_state(h.user, &st);
    CHECK(st.struct_size == sizeof st);
    CHECK(st.screen_w == 640);
    CHECK(st.conditions == 5);
    CHECK(st.cursor_x == 12);
    CHECK(st.player_tile == -1);
    CHECK(st.ap == -1);
    REQUIRE(st.screen_tag != nullptr);
    CHECK(std::string(st.screen_tag) == "inventory");
    CHECK(fh.get_state_calls == 1);

    fh.screen_tag.clear();
    h.get_state(h.user, &st);
    CHECK(st.screen_tag == nullptr);
}

TEST_CASE("FakeHost: keys, actions and named queries") {
    FakeHost fh;
    fh.keys["escape"] = 27;
    fh.actions["inventory"] = 3;
    fh.int_queries["saves.exist"] = 1;
    fh.text_queries["attack_mode.name"] = "burst";
    fh.handle_queries["combat.last_target"] = 99;
    fgp_host h = fh.host();

    CHECK(h.resolve_key(h.user, "escape") == 27);
    CHECK(h.resolve_key(h.user, "nope") == -1);
    CHECK(h.resolve_action(h.user, "inventory") == 3);
    CHECK(h.resolve_action(h.user, "nope") == -1);

    int32_t v = 0;
    CHECK(h.query_int(h.user, "saves.exist", 0, &v) == 1);
    CHECK(v == 1);
    CHECK(h.query_int(h.user, "missing", 0, &v) == 0);

    CHECK(h.query_int(h.user, "camera.scroll_px", 0, &v) == 0);
    fh.scroll_px = true;
    v = 0;
    CHECK(h.query_int(h.user, "camera.scroll_px", 0, &v) == 1);
    CHECK(v == 1);

    char buf[4];
    CHECK(h.query_text(h.user, "attack_mode.name", 0, buf, sizeof buf) == 1);
    CHECK(std::string(buf) == "bur"); /* truncated, NUL terminated */
    fgp_handle hd = 0;
    CHECK(h.query_handle(h.user, "combat.last_target", &hd) == 1);
    CHECK(hd == 99);
}

TEST_CASE("FakeHost: records keys, performs, cursor, highlights, rumble, exit") {
    FakeHost fh;
    fgp_host h = fh.host();

    h.inject_key(h.user, 13, 1);
    h.inject_key(h.user, 13, 0);
    REQUIRE(fh.key_events.size() == 2);
    CHECK(fh.key_events[0].key == 13);
    CHECK(fh.key_events[0].down);
    CHECK_FALSE(fh.key_events[1].down);

    fgp_command cmd;
    std::memset(&cmd, 0, sizeof cmd);
    cmd.struct_size = sizeof cmd;
    cmd.type = FGP_CMD_MOVE_TO_TILE;
    cmd.arg = 4000;
    CHECK(h.perform(h.user, &cmd) == 1);
    fh.perform_result = 0;
    CHECK(h.perform(h.user, &cmd) == 0);
    REQUIRE(fh.performs.size() == 2);
    CHECK(fh.performs[0].cmd.arg == 4000);
    CHECK(fh.performs[0].result == 1);
    CHECK(fh.performs[1].result == 0);

    h.set_engine_cursor(h.user, 0, FGP_CURSOR_CROSSHAIR);
    CHECK_FALSE(fh.cursor_visible);
    CHECK(fh.cursor_mode == FGP_CURSOR_CROSSHAIR);
    h.warp_os_cursor(h.user, 10, 20);
    CHECK(fh.has_os_warp);
    CHECK(fh.last_warp.y == 20);
    h.set_object_highlight(h.user, 7, FGP_HL_FOCUS);
    REQUIRE(fh.highlights.size() == 1);
    CHECK(fh.highlights[0].style == FGP_HL_FOCUS);
    h.rumble(h.user, 0.25f, 0.5f, 80);
    REQUIRE(fh.rumbles.size() == 1);
    CHECK(fh.rumbles[0].ms == 80);

    CHECK(h.capture_frame(h.user, "/tmp/a.png", 1) == 1);
    fh.capture_ok = false;
    CHECK(h.capture_frame(h.user, "/tmp/b.png", 0) == 0);
    REQUIRE(fh.captures.size() == 2);
    CHECK(fh.captures[1] == "/tmp/b.png");
    CHECK(fh.capture_composited[0] == 1);

    h.intercept_actions(h.user, 1);
    h.request_exit(h.user, 2);
    CHECK(fh.intercept_calls.size() == 1);
    REQUIRE(fh.exit_codes.size() == 1);
    CHECK(fh.exit_codes[0] == 2);

    h.log(h.user, FGP_LOG_WARN, "hello");
    CHECK(fh.logs_at(FGP_LOG_WARN).size() == 1);
    fh.clear_recordings();
    CHECK(fh.key_events.empty());
    CHECK(fh.performs.empty());
}

TEST_CASE("FakeHost: windows are enumerated top-most first; enum returns the total") {
    FakeHost fh;
    FakeWindow &bottom = fh.add_window(10, {0, 0, 640, 480}, "bg");
    bottom.z = 2;
    FakeWindow &top = fh.add_window(11, {100, 100, 200, 100}, "dialog");
    top.z = 0;
    top.flags = FGP_WIN_MODAL;
    fh.add_window(12, {0, 0, 10, 10}).z = 1;
    fgp_host h = fh.host();

    fgp_ui_window out[2];
    CHECK(h.enum_windows(h.user, out, 2) == 3); /* total, truncated writes */
    CHECK(out[0].window_id == 11);
    CHECK(out[0].flags == FGP_WIN_MODAL);
    CHECK(std::string(out[0].tag) == "dialog");
    CHECK(out[1].window_id == 12);
    CHECK(out[1].tag == nullptr);

    fh.add_element(11, 1, {110, 110, 20, 20}, 'x').flags = FGP_EL_DISABLED;
    fgp_ui_element el[4];
    CHECK(h.enum_elements(h.user, 11, el, 4) == 1);
    CHECK(el[0].window_id == 11);
    CHECK(el[0].code_up == 'x');
    CHECK(el[0].code_enter == -1);
    CHECK(el[0].flags == FGP_EL_DISABLED);
    CHECK(h.enum_elements(h.user, 999, el, 4) == 0);
}

TEST_CASE("FakeHost: world objects, tiles, paths") {
    FakeHost fh;
    FakeObject a;
    a.obj.handle = 1;
    a.obj.kind = FGP_OBJ_CRITTER;
    a.obj.flags = FGP_OF_HOSTILE | FGP_OF_ON_SCREEN;
    std::strcpy(a.obj.name, "Rat");
    std::strcpy(a.target.name, "Rat");
    a.target.hit_chance = 70;
    fgp_radial_item ri;
    std::memset(&ri, 0, sizeof ri);
    ri.slot = 0;
    std::strcpy(ri.label, "Look");
    ri.enabled = 1;
    a.actions.push_back(ri);
    fh.objects.push_back(a);
    FakeObject b;
    b.obj.handle = 2;
    b.obj.kind = FGP_OBJ_DOOR;
    fh.objects.push_back(b);
    fgp_host h = fh.host();

    fgp_object objs[4];
    CHECK(h.enum_objects(h.user, FGP_Q_HOSTILES, objs, 4) == 1);
    CHECK(objs[0].handle == 1);
    CHECK(h.enum_objects(h.user, FGP_Q_INTERACTABLE, objs, 0) == 2); /* cap 0 = count only */
    CHECK(h.enum_objects(h.user, FGP_Q_DOORS | FGP_Q_ONSCREEN_ONLY, objs, 4) == 0);

    fgp_object one;
    CHECK(h.query_object(h.user, 1, &one) == 1);
    CHECK(std::string(one.name) == "Rat");
    CHECK(h.query_object(h.user, 77, &one) == 0);
    fgp_target_info ti;
    CHECK(h.query_target(h.user, 1, &ti) == 1);
    CHECK(ti.hit_chance == 70);
    fgp_radial_item ra[2];
    CHECK(h.query_object_actions(h.user, 1, ra, 2) == 1);
    CHECK(std::string(ra[0].label) == "Look");

    FakeTile t;
    t.x = 50;
    t.y = 60;
    t.walkable = false;
    t.occupant = 2;
    fh.tiles[100] = t;
    fgp_tile_info tin;
    CHECK(h.query_tile(h.user, 100, &tin) == 1);
    CHECK(tin.valid == 1);
    CHECK(tin.walkable == 0);
    CHECK(tin.occupant == 2);
    CHECK(h.query_tile(h.user, 101, &tin) == 0);
    CHECK(tin.valid == 0);

    CHECK(h.screen_to_tile(h.user, 5, 5) == -1); /* no grid configured */
    fh.hex_cols = 10;
    fh.hex_w = 32;
    fh.hex_h = 24;
    CHECK(h.screen_to_tile(h.user, 70, 50) == 2 * 10 + 2);
    CHECK(h.screen_to_tile(h.user, -1, 0) == -1);

    fgp_path path;
    CHECK(h.query_path(h.user, 5, &path) == 1);
    CHECK(path.reachable == 0);
    CHECK(path.ap_cost == -1);
    fgp_path p2;
    std::memset(&p2, 0, sizeof p2);
    p2.reachable = 1;
    p2.length = 3;
    p2.tile_count = 3;
    fh.paths[5] = p2;
    CHECK(h.query_path(h.user, 5, &path) == 1);
    CHECK(path.reachable == 1);
    CHECK(path.length == 3);
}

TEST_CASE("FakeHost: world map and map points") {
    FakeHost fh;
    fgp_host h = fh.host();
    fgp_worldmap_info wi;
    CHECK(h.query_worldmap(h.user, &wi) == 0);
    fh.has_worldmap = true;
    fh.worldmap.active = 1;
    fh.worldmap.party_x = 40;
    CHECK(h.query_worldmap(h.user, &wi) == 1);
    CHECK(wi.party_x == 40);

    fgp_map_point mp;
    std::memset(&mp, 0, sizeof mp);
    mp.id = 3;
    mp.flags = FGP_MP_VISITED;
    fh.map_points.push_back(mp);
    fgp_map_point out[1];
    CHECK(h.enum_map_points(h.user, out, 1) == 1);
    CHECK(out[0].id == 3);
}

TEST_CASE("FakeHost: buffers handed out are returned through free_buffer") {
    FakeHost fh;
    fh.files["a.json"].data = "{\"k\":1}";
    fh.icons[4] = std::string(2 * 2 * 4, '\x7f');
    fh.icon_size[4] = {2, 2};
    fgp_host h = fh.host();

    void *px = nullptr;
    int32_t w = 0, hh = 0;
    CHECK(h.rasterize_text(h.user, "abc", 0, 0xff8040ffu, &px, &w, &hh) == 1);
    CHECK(w == 3 * fh.text_glyph_w);
    CHECK(hh == fh.text_glyph_h);
    CHECK(static_cast<unsigned char *>(px)[0] == 0xff);
    CHECK(static_cast<unsigned char *>(px)[3] == 0xff);
    CHECK(fh.live_buffers == 1);
    h.free_buffer(h.user, px);

    CHECK(h.fetch_icon(h.user, 4, &px, &w, &hh) == 1);
    CHECK(w == 2);
    h.free_buffer(h.user, px);
    CHECK(h.fetch_icon(h.user, 5, &px, &w, &hh) == 0);

    char *data = nullptr;
    size_t len = 0;
    CHECK(h.read_file(h.user, "a.json", &data, &len) == 1);
    CHECK(std::string(data, len) == "{\"k\":1}");
    h.free_buffer(h.user, data);
    CHECK(h.read_file(h.user, "none", &data, &len) == 0);

    char *json = nullptr;
    CHECK(h.dump_host_json(h.user, &json) == 1);
    CHECK(std::string(json) == "{}");
    h.free_buffer(h.user, json);
    CHECK(fh.live_buffers == 0);
}

TEST_CASE("FakeHost: files and mtime") {
    FakeHost fh;
    fgp_host h = fh.host();
    CHECK(h.file_mtime(h.user, "x") == -1);
    fh.set_file("x", "one", 10);
    CHECK(h.file_mtime(h.user, "x") == 10);
    fh.touch_file("x", "two");
    CHECK(h.file_mtime(h.user, "x") > 10);
    int64_t m = h.file_mtime(h.user, "x");
    CHECK(h.write_file(h.user, "x", "three", 5) == 1);
    CHECK(h.file_mtime(h.user, "x") > m);
    CHECK(fh.files["x"].data == "three");
    REQUIRE(fh.writes.size() == 1);
    CHECK(fh.writes[0] == "x");
}

TEST_CASE("snapshot: sample 6-button menu loads into FakeHost") {
    FakeHost fh;
    std::string err;
    REQUIRE_MESSAGE(load_snapshot_file(fh, sample_path(), &err), err);
    CHECK(fh.profile == "fo2");
    CHECK(fh.screen_tag == "mainmenu");
    CHECK(fh.state.screen_w == 640);
    REQUIRE(fh.windows.size() == 1);
    REQUIRE(fh.windows[0].elements.size() == 6);

    fgp_host h = fh.host();
    fgp_ui_window w[2];
    REQUIRE(h.enum_windows(h.user, w, 2) == 1);
    CHECK(std::string(w[0].tag) == "mainmenu");
    fgp_ui_element el[8];
    REQUIRE(h.enum_elements(h.user, w[0].window_id, el, 8) == 6);
    CHECK(el[0].code_up == 'i');
    CHECK(el[5].code_up == 'e');
    for (int i = 0; i < 6; i++) {
        CHECK(el[i].code_enter == -1);
        CHECK(el[i].rect.w > 0);
        if (i > 0)
            CHECK(el[i].rect.y > el[i - 1].rect.y);
    }
    fgp_host_state st;
    std::memset(&st, 0, sizeof st);
    st.struct_size = sizeof st;
    h.get_state(h.user, &st);
    CHECK(std::string(st.screen_tag) == "mainmenu");
}

TEST_CASE("snapshot: write then load round-trips, including flags and conditions") {
    FakeHost a;
    a.profile = "fo1in2";
    a.screen_tag = "barter";
    a.condition_bits["combat"] = 2;
    a.condition_bits["unused"] = 5;
    a.state.conditions = 1u << 2;
    a.add_window(7, {0, 0, 300, 200}, "barter").flags = FGP_WIN_MODAL | FGP_WIN_TRANSPARENT;
    FakeElement &e = a.add_element(7, 3, {10, 20, 30, 40}, 120);
    e.code_enter = 1;
    e.code_exit = 2;
    e.code_down = 3;
    e.code_rdown = 5;
    e.code_rup = 6;
    e.flags = FGP_EL_CHECKABLE | FGP_EL_CHECKED | FGP_EL_HOVERED;

    std::string text = write_snapshot(a, "barter-1");
    FakeHost b;
    std::string err;
    REQUIRE_MESSAGE(load_snapshot(b, text, &err), err);
    CHECK(b.profile == "fo1in2");
    CHECK(b.screen_tag == "barter");
    CHECK(b.state.conditions == (1u << 2));
    CHECK(b.condition_bits.count("combat") == 1);
    CHECK(b.condition_bits.count("unused") == 0);
    REQUIRE(b.windows.size() == 1);
    CHECK(b.windows[0].flags == (FGP_WIN_MODAL | FGP_WIN_TRANSPARENT));
    CHECK(b.windows[0].tag == "barter");
    REQUIRE(b.windows[0].elements.size() == 1);
    const FakeElement &r = b.windows[0].elements[0];
    CHECK(r.id == 3);
    CHECK(r.rect.h == 40);
    CHECK(r.code_enter == 1);
    CHECK(r.code_exit == 2);
    CHECK(r.code_down == 3);
    CHECK(r.code_up == 120);
    CHECK(r.code_rdown == 5);
    CHECK(r.code_rup == 6);
    CHECK(r.flags == (FGP_EL_CHECKABLE | FGP_EL_CHECKED | FGP_EL_HOVERED));
    CHECK(write_snapshot(b, "barter-1") == text);
}

TEST_CASE("snapshot: bad input reports a JSON path and leaves the host unchanged") {
    FakeHost fh;
    fh.screen_tag = "keep";
    std::string err;

    CHECK_FALSE(load_snapshot(fh, "{not json", &err));
    CHECK(err.find("$:") == 0);

    CHECK_FALSE(load_snapshot(fh, "[]", &err));
    CHECK(err == "$: expected an object");

    CHECK_FALSE(load_snapshot(fh, R"({"format":"other","version":1})", &err));
    CHECK(err.find("$.format") == 0);

    CHECK_FALSE(load_snapshot(fh, R"({"format":"fgp-snapshot","version":2})", &err));
    CHECK(err.find("$.version") == 0);

    const char *bad_flag = R"({"format":"fgp-snapshot","version":1,"screen":{"w":640,"h":480},
      "screen_tag":null,"conditions":[],"windows":[{"id":1,"z":0,"rect":{"x":0,"y":0,"w":1,"h":1},
      "elements":[{"id":0,"rect":{"x":0,"y":0,"w":1,"h":1},
      "codes":{"enter":-1,"exit":-1,"down":-1,"up":1,"rdown":-1,"rup":-1},"flags":["bogus"]}]}]})";
    CHECK_FALSE(load_snapshot(fh, bad_flag, &err));
    CHECK(err == "$.windows[0].elements[0].flags[0]: unknown flag name");

    const char *missing_code = R"({"format":"fgp-snapshot","version":1,"screen":{"w":640,"h":480},
      "screen_tag":null,"conditions":[],"windows":[{"id":1,"z":0,"rect":{"x":0,"y":0,"w":1,"h":1},
      "elements":[{"id":0,"rect":{"x":0,"y":0,"w":1,"h":1},
      "codes":{"enter":-1,"exit":-1,"down":-1,"rdown":-1,"rup":-1}}]}]})";
    CHECK_FALSE(load_snapshot(fh, missing_code, &err));
    CHECK(err == "$.windows[0].elements[0].codes.up: missing");

    CHECK(fh.screen_tag == "keep");
    CHECK(fh.windows.empty());

    CHECK_FALSE(load_snapshot_file(fh, "/nonexistent/snap.json", &err));
}
