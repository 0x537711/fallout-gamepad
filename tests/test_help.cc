/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* T3.4: the Controls help table (widgets/help.h) from the live bindings. */

#include "doctest.h"

#include "bind_rig.h"
#include "context/context.h"
#include "input/bindings.h"
#include "input/gesture.h"
#include "overlay_test_util.h"
#include "tuning/tunables.h"
#include "widgets/help.h"

#include <cstdio>
#include <set>
#include <string>
#include <vector>

using bindtest::Rig;
namespace bd = fgp::bindings;
namespace help = fgp::help;
namespace tunables = fgp::tunables;

namespace {

const char *const kPresets[] = {"default", "southpaw", "x-wheel"};

help::Table table_for(Rig &r, const char *preset) {
    REQUIRE(bd::set_preset(*r.ctx, preset) == FGP_OK);
    r.tick();
    return help::build(*r.ctx);
}

const help::Section *section_with(const help::Table &t, const std::string &ctx_id) {
    for (const help::Section &s : t.sections)
        for (const std::string &c : s.context_ids)
            if (c == ctx_id)
                return &s;
    return nullptr;
}

const help::Row *row(const help::Section *s, const std::string &id) {
    if (!s)
        return nullptr;
    for (const help::Row &r : s->rows)
        if (r.id == id)
            return &r;
    return nullptr;
}

/* Every bound input exactly once per member context, one row per stick with a real role. */
void check_coverage(Rig &r, const help::Table &t) {
    for (const help::Section &s : t.sections) {
        for (int c : s.contexts) {
            INFO("section " << s.id << " context " << fgp::context::id_of(*r.ctx, c));
            std::multiset<int> covered;
            int role_rows[2] = {0, 0};
            for (const help::Row &row : s.rows) {
                covered.insert(row.inputs.begin(), row.inputs.end());
                if (row.stick >= 0)
                    ++role_rows[row.stick];
            }
            std::multiset<int> bound;
            for (int i = 0; i < fgp::gesture::kInputCount; ++i)
                if (bd::lookup_in(*r.ctx, c, i))
                    bound.insert(i);
            CHECK(covered == bound); /* equal multisets: no input twice, none missing */
            for (int k = 0; k < 2; ++k) {
                const bd::Role role =
                    bd::stick_role_in(*r.ctx, c, k ? bd::Stick::Right : bd::Stick::Left);
                const int want = role != bd::Role::Off && role != bd::Role::Nav ? 1 : 0;
                CHECK(role_rows[k] == want);
            }
        }
    }
}

void check_golden(const std::string &text, const char *name) {
    const std::string path = ovtest::golden_path(name);
    if (ovtest::update_golden()) {
        REQUIRE(ovtest::write_file(path, text.data(), text.size()));
        MESSAGE("golden updated: " << path);
        return;
    }
    std::vector<uint8_t> want;
    REQUIRE_MESSAGE(ovtest::read_file(path, want),
                    "missing golden " << path << " (run with FGP_UPDATE_GOLDEN=1)");
    const std::string w(want.begin(), want.end());
    if (w != text)
        MESSAGE("got:\n" << text);
    CHECK(w == text);
}

bool looks_raw(const std::string &text) {
    if (text.find("host:") != std::string::npos || text.find("key:") != std::string::npos ||
        text.find("cmd:") != std::string::npos || text.find("seq:") != std::string::npos)
        return true;
    /* "ns.id": a lowercase word, a dot, a lowercase word, with no space */
    for (size_t i = 1; i + 1 < text.size(); ++i)
        if (text[i] == '.' && text[i - 1] >= 'a' && text[i - 1] <= 'z' && text[i + 1] >= 'a' &&
            text[i + 1] <= 'z')
            return true;
    return false;
}

void check_labelled(const help::Table &t, const std::string &what) {
    for (const help::Section &s : t.sections)
        for (const help::Row &row : s.rows) {
            INFO(what << ": " << s.id << "/" << row.id << ": " << row.text);
            CHECK_FALSE(row.raw);
            CHECK_FALSE(looks_raw(row.text));
            CHECK_FALSE(looks_raw(s.title));
        }
}

} // namespace

TEST_CASE("help: every bound input of every shown context appears in exactly one row") {
    Rig r;
    r.tick();
    for (const char *p : kPresets) {
        INFO("preset " << p);
        const help::Table t = table_for(r, p);
        REQUIRE(t.sections.size() > 10);
        check_coverage(r, t);
    }
}

TEST_CASE("help: golden text, default preset") {
    Rig r;
    r.tick();
    check_golden(help::to_text(table_for(r, "default")), "help_default.txt");
}

TEST_CASE("help: golden text, southpaw preset") {
    Rig r;
    r.tick();
    check_golden(help::to_text(table_for(r, "southpaw")), "help_southpaw.txt");
}

TEST_CASE("help: southpaw changes physical inputs, not actions") {
    Rig r;
    r.tick();
    const help::Table d = table_for(r, "default");
    const help::Table s = table_for(r, "southpaw");
    REQUIRE(d.sections.size() == s.sections.size());
    for (size_t k = 0; k < d.sections.size(); ++k) {
        const help::Section &a = d.sections[k], &b = s.sections[k];
        CHECK(a.id == b.id);
        REQUIRE(a.rows.size() == b.rows.size());
        for (size_t i = 0; i < a.rows.size(); ++i) {
            INFO(a.id << "/" << a.rows[i].id);
            CHECK(a.rows[i].id == b.rows[i].id);
            CHECK(a.rows[i].text == b.rows[i].text);
        }
    }
    const help::Section *walk_d = section_with(d, "world.walk");
    const help::Section *walk_s = section_with(s, "world.walk");
    REQUIRE(walk_d);
    REQUIRE(walk_s);
    /* lb <-> rb, lt <-> rt */
    CHECK(row(walk_d, "rb")->glyph == "rb");
    CHECK(row(walk_s, "rb")->glyph == "lb");
    CHECK(row(walk_s, "rb")->input_text == "LB");
    CHECK(row(walk_d, "lt")->glyph == "lt");
    CHECK(row(walk_s, "lt")->glyph == "rt");
    CHECK(row(walk_s, "rt")->glyph == "lt");
    /* the LS walk row is on the right stick, the RS browse row on the left */
    CHECK(row(walk_d, "stick_ls")->glyph == "ls");
    CHECK(row(walk_s, "stick_ls")->glyph == "rs");
    CHECK(row(walk_s, "stick_ls")->input_text == "Right stick");
    CHECK(row(walk_d, "stick_rs")->glyph == "rs");
    CHECK(row(walk_s, "stick_rs")->glyph == "ls");
    /* the ui left-stick group -> right stick; the dialog rs group -> left stick */
    const help::Section *menus_s = section_with(s, "mainmenu");
    REQUIRE(menus_s);
    CHECK(row(section_with(d, "mainmenu"), "ls")->glyph == "ls");
    CHECK(row(menus_s, "ls")->glyph == "rs");
    CHECK(row(section_with(d, "dialog"), "rs")->glyph == "rs");
    CHECK(row(section_with(s, "dialog"), "rs")->glyph == "ls");
    /* the face buttons and the D-pad keep their glyphs */
    CHECK(row(walk_s, "a")->glyph == "a");
    CHECK(row(walk_s, "dpad_lr")->glyph == "dpad_lr");
    /* the aim stick follows: hold A steers with the physical right stick under Southpaw */
    CHECK(row(walk_d, "a")->detail.find("Left stick steers") != std::string::npos);
    CHECK(row(walk_s, "a")->detail.find("Right stick steers") != std::string::npos);
    /* the overlay title names the physical button */
    CHECK(section_with(d, "world.look")->title == "While LT is held");
    CHECK(section_with(s, "world.look")->title == "While RT is held");
}

TEST_CASE("help: every action in the shipped bindings has a label") {
    Rig r;
    r.tick();
    const char *const keys[] = {"hold.radial_mode",        "hold.camera_mode",
                                "hold.end_turn_mode",      "hold.sneak_mode",
                                "hold.aimed_shot_on_hold", "guard.movie_skip_mode"};
    for (const char *p : kPresets) {
        check_labelled(table_for(r, p), p);
        for (const char *key : keys) {
            const int idx = tunables::find(*r.ctx, key);
            REQUIRE_MESSAGE(idx >= 0, key);
            const tunables::Def *d = tunables::def(*r.ctx, idx);
            const int n = d->type == tunables::Type::Bool ? 2 : static_cast<int>(d->values.size());
            REQUIRE(n >= 2);
            const double def = tunables::value(*r.ctx, idx);
            for (int v = 0; v < n; ++v) {
                REQUIRE(tunables::set(*r.ctx, idx, v) == FGP_OK);
                r.tick();
                check_labelled(help::build(*r.ctx),
                               std::string(p) + " " + key + "=" + std::to_string(v));
            }
            REQUIRE(tunables::set(*r.ctx, idx, def) == FGP_OK);
            r.tick();
        }
    }
}

TEST_CASE("help: a tunable variant changes the row") {
    Rig r;
    r.tick();
    help::Table t = help::build(*r.ctx);
    const help::Row *a = row(section_with(t, "world.walk"), "a");
    REQUIRE(a);
    CHECK(a->detail.find("stays open") == std::string::npos);
    CHECK(a->detail.find("hold 300 ms (hold.action_wheel_ms)") != std::string::npos);
    REQUIRE(fgp_tunable_set(r.ctx, "hold.radial_mode", 1) == FGP_OK); /* toggle */
    r.tick();
    t = help::build(*r.ctx);
    a = row(section_with(t, "world.walk"), "a");
    REQUIRE(a);
    CHECK(a->detail.find("stays open; A picks") != std::string::npos);
    /* hold times follow hold.scale */
    REQUIRE(fgp_tunable_set(r.ctx, "hold.scale", 1.5) == FGP_OK);
    r.tick();
    t = help::build(*r.ctx);
    CHECK(row(section_with(t, "world.walk"), "a")->detail.find("hold 450 ms") != std::string::npos);
}

TEST_CASE("help: hidden and unreachable contexts") {
    {
        Rig r;
        r.tick();
        const help::Table t = help::build(*r.ctx);
        for (const char *id : {"osk", "world.select", "world", "ui", "global"})
            CHECK_MESSAGE(section_with(t, id) == nullptr, id);
        for (const char *id : {"world.walk", "combat.turn", "world.look", "radial.object",
                               "radial.item", "movie", "fallback"})
            CHECK_MESSAGE(section_with(t, id) != nullptr, id);
    }
    {
        /* a layer that binds select.browse brings world.select back (in world.walk, where the
           default loot modifier would override a binding in world) */
        Rig r({R"({"bindings":{"contexts":{"world.walk":{"inputs":{
            "lb":{"held":"select.browse"}}}}}})"});
        r.tick();
        const help::Table t = help::build(*r.ctx);
        const help::Section *s = section_with(t, "world.select");
        REQUIRE(s);
        CHECK(s->title == "While browsing things");
        CHECK(row(section_with(t, "world.walk"), "lb")->text == "Hold: Browse things");
    }
}

TEST_CASE("help: merged menu section") {
    Rig r;
    r.tick();
    const help::Table t = help::build(*r.ctx);
    const help::Section *m = section_with(t, "mainmenu");
    REQUIRE(m);
    CHECK(m == section_with(t, "loot"));
    CHECK(m == section_with(t, "libscreen"));
    CHECK(m->title == "Menus and screens");
    CHECK(m->also.compare(0, 17, "Also: Main menu, ") == 0);
    for (const char *id : {"options", "dialog", "inventory", "worldmap"}) {
        const help::Section *s = section_with(t, id);
        REQUIRE_MESSAGE(s, id);
        CHECK_MESSAGE(s != m, id);
        CHECK(s->contexts.size() == 1);
        CHECK(s->also.empty());
    }
    CHECK(section_with(t, "options")->title == "Options");
    CHECK(row(section_with(t, "options"), "y")->text == "Controller settings");
    /* the four left-stick directions are one row; the nav role adds none */
    CHECK(row(m, "ls")->text == "Move focus");
    CHECK(row(m, "dpad")->text == "Move focus");
    CHECK(row(m, "stick_ls") == nullptr);
    CHECK(row(m, "stick_rs")->text == "Scroll");
}

TEST_CASE("help: a mod layer relabels and adds") {
    Rig r({R"({"help":{"actions":{"host:reload":"Nachladen"}}})",
           R"({"contexts":[{"id":"mod.fishing","parent":"ui"}],
               "rules":[{"context":"mod.fishing","when":{"var":"mod.fishing"}}],
               "bindings":{"contexts":{"mod.fishing":{"inputs":{"x":"nav.secondary"}}}}})"});
    r.tick();
    const help::Table t = help::build(*r.ctx);
    CHECK(row(section_with(t, "world.walk"), "x")->text == "Nachladen");
    const help::Section *s = section_with(t, "mod.fishing");
    REQUIRE(s);
    CHECK(s->title == "mod.fishing");
    CHECK(s->id == "mod_fishing");
    CHECK(s->contexts.size() == 1);
    /* everything else stays labelled */
    CHECK(row(section_with(t, "world.walk"), "a")->text ==
          "Tap: Use or talk  \xC2\xB7  Hold: Action wheel");
}

/* The binding layer drops an entry whose host action does not resolve (bindings.cc
   parse_action returns false, compile_entry skips the entry), so it never reaches a row: the
   page shows no row rather than a dim one. Dim rows are kept for actions that resolve later. */
TEST_CASE("help: an unresolved host action has no row") {
    Rig r;
    r.fh.actions.erase("reload");
    r.tick();
    REQUIRE(bd::set_preset(*r.ctx, "default") == FGP_OK); /* reload the tables */
    r.tick();
    const help::Table t = help::build(*r.ctx);
    const help::Section *walk = section_with(t, "world.walk");
    REQUIRE(walk);
    CHECK(row(walk, "x") == nullptr);
    CHECK(row(walk, "a") != nullptr);
    for (const help::Section &s : t.sections)
        for (const help::Row &rw : s.rows)
            CHECK_FALSE(rw.dim);
}
