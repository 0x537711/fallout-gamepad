/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Live graph walker (L13): walk_graph through the runner, the full pipeline and a FakeHost that
 * plays the engine's part (the pointer moves the cursor, the element under it reports hovered,
 * a click on Options opens a preferences window that Esc closes). */

#include "doctest.h"

#include "bind_rig.h"
#include "cJSON.h"
#include "fake_host/fake_host.h"
#include "fake_host/snapshot.h"
#include "fallout_gamepad/fallout_gamepad.h"

#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

using namespace fgp_test;

namespace {

constexpr uint64_t kPoll = 16000;
const char kScript[] = "/scripts/walk.fgps";
const std::string kSnapshot = std::string(FGP_FIXTURE_DIR) + "/../../snapshots/fo2/mainmenu-1.json";

/* With FGP_TEST_RESULT_DIR set, result.json and the walk reports are exported for the schema
   checks (ctest harness-results / result-schema / walk-report-schema). */
void export_file(const std::string &sub, const std::string &name, const std::string &json) {
    const char *dir = std::getenv("FGP_TEST_RESULT_DIR");
    if (!dir || !*dir || json.empty())
        return;
    std::ofstream f(std::string(dir) + "/" + sub + name + ".json", std::ios::binary);
    f << json;
}

std::string script(const std::string &walk_line) {
    return "# fgps v1\n"
           "profile fo2\n"
           "timeout 120s\n"
           "wait_until focus=new 5s\n"
           "step\n" +
           walk_line +
           "\n"
           "exit\n";
}

struct WalkRig {
    FakeHost fh;
    fgp_ctx *ctx = nullptr;
    uint64_t now = 0;
    std::string name;
    bool hover = true; /* the engine reports the element under the cursor as hovered */
    bool prefs_open = false;
    uint32_t last_buttons = 0;
    size_t keys_seen = 0;

    WalkRig(const std::string &case_name, const std::string &text,
            const std::vector<std::string> &docs = {})
        : name(case_name) {
        fh.set_file(kScript, text, 1);
        fh.keys["escape"] = bindtest::kEscape;
        fh.keys["return"] = bindtest::kReturn;
        fh.int_queries["saves.exist"] = 0;
        load_menu();
        fgp_host h = fh.host();
        fgp_init init;
        fgp_init_defaults(&init);
        init.profile = "fo2";
        init.script_path = kScript;
        init.dump_dir = "/out";
        init.flags = FGP_IF_HARNESS_EXIT | FGP_IF_DISABLE_REAL_DEVICES;
        ctx = fgp_create(&h, &init);
        REQUIRE(ctx);
        int bit = 0;
        for (const std::string &n : bindtest::condition_names())
            REQUIRE(fgp_register_condition(ctx, n.c_str(), uint64_t(1) << bit++) == FGP_OK);
        for (size_t i = 0; i < docs.size(); ++i)
            REQUIRE(fgp_load_data(ctx, docs[i].data(), docs[i].size(),
                                  ("walk-doc-" + std::to_string(i)).c_str()) == FGP_OK);
    }
    ~WalkRig() {
        fgp_destroy(ctx);
        export_file("", "walker-" + name, file("/out/result.json"));
        for (const auto &kv : fh.files)
            if (kv.first.compare(0, 5, "/out/") == 0 && kv.first != "/out/result.json" &&
                kv.first.size() > 5 && kv.first.compare(kv.first.size() - 5, 5, ".json") == 0)
                export_file("walk/", name, kv.second.data);
    }

    void load_menu() {
        std::string err;
        REQUIRE_MESSAGE(load_snapshot_file(fh, kSnapshot, &err), err);
    }

    /* The preferences window the real Options button opens (an unmapped screen). */
    void open_prefs() {
        fh.windows.clear();
        fh.screen_tag = "prefs";
        FakeWindow &w = fh.add_window(40, {320, 120, 640, 480}, "prefs");
        w.flags = FGP_WIN_MODAL;
        fh.add_element(40, 1, {340, 570, 30, 20}, 13);
        fh.add_element(40, 2, {460, 570, 30, 20}, 27);
        prefs_open = true;
    }

    const FakeElement *element_at(int32_t x, int32_t y, int32_t *win) const {
        for (const FakeWindow &w : fh.windows)
            for (const FakeElement &e : w.elements)
                if (x >= e.rect.x && y >= e.rect.y && x < e.rect.x + e.rect.w &&
                    y < e.rect.y + e.rect.h) {
                    *win = w.id;
                    return &e;
                }
        return nullptr;
    }

    /* The engine's side of one frame: apply the pointer, hover, clicks and keys. */
    void engine() {
        fgp_pointer p;
        std::memset(&p, 0, sizeof p);
        p.struct_size = sizeof p;
        fgp_get_pointer(ctx, &p);
        if (p.owned) {
            fh.state.cursor_x = p.x;
            fh.state.cursor_y = p.y;
        }
        int32_t win = -1;
        const FakeElement *under = element_at(fh.state.cursor_x, fh.state.cursor_y, &win);
        for (FakeWindow &w : fh.windows)
            for (FakeElement &e : w.elements) {
                e.flags &= ~static_cast<uint32_t>(FGP_EL_HOVERED);
                if (hover && &e == under)
                    e.flags |= FGP_EL_HOVERED;
            }
        const bool released = (last_buttons & FGP_PTR_LEFT) && !(p.buttons & FGP_PTR_LEFT);
        last_buttons = p.buttons;
        if (released && under && under->code_up == 111 && !prefs_open)
            open_prefs();
        for (; keys_seen < fh.key_events.size(); ++keys_seen)
            if (fh.key_events[keys_seen].key == bindtest::kEscape &&
                fh.key_events[keys_seen].down && prefs_open) {
                load_menu();
                prefs_open = false;
            }
    }

    void poll() {
        now += kPoll;
        fgp_tick(ctx, now);
        fgp_safe_point(ctx, FGP_PHASE_WORLD);
        engine();
    }
    int run(int max_polls = 20000) {
        for (int i = 0; i < max_polls && fh.exit_codes.empty(); ++i)
            poll();
        return fh.exit_codes.empty() ? -1 : fh.exit_codes.back();
    }
    int key_downs_escape() const {
        int n = 0;
        for (const KeyEvent &k : fh.key_events)
            n += k.key == bindtest::kEscape && k.down;
        return n;
    }
    std::string file(const std::string &path) const {
        auto it = fh.files.find(path);
        return it == fh.files.end() ? std::string() : it->second.data;
    }
};

struct Json {
    cJSON *j;
    explicit Json(const std::string &s) : j(cJSON_Parse(s.c_str())) {
        REQUIRE_MESSAGE(j, "not JSON: " << s.substr(0, 200));
    }
    ~Json() { cJSON_Delete(j); }
};

const cJSON *get(const cJSON *o, const char *k) {
    return cJSON_GetObjectItemCaseSensitive(o, k);
}
double num(const cJSON *o, const char *k) {
    const cJSON *v = get(o, k);
    return cJSON_IsNumber(v) ? v->valuedouble : -999;
}
std::string str(const cJSON *o, const char *k) {
    const cJSON *v = get(o, k);
    return cJSON_IsString(v) ? v->valuestring : std::string();
}

/* All messages of an array of strings (report) or notes (result.json), joined. */
std::string joined(const cJSON *arr) {
    std::string s;
    for (const cJSON *it = arr ? arr->child : nullptr; it; it = it->next)
        s += (cJSON_IsString(it) ? std::string(it->valuestring) : str(it, "message")) + "\n";
    return s;
}

const cJSON *edge(const cJSON *report, const char *from, const char *dir) {
    for (const cJSON *e = get(report, "edges")->child; e; e = e->next)
        if (str(e, "from") == from && str(e, "dir") == dir)
            return e;
    return nullptr;
}

const cJSON *node(const cJSON *report, const char *id) {
    for (const cJSON *n = get(report, "nodes")->child; n; n = n->next)
        if (str(n, "id") == id)
            return n;
    return nullptr;
}

bool has(const std::string &s, const std::string &sub) {
    return s.find(sub) != std::string::npos;
}

std::string patch(const std::string &screen_json) {
    return "{\"screens\": {\"mainmenu\": " + screen_json + "}}";
}

} // namespace

TEST_CASE("walker: the shipped fo2 main menu walks clean") {
    WalkRig rig("mainmenu-clean", script("walk_graph report=mm-walk.json frames=on"));
    REQUIRE(rig.run() == 0);
    Json res(rig.file("/out/result.json"));
    CHECK(str(res.j, "status") == "pass");
    const cJSON *walk = get(res.j, "walks")->child;
    REQUIRE(walk);
    CHECK(cJSON_IsTrue(get(walk, "ok")));
    CHECK(str(walk, "screen") == "mainmenu");
    CHECK(num(walk, "visited") == 6);

    Json rep(rig.file("/out/mm-walk.json"));
    INFO(rig.file("/out/mm-walk.json"));
    CHECK(str(rep.j, "format") == "fgp-walk-report");
    CHECK(str(rep.j, "start") == "new");
    const cJSON *sum = get(rep.j, "summary");
    CHECK(num(sum, "nodes") == 6);
    CHECK(num(sum, "visited") == 6);
    CHECK(num(sum, "edges") == 24);
    CHECK(num(sum, "edges_ok") == 24);
    CHECK(num(sum, "validation_errors") == 0);
    /* every declared edge: up/down move along the column (wrapping at the ends), left/right
       bump */
    const char *col[] = {"intro", "new", "load", "options", "credits", "exit"};
    for (int i = 0; i < 6; ++i) {
        const cJSON *up = edge(rep.j, col[i], "up");
        const cJSON *down = edge(rep.j, col[i], "down");
        REQUIRE(up);
        REQUIRE(down);
        CHECK(str(up, "status") == "ok");
        CHECK(str(up, "actual") == col[(i + 5) % 6]);
        CHECK(str(down, "actual") == col[(i + 1) % 6]);
        for (const char *d : {"left", "right"}) {
            const cJSON *e = edge(rep.j, col[i], d);
            REQUIRE(e);
            CHECK(str(e, "expect") == "bump");
            CHECK(cJSON_IsTrue(get(e, "bumped")));
            CHECK(str(e, "actual") == col[i]);
        }
        const cJSON *n = node(rep.j, col[i]);
        REQUIRE(n);
        CHECK(cJSON_IsTrue(get(n, "visited")));
        CHECK(cJSON_IsTrue(get(n, "cursor_inside")));
        CHECK(cJSON_IsTrue(get(n, "hovered")));
        CHECK(str(n, "frame") == std::string("mm-walk-") + col[i] + ".png");
    }
    /* frames=on: one composited capture per node, in the dump dir */
    int frames = 0;
    for (size_t i = 0; i < rig.fh.captures.size(); ++i)
        if (has(rig.fh.captures[i], "/out/mm-walk-")) {
            ++frames;
            CHECK(rig.fh.capture_composited[i] == 1);
        }
    CHECK(frames == 6);
}

TEST_CASE("walker: default report name, no frames") {
    WalkRig rig("mainmenu-default", script("walk_graph"));
    REQUIRE(rig.run() == 0);
    CHECK_FALSE(rig.file("/out/walk-mainmenu.json").empty());
    CHECK(rig.fh.captures.empty());
}

TEST_CASE("walker: a deliberately wrong edge fails with its report entries") {
    /* "wrap" on a plain button: the runtime bumps, the graph promised a move */
    WalkRig rig("wrong-edge", script("walk_graph report=w.json"),
                {patch(R"({"nodes": {"load": {"edges": {"left": "wrap"}}}})")});
    REQUIRE(rig.run() == 1);
    Json rep(rig.file("/out/w.json"));
    INFO(rig.file("/out/w.json"));
    CHECK_FALSE(cJSON_IsTrue(get(rep.j, "ok")));
    const cJSON *e = edge(rep.j, "load", "left");
    REQUIRE(e);
    CHECK(str(e, "status") == "failed");
    CHECK(str(e, "edge") == "wrap");
    CHECK(str(e, "expect") == "any_move");
    CHECK(str(e, "actual") == "load");
    CHECK(cJSON_IsTrue(get(e, "bumped")));
    CHECK(has(str(e, "message"), "focus did not move"));
    CHECK(num(get(rep.j, "summary"), "edges_failed") == 1);
    CHECK(has(joined(get(rep.j, "failures")), "'load' left (wrap): focus did not move"));
    /* the static half of the walk names the same edge */
    bool misuse = false;
    for (const cJSON *f = get(rep.j, "validation")->child; f; f = f->next)
        misuse = misuse ||
                 (str(f, "code") == "edge_misuse" && str(f, "path") == "$.nodes.load.edges.left");
    CHECK(misuse);
    /* and result.json carries the failures on the walk_graph line */
    Json res(rig.file("/out/result.json"));
    CHECK(str(res.j, "status") == "fail");
    CHECK(has(joined(get(res.j, "failures")), "focus did not move"));
    CHECK(num(get(res.j, "failures")->child, "line") == 6);
}

TEST_CASE("walker: an unreachable node fails as not visited") {
    /* a node on the plaque area that no edge leads to */
    WalkRig rig("unreachable", script("walk_graph report=w.json"), {patch(R"({"nodes": {"orphan": {
                    "type": "button", "bind": {"region": {"rect": [600, 600, 40, 40]}},
                    "edges": {"up": "exit", "down": "intro", "left": "edge", "right": "edge"},
                    "glyph": {"anchor": "none", "reason": "test fixture"}}}})")});
    REQUIRE(rig.run() == 1);
    Json rep(rig.file("/out/w.json"));
    INFO(rig.file("/out/w.json"));
    const cJSON *n = node(rep.j, "orphan");
    REQUIRE(n);
    CHECK(cJSON_IsTrue(get(n, "present")));
    CHECK_FALSE(cJSON_IsTrue(get(n, "visited")));
    CHECK(has(str(n, "unreached"), "not reachable over the declared edges from 'new'"));
    CHECK(num(get(rep.j, "summary"), "visited") == 6);
    CHECK(num(get(rep.j, "summary"), "nodes") == 7);
    const std::string fails = joined(get(rep.j, "failures"));
    CHECK(has(fails, "'orphan' was not visited"));
    CHECK(has(fails, "error[unreachable]"));
    /* the rest still walks clean */
    CHECK(num(get(rep.j, "summary"), "edges_failed") == 0);
}

TEST_CASE("walker: an element that never reports hovered fails 'not hovered'") {
    WalkRig rig("not-hovered", script("walk_graph report=w.json"));
    rig.hover = false;
    REQUIRE(rig.run() == 1);
    Json rep(rig.file("/out/w.json"));
    const std::string fails = joined(get(rep.j, "failures"));
    INFO(fails);
    CHECK(has(fails, "'new' is focused but not hovered"));
    for (const char *id : {"intro", "new", "load", "options", "credits", "exit"}) {
        const cJSON *n = node(rep.j, id);
        REQUIRE(n);
        CHECK(cJSON_IsTrue(get(n, "visited")));
        CHECK(cJSON_IsTrue(get(n, "cursor_inside")));
        CHECK(cJSON_IsFalse(get(n, "hovered")));
        CHECK(has(fails, std::string("'") + id + "' is focused but not hovered"));
    }
    const cJSON *e = edge(rep.j, "new", "down");
    REQUIRE(e);
    CHECK(str(e, "status") == "failed");
    CHECK(str(e, "actual") == "load");
    CHECK(has(str(e, "message"), "not hovered"));
}

TEST_CASE("walker: presses follow a user remap") {
    /* the pad's up and down are swapped: nav.up is the physical dpad_down now */
    WalkRig rig("remap", script("walk_graph report=w.json"),
                {R"({"bindings": {"remap": {"dpad_up": "dpad_down", "dpad_down": "dpad_up"}}})"});
    REQUIRE(rig.run() == 0);
    Json rep(rig.file("/out/w.json"));
    CHECK(num(get(rep.j, "summary"), "edges_ok") == 24);
}

TEST_CASE("walker: activate=safe opens the screen and backs out with B") {
    WalkRig rig("activate-safe",
                script("walk_graph report=w.json frames=on activate=safe safe=options"));
    REQUIRE(rig.run() == 0);
    Json rep(rig.file("/out/w.json"));
    INFO(rig.file("/out/w.json"));
    const cJSON *a = get(rep.j, "activations")->child;
    REQUIRE(a);
    CHECK(str(a, "node") == "options");
    CHECK(cJSON_IsTrue(get(a, "ok")));
    CHECK(str(a, "frame") == "w-options-activated.png");
    CHECK(num(get(rep.j, "summary"), "activations_ok") == 1);
    CHECK(num(get(rep.j, "summary"), "edges_ok") == 24);
    CHECK(rig.key_downs_escape() >= 1);
}

TEST_CASE("walker: activate=safe fails when the screen does not change") {
    WalkRig rig("activate-noop", script("walk_graph report=w.json activate=safe safe=credits"));
    REQUIRE(rig.run() == 1);
    Json rep(rig.file("/out/w.json"));
    const cJSON *a = get(rep.j, "activations")->child;
    REQUIRE(a);
    CHECK_FALSE(cJSON_IsTrue(get(a, "ok")));
    CHECK(has(joined(get(rep.j, "failures")), "'credits' activate: the screen did not change"));
}

TEST_CASE("walker: a node absent for 2 s is node_unresolved_live, not a failure") {
    WalkRig rig("unresolved-live", script("walk_graph report=w.json"), {patch(R"({"nodes": {
                    "intro": {"edges": {"left": "ghost"}},
                    "ghost": {"type": "button", "bind": {"element": {"code_up": 999}},
                              "edges": {"up": "edge", "down": "edge", "left": "edge",
                                        "right": "intro"},
                              "glyph": {"anchor": "on_button", "focus": "nav.activate"}}}})")});
    REQUIRE(rig.run() == 0);
    Json rep(rig.file("/out/w.json"));
    INFO(rig.file("/out/w.json"));
    const cJSON *n = node(rep.j, "ghost");
    REQUIRE(n);
    CHECK_FALSE(cJSON_IsTrue(get(n, "present")));
    CHECK(num(get(rep.j, "summary"), "absent") == 1);
    const cJSON *e = edge(rep.j, "intro", "left");
    REQUIRE(e);
    CHECK(str(e, "status") == "skipped");
    bool live = false;
    for (const cJSON *f = get(rep.j, "validation")->child; f; f = f->next)
        live =
            live || (str(f, "code") == "node_unresolved_live" && str(f, "severity") == "warning");
    CHECK(live);
    CHECK(has(joined(get(rep.j, "warnings")), "warning[node_unresolved_live]"));
    CHECK(num(get(rep.j, "summary"), "duration_ms") >= 2000);
}

TEST_CASE("walker: no focus graph on top fails without walking") {
    WalkRig rig("no-graph", "# fgps v1\nprofile fo2\nwalk_graph\nexit\n");
    rig.fh.screen_tag = "prefs";
    REQUIRE(rig.run() == 1);
    Json res(rig.file("/out/result.json"));
    CHECK(has(joined(get(res.j, "failures")), "walk_graph needs a focus-graph screen on top"));
    Json rep(rig.file("/out/walk-none.json"));
    CHECK(cJSON_IsTrue(get(rep.j, "aborted")));
}

TEST_CASE("walker: screen= must match the screen on top") {
    WalkRig rig("wrong-screen", script("walk_graph screen=inventory"));
    REQUIRE(rig.run() == 1);
    Json res(rig.file("/out/result.json"));
    CHECK(has(joined(get(res.j, "failures")), "the script asked for 'inventory'"));
}

namespace {

/* A list of three rows (2000-2002) with Town/World-like button 84 past its end. */
const char *kListDoc = R"({"screens": {"listtest": {
  "context": "ui",
  "match": { "has_element": [ { "code_up": 84 }, { "code_up": 2000 } ] },
  "entry": { "fixed": "rows" },
  "fallback_chain": ["rows", "tw"],
  "nodes": {
    "rows": { "type": "list", "bind": { "element": { "code_up": { "from": 2000, "to": 2002 } } },
              "empty_fallback": "tw",
              "edges": { "up": "edge", "down": "tw", "left": "edge", "right": "edge" },
              "glyph": { "anchor": "none", "reason": "test fixture" } },
    "tw": { "type": "button", "bind": { "element": { "code_up": 84 } },
            "edges": { "up": "rows@memory", "down": "edge", "left": "edge", "right": "edge" },
            "glyph": { "anchor": "none", "reason": "test fixture" } }
  },
  "back": "focus:rows"
}}})";

std::string list_script(const std::string &walk_line) {
    return "# fgps v1\nprofile fo2\ntimeout 120s\nwait_until focus=rows 5s\nstep\n" + walk_line +
           "\nexit\n";
}

void list_window(WalkRig &rig) {
    rig.fh.windows.clear();
    rig.fh.screen_tag = "";
    rig.fh.add_window(50, {320, 120, 640, 480}, "list");
    for (int i = 0; i < 3; ++i)
        rig.fh.add_element(50, 1 + i, {400, 200 + 30 * i, 100, 20}, 2000 + i);
    rig.fh.add_element(50, 9, {400, 400, 100, 20}, 84);
}

} // namespace

TEST_CASE("walker: lists=run tests a list's up/down by pressing to its end") {
    WalkRig rig("lists-run", list_script("walk_graph report=w.json lists=run"), {kListDoc});
    list_window(rig);
    const int code = rig.run();
    INFO(rig.file("/out/result.json"));
    REQUIRE(code == 0);
    Json rep(rig.file("/out/w.json"));
    INFO(rig.file("/out/w.json"));
    CHECK(str(get(rep.j, "options"), "lists") == "run");
    const cJSON *down = edge(rep.j, "rows", "down");
    REQUIRE(down);
    CHECK(str(down, "status") == "ok");
    CHECK(str(down, "actual") == "tw");
    const cJSON *up = edge(rep.j, "rows", "up");
    REQUIRE(up);
    CHECK(str(up, "status") == "ok");
    CHECK(num(get(rep.j, "summary"), "visited") == 2);
}

TEST_CASE("walker: by default a multi-row list's up/down are skipped (lists=node)") {
    WalkRig rig("lists-node", list_script("walk_graph report=w.json"), {kListDoc});
    list_window(rig);
    REQUIRE(rig.run() == 1); /* tw is only reachable past the list's end */
    Json rep(rig.file("/out/w.json"));
    const cJSON *down = edge(rep.j, "rows", "down");
    REQUIRE(down);
    CHECK(str(down, "status") == "skipped");
    CHECK(has(joined(get(rep.j, "failures")), "'tw' was not visited"));
}
