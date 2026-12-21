/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* L09: focus-graph model and compiler, screen dump. */

#include "doctest.h"

#include "fake_host/fake_host.h"
#include "fake_host/snapshot.h"
#include "focus/graph.h"
#include "focus/module.h"
#include "focus/ui.h"
#include "focus/validate.h"

#include "cJSON.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <sys/stat.h>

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

std::string screen_path(const char *profile, const char *id) {
    return std::string(FGP_FIXTURE_DIR) + "/screens/" + profile + "/" + id + ".json";
}

/* Add a fixture screen file to `src` under its real origin. */
void add_fixture(SourceSet &src, const char *profile, const char *id) {
    std::string text = read_file(screen_path(profile, id));
    std::vector<Diag> diags;
    std::string origin = std::string("screens/") + profile + "/" + id + ".json";
    REQUIRE(src.add_text(profile, id, origin, text.data(), text.size(), &diags));
}

std::string all(const std::vector<Diag> &diags) {
    std::string s;
    for (const Diag &d : diags)
        s += "[" + std::string(diag_code_name(d.code)) + "] " + d.str() + "\n";
    return s;
}

bool has_diag(const std::vector<Diag> &diags, DiagCode code, const std::string &path) {
    for (const Diag &d : diags)
        if (d.code == code && d.path == path)
            return true;
    return false;
}

const Node &node(const Screen &s, const char *id) {
    int i = s.node_index(id);
    REQUIRE_MESSAGE(i >= 0, "no node " << id);
    return s.nodes[static_cast<size_t>(i)];
}

std::unique_ptr<const Screen> compile_fixture(const char *profile, const char *id,
                                              const CompileOptions &opt = CompileOptions()) {
    SourceSet src;
    add_fixture(src, "fo2", "mainmenu");
    add_fixture(src, "fo2", "kitchen_sink");
    add_fixture(src, "fo1in2", "mainmenu");
    std::vector<Diag> diags;
    std::unique_ptr<const Screen> s = compile_screen(src, profile, id, opt, &diags);
    INFO(all(diags));
    REQUIRE(s);
    CHECK(diags.empty());
    return s;
}

/* Host-side resolution used by the kitchen-sink fixture. */
int32_t test_key(void *, const char *name) {
    static const struct {
        const char *name;
        int32_t key;
    } keys[] = {{"f", 102}, {"enter", 13}, {"escape", 27}, {"plus", 43}, {"minus", 45}};
    for (const auto &k : keys)
        if (!std::strcmp(k.name, name))
            return k.key;
    return -1;
}

bool test_condition(void *, const char *name, uint64_t *bit) {
    if (!std::strcmp(name, "in_dialog")) {
        *bit = 1u << 3;
        return true;
    }
    if (!std::strcmp(name, "in_combat")) {
        *bit = 1u << 1;
        return true;
    }
    return false;
}

CompileOptions test_options() {
    CompileOptions o;
    o.resolve_key = test_key;
    o.condition_bit = test_condition;
    return o;
}

} // namespace

/* ---- string forms ------------------------------------------------------------------------ */

TEST_CASE("graph: edge syntax") {
    struct Case {
        const char *text;
        bool ok;
        EdgeKind kind;
        const char *name;
        int32_t arg;
    } cases[] = {
        {"edge", true, EdgeKind::Edge, "", 0},
        {"wrap", true, EdgeKind::Wrap, "", 0},
        {"scroll", true, EdgeKind::Scroll, "", 0},
        {"computed", true, EdgeKind::Computed, "", 0},
        {"adjust:+1", true, EdgeKind::Adjust, "", 1},
        {"adjust:-10", true, EdgeKind::Adjust, "", -10},
        {"exit:done", true, EdgeKind::Exit, "done", 0},
        {"items[3]", true, EdgeKind::ListIndex, "items", 3},
        {"items[-1]", true, EdgeKind::ListIndex, "items", -1},
        {"items@memory", true, EdgeKind::ListMemory, "items", 0},
        {"items@nearest", true, EdgeKind::ListNearest, "items", 0},
        {"load_game", true, EdgeKind::Node, "load_game", 0},
        {"adjust:1", false, EdgeKind::None, "", 0},
        {"adjust:+0", false, EdgeKind::None, "", 0},
        {"adjust:+-1", false, EdgeKind::None, "", 0},
        {"exit:", false, EdgeKind::None, "", 0},
        {"items[x]", false, EdgeKind::None, "", 0},
        {"items[1", false, EdgeKind::None, "", 0},
        {"items@first", false, EdgeKind::None, "", 0},
        {"Load", false, EdgeKind::None, "", 0},
        {"", false, EdgeKind::None, "", 0},
    };
    for (const Case &c : cases) {
        CAPTURE(c.text);
        EdgeKind k = EdgeKind::None;
        std::string name;
        int32_t arg = 0;
        bool ok = parse_edge_syntax(c.text, &k, &name, &arg);
        CHECK(ok == c.ok);
        if (ok) {
            CHECK(k == c.kind);
            CHECK(name == c.name);
            CHECK(arg == c.arg);
        }
    }
}

TEST_CASE("graph: rule syntax") {
    Rule r;
    std::string err;
    REQUIRE(parse_rule("saves.exist", &r, &err));
    CHECK(r.op == Rule::NonZero);
    CHECK(r.name == "saves.exist");
    REQUIRE(parse_rule("!barter.open", &r, &err));
    CHECK(r.op == Rule::Zero);
    REQUIRE(parse_rule("elevator.floor(2) >= 1", &r, &err));
    CHECK(r.name == "elevator.floor");
    CHECK(r.arg == 2);
    CHECK(r.op == Rule::Ge);
    CHECK(r.value == 1);
    REQUIRE(parse_rule("cond:in_combat", &r, &err));
    CHECK(r.condition);
    CHECK(r.name == "in_combat");
    CHECK_FALSE(parse_rule("x >", &r, &err));
    CHECK_FALSE(parse_rule("!x == 1", &r, &err));
    CHECK_FALSE(parse_rule("", &r, &err));
    CHECK_FALSE(parse_rule("x(1", &r, &err));
}

/* ---- fixtures ------------------------------------------------------------------------------ */

TEST_CASE("graph: main menu compiles with resolved references") {
    auto s = compile_fixture("fo2", "mainmenu");
    CHECK(s->id == "mainmenu");
    CHECK(s->profile == "fo2");
    CHECK(s->context == "mainmenu");
    CHECK(s->root);
    CHECK(s->match.screen_tag == "mainmenu");
    CHECK(s->match.window_tag == "mainmenu");
    REQUIRE(s->nodes.size() == 6);
    const char *order[] = {"intro", "new", "load", "options", "credits", "exit"};
    for (size_t i = 0; i < 6; ++i)
        CHECK(s->nodes[i].id == order[i]);

    CHECK(s->entry.kind == Entry::RuleKind);
    CHECK(s->entry.rule.name == "saves.exist");
    REQUIRE(s->entry.then_entry);
    REQUIRE(s->entry.else_entry);
    CHECK(s->entry.then_entry->target.target == s->node_index("load"));
    CHECK(s->entry.else_entry->target.target == s->node_index("new"));
    CHECK(s->fallback_chain == std::vector<int>{s->node_index("new"), s->node_index("exit")});

    const Node &intro = node(*s, "intro");
    CHECK(intro.edges[int(Dir::Up)].kind == EdgeKind::Node);
    CHECK(intro.edges[int(Dir::Up)].target == s->node_index("exit"));
    CHECK(intro.edges[int(Dir::Down)].target == s->node_index("new"));
    CHECK(intro.edges[int(Dir::Left)].kind == EdgeKind::Edge);
    CHECK(intro.edges[int(Dir::PageUp)].kind == EdgeKind::None);
    CHECK(intro.bind.kind == BindKind::Element);
    CHECK(intro.bind.element.codes[int(CodeSlot::Up)].lo == 105);
    CHECK(intro.activate.kind == ActKind::Click);
    CHECK(intro.glyph.anchor == Anchor::OnButton);
    CHECK(intro.glyph.focus == "nav.activate");

    /* The highlight covers the plaque and its label; the click rect stays the 39x39 button. */
    CHECK(intro.focus_rect.kind == FocusRect::Pad);
    fgp_rect hl = intro.focus_rect.apply(fgp_rect{205, 29, 39, 39}, fgp_rect{0, 0, 1280, 720});
    CHECK(hl.x == 185);
    CHECK(hl.y == 23);
    CHECK(hl.w == 20 + 39 + 226);
    CHECK(hl.h == 6 + 39 + 5);

    CHECK(s->back.kind == Back::Bump);
    CHECK(s->commit_node == -1);
    CHECK_FALSE(s->has_adjusters());
}

TEST_CASE("graph: kitchen sink covers every node, bind, edge, activation, entry and back form") {
    auto s = compile_fixture("fo2", "kitchen_sink", test_options());

    std::set<NodeType> types;
    std::set<BindKind> binds;
    std::set<EdgeKind> edges;
    std::set<ActKind> acts;
    std::set<FocusRect::Kind> rects;
    auto add_act = [&](const Activation &a) {
        acts.insert(a.kind);
        for (const Activation &st : a.seq)
            acts.insert(st.kind);
    };
    for (const Node &n : s->nodes) {
        types.insert(n.type);
        if (n.is_list())
            types.insert(n.item_type);
        binds.insert(n.bind.kind);
        rects.insert(n.focus_rect.kind);
        for (const Edge &e : n.edges)
            edges.insert(e.kind);
        edges.insert(n.empty_fallback.kind);
        for (const Activation *a :
             {&n.activate, &n.secondary, &n.tertiary, &n.on_focus, &n.inc, &n.dec})
            add_act(*a);
    }
    CHECK(types.size() == 6);
    CHECK(binds.size() == 6);
    CHECK(rects.size() == 4);
    for (EdgeKind k :
         {EdgeKind::Node, EdgeKind::ListIndex, EdgeKind::ListMemory, EdgeKind::ListNearest,
          EdgeKind::RegionMemory, EdgeKind::Edge, EdgeKind::Wrap, EdgeKind::Scroll,
          EdgeKind::Adjust, EdgeKind::Exit, EdgeKind::Computed}) {
        CAPTURE(edge_kind_name(k));
        CHECK(edges.count(k) == 1);
    }
    for (ActKind k : {ActKind::None, ActKind::Click, ActKind::RightClick, ActKind::HoldClick,
                      ActKind::Key, ActKind::Host, ActKind::Cmd, ActKind::OpenOsk, ActKind::Seq}) {
        CAPTURE(act_kind_name(k));
        CHECK(acts.count(k) == 1);
    }

    /* match */
    CHECK(s->match.window_w == 640);
    CHECK(s->match.modal == 1);
    REQUIRE(s->match.conditions.size() == 2);
    CHECK(s->match.conditions[0].bit == (1u << 3));
    CHECK(s->match.conditions[1].negate);
    CHECK(s->match.has_elements.size() == 2);

    /* entry: rule -> memory with subject key / memory string */
    CHECK(s->entry.kind == Entry::RuleKind);
    CHECK(s->entry.rule.condition);
    CHECK(s->entry.rule.bit == (1u << 3));
    CHECK(s->entry.then_entry->kind == Entry::Memory);
    CHECK(s->entry.then_entry->memory_key == "barter.trader");
    CHECK(s->entry.then_entry->target.kind == EdgeKind::ListMemory);
    CHECK(s->entry.else_entry->kind == Entry::Memory);
    CHECK(s->entry.else_entry->target.target == s->node_index("done"));

    /* back: nested rules ending in focus / activate node / key */
    CHECK(s->back.kind == Back::RuleKind);
    CHECK(s->back.rule.op == Rule::Ne);
    CHECK(s->back.then_back->kind == Back::Focus);
    CHECK(s->back.then_back->focus.target == s->node_index("cancel"));
    CHECK(s->back.else_back->kind == Back::RuleKind);
    CHECK(s->back.else_back->then_back->kind == Back::ActivateNode);
    CHECK(s->back.else_back->else_back->kind == Back::Act);
    CHECK(s->back.else_back->else_back->act.key == 27);

    /* regions and tabs */
    REQUIRE(s->regions.size() == 4);
    CHECK(s->regions[1].tab == s->node_index("tab_a"));
    CHECK(s->regions[2].entry == s->node_index("special"));
    CHECK(s->regions[0].entry == s->node_index("tab_a"));
    CHECK(node(*s, "qty").region == 2);
    CHECK(node(*s, "tab_b").edges[int(Dir::Down)].kind == EdgeKind::RegionMemory);
    CHECK(node(*s, "tab_b").edges[int(Dir::Down)].target == 2);

    /* lists, controls */
    const Node &items = node(*s, "items");
    CHECK(items.bind.element.codes[int(CodeSlot::Enter)].lo == 1000);
    CHECK(items.bind.element.codes[int(CodeSlot::Enter)].hi == 1019);
    CHECK(items.scroll_controls ==
          std::vector<int>{s->node_index("items_up"), s->node_index("items_down")});
    CHECK(items.empty_fallback.target == s->node_index("done"));
    CHECK(items.secondary.label == "hint.item_menu");
    CHECK(items.edges[int(Dir::Down)].kind == EdgeKind::Exit);
    CHECK_FALSE(node(*s, "items_up").focusable());
    CHECK(node(*s, "items_up").bind.role == Dir::Up);
    const Node &offer = node(*s, "offer");
    CHECK(offer.bind.count == -1);
    CHECK(offer.bind.count_query == "barter.offer_count");
    CHECK(offer.edges[int(Dir::Down)].arg == -1);
    const Node &qty = node(*s, "qty");
    CHECK(qty.adjust_controls ==
          std::vector<int>{s->node_index("qty_minus"), s->node_index("qty_plus")});
    CHECK(qty.edges[int(Dir::PageUp)].arg == 10);
    CHECK(qty.edges[int(Dir::Left)].arg == -1);
    CHECK(node(*s, "qty_minus").bind.element.nth == 0);
    CHECK(node(*s, "qty_plus").bind.role == Dir::Right);
    const Node &special = node(*s, "special");
    CHECK(special.inc.key == 43);
    CHECK(special.dec.key == 45);
    CHECK(special.activate.kind == ActKind::None); /* adjuster items: no A by default */
    CHECK(special.on_focus.kind == ActKind::Click);
    CHECK(s->has_adjusters());

    /* key codes, windows, asym, fallback */
    CHECK(node(*s, "flag").bind.element.codes[int(CodeSlot::Up)].lo == 102);
    CHECK(node(*s, "flag").asym == (1u << int(Dir::Right)));
    CHECK(node(*s, "flag").glyph.dx == 1);
    CHECK(node(*s, "stats").asym == 0x3Fu);
    CHECK(node(*s, "stats").fallback == s->node_index("flag"));
    CHECK(node(*s, "stats").activate.kind == ActKind::None);
    CHECK(node(*s, "stats").glyph.anchor == Anchor::None);
    CHECK(node(*s, "stats").bind.element.window.kind == WindowRef::Any);
    CHECK(node(*s, "name").bind.window.kind == WindowRef::Tag);
    CHECK(node(*s, "name").activate.kind == ActKind::OpenOsk);

    /* activations */
    const Node &done = node(*s, "done");
    CHECK(s->commit_node == s->node_index("done"));
    REQUIRE(done.activate.seq.size() == 2);
    CHECK(done.activate.seq[1].key == 13);
    CHECK(done.glyph.always == "nav.commit");
    const Node &talk = node(*s, "talk");
    CHECK(talk.activate.kind == ActKind::RightClick);
    CHECK(talk.activate.label == "hint.talk");
    CHECK(talk.secondary.target == s->node_index("stats"));
    REQUIRE(talk.bindings.size() == 1);
    CHECK(talk.bindings[0].gesture == "menu");
    CHECK(node(*s, "done_tag").bind.anchor_node == s->node_index("done"));

    /* screen-level bits */
    REQUIRE(s->ignore.size() == 1);
    CHECK(s->ignore[0].reason == "decorative lamp; does nothing");
    REQUIRE(s->guards.size() == 2);
    CHECK(s->guards[1].kind == Guard::ReplySet);
    CHECK(s->guards[1].list == s->node_index("items"));
    CHECK(s->guards[1].tunable == "guard.dialogue_ms");
    REQUIRE(s->bindings.size() == 3);
    CHECK(s->bindings[0].gesture == "lb");
    CHECK(s->bindings[0].action == "nav.region_prev");
}

TEST_CASE("graph: names the host cannot resolve are errors only with a resolver") {
    /* Without a resolver: key names stay unresolved, condition bits stay 0. */
    auto s = compile_fixture("fo2", "kitchen_sink");
    CHECK(node(*s, "flag").bind.element.codes[int(CodeSlot::Up)].key == "f");
    CHECK(node(*s, "flag").bind.element.codes[int(CodeSlot::Up)].lo == -1);
    CHECK(s->match.conditions[0].bit == 0);

    CompileOptions opt;
    opt.resolve_key = [](void *, const char *) -> int32_t { return -1; };
    opt.condition_bit = [](void *, const char *, uint64_t *) { return false; };
    SourceSet src;
    add_fixture(src, "fo2", "kitchen_sink");
    std::vector<Diag> diags;
    CHECK_FALSE(compile_screen(src, "fo2", "kitchen_sink", opt, &diags));
    INFO(all(diags));
    CHECK(has_diag(diags, DiagCode::UnknownKeyName, "$.nodes.flag.bind.element.code_up"));
    CHECK(has_diag(diags, DiagCode::UnknownKeyName, "$.nodes.special.inc"));
    CHECK(has_diag(diags, DiagCode::UnknownCondition, "$.match.conditions[0]"));
    CHECK(has_diag(diags, DiagCode::UnknownCondition, "$.entry.rule"));
}

/* ---- extends and layering -------------------------------------------------------------------- */

TEST_CASE("graph: fo1in2 extends fo2 and overrides only the highlight rects") {
    auto base = compile_fixture("fo2", "mainmenu");
    auto s = compile_fixture("fo1in2", "mainmenu");
    CHECK(s->profile == "fo1in2");
    CHECK(s->origin == "screens/fo1in2/mainmenu.json");
    CHECK(s->layers ==
          std::vector<std::string>{"screens/fo2/mainmenu.json", "screens/fo1in2/mainmenu.json"});
    REQUIRE(s->nodes.size() == base->nodes.size());
    for (size_t i = 0; i < s->nodes.size(); ++i) {
        const Node &a = base->nodes[i], &b = s->nodes[i];
        CHECK(a.id == b.id);
        for (int d = 0; d < kDirCount; ++d)
            CHECK(a.edges[d].text == b.edges[d].text);
        CHECK(a.bind.element.codes[int(CodeSlot::Up)].lo ==
              b.bind.element.codes[int(CodeSlot::Up)].lo);
        CHECK(b.focus_rect.v[0] == 13);
        CHECK(b.focus_rect.v[2] == 236);
        CHECK(a.focus_rect.v[0] == 20);
    }
    CHECK(s->entry.kind == Entry::RuleKind);
    CHECK(s->root);
}

TEST_CASE("graph: extends chains, null deletes, cycles and missing bases") {
    SourceSet src;
    add_fixture(src, "fo2", "mainmenu");
    add_fixture(src, "fo1in2", "mainmenu");
    std::vector<Diag> diags;
    /* fo1ce extends fo1in2 extends fo2; drops Intro and relinks its neighbours. */
    const char *fo1ce = R"({"extends": "fo1in2",
        "nodes": {"intro": null,
                  "new": {"edges": {"up": "exit"}},
                  "exit": {"edges": {"down": "new"}}}})";
    REQUIRE(src.add_text("fo1ce", "mainmenu", "screens/fo1ce/mainmenu.json", fo1ce,
                         std::strlen(fo1ce), &diags));
    auto s = compile_screen(src, "fo1ce", "mainmenu", CompileOptions(), &diags);
    INFO(all(diags));
    REQUIRE(s);
    CHECK(s->layers.size() == 3);
    CHECK(s->node_index("intro") == -1);
    CHECK(s->nodes.size() == 5);
    CHECK(node(*s, "new").edges[int(Dir::Up)].target == s->node_index("exit"));
    CHECK(node(*s, "new").focus_rect.v[0] == 13); /* from fo1in2 */

    const char *a = R"({"extends": "pb"})";
    const char *b = R"({"extends": "pa"})";
    src.add_text("pa", "x", "screens/pa/x.json", a, std::strlen(a), &diags);
    src.add_text("pb", "x", "screens/pb/x.json", b, std::strlen(b), &diags);
    diags.clear();
    CHECK_FALSE(compile_screen(src, "pa", "x", CompileOptions(), &diags));
    CHECK(has_diag(diags, DiagCode::Extends, "$.extends"));

    const char *c = R"({"extends": "nowhere"})";
    src.add_text("pc", "mainmenu", "screens/pc/mainmenu.json", c, std::strlen(c), &diags);
    diags.clear();
    CHECK_FALSE(compile_screen(src, "pc", "mainmenu", CompileOptions(), &diags));
    REQUIRE(diags.size() == 1);
    CHECK(diags[0].code == DiagCode::Extends);
    CHECK(diags[0].origin == "screens/pc/mainmenu.json");

    diags.clear();
    CHECK_FALSE(compile_screen(src, "fo2", "nonexistent", CompileOptions(), &diags));
    CHECK(diags.size() == 1);
}

TEST_CASE("graph: mod patches layer over the profile and can add screens") {
    SourceSet src;
    add_fixture(src, "fo2", "mainmenu");
    std::string err;
    cJSON *patch = cJSON_Parse(R"({"nodes": {"options": {"label": "Settings"}}})");
    src.add_patch("mainmenu", "mod.json", patch);
    std::string text = read_file(screen_path("fo2", "mainmenu"));
    cJSON *whole = cJSON_Parse(text.c_str());
    cJSON_ReplaceItemInObject(whole, "screen", cJSON_CreateString("modmenu"));
    src.add_patch("modmenu", "mod.json", whole);
    std::vector<Diag> diags;
    auto set = compile_profile(src, "fo2", CompileOptions(), &diags);
    INFO(all(diags));
    CHECK(diags.empty());
    REQUIRE(set->screens.size() == 2);
    const Screen *mm = set->find("mainmenu");
    REQUIRE(mm);
    CHECK(node(*mm, "options").label == "Settings");
    CHECK(mm->origin == "mod.json");
    REQUIRE(set->find("modmenu"));
    CHECK(set->find("nope") == nullptr);
}

TEST_CASE("graph: merge patch") {
    cJSON *base = cJSON_Parse(R"({"a": 1, "b": {"c": 2, "d": 3}, "e": [1, 2]})");
    cJSON *patch = cJSON_Parse(R"({"a": null, "b": {"c": 5, "x": 1}, "e": [9], "f": {"g": null}})");
    cJSON *out = merge_patch(base, patch);
    char *printed = cJSON_PrintUnformatted(out);
    CHECK(std::string(printed) == R"({"b":{"c":5,"d":3,"x":1},"e":[9],"f":{}})");
    cJSON_free(printed);
    cJSON_Delete(out);
    cJSON_Delete(base);
    cJSON_Delete(patch);
}

/* ---- malformed input ------------------------------------------------------------------------- */

TEST_CASE("graph: malformed inputs report code, file and JSON path") {
    struct Case {
        const char *patch;
        DiagCode code;
        const char *path;
    } cases[] = {
        {R"({"nodes": {"intro": {"edges": {"up": "exitt"}}}})", DiagCode::UnknownRef,
         "$.nodes.intro.edges.up"},
        {R"({"nodes": {"intro": {"edges": {"left": null}}}})", DiagCode::MissingDirection,
         "$.nodes.intro.edges.left"},
        {R"({"nodes": {"intro": {"edges": null}}})", DiagCode::MissingDirection,
         "$.nodes.intro.edges"},
        {R"({"nodes": {"intro": {"edges": {"up": "adjust:1"}}}})", DiagCode::BadValue,
         "$.nodes.intro.edges.up"},
        {R"({"nodes": {"intro": {"edges": {"up": "new[0]"}}}})", DiagCode::WrongRefKind,
         "$.nodes.intro.edges.up"},
        {R"({"nodes": {"intro": {"edges": {"up": "exit:"}}}})", DiagCode::BadValue,
         "$.nodes.intro.edges.up"},
        {R"({"nodes": {"intro": {"edges": {"up": 3}}}})", DiagCode::Type, "$.nodes.intro.edges.up"},
        {R"({"nodes": {"intro": {"edges": {"diagonal": "new"}}}})", DiagCode::UnknownKey,
         "$.nodes.intro.edges.diagonal"},
        {R"({"nodes": {"intro": {"type": "widget"}}})", DiagCode::BadValue, "$.nodes.intro.type"},
        {R"({"nodes": {"intro": {"edgez": {}}}})", DiagCode::UnknownKey, "$.nodes.intro.edgez"},
        {R"({"nodes": {"intro": {"bind": null}}})", DiagCode::Missing, "$.nodes.intro.bind"},
        {R"({"nodes": {"intro": {"bind": {"region": {"rect": [0, 0, 1, 1]}}}}})",
         DiagCode::BadValue, "$.nodes.intro.bind"},
        {R"({"nodes": {"intro": {"bind": {"element": {"code_up": null, "nth": 0}}}}})",
         DiagCode::Missing, "$.nodes.intro.bind.element"},
        {R"({"nodes": {"intro": {"bind": {"element": {"code_up": "105"}}}}})", DiagCode::BadValue,
         "$.nodes.intro.bind.element.code_up"},
        {R"({"nodes": {"intro": {"bind": {"element": {"code_up": -1}}}}})", DiagCode::BadValue,
         "$.nodes.intro.bind.element.code_up"},
        {R"({"nodes": {"intro": {"bind": {"element": {"code_up": {"from": 5, "to": 1}}}}}})",
         DiagCode::BadValue, "$.nodes.intro.bind.element.code_up"},
        {R"({"nodes": {"intro": {"bind": {"element": {"nth": -2}}}}})", DiagCode::BadValue,
         "$.nodes.intro.bind.element.nth"},
        {R"({"nodes": {"intro": {"focus_rect": {"pad": [1, 2, 3]}}}})", DiagCode::Type,
         "$.nodes.intro.focus_rect.pad"},
        {R"({"nodes": {"intro": {"focus_rect": {"pad": null, "window_rect": [0, 0, 0, 5]}}}})",
         DiagCode::BadValue, "$.nodes.intro.focus_rect"},
        {R"({"nodes": {"intro": {"glyph": {"anchor": "none", "focus": null}}}})", DiagCode::Missing,
         "$.nodes.intro.glyph.reason"},
        {R"({"nodes": {"intro": {"glyph": {"anchor": "somewhere"}}}})", DiagCode::BadValue,
         "$.nodes.intro.glyph.anchor"},
        {R"({"nodes": {"intro": {"commit": true}, "new": {"commit": true}}})", DiagCode::Duplicate,
         "$.nodes.new.commit"},
        {R"({"nodes": {"intro": {"activate": "keyx"}}})", DiagCode::BadValue,
         "$.nodes.intro.activate"},
        {R"({"nodes": {"intro": {"activate": ["click", ["key:a"]]}}})", DiagCode::BadValue,
         "$.nodes.intro.activate[1]"},
        {R"({"nodes": {"intro": {"activate": {"label": "x"}}}})", DiagCode::Missing,
         "$.nodes.intro.activate.do"},
        {R"({"nodes": {"intro": {"secondary": "click:nobody"}}})", DiagCode::UnknownRef,
         "$.nodes.intro.secondary"},
        {R"({"nodes": {"intro": {"secondary": "drag:nobody"}}})", DiagCode::UnknownRef,
         "$.nodes.intro.secondary"},
        {R"({"nodes": {"intro": {"activate": "focus:nobody"}}})", DiagCode::UnknownRef,
         "$.nodes.intro.activate"},
        {R"({"nodes": {"intro": {"inc": "key:plus"}}})", DiagCode::BadValue, "$.nodes.intro.inc"},
        {R"({"nodes": {"intro": {"empty_fallback": "edge"}}})", DiagCode::BadValue,
         "$.nodes.intro.empty_fallback"},
        {R"({"nodes": {"intro": {"item_type": "info"}}})", DiagCode::BadValue,
         "$.nodes.intro.item_type"},
        {R"({"nodes": {"intro": {"fallback": "intro"}}})", DiagCode::BadValue,
         "$.nodes.intro.fallback"},
        {R"({"nodes": {"intro": {"asym": ["sideways"]}}})", DiagCode::BadValue,
         "$.nodes.intro.asym[0]"},
        {R"({"nodes": {"Intro2": {"bind": {"element": {"code_up": 7}}}}})", DiagCode::BadValue,
         "$.nodes.Intro2"},
        {R"({"nodes": {"up_arrow": {"bind": {"scroll_control_of": {"list": "intro",
             "scrolls": "up", "element": {"code_up": 5}}}}}})",
         DiagCode::WrongRefKind, "$.nodes.up_arrow.bind.scroll_control_of.list"},
        {R"({"nodes": {"up_arrow": {"bind": {"scroll_control_of": {"list": "intro",
             "scrolls": "sideways", "element": {"code_up": 5}}}}}})",
         DiagCode::BadValue, "$.nodes.up_arrow.bind.scroll_control_of.scrolls"},
        {R"({"nodes": {"plus": {"bind": {"adjust_control_of": {"node": "intro", "role": "inc",
             "element": {"code_up": 5}}}}}})",
         DiagCode::WrongRefKind, "$.nodes.plus.bind.adjust_control_of.node"},
        {R"({"nodes": {"tag": {"bind": {"virtual": {"anchor_node": "intro"}},
             "edges": {"up": "intro", "down": "intro", "left": "intro", "right": "intro"}}}})",
         DiagCode::BadValue, "$.nodes.tag.edges"},
        {R"({"nodes": {"rows": {"type": "list", "bind": {"region_list": {"origin": [0, 0],
             "size": [10, 10], "step": [0, 10]}},
             "edges": {"up": "edge", "down": "edge", "left": "edge", "right": "edge"}}}})",
         DiagCode::BadValue, "$.nodes.rows.bind.region_list"},
        {R"({"nodes": {"rows": {"type": "list", "bind": {"region": {"rect": [0, 0, 5, 5]}},
             "edges": {"up": "edge", "down": "edge", "left": "edge", "right": "edge"}}}})",
         DiagCode::BadValue, "$.nodes.rows.bind"},
        {R"({"context": null})", DiagCode::Missing, "$.context"},
        {R"({"screen": "other"})", DiagCode::BadValue, "$.screen"},
        {R"({"colour": "red"})", DiagCode::UnknownKey, "$.colour"},
        {R"({"nodes": "none"})", DiagCode::Type, "$.nodes"},
        {R"({"match": {"screen_tag": null, "window_tag": null}})", DiagCode::Missing, "$.match"},
        {R"({"match": {"window_size": [1]}})", DiagCode::Type, "$.match.window_size"},
        {R"({"match": {"conditions": [""]}})", DiagCode::BadValue, "$.match.conditions[0]"},
        {R"({"entry": "nope"})", DiagCode::UnknownRef, "$.entry"},
        {R"({"entry": "edge"})", DiagCode::BadValue, "$.entry"},
        {R"({"entry": {"rule": "saves.exist >"}})", DiagCode::BadValue, "$.entry.rule"},
        {R"({"entry": {"then": null}})", DiagCode::Missing, "$.entry.then"},
        {R"({"entry": {"fixed": "new"}})", DiagCode::BadValue, "$.entry"},
        {R"({"entry": {"rule": null, "then": null, "else": null, "fixed": "new", "key": "x"}})",
         DiagCode::BadValue, "$.entry.key"},
        {R"({"back": "nowhere"})", DiagCode::UnknownRef, "$.back"},
        {R"({"back": "focus:wrap"})", DiagCode::BadValue, "$.back"},
        {R"({"back": "key:"})", DiagCode::BadValue, "$.back"},
        {R"({"back": {"rule": "x"}})", DiagCode::Missing, "$.back.then"},
        {R"({"fallback_chain": ["new", "nope"]})", DiagCode::UnknownRef, "$.fallback_chain[1]"},
        {R"({"regions": [{"id": "intro", "nodes": ["intro"]}]})", DiagCode::Duplicate,
         "$.regions[0].id"},
        {R"({"regions": [{"id": "r", "nodes": ["intro"]}, {"id": "s", "nodes": ["intro"]}]})",
         DiagCode::Duplicate, "$.regions[1].nodes[0]"},
        {R"({"regions": [{"id": "r", "nodes": ["intro"]}, {"id": "r", "nodes": ["new"]}]})",
         DiagCode::Duplicate, "$.regions[1].id"},
        {R"({"regions": [{"id": "r", "nodes": []}]})", DiagCode::Type, "$.regions[0].nodes"},
        {R"({"regions": [{"id": "r", "nodes": ["intro"], "entry": "new"}]})", DiagCode::BadValue,
         "$.regions[0].entry"},
        {R"({"regions": [{"id": "r", "nodes": ["intro"]}],
             "nodes": {"new": {"edges": {"up": "r"}}}})",
         DiagCode::WrongRefKind, "$.nodes.new.edges.up"},
        {R"({"ignore": [{"element": {"code_up": 5}}]})", DiagCode::Missing, "$.ignore[0].reason"},
        {R"({"ignore": [{"element": {"code_up": 5}, "reason": ""}]})", DiagCode::Missing,
         "$.ignore[0].reason"},
        {R"({"guards": [{"kind": "reply_set", "tunable": "guard.dialogue_ms"}]})",
         DiagCode::Missing, "$.guards[0].list"},
        {R"({"guards": [{"kind": "reply_set", "list": "intro", "tunable": "t"}]})",
         DiagCode::WrongRefKind, "$.guards[0].list"},
        {R"({"guards": [{"kind": "forever", "tunable": "t"}]})", DiagCode::BadValue,
         "$.guards[0].kind"},
        {R"({"bindings": {"lb": 3}})", DiagCode::Type, "$.bindings.lb"},
        /* R01: adjusters, text fields, tabs */
        {R"({"nodes": {"intro": {"value_query": "q.value"}}})", DiagCode::BadValue,
         "$.nodes.intro.value_query"},
        {R"({"nodes": {"intro": {"type": "adjuster", "value_query": "q.value >= 3"}}})",
         DiagCode::BadValue, "$.nodes.intro.value_query"},
        {R"({"nodes": {"intro": {"type": "adjuster", "value_query": "lib:"}}})", DiagCode::BadValue,
         "$.nodes.intro.value_query"},
        {R"({"nodes": {"intro": {"osk": {"max_len": 8}}}})", DiagCode::BadValue,
         "$.nodes.intro.osk"},
        {R"({"nodes": {"intro": {"type": "text_field", "osk": {"charset": "klingon"}}}})",
         DiagCode::BadValue, "$.nodes.intro.osk.charset"},
        {R"({"nodes": {"intro": {"type": "text_field", "osk": {"max_len": 0}}}})",
         DiagCode::BadValue, "$.nodes.intro.osk.max_len"},
        {R"({"nodes": {"intro": {"type": "text_field", "osk": {"shift": true}}}})",
         DiagCode::UnknownKey, "$.nodes.intro.osk.shift"},
        {R"({"nodes": {"intro": {"type": "adjuster"}, "plus": {"bind": {"adjust_control_of":
             {"node": "intro", "role": "inc", "element": {"code_up": {"from": 5, "to": 9}}}}}}})",
         DiagCode::BadValue, "$.nodes.plus.bind.adjust_control_of.element"},
        {R"({"regions": [{"id": "r", "nodes": ["intro"], "tab": "nope"}]})", DiagCode::UnknownRef,
         "$.regions[0].tab"},
        {R"({"regions": [{"id": "r", "nodes": ["intro"], "tab": "new"},
                         {"id": "s", "nodes": ["load"], "tab": "new"}]})",
         DiagCode::Duplicate, "$.regions[1].tab"},
        {R"({"nodes": {"tag": {"bind": {"virtual": {"anchor_node": "intro"}}}},
             "regions": [{"id": "r", "nodes": ["intro"], "tab": "tag"}]})",
         DiagCode::BadValue, "$.regions[0].tab"},
    };
    std::string base = read_file(screen_path("fo2", "mainmenu"));
    for (const Case &c : cases) {
        CAPTURE(c.patch);
        SourceSet src;
        std::vector<Diag> diags;
        REQUIRE(src.add_text("fo2", "mainmenu", "screens/fo2/mainmenu.json", base.data(),
                             base.size(), &diags));
        cJSON *patch = cJSON_Parse(c.patch);
        REQUIRE(patch);
        src.add_patch("mainmenu", "mod.json", patch);
        auto s = compile_screen(src, "fo2", "mainmenu", CompileOptions(), &diags);
        INFO(all(diags));
        CHECK(s == nullptr);
        CHECK(has_diag(diags, c.code, c.path));
        /* The diagnostic names the file that supplied the bad value. */
        for (const Diag &d : diags)
            if (d.code == c.code && d.path == c.path)
                CHECK(d.origin == "mod.json");
    }
}

TEST_CASE("graph: an error in an untouched base value is blamed on the base file") {
    SourceSet src;
    add_fixture(src, "fo2", "mainmenu");
    src.add_patch("mainmenu", "mod.json", cJSON_Parse(R"({"nodes": {"exit": null}})"));
    std::vector<Diag> diags;
    CHECK_FALSE(compile_screen(src, "fo2", "mainmenu", CompileOptions(), &diags));
    INFO(all(diags));
    REQUIRE(has_diag(diags, DiagCode::UnknownRef, "$.nodes.intro.edges.up"));
    for (const Diag &d : diags)
        if (d.path == "$.nodes.intro.edges.up")
            CHECK(d.origin == "screens/fo2/mainmenu.json");
    CHECK(has_diag(diags, DiagCode::UnknownRef, "$.nodes.credits.edges.down"));
    CHECK(has_diag(diags, DiagCode::UnknownRef, "$.fallback_chain[1]"));
}

TEST_CASE("graph: syntax errors give line, column and path") {
    std::vector<Diag> diags;
    auto s = compile_text("{\n  \"screen\": \"x\",\n  \"nodes\": {\"a\": [1,}\n}", "fo2", "x",
                          CompileOptions(), &diags);
    CHECK_FALSE(s);
    REQUIRE(diags.size() == 1);
    CHECK(diags[0].code == DiagCode::Parse);
    CHECK(diags[0].message.find("screens/fo2/x.json:3:") != std::string::npos);
    CHECK(diags[0].message.find("$.nodes.a") != std::string::npos);

    diags.clear();
    CHECK_FALSE(compile_text("[1]", "fo2", "x", CompileOptions(), &diags));
    REQUIRE(diags.size() == 1);
    CHECK(diags[0].code == DiagCode::Type);
}

/* ---- resolution and the screen dump ------------------------------------------------------- */

namespace {

void load_e03(fgp_test::FakeHost &fh, const char *profile) {
    std::string err;
    std::string path =
        std::string(FGP_FIXTURE_DIR) + "/snapshots/e03-mainmenu-" + profile + ".json";
    REQUIRE_MESSAGE(fgp_test::load_snapshot_file(fh, path, &err), err);
}

/* Write a dump where the data-schema ctest (screen-dump-schema) validates it. */
void keep_dump(const std::string &name, const char *json) {
#ifdef FGP_TEST_OUT_DIR
    std::string dir = std::string(FGP_TEST_OUT_DIR) + "/dumps";
    mkdir(FGP_TEST_OUT_DIR, 0777);
    mkdir(dir.c_str(), 0777);
    std::ofstream f(dir + "/" + name + ".json", std::ios::binary);
    f << json;
#else
    (void)name;
    (void)json;
#endif
}

struct DumpRig {
    fgp_test::FakeHost fh;
    fgp_ctx *ctx = nullptr;
    explicit DumpRig(const char *profile) {
        load_e03(fh, profile);
        fh.keys["1"] = 49; /* the shipped quantity graph types the digit 1 */
        fgp_host h = fh.host();
        fgp_init init;
        fgp_init_defaults(&init);
        init.profile = profile;
        ctx = fgp_create(&h, &init);
        REQUIRE(ctx);
    }
    ~DumpRig() { fgp_destroy(ctx); }
    /* Load both fixture profiles' main menus as mod data (no data/screens ships yet). */
    void load_menus(const char *profile) {
        std::string text = read_file(screen_path(profile, "mainmenu"));
        if (std::string(profile) == "fo1in2") {
            /* A mod patch cannot "extends" across profiles; merge by hand for the test. */
            cJSON *base = cJSON_Parse(read_file(screen_path("fo2", "mainmenu")).c_str());
            cJSON *patch = cJSON_Parse(text.c_str());
            cJSON *merged = merge_patch(base, patch);
            cJSON_DeleteItemFromObject(merged, "extends");
            char *p = cJSON_PrintUnformatted(merged);
            text = p;
            cJSON_free(p);
            cJSON_Delete(merged);
            cJSON_Delete(base);
            cJSON_Delete(patch);
        }
        std::string doc = "{\"screens\": {\"mainmenu\": " + text + "}}";
        REQUIRE(fgp_load_data(ctx, doc.c_str(), doc.size(), "test-screens") == FGP_OK);
    }
};

} // namespace

TEST_CASE("graph: E03 main menu resolves; highlight extends beyond the click rect") {
    for (const char *profile : {"fo2", "fo1in2"}) {
        CAPTURE(profile);
        auto s = compile_fixture(profile, "mainmenu");
        fgp_test::FakeHost fh;
        load_e03(fh, profile);
        /* Build the UiState the way enumerate_ui would. */
        UiState ui;
        ui.screen_w = 1280;
        ui.screen_h = 720;
        ui.screen_tag = "mainmenu";
        for (const fgp_test::FakeWindow &w : fh.windows) {
            UiWindow uw{};
            uw.win.window_id = w.id;
            uw.win.flags = w.flags;
            uw.win.rect = w.rect;
            uw.win.z = w.z;
            uw.tag = w.tag;
            for (const fgp_test::FakeElement &e : w.elements) {
                fgp_ui_element el{};
                el.window_id = w.id;
                el.element_id = e.id;
                el.rect = e.rect;
                el.code_enter = e.code_enter;
                el.code_exit = e.code_exit;
                el.code_down = e.code_down;
                el.code_up = e.code_up;
                el.code_rdown = e.code_rdown;
                el.code_rup = e.code_rup;
                el.flags = e.flags;
                uw.elements.push_back(el);
            }
            ui.windows.push_back(uw);
        }
        int wi = match_window(*s, ui);
        REQUIRE(wi == 0);
        std::vector<Resolved> res;
        resolve_nodes(*s, ui, wi, nullptr, nullptr, &res);
        REQUIRE(res.size() == 6);
        for (const Resolved &r : res) {
            CAPTURE(s->nodes[static_cast<size_t>(r.node)].id);
            CHECK(r.rect.w == 39);
            CHECK(r.rect.h == 39);
            CHECK(r.focus.w > 200); /* the plaque, label included */
            CHECK(r.focus.x < r.rect.x);
            CHECK(r.focus.x + r.focus.w > r.rect.x + r.rect.w + 150);
            CHECK(r.focus.y <= r.rect.y);
            CHECK(r.focus.y + r.focus.h >= r.rect.y + r.rect.h);
        }
        /* The screen tag must match too. */
        ui.screen_tag = "options";
        CHECK(match_window(*s, ui) == -1);
    }
}

TEST_CASE("graph: element selection: nth in reading order, ranges in code order, scope") {
    UiState ui;
    UiWindow top{};
    top.win.window_id = 2;
    top.win.rect = fgp_rect{100, 100, 200, 200};
    top.win.flags = FGP_WIN_MODAL;
    top.tag = "popup";
    auto el = [](int32_t id, int32_t x, int32_t y, int32_t up, int32_t enter) {
        fgp_ui_element e{};
        e.element_id = id;
        e.rect = fgp_rect{x, y, 10, 10};
        e.code_enter = enter;
        e.code_exit = e.code_down = e.code_rdown = e.code_rup = -1;
        e.code_up = up;
        return e;
    };
    top.elements = {el(1, 150, 120, 7, -1),    el(2, 110, 120, 7, -1),
                    el(3, 110, 200, 7, -1),    el(4, 110, 150, -1, 1002),
                    el(5, 110, 160, -1, 1000), el(6, 110, 170, -1, 1001)};
    UiWindow below{};
    below.win.window_id = 1;
    below.win.rect = fgp_rect{0, 0, 640, 480};
    below.tag = "ifacebar";
    below.elements = {el(9, 0, 0, 7, -1)};
    ui.windows = {top, below};
    CHECK(ui.scope_end() == 1); /* the modal popup hides the interface bar */

    ElementSel sel;
    sel.codes[int(CodeSlot::Up)].set = true;
    sel.codes[int(CodeSlot::Up)].lo = sel.codes[int(CodeSlot::Up)].hi = 7;
    std::vector<std::pair<int, int>> out;
    select_elements(sel, ui, 0, &out);
    REQUIRE(out.size() == 3);
    CHECK(ui.windows[0].elements[size_t(out[0].second)].element_id == 2); /* y 120, x 110 */
    CHECK(ui.windows[0].elements[size_t(out[1].second)].element_id == 1); /* y 120, x 150 */
    CHECK(ui.windows[0].elements[size_t(out[2].second)].element_id == 3);
    sel.nth = 1;
    select_elements(sel, ui, 0, &out);
    REQUIRE(out.size() == 1);
    CHECK(ui.windows[0].elements[size_t(out[0].second)].element_id == 1);
    sel.nth = 5;
    select_elements(sel, ui, 0, &out);
    CHECK(out.empty());

    ElementSel range;
    range.codes[int(CodeSlot::Enter)].set = true;
    range.codes[int(CodeSlot::Enter)].lo = 1000;
    range.codes[int(CodeSlot::Enter)].hi = 1019;
    select_elements(range, ui, 0, &out);
    REQUIRE(out.size() == 3);
    CHECK(ui.windows[0].elements[size_t(out[0].second)].element_id == 5);
    CHECK(ui.windows[0].elements[size_t(out[2].second)].element_id == 4);

    /* Out of scope under the modal window, even with window "any" or its tag. */
    sel.nth = -1;
    sel.window.kind = WindowRef::Tag;
    sel.window.tag = "ifacebar";
    select_elements(sel, ui, 0, &out);
    CHECK(out.empty());
    ui.windows[0].win.flags = 0;
    select_elements(sel, ui, 0, &out);
    CHECK(out.size() == 1);
}

TEST_CASE("graph: region, region_list, virtual and list items resolve") {
    const char *text = R"({
      "context": "ui", "match": {"window_tag": "pip"}, "entry": "rows[0]", "back": "close",
      "nodes": {
        "rows": {"type": "list", "item_type": "info",
                 "bind": {"region_list": {"origin": [10, 20], "size": [100, 12], "step": [0, 12],
                                          "count_query": "pip.lines"}},
                 "focus_rect": {"pad": [2, 1, 2, 1]}, "empty_fallback": "close",
                 "edges": {"up": "edge", "down": "close", "left": "edge", "right": "edge"}},
        "slot": {"bind": {"region": {"rect": [300, 40, 50, 50]}},
                 "focus_rect": {"window_rect": [290, 30, 70, 70]},
                 "edges": {"up": "edge", "down": "close", "left": "rows@memory", "right": "edge"}},
        "close": {"bind": {"element": {"code_up": 27}},
                  "edges": {"up": "rows@memory", "down": "edge", "left": "edge", "right": "edge"}},
        "tag": {"bind": {"virtual": {"anchor_node": "close", "offset": [0, 12], "size": [30, 8]}}}
      }})";
    std::vector<Diag> diags;
    auto s = compile_text(text, "fo2", "pip", CompileOptions(), &diags);
    INFO(all(diags));
    REQUIRE(s);
    UiState ui;
    UiWindow w{};
    w.win.window_id = 4;
    w.win.rect = fgp_rect{50, 60, 400, 300};
    w.tag = "pip";
    fgp_ui_element close{};
    close.element_id = 7;
    close.rect = fgp_rect{60, 300, 15, 15};
    close.code_enter = close.code_exit = close.code_down = close.code_rdown = close.code_rup = -1;
    close.code_up = 27;
    close.flags = FGP_EL_DISABLED;
    w.elements.push_back(close);
    ui.windows.push_back(w);
    REQUIRE(match_window(*s, ui) == 0);

    struct Q {
        static int query(void *, const char *name, int32_t, int32_t *out) {
            if (std::strcmp(name, "pip.lines"))
                return 0;
            *out = 3;
            return 1;
        }
    };
    std::vector<Resolved> res;
    resolve_nodes(*s, ui, 0, Q::query, nullptr, &res);
    REQUIRE(res.size() == 6); /* 3 rows, slot, close, tag */
    CHECK(res[0].item == 0);
    CHECK(res[2].item == 2);
    CHECK(res[2].identity == 2);
    CHECK(res[2].rect.x == 60);
    CHECK(res[2].rect.y == 60 + 20 + 24);
    CHECK(res[2].focus.x == 58);
    CHECK(res[2].focus.h == 14);
    CHECK(res[3].rect.x == 350);
    CHECK(res[3].focus.x == 340);
    CHECK(res[3].focus.w == 70);
    CHECK(res[4].element_id == 7);
    CHECK(res[4].disabled);
    CHECK(res[5].node == s->node_index("tag"));
    CHECK(res[5].rect.y == 312);
    CHECK(res[5].rect.w == 30);

    /* No query callback: a count_query list has no rows. */
    resolve_nodes(*s, ui, 0, nullptr, nullptr, &res);
    CHECK(res.size() == 3);
}

TEST_CASE("graph: fgp_debug_dump_screen writes a snapshot with the resolved focus graph") {
    for (const char *profile : {"fo2", "fo1in2"}) {
        CAPTURE(profile);
        DumpRig rig(profile);
        rig.load_menus(profile);
        rig.fh.state.screen_w = 1280;
        rig.fh.state.screen_h = 720;
        fgp_tick(rig.ctx, 1000);
        const GraphSet *set = graphs(*rig.ctx);
        REQUIRE(set);
        INFO(all(graph_diagnostics(*rig.ctx)));
        /* this rig's host registers no conditions or keys, so other shipped screens may be
           reported; the main menu must not be (fgp-validate covers the rest) */
        for (const auto &d : graph_diagnostics(*rig.ctx))
            CHECK(d.origin.find("mainmenu") == std::string::npos);
        REQUIRE(set->find("mainmenu"));

        char *json = nullptr;
        REQUIRE(fgp_debug_dump_screen(rig.ctx, &json) == FGP_OK);
        REQUIRE(json);
        keep_dump(std::string("mainmenu-") + profile, json);

        cJSON *root = cJSON_Parse(json);
        REQUIRE(root);
        CHECK(std::string(cJSON_GetObjectItem(root, "format")->valuestring) == "fgp-snapshot");
        CHECK(std::string(cJSON_GetObjectItem(root, "profile")->valuestring) == profile);
        CHECK(std::string(cJSON_GetObjectItem(root, "screen_tag")->valuestring) == "mainmenu");
        CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(root, "windows")) == 6);
        cJSON *focus = cJSON_GetObjectItem(root, "focus");
        REQUIRE(focus);
        CHECK(std::string(cJSON_GetObjectItem(focus, "screen")->valuestring) == "mainmenu");
        CHECK(cJSON_GetObjectItem(focus, "window")->valueint == 5);
        cJSON *nodes = cJSON_GetObjectItem(focus, "nodes");
        REQUIRE(cJSON_GetArraySize(nodes) == 6);
        cJSON *first = cJSON_GetArrayItem(nodes, 0);
        CHECK(std::string(cJSON_GetObjectItem(first, "node")->valuestring) == "intro");
        CHECK(cJSON_GetObjectItem(first, "element")->valueint == 11);
        cJSON *rect = cJSON_GetObjectItem(first, "rect");
        cJSON *hl = cJSON_GetObjectItem(first, "focus_rect");
        CHECK(cJSON_GetObjectItem(rect, "w")->valueint == 39);
        CHECK(cJSON_GetObjectItem(hl, "w")->valueint > 200);
        cJSON_Delete(root);

        /* The dump is a valid snapshot fixture: it loads back into a FakeHost. */
        fgp_test::FakeHost back;
        std::string err;
        CHECK_MESSAGE(fgp_test::load_snapshot(back, json, &err), err);
        CHECK(back.windows.size() == 6);
        CHECK(back.screen_tag == "mainmenu");
        fgp_free(json);
    }
}

TEST_CASE("graph: dump without a matching graph, and without UI enumeration") {
    DumpRig rig("fo2");
    rig.fh.screen_tag = "options";
    fgp_tick(rig.ctx, 1000);
    char *json = nullptr;
    REQUIRE(fgp_debug_dump_screen(rig.ctx, &json) == FGP_OK);
    keep_dump("no-graph", json);
    cJSON *root = cJSON_Parse(json);
    CHECK(cJSON_GetObjectItem(root, "focus") == nullptr);
    CHECK(cJSON_GetObjectItem(root, "name") == nullptr);
    cJSON_Delete(root);
    fgp_free(json);

    CHECK(fgp_debug_dump_screen(rig.ctx, nullptr) == FGP_E_INVALID_ARG);
    CHECK(fgp_debug_dump_screen(nullptr, &json) == FGP_E_INVALID_ARG);

    fgp_test::FakeHost fh;
    fgp_host h = fh.host();
    h.enum_windows = nullptr;
    fgp_init init;
    fgp_init_defaults(&init);
    fgp_ctx *ctx = fgp_create(&h, &init);
    REQUIRE(ctx);
    fgp_tick(ctx, 1);
    CHECK(fgp_debug_dump_screen(ctx, &json) == FGP_E_UNSUPPORTED);
    CHECK(json == nullptr);
    fgp_destroy(ctx);
}

TEST_CASE("graph: module recompiles on new data and logs broken screens") {
    DumpRig rig("fo2");
    fgp_tick(rig.ctx, 1000);
    uint32_t gen = graph_generation(*rig.ctx);
    CHECK(gen == 1);
    /* D01 ships the main menu in the embedded data; T01 adds the two library-drawn screens; the
       S-xx tasks add the rest, so count what is shipped instead of naming a number */
    const size_t shipped = graphs(*rig.ctx)->screens.size();
    CHECK(shipped >= 3);
    CHECK(graphs(*rig.ctx)->find("lib_controller"));
    CHECK(graphs(*rig.ctx)->find("lib_tuning"));

    rig.load_menus("fo2");
    const char *broken = R"({"screens": {"broken": {"context": "ui"}}})";
    REQUIRE(fgp_load_data(rig.ctx, broken, std::strlen(broken), "broken-mod") == FGP_OK);
    fgp_tick(rig.ctx, 2000);
    CHECK(graph_generation(*rig.ctx) == gen + 1);
    const GraphSet *set = graphs(*rig.ctx);
    REQUIRE(set->screens.size() == shipped); /* the broken screen is dropped, the others kept */
    CHECK(set->find("mainmenu"));
    const auto &diags = graph_diagnostics(*rig.ctx);
    REQUIRE_FALSE(diags.empty());
    bool broken_reported = false;
    for (const auto &d : diags)
        broken_reported = broken_reported || d.origin == "broken-mod (screens.broken)";
    CHECK(broken_reported);
    bool logged = false;
    for (const std::string &l : rig.fh.logs_at(FGP_LOG_ERROR))
        logged =
            logged || l.find("broken-mod (screens.broken): $.match: required") != std::string::npos;
    CHECK(logged);

    fgp_tick(rig.ctx, 3000);
    CHECK(graph_generation(*rig.ctx) == gen + 1); /* no change, no recompile */

    char *state = nullptr;
    REQUIRE(fgp_debug_state_json(rig.ctx, &state) == FGP_OK);
    CHECK(std::string(state).find("\"focus_graph\":{\"generation\":2") != std::string::npos);
    fgp_free(state);
}

TEST_CASE("graph: R01 forms: value_query with an argument, osk spec, text-field X, per-row +/-") {
    const char *text = R"J({
      "context": "ui", "match": { "screen_tag": "editor" }, "entry": "name",
      "fallback_chain": ["name"],
      "nodes": {
        "name": { "type": "text_field", "bind": { "element": { "code_up": 1 } },
                  "osk": { "charset": "digits", "max_len": 4, "auto_open": true },
                  "edges": { "up": "edge", "down": "stats", "left": "edge", "right": "edge" } },
        "stats": { "type": "list", "item_type": "adjuster",
                   "bind": { "element": { "code_enter": { "from": 10, "to": 16 } } },
                   "value_query": "stat.value", "empty_fallback": "name",
                   "edges": { "up": "name", "down": "age", "left": "adjust:-1", "right": "adjust:+1" } },
        "inc": { "bind": { "adjust_control_of": { "node": "stats", "role": "inc",
                                                  "element": { "code_up": { "from": 20, "to": 26 } } } } },
        "age": { "type": "adjuster", "bind": { "element": { "code_up": 2 } },
                 "value_query": "editor.age(7)", "inc": "key:plus", "dec": "key:minus",
                 "edges": { "up": "stats", "down": "lib", "left": "adjust:-1", "right": "adjust:+1" } },
        "lib": { "type": "adjuster", "bind": { "element": { "code_up": 3 } },
                 "value_query": "lib:volume", "inc": "lib:adj:volume:+1", "dec": "lib:adj:volume:-1",
                 "edges": { "up": "age", "down": "edge", "left": "adjust:-1", "right": "adjust:+1" } }
      },
      "back": "key:escape"
    })J";
    std::vector<Diag> diags;
    auto s = compile_text(text, "fo2", "r01", test_options(), &diags);
    INFO(all(diags));
    REQUIRE(s);
    const Node &name = node(*s, "name");
    CHECK(name.osk.charset == OskSpec::Digits);
    CHECK(name.osk.max_len == 4);
    CHECK(name.osk.auto_open);
    CHECK(name.activate.kind == ActKind::OpenOsk);
    CHECK(name.secondary.kind == ActKind::OpenOsk); /* A or X */
    const Node &stats = node(*s, "stats");
    CHECK(stats.value_query == "stat.value");
    CHECK_FALSE(stats.value_arg_set); /* rows pass their identity */
    CHECK(stats.adjust_controls.size() == 1);
    const Node &age = node(*s, "age");
    CHECK(age.value_query == "editor.age");
    CHECK(age.value_arg_set);
    CHECK(age.value_arg == 7);
    CHECK(node(*s, "lib").value_query == "lib:volume");
}

TEST_CASE("graph: drag:<node> activation names the drop node") {
    const char *text = R"J({
      "context": "loot", "back": "key:escape",
      "match": { "screen_tag": "t" },
      "entry": "src",
      "nodes": {
        "src": { "type": "button", "bind": { "element": { "code_up": 1 } },
                 "activate": "drag:dst", "secondary": "drag:dst",
                 "edges": { "up": "edge", "down": "dst", "left": "edge", "right": "edge" } },
        "dst": { "type": "button", "bind": { "element": { "code_up": 2 } },
                 "edges": { "up": "src", "down": "edge", "left": "edge", "right": "edge" } }
      }
    })J";
    std::vector<Diag> diags;
    auto s = compile_text(text, "fo2", "drag", test_options(), &diags);
    INFO(all(diags));
    REQUIRE(s);
    const Node &src = node(*s, "src");
    CHECK(src.activate.kind == ActKind::Drag);
    CHECK(src.activate.target == s->node_index("dst"));
    CHECK(src.secondary.kind == ActKind::Drag);
    CHECK(std::string(act_kind_name(ActKind::Drag)) == "drag");
}

TEST_CASE("graph: focus:<node> activation names the node focus moves to") {
    const char *text = R"J({
      "context": "loot", "back": "key:escape",
      "match": { "screen_tag": "t" },
      "entry": "src",
      "nodes": {
        "src": { "type": "button", "bind": { "element": { "code_up": 1 } },
                 "activate": "focus:dst", "secondary": ["click", "focus:dst"],
                 "edges": { "up": "edge", "down": "dst", "left": "edge", "right": "edge" } },
        "dst": { "type": "button", "bind": { "element": { "code_up": 2 } },
                 "edges": { "up": "src", "down": "edge", "left": "edge", "right": "edge" } }
      }
    })J";
    std::vector<Diag> diags;
    auto s = compile_text(text, "fo2", "focus", test_options(), &diags);
    INFO(all(diags));
    REQUIRE(s);
    const Node &src = node(*s, "src");
    CHECK(src.activate.kind == ActKind::Focus);
    CHECK(src.activate.target == s->node_index("dst"));
    REQUIRE(src.secondary.kind == ActKind::Seq);
    CHECK(src.secondary.seq[1].kind == ActKind::Focus);
    CHECK(std::string(act_kind_name(ActKind::Focus)) == "focus");
    Report rep;
    validate_screen(*s, nullptr, &rep);
    CHECK_FALSE(rep.has(Check::UnknownRef));
    CHECK_FALSE(rep.has(Check::Schema));

    /* the validator: the target must be a focus stop, and on_focus may not move focus */
    const char *bad = R"J({
      "context": "loot", "back": "key:escape",
      "match": { "screen_tag": "t" },
      "entry": "src",
      "nodes": {
        "src": { "type": "button", "bind": { "element": { "code_up": 1 } },
                 "activate": "focus:ctl", "on_focus": ["click", "focus:src"],
                 "edges": { "up": "edge", "down": "edge", "left": "edge", "right": "edge" } },
        "ctl": { "bind": { "virtual": { "anchor_node": "src", "offset": [0, 0], "size": [4, 4] } } }
      }
    })J";
    std::vector<Diag> d2;
    auto b = compile_text(bad, "fo2", "focus-bad", test_options(), &d2);
    INFO(all(d2));
    REQUIRE(b);
    Report r2;
    validate_screen(*b, nullptr, &r2);
    INFO(r2.text());
    CHECK(r2.has(Check::UnknownRef));
    CHECK(r2.has(Check::Schema));
}

TEST_CASE("graph: {if, then, else} activation (V01b)") {
    const char *text = R"J({
      "context": "inventory", "back": "key:escape",
      "match": { "screen_tag": "t" },
      "entry": "src",
      "nodes": {
        "src": { "type": "button", "bind": { "element": { "code_up": 1 } },
                 "secondary": { "if": "inv.is_armor", "then": "drag:dst", "else": ["right_click", "click"] },
                 "tertiary": { "if": "x(3) == 2", "then": "click" },
                 "edges": { "up": "edge", "down": "dst", "left": "edge", "right": "edge" } },
        "dst": { "type": "button", "bind": { "element": { "code_up": 2 } },
                 "edges": { "up": "src", "down": "edge", "left": "edge", "right": "edge" } }
      }
    })J";
    std::vector<Diag> diags;
    auto s = compile_text(text, "fo2", "if", test_options(), &diags);
    INFO(all(diags));
    REQUIRE(s);
    const Node &src = node(*s, "src");
    REQUIRE(src.secondary.kind == ActKind::If);
    CHECK(src.secondary.rule.name == "inv.is_armor");
    CHECK_FALSE(src.secondary.rule.arg_set);
    REQUIRE(src.secondary.seq.size() == 2);
    CHECK(src.secondary.seq[0].kind == ActKind::Drag);
    CHECK(src.secondary.seq[0].target == s->node_index("dst"));
    CHECK(src.secondary.seq[1].kind == ActKind::Seq);
    CHECK(src.tertiary.rule.arg_set);
    CHECK(src.tertiary.rule.arg == 3);
    CHECK(src.tertiary.seq[1].kind == ActKind::None);
    CHECK(std::string(act_kind_name(ActKind::If)) == "if");

    std::vector<Diag> bad;
    CHECK_FALSE(compile_text(R"J({"context": "inventory", "back": "key:escape",
      "match": { "screen_tag": "t" }, "entry": "src",
      "nodes": { "src": { "type": "button", "bind": { "element": { "code_up": 1 } },
                 "secondary": { "if": "inv.is_armor", "else": "click" },
                 "edges": { "up": "edge", "down": "edge", "left": "edge", "right": "edge" } } } })J",
                             "fo2", "if-bad", test_options(), &bad));
}

TEST_CASE("graph: text_scroll (S-dialog) and region require_element") {
    const char *text = R"J({
      "context": "dialog", "back": "key:escape",
      "match": { "window_tag": "dialog" },
      "entry": "a",
      "nodes": {
        "a": { "type": "button", "bind": { "element": { "code_up": 1 } },
               "edges": { "up": "edge", "down": "b", "left": "edge", "right": "edge" } },
        "b": { "type": "button", "label": "B",
               "bind": { "region": { "rect": [100, 100, 14, 14], "require_element": true } },
               "fallback": "a",
               "edges": { "up": "a", "down": "edge", "left": "edge", "right": "edge" } }
      },
      "text_scroll": { "label": "Speech", "up": "key:enter", "down": "click:b" }
    })J";
    std::vector<Diag> diags;
    auto s = compile_text(text, "fo2", "ts", test_options(), &diags);
    INFO(all(diags));
    REQUIRE(s);
    CHECK(s->text_scroll.on);
    CHECK(s->text_scroll.label == "Speech");
    CHECK(s->text_scroll.up.kind == ActKind::Key);
    CHECK(s->text_scroll.up.key == 13);
    CHECK(s->text_scroll.down.kind == ActKind::Click);
    CHECK(s->text_scroll.down.target == s->node_index("b"));
    CHECK(node(*s, "b").bind.require_element);

    UiState ui;
    UiWindow w{};
    w.win.window_id = 1;
    w.win.rect = fgp_rect{20, 30, 400, 300};
    w.tag = "dialog";
    fgp_ui_element a{};
    a.element_id = 1;
    a.rect = fgp_rect{30, 40, 10, 10};
    a.code_enter = a.code_exit = a.code_down = a.code_rdown = a.code_rup = -1;
    a.code_up = 1;
    w.elements.push_back(a);
    ui.windows.push_back(w);
    std::vector<Resolved> res;
    resolve_nodes(*s, ui, 0, nullptr, nullptr, &res);
    CHECK(res.size() == 1); /* no element under b's rect: b is absent */
    fgp_ui_element btn = a;
    btn.element_id = 2;
    btn.code_up = -1;
    btn.rect = fgp_rect{20 + 100, 30 + 100, 14, 14}; /* a code-less button inside the region */
    ui.windows[0].elements.push_back(btn);
    resolve_nodes(*s, ui, 0, nullptr, nullptr, &res);
    REQUIRE(res.size() == 2);
    CHECK(res[1].node == s->node_index("b"));
}

TEST_CASE("graph: text_scroll needs both steps and a sendable activation") {
    const char *base = R"J({
      "context": "dialog", "back": "key:escape", "match": { "window_tag": "dialog" }, "entry": "a",
      "nodes": { "a": { "type": "button", "bind": { "element": { "code_up": 1 } },
                        "edges": { "up": "edge", "down": "edge", "left": "edge", "right": "edge" } } },
      "text_scroll": %s })J";
    for (const char *ts : {R"({"up": "key:enter"})", R"({"up": "none", "down": "key:enter"})",
                           R"({"up": "key:enter", "down": "key:enter", "page": 2})", R"("x")"}) {
        CAPTURE(ts);
        char text[1024];
        std::snprintf(text, sizeof text, base, ts);
        std::vector<Diag> diags;
        auto s = compile_text(text, "fo2", "ts", test_options(), &diags);
        CHECK_FALSE(s);
        CHECK_FALSE(diags.empty());
    }
}
