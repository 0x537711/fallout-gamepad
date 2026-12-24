/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* L03: tunables registry, clamping, presets, hot reload. */

#include "doctest.h"

#include "bind_rig.h"
#include "config_host.h"

#include "config/config.h"
#include "core/ctx_internal.h"
#include "overlay/drawlist.h"
#include "tuning/tunables.h"

#include <cstdlib>
#include <cstring>
#include <string>

using cfgtest::Host;
using cfgtest::tget;

namespace {

bool contains(const std::string &hay, const char *needle) {
    return hay.find(needle) != std::string::npos;
}

constexpr uint64_t kSec = 1000000;

} // namespace

/* Every feel value the UX spec and architecture name (UX §2.2, §1.3, §4.3 walk/ambient/camera,
 * §4.4, §7). pick.* is deliberately absent: the right-stick directional picker was
 * removed from the design, its tunables are not registered. */
TEST_CASE("every UX-listed key is registered") {
    static const char *const kKeys[] = {
        /* §2.2 gestures and timings */
        "hold.face_ms", "hold.scale", "hold.rt_ms", "hold.end_turn_ms", "hold.end_combat_ms",
        "hold.enter_combat_ms", "hold.recovery_chord_ms", "radial.deadzone", "radial.latch_ms",
        "repeat.nav_delay_ms", "repeat.nav_rate_ms", "repeat.nav_fast_ms",
        "repeat.nav_fast_after_ms", "repeat.adjust_delay_ms", "repeat.adjust_rate_ms",
        "trigger.engage", "trigger.release", "guard.dialogue_ms", "guard.movie_skip_window_ms",
        "camera.tap_ms",
        /* §1.3 stick-walk contract (arch §3.8) */
        "walk.lookahead_hexes", "walk.detour_factor", "walk.detour_add", "walk.slide_deg",
        "walk.reissue_deg", "walk.reissue_remaining_hexes", "walk.min_issue_ms", "walk.run_on",
        "walk.run_off", "walk.always_run", "walk.run_source", "walk.pref_run_on",
        "walk.pref_run_off", "walk.seamless",
        /* §4.3 ambient pick */
        "ambient.enabled", "ambient.radius_hexes", "ambient.angle_penalty_hexes",
        "ambient.switch_margin_hexes", "ambient.switch_ms", "ambient.press_guard_ms",
        /* §4.3 camera */
        "camera.pan_speed", "camera.recenter_ms", "camera.dead_box", "camera.look_survey",
        "camera.follow",
        /* §4.4 combat destination path queries */
        "path.query_hz",
        /* §4.3 stepping and held selection (v3) */
        "cycle.order", "cycle.freeze_ms", "cycle.freeze_hexes", "cycle.count_label",
        "cycle.empty_loot", "select.engage", "select.release", "select.latch_ms",
        "select.radius_hexes", "select.max_angle_deg", "select.tie_deg", "select.max_slots",
        "select.hysteresis_deg", "select.smooth_ms", "focus.release_hexes",
        /* §4.4 combat destination hex */
        "dest.sectors", "dest.step_rate", "dest.repeat_delay_ms", "dest.skip_hexes",
        "dest.sector_hysteresis_deg", "dest.bump_nudge_px", "dest.bump_nudge_ms",
        /* §4.16 world map steering, §2.4 wheels, §9 owner questions */
        "worldmap.steer_lookahead_px", "worldmap.steer_reissue_deg", "worldmap.steer_min_issue_ms",
        "wheel.steer", "wheel.stay_open", "wheel.action_stay_open", "fallback.cell_grid",
        "combat.ground_target", "combat.approach_panel", "combat.release_on_turn_change",
        "overlay.glyph_set", "rumble.strength",
        /* §7 sticks, triggers, hold versus toggle, timing, camera */
        "stick.l.deadzone", "stick.r.deadzone", "stick.l.outer_deadzone", "stick.r.outer_deadzone",
        "stick.curve", "stick.menu_engage", "stick.menu_release", "camera.invert_x",
        "camera.invert_y", "hold.radial_mode", "hold.action_wheel_ms", "hold.camera_mode",
        "hold.end_turn_mode", "hold.aimed_shot_on_hold", "hold.sneak_mode", "guard.movie_skip_mode",
        "guard.movie_skip_hold_ms", "camera.return_mode", "camera.recenter_on_turn"};
    Host h;
    fgp_ctx *ctx = cfgtest::create(&h);
    REQUIRE(ctx);
    for (const char *k : kKeys) {
        double v;
        INFO(k);
        CHECK(fgp_tunable_get(ctx, k, &v) == FGP_OK);
    }
    /* the embedded registry itself is clean */
    INFO(h.dump_log());
    CHECK_FALSE(h.logged("tunable_defs"));
    CHECK_FALSE(h.logged("clamped"));
    /* the directional picker's keys are not shipped */
    for (int i = 0; i < fgp::tunables::count(*ctx); ++i)
        CHECK_FALSE(fgp::tunables::def(*ctx, i)->key.rfind("pick.", 0) == 0);
    fgp_destroy(ctx);
}

TEST_CASE("defaults, types, aliases and metadata") {
    Host h;
    fgp_ctx *ctx = cfgtest::create(&h);
    REQUIRE(ctx);
    CHECK(tget(ctx, "walk.run_on") == doctest::Approx(0.75));
    CHECK(tget(ctx, "hold.face_ms") == 300);
    CHECK(tget(ctx, "ambient.enabled") == 1);
    CHECK(tget(ctx, "hold.radial_mode") == 0);              /* enum index: hold_release */
    CHECK(tget(ctx, "walk.run_source") == 0);               /* enum index: deflection */
    CHECK(tget(ctx, "overlay.focus_color") == 0xFFB000FFu); /* color: 0xRRGGBBAA */

    int i = fgp::tunables::find(*ctx, "walk.run_off");
    REQUIRE(i >= 0);
    const fgp::tunables::Def *d = fgp::tunables::def(*ctx, i);
    REQUIRE(d);
    CHECK(d->type == fgp::tunables::Type::Float);
    CHECK(d->unit == "deflection");
    CHECK(d->group == "walk");
    CHECK(contains(d->ux, "UX §1.3"));
    CHECK(d->hi_ref == "walk.run_on");
    CHECK(fgp::tunables::value(*ctx, i) == doctest::Approx(0.65));
    CHECK(fgp::tunables::get(*ctx, "not.declared", 7.5) == 7.5);
    CHECK(h.logged("'not.declared' is not declared"));

    /* one shared stick response curve, linear by default (T2.1, F3); the old per-stick names
     * are its aliases */
    CHECK(tget(ctx, "stick.curve") == 1.0);
    i = fgp::tunables::find(*ctx, "stick.curve");
    REQUIRE(i >= 0);
    CHECK(fgp::tunables::def(*ctx, i)->unit == "exponent");
    CHECK(fgp::tunables::def(*ctx, i)->group == "stick");
    CHECK(fgp::tunables::find(*ctx, "stick.l.curve") == i);
    CHECK(fgp::tunables::find(*ctx, "stick.r.curve") == i);
    /* the game_pref walk/run band (F3): the normal band mirrored */
    CHECK(tget(ctx, "walk.pref_run_on") == doctest::Approx(0.35));
    CHECK(tget(ctx, "walk.pref_run_off") == doctest::Approx(0.25));
    i = fgp::tunables::find(*ctx, "walk.pref_run_off");
    REQUIRE(i >= 0);
    CHECK(fgp::tunables::def(*ctx, i)->hi_ref == "walk.pref_run_on");
    fgp_destroy(ctx);

    /* and clamped to 1..3 from the user file */
    Host h2;
    h2.put("fallout-gamepad-tuning.json", "{\"tunables\": {\"stick.curve\": 4.5}}", 1);
    ctx = cfgtest::create(&h2);
    REQUIRE(ctx);
    CHECK(tget(ctx, "stick.curve") == doctest::Approx(3.0));
    INFO(h2.dump_log());
    CHECK(h2.logged_all({"stick.curve", "fallout-gamepad-tuning.json", "clamped to 3"}));
    fgp_destroy(ctx);
}

TEST_CASE("tunables: old per-stick curve keys map to stick.curve (F3 back-compat)") {
    struct Case {
        const char *name, *json;
        double want;
        bool warn;
    };
    const Case cases[] = {
        {"left only", "{\"stick.l.curve\": 2.0}", 2.0, false},
        {"right only", "{\"stick.r.curve\": 1.5}", 1.5, false},
        {"both, left first", "{\"stick.l.curve\": 2.0, \"stick.r.curve\": 1.5}", 2.0, true},
        {"both, right first", "{\"stick.r.curve\": 1.5, \"stick.l.curve\": 2.0}", 2.0, true},
        {"new key beats an old one after it", "{\"stick.curve\": 2.5, \"stick.l.curve\": 2.0}", 2.5,
         true},
        {"new key beats an old one before it", "{\"stick.r.curve\": 1.5, \"stick.curve\": 2.5}",
         2.5, true},
        {"both equal", "{\"stick.l.curve\": 2.0, \"stick.r.curve\": 2.0}", 2.0, true},
    };
    for (const Case &c : cases) {
        CAPTURE(c.name);
        Host h;
        h.put("fallout-gamepad-tuning.json", std::string("{\"tunables\": ") + c.json + "}", 1);
        fgp_ctx *ctx = cfgtest::create(&h);
        REQUIRE(ctx);
        CHECK(tget(ctx, "stick.curve") == doctest::Approx(c.want));
        CHECK(tget(ctx, "stick.l.curve") == doctest::Approx(c.want)); /* alias reads it too */
        INFO(h.dump_log());
        CHECK(h.logged("in the same file sets 'stick.curve'") == c.warn);
        fgp_destroy(ctx);
    }

    /* across layers the later layer still wins, whatever name it uses */
    Host h;
    h.put("fallout-gamepad.json", "{\"tunables\": {\"stick.curve\": 2.5}}", 1);
    h.put("fallout-gamepad-tuning.json", "{\"tunables\": {\"stick.r.curve\": 1.5}}", 1);
    fgp_ctx *ctx = cfgtest::create(&h);
    REQUIRE(ctx);
    CHECK(tget(ctx, "stick.curve") == doctest::Approx(1.5));
    CHECK_FALSE(h.logged("in the same file"));

    /* presets: the same rule */
    h.put("presets/old-curves.json",
          "{\"name\": \"old-curves\", \"values\": "
          "{\"stick.r.curve\": 1.2, \"stick.l.curve\": 2.2}}",
          1);
    CHECK(fgp_preset_apply(ctx, "old-curves") == FGP_OK);
    CHECK(tget(ctx, "stick.curve") == doctest::Approx(2.2));
    CHECK(h.logged_all({"old-curves.json", "'stick.r.curve' ignored", "'stick.l.curve'"}));

    /* fgp_tunable_set through an old name sets the shared value */
    CHECK(fgp_tunable_set(ctx, "stick.r.curve", 1.8) == FGP_OK);
    CHECK(tget(ctx, "stick.curve") == doctest::Approx(1.8));
    fgp_destroy(ctx);
}

TEST_CASE("tunables: saving a file with the old curve keys writes stick.curve only") {
    bindtest::Rig r({}, true, "/user");
    r.fh.set_file(fgp::config::kUserTuningFile,
                  "{\"tunables\": {\"stick.l.curve\": 2.0, \"stick.r.curve\": 1.5}}", 1);
    r.run(1500); /* hot reload poll */
    CHECK(tget(r.ctx, "stick.curve") == doctest::Approx(2.0));
    std::string err;
    REQUIRE(fgp::tunables::save_user_file(*r.ctx, nullptr, &err));
    const std::string &out = r.fh.files[fgp::config::kUserTuningFile].data;
    INFO(out);
    CHECK(contains(out, "\"stick.curve\""));
    CHECK_FALSE(contains(out, "stick.l.curve"));
    CHECK_FALSE(contains(out, "stick.r.curve"));
}

TEST_CASE("out-of-range values are clamped with a log line") {
    Host h;
    h.put("fallout-gamepad-tuning.json",
          "{\"tunables\": {\"stick.l.deadzone\": 0.9, \"hold.radial_mode\": \"toggle\"}}", 1);
    fgp_ctx *ctx = cfgtest::create(&h);
    REQUIRE(ctx);
    CHECK(tget(ctx, "stick.l.deadzone") == doctest::Approx(0.40));
    INFO(h.dump_log());
    CHECK(h.logged_all({"stick.l.deadzone", "fallout-gamepad-tuning.json", "clamped to 0.4"}));
    CHECK(tget(ctx, "hold.radial_mode") == 1);

    /* fgp_tunable_set clamps too, and still succeeds */
    h.log.clear();
    CHECK(fgp_tunable_set(ctx, "hold.scale", 5.0) == FGP_OK);
    CHECK(tget(ctx, "hold.scale") == doctest::Approx(2.0));
    CHECK(h.logged_all({"hold.scale", "session override", "clamped to 2"}));
    /* logged once per requested value, not on every rebuild */
    size_t lines = h.log.size();
    CHECK(fgp_tunable_set(ctx, "hold.face_ms", 400) == FGP_OK);
    CHECK(h.log.size() == lines);

    /* int rounds, bool normalises, enum clamps to its values */
    CHECK(fgp_tunable_set(ctx, "hold.face_ms", 333.6) == FGP_OK);
    CHECK(tget(ctx, "hold.face_ms") == 334);
    CHECK(fgp_tunable_set(ctx, "walk.always_run", 0.3) == FGP_OK);
    CHECK(tget(ctx, "walk.always_run") == 1);
    CHECK(fgp_tunable_set(ctx, "hold.end_turn_mode", 9) == FGP_OK);
    CHECK(tget(ctx, "hold.end_turn_mode") == 2);

    /* a bound may name another tunable */
    CHECK(fgp_tunable_set(ctx, "walk.run_on", 0.6) == FGP_OK);
    CHECK(tget(ctx, "walk.run_off") == doctest::Approx(0.6));
    CHECK(h.logged_all({"walk.run_off", "clamped to 0.6"}));
    CHECK(fgp_tunable_set(ctx, "walk.run_on", 0.8) == FGP_OK);
    CHECK(tget(ctx, "walk.run_off") == doctest::Approx(0.65));

    /* bad arguments */
    CHECK(fgp_tunable_set(ctx, "walk.nope", 1) == FGP_E_NOT_FOUND);
    CHECK(contains(fgp_last_error(ctx), "walk.nope"));
    CHECK(fgp_tunable_set(ctx, "walk.run_on", std::strtod("nan", nullptr)) == FGP_E_INVALID_ARG);
    CHECK(fgp_tunable_get(ctx, "walk.run_on", nullptr) == FGP_E_INVALID_ARG);
    fgp_destroy(ctx);
}

TEST_CASE("presets apply, user presets shadow embedded ones, broken presets change nothing") {
    Host h;
    fgp_ctx *ctx = cfgtest::create(&h);
    REQUIRE(ctx);
    uint32_t gen = fgp::tunables::generation(*ctx);
    CHECK(fgp_preset_apply(ctx, "walk-long") == FGP_OK);
    CHECK(tget(ctx, "walk.lookahead_hexes") == doctest::Approx(6));
    CHECK(tget(ctx, "walk.reissue_remaining_hexes") == doctest::Approx(3));
    CHECK(tget(ctx, "walk.run_on") == doctest::Approx(0.75)); /* untouched */
    CHECK(fgp::tunables::generation(*ctx) != gen);
    CHECK(std::string(fgp::tunables::active_preset(*ctx)) == "walk-long");
    CHECK(fgp_preset_apply(ctx, "walk-short") == FGP_OK);
    CHECK(tget(ctx, "walk.lookahead_hexes") == doctest::Approx(3));

    CHECK(fgp_preset_apply(ctx, "nope") == FGP_E_NOT_FOUND);
    CHECK(fgp_preset_apply(ctx, "../etc") == FGP_E_INVALID_ARG);

    h.put("presets/walk-short.json",
          "{\"name\": \"walk-short\", \"values\": "
          "{\"walk.lookahead_hexes\": 2.5}}",
          1);
    CHECK(fgp_preset_apply(ctx, "walk-short") == FGP_OK);
    CHECK(tget(ctx, "walk.lookahead_hexes") == doctest::Approx(2.5));

    h.put("presets/broken.json",
          "{\"name\": \"broken\", \"values\": "
          "{\"walk.run_on\": 0.9, \"walk.always_run\": 3}}",
          1);
    CHECK(fgp_preset_apply(ctx, "broken") == FGP_E_PARSE);
    CHECK(contains(fgp_last_error(ctx), "presets/broken.json"));
    CHECK(contains(fgp_last_error(ctx), "$.values[\"walk.always_run\"]"));
    CHECK(tget(ctx, "walk.run_on") == doctest::Approx(0.75));
    fgp_destroy(ctx);
}

TEST_CASE("FGP_PRESET applies a preset at creation") {
    setenv("FGP_PRESET", "walk-medium", 1);
    Host h;
    h.put("presets/walk-medium.json",
          "{\"name\": \"walk-medium\", \"values\": {\"walk.min_issue_ms\": 180}}", 1);
    fgp_ctx *ctx = cfgtest::create(&h);
    unsetenv("FGP_PRESET");
    REQUIRE(ctx);
    CHECK(tget(ctx, "walk.min_issue_ms") == 180);
    CHECK(std::string(fgp::tunables::active_preset(*ctx)) == "walk-medium");
    fgp_destroy(ctx);
}

TEST_CASE("hot reload picks up a changed tuning file (fake file_mtime)") {
    Host h;
    h.put("fallout-gamepad-tuning.json", "{\"tunables\": {\"camera.pan_speed\": 1.5}}", 100);
    fgp_ctx *ctx = cfgtest::create(&h);
    REQUIRE(ctx);
    fgp_tick(ctx, 10 * kSec);
    CHECK(tget(ctx, "camera.pan_speed") == doctest::Approx(1.5));
    int reads = h.reads;

    /* unchanged mtime: no re-read */
    fgp_tick(ctx, 12 * kSec);
    CHECK(h.reads == reads);

    /* changed file: not before the 1 s poll interval, then on the next tick */
    h.put("fallout-gamepad-tuning.json",
          "{\"tunables\": {\"camera.pan_speed\": 2.0, \"camera.dead_box_w\": 150}}", 101);
    fgp_tick(ctx, 12 * kSec + 500000);
    CHECK(tget(ctx, "camera.pan_speed") == doctest::Approx(1.5));
    uint32_t gen = fgp::tunables::generation(*ctx);
    fgp_tick(ctx, 13 * kSec);
    CHECK(tget(ctx, "camera.pan_speed") == doctest::Approx(2.0));
    CHECK(tget(ctx, "camera.dead_box_w") == 150);
    CHECK(fgp::tunables::generation(*ctx) != gen);
    CHECK(h.logged("reloaded fallout-gamepad-tuning.json"));

    /* a file edit beats an earlier session override of the same key; other overrides stay */
    CHECK(fgp_tunable_set(ctx, "camera.pan_speed", 0.5) == FGP_OK);
    CHECK(fgp_tunable_set(ctx, "camera.recenter_ms", 600) == FGP_OK);
    fgp_tick(ctx, 14 * kSec);
    CHECK(tget(ctx, "camera.pan_speed") == doctest::Approx(0.5)); /* file unchanged */
    h.put("fallout-gamepad-tuning.json", "{\"tunables\": {\"camera.pan_speed\": 2.2}}", 102);
    fgp_tick(ctx, 15 * kSec);
    CHECK(tget(ctx, "camera.pan_speed") == doctest::Approx(2.2));
    CHECK(tget(ctx, "camera.dead_box_w") == 100); /* removed from the file */
    CHECK(tget(ctx, "camera.recenter_ms") == 600);

    /* a syntax error keeps the previous values and is logged with file and position */
    h.put("fallout-gamepad-tuning.json", "{\"tunables\": {\"camera.pan_speed\": 1.1,}", 103);
    fgp_tick(ctx, 16 * kSec);
    CHECK(tget(ctx, "camera.pan_speed") == doctest::Approx(2.2));
    INFO(h.dump_log());
    CHECK(h.logged_all({"fallout-gamepad-tuning.json:1:", "previous values kept"}));

    /* deleting the file drops its diffs */
    h.files.erase("fallout-gamepad-tuning.json");
    fgp_tick(ctx, 17 * kSec);
    CHECK(tget(ctx, "camera.pan_speed") == doctest::Approx(1.0));

    /* and a new file appears */
    h.put("fallout-gamepad-tuning.json", "{\"tunables\": {\"camera.pan_speed\": 0.8}}", 104);
    fgp_tick(ctx, 18 * kSec);
    CHECK(tget(ctx, "camera.pan_speed") == doctest::Approx(0.8));
    fgp_destroy(ctx);
}

TEST_CASE("definitions can come from any data layer; bad ones are reported with path") {
    Host h;
    fgp_ctx *ctx = cfgtest::create(&h, FGP_IF_NO_EMBEDDED_DATA);
    REQUIRE(ctx);
    CHECK(fgp::tunables::count(*ctx) == 0);
    double v;
    CHECK(fgp_tunable_get(ctx, "walk.run_on", &v) == FGP_E_NOT_FOUND);

    const char *defs = R"({"tunable_defs": [
        {"key": "test.speed", "type": "float", "default": 1, "min": 0, "max": 2,
         "unit": "x", "group": "test", "ux": "test"},
        {"key": "test.limit", "type": "float", "default": 1, "min": 0, "max": "test.speed",
         "unit": "x", "group": "test", "ux": "test"},
        {"key": "test.bad", "type": "float", "default": 5, "min": 0, "max": 2,
         "unit": "x", "group": "test", "ux": "test"},
        {"key": "test.mode", "type": "enum", "default": "b", "values": ["a", "b"],
         "unit": "", "group": "test", "ux": "test"},
        {"key": "test.flag", "type": "bool", "default": true, "min": 0,
         "unit": "", "group": "test", "ux": "test"},
        {"key": "Bad Key", "type": "int", "default": 1, "min": 0, "max": 2,
         "unit": "", "group": "test", "ux": "test"}
    ], "tunables": {"test.speed": 1.5}})";
    REQUIRE(fgp_load_data(ctx, defs, std::strlen(defs), "testdefs.json") == FGP_OK);
    CHECK(fgp::tunables::count(*ctx) == 3);
    CHECK(tget(ctx, "test.speed") == doctest::Approx(1.5));
    CHECK(tget(ctx, "test.mode") == 1);
    INFO(h.dump_log());
    CHECK(h.logged_all({"testdefs.json", "$.tunable_defs[2].default", "outside"}));
    CHECK(h.logged_all({"testdefs.json", "$.tunable_defs[4].min", "has no range"}));
    CHECK(h.logged_all({"testdefs.json", "$.tunable_defs[5].key", "not a valid key"}));

    /* a later layer overrides a value; the referenced bound follows */
    const char *diff = R"({"tunables": {"test.speed": 0.5, "test.limit": 0.9}})";
    REQUIRE(fgp_load_data(ctx, diff, std::strlen(diff), "diff.json") == FGP_OK);
    CHECK(tget(ctx, "test.limit") == doctest::Approx(0.5));
    fgp_destroy(ctx);
}

TEST_CASE("active tunables appear in the state dump") {
    Host h;
    fgp_ctx *ctx = cfgtest::create(&h);
    REQUIRE(ctx);
    fgp_tunable_set(ctx, "walk.run_on", 0.8);
    char *json = nullptr;
    REQUIRE(fgp_debug_state_json(ctx, &json) == FGP_OK);
    std::string s = json;
    fgp_free(json);
    CHECK(contains(s, "\"tunables\":{"));
    CHECK(contains(s, "\"walk.run_on\":0.8"));
    CHECK(contains(s, "\"hold.radial_mode\":\"hold_release\""));
    CHECK(contains(s, "\"overlay.focus_color\":\"#FFB000FF\""));
    CHECK(contains(s, "\"walk.run_on\":\"session\""));
    CHECK(contains(s, "\"config\":{"));
    fgp_destroy(ctx);
}

TEST_CASE("the overlay focus frame follows the overlay.* tunables") {
    Host h;
    fgp_ctx *ctx = cfgtest::create(&h);
    REQUIRE(ctx);
    fgp::overlay::OverlayState *ov = fgp::overlay::state(*ctx);
    REQUIRE(ov);
    fgp_tick(ctx, 0);
    CHECK(ov->frame.style.frame_rgba == 0xFFB000FFu);
    CHECK(ov->frame.style.nudge_ms == 120);
    CHECK(fgp_tunable_set(ctx, "overlay.focus_color", static_cast<double>(0xFFFFFFFFu)) == FGP_OK);
    CHECK(fgp_tunable_set(ctx, "overlay.focus_width_px", 3) == FGP_OK);
    fgp_tick(ctx, 16000);
    CHECK(ov->frame.style.frame_rgba == 0xFFFFFFFFu);
    CHECK(ov->frame.style.frame_px == 3);
    fgp_destroy(ctx);
}

TEST_CASE("tunables: save_user_file reports why it failed") {
    namespace tunables = fgp::tunables;
    using tunables::SaveFail;
    bindtest::Rig r({}, true, "/user");
    r.tick();
    std::string err;
    SaveFail why = SaveFail::Write;

    CHECK(tunables::save_user_file(*r.ctx, nullptr, &err, &why));
    CHECK(why == SaveFail::None);
    CHECK(r.fh.files.count(fgp::config::kUserTuningFile) == 1);

    r.fh.files.erase(fgp::config::kUserTuningFile);
    r.fh.write_ok = false;
    err.clear();
    CHECK_FALSE(tunables::save_user_file(*r.ctx, nullptr, &err, &why));
    CHECK(why == SaveFail::Write);
    CHECK(contains(err, fgp::config::kUserTuningFile));
    CHECK(r.fh.files.count(fgp::config::kUserTuningFile) == 0);

    r.fh.write_ok = true;
    r.fh.set_file(fgp::config::kUserTuningFile, "{ broken", 1);
    err.clear();
    CHECK_FALSE(tunables::save_user_file(*r.ctx, nullptr, &err, &why));
    CHECK(why == SaveFail::Unparsable);
    CHECK(contains(err, "not overwritten"));
    CHECK(r.fh.files[fgp::config::kUserTuningFile].data == "{ broken");

    /* the reason is optional */
    CHECK_FALSE(tunables::save_user_file(*r.ctx, nullptr, &err));
}

TEST_CASE("tunables: save_user_file if_changed skips a write that changes nothing (F5)") {
    namespace tunables = fgp::tunables;
    using tunables::SaveFail;
    bindtest::Rig r({}, true, "/user");
    r.tick();
    std::string err;
    SaveFail why = SaveFail::Write;
    bool skipped = false;
    const int idx = tunables::find(*r.ctx, "hold.scale");
    REQUIRE(idx >= 0);
    const std::vector<int> only{idx};

    /* no file, everything at base: nothing written, even with a failing host */
    r.fh.write_ok = false;
    CHECK(tunables::save_user_file(*r.ctx, &only, &err, &why, true, &skipped));
    CHECK(skipped);
    CHECK(why == SaveFail::None);
    CHECK(r.fh.writes.empty());

    /* a change is written; the failing host reports Write */
    double v = 0;
    REQUIRE(fgp_tunable_get(r.ctx, "hold.scale", &v) == FGP_OK);
    tunables::set(*r.ctx, idx, v + 0.25);
    CHECK_FALSE(tunables::save_user_file(*r.ctx, &only, &err, &why, true, &skipped));
    CHECK_FALSE(skipped);
    CHECK(why == SaveFail::Write);
    r.fh.write_ok = true;
    CHECK(tunables::save_user_file(*r.ctx, &only, &err, &why, true, &skipped));
    CHECK_FALSE(skipped);
    REQUIRE(r.fh.writes.size() == 2);

    /* the file now holds it: skipped */
    CHECK(tunables::save_user_file(*r.ctx, &only, &err, &why, true, &skipped));
    CHECK(skipped);
    CHECK(r.fh.writes.size() == 2);

    /* a key outside `only` that differs doesn't count */
    const int other = tunables::find(*r.ctx, "walk.lookahead_hexes");
    REQUIRE(other >= 0);
    double w = 0;
    REQUIRE(fgp_tunable_get(r.ctx, "walk.lookahead_hexes", &w) == FGP_OK);
    tunables::set(*r.ctx, other, w + 1);
    CHECK(tunables::save_user_file(*r.ctx, &only, &err, &why, true, &skipped));
    CHECK(skipped);

    /* without if_changed it always writes */
    CHECK(tunables::save_user_file(*r.ctx, &only, &err, &why));
    CHECK(r.fh.writes.size() == 3);

    /* unparsable file: quiet when nothing in scope differs, Unparsable when something does */
    r.fh.set_file(fgp::config::kUserTuningFile, "{ broken", 1);
    tunables::set(*r.ctx, idx, tunables::base_value(*r.ctx, idx));
    CHECK(tunables::save_user_file(*r.ctx, &only, &err, &why, true, &skipped));
    CHECK(skipped);
    tunables::set(*r.ctx, idx, tunables::base_value(*r.ctx, idx) + 0.25);
    err.clear();
    CHECK_FALSE(tunables::save_user_file(*r.ctx, &only, &err, &why, true, &skipped));
    CHECK(why == SaveFail::Unparsable);
    CHECK(contains(err, "not overwritten"));
    CHECK(r.fh.files[fgp::config::kUserTuningFile].data == "{ broken");
    CHECK(r.fh.writes.size() == 3);
}
