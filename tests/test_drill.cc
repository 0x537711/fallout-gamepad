/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* R03: the choose drill on a FakeHost scene through the script device. Mechanics only: rows,
 * per-method and per-value-set records, A intercepted (no perform), values restored. */

#include "doctest.h"

#include "bind_rig.h"
#include "cJSON.h"
#include "core/ctx_internal.h"
#include "device/script.h"
#include "fallout_gamepad/fallout_gamepad.h"
#include "harness/drill.h"
#include "harness/script.h"
#include "tuning/tunables.h"
#include "world/focus.h"
#include "world/geometry.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

const char kScript[] = "/scripts/r03.fgps";
constexpr int kOx = 320, kOy = 200;

fgp_object thing(fgp_handle hd, double deg, double px, int hex, const char *name) {
    fgp_object o;
    std::memset(&o, 0, sizeof o);
    o.handle = hd;
    o.kind = FGP_OBJ_ITEM;
    o.flags = FGP_OF_HAS_DEFAULT_ACTION | FGP_OF_ON_SCREEN;
    o.hex_distance = hex;
    const double r = fgp::world::deg_to_rad(deg);
    o.hot_x = int(std::lround(kOx + px * std::sin(r)));
    o.hot_y = int(std::lround(kOy - px * std::cos(r)));
    o.tile = int32_t(hd) + 1000;
    o.sprite_rect = {o.hot_x - 8, o.hot_y - 20, 16, 24};
    std::snprintf(o.name, sizeof o.name, "%s", name);
    return o;
}

struct DrillRig {
    fgp_test::FakeHost fh;
    fgp_ctx *ctx = nullptr;
    uint64_t t_ms = 0;

    explicit DrillRig(const std::string &script) {
        fh.set_file(kScript, script, 1);
        fh.state.screen_w = 640;
        fh.state.screen_h = 480;
        fh.state.player_tile = 5000;
        fh.state.player_x = kOx;
        fh.state.player_y = kOy;
        fh.state.map_generation = 1;
        fh.tiles[5000] = {kOx, kOy, true, true, FGP_HANDLE_NONE};
        const struct {
            double deg, px;
            int hex;
            const char *n;
        } things[] = {{20, 80, 3, "Pot"},
                      {100, 120, 4, "Shelf"},
                      {200, 60, 2, "Crate"},
                      {280, 150, 5, "Door"},
                      {25, 160, 6, "Locker"}};
        fgp_handle hd = 0x10;
        for (const auto &t : things) {
            fgp_test::FakeObject f;
            f.obj = thing(hd++, t.deg, t.px, t.hex, t.n);
            std::snprintf(f.target.verb, sizeof f.target.verb, "Use");
            fh.objects.push_back(f);
        }
        fgp_host hh = fh.host();
        fgp_init init;
        fgp_init_defaults(&init);
        init.profile = "fo2";
        init.script_path = kScript;
        init.dump_dir = "/out";
        init.flags = FGP_IF_HARNESS_EXIT | FGP_IF_DISABLE_REAL_DEVICES;
        ctx = fgp_create(&hh, &init);
        REQUIRE(ctx);
        int bit = 0;
        for (const std::string &n : bindtest::condition_names())
            REQUIRE(fgp_register_condition(ctx, n.c_str(), uint64_t(1) << bit++) == FGP_OK);
    }
    ~DrillRig() { fgp_destroy(ctx); }
    template <class F> int run(F each, int max_ticks = 60000) {
        for (int i = 0; i < max_ticks; ++i) {
            t_ms += 16;
            each(t_ms);
            fgp_tick(ctx, t_ms * 1000);
            fgp_safe_point(ctx, FGP_PHASE_WORLD);
            if (!fh.exit_codes.empty())
                return fh.exit_codes.back();
        }
        return -1;
    }
    int run() {
        return run([](uint64_t) {});
    }
    cJSON *report(const char *path) {
        auto it = fh.files.find(path);
        REQUIRE_MESSAGE(it != fh.files.end(), path);
        cJSON *j = cJSON_Parse(it->second.data.c_str());
        REQUIRE(j);
        return j;
    }
    int interact_performs() const {
        int n = 0;
        for (const auto &p : fh.performs)
            if (p.cmd.type == FGP_CMD_INTERACT || p.cmd.type == FGP_CMD_LOOK)
                ++n;
        return n;
    }
};

const cJSON *item(const cJSON *j, const char *k) {
    return cJSON_GetObjectItemCaseSensitive(j, k);
}

} // namespace

TEST_CASE("drill choose: the bot's choices are recorded per method, and A is intercepted") {
    DrillRig rig(
        "# fgps v1\nprofile fo2\ndrill choose sparse trials=6 bot=on seed=7 report=d\nexit\n");
    CHECK(rig.run() == 0);
    cJSON *j = rig.report("/out/d.json");
    CHECK(std::string(item(j, "format")->valuestring) == "fgp-drill-choose");
    CHECK(std::string(item(j, "status")->valuestring) == "complete");
    CHECK(std::string(item(j, "scene")->valuestring) == "sparse");
    const cJSON *rows = item(j, "rows");
    REQUIRE(cJSON_GetArraySize(rows) == 6);
    int auto_rows = 0, step_rows = 0;
    const cJSON *r = nullptr;
    cJSON_ArrayForEach(r, rows) {
        const std::string m = item(r, "method")->valuestring;
        CHECK((m == "auto" || m == "step"));
        auto_rows += m == "auto";
        step_rows += m == "step";
        CHECK(item(r, "ms")->valuedouble > 0);
        if (m == "step")
            CHECK(item(r, "inputs")->valuedouble >= 1);
        else
            CHECK(item(r, "inputs")->valuedouble == 0);
        CHECK(item(r, "wrong_a")->valuedouble == 0);
    }
    CHECK(auto_rows >= 1);
    CHECK(step_rows >= 1);
    /* the summary agrees with the rows */
    const cJSON *sum = cJSON_GetArrayItem(item(j, "summary"), 0);
    CHECK(item(sum, "n")->valuedouble == 6);
    const cJSON *methods = item(sum, "methods");
    const cJSON *a = item(methods, "auto"), *s = item(methods, "step");
    CHECK((a ? item(a, "n")->valuedouble : 0) == auto_rows);
    CHECK((s ? item(s, "n")->valuedouble : 0) == step_rows);
    cJSON_Delete(j);
    CHECK(rig.fh.files.count("/out/d.md") == 1);
    if (std::getenv("FGP_DRILL_PRINT"))
        std::printf("%s\n%s\n", rig.fh.files["/out/d.json"].data.c_str(),
                    rig.fh.files["/out/d.md"].data.c_str());

    /* A was intercepted: the library issued no INTERACT, and the host was told on then off */
    CHECK(rig.interact_performs() == 0);
    REQUIRE(rig.fh.intercept_calls.size() == 2);
    CHECK(rig.fh.intercept_calls[0] == 1);
    CHECK(rig.fh.intercept_calls[1] == 0);
}

TEST_CASE("drill choose: without the drill the same A does perform (the check bites)") {
    DrillRig rig("# fgps v1\nprofile fo2\nwait 1s\npress a\nwait 1s\nexit\n");
    CHECK(rig.run() == 0);
    CHECK(rig.interact_performs() >= 1);
    CHECK(rig.fh.intercept_calls.empty());
}

TEST_CASE("drill choose: wrong A and pad inputs are counted, value sets run back to back") {
    DrillRig rig(
        "# fgps v1\nprofile fo2\n"
        "drill choose row trials=4 block=2 values=default,walk-long seed=3 report=b\nexit\n");
    int wait = 0, wrong_done = 0, bot_press = 0;
    fgp_handle last_target = FGP_HANDLE_NONE;
    bool saw_long = false, saw_default_after = false;
    const int code = rig.run([&](uint64_t) {
        namespace d = fgp::harness::drill;
        const fgp_handle t = d::current_target(*rig.ctx);
        const int done = d::trials_done(*rig.ctx);
        const double look = fgp::tunables::get(*rig.ctx, "walk.lookahead_hexes", -1);
        if (done >= 2 && done < 4 && look == 6)
            saw_long = true;
        if (done >= 4 && look != 6 && look > 0)
            saw_default_after = true;
        if (t == FGP_HANDLE_NONE) {
            wait = 0;
            return;
        }
        if (t != last_target) {
            last_target = t;
            bot_press = 0;
        }
        if (++wait < 10 || fgp::device::script::pending(*rig.ctx) > 0)
            return;
        wait = 0;
        const fgp_handle f = fgp::world::focus::info(*rig.ctx).handle;
        if (f != t && done == 1 && !wrong_done) { /* trial 2: A on the wrong thing first */
            wrong_done = 1;
            fgp::device::script::press(*rig.ctx, FGP_BTN_SOUTH);
        } else if (f == t || ++bot_press > 12) {
            fgp::device::script::press(*rig.ctx, FGP_BTN_SOUTH);
        } else {
            fgp::device::script::press(*rig.ctx, FGP_BTN_DPAD_RIGHT);
        }
    });
    CHECK(code == 0);
    cJSON *j = rig.report("/out/b.json");
    const cJSON *rows = item(j, "rows");
    REQUIRE(cJSON_GetArraySize(rows) == 8);
    const char *order[] = {"default", "default", "walk-long", "walk-long",
                           "default", "default", "walk-long", "walk-long"};
    for (int i = 0; i < 8; ++i)
        CHECK(std::string(item(cJSON_GetArrayItem(rows, i), "set")->valuestring) == order[i]);
    /* trial numbers count within the set */
    CHECK(item(cJSON_GetArrayItem(rows, 7), "trial")->valuedouble == 4);
    CHECK(item(cJSON_GetArrayItem(rows, 7), "block")->valuedouble == 1);
    /* the sets are compared side by side per method */
    const cJSON *cmp = item(j, "compare");
    const cJSON *step = item(cmp, "step");
    const cJSON *autoc = item(cmp, "auto");
    CHECK((step || autoc));
    /* the tunables followed the blocks and are back to what they were */
    CHECK(saw_long);
    CHECK(saw_default_after);
    CHECK(fgp::tunables::get(*rig.ctx, "walk.lookahead_hexes", -1) != 6);
    /* exactly one wrong A, if the focus was not already on that target */
    double wrong = 0;
    const cJSON *r = nullptr;
    cJSON_ArrayForEach(r, rows) wrong += item(r, "wrong_a")->valuedouble;
    CHECK(wrong == wrong_done);
    CHECK(wrong_done == 1);
    CHECK(rig.interact_performs() == 0);
    const cJSON *sets = item(j, "sets");
    REQUIRE(cJSON_GetArraySize(sets) == 2);
    const cJSON *ov = item(cJSON_GetArrayItem(sets, 1), "session_overrides");
    CHECK(item(ov, "walk.lookahead_hexes")->valuedouble == 6);
    cJSON_Delete(j);
}

TEST_CASE("drill choose: bad arguments are script errors") {
    for (const char *bad :
         {"drill choose nowhere", "drill verb sparse", "drill choose sparse trials=0",
          "drill choose sparse block=9 trials=3", "drill choose sparse bot=maybe"}) {
        DrillRig rig(std::string("# fgps v1\nprofile fo2\n") + bad + "\nexit\n");
        CHECK_MESSAGE(rig.run() == 2, bad);
    }
}

TEST_CASE("drill choose: an unknown value set fails the drill, not a trial") {
    DrillRig rig("# fgps v1\nprofile fo2\ndrill choose sparse trials=2 values=no-such-preset "
                 "report=u\nexit\n");
    CHECK(rig.run() == 1);
    CHECK(rig.fh.intercept_calls.empty());
}

TEST_CASE("drill choose: an empty scene fails after the wait instead of hanging") {
    DrillRig rig(
        "# fgps v1\nprofile fo2\ntimeout 120s\ndrill choose sparse trials=1 report=e\nexit\n");
    rig.fh.objects.clear();
    CHECK(rig.run() == 1);
    cJSON *j = rig.report("/out/e.json");
    CHECK(std::string(item(j, "status")->valuestring) == "failed");
    cJSON_Delete(j);
    REQUIRE(rig.fh.intercept_calls.size() == 2);
    CHECK(rig.fh.intercept_calls[1] == 0);
}

TEST_CASE("drill choose: the arrow is drawn (lines), there is no stick-driven marker") {
    DrillRig rig(
        "# fgps v1\nprofile fo2\ndrill choose sparse trials=1 bot=on seed=2 report=a\nexit\n");
    int lines_seen = 0;
    const int code = rig.run([&](uint64_t) {
        const fgp_draw_list *dl = fgp_get_draw_list(rig.ctx);
        for (int i = 0; i < dl->cmd_count; ++i)
            if (dl->cmds[i].op == FGP_DRAW_LINE || dl->cmds[i].op == FGP_DRAW_POLYLINE)
                ++lines_seen;
    });
    CHECK(code == 0);
    CHECK(lines_seen > 0);
}

TEST_CASE("drill choose: human=on lets a real pad choose, and the script device returns after") {
    DrillRig rig("# fgps v1\nprofile fo2\ndrill choose sparse trials=3 human=on seed=5 report=h\n"
                 "press b\nexit\n");
    fgp_device_state pad;
    std::memset(&pad, 0, sizeof pad);
    pad.struct_size = sizeof pad;
    pad.connected = 1;
    pad.family = FGP_FAMILY_XBOX;
    int wait = 0, phase = 0;
    fgp_handle last = FGP_HANDLE_NONE;
    const int code = rig.run([&](uint64_t) {
        namespace d = fgp::harness::drill;
        const fgp_handle t = d::current_target(*rig.ctx);
        pad.buttons = 0;
        if (t != FGP_HANDLE_NONE && !fgp::device::script::active(*rig.ctx)) {
            if (t != last) {
                last = t;
                wait = 0;
            }
            if (++wait % 12 == 0) { /* one real press every 12 polls: A when on the thing */
                const fgp_handle f = fgp::world::focus::info(*rig.ctx).handle;
                pad.buttons = 1u << (f == t ? FGP_BTN_SOUTH : FGP_BTN_DPAD_RIGHT);
                phase = 1;
            }
        }
        fgp_feed_device(rig.ctx, 0, &pad);
    });
    CHECK(code == 0);
    CHECK(phase == 1);
    cJSON *j = rig.report("/out/h.json");
    CHECK(item(j, "trials_done")->valuedouble == 3);
    CHECK(cJSON_IsTrue(item(j, "human")));
    cJSON_Delete(j);
    CHECK(rig.interact_performs() == 0);
}
