/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* R02: walk_route (route files, the mechanical walk report on the HexWorld fake) and the live
 * choose_audit (FakeHost scene through the script device). Mechanics only. */

#include "doctest.h"

#include "bind_rig.h"
#include "cJSON.h"
#include "core/ctx_internal.h"
#include "fake_host/hex_world.h"
#include "fallout_gamepad/fallout_gamepad.h"
#include "harness/route.h"
#include "harness/runner.h"
#include "world/focus.h"
#include "world/geometry.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>

namespace h = fgp::harness;

namespace {

const char kScript[] = "/scripts/r02.fgps";

/* With FGP_TEST_RESULT_DIR set, the reports are also written there for the schema checks. */
void export_file(const std::string &name, const std::string &data) {
    const char *dir = std::getenv("FGP_TEST_RESULT_DIR");
    if (!dir || !*dir)
        return;
    std::ofstream f(std::string(dir) + "/" + name, std::ios::binary);
    f << data;
}

cJSON *parse_file(fgp_test::FakeHost &fh, const std::string &path) {
    auto it = fh.files.find(path);
    REQUIRE_MESSAGE(it != fh.files.end(), path);
    cJSON *j = cJSON_Parse(it->second.data.c_str());
    REQUIRE(j);
    return j;
}

double num(const cJSON *j, const char *a, const char *b = nullptr, const char *c = nullptr) {
    const cJSON *v = cJSON_GetObjectItem(j, a);
    if (b)
        v = v ? cJSON_GetObjectItem(v, b) : nullptr;
    if (c)
        v = v ? cJSON_GetObjectItem(v, c) : nullptr;
    REQUIRE_MESSAGE(cJSON_IsNumber(v), a);
    return v->valuedouble;
}

/* HexWorld + a script: the walk module and the runner together, as in the game. */
struct RouteRig {
    fgp_test::HexWorld w{60, 60};
    fgp_ctx *ctx = nullptr;
    uint64_t t_ms = 0;

    RouteRig(const std::string &script, const std::string &route) {
        w.place(w.tile(30, 30));
        w.set_file(kScript, script, 1);
        w.set_file("/scripts/routes/r.json", route, 1);
        fgp_host hh = w.host();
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
    ~RouteRig() { fgp_destroy(ctx); }

    int run(int max_ticks = 20000) {
        for (int i = 0; i < max_ticks; ++i) {
            t_ms += 16;
            w.now_ms = double(t_ms);
            fgp_tick(ctx, t_ms * 1000);
            fgp_safe_point(ctx, FGP_PHASE_WORLD);
            w.advance(16);
            if (!w.exit_codes.empty())
                return w.exit_codes.back();
        }
        return -1;
    }
};

const char kRoute[] = R"({
  "format": "fgp-route", "version": 1, "name": "hexworld", "profile": "fo2",
  "map": "hexworld", "save": "none", "start_tile": 1830,
  "legs": [
    {"label": "east, walk", "stick": [0.5, 0], "ms": 1200},
    {"settle": 3000},
    {"repeat": 2, "legs": [
      {"label": "west, run", "stick": [-1, 0], "ms": 700},
      {"label": "turn north", "stick": [0, -1], "ms": 700},
      {"settle": 3000}
    ]},
    {"label": "steady south-east", "stick": [0.7, 0.7], "ms": 2500},
    {"settle": 3000},
    {"wait": 100}
  ]
})";

} // namespace

/* ---------------------------------------------------------------- route files */

TEST_CASE("route: parse, repeats expanded, labels kept") {
    h::Route r;
    std::string err;
    REQUIRE_MESSAGE(h::parse_route(kRoute, sizeof kRoute - 1, &r, &err), err);
    CHECK(r.name == "hexworld");
    CHECK(r.start_tile == 1830);
    REQUIRE(r.legs.size() == 11);
    CHECK(r.legs[0].kind == h::RouteLeg::Kind::Stick);
    CHECK(r.legs[0].x == doctest::Approx(0.5));
    CHECK(r.legs[0].us == 1200000);
    CHECK(r.legs[1].kind == h::RouteLeg::Kind::Settle);
    CHECK(r.legs[2].label == "west, run");
    CHECK(r.legs[5].label == "west, run");
    CHECK(r.legs[10].kind == h::RouteLeg::Kind::Wait);
}

TEST_CASE("route: malformed files are refused with a reason") {
    const char *bad[] = {
        "[]",
        R"({"format":"fgp-route","version":2,"name":"x","legs":[{"wait":1}]})",
        R"({"format":"fgp-route","version":1,"legs":[{"wait":1}]})",
        R"({"format":"fgp-route","version":1,"name":"x","legs":[]})",
        R"({"format":"fgp-route","version":1,"name":"x","legs":[{"stick":[2,0],"ms":5}]})",
        R"({"format":"fgp-route","version":1,"name":"x","legs":[{"stick":[1,0]}]})",
        R"({"format":"fgp-route","version":1,"name":"x","legs":[{"wait":1,"settle":2}]})",
        R"({"format":"fgp-route","version":1,"name":"x","legs":[{"repeat":0,"legs":[{"wait":1}]}]})",
        R"({"format":"fgp-route","version":1,"name":"x","legs":[{"repeat":1000,"legs":[{"repeat":1000,"legs":[{"wait":1}]}]}]})",
    };
    for (const char *b : bad) {
        h::Route r;
        std::string err;
        CHECK_MESSAGE(!h::parse_route(b, std::strlen(b), &r, &err), b);
        CHECK(!err.empty());
    }
}

TEST_CASE("route: dist is min / lower median / max / mean") {
    const h::Dist d = h::dist({3, 1, 2, 10});
    CHECK(d.n == 4);
    CHECK(d.min == 1);
    CHECK(d.median == 2);
    CHECK(d.max == 10);
    CHECK(d.mean == doctest::Approx(4));
    CHECK(h::dist({}).n == 0);
}

/* ---------------------------------------------------------------- walk_route on HexWorld */

TEST_CASE("walk_route: the report of a clean route on HexWorld") {
    RouteRig rig("# fgps v1\nprofile fo2\npreset walk-short\nwalk_route routes/r.json\nexit\n",
                 kRoute);
    CHECK(rig.run() == 0);
    cJSON *j = parse_file(rig.w, "/out/route-hexworld-walk-short.json");
    CHECK(rig.w.files.count("/out/route-hexworld-walk-short.md") == 1);
    export_file("route-hexworld.json", rig.w.files["/out/route-hexworld-walk-short.json"].data);
    CHECK(std::string(cJSON_GetObjectItem(j, "format")->valuestring) == "fgp-route-report");
    CHECK(std::string(cJSON_GetObjectItem(j, "preset")->valuestring) == "walk-short");
    CHECK(cJSON_IsTrue(cJSON_GetObjectItem(j, "completed")));
    CHECK(num(j, "legs_run") == 11);
    CHECK(num(j, "actual_start_tile") == rig.w.tile(30, 30));
    CHECK(num(j, "tunables", "walk.lookahead_hexes") == 3);
    CHECK(num(j, "defects", "bounds_violations") == 0);
    CHECK(num(j, "defects", "stuck") == 0);
    CHECK(num(j, "path_requests", "accepted") > 0);
    CHECK(num(j, "path_requests", "refused") == 0);
    /* four releases: east, 2 x north, south-east; all overshoot trials settled */
    CHECK(num(j, "overshoot_hexes", "all", "n") == 4);
    CHECK(num(j, "overshoot_hexes", "all", "max") <= 1);
    CHECK(num(j, "overshoot_hexes", "run", "n") >= 2);
    /* latency: from rest (east, west x2, south-east) and the turns to north */
    CHECK(num(j, "latency_ms", "from_rest", "n") >= 3);
    CHECK(num(j, "latency_ms", "turn", "n") >= 1);
    CHECK(num(j, "latency_ms", "from_rest", "max") < 1000);
    CHECK(num(j, "restarts", "steady_legs") == 1);
    CHECK(num(j, "restarts", "hexes") > 0);
    CHECK(num(j, "exits", "map_changes") == 0);
    CHECK(num(j, "hitches", "count") == 0); /* fixed 16 ms ticks */
    const cJSON *legs = cJSON_GetObjectItem(j, "legs");
    REQUIRE(cJSON_GetArraySize(legs) == 11);
    CHECK(num(cJSON_GetArrayItem(legs, 0), "hexes") > 0);
    cJSON_Delete(j);
}

TEST_CASE("walk_route: the report carries motion and camera sections on HexWorld") {
    const char *script = "# fgps v1\nprofile fo2\npreset walk-short\nwalk_route routes/r.json "
                         "report=t\nexit\n";
    int drops_on = -1, replaced_on = -1;
    for (const bool stand : {true, false}) {
        CAPTURE(stand);
        RouteRig rig(script, kRoute);
        rig.w.stand_on_replace = stand;
        CHECK(rig.run() == 0);
        cJSON *j = parse_file(rig.w, "/out/t.json");
        if (stand)
            export_file("route-hexworld-trace.json", rig.w.files["/out/t.json"].data);
        CHECK(rig.w.files.count("/out/t.trace.csv") == 1);
        const cJSON *mo = cJSON_GetObjectItem(j, "motion");
        REQUIRE(mo);
        CHECK(cJSON_IsTrue(cJSON_GetObjectItem(mo, "available")));
        CHECK(num(j, "motion", "shown_samples") > 0);
        CHECK(num(j, "motion", "unshown_samples") == 0);
        CHECK(num(j, "motion", "hexes") > 0);
        const cJSON *pd = cJSON_GetObjectItem(mo, "pose_drops");
        REQUIRE(pd);
        CHECK(num(pd, "steady_hexes") == num(j, "restarts", "hexes"));
        const int replaced = rig.w.replaced;
        if (stand) {
            /* the route re-issues over running moves; each one shows one standing frame */
            CHECK(replaced > 0);
            CHECK(num(pd, "events") == replaced);
            CHECK(num(pd, "frames") == replaced);
            CHECK(num(pd, "by_cause", "reissue") == replaced);
            CHECK(num(pd, "steady_by_cause", "reissue") == num(pd, "steady_events"));
            CHECK(replaced <= num(j, "restarts", "all_restarts"));
            drops_on = int(num(pd, "events"));
            replaced_on = replaced;
        } else {
            CHECK(num(pd, "events") == 0);
            CHECK(num(pd, "steady_events") == 0);
        }
        /* the camera follows in whole steps, one per frame at most; HexWorld never scrolls by
         * itself */
        const cJSON *ca = cJSON_GetObjectItem(j, "camera");
        REQUIRE(ca);
        const cJSON *hist = cJSON_GetObjectItem(ca, "step_histogram");
        REQUIRE(cJSON_GetArraySize(hist) == 4);
        CHECK(cJSON_GetArrayItem(hist, 0)->valuedouble > 0);
        CHECK(num(j, "camera", "multi_step") == 0);
        CHECK(num(j, "camera", "foreign") == 0);
        CHECK(num(j, "camera", "after_release") == 0);
        const std::string md = rig.w.files["/out/t.md"].data;
        CHECK(md.find("| Pose drops per 20 hexes (steady legs) |") != std::string::npos);
        CHECK(md.find("| Camera steps per frame 0/1/2/3+ |") != std::string::npos);
        cJSON_Delete(j);
    }
    CHECK(drops_on == replaced_on);
}

TEST_CASE("walk_route: trace_csv=off writes no CSV; a host without player.pose reports n/a") {
    RouteRig rig("# fgps v1\nprofile fo2\nwalk_route routes/r.json report=n trace_csv=off\nexit\n",
                 R"({"format":"fgp-route","version":1,"name":"n",
                     "legs":[{"stick":[1,0],"ms":600},{"settle":2000}]})");
    rig.w.pose_queries = false;
    CHECK(rig.run() == 0);
    CHECK(rig.w.files.count("/out/n.trace.csv") == 0);
    cJSON *j = parse_file(rig.w, "/out/n.json");
    export_file("route-hexworld-nopose.json", rig.w.files["/out/n.json"].data);
    const cJSON *mo = cJSON_GetObjectItem(j, "motion");
    CHECK(cJSON_IsFalse(cJSON_GetObjectItem(mo, "available")));
    CHECK(cJSON_IsNull(cJSON_GetObjectItem(mo, "pose_drops")));
    CHECK(rig.w.files["/out/n.md"].data.find("n/a") != std::string::npos);
    cJSON_Delete(j);
}

TEST_CASE("walk_route: a player who never moves is a stuck defect (exit 1)") {
    RouteRig rig("# fgps v1\nprofile fo2\nwalk_route routes/r.json report=stuck\nexit\n",
                 R"({"format":"fgp-route","version":1,"name":"s",
                     "legs":[{"stick":[1,0],"ms":2000},{"settle":500}]})");
    rig.w.move_result_override = 1; /* accepted, but the player never takes a step */
    CHECK(rig.run() == 1);
    cJSON *j = parse_file(rig.w, "/out/stuck.json");
    CHECK(num(j, "defects", "stuck_deflected") >= 1);
    const cJSON *ev = cJSON_GetArrayItem(
        cJSON_GetObjectItem(cJSON_GetObjectItem(j, "defects"), "stuck_events"), 0);
    REQUIRE(ev);
    CHECK(std::string(cJSON_GetObjectItem(ev, "kind")->valuestring) == "deflected");
    CHECK(num(ev, "leg") == 1);
    CHECK(num(ev, "tile") == rig.w.tile(30, 30));
    cJSON_Delete(j);
}

TEST_CASE("walk_route: a frame outside the scroll area is a bounds defect") {
    RouteRig rig("# fgps v1\nprofile fo2\nwalk_route routes/r.json report=b\nexit\n",
                 R"({"format":"fgp-route","version":1,"name":"b",
                     "legs":[{"stick":[1,0],"ms":600},{"settle":2000}]})");
    rig.w.set_blocker(rig.w.tile(30, 30)); /* the player already stands outside */
    CHECK(rig.run() == 1);
    cJSON *j = parse_file(rig.w, "/out/b.json");
    CHECK(num(j, "defects", "bounds_violations") > 0);
    const cJSON *bt = cJSON_GetObjectItem(cJSON_GetObjectItem(j, "defects"), "bounds_tiles");
    REQUIRE(cJSON_GetArraySize(bt) >= 1);
    CHECK(cJSON_GetArrayItem(bt, 0)->valueint == rig.w.tile(30, 30));
    cJSON_Delete(j);
}

TEST_CASE("walk_route: an unreadable or malformed route is a failure, not a hang") {
    RouteRig rig("# fgps v1\nprofile fo2\nwalk_route routes/missing.json\nexit\n", "{}");
    CHECK(rig.run(200) == 1);
}

/* ---------------------------------------------------------------- live choose_audit */

namespace {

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

struct AuditRig {
    fgp_test::FakeHost fh;
    fgp_ctx *ctx = nullptr;
    uint64_t t_ms = 0;
    /* `extra` more things beyond the five, spread round the player */
    explicit AuditRig(const std::string &script, int extra = 0) {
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
        for (int i = 0; i < extra; ++i) {
            fgp_test::FakeObject f;
            const std::string n = "Box " + std::to_string(i + 1);
            f.obj = thing(hd++, 55 + i * 47.0, 70 + 12 * i, 2 + i % 5, n.c_str());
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
    ~AuditRig() { fgp_destroy(ctx); }
    /* `each(t_ms)` runs before every tick */
    template <class F> int run(F each, int max_ticks = 40000) {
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
};

} // namespace

TEST_CASE("choose_audit: every gate passes on a static scene, report written") {
    AuditRig rig("# fgps v1\nprofile fo2\nchoose_audit report=a still=3s\nexit\n");
    CHECK(rig.run() == 0);
    cJSON *j = parse_file(rig.fh, "/out/a.json");
    export_file("choose-audit-live.json", rig.fh.files["/out/a.json"].data);
    CHECK(cJSON_IsTrue(cJSON_GetObjectItem(j, "pass")));
    CHECK(cJSON_IsTrue(cJSON_GetObjectItem(j, "live")));
    CHECK(num(j, "candidates") == 5);
    CHECK(num(j, "still_s") == 3);
    CHECK(num(j, "data", "pages") == 1);
    CHECK(num(j, "data", "pointed_choices") == 5);
    CHECK(num(j, "data", "pointed_choices_ok") == 5);
    CHECK(num(j, "data", "steps_max") >= 1);
    for (const char *g : {"stepping", "pointing", "highlight", "still", "drawn"})
        CHECK_MESSAGE(cJSON_IsTrue(cJSON_GetObjectItem(
                          cJSON_GetObjectItem(cJSON_GetObjectItem(j, "gates"), g), "pass")),
                      g);
    cJSON_Delete(j);
}

TEST_CASE("choose_audit: pages beyond the first are swept and chosen too") {
    AuditRig rig("# fgps v1\nprofile fo2\nchoose_audit report=p still=1s\nexit\n");
    REQUIRE(fgp_tunable_set(rig.ctx, "select.max_slots", 4) == FGP_OK);
    CHECK(rig.run() == 0);
    cJSON *j = parse_file(rig.fh, "/out/p.json");
    CHECK(cJSON_IsTrue(cJSON_GetObjectItem(j, "pass")));
    CHECK(num(j, "data", "pages") == 2);
    CHECK(num(j, "data", "pointed_choices_ok") == 5);
    CHECK(num(j, "data", "share_beyond_first_page") == doctest::Approx(0.2));
    cJSON_Delete(j);
}

TEST_CASE("choose_audit: a third page is reached with two page presses") {
    /* R02 live Row and Crowd scenes: three pages, and the second press was lost */
    AuditRig rig("# fgps v1\nprofile fo2\nchoose_audit report=p still=1s\nexit\n", 5);
    REQUIRE(fgp_tunable_set(rig.ctx, "select.max_slots", 4) == FGP_OK);
    CHECK(rig.run() == 0);
    cJSON *j = parse_file(rig.fh, "/out/p.json");
    CHECK(cJSON_IsTrue(cJSON_GetObjectItem(j, "pass")));
    CHECK(num(j, "data", "pages") == 3);
    CHECK(num(j, "data", "pointed_choices_ok") == 10);
    cJSON_Delete(j);
}

TEST_CASE("choose_audit: a thing that walks off during its sweep is a note, not a failure") {
    /* R02 live Stacked scene: a ghoul left the set mid-sweep (the browser drops it for that LB
     * hold) and came back */
    AuditRig rig("# fgps v1\nprofile fo2\nchoose_audit report=w still=1s\nexit\n");
    int browse_ticks = 0;
    std::vector<fgp_test::FakeObject> away;
    const int code = rig.run([&](uint64_t) {
        if (fgp::world::focus::info(*rig.ctx).browsing)
            ++browse_ticks;
        if (browse_ticks == 20 && away.empty()) /* the first sweep is under way */
            for (size_t i = 0; i < rig.fh.objects.size(); ++i)
                if (std::strcmp(rig.fh.objects[i].obj.name, "Shelf") == 0) {
                    away.push_back(rig.fh.objects[i]);
                    rig.fh.objects.erase(rig.fh.objects.begin() + long(i));
                }
        if (browse_ticks == 60 && !away.empty()) {
            rig.fh.objects.push_back(away.back());
            away.clear();
            browse_ticks = 61;
        }
    });
    CHECK(code == 0);
    cJSON *j = parse_file(rig.fh, "/out/w.json");
    CHECK(cJSON_IsTrue(cJSON_GetObjectItem(j, "pass")));
    char *txt = cJSON_PrintUnformatted(cJSON_GetObjectItem(j, "notes"));
    CHECK(std::string(txt).find("Shelf") != std::string::npos);
    std::free(txt);
    CHECK(num(j, "data", "pointed_choices_ok") == 5);
    cJSON_Delete(j);
}

TEST_CASE("choose_audit: a focus that changes with no input fails the still gate") {
    AuditRig rig("# fgps v1\nprofile fo2\nchoose_audit report=s still=4s\nexit\n");
    /* the focused thing (the automatic focus: the nearest, Crate) vanishes during the still
       phase: the focus moves with nobody touching the pad */
    bool removed = false;
    const int code = rig.run([&](uint64_t t) {
        if (!removed && t > 4000) {
            removed = true;
            for (size_t i = 0; i < rig.fh.objects.size(); ++i)
                if (std::strcmp(rig.fh.objects[i].obj.name, "Crate") == 0)
                    rig.fh.objects.erase(rig.fh.objects.begin() + long(i));
        }
    });
    CHECK(code == 1);
    cJSON *j = parse_file(rig.fh, "/out/s.json");
    CHECK(!cJSON_IsTrue(cJSON_GetObjectItem(j, "pass")));
    CHECK(!cJSON_IsTrue(cJSON_GetObjectItem(
        cJSON_GetObjectItem(cJSON_GetObjectItem(j, "gates"), "still"), "pass")));
    CHECK(num(j, "data", "still_focus_changes") >= 1);
    cJSON_Delete(j);
}

TEST_CASE("walk: with seamless and stand_on_replace, a route of re-issues shows no stand") {
    /* stand_on_replace models the engine's stand at a plain re-issue (T3.1 §2); a seamless host
     * continues the running move instead */
    for (const bool seamless : {true, false}) {
        CAPTURE(seamless);
        const std::string script = std::string("# fgps v1\nprofile fo2\n") +
                                   (seamless ? "preset walk-seamless\n" : "") +
                                   "walk_route routes/r.json report=s trace_csv=off\nexit\n";
        RouteRig rig(script, kRoute);
        rig.w.stand_on_replace = true;
        rig.w.seamless_supported = true;
        CHECK(rig.run() == 0);
        cJSON *j = parse_file(rig.w, "/out/s.json");
        const cJSON *pd = cJSON_GetObjectItem(cJSON_GetObjectItem(j, "motion"), "pose_drops");
        REQUIRE(pd);
        CHECK(rig.w.replaced > 0);
        if (seamless) {
            CHECK(rig.w.seamless_replaced == rig.w.replaced);
            CHECK(num(pd, "events") == 0);
            CHECK(num(pd, "by_cause", "reissue") == 0);
        } else {
            CHECK(rig.w.seamless_replaced == 0);
            CHECK(num(pd, "events") == rig.w.replaced);
            CHECK(num(pd, "by_cause", "reissue") == rig.w.replaced);
        }
        cJSON_Delete(j);
    }
}
