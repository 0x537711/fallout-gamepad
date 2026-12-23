/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* T01: library-drawn screens (Controller settings, Tuning page) through the full pipeline. */

#include "doctest.h"

#include "bind_rig.h"
#include "config/config.h"
#include "config/embedded.h"
#include "focus/module.h"
#include "focus/runtime.h"
#include "focus/validate.h"
#include "tuning/tunables.h"
#include "widgets/libscreens.h"

#include "cJSON.h"

#include <cmath>
#include <cstring>
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <vector>

using bindtest::Rig;
namespace focus = fgp::focus;
namespace libscreens = fgp::libscreens;
namespace tunables = fgp::tunables;

namespace {

std::string focused(Rig &r) {
    focus::FocusInfo fi;
    if (!focus::current(*r.ctx, &fi) || !fi.screen || fi.node < 0)
        return "";
    return fi.screen->nodes[static_cast<size_t>(fi.node)].id;
}

std::string screen(Rig &r) {
    focus::FocusInfo fi;
    return focus::current(*r.ctx, &fi) && fi.screen ? fi.screen->id : std::string();
}

double tval(Rig &r, const char *key) {
    double v = -1;
    REQUIRE(fgp_tunable_get(r.ctx, key, &v) == FGP_OK);
    return v;
}

int count_events(const std::vector<std::string> &evs, const std::string &needle) {
    int n = 0;
    for (const std::string &e : evs)
        n += e.find(needle) != std::string::npos;
    return n;
}

std::string state_json(Rig &r) {
    char *s = nullptr;
    REQUIRE(fgp_debug_state_json(r.ctx, &s) == FGP_OK);
    std::string out = s;
    fgp_free(s);
    return out;
}

void open_page(Rig &r, const char *page) {
    REQUIRE(libscreens::open(*r.ctx, page));
    r.tick();
    r.tick();
}

std::string embedded_text(const char *path) {
    const fgp::embedded::File *f = fgp::embedded::find(path);
    REQUIRE(f);
    return std::string(reinterpret_cast<const char *>(f->data), *f->len);
}

} // namespace

TEST_CASE("libscreens: both pages compile and pass the static validator with the shipped data") {
    Rig r;
    r.tick();
    const focus::GraphSet *set = focus::graphs(*r.ctx);
    REQUIRE(set);
    focus::BindingData bd;
    focus::Report rep;
    std::string c = embedded_text("contexts.json"), b = embedded_text("bindings/default.json");
    REQUIRE(focus::load_contexts(&bd, c.data(), c.size(), "contexts.json", &rep));
    REQUIRE(focus::load_bindings(&bd, b.data(), b.size(), "bindings/default.json", &rep));
    for (const char *id : {"lib_controller", "lib_tuning"}) {
        const focus::Screen *s = set->find(id);
        REQUIRE_MESSAGE(s, id);
        focus::validate_screen(*s, &bd, &rep);
    }
    INFO(rep.text());
    CHECK(rep.errors() == 0);
    /* every tunable is a row of the Tuning page */
    const focus::Screen *t = set->find("lib_tuning");
    int adjusters = 0;
    for (const focus::Node &n : t->nodes)
        adjusters += n.type == focus::NodeType::Adjuster && n.id.compare(0, 2, "v_") == 0;
    CHECK(adjusters == tunables::count(*r.ctx));
    CHECK(t->regions.size() > 2); /* presets + one per group */
}

TEST_CASE("libscreens: Tuning page entry, change a value with the D-pad, limits bump") {
    Rig r;
    r.tick();
    open_page(r, "tuning");
    CHECK(r.top() == "libscreen");
    CHECK(screen(r) == "lib_tuning");
    CHECK(focused(r) == "v_walk_lookahead_hexes");
    const double v0 = tval(r, "walk.lookahead_hexes");

    r.click(FGP_BTN_DPAD_RIGHT);
    const double v1 = tval(r, "walk.lookahead_hexes");
    CHECK(v1 > v0);
    CHECK(focused(r) == "v_walk_lookahead_hexes"); /* an adjuster keeps focus */
    /* the state JSON shows the new value and that it is a session change */
    std::string js = state_json(r);
    char want[64];
    std::snprintf(want, sizeof want, "\"walk.lookahead_hexes\":%g", v1);
    CHECK(js.find(want) != std::string::npos);
    CHECK(js.find("\"walk.lookahead_hexes\":\"session\"") != std::string::npos);

    r.click(FGP_BTN_DPAD_LEFT);
    CHECK(tval(r, "walk.lookahead_hexes") == doctest::Approx(v0));

    /* at the top of the range: no change, a declared-edge bump */
    REQUIRE(fgp_tunable_set(r.ctx, "walk.lookahead_hexes", 10) == FGP_OK);
    r.events.clear();
    r.click(FGP_BTN_DPAD_RIGHT);
    CHECK(tval(r, "walk.lookahead_hexes") == 10);
    CHECK(count_events(r.events, "\"nav.bump\"") == 1);

    /* X: back to the default */
    r.click(FGP_BTN_WEST);
    CHECK(tval(r, "walk.lookahead_hexes") == doctest::Approx(v0));

    /* the walker's value query */
    int32_t pos = -1;
    CHECK(libscreens::query_value(*r.ctx, "v_walk_lookahead_hexes", &pos));
    CHECK(pos >= 0);
}

TEST_CASE("libscreens: Tuning page has no dead corners: groups by LB/RB and header, ring rows") {
    Rig r;
    r.tick();
    open_page(r, "tuning");
    REQUIRE(focused(r) == "v_walk_lookahead_hexes");
    r.click(FGP_BTN_RSHOULDER);
    CHECK(focused(r) == "v_camera_follow"); /* the next group's first row */
    r.click(FGP_BTN_LSHOULDER);
    CHECK(focused(r) == "v_walk_lookahead_hexes"); /* region memory */
    r.click(FGP_BTN_DPAD_UP);
    CHECK(focused(r) == "h_walk");
    r.click(FGP_BTN_DPAD_RIGHT);
    CHECK(focused(r) == "h_camera");
    r.click(FGP_BTN_DPAD_LEFT);
    r.click(FGP_BTN_DPAD_LEFT);
    CHECK(focused(r) == "h_presets");
    r.click(FGP_BTN_DPAD_LEFT); /* wraps to the last group */
    CHECK(focused(r).compare(0, 2, "h_") == 0);
    CHECK(focused(r) != "h_presets");
    r.click(FGP_BTN_DPAD_RIGHT);
    CHECK(focused(r) == "h_presets");
    /* up from a header wraps to the group's last button (Close), down goes back */
    r.click(FGP_BTN_DPAD_UP);
    CHECK(focused(r) == "b_presets_back");
    r.click(FGP_BTN_DPAD_DOWN);
    CHECK(focused(r) == "h_presets");
}

TEST_CASE("libscreens: Reset group, presets A/B, drop session changes") {
    Rig r;
    r.tick();
    open_page(r, "tuning");
    REQUIRE(fgp_tunable_set(r.ctx, "walk.detour_factor", 3) == FGP_OK);
    REQUIRE(focus::request_focus(*r.ctx, "b_walk_reset", -1));
    r.tick();
    REQUIRE(focused(r) == "b_walk_reset");
    r.click(FGP_BTN_SOUTH);
    double def = tunables::def(*r.ctx, tunables::find(*r.ctx, "walk.detour_factor"))->def;
    CHECK(tval(r, "walk.detour_factor") == def);

    std::vector<std::string> presets = tunables::preset_names();
    REQUIRE(presets.size() >= 2);
    REQUIRE(focus::request_focus(*r.ctx, "b_presets_ab", -1));
    r.tick();
    r.click(FGP_BTN_SOUTH);
    CHECK(std::string(tunables::active_preset(*r.ctx)) == presets[0]);
    r.click(FGP_BTN_SOUTH);
    CHECK(std::string(tunables::active_preset(*r.ctx)) == presets[1]);
    REQUIRE(focus::request_focus(*r.ctx, "b_presets_clear", -1));
    r.tick();
    r.click(FGP_BTN_SOUTH);
    CHECK(std::string(tunables::active_preset(*r.ctx)).empty());
    CHECK(tunables::source(*r.ctx, tunables::find(*r.ctx, "walk.lookahead_hexes")) != "session");
}

TEST_CASE("libscreens: Save to file writes the diff and the hot reload keeps the value") {
    Rig r({}, true, "/user");
    r.tick();
    open_page(r, "tuning");
    r.click(FGP_BTN_DPAD_RIGHT);
    const double v = tval(r, "walk.lookahead_hexes");
    REQUIRE(focus::request_focus(*r.ctx, "b_walk_save", -1));
    r.tick();
    r.click(FGP_BTN_SOUTH);
    auto it = r.fh.files.find(fgp::config::kUserTuningFile);
    REQUIRE(it != r.fh.files.end());
    cJSON *doc = cJSON_Parse(it->second.data.c_str());
    REQUIRE(doc);
    const cJSON *vals = cJSON_GetObjectItemCaseSensitive(doc, "tunables");
    REQUIRE(cJSON_IsObject(vals));
    CHECK(cJSON_GetArraySize(vals) == 1);
    const cJSON *x = cJSON_GetObjectItemCaseSensitive(vals, "walk.lookahead_hexes");
    REQUIRE(cJSON_IsNumber(x));
    CHECK(x->valuedouble == doctest::Approx(v));
    cJSON_Delete(doc);
    r.run(1500); /* hot reload (polled once a second) */
    const int idx = tunables::find(*r.ctx, "walk.lookahead_hexes");
    CHECK(tunables::source(*r.ctx, idx) == fgp::config::kUserTuningFile);
    CHECK(tval(r, "walk.lookahead_hexes") == doctest::Approx(v));
    CHECK(screen(r) == "lib_tuning"); /* the recompile on reload keeps the page */
}

TEST_CASE("libscreens: Options Y opens Controller settings; Tuning and back; Done saves") {
    Rig r({}, true, "/user");
    r.set_conditions({"options"});
    r.tick();
    REQUIRE(r.top() == "options");
    r.click(FGP_BTN_NORTH);
    r.tick();
    CHECK(r.top() == "libscreen");
    CHECK(screen(r) == "lib_controller");
    CHECK(focused(r) == "v_glyph");

    /* hold time one step up (past glyph style, badges, large badges) */
    for (int i = 0; i < 4; ++i)
        r.click(FGP_BTN_DPAD_DOWN);
    REQUIRE(focused(r) == "v_hold");
    const double h0 = tval(r, "hold.scale");
    r.click(FGP_BTN_DPAD_RIGHT);
    CHECK(tval(r, "hold.scale") > h0);

    /* Tuning... opens the Tuning page on top; B comes back to the same row */
    REQUIRE(focus::request_focus(*r.ctx, "b_settings_open", -1));
    r.tick();
    r.click(FGP_BTN_SOUTH);
    r.tick();
    CHECK(screen(r) == "lib_tuning");
    r.click(FGP_BTN_EAST);
    r.tick();
    CHECK(screen(r) == "lib_controller");
    CHECK(focused(r) == "b_settings_open");

    /* B (Done) closes and saves the page's own values */
    r.click(FGP_BTN_EAST);
    r.tick();
    CHECK(r.top() == "options");
    CHECK_FALSE(libscreens::any_open(*r.ctx));
    auto it = r.fh.files.find(fgp::config::kUserTuningFile);
    REQUIRE(it != r.fh.files.end());
    CHECK(it->second.data.find("hold.scale") != std::string::npos);
    CHECK(count_events(r.events, "\"toast\"") == 0);
}

namespace {

/* modules.hud.toast of the debug state JSON. */
std::string hud_toast(Rig &r) {
    cJSON *doc = cJSON_Parse(state_json(r).c_str());
    REQUIRE(doc);
    const cJSON *t = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(doc, "modules"), "hud"),
        "toast");
    std::string out = cJSON_IsString(t) ? t->valuestring : "<none>";
    cJSON_Delete(doc);
    return out;
}

/* Controller page open, hold time one step up; returns the new value. */
double bump_hold(Rig &r) {
    open_page(r, "controller");
    REQUIRE(focus::request_focus(*r.ctx, "v_hold", -1));
    r.tick();
    const double h0 = tval(r, "hold.scale");
    r.click(FGP_BTN_DPAD_RIGHT);
    const double h1 = tval(r, "hold.scale");
    REQUIRE(h1 > h0);
    return h1;
}

void press_done(Rig &r) {
    REQUIRE(focus::request_focus(*r.ctx, "b_settings_back", -1));
    r.tick();
    r.click(FGP_BTN_SOUTH);
    r.tick();
    REQUIRE_FALSE(libscreens::any_open(*r.ctx));
}

const std::string kTuningWriteToast =
    std::string("Settings not saved: can't write ") + fgp::config::kUserTuningFile;

} // namespace

TEST_CASE("libscreens: Done with a failing tuning write toasts and keeps the session value") {
    Rig r({}, true, "/user");
    r.tick();
    const double h1 = bump_hold(r);
    r.fh.write_ok = false;
    r.events.clear();
    press_done(r);
    CHECK(count_events(r.events, "\"event\":\"toast\"") == 1);
    CHECK(count_events(r.events, kTuningWriteToast) == 1);
    CHECK(hud_toast(r) == kTuningWriteToast);
    CHECK(tval(r, "hold.scale") == doctest::Approx(h1));
    CHECK(r.fh.files.count(fgp::config::kUserTuningFile) == 0);
    CHECK(r.fh.files.count(fgp::config::kUserSettingsFile) == 0);
    CHECK_FALSE(r.fh.writes.empty()); /* it did try */
}

TEST_CASE("libscreens: a failing settings write (layout change) toasts fallout-gamepad.json") {
    Rig r({}, true, "/user");
    r.tick();
    const std::string before = fgp::bindings::preset(*r.ctx);
    open_page(r, "controller");
    REQUIRE(focus::request_focus(*r.ctx, "c_layout", -1));
    r.tick();
    r.click(FGP_BTN_DPAD_RIGHT);
    r.tick();
    r.fh.write_ok = false;
    r.events.clear();
    press_done(r);
    /* the tuning write fails too (the fake host fails every write) */
    const std::string both = std::string("Settings not saved: can't write ") +
                             fgp::config::kUserSettingsFile + ", " + fgp::config::kUserTuningFile;
    CHECK(count_events(r.events, "\"event\":\"toast\"") == 1);
    CHECK(hud_toast(r) == both);
    r.tick();
    const std::string after = fgp::bindings::preset(*r.ctx);
    CHECK(after != before); /* applied for the session */
    CHECK(r.fh.files.count(fgp::config::kUserSettingsFile) == 0);
}

TEST_CASE("libscreens: a failing settings write alone toasts only fallout-gamepad.json") {
    Rig r({}, true, "/user");
    r.tick();
    open_page(r, "controller");
    REQUIRE(focus::request_focus(*r.ctx, "c_layout", -1));
    r.tick();
    r.click(FGP_BTN_DPAD_RIGHT);
    r.tick();
    r.fh.write_fail_path = fgp::config::kUserSettingsFile;
    r.events.clear();
    press_done(r);
    CHECK(count_events(r.events, "\"event\":\"toast\"") == 1);
    CHECK(hud_toast(r) ==
          std::string("Settings not saved: can't write ") + fgp::config::kUserSettingsFile);
    CHECK(r.fh.files.count(fgp::config::kUserTuningFile) == 1);
    CHECK(r.fh.files.count(fgp::config::kUserSettingsFile) == 0);
}

TEST_CASE("libscreens: an unparsable tuning file is not overwritten and the toast says so") {
    Rig r({}, true, "/user");
    r.fh.set_file(fgp::config::kUserTuningFile, "{ broken", 1);
    r.tick();
    bump_hold(r);
    r.events.clear();
    press_done(r);
    const std::string text =
        std::string("Settings not saved: ") + fgp::config::kUserTuningFile + " has an error";
    CHECK(count_events(r.events, "\"event\":\"toast\"") == 1);
    CHECK(hud_toast(r) == text);
    auto it = r.fh.files.find(fgp::config::kUserTuningFile);
    REQUIRE(it != r.fh.files.end());
    CHECK(it->second.data == "{ broken");
}

TEST_CASE("libscreens: the close verb saves and toasts on failure too") {
    Rig r({}, true, "/user");
    r.tick();
    const double h1 = bump_hold(r);
    r.fh.write_ok = false;
    r.events.clear();
    REQUIRE(libscreens::run(*r.ctx, "close"));
    r.tick();
    CHECK_FALSE(libscreens::any_open(*r.ctx));
    CHECK(count_events(r.events, "\"event\":\"toast\"") == 1);
    CHECK(hud_toast(r) == kTuningWriteToast);
    CHECK(tval(r, "hold.scale") == doctest::Approx(h1));
}

TEST_CASE("libscreens: swap confirm/cancel and layout apply on Done, to the user settings layer") {
    Rig r({}, true, "/user");
    r.tick();
    open_page(r, "controller");
    REQUIRE(focus::request_focus(*r.ctx, "c_swap", -1));
    r.tick();
    const uint32_t gen = fgp::config::generation(*r.ctx);
    r.click(FGP_BTN_DPAD_RIGHT);
    r.tick();
    int32_t pos = -1;
    CHECK(libscreens::query_value(*r.ctx, "c_swap", &pos));
    CHECK(pos == 1);
    /* pending: nothing applied yet, so A still activates on the page */
    CHECK(fgp::config::generation(*r.ctx) == gen);
    CHECK_FALSE(fgp::config::user_settings(*r.ctx));
    REQUIRE(focus::request_focus(*r.ctx, "b_settings_back", -1));
    r.tick();
    r.click(FGP_BTN_SOUTH); /* Done */
    r.tick();
    CHECK_FALSE(libscreens::any_open(*r.ctx));
    const cJSON *us = fgp::config::user_settings(*r.ctx);
    REQUIRE(us);
    const cJSON *rm =
        cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(us, "bindings"), "remap");
    REQUIRE(cJSON_IsObject(rm));
    CHECK(std::string(cJSON_GetObjectItemCaseSensitive(rm, "a")->valuestring) == "b");
    auto it = r.fh.files.find(fgp::config::kUserSettingsFile);
    REQUIRE(it != r.fh.files.end());
    CHECK(it->second.data.find("\"remap\"") != std::string::npos);

    /* reopened, the swap reads as on; Y now is still Y, and B (physical) is confirm */
    open_page(r, "controller");
    CHECK(libscreens::query_value(*r.ctx, "c_swap", &pos));
    CHECK(pos == 1);
    REQUIRE(focus::request_focus(*r.ctx, "b_settings_back", -1));
    r.tick();
    r.click(FGP_BTN_EAST); /* = confirm after the swap */
    r.tick();
    CHECK_FALSE(libscreens::any_open(*r.ctx));
}

TEST_CASE("libscreens: the page draws a panel and the focus frame on top") {
    Rig r;
    r.fh.state.screen_w = 640;
    r.fh.state.screen_h = 480;
    r.tick();
    open_page(r, "tuning");
    r.click(FGP_BTN_DPAD_DOWN); /* pad mode */
    const fgp_draw_list *dl = fgp_get_draw_list(r.ctx);
    REQUIRE(dl->cmd_count > 10);
    focus::FocusInfo fi;
    REQUIRE(focus::current(*r.ctx, &fi));
    /* the last outline is the frame (rim, amber) around the focused row; only the hud's glyph
       badges come after it */
    int li = dl->cmd_count - 1;
    while (li > 0 && dl->cmds[li].op == FGP_DRAW_GLYPH)
        --li;
    const fgp_draw_cmd &last = dl->cmds[li];
    CHECK(last.op == FGP_DRAW_RECT_OUTLINE);
    CHECK(last.rect.x < fi.focus.x);
    CHECK(last.rect.x + last.rect.w > fi.focus.x + fi.focus.w);
    /* the panel (the first fill; the focus module's own frame comes before it) lies on screen */
    int first_fill = 0;
    while (first_fill < dl->cmd_count && dl->cmds[first_fill].op != FGP_DRAW_RECT_FILL)
        ++first_fill;
    REQUIRE(first_fill < 3);
    const fgp_draw_cmd &panel = dl->cmds[first_fill];
    CHECK(panel.rect.x >= 0);
    CHECK(panel.rect.y >= 0);
    CHECK(panel.rect.x + panel.rect.w <= 640);
    CHECK(panel.rect.y + panel.rect.h <= 480);
}

TEST_CASE("libscreens: recovery chord closes the pages") {
    Rig r;
    r.tick();
    open_page(r, "tuning");
    REQUIRE(libscreens::any_open(*r.ctx));
    fgp::reset_all(*r.ctx, fgp::ResetReason::RecoveryChord);
    r.tick();
    CHECK_FALSE(libscreens::any_open(*r.ctx));
    CHECK(r.top() != "libscreen");
}

/* Named for the screen-dumps ctest fixture (-tc="*fgp_debug_dump_screen*"): the generated screen
   documents and a live dump of an open page are kept for the schema checks. */
TEST_CASE("libscreens: generated screens and fgp_debug_dump_screen of an open page") {
    Rig r;
    r.fh.state.screen_w = 640;
    r.fh.state.screen_h = 480;
    r.tick();
    open_page(r, "tuning");
    char *json = nullptr;
    REQUIRE(fgp_debug_dump_screen(r.ctx, &json) == FGP_OK);
    std::string dump = json;
    fgp_free(json);
    CHECK(dump.find("\"fgp.tuning\"") != std::string::npos);
    CHECK(dump.find("\"lib_tuning\"") != std::string::npos);
#ifdef FGP_TEST_OUT_DIR
    const std::string out = FGP_TEST_OUT_DIR;
    mkdir(out.c_str(), 0777);
    mkdir((out + "/dumps").c_str(), 0777);
    mkdir((out + "/libscreens").c_str(), 0777);
    std::ofstream(out + "/dumps/lib_tuning.json", std::ios::binary) << dump;
    for (const std::string &page : libscreens::page_ids()) {
        std::string doc = libscreens::screen_json(*r.ctx, page);
        REQUIRE_FALSE(doc.empty());
        std::ofstream(out + "/libscreens/lib_" + page + ".json", std::ios::binary) << doc;
    }
#endif
}

TEST_CASE("libscreens: a bound that names another tunable steps on its static range") {
    Rig r;
    r.tick();
    open_page(r, "tuning");
    /* walk.run_off: 0.30 .. walk.run_on (static max 0.95) */
    REQUIRE(focus::request_focus(*r.ctx, "v_walk_run_off", -1));
    r.tick();
    const double v0 = tval(r, "walk.run_off");
    int32_t p0 = 0, p1 = 0;
    REQUIRE(libscreens::query_value(*r.ctx, "v_walk_run_off", &p0));
    r.click(FGP_BTN_DPAD_LEFT);
    const double v1 = tval(r, "walk.run_off");
    CHECK(v1 < v0);
    CHECK(v0 - v1 < 0.05);
    REQUIRE(libscreens::query_value(*r.ctx, "v_walk_run_off", &p1));
    CHECK(p1 < p0);
    /* a step clamped at the bound still reads as a change to the walker's query */
    REQUIRE(fgp_tunable_set(r.ctx, "walk.run_off", 0.305) == FGP_OK);
    REQUIRE(libscreens::query_value(*r.ctx, "v_walk_run_off", &p0));
    r.click(FGP_BTN_DPAD_LEFT);
    CHECK(tval(r, "walk.run_off") == doctest::Approx(0.30));
    REQUIRE(libscreens::query_value(*r.ctx, "v_walk_run_off", &p1));
    CHECK(p1 < p0);
}
