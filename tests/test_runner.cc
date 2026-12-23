/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Harness runner against FakeHost (L12). */

#include "doctest.h"

#include "cJSON.h"
#include "core/ctx_internal.h"
#include "device/device.h"
#include "device/script.h"
#include "fake_host/fake_host.h"
#include "fallout_gamepad/fallout_gamepad.h"
#include "harness/runner.h"
#include "overlay_test_util.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

using namespace fgp_test;

namespace {

constexpr uint64_t kPoll = 16000;
const char kScript[] = "/scripts/t.fgps";

/* With FGP_TEST_RESULT_DIR set, every result.json produced here is also written to that
   directory, so ctest can validate it against data/schema/result.schema.json. */
void export_result(const std::string &name, const std::string &json) {
    const char *dir = std::getenv("FGP_TEST_RESULT_DIR");
    if (!dir || !*dir)
        return;
    std::ofstream f(std::string(dir) + "/" + name + ".json", std::ios::binary);
    f << json;
}

struct Rig {
    FakeHost fh;
    fgp_ctx *ctx = nullptr;
    uint64_t now = 0;
    int polls = 0;
    std::string name;

    Rig(const std::string &case_name, const std::string &script, const char *dump_dir = "/out",
        uint32_t flags = FGP_IF_HARNESS_EXIT | FGP_IF_DISABLE_REAL_DEVICES)
        : name(case_name) {
        fh.set_file(kScript, script, 1);
        fh.keys["escape"] = 27;
        fh.actions["quickload"] = 9;
        fh.screen_tag = "mainmenu";
        fgp_host h = fh.host();
        fgp_init init;
        fgp_init_defaults(&init);
        init.profile = "fo2";
        init.script_path = kScript;
        init.dump_dir = dump_dir;
        init.flags = flags;
        ctx = fgp_create(&h, &init);
        REQUIRE(ctx);
        REQUIRE(fgp_register_condition(ctx, "combat", 1) == FGP_OK);
        REQUIRE(fgp_register_condition(ctx, "dialog", 2) == FGP_OK);
    }
    ~Rig() {
        fgp_destroy(ctx);
        auto it = fh.files.find("/out/result.json");
        if (it != fh.files.end())
            export_result(name, it->second.data);
    }

    void poll() {
        now += kPoll;
        fgp_tick(ctx, now);
        fgp_safe_point(ctx, FGP_PHASE_WORLD);
        ++polls;
    }
    /* Poll until the script asked to exit (or max polls); the exit code, or -1. */
    int run(int max_polls = 2000) {
        for (int i = 0; i < max_polls && fh.exit_codes.empty(); ++i)
            poll();
        return fh.exit_codes.empty() ? -1 : fh.exit_codes.back();
    }
    std::string file(const std::string &path) {
        auto it = fh.files.find(path);
        return it == fh.files.end() ? std::string() : it->second.data;
    }
    cJSON *result() {
        cJSON *j = cJSON_Parse(file("/out/result.json").c_str());
        REQUIRE_MESSAGE(j, "result.json missing or not JSON");
        return j;
    }
};

const cJSON *get(const cJSON *o, const char *k) {
    return cJSON_GetObjectItemCaseSensitive(o, k);
}

std::string str(const cJSON *o, const char *k) {
    const cJSON *v = get(o, k);
    return cJSON_IsString(v) ? v->valuestring : std::string();
}

double num(const cJSON *o, const char *k) {
    const cJSON *v = get(o, k);
    return cJSON_IsNumber(v) ? v->valuedouble : -999;
}

bool contains(const std::string &s, const std::string &sub) {
    return s.find(sub) != std::string::npos;
}

} // namespace

TEST_CASE("runner: wait_until succeeds on a condition flip; pass is exit 0") {
    Rig rig("wait-until-pass", "# fgps v1\n"
                               "profile fo2\n"
                               "wait_until conditions.combat=true 2s\n"
                               "expect conditions=combat,!dialog screen=mainmenu\n"
                               "exit\n");
    CHECK(fgp_harness_running(rig.ctx) == 1);
    for (int i = 0; i < 10; ++i)
        rig.poll();
    CHECK(rig.fh.exit_codes.empty());
    CHECK(fgp_harness_running(rig.ctx) == 1);
    rig.fh.state.conditions = 1; /* combat */
    CHECK(rig.run() == 0);
    CHECK(rig.polls == 11); /* noticed on the very poll that flipped */
    CHECK(fgp_harness_running(rig.ctx) == 0);
    CHECK(fgp::harness::exit_code(*rig.ctx) == 0);
    CHECK(std::string(fgp::harness::status(*rig.ctx)) == "pass");

    cJSON *r = rig.result();
    CHECK(str(r, "status") == "pass");
    CHECK(num(r, "exit_code") == 0);
    CHECK(cJSON_IsNull(get(r, "error")));
    CHECK(cJSON_GetArraySize(get(r, "failures")) == 0);
    const cJSON *cmds = get(get(r, "timings"), "commands");
    REQUIRE(cJSON_GetArraySize(cmds) == 4);
    const cJSON *wu = cJSON_GetArrayItem(cmds, 1);
    CHECK(num(wu, "line") == 3);
    CHECK(num(wu, "polls") == 10);
    CHECK(num(wu, "duration_ms") == doctest::Approx(160.0));
    cJSON_Delete(r);
}

TEST_CASE("runner: a failing expect gives exit 1 with line numbers, and the script goes on") {
    Rig rig("expect-fail", "expect screen=options\n"
                           "expect host.player_tile=-1 device.connected=true\n"
                           "expect conditions=combat\n"
                           "expect tunables.values.stick.l.deadzone>2 nosuch.path=1\n"
                           "dump end\n");
    CHECK(rig.run() == 1);
    cJSON *r = rig.result();
    CHECK(str(r, "status") == "fail");
    const cJSON *f = get(r, "failures");
    REQUIRE(cJSON_GetArraySize(f) == 4);
    const cJSON *f0 = cJSON_GetArrayItem(f, 0);
    CHECK(num(f0, "line") == 1);
    CHECK(str(f0, "command") == "expect screen=options");
    CHECK(str(f0, "message") == "expected screen=options, got \"mainmenu\"");
    CHECK(num(cJSON_GetArrayItem(f, 1), "line") == 3);
    CHECK(contains(str(cJSON_GetArrayItem(f, 1), "message"), "condition combat is not set"));
    /* a dotted tunable key resolves greedily; both failing predicates of one line are listed */
    CHECK(contains(str(cJSON_GetArrayItem(f, 2), "message"),
                   "expected tunables.values.stick.l.deadzone>2, got 0."));
    CHECK(contains(str(cJSON_GetArrayItem(f, 3), "message"), "nosuch.path is not in the state"));
    CHECK(num(cJSON_GetArrayItem(f, 3), "line") == 4);
    CHECK(!rig.file("/out/end.state.json").empty()); /* line 5 still ran */
    cJSON_Delete(r);
}

TEST_CASE("runner: a syntax error gives exit 2 on the first tick") {
    Rig rig("syntax-error", "press a\nfrobnicate\n");
    CHECK(rig.run(5) == 2);
    CHECK(rig.polls == 1);
    CHECK(rig.fh.key_events.empty());
    cJSON *r = rig.result();
    CHECK(str(r, "status") == "error");
    const cJSON *e = get(r, "error");
    CHECK(num(e, "line") == 2);
    CHECK(contains(str(e, "message"), "/scripts/t.fgps:2: unknown command 'frobnicate'"));
    cJSON_Delete(r);
}

TEST_CASE("runner: runtime script errors give exit 2") {
    struct Case {
        const char *script;
        int line;
        const char *message;
    };
    const Case cases[] = {
        {"profile fo1in2\n", 1, "script is for profile 'fo1in2', running 'fo2'"},
        {"press a\nkey nosuchkey\n", 2, "unknown key 'nosuchkey'"},
        {"host nosuchaction\n", 1, "unknown host action 'nosuchaction'"},
        {"preset no-such-preset\n", 1, "preset 'no-such-preset' not applied"},
        {"step\nwait_until conditions.flying=true 1s\n", 2, "unknown condition 'flying'"},
        {"expect conditions=combat,!nope\n", 1, "unknown condition 'nope'"},
    };
    for (const Case &c : cases) {
        CAPTURE(c.script);
        Rig rig("runtime-error", c.script);
        CHECK(rig.run() == 2);
        cJSON *r = rig.result();
        const cJSON *e = get(r, "error");
        CHECK(num(e, "line") == c.line);
        CHECK_MESSAGE(contains(str(e, "message"), c.message), str(e, "message"));
        cJSON_Delete(r);
    }
    SUBCASE("a missing script file") {
        Rig rig("missing-script", "");
        rig.fh.files.erase(kScript);
        /* the file was read at create time, so recreate the context without it */
        fgp_destroy(rig.ctx);
        rig.fh.files.erase("/out/result.json");
        fgp_host h = rig.fh.host();
        fgp_init init;
        fgp_init_defaults(&init);
        init.profile = "fo2";
        init.script_path = "/scripts/none.fgps";
        init.dump_dir = "/out";
        init.flags = FGP_IF_HARNESS_EXIT;
        rig.ctx = fgp_create(&h, &init);
        REQUIRE(rig.ctx);
        CHECK(rig.run() == 2);
        CHECK(contains(rig.file("/out/result.json"), "cannot read script /scripts/none.fgps"));
    }
}

TEST_CASE("runner: timeouts and watchdogs give exit 3") {
    SUBCASE("wait_until bound") {
        Rig rig("wait-until-timeout", "wait_until screen=options 200ms\nexit\n");
        CHECK(rig.run() == 3);
        /* entered on poll 1 (t = 16 ms); poll 14 (t = 224 ms) is the first past 216 ms */
        CHECK(rig.polls == 14);
        cJSON *r = rig.result();
        CHECK(str(r, "status") == "timeout");
        const cJSON *e = get(r, "error");
        CHECK(num(e, "line") == 1);
        CHECK(contains(str(e, "message"), "timed out after"));
        CHECK(contains(str(e, "message"), "expected screen=options, got \"mainmenu\""));
        cJSON_Delete(r);
    }
    SUBCASE("whole-script timeout") {
        Rig rig("script-timeout", "timeout 1s\nwait_until conditions.combat=true\n");
        CHECK(rig.run() == 3);
        CHECK(rig.now >= 1000000ull);
        CHECK(rig.now < 1000000ull + 2 * kPoll);
        CHECK(contains(rig.file("/out/result.json"), "script timeout after 1.0"));
        CHECK(contains(rig.file("/out/result.json"), "condition"));
    }
    SUBCASE("a host action with no safe point") {
        Rig rig("host-watchdog", "host quickload\n");
        int code = -1;
        for (int i = 0; i < 2000 && rig.fh.exit_codes.empty(); ++i) {
            rig.now += kPoll;
            fgp_tick(rig.ctx, rig.now); /* never fgp_safe_point */
        }
        if (!rig.fh.exit_codes.empty())
            code = rig.fh.exit_codes.back();
        CHECK(code == 3);
        CHECK(rig.fh.performs.empty());
        CHECK(contains(rig.file("/out/result.json"), "no fgp_safe_point"));
    }
    SUBCASE("destroyed mid-script: result says aborted, no exit request") {
        FakeHost fh;
        fh.set_file(kScript, "wait 10s\n", 1);
        fgp_host h = fh.host();
        fgp_init init;
        fgp_init_defaults(&init);
        init.profile = "fo2";
        init.script_path = kScript;
        init.dump_dir = "/out";
        init.flags = FGP_IF_HARNESS_EXIT;
        fgp_ctx *ctx = fgp_create(&h, &init);
        REQUIRE(ctx);
        fgp_tick(ctx, kPoll);
        fgp_destroy(ctx);
        CHECK(fh.exit_codes.empty());
        const std::string res = fh.files["/out/result.json"].data;
        CHECK(contains(res, "\"aborted\""));
        CHECK(contains(res, "\"exit_code\":\t3"));
        export_result("aborted", res);
    }
}

TEST_CASE("runner: pad input goes through the script device, one command at a time") {
    Rig rig("pad-input", "device playstation\n"
                         "press dpad_down 2\n"
                         "hold a 100ms\n"
                         "stick left 0 -1 50ms\n"
                         "trigger rt 1 50ms\n"
                         "exit\n");
    /* the script device gates out real pads */
    CHECK(fgp::device::script::active(*rig.ctx) == false); /* starts at the first tick */
    std::vector<uint32_t> buttons;
    std::vector<float> ly, rt;
    for (int i = 0; i < 400 && rig.fh.exit_codes.empty(); ++i) {
        rig.poll();
        const fgp::device::Input &in = fgp::device::input(*rig.ctx);
        buttons.push_back(in.buttons);
        ly.push_back(in.ly);
        rt.push_back(in.rt);
        if (i == 0) {
            CHECK(fgp::device::script::active(*rig.ctx));
            CHECK(in.family == FGP_FAMILY_PLAYSTATION);
        }
    }
    REQUIRE(!rig.fh.exit_codes.empty());
    CHECK(rig.fh.exit_codes.back() == 0);
    CHECK_FALSE(fgp::device::script::active(*rig.ctx)); /* ended with the script */

    const uint32_t down = 1u << FGP_BTN_DPAD_DOWN, a = 1u << FGP_BTN_SOUTH;
    /* poll 0 schedules; each tap is down for one poll, then up for one poll */
    REQUIRE(buttons.size() > 6);
    CHECK(buttons[0] == 0);
    CHECK(buttons[1] == down);
    CHECK(buttons[2] == 0);
    CHECK(buttons[3] == down);
    CHECK(buttons[4] == 0);
    /* the hold starts the poll after the second release and lasts 100 ms */
    int first_a = -1, a_polls = 0;
    for (size_t i = 0; i < buttons.size(); ++i)
        if (buttons[i] & a) {
            if (first_a < 0)
                first_a = static_cast<int>(i);
            ++a_polls;
        }
    CHECK(first_a == 5);
    CHECK(a_polls == 7); /* 100 ms / 16 ms per poll, rounded up */
    int ly_polls = 0, rt_polls = 0;
    for (size_t i = 0; i < ly.size(); ++i) {
        ly_polls += ly[i] < -0.9f;
        rt_polls += rt[i] > 0.9f;
    }
    CHECK(ly_polls == 4);
    CHECK(rt_polls == 4);
    CHECK(ly.back() == 0.0f);
    CHECK(rt.back() == 0.0f);
}

TEST_CASE("runner: nowait inputs overlap (K01)") {
    Rig rig("nowait", "trigger lt 1 200ms nowait\n"
                      "stick right 1 0 50ms\n"
                      "exit\n");
    int both = 0, lt_only = 0;
    for (int i = 0; i < 400 && rig.fh.exit_codes.empty(); ++i) {
        rig.poll();
        const fgp::device::Input &in = fgp::device::input(*rig.ctx);
        both += in.lt > 0.9f && in.rx > 0.9f;
        lt_only += in.lt > 0.9f && in.rx == 0.0f;
    }
    REQUIRE(!rig.fh.exit_codes.empty());
    CHECK(rig.fh.exit_codes.back() == 0);
    CHECK(both >= 3);    /* the stick ran while LT was held */
    CHECK(lt_only >= 6); /* and the stick command waited for LT before going on */
}

TEST_CASE("runner: key, host, dump, snapshot, step, wait") {
    Rig rig("commands", "key escape\n"
                        "key escape down\n"
                        "host quickload\n"
                        "dump mm\n"
                        "dump\n"
                        "snapshot ui mm\n"
                        "snapshot scene s1\n"
                        "wait 3 polls\n"
                        "wait 100ms\n"
                        "step 4\n"
                        "exit\n");
    rig.fh.host_json = "{\"game_mode\":1}";
    CHECK(rig.run() == 0);

    REQUIRE(rig.fh.key_events.size() == 3);
    CHECK(rig.fh.key_events[0].key == 27);
    CHECK(rig.fh.key_events[0].down);
    CHECK_FALSE(rig.fh.key_events[1].down);
    CHECK(rig.fh.key_events[2].down);

    REQUIRE(rig.fh.performs.size() == 1);
    CHECK(rig.fh.performs[0].cmd.type == FGP_CMD_HOST_ACTION);
    CHECK(rig.fh.performs[0].cmd.arg == 9);

    CHECK(contains(rig.file("/out/mm.state.json"), "\"screen_tag\":\t\"mainmenu\""));
    CHECK(contains(rig.file("/out/mm.state.json"), "\"harness\""));
    CHECK(rig.file("/out/mm.host.json") == "{\"game_mode\":1}");
    CHECK(!rig.file("/out/dump-01.state.json").empty());
    REQUIRE(rig.fh.captures.size() == 2);
    CHECK(rig.fh.captures[0] == "/out/mm.png");
    CHECK(rig.fh.capture_composited[0] == 1);
    CHECK(rig.fh.captures[1] == "/out/dump-01.png");
    CHECK(rig.fh.live_buffers == 0);

    cJSON *r = rig.result();
    /* snapshots: written once their module exists, a warning until then */
    for (const char *f : {"/out/mm.snapshot.json", "/out/s1.scene.json"}) {
        CAPTURE(f);
        const bool written = !rig.file(f).empty();
        const bool warned = contains(rig.file("/out/result.json"), "not available in this build");
        CHECK((written || warned));
    }
    const cJSON *files = get(r, "files");
    CHECK(cJSON_GetArraySize(files) >= 6);
    const cJSON *cmds = get(get(r, "timings"), "commands");
    REQUIRE(cJSON_GetArraySize(cmds) == 11);
    CHECK(num(cJSON_GetArrayItem(cmds, 2), "polls") == 1); /* host: queued, then performed */
    CHECK(num(cJSON_GetArrayItem(cmds, 7), "polls") == 3);
    CHECK(num(cJSON_GetArrayItem(cmds, 8), "polls") == 7); /* 100 ms */
    CHECK(num(cJSON_GetArrayItem(cmds, 9), "polls") == 3); /* stable on this poll + 3 more */
    cJSON_Delete(r);
}

TEST_CASE("runner: step waits for a stable screen") {
    Rig rig("step-stable", "step 3\nexpect screen=options\n");
    rig.poll();
    rig.fh.screen_tag = "options";
    rig.poll();
    rig.poll();
    CHECK(rig.fh.exit_codes.empty()); /* only 2 stable polls so far */
    rig.poll();
    REQUIRE(!rig.fh.exit_codes.empty());
    CHECK(rig.fh.exit_codes.back() == 0);
}

TEST_CASE("runner: preset, state JSON and the harness section") {
    Rig rig("preset", "preset walk-medium\n"
                      "expect tunables.preset=walk-medium modules.harness.line=2\n"
                      "expect harness.running=true device.script_active=true\n"
                      "exit\n");
    CHECK(rig.run() == 0);
    char *json = nullptr;
    REQUIRE(fgp_debug_state_json(rig.ctx, &json) == FGP_OK);
    const std::string s = json;
    fgp_free(json);
    CHECK(contains(s, "\"harness\":{\"running\":false,\"status\":\"pass\",\"exit_code\":0"));
    CHECK(contains(s, "\"log_tail\":["));
    CHECK(contains(s, "fgps: pass"));
}

TEST_CASE("runner: without FGP_IF_HARNESS_EXIT the script ends without an exit request") {
    Rig rig("no-exit-flag", "exit\n", "/out", 0);
    for (int i = 0; i < 5; ++i)
        rig.poll();
    CHECK(rig.fh.exit_codes.empty());
    CHECK(fgp::harness::exit_code(*rig.ctx) == 0);
    CHECK(!rig.file("/out/result.json").empty());
}

TEST_CASE("runner: no dump dir means no files, with one warning") {
    Rig rig("no-dump-dir", "dump a\ndump b\n", nullptr);
    CHECK(rig.run() == 0);
    CHECK(rig.fh.writes.empty());
    CHECK(rig.fh.captures.empty());
    int warnings = 0;
    for (const std::string &l : rig.fh.logs_at(FGP_LOG_WARN))
        warnings += contains(l, "no dump dir");
    CHECK(warnings == 1);
}

TEST_CASE("runner: no script means an idle harness") {
    FakeHost fh;
    fgp_host h = fh.host();
    fgp_init init;
    fgp_init_defaults(&init);
    fgp_ctx *ctx = fgp_create(&h, &init);
    REQUIRE(ctx);
    fgp_tick(ctx, 1000);
    CHECK(fgp_harness_running(ctx) == 0);
    CHECK(std::string(fgp::harness::status(*ctx)) == "idle");
    CHECK_FALSE(fgp::device::script::active(*ctx));
    fgp_destroy(ctx);
    CHECK(fh.writes.empty());
    CHECK(fgp_harness_running(nullptr) == 0);
}

namespace {

/* A FakeHost "walk": the player enters the given tiles, one per poll, while moving. */
struct FakeWalk {
    std::vector<int32_t> tiles;
    size_t next = 0;
    bool stop_requested = false;
    void step(FakeHost &fh) {
        if (next < tiles.size()) {
            fh.state.player_tile = tiles[next++];
            fh.state.player_flags = FGP_PF_MOVING;
            if (stop_requested) /* the stop lands on the next tile */
                next = tiles.size();
        } else {
            fh.state.player_flags = 0;
        }
    }
};

} // namespace

TEST_CASE("runner: move_to, stop_move, query_path and the walk trail (W01)") {
    Rig rig("walk-trail", "query_tile @32,0\n"
                          "query_path 13\n"
                          "move_to 13 run\n"
                          "wait_until harness.trail.count>=2 1s\n"
                          "stop_move\n"
                          "wait_until host.player_moving=false 1s\n"
                          "expect harness.trail.after_stop<=1 harness.trail.path_match=prefix\n"
                          "expect harness.path.reachable=true harness.path.length=4\n"
                          "expect harness.tile.tile=11 harness.tile.walkable=true\n"
                          "exit\n");
    rig.fh.state.player_tile = 10;
    rig.fh.hex_cols = 100;
    rig.fh.tiles[10] = FakeTile{336, 12, true, true, FGP_HANDLE_NONE};
    rig.fh.tiles[11] = FakeTile{368, 12, true, false, FGP_HANDLE_NONE};
    fgp_path p{};
    p.reachable = 1;
    p.length = 4;
    p.ap_cost = -1;
    p.tile_count = 4;
    p.tiles[0] = 11;
    p.tiles[1] = 12;
    p.tiles[2] = 113;
    p.tiles[3] = 13;
    rig.fh.paths[13] = p;

    FakeWalk walk;
    walk.tiles = {11, 12, 113, 13};
    bool moving = false;
    for (int i = 0; i < 500 && rig.fh.exit_codes.empty(); ++i) {
        rig.poll();
        for (const auto &pr : rig.fh.performs) {
            if (pr.cmd.type == FGP_CMD_MOVE_TO_TILE)
                moving = true;
            if (pr.cmd.type == FGP_CMD_STOP_MOVE)
                walk.stop_requested = true;
        }
        if (moving)
            walk.step(rig.fh);
    }
    REQUIRE(!rig.fh.exit_codes.empty());
    cJSON *r = rig.result();
    INFO(rig.file("/out/result.json"));
    CHECK(rig.fh.exit_codes.back() == 0);
    REQUIRE(rig.fh.performs.size() == 2);
    CHECK(rig.fh.performs[0].cmd.type == FGP_CMD_MOVE_TO_TILE);
    CHECK(rig.fh.performs[0].cmd.arg == 13);
    CHECK(rig.fh.performs[0].cmd.arg2 == 1);
    CHECK(rig.fh.performs[0].cmd.phases == (FGP_PHASE_WORLD | FGP_PHASE_COMBAT_TURN));
    CHECK(rig.fh.performs[1].cmd.type == FGP_CMD_STOP_MOVE);
    cJSON_Delete(r);

    char *json = nullptr;
    REQUIRE(fgp_debug_state_json(rig.ctx, &json) == FGP_OK);
    cJSON *st = cJSON_Parse(json);
    fgp_free(json);
    const cJSON *trail = get(get(get(st, "modules"), "harness"), "trail");
    CHECK(num(trail, "start") == 10);
    CHECK(num(trail, "count") == 3);
    CHECK(num(trail, "after_stop") == 1);
    CHECK(str(trail, "path_match") == "prefix");
    cJSON_Delete(st);
}

TEST_CASE("runner: walk trail path_match and refusals (W01)") {
    SUBCASE("a walk along the path, and one that leaves it") {
        for (const bool diverge : {false, true}) {
            CAPTURE(diverge);
            Rig rig(diverge ? "walk-diverged" : "walk-full",
                    std::string("query_path 12\n"
                                "move_to 12\n"
                                "wait_until host.player_tile=12 1s\n"
                                "expect harness.trail.stopped=false harness.trail.path_match=") +
                        (diverge ? "diverged" : "full") + "\nexit\n");
            rig.fh.state.player_tile = 10;
            fgp_path p{};
            p.reachable = 1;
            p.length = 2;
            p.tile_count = 2;
            p.tiles[0] = 11;
            p.tiles[1] = 12;
            rig.fh.paths[12] = p;
            const std::vector<int32_t> walked =
                diverge ? std::vector<int32_t>{11, 99, 12} : std::vector<int32_t>{11, 12};
            size_t next = 0;
            for (int i = 0; i < 300 && rig.fh.exit_codes.empty(); ++i) {
                rig.poll();
                if (!rig.fh.performs.empty() && next < walked.size())
                    rig.fh.state.player_tile = walked[next++];
            }
            REQUIRE(!rig.fh.exit_codes.empty());
            CHECK(rig.fh.exit_codes.back() == 0);
            INFO(rig.file("/out/result.json"));
        }
    }
    SUBCASE("a refused move is a failure") {
        Rig rig("walk-refused", "move_to 7\nexit\n");
        rig.fh.state.player_tile = 3;
        rig.fh.perform_result = 0;
        CHECK(rig.run() == 1);
        cJSON *r = rig.result();
        const cJSON *f = get(r, "failures");
        REQUIRE(cJSON_GetArraySize(f) == 1);
        CHECK(contains(str(cJSON_GetArrayItem(f, 0), "message"), "host refused move to tile 7"));
        cJSON_Delete(r);
    }
    SUBCASE("no tile under @DX,DY is a failure") {
        Rig rig("walk-no-tile", "move_to @0,-24\nexit\n");
        rig.fh.state.player_tile = 3; /* not in fh.tiles: query_tile fails */
        CHECK(rig.run() == 1);
        CHECK(rig.fh.performs.empty());
        cJSON *r = rig.result();
        CHECK(contains(rig.file("/out/result.json"), "no tile at @0,-24"));
        cJSON_Delete(r);
    }
}

TEST_CASE("runner: hold_with holds the button around its parts (P01)") {
    Rig rig("hold-with", "hold_with lb stick right 0 -1 160ms then press dpad_right\n"
                         "exit\n");
    std::vector<uint32_t> buttons;
    std::vector<float> ry;
    for (int i = 0; i < 400 && rig.fh.exit_codes.empty(); ++i) {
        rig.poll();
        const fgp::device::Input &in = fgp::device::input(*rig.ctx);
        buttons.push_back(in.buttons);
        ry.push_back(in.ry);
    }
    REQUIRE(!rig.fh.exit_codes.empty());
    CHECK(rig.fh.exit_codes.back() == 0);
    const uint32_t lb = 1u << FGP_BTN_LSHOULDER, right = 1u << FGP_BTN_DPAD_RIGHT;
    int lb_first = -1, lb_last = -1, st_first = -1, st_last = -1, dp_first = -1;
    for (size_t i = 0; i < buttons.size(); ++i) {
        const int n = static_cast<int>(i);
        if (buttons[i] & lb) {
            if (lb_first < 0)
                lb_first = n;
            lb_last = n;
        }
        if (ry[i] < -0.9f) {
            if (st_first < 0)
                st_first = n;
            st_last = n;
        }
        if ((buttons[i] & right) && dp_first < 0)
            dp_first = n;
    }
    REQUIRE(lb_first >= 0);
    REQUIRE(st_first >= 0);
    REQUIRE(dp_first >= 0);
    /* LB first, the stick while LB is down, then the D-pad, LB released last */
    CHECK(lb_first < st_first);
    CHECK(st_last < dp_first);
    CHECK(dp_first <= lb_last);
    CHECK((buttons[size_t(dp_first)] & lb) != 0);
    CHECK(buttons.back() == 0);
}

TEST_CASE("runner: engine.* predicates read the host JSON; =none holds for an absent key (V01)") {
    Rig rig("engine-json", "expect engine.inv.item1.pid=8 engine.inv.list.4=2\n"
                           "expect engine.inv.list.273=none engine.inv.item2=none\n"
                           "wait_until engine.inv.armor.pid=1 1s\n"
                           "expect engine.inv.list.4=none\n"
                           "expect engine.inv.list.9!=none\n"
                           "exit\n");
    rig.fh.host_json = "{\"inv\": {\"item1\": {\"pid\": 8, \"ammo\": 12}, \"item2\": null, "
                       "\"armor\": {\"pid\": 1, \"ammo\": -1}, \"list\": {\"4\": 2}}}";
    CHECK(rig.run() == 1);
    cJSON *r = rig.result();
    const cJSON *f = get(r, "failures");
    REQUIRE(cJSON_GetArraySize(f) == 2);
    CHECK(num(cJSON_GetArrayItem(f, 0), "line") == 4);
    CHECK(contains(str(cJSON_GetArrayItem(f, 0), "message"), "engine.inv.list.4 is a number"));
    CHECK(num(cJSON_GetArrayItem(f, 1), "line") == 5);
    CHECK(contains(str(cJSON_GetArrayItem(f, 1), "message"),
                   "engine.inv.list.9 is not in the state"));
    cJSON_Delete(r);
    CHECK(rig.fh.live_buffers == 0); /* every host JSON buffer went back */
}

/* ---- frame_check (T1.6) ------------------------------------------------------------------ */

namespace {

/* A raw frame 32x24 and its x2 composite (64x48), with an overlay rect painted at `paint`. */
struct Frames {
    std::vector<uint8_t> raw, out;
    Frames() : raw(32 * 24 * 4), out(64 * 48 * 3) {
        for (int i = 0; i < 32 * 24; ++i) {
            raw[i * 4] = uint8_t(i * 7);
            raw[i * 4 + 1] = uint8_t(i / 3);
            raw[i * 4 + 2] = uint8_t(100 + i % 50);
            raw[i * 4 + 3] = 255;
        }
        for (int y = 0; y < 48; ++y)
            for (int x = 0; x < 64; ++x)
                for (int c = 0; c < 3; ++c)
                    out[(size_t(y) * 64 + x) * 3 + c] = raw[(size_t(y / 2) * 32 + x / 2) * 4 + c];
    }
    void paint(fgp_rect r) {
        for (int y = r.y; y < r.y + r.h; ++y)
            for (int x = r.x; x < r.x + r.w; ++x) {
                uint8_t *p = &out[(size_t(y) * 64 + x) * 3];
                p[0] = 255;
                p[1] = 255;
                p[2] = 0;
            }
    }
};

const fgp_rect kOverlay = {8, 8, 16, 6};

/* Poll the rig; when the runner marks a frame, "present" it: the host writes both captures (the
   composited one as an RGB PNG, as lodepng's auto colour type would) and the renderer records
   the frame's geometry. */
int run_frame_check(Rig &rig, const Frames &f) {
    auto &sr = rig.ctx->sdl2_render;
    sr.frames = 1; /* the overlay hook has presented frames before */
    for (int i = 0; i < 400 && rig.fh.exit_codes.empty(); ++i) {
        rig.poll();
        if (!sr.mark)
            continue;
        REQUIRE(rig.fh.captures.size() >= 2);
        const size_t n = rig.fh.captures.size();
        CHECK(rig.fh.capture_composited[n - 2] == 0);
        CHECK(rig.fh.capture_composited[n - 1] == 1);
        const std::vector<uint8_t> raw = ovtest::encode_png(f.raw.data(), 32, 24);
        ovtest::PngSpec rgb;
        rgb.ctype = 2;
        const std::vector<uint8_t> out = ovtest::encode_png_lines(f.out, 64, 48, rgb);
        rig.fh.set_file(rig.fh.captures[n - 2], std::string(raw.begin(), raw.end()), 1);
        rig.fh.set_file(rig.fh.captures[n - 1], std::string(out.begin(), out.end()), 1);
        ++sr.frames;
        sr.mark = false;
        sr.marked.frame = sr.frames;
        sr.marked.out_w = 64;
        sr.marked.out_h = 48;
        sr.marked.log_w = 32;
        sr.marked.log_h = 24;
        sr.marked.vp_out = {0, 0, 64, 48};
        sr.marked.bounds = {kOverlay};
        sr.marked.valid = true;
    }
    return rig.fh.exit_codes.empty() ? -1 : rig.fh.exit_codes.back();
}

} // namespace

TEST_CASE("runner: frame_check captures raw and composited in one tick, compares and fails on a "
          "mismatch (T1.6)") {
    SUBCASE("equal outside the overlay: exit 0, report written") {
        Rig rig("frame-check-pass", "profile fo2\nframe_check fc\n");
        Frames f;
        f.paint(kOverlay);
        CHECK(run_frame_check(rig, f) == 0);
        REQUIRE(rig.fh.captures.size() == 2); /* both asked for in the same tick */
        CHECK(rig.fh.captures[0] == "/out/fc.raw.png");
        CHECK(rig.fh.captures[1] == "/out/fc.png");
        CHECK(!rig.file("/out/fc.state.json").empty());
        CHECK(!rig.file("/out/fc.host.json").empty());
        cJSON *j = cJSON_Parse(rig.file("/out/fc.frame-check.json").c_str());
        REQUIRE(j);
        CHECK(str(j, "format") == "fgp-frame-check");
        CHECK(num(j, "mismatches") == 0);
        CHECK(num(j, "checked") == 64 * 48 - (16 + 4) * (6 + 4));
        CHECK(num(j, "excluded") == (16 + 4) * (6 + 4));
        CHECK(cJSON_IsTrue(get(j, "integer_scale")));
        CHECK(cJSON_GetArraySize(get(j, "excluded_rects")) == 1);
        CHECK(num(get(j, "vp_out"), "w") == 64);
        cJSON_Delete(j);
        CHECK(rig.fh.live_buffers == 0);
    }
    SUBCASE("one stray pixel outside the overlay: exit 1 with the line") {
        Rig rig("frame-check-fail", "profile fo2\nframe_check fc\n");
        Frames f;
        f.paint(kOverlay);
        f.paint({50, 40, 1, 1});
        CHECK(run_frame_check(rig, f) == 1);
        cJSON *r = rig.result();
        const cJSON *fails = get(r, "failures");
        REQUIRE(cJSON_GetArraySize(fails) == 1);
        CHECK(num(cJSON_GetArrayItem(fails, 0), "line") == 2);
        CHECK(contains(str(cJSON_GetArrayItem(fails, 0), "message"), "first at output 50,40"));
        cJSON_Delete(r);
        cJSON *j = cJSON_Parse(rig.file("/out/fc.frame-check.json").c_str());
        REQUIRE(j);
        CHECK(num(j, "mismatches") == 1);
        const cJSON *m = cJSON_GetArrayItem(get(j, "first_mismatches"), 0);
        CHECK(num(m, "ox") == 50);
        CHECK(num(m, "oy") == 40);
        CHECK(num(m, "rx") == 25);
        CHECK(num(m, "ry") == 20);
        cJSON_Delete(j);
    }
    SUBCASE("exclude=off: the overlay itself mismatches, recorded but not a failure") {
        Rig rig("frame-check-negative", "profile fo2\nframe_check fc exclude=off\n");
        Frames f;
        f.paint(kOverlay);
        CHECK(run_frame_check(rig, f) == 0);
        cJSON *j = cJSON_Parse(rig.file("/out/fc.frame-check.json").c_str());
        REQUIRE(j);
        CHECK(num(j, "mismatches") > 0);
        CHECK(num(j, "mismatches") <= 16 * 6);
        CHECK(num(j, "mismatches_outside_overlay") == 0);
        CHECK(num(j, "excluded") == 0);
        cJSON_Delete(j);
    }
    SUBCASE("no read_file: a script error, exit 2") {
        Rig rig("frame-check-no-read", "profile fo2\nframe_check fc\n");
        rig.ctx->host.read_file = nullptr; /* after the script was loaded */
        Frames f;
        CHECK(run_frame_check(rig, f) == 2);
        CHECK(rig.fh.captures.empty());
    }
    SUBCASE("no overlay hook (no frame ever counted): a failure, no wait") {
        Rig rig("frame-check-no-hook", "profile fo2\nframe_check fc\n");
        CHECK(rig.run() == 1);
        CHECK(contains(rig.file("/out/result.json"), "no sdl2 overlay hook"));
    }
}

TEST_CASE("runner: trace stop publishes modules.harness.trace and writes the files") {
    Rig rig("trace-cmd",
            "trace start k\n"
            "expect harness.trace.open=true\n"
            "wait 10 polls\n"
            "trace stop\n"
            "expect harness.trace.open=false harness.trace.name=k\n"
            "expect harness.trace.camera.after_release=0 harness.trace.camera.against_pan=0\n"
            "expect harness.trace.motion.available=false harness.trace.motion.shown_samples>5\n"
            "exit\n");
    CHECK(rig.run() == 0);
    const std::string js = rig.file("/out/k.trace.json");
    REQUIRE_FALSE(js.empty());
    const std::string csv = rig.file("/out/k.trace.csv");
    CHECK(csv.compare(0, 13, "t_us,presente") == 0);
    CHECK(std::count(csv.begin(), csv.end(), '\n') >= 11);
    cJSON *j = cJSON_Parse(js.c_str());
    REQUIRE(j);
    CHECK(str(j, "format") == "fgp-trace-report");
    CHECK(str(j, "name") == "k");
    CHECK(num(j, "samples") >= 10);
    CHECK(cJSON_IsObject(get(j, "motion")));
    CHECK(cJSON_IsObject(get(j, "camera")));
    cJSON_Delete(j);
    /* for the route-schemas ctest: only where the route-results fixture made trace/ (the
     * harness-results directory holds result.json files only) */
    const char *dir = std::getenv("FGP_TEST_RESULT_DIR");
    if (dir && *dir) {
        std::ofstream f(std::string(dir) + "/trace/runner-k.trace.json", std::ios::binary);
        if (f)
            f << js;
    }
}
