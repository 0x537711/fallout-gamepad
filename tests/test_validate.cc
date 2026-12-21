/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* L10: focus-graph validator.
 *
 * Fixture bundles (tests/fixtures/invalid and valid, one JSON file each) hold everything one
 * validator run needs: {"expect": "<check name>" | null, "screens": {"<profile>": {"<id>":
 * <screen>}}, "snapshots": [...], "contexts": <contexts.json>, "bindings": <bindings file>}. Each
 * invalid bundle must produce exactly its expected error code (or, for a warning code, that warning
 * and no error). */

#include "doctest.h"

#include "focus/validate.h"

#include "cJSON.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace fgp::focus;

#ifndef FGP_FIXTURE_DIR
#define FGP_FIXTURE_DIR "tests/fixtures"
#endif

namespace {

std::string read_file(const std::string &path) {
    std::ifstream f(path, std::ios::binary);
    REQUIRE_MESSAGE(f.good(), "cannot open " << path);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

std::vector<std::string> list_json(const std::string &dir) {
    std::vector<std::string> out;
    if (DIR *d = opendir(dir.c_str())) {
        while (dirent *e = readdir(d)) {
            std::string n = e->d_name;
            if (n.size() > 5 && n.compare(n.size() - 5, 5, ".json") == 0)
                out.push_back(n.substr(0, n.size() - 5));
        }
        closedir(d);
    }
    std::sort(out.begin(), out.end());
    return out;
}

/* The engine's letter keys are their ASCII codes; nothing else resolves (so a bad name is an
   unresolvable_name error, as with a real host). */
int32_t test_key(void *, const char *name) {
    return std::strlen(name) == 1 ? static_cast<unsigned char>(name[0]) : -1;
}

std::string print(const cJSON *v) {
    char *p = cJSON_PrintUnformatted(v);
    std::string s = p ? p : "";
    cJSON_free(p);
    return s;
}

struct Run {
    std::string expect; /* empty = valid */
    Report report;
};

Run run_bundle(const std::string &path) {
    Run r;
    std::string text = read_file(path);
    cJSON *root = cJSON_Parse(text.c_str());
    REQUIRE_MESSAGE(root, "bad JSON in " << path);
    const cJSON *ex = cJSON_GetObjectItemCaseSensitive(root, "expect");
    if (cJSON_IsString(ex))
        r.expect = ex->valuestring;

    SourceSet src;
    ValidateInput in;
    ConditionNames conds;
    const cJSON *screens = cJSON_GetObjectItemCaseSensitive(root, "screens");
    REQUIRE(cJSON_IsObject(screens));
    for (const cJSON *p = screens->child; p; p = p->next) {
        in.profiles.push_back(p->string);
        for (const cJSON *s = p->child; s; s = s->next)
            src.add(p->string, s->string,
                    std::string("screens/") + p->string + "/" + s->string + ".json",
                    cJSON_Duplicate(s, 1));
    }
    const cJSON *snaps = cJSON_GetObjectItemCaseSensitive(root, "snapshots");
    in.snapshots_given = snaps != nullptr;
    int i = 0;
    for (const cJSON *s = snaps ? snaps->child : nullptr; s; s = s->next, ++i) {
        Snapshot sn;
        sn.origin = "snapshot[" + std::to_string(i) + "]";
        std::string t = print(s), err;
        REQUIRE_MESSAGE(parse_snapshot(t.data(), t.size(), &conds, &sn, &err), err);
        in.snapshots.push_back(sn);
    }
    BindingData bd;
    const cJSON *ctx = cJSON_GetObjectItemCaseSensitive(root, "contexts");
    const cJSON *bind = cJSON_GetObjectItemCaseSensitive(root, "bindings");
    if (ctx) {
        std::string t = print(ctx);
        load_contexts(&bd, t.data(), t.size(), "contexts.json", &r.report);
    }
    if (bind) {
        std::string t = print(bind);
        load_bindings(&bd, t.data(), t.size(), "bindings/default.json", &r.report);
    }
    if (ctx || bind)
        in.bindings = &bd;
    /* G02 glyph checks: the shipped atlas */
    in.atlas = &fgp::overlay::embedded_atlas();
    in.sources = &src;
    in.compile.user = &conds;
    in.compile.resolve_key = test_key;
    in.compile.condition_bit = ConditionNames::callback;
    validate_set(in, &r.report);
    cJSON_Delete(root);
    return r;
}

Check check_by_name(const std::string &name) {
    for (int i = 0; i < kCheckCount; ++i)
        if (name == check_name(static_cast<Check>(i)))
            return static_cast<Check>(i);
    FAIL("unknown check name " << name);
    return Check::Schema;
}

} // namespace

TEST_CASE("validator: check names are unique and stable") {
    std::set<std::string> names;
    for (int i = 0; i < kCheckCount; ++i)
        CHECK(names.insert(check_name(static_cast<Check>(i))).second);
    /* spot-check the public identifiers tools and CI logs match on */
    CHECK(std::string(check_name(Check::Unreachable)) == "unreachable");
    CHECK(std::string(check_name(Check::StickClick)) == "stick_click");
    CHECK(std::string(check_name(Check::Coverage)) == "coverage");
    CHECK(check_severity(Check::NoBack) == Severity::Error);
    CHECK(check_severity(Check::Asymmetric) == Severity::Warning);
    CHECK(check_severity(Check::ReachBudget) == Severity::Warning);
}

TEST_CASE("validator: each invalid fixture yields exactly its expected code") {
    std::string dir = std::string(FGP_FIXTURE_DIR) + "/invalid";
    std::vector<std::string> files = list_json(dir);
    REQUIRE(files.size() >= 20);
    for (const std::string &f : files) {
        CAPTURE(f);
        Run r = run_bundle(dir + "/" + f + ".json");
        REQUIRE(!r.expect.empty());
        CHECK(r.expect == f); /* fixture files are named after their code */
        Check want = check_by_name(r.expect);
        std::string all = r.report.text();
        CAPTURE(all);
        if (check_severity(want) == Severity::Error) {
            CHECK(r.report.errors() >= 1);
            for (const Finding &fi : r.report.findings)
                if (fi.severity() == Severity::Error)
                    CHECK(fi.check == want);
        } else {
            CHECK(r.report.errors() == 0);
            CHECK(r.report.has(want));
        }
    }
}

TEST_CASE("validator: every static check has an invalid fixture") {
    std::string dir = std::string(FGP_FIXTURE_DIR) + "/invalid";
    std::vector<std::string> files = list_json(dir);
    for (int i = 0; i < kCheckCount; ++i) {
        Check c = static_cast<Check>(i);
        /* skipped checks, runtime-only and CLI-only codes are covered by unit tests below */
        if (c == Check::CheckSkipped || c == Check::NodeUnresolvedLive || c == Check::KeyUnresolved)
            continue;
        /* retired with the hint bar (owner decision 2026-12-19): never emitted */
        if (c == Check::HintUnbound || c == Check::ActionUnhinted || c == Check::HintLabel ||
            c == Check::HintOverflow)
            continue;
        CAPTURE(check_name(c));
        CHECK(std::find(files.begin(), files.end(), check_name(c)) != files.end());
    }
}

TEST_CASE("validator: valid fixtures pass") {
    std::string dir = std::string(FGP_FIXTURE_DIR) + "/valid";
    std::vector<std::string> files = list_json(dir);
    REQUIRE(!files.empty());
    for (const std::string &f : files) {
        CAPTURE(f);
        Run r = run_bundle(dir + "/" + f + ".json");
        std::string all = r.report.text();
        CAPTURE(all);
        CHECK(r.expect.empty());
        CHECK(r.report.errors() == 0);
        for (const Finding &fi : r.report.findings)
            CHECK(fi.check != Check::Asymmetric);
        if (f == "menu-full") /* with snapshot and bindings nothing is skipped */
            CHECK(r.report.findings.empty());
    }
}

TEST_CASE("validator: the real main menu passes against the E03 snapshots, both profiles") {
    SourceSet src;
    ConditionNames conds;
    for (const char *p : {"fo2", "fo1in2"}) {
        std::string t =
            read_file(std::string(FGP_FIXTURE_DIR) + "/screens/" + p + "/mainmenu.json");
        std::vector<Diag> diags;
        REQUIRE(src.add_text(p, "mainmenu", std::string("screens/") + p + "/mainmenu.json",
                             t.data(), t.size(), &diags));
    }
    ValidateInput in;
    in.sources = &src;
    in.profiles = {"fo2", "fo1in2"};
    in.snapshots_given = true;
    for (const char *p : {"fo2", "fo1in2"}) {
        Snapshot sn;
        sn.origin = std::string("e03-mainmenu-") + p + ".json";
        std::string t = read_file(std::string(FGP_FIXTURE_DIR) + "/snapshots/" + sn.origin), err;
        REQUIRE_MESSAGE(parse_snapshot(t.data(), t.size(), &conds, &sn, &err), err);
        CHECK(sn.profile == p);
        CHECK(sn.name == "mainmenu");
        in.snapshots.push_back(sn);
    }
    in.compile.resolve_key = test_key;
    Report rep;
    validate_set(in, &rep);
    std::string all = rep.text();
    CAPTURE(all);
    CHECK(rep.errors() == 0);
    for (const Finding &f : rep.findings)
        CHECK(f.check == Check::CheckSkipped); /* only "L06 data not there yet" */

    SUBCASE("an extra button on the live menu is caught") {
        UiState ui = in.snapshots[0].ui;
        fgp_ui_element e = ui.windows[0].elements[0];
        e.element_id = 99;
        e.code_up = 120; /* 'x' */
        e.rect.y += 400;
        ui.windows[0].elements.push_back(e);
        std::vector<Diag> diags;
        auto s = compile_screen(src, "fo2", "mainmenu", CompileOptions(), &diags);
        REQUIRE(s);
        Report live;
        validate_snapshot(*s, ui, -1, nullptr, nullptr, "live", &live);
        CHECK(live.errors() == 1);
        CHECK(live.has(Check::Coverage));
    }
}

TEST_CASE("validator: stick-click rule") {
    CHECK(gesture_uses_click("l3", false));
    CHECK(gesture_uses_click("hold_l3", false));
    CHECK(gesture_uses_click("R3", true));
    CHECK(gesture_uses_click("tap_r3", true));
    CHECK_FALSE(gesture_uses_click("l3", true));
    CHECK_FALSE(gesture_uses_click("lb", false));
    CHECK_FALSE(gesture_uses_click("rl3x", false));

    const char *contexts = R"({"contexts": {
        "global": {"sticks": {"ls": "walk", "rs": "off"}},
        "world": {"parent": "global"},
        "world.select": {"parent": "world", "sticks": {"rs": "select"}},
        "ui": {"parent": "global", "sticks": {"ls": "nav", "rs": "scroll"}},
        "loose": {}
    }})";
    Report rep;
    BindingData bd;
    REQUIRE(load_contexts(&bd, contexts, std::strlen(contexts), "contexts.json", &rep));
    CHECK(bd.stick_role("world", true) == "off");
    CHECK(bd.stick_role("world.select", true) == "select");
    CHECK(bd.stick_role("world.select", false) == "walk");
    CHECK(bd.stick_role("loose", true).empty());

    auto run = [&](const char *bindings) {
        BindingData b = bd;
        Report r;
        load_bindings(&b, bindings, std::strlen(bindings), "bindings.json", &r);
        validate_binding_data(b, {}, &r);
        return r;
    };
    /* R3 in the world, where the right stick is idle: allowed */
    CHECK(run(R"({"contexts": {"world": {"inputs": {"r3": "host:toggle_lights"}}}})").errors() ==
          0);
    /* R3 where the right stick steers (inherited roles count), or is undeclared: refused */
    CHECK(run(R"({"contexts": {"world.select": {"inputs": {"r3": {"press": "x"}}}}})")
              .has(Check::StickClick));
    CHECK(run(R"({"contexts": {"ui": {"inputs": {"r3": {"tap": "x", "pending": true}}}}})")
              .has(Check::StickClick));
    CHECK(run(R"({"contexts": {"loose": {"inputs": {"r3": "x"}}}})").has(Check::StickClick));
    /* L3 never, not even where the left stick were off */
    CHECK(run(R"({"contexts": {"world": {"inputs": {"l3": "x"}}}})").has(Check::StickClick));
    /* stick clicks cannot be remapped either */
    CHECK(run(R"({"remap": {"r3": "a"}})").has(Check::StickClick));
    /* stick roles may come from the bindings file (L06 keeps them there) */
    {
        BindingData b;
        Report r;
        const char *bs = R"({"contexts": {"world": {"sticks": {"ls": "walk", "rs": "off"},
            "inputs": {"r3": "x"}}, "ui": {"sticks": {"rs": "scroll"}, "inputs": {"r3": "y"}}}})";
        const char *cs = R"({"contexts": [{"id": "world"}, {"id": "ui"}]})";
        load_contexts(&b, cs, std::strlen(cs), "contexts.json", &r);
        load_bindings(&b, bs, std::strlen(bs), "bindings.json", &r);
        validate_binding_data(b, {}, &r);
        CHECK(r.errors() == 1);
        REQUIRE(r.has(Check::StickClick));
        CHECK(r.findings[0].path == "$.contexts.ui.inputs.r3");
    }
    /* a user diff unbinding it ("none") clears the error */
    {
        BindingData b = bd;
        Report r;
        const char *def = R"({"contexts": {"ui": {"inputs": {"l3": "x", "a": "nav.activate"}}}})";
        const char *diff = R"({"contexts": {"ui": {"inputs": {"l3": "none"}}}})";
        load_bindings(&b, def, std::strlen(def), "default.json", &r);
        load_bindings(&b, diff, std::strlen(diff), "user.json", &r);
        validate_binding_data(b, {}, &r);
        CHECK(r.errors() == 0);
        bool pending = true;
        CHECK(b.bound("ui", "nav.activate", &pending));
        CHECK_FALSE(pending);
    }
    /* without a context list the r3 half is skipped with a warning; l3 is still refused */
    {
        BindingData b;
        Report r;
        const char *bs = R"({"contexts": {"world": {"inputs": {"r3": "x", "l3": {"hold": "y"}}}}})";
        load_bindings(&b, bs, std::strlen(bs), "bindings.json", &r);
        validate_binding_data(b, {}, &r);
        CHECK(r.errors() == 1);
        CHECK(r.has(Check::StickClick));
        CHECK(r.has(Check::CheckSkipped));
    }
}

TEST_CASE("validator: screen bindings follow the stick-click rule too") {
    const char *screen = R"({
      "context": "menu", "match": {"screen_tag": "menu"}, "entry": "a",
      "fallback_chain": ["a"], "back": "a",
      "bindings": {"r3": "nav.commit"},
      "nodes": {"a": {"type": "button", "bind": {"element": {"code_up": 1}},
        "edges": {"up": "edge", "down": "edge", "left": "edge", "right": "edge"},
        "glyph": {"anchor": "on_button", "focus": "nav.activate"},
        "bindings": {"l3": "nav.commit"}}}
    })";
    std::vector<Diag> diags;
    auto s = compile_text(screen, "fo2", "menu", CompileOptions(), &diags);
    REQUIRE(s);
    Report rep;
    validate_screen(*s, nullptr, &rep);
    int stick = 0;
    for (const Finding &f : rep.findings)
        stick += f.check == Check::StickClick;
    CHECK(stick == 1); /* l3 on the node; r3 needs the context list: skipped */
    CHECK(rep.has(Check::CheckSkipped));
}

TEST_CASE("validator: report formats") {
    Report r;
    r.add(Check::Unreachable, "fo2", "menu", "screens/fo2/menu.json", "$.nodes.d", "lost");
    r.add(Check::Asymmetric, "fo2", "menu", "screens/fo2/menu.json", "$.nodes.a", "one-way");
    CHECK(r.errors() == 1);
    CHECK(r.warnings() == 1);
    CHECK(r.findings[0].str() ==
          "error[unreachable] fo2/menu: screens/fo2/menu.json: $.nodes.d: lost");
    std::string text = r.text();
    CHECK(text.find("error[unreachable]") < text.find("warning[asymmetric]"));
    cJSON *j = cJSON_Parse(r.json().c_str());
    REQUIRE(j);
    CHECK(cJSON_IsFalse(cJSON_GetObjectItem(j, "ok")));
    const cJSON *fs = cJSON_GetObjectItem(j, "findings");
    REQUIRE(cJSON_GetArraySize(fs) == 2);
    CHECK(std::string(cJSON_GetObjectItem(cJSON_GetArrayItem(fs, 0), "code")->valuestring) ==
          "unreachable");
    CHECK(std::string(cJSON_GetObjectItem(cJSON_GetArrayItem(fs, 1), "severity")->valuestring) ==
          "warning");
    cJSON_Delete(j);
}

TEST_CASE("validator: snapshot parse errors name the path") {
    ConditionNames n;
    Snapshot sn;
    std::string err;
    const char *bad = R"({"format": "fgp-snapshot", "version": 1, "windows": [{"id": 1}]})";
    CHECK_FALSE(parse_snapshot(bad, std::strlen(bad), &n, &sn, &err));
    CHECK(err.find("$.windows[0]") != std::string::npos);
    const char *conds = R"({"format": "fgp-snapshot", "version": 1, "screen_tag": "x",
        "conditions": [{"name": "in_dialog", "bit": 5}], "windows": []})";
    REQUIRE(parse_snapshot(conds, std::strlen(conds), &n, &sn, &err));
    CHECK(sn.ui.conditions == n.bit("in_dialog"));
    CHECK(sn.ui.screen_tag == "x");
}
