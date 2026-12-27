/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* World focus (P01): browse geometry, stepping order, automatic focus, and the world_focus
 * module over synthetic scenes through the full pipeline (FakeHost + pad). */

#include "doctest.h"

#include "bind_rig.h"
#include "core/ctx_internal.h"
#include "core/state_json.h"
#include "input/bindings.h"
#include "input/gesture.h"
#include "overlay/hud.h"
#include "world/ambient.h"
#include "world/candidates.h"
#include "world/cycle.h"
#include "world/focus.h"
#include "world/geometry.h"
#include "world/select.h"

#include "cJSON.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace w = fgp::world;
namespace sel = fgp::world::sel;
namespace cyc = fgp::world::cyc;
namespace amb = fgp::world::amb;
namespace wf = fgp::world::focus;
namespace bd = fgp::bindings;

namespace {

constexpr uint32_t kAct = FGP_OF_HAS_DEFAULT_ACTION;
constexpr int kOx = 320, kOy = 200; /* player hot point in the synthetic scenes */

/* A thing at angle `deg` (clockwise from screen-up) and `px` pixels from the origin. */
fgp_object thing(fgp_handle h, double deg, double px, int hex, const char *name,
                 uint32_t kind = FGP_OBJ_ITEM, uint32_t flags = kAct) {
    fgp_object o;
    std::memset(&o, 0, sizeof o);
    o.handle = h;
    o.kind = kind;
    o.flags = flags | FGP_OF_ON_SCREEN;
    o.hex_distance = hex;
    const double r = w::deg_to_rad(deg);
    o.hot_x = int(std::lround(kOx + px * std::sin(r)));
    o.hot_y = int(std::lround(kOy - px * std::cos(r)));
    o.tile = int32_t(h) + 1000;
    o.sprite_rect = {o.hot_x - 8, o.hot_y - 20, 16, 24};
    std::snprintf(o.name, sizeof o.name, "%s", name);
    return o;
}

sel::Params defaults() {
    sel::Params p;
    p.engage = 0.5;
    p.release = 0.35;
    p.max_angle_deg = 45;
    p.tie_deg = 3;
    p.hysteresis_deg = 6;
    p.smooth_ms = 0;
    p.latch_ms = 120;
    p.radius_hexes = 0;
    p.max_slots = 0;
    return p;
}

const sel::Slot *slot_of(const sel::Page &pg, fgp_handle h) {
    for (const sel::Slot &s : pg)
        if (s.handle == h)
            return &s;
    return nullptr;
}

/* Stick vector for an angle (clockwise from up, +y down). */
void dir(double deg, float mag, float *x, float *y) {
    const double r = w::deg_to_rad(deg);
    *x = float(mag * std::sin(r));
    *y = float(-mag * std::cos(r));
}

/* ---- full-pipeline rig ---- */

struct WRig : bindtest::Rig {
    explicit WRig(const std::vector<std::string> &docs = {}) : bindtest::Rig(docs) {
        fh.state.screen_w = 640;
        fh.state.screen_h = 480;
        fh.state.player_tile = 5000;
        fh.state.player_x = kOx;
        fh.state.player_y = kOy;
        fh.state.map_generation = 1;
        fh.tiles[5000] = {kOx, kOy, true, true, FGP_HANDLE_NONE};
    }
    void add(const fgp_object &o) {
        fgp_test::FakeObject f;
        f.obj = o;
        std::snprintf(f.target.verb, sizeof f.target.verb, "Use");
        fh.objects.push_back(f);
    }
    fgp_object *obj(fgp_handle h) {
        for (fgp_test::FakeObject &f : fh.objects)
            if (f.obj.handle == h)
                return &f.obj;
        return nullptr;
    }
    wf::Info info() { return wf::info(*ctx); }
    /* the latest style the host was given per handle */
    std::map<fgp_handle, int32_t> styles() const {
        std::map<fgp_handle, int32_t> m;
        for (const fgp_test::HighlightRecord &r : fh.highlights)
            m[r.handle] = r.style;
        return m;
    }
    std::set<fgp_handle> outlined() const {
        std::set<fgp_handle> s;
        for (const auto &kv : styles())
            if (kv.second == FGP_HL_FOCUS)
                s.insert(kv.first);
        return s;
    }
    void stick_r(float x, float y) {
        pad.axes[FGP_AXIS_RX] = x;
        pad.axes[FGP_AXIS_RY] = y;
    }
    void point(double deg, float mag = 1.0f) {
        float x, y;
        dir(deg, mag, &x, &y);
        stick_r(x, y);
    }
    /* walk the player one tile; the tile centre moves by (dx, dy) on screen */
    void walk_tile(int32_t tile, int dx, int dy) {
        const fgp_test::FakeTile &cur = fh.tiles[fh.state.player_tile];
        fh.tiles[tile] = {cur.x + dx, cur.y + dy, true, true, FGP_HANDLE_NONE};
        fh.state.player_tile = tile;
        fh.state.player_flags = FGP_PF_MOVING;
    }
};

/* The invariant: outside browsing exactly the focus is outlined, and it is what A acts on. */
void check_outline_is_target(WRig &r) {
    const wf::Info i = r.info();
    if (i.browsing)
        return;
    const std::set<fgp_handle> out = r.outlined();
    if (i.handle == FGP_HANDLE_NONE) {
        CHECK(out.empty());
    } else {
        CHECK(out.size() == 1);
        CHECK(out.count(i.handle) == 1);
    }
    CHECK(wf::press_target(*r.ctx) == i.handle);
}

} // namespace

/* ---------------------------------------------------------------- browse geometry (pure) */

TEST_CASE("select: a lone thing keeps its true angle and owns every direction") {
    sel::Page pg = sel::paginate({thing(1, 30, 100, 3, "A")}, kOx, kOy, defaults())[0];
    REQUIRE(pg.size() == 1);
    CHECK(pg[0].deg == doctest::Approx(pg[0].true_deg));
    CHECK(pg[0].width == doctest::Approx(360));
}

/* Fresh LB press, stick held at `deg`: the highlighted handle. */
fgp_handle point_fresh(const std::vector<fgp_object> &set, double deg, double ox = kOx,
                       double oy = kOy, sel::Params p = defaults()) {
    sel::Browser b;
    if (!b.begin(set, ox, oy, FGP_HANDLE_NONE, p, 0))
        return FGP_HANDLE_NONE;
    float x, y;
    dir(deg, 1, &x, &y);
    b.update(x, y, 16000, p);
    return b.highlighted();
}

TEST_CASE("select: every thing keeps its true bearing; nothing is spread or moved") {
    /* five things within 4 degrees of 90 (east), at growing distances */
    std::vector<fgp_object> set = {thing(1, 90, 60, 2, "near"), thing(2, 91, 90, 3, "b"),
                                   thing(3, 89, 120, 4, "c"),   thing(4, 92, 150, 5, "d"),
                                   thing(5, 88, 180, 6, "e"),   thing(6, 270, 100, 3, "west")};
    const sel::Params p = defaults();
    const std::vector<sel::Page> pages = sel::paginate(set, kOx, kOy, p);
    REQUIRE(pages.size() == 1); /* max_slots 0: one page */
    const sel::Page &pg = pages[0];
    double sum = 0;
    for (const sel::Slot &s : pg) {
        CHECK(s.deg == doctest::Approx(s.true_deg));
        sum += s.width;
    }
    CHECK(sum == doctest::Approx(360)); /* slices tile the circle */
    CHECK(slot_of(pg, 2)->true_deg == doctest::Approx(91).epsilon(0.01));
    /* within tie_deg (3) of the nearer "near": shadowed; d (2 deg from near, but 1 from b) too */
    CHECK(!slot_of(pg, 1)->shadowed);
    CHECK(slot_of(pg, 2)->shadowed);
    CHECK(slot_of(pg, 3)->shadowed);
    CHECK(!slot_of(pg, 6)->shadowed);
}

TEST_CASE("select: eight stick directions pick the thing lying that way on screen") {
    /* one thing per screen direction, all at different distances, plus distractors 30 degrees
       off each axis that are nearer */
    std::vector<fgp_object> set;
    const char *names[8] = {"up",   "up-right",  "right", "down-right",
                            "down", "down-left", "left",  "up-left"};
    for (int k = 0; k < 8; ++k)
        set.push_back(thing(fgp_handle(k + 1), 45.0 * k, 120 + 10 * k, 4 + k, names[k]));
    for (int k = 0; k < 8; ++k) /* nearer, but 20 degrees clockwise of each axis */
        set.push_back(thing(fgp_handle(k + 21), 45.0 * k + 20, 50, 2, "near off-axis"));
    for (int k = 0; k < 8; ++k)
        CHECK_MESSAGE(point_fresh(set, 45.0 * k) == fgp_handle(k + 1), names[k]);
    /* and with nothing but the near distractors, each axis push still finds the nearest bearing
       within the cone (20 deg off) */
    std::vector<fgp_object> only(set.begin() + 8, set.end());
    for (int k = 0; k < 8; ++k)
        CHECK(point_fresh(only, 45.0 * k) == fgp_handle(k + 21));
}

TEST_CASE("select: screen space, not hex space - stick up means screen up, +y is down") {
    /* screen-up is (0, -1): a thing at a smaller y is "up" */
    std::vector<fgp_object> set = {thing(1, 0, 100, 4, "above"), thing(2, 180, 100, 4, "below")};
    CHECK(set[0].hot_y < kOy);
    CHECK(point_fresh(set, 0) == 1);
    CHECK(point_fresh(set, 180) == 2);
    float x, y;
    dir(0, 1, &x, &y);
    CHECK(y < 0); /* a stick pushed up reports negative y (SDL), the same convention */
}

TEST_CASE("select: a near off-axis thing never beats a far on-axis one") {
    for (double off : {5.0, 10.0, 20.0, 40.0}) {
        std::vector<fgp_object> set = {thing(1, 90, 300, 10, "far, on the stick"),
                                       thing(2, 90 + off, 40, 1, "near, off to the side")};
        CHECK_MESSAGE(point_fresh(set, 90) == 1, off);
        /* and pushed at the near one's bearing, the near one */
        CHECK_MESSAGE(point_fresh(set, 90 + off) == 2, off);
    }
}

TEST_CASE("select: near-ties within tie_deg go to the nearer thing; exact ties too") {
    std::vector<fgp_object> set = {thing(1, 90, 300, 10, "far"), thing(2, 92, 60, 2, "near")};
    CHECK(point_fresh(set, 90) == 2); /* 2 degrees apart: a tie, nearer wins */
    sel::Params p = defaults();
    p.tie_deg = 0;
    CHECK(point_fresh(set, 90, kOx, kOy, p) == 1); /* no tie band: the bearing decides */
    /* an item under a critter: exactly the same bearing and distance; handle order */
    std::vector<fgp_object> same = {thing(13, 45, 80, 3, "item under it"),
                                    thing(11, 45, 80, 3, "critter")};
    CHECK(point_fresh(same, 45) == 11);
}

TEST_CASE("select: the cone (max_angle_deg) is a hard limit") {
    std::vector<fgp_object> set = {thing(1, 0, 100, 3, "up")};
    CHECK(point_fresh(set, 44) == 1);
    CHECK(point_fresh(set, 46) == FGP_HANDLE_NONE);
    CHECK(point_fresh(set, 180) == FGP_HANDLE_NONE);
}

TEST_CASE("select: the origin is the character's own hot point, like the candidates'") {
    /* the adapter's hotPoint: middle column, 3/5 of the way down the sprite */
    double x = 0, y = 0;
    REQUIRE(sel::sprite_origin({600, 200, 41, 76}, &x, &y));
    CHECK(x == doctest::Approx(620));
    CHECK(y == doctest::Approx(245));
    CHECK(!sel::sprite_origin({600, 200, 0, 76}, &x, &y));
    /* a critter of the character's height standing two hexes to the right on the same row: its
       hot point is level with the character's, so it lies at 90 degrees (from the character's
       hex centre, 35 px below, it would read as up-right) */
    const fgp_rect me = {600, 200, 41, 76}, him = {664, 200, 41, 76};
    fgp_object c = thing(1, 0, 10, 2, "critter", FGP_OBJ_CRITTER);
    c.sprite_rect = him;
    REQUIRE(sel::sprite_origin(him, &x, &y));
    c.hot_x = int(x);
    c.hot_y = int(y);
    REQUIRE(sel::sprite_origin(me, &x, &y));
    CHECK(sel::paginate({c}, x, y, defaults())[0][0].true_deg == doctest::Approx(90));
    CHECK(sel::paginate({c}, 620, 275, defaults())[0][0].true_deg < 70);
}

TEST_CASE("select: crowded direction - a push straight at the group takes the nearest") {
    /* a row of lockers seen end-on plus an item under a critter: equal angles */
    std::vector<fgp_object> set = {
        thing(10, 45, 200, 7, "far locker"), thing(11, 45, 80, 3, "near locker"),
        thing(12, 55, 140, 5, "mid locker"), thing(13, 45, 80, 3, "item under it"),
        thing(14, 200, 120, 4, "other")};
    const sel::Params p = defaults();
    sel::Browser b;
    REQUIRE(b.begin(set, kOx, kOy, FGP_HANDLE_NONE, p, 0));
    float x, y;
    dir(45, 1, &x, &y);
    b.update(x, y, 16000, p);
    /* equal distance and angle: handle order decides, the same every time */
    CHECK(b.highlighted() == 11);
    /* rolling the stick reaches the one at its own bearing; the ones exactly behind the nearest
       are shadowed (D-pad stepping reaches them) */
    std::set<fgp_handle> reached;
    for (int d = 0; d <= 90; ++d) {
        dir(d, 1, &x, &y);
        b.update(x, y, 16000 + uint64_t(d + 1) * 16000, p);
        reached.insert(b.highlighted());
    }
    CHECK(reached.count(11) == 1);
    CHECK(reached.count(12) == 1);
    CHECK(reached.count(10) == 0);
    CHECK(reached.count(13) == 0);
    const sel::Page &pg = *b.current_page();
    CHECK(slot_of(pg, 10)->shadowed);
    CHECK(slot_of(pg, 13)->shadowed);
    CHECK(!slot_of(pg, 12)->shadowed);
}

TEST_CASE("select: a stick held on an unshadowed thing's bearing always reaches it") {
    std::vector<fgp_object> set;
    for (int i = 0; i < 30; ++i)
        set.push_back(thing(fgp_handle(i + 1), 7.0 * i + (i % 3), 50 + 5 * i, 2 + i / 3, "x"));
    sel::Params p = defaults();
    p.max_angle_deg = 180;
    const sel::Page pg = sel::paginate(set, kOx, kOy, p)[0];
    REQUIRE(pg.size() == 30);
    for (const sel::Slot &s : pg) {
        if (s.shadowed)
            continue;
        CHECK(pg[size_t(sel::pick(pg, s.deg, -1, p))].handle == s.handle);
        /* from any other current thing too (hysteresis is capped at half the gap) */
        for (size_t c = 0; c < pg.size(); ++c)
            CHECK(pg[size_t(sel::pick(pg, s.deg, int(c), p))].handle == s.handle);
    }
}

TEST_CASE("select: engage, release, max angle, hysteresis, latch, centred release") {
    std::vector<fgp_object> set = {thing(1, 0, 100, 3, "north"), thing(2, 90, 100, 3, "east"),
                                   thing(3, 100, 160, 5, "east-ish")};
    const sel::Params p = defaults();
    sel::Browser b;
    REQUIRE(b.begin(set, kOx, kOy, 99, p, 0));
    uint64_t t = 0;
    auto tick = [&](double deg, float mag) {
        float x, y;
        dir(deg, mag, &x, &y);
        t += 16000;
        b.update(x, y, t, p);
    };
    tick(0, 0.4f); /* below engage */
    CHECK(!b.engaged());
    CHECK(b.highlighted() == FGP_HANDLE_NONE);
    tick(0, 0.6f);
    CHECK(b.highlighted() == 1);
    tick(0, 0.4f); /* between release and engage: still engaged */
    CHECK(b.highlighted() == 1);
    tick(225, 1); /* nothing within 45 degrees */
    CHECK(b.nothing_that_way());
    CHECK(b.highlighted() == FGP_HANDLE_NONE);
    tick(90, 1);
    const fgp_handle at90 = b.highlighted();
    CHECK(at90 == 2);
    const double other = slot_of(*b.current_page(), 3)->deg;
    const double mid = w::wrap_deg(90 + w::ang_signed(90, other) / 2);
    /* just past the midpoint: hysteresis keeps the current one */
    tick(mid + w::ang_signed(90, other) / std::fabs(w::ang_signed(90, other)) * 2, 1);
    CHECK(b.highlighted() == 2);
    tick(other, 1);
    CHECK(b.highlighted() == 3);
    /* let go and release LB within the latch: the choice stands */
    tick(other, 0);
    CHECK(b.highlighted() == FGP_HANDLE_NONE);
    CHECK(b.release(t + 100000, p) == 3);
    /* centred release after the latch: no change */
    REQUIRE(b.begin(set, kOx, kOy, 99, p, t));
    tick(0, 1);
    tick(0, 0);
    CHECK(b.release(t + 200000, p) == FGP_HANDLE_NONE);
    /* never engaged: no change */
    REQUIRE(b.begin(set, kOx, kOy, 99, p, t));
    CHECK(b.release(t + 1000, p) == FGP_HANDLE_NONE);
}

TEST_CASE("select: smoothing judges a flick where it ends") {
    std::vector<fgp_object> set = {thing(1, 0, 100, 3, "n"), thing(2, 90, 100, 3, "e")};
    sel::Params p = defaults();
    p.smooth_ms = 40;
    sel::Browser b;
    REQUIRE(b.begin(set, kOx, kOy, FGP_HANDLE_NONE, p, 0));
    float x, y;
    dir(0, 1, &x, &y);
    b.update(x, y, 16000, p);
    CHECK(b.highlighted() == 1);
    dir(90, 1, &x, &y);
    b.update(x, y, 32000, p); /* one tick after the flick: not there yet */
    CHECK(b.highlighted() == 1);
    for (int i = 0; i < 20; ++i)
        b.update(x, y, 48000 + uint64_t(i) * 16000, p);
    CHECK(b.highlighted() == 2);
}

TEST_CASE("select: pages of max_slots by distance, radius scope, stable directions") {
    std::vector<fgp_object> set;
    for (int i = 0; i < 31; ++i)
        set.push_back(thing(fgp_handle(i + 1), i * 11.0, 40 + 8 * i, 1 + i, "t"));
    sel::Params p = defaults();
    sel::Browser b;
    REQUIRE(b.begin(set, kOx, kOy, FGP_HANDLE_NONE, p, 0));
    CHECK(b.page_count() == 1); /* the default: everything at once */
    CHECK(b.last_pos() == 31);
    CHECK(!b.page(1));
    p.max_slots = 12;
    REQUIRE(b.begin(set, kOx, kOy, FGP_HANDLE_NONE, p, 0));
    CHECK(b.page_count() == 3);
    CHECK(b.first_pos() == 1);
    CHECK(b.last_pos() == 12);
    CHECK(b.page(1));
    CHECK(b.first_pos() == 13);
    CHECK(b.last_pos() == 24);
    CHECK(b.page(1));
    CHECK(b.last_pos() == 31);
    CHECK(b.page(1)); /* wraps */
    CHECK(b.page_index() == 0);
    /* the nearest 12 are on the first page */
    for (const sel::Slot &s : *b.current_page())
        CHECK(s.handle <= 12);
    /* a vanished thing drops out; the others keep their assigned angles */
    std::map<fgp_handle, double> before;
    for (const sel::Slot &s : *b.current_page())
        before[s.handle] = s.deg;
    b.drop(5);
    CHECK(b.total() == 30);
    for (const sel::Slot &s : *b.current_page()) {
        CHECK(s.handle != 5);
        CHECK(s.deg == before[s.handle]);
    }
    p.radius_hexes = 10;
    REQUIRE(b.begin(set, kOx, kOy, FGP_HANDLE_NONE, p, 0));
    CHECK(b.total() == 10);
    CHECK(b.page_count() == 1);
    CHECK(!b.page(1));
}

/* ---------------------------------------------------------------- stepping (pure) */

TEST_CASE("cycle: distance order, ties clockwise from screen-up; other orders") {
    std::vector<fgp_object> set = {thing(1, 200, 100, 3, "a"), thing(2, 10, 100, 3, "b"),
                                   thing(3, 90, 50, 1, "c"), thing(4, 300, 200, 6, "d")};
    CHECK(cyc::order(set, cyc::Order::Distance, kOx, kOy, false) ==
          std::vector<fgp_handle>{3, 2, 1, 4});
    CHECK(cyc::order(set, cyc::Order::Clockwise, kOx, kOy, false) ==
          std::vector<fgp_handle>{2, 3, 1, 4});
    CHECK(cyc::order(set, cyc::Order::LeftToRight, kOx, kOy, false) ==
          std::vector<fgp_handle>{4, 1, 2, 3});
    /* combat groups: hostiles first */
    set.push_back(thing(5, 0, 300, 9, "gecko", FGP_OBJ_CRITTER, kAct | FGP_OF_HOSTILE));
    set.push_back(thing(6, 0, 250, 8, "villager", FGP_OBJ_CRITTER, kAct));
    CHECK(cyc::order(set, cyc::Order::Distance, kOx, kOy, true) ==
          std::vector<fgp_handle>{5, 6, 3, 2, 1, 4});
}

TEST_CASE("cycle: start, wrap, frozen order, newcomers append, vanished drop out") {
    std::vector<fgp_object> set = {thing(1, 0, 50, 1, "a"), thing(2, 90, 80, 2, "b"),
                                   thing(3, 180, 110, 3, "c")};
    cyc::Params p;
    p.freeze_ms = 2000;
    p.freeze_hexes = 2;
    cyc::Stepper s;
    uint64_t t = 1000000;
    /* no focus: next takes the first, prev the last */
    CHECK(s.step(1, FGP_HANDLE_NONE, set, kOx, kOy, false, t, 0, p).handle == 1);
    s.reset();
    CHECK(s.step(-1, FGP_HANDLE_NONE, set, kOx, kOy, false, t, 0, p).handle == 3);
    /* from the focus: next is farther, prev nearer; wrap */
    cyc::StepResult r = s.step(1, 2, set, kOx, kOy, false, t += 100000, 0, p);
    CHECK(r.handle == 3);
    CHECK(r.pos == 3);
    CHECK(r.count == 3);
    r = s.step(1, 3, set, kOx, kOy, false, t += 100000, 0, p);
    CHECK(r.handle == 1);
    CHECK(r.wrapped);
    /* the scene reshuffles while stepping: the order does not */
    set[0].hex_distance = 9;
    set.push_back(thing(4, 270, 20, 1, "newcomer"));
    r = s.step(1, 1, set, kOx, kOy, false, t += 100000, 0, p);
    CHECK(r.handle == 2);
    CHECK(s.frozen_order() == std::vector<fgp_handle>{1, 2, 3, 4});
    set.erase(set.begin() + 1); /* b vanishes */
    r = s.step(1, 2, set, kOx, kOy, false, t += 100000, 0, p);
    CHECK(s.frozen_order() == std::vector<fgp_handle>{1, 3, 4});
    CHECK(r.handle == 1); /* the current focus is gone: next takes the first */
    /* the freeze ends after freeze_ms, or after walking freeze_hexes */
    CHECK(s.frozen(t + 1000000, 0, p));
    CHECK(!s.frozen(t + 2100000, 0, p));
    CHECK(!s.frozen(t, 2, p));
    r = s.step(1, FGP_HANDLE_NONE, set, kOx, kOy, false, t + 2100000, 0, p);
    CHECK(s.frozen_order() == std::vector<fgp_handle>{4, 3, 1});
}

TEST_CASE("cycle: step_filter off, demote and skip; groups kept") {
    constexpr uint32_t kLoot = FGP_OF_HAS_LOOT;
    const std::vector<fgp_object> base = {
        thing(1, 0, 50, 1, "empty a", FGP_OBJ_CONTAINER),
        thing(2, 40, 60, 2, "full", FGP_OBJ_CONTAINER, kAct | kLoot),
        thing(3, 80, 70, 3, "rock"),
        thing(4, 120, 80, 4, "empty b", FGP_OBJ_CONTAINER),
        thing(5, 160, 90, 5, "door", FGP_OBJ_DOOR),
    };
    auto handles = [](const std::vector<fgp_object> &v) {
        std::vector<fgp_handle> h;
        for (const fgp_object &o : v)
            h.push_back(o.handle);
        return h;
    };
    using H = std::vector<fgp_handle>;
    /* exploration: no groups */
    {
        std::vector<fgp_object> set = base;
        std::vector<int> g;
        cyc::step_filter(&set, &g, cyc::EmptyLoot::Off, cyc::Filter::All);
        CHECK(handles(set) == handles(base)); /* identity */
        CHECK(g.empty());
        cyc::step_filter(&set, &g, cyc::EmptyLoot::Skip, cyc::Filter::All);
        CHECK(handles(set) == H{2, 3, 5});
        CHECK(g.empty());
        set = base;
        cyc::step_filter(&set, &g, cyc::EmptyLoot::Demote, cyc::Filter::All);
        CHECK(handles(set) == handles(base));
        CHECK(g == std::vector<int>{1, 0, 0, 1, 0});
        CHECK(cyc::order(set, cyc::Order::Distance, kOx, kOy, g) == H{2, 3, 5, 1, 4});
        set = base;
        g.clear();
        cyc::step_filter(&set, &g, cyc::EmptyLoot::Off, cyc::Filter::Loot);
        CHECK(handles(set) == H{2, 3}); /* lootable only: the full container and the item */
    }
    /* combat: groups hostiles 0, others 1, objects 2, Ground 3 */
    {
        std::vector<fgp_object> set = base;
        set.push_back(thing(6, 200, 100, 6, "gecko", FGP_OBJ_CRITTER, kAct | FGP_OF_HOSTILE));
        set.push_back(thing(7, 240, 110, 1, "sulik", FGP_OBJ_CRITTER, kAct | FGP_OF_PARTY));
        set.push_back(thing(8, 280, 30, 0, "ground", FGP_OBJ_ITEM, 0));
        std::vector<int> g = {2, 2, 2, 2, 2, 0, 1, 3};
        const std::vector<fgp_object> all = set;
        cyc::step_filter(&set, &g, cyc::EmptyLoot::Off, cyc::Filter::All);
        CHECK(handles(set) == handles(all));
        CHECK(g == std::vector<int>{2, 2, 2, 2, 2, 0, 1, 3});
        cyc::step_filter(&set, &g, cyc::EmptyLoot::Demote, cyc::Filter::All);
        CHECK(g == std::vector<int>{5, 4, 4, 5, 4, 0, 2, 6});
        CHECK(cyc::order(set, cyc::Order::Distance, kOx, kOy, g) == H{6, 7, 2, 3, 5, 1, 4, 8});
        set = all;
        g = {2, 2, 2, 2, 2, 0, 1, 3};
        cyc::step_filter(&set, &g, cyc::EmptyLoot::Skip, cyc::Filter::All);
        CHECK(handles(set) == H{2, 3, 5, 6, 7, 8});
        CHECK(g == std::vector<int>{2, 2, 2, 0, 1, 3});
        CHECK(cyc::order(set, cyc::Order::Distance, kOx, kOy, g) == H{6, 7, 2, 3, 5, 8});
        /* skip keeps a D-pad-only empty (browsing cannot reach it), last within its group */
        set = all;
        g = {2, 2, 2, 2, 2, 0, 1, 3};
        cyc::step_filter(&set, &g, cyc::EmptyLoot::Skip, cyc::Filter::All, H{4});
        CHECK(handles(set) == H{2, 3, 4, 5, 6, 7, 8});
        CHECK(cyc::order(set, cyc::Order::Distance, kOx, kOy, g) == H{6, 7, 2, 3, 5, 4, 8});
    }
    /* a locked container is never empty (owner, F4): demote and skip leave it where it is,
       whatever it holds */
    {
        std::vector<fgp_object> set = base;
        set[3].flags |= FGP_OF_LOCKED; /* "empty b" */
        std::vector<int> g;
        cyc::step_filter(&set, &g, cyc::EmptyLoot::Skip, cyc::Filter::All);
        CHECK(handles(set) == H{2, 3, 4, 5});
        CHECK(g.empty());
        set = base;
        set[3].flags |= FGP_OF_LOCKED;
        cyc::step_filter(&set, &g, cyc::EmptyLoot::Demote, cyc::Filter::All);
        CHECK(g == std::vector<int>{1, 0, 0, 0, 0});
        CHECK(cyc::order(set, cyc::Order::Distance, kOx, kOy, g) == H{2, 3, 4, 5, 1});
        /* loot-only stepping keeps a locked container whatever it holds (owner, F8) */
        set = base;
        set[3].flags |= FGP_OF_LOCKED | kAct;
        g.clear();
        cyc::step_filter(&set, &g, cyc::EmptyLoot::Skip, cyc::Filter::Loot);
        CHECK(handles(set) == H{2, 3, 4});
    }
    /* exploration skip with a D-pad-only empty: kept, last */
    {
        std::vector<fgp_object> set = base;
        std::vector<int> g;
        cyc::step_filter(&set, &g, cyc::EmptyLoot::Skip, cyc::Filter::All, H{1});
        CHECK(handles(set) == H{1, 2, 3, 5});
        CHECK(cyc::order(set, cyc::Order::Distance, kOx, kOy, g) == H{2, 3, 5, 1});
    }
}

TEST_CASE("select: unpointable - behind a nearer thing, beyond the radius") {
    const std::vector<fgp_object> set = {
        thing(1, 90, 40, 2, "rock"),
        thing(2, 90, 100, 5, "chest behind the rock", FGP_OBJ_CONTAINER),
        thing(3, 200, 60, 3, "crate", FGP_OBJ_CONTAINER),
        thing(4, 300, 300, 15, "far barrel", FGP_OBJ_CONTAINER),
    };
    sel::Params p = defaults();
    CHECK(sel::unpointable(set, kOx, kOy, p) == std::vector<fgp_handle>{2});
    p.radius_hexes = 10;
    std::vector<fgp_handle> u = sel::unpointable(set, kOx, kOy, p);
    std::sort(u.begin(), u.end());
    CHECK(u == std::vector<fgp_handle>{2, 4});
}

/* ---------------------------------------------------------------- automatic focus (pure) */

TEST_CASE("ambient: heading score, back angle, switch margin and time, standing still") {
    amb::Params p;
    p.radius_hexes = 8;
    p.penalty_hexes = 4;
    p.back_angle_deg = 110;
    p.back_radius_hexes = 2;
    p.margin_hexes = 1.5;
    p.switch_ms = 150;
    /* ahead (east) at 4 hexes beats sideways (north) at 3: 4 + 0 < 3 + 4 */
    std::vector<fgp_object> set = {
        thing(1, 90, 100, 4, "ahead"), thing(2, 0, 80, 3, "side"), thing(3, 270, 60, 3, "behind"),
        thing(4, 270, 30, 1, "close behind"), thing(5, 90, 400, 12, "out of range")};
    CHECK(amb::score(set[0], kOx, kOy, true, 90, p) == doctest::Approx(4));
    CHECK(amb::score(set[1], kOx, kOy, true, 90, p) == doctest::Approx(7));
    CHECK(amb::score(set[2], kOx, kOy, true, 90, p) < 0);
    CHECK(amb::score(set[3], kOx, kOy, true, 90, p) == doctest::Approx(5));
    CHECK(amb::score(set[4], kOx, kOy, true, 90, p) < 0);
    amb::Ambient a;
    amb::Input in;
    in.ox = kOx;
    in.oy = kOy;
    in.has_heading = true;
    in.heading_deg = 90;
    in.moving = true;
    in.now_us = 1000000;
    CHECK(a.update(set, in, p) == 1);
    /* turning north: "side" is now better by 4 + 4 - 3 = 5 > margin, but only after switch_ms */
    in.heading_deg = 0;
    in.now_us += 16000;
    CHECK(a.update(set, in, p) == 1);
    in.now_us += 100000;
    CHECK(a.update(set, in, p) == 1);
    in.now_us += 60000;
    CHECK(a.update(set, in, p) == 2);
    /* standing still never changes it, whatever the scores */
    in.moving = false;
    in.heading_deg = 90;
    for (int i = 0; i < 100; ++i) {
        in.now_us += 16000;
        CHECK(a.update(set, in, p) == 2);
    }
    /* a vanished incumbent is dropped; standing, no replacement */
    set.erase(set.begin() + 1);
    CHECK(a.update(set, in, p) == FGP_HANDLE_NONE);
    in.acquire = true;
    CHECK(a.update(set, in, p) == 1);
}

/* ---------------------------------------------------------------- the module, full pipeline */

TEST_CASE("world focus: D-pad stepping moves the one outline; count label; wrap") {
    WRig r;
    r.add(thing(1, 0, 60, 2, "Pot"));
    r.add(thing(2, 90, 90, 3, "Villager", FGP_OBJ_CRITTER));
    r.add(thing(3, 200, 150, 5, "Door", FGP_OBJ_DOOR));
    r.tick();
    r.tick();
    /* first focus on a map: the automatic focus acquires the nearest */
    CHECK(r.info().handle == 1);
    CHECK(r.info().source == wf::Source::Auto);
    check_outline_is_target(r);
    r.click(FGP_BTN_DPAD_RIGHT);
    CHECK(r.info().handle == 2);
    CHECK(r.info().source == wf::Source::Step);
    CHECK(r.info().chosen);
    check_outline_is_target(r);
    r.click(FGP_BTN_DPAD_RIGHT);
    CHECK(r.info().handle == 3);
    r.click(FGP_BTN_DPAD_RIGHT); /* wrap */
    CHECK(r.info().handle == 1);
    CHECK(bindtest::contains(r.events,
                             "{\"event\":\"bump\",\"module\":\"world_focus\",\"why\":\"wrap\"}"));
    r.click(FGP_BTN_DPAD_LEFT);
    CHECK(r.info().handle == 3);
    check_outline_is_target(r);
    /* the label carries "3 / 3" and only label + nothing else is drawn */
    CHECK(wf::drawn_items(*r.ctx) == 1);
    char *json = nullptr;
    REQUIRE(fgp_debug_state_json(r.ctx, &json) == FGP_OK);
    std::string s(json);
    fgp_free(json);
    CHECK(s.find("\"pos\":3") != std::string::npos);
    /* B drops the chosen focus; the automatic one resumes */
    r.click(FGP_BTN_EAST);
    r.tick();
    CHECK(r.info().source == wf::Source::Auto);
    check_outline_is_target(r);
}

TEST_CASE("world focus: browse on a bare right-stick push - live highlight, centring chooses") {
    WRig r;
    r.add(thing(1, 0, 60, 2, "North pot"));
    r.add(thing(2, 90, 90, 3, "East villager", FGP_OBJ_CRITTER));
    r.add(thing(3, 180, 120, 4, "South door", FGP_OBJ_DOOR));
    r.tick();
    r.tick();
    REQUIRE(r.info().handle == 1);

    /* push the right stick east, no button: the highlight follows, the focus has not changed */
    r.point(90);
    r.tick();
    r.tick();
    CHECK(r.top() == "world.walk");
    CHECK(r.info().browsing);
    CHECK(r.info().shown == 2);
    CHECK(r.outlined() == std::set<fgp_handle>{2});
    CHECK(r.info().handle == 1);
    /* only the label (world focus) and its [A] <verb> badge (hud) are drawn: no hint line */
    CHECK(wf::drawn_items(*r.ctx) == 1);
    CHECK(fgp::overlay::hud::drawn_items(*r.ctx) <= 1);
    CHECK(r.ctx->draw_list.cmd_count ==
          wf::drawn_cmds(*r.ctx) + fgp::overlay::hud::drawn_cmds(*r.ctx));
    /* A does nothing while the stick points */
    r.fh.performs.clear();
    r.take_actions();
    r.click(FGP_BTN_SOUTH);
    CHECK(r.fh.performs.empty());
    CHECK(r.info().browsing);
    /* point south, let the stick centre: the latch keeps it */
    r.point(180);
    r.tick();
    r.tick();
    CHECK(r.info().shown == 3);
    r.stick_r(0, 0);
    r.tick();
    r.tick();
    CHECK(r.info().handle == 3);
    CHECK(r.info().source == wf::Source::Browse);
    CHECK(!r.info().browsing);
    check_outline_is_target(r);

    /* pointing where nothing lies, then centring: no change */
    r.point(270);
    r.run(100);
    CHECK(r.info().browsing);
    CHECK(r.info().shown == 3);
    r.stick_r(0, 0);
    r.run(50);
    CHECK(r.info().handle == 3);
    check_outline_is_target(r);

    /* B while pointing: focus returns; the still-pushed stick starts nothing until centred */
    r.point(0);
    r.run(64);
    CHECK(r.info().shown == 1);
    r.click(FGP_BTN_EAST);
    CHECK(!r.info().browsing);
    CHECK(r.info().shown == 3);
    r.run(64);
    CHECK(!r.info().browsing);
    r.stick_r(0, 0);
    r.tick();
    CHECK(r.info().handle == 3);
    check_outline_is_target(r);

    /* hold RB (the action wheel takes the right stick): pushing it does not browse */
    r.down(FGP_BTN_RSHOULDER);
    r.tick();
    r.point(90);
    r.run(64);
    CHECK(!r.info().browsing);
    r.stick_r(0, 0); /* centred: the wheel closes with nothing done */
    r.run(50);
    r.up(FGP_BTN_RSHOULDER);
    r.run(50);
    CHECK(!r.info().browsing);
    CHECK(r.info().handle == 3);
}

namespace {

/* counts.browses and gestures.rs_live from the state JSON (what the harness `expect` reads) */
struct GateView {
    double browses = -1;
    bool rs_live = true;
};
GateView gate_view(WRig &r) {
    GateView v;
    cJSON *root = fgp::state_json_tree(*r.ctx);
    REQUIRE(root);
    cJSON *mods = cJSON_GetObjectItem(root, "modules");
    cJSON *counts = cJSON_GetObjectItem(cJSON_GetObjectItem(mods, "world_focus"), "counts");
    v.browses = cJSON_GetNumberValue(cJSON_GetObjectItem(counts, "browses"));
    v.rs_live = cJSON_IsTrue(cJSON_GetObjectItem(cJSON_GetObjectItem(mods, "gestures"), "rs_live"));
    cJSON_Delete(root);
    return v;
}

int focus_events(WRig &r) {
    int n = 0;
    for (const std::string &e : r.events)
        n += e.find("\"event\":\"world_focus\"") != std::string::npos;
    return n;
}

/* A thing focused, the scene ready. */
void setup_gate_scene(WRig &r) {
    r.add(thing(1, 0, 60, 2, "North pot"));
    r.add(thing(2, 90, 90, 3, "East villager", FGP_OBJ_CRITTER));
    r.tick();
    r.tick();
    REQUIRE(r.info().handle == 1);
    REQUIRE(r.top() == "world.walk");
}

/* Nothing browses while RS is held: no browse, focus kept, no focus event, count unchanged. */
void check_gated(WRig &r, double browses, int events) {
    CHECK(!r.info().browsing);
    CHECK(r.info().handle == 1);
    CHECK(focus_events(r) == events);
    const GateView v = gate_view(r);
    CHECK(v.browses == browses);
    CHECK_FALSE(v.rs_live);
}

/* RS still pushed east, back in the world: centring and pushing again browses once. */
void check_recentre_browses(WRig &r, double browses) {
    r.stick_r(0, 0);
    r.tick();
    CHECK(gate_view(r).rs_live);
    r.point(90);
    r.tick();
    r.tick();
    CHECK(r.info().browsing);
    CHECK(gate_view(r).browses == browses + 1);
}

/* An inventory screen opens and closes with RS held east throughout. */
void screen_round_trip(WRig &r, double browses, int events) {
    r.fh.screen_tag = "inventory";
    r.tick();
    r.tick();
    CHECK(r.top() == "inventory");
    r.fh.screen_tag.clear();
    r.tick();
    REQUIRE(r.top() == "world.walk");
    for (int i = 0; i < 20; ++i) {
        r.tick();
        check_gated(r, browses, events);
    }
}

} // namespace

TEST_CASE("world focus: RS held through focus loss and a screen close browses nothing until it "
          "has centred") {
    WRig r;
    setup_gate_scene(r);
    SUBCASE("a browse running at the focus loss") {
        const double b0 = gate_view(r).browses;
        r.point(90, 0.8f);
        r.tick();
        r.tick();
        REQUIRE(r.info().browsing);
        const double b1 = gate_view(r).browses;
        CHECK(b1 == b0 + 1);
        const int ev = focus_events(r);
        fgp_notify(r.ctx, FGP_N_FOCUS_LOST, 0, nullptr);
        r.tick();
        check_gated(r, b1, ev);
        screen_round_trip(r, b1, ev);
        check_recentre_browses(r, b1);
    }
    SUBCASE("RS pushed only after the screen opened") {
        const double b0 = gate_view(r).browses;
        const int ev = focus_events(r);
        r.fh.screen_tag = "inventory";
        r.tick();
        r.tick();
        REQUIRE(r.top() == "inventory");
        r.tick(); /* the context change's gate opens on this neutral frame */
        r.point(90, 0.8f);
        r.tick();
        r.tick();
        r.fh.screen_tag.clear();
        r.tick();
        REQUIRE(r.top() == "world.walk");
        for (int i = 0; i < 20; ++i) {
            r.tick();
            check_gated(r, b0, ev);
        }
        check_recentre_browses(r, b0);
    }
    SUBCASE("a disconnect and a reconnect with RS held") {
        const double b0 = gate_view(r).browses;
        const int ev = focus_events(r);
        r.point(90, 0.8f);
        r.pad.connected = 0;
        r.tick();
        r.pad.connected = 1;
        for (int i = 0; i < 20; ++i) {
            r.tick();
            check_gated(r, b0, ev);
        }
        check_recentre_browses(r, b0);
    }
    SUBCASE("the recovery chord with RS held") {
        /* RS pushed first (a browse runs), then the chord resets everything */
        r.point(90, 0.8f);
        r.tick();
        r.tick();
        REQUIRE(r.info().browsing);
        const double b0 = gate_view(r).browses;
        const int ev = focus_events(r);
        r.down(FGP_BTN_BACK);
        r.down(FGP_BTN_START);
        r.run(1200); /* past hold.recovery_chord_ms */
        r.up(FGP_BTN_BACK);
        r.up(FGP_BTN_START);
        r.tick();
        for (int i = 0; i < 20; ++i) {
            r.tick();
            check_gated(r, b0, ev);
        }
        check_recentre_browses(r, b0);
    }
}

TEST_CASE("world focus: browse measures from the character, also with the camera panned away") {
    /* the camera was panned (LT) so the character stands below the view: player_x/y are off
       screen. Things are placed relative to the character; the view centre lies above them, so
       measuring from it would turn every direction around. */
    WRig r;
    const int px = 320, py = 600; /* off the 640x480 screen */
    r.fh.state.player_x = px;
    r.fh.tiles[5000] = {px, py, true, true, FGP_HANDLE_NONE};
    /* the character's sprite: its hot point (middle, 3/5 down) is (px, py); the hex centre
       (player_x/y) is lower, at its feet */
    fgp_object me;
    std::memset(&me, 0, sizeof me);
    me.handle = 900;
    me.kind = FGP_OBJ_PLAYER;
    me.sprite_rect = {px - 20, py - 45, 41, 76};
    me.tile = 5000;
    r.add(me);
    r.fh.state.player_y = py + 30;
    auto at = [&](fgp_handle h, double deg, double dist, const char *n) {
        fgp_object o = thing(h, deg, dist, int(dist / 32), n);
        o.hot_x += px - kOx;
        o.hot_y += py - kOy;
        o.sprite_rect.x += px - kOx;
        o.sprite_rect.y += py - kOy;
        return o;
    };
    /* all on screen (y < 480), up / up-left / up-right of the character */
    r.add(at(1, 0, 300, "up"));
    r.add(at(2, 315, 250, "up-left"));
    r.add(at(3, 45, 250, "up-right"));
    r.add(at(4, 0, 160, "near, up"));
    r.add(at(5, 20, 180, "slightly right of up"));
    r.tick();
    r.tick();
    r.point(0); /* a bare push starts the browse */
    r.tick();
    REQUIRE(r.info().browsing);
    const std::vector<sel::Page> pages = wf::browse_pages(*r.ctx);
    REQUIRE(pages.size() == 1);
    CHECK(slot_of(pages[0], 1)->true_deg == doctest::Approx(0).epsilon(0.01));
    const std::pair<double, fgp_handle> want[] = {{0, 4}, {315, 2}, {45, 3}, {20, 5}};
    for (const auto &wnt : want) {
        r.point(wnt.first);
        r.run(64);
        CHECK_MESSAGE(r.info().shown == wnt.second, wnt.first);
        r.stick_r(0, 0);
        r.run(64);
    }
}

TEST_CASE("world focus: the D-pad pages while the right stick points; nothing here; radius") {
    WRig r;
    REQUIRE(fgp_tunable_set(r.ctx, "select.max_slots", 12) == FGP_OK);
    for (int i = 0; i < 20; ++i)
        r.add(thing(fgp_handle(i + 1), i * 18.0, 40 + 10 * i, 1 + i, "thing"));
    r.tick();
    r.tick();
    /* point at the direction of thing 15 (far, on page 2) */
    r.point(14 * 18.0);
    r.tick();
    CHECK(wf::browse_status(*r.ctx).find("1-12 of 20") != std::string::npos);
    r.click(FGP_BTN_DPAD_RIGHT);
    CHECK(wf::browse_status(*r.ctx).find("13-20 of 20") != std::string::npos);
    r.run(64);
    CHECK(r.info().shown == 15);
    r.stick_r(0, 0);
    r.tick();
    CHECK(r.info().handle == 15);

    WRig e;
    e.tick();
    e.point(0);
    e.tick();
    int toasts = 0;
    for (const std::string &ev : e.events)
        toasts += ev.find("Nothing here") != std::string::npos;
    CHECK(toasts == 1);
    e.run(200); /* one browse per push: no repeated toast while the stick stays pushed */
    int again = 0;
    for (const std::string &ev : e.events)
        again += ev.find("Nothing here") != std::string::npos;
    CHECK(again == 1);
    e.stick_r(0, 0);
    e.tick();
}

TEST_CASE("world focus: invariants over a random input sequence") {
    WRig r;
    for (int i = 0; i < 9; ++i)
        r.add(thing(fgp_handle(i + 1), i * 40.0 + 7, 50 + 25 * i, 1 + i, "thing"));
    r.tick();
    uint32_t seed = 12345;
    auto rnd = [&seed]() {
        seed = seed * 1103515245u + 12345u;
        return (seed >> 16) & 0x7fff;
    };
    for (int step = 0; step < 600; ++step) {
        switch (rnd() % 8) {
        case 0:
            r.click(FGP_BTN_DPAD_RIGHT);
            break;
        case 1:
            r.click(FGP_BTN_DPAD_LEFT);
            break;
        case 2:
            r.down(FGP_BTN_LSHOULDER);
            break;
        case 3:
            r.up(FGP_BTN_LSHOULDER);
            break;
        case 4:
            r.point(double(rnd() % 360), float(rnd() % 100) / 100.0f);
            break;
        case 5:
            r.stick_r(0, 0);
            break;
        case 6:
            r.click(FGP_BTN_EAST);
            break;
        default:
            break;
        }
        r.tick();
        check_outline_is_target(r);
        if (r.info().browsing) {
            const std::set<fgp_handle> out = r.outlined();
            CHECK(out.size() <= 1);
            CHECK(wf::drawn_items(*r.ctx) <= 2);
        }
    }
    r.up(FGP_BTN_LSHOULDER);
    r.stick_r(0, 0);
    r.run(200);
    /* with no input, focus never changes: things wander, the player stands */
    const fgp_handle f = r.info().handle;
    const uint64_t changes_before = r.fh.highlights.size();
    for (int i = 0; i < 3750; ++i) { /* 60 s at 16 ms */
        for (fgp_test::FakeObject &o : r.fh.objects) {
            o.obj.hot_x += (i / 50) % 2 ? 1 : -1;
            o.obj.hex_distance = 1 + int((o.obj.handle + fgp_handle(i / 200)) % 9);
        }
        r.tick();
        if (r.info().handle != f)
            break;
    }
    CHECK(r.info().handle == f);
    CHECK(r.fh.highlights.size() == changes_before);
    check_outline_is_target(r);
}

TEST_CASE("world focus: with the right stick held still, the highlight never changes") {
    WRig r;
    for (int i = 0; i < 6; ++i)
        r.add(thing(fgp_handle(i + 1), i * 60.0, 60 + 20 * i, 2 + i, "thing"));
    r.tick();
    r.point(118);
    r.run(100);
    const fgp_handle h = r.info().shown;
    CHECK(h == 3);
    for (int i = 0; i < 300; ++i) {
        /* the player and the things move: directions are not re-read */
        r.fh.state.player_x += (i % 2) ? 3 : -3;
        for (fgp_test::FakeObject &o : r.fh.objects)
            o.obj.hot_y += (i % 3) - 1;
        r.tick();
        CHECK(r.info().shown == h);
    }
    r.stick_r(0, 0);
    r.tick();
}

TEST_CASE("world focus: chosen focus lapses after walking away; vanished thing lapses") {
    WRig r;
    r.add(thing(1, 0, 60, 2, "Pot"));
    r.add(thing(2, 90, 90, 3, "Rock"));
    r.tick();
    r.tick();
    r.click(FGP_BTN_DPAD_RIGHT);
    REQUIRE(r.info().handle == 2);
    REQUIRE(r.info().chosen);
    /* walking 5 hexes with the rock still near: it stays chosen */
    for (int i = 1; i <= 5; ++i) {
        r.walk_tile(5000 + i, 0, 16);
        r.tick();
    }
    CHECK(r.info().handle == 2);
    /* the rock now beyond ambient.radius_hexes (8): the chosen focus lapses */
    r.obj(2)->hex_distance = 9;
    r.run(200);
    CHECK(r.info().source == wf::Source::Auto);
    CHECK(r.info().handle == 1);
    check_outline_is_target(r);
    /* the focused thing vanishes: dropped at once (revalidation), never outlined */
    r.fh.state.player_flags = 0;
    r.fh.objects.erase(r.fh.objects.begin());
    r.run(300);
    CHECK(r.info().handle != 1);
    CHECK(r.outlined().count(1) == 0);
}

TEST_CASE("world focus: press guard sends A to what was focused just before an automatic change") {
    WRig r;
    r.add(thing(1, 90, 60, 3, "East"));
    r.add(thing(2, 0, 60, 3, "North"));
    r.tick();
    r.walk_tile(5001, 16, 0); /* heading east */
    r.tick();
    r.walk_tile(5002, 16, 0);
    r.tick();
    REQUIRE(r.info().handle == 1);
    /* turn north: after switch_ms the automatic focus moves to North */
    r.walk_tile(5003, 0, -16);
    r.run(200);
    REQUIRE(r.info().handle == 2);
    /* A right now: the guard puts the focus and the outline back */
    CHECK(wf::press_target(*r.ctx) == 1);
    CHECK(r.info().handle == 1);
    CHECK(r.outlined() == std::set<fgp_handle>{1});
}

TEST_CASE("world focus: combat steps target groups, hostiles first") {
    WRig r;
    r.add(thing(1, 0, 40, 1, "Pot"));
    r.add(thing(2, 90, 90, 4, "Gecko", FGP_OBJ_CRITTER, kAct | FGP_OF_HOSTILE));
    r.add(thing(3, 180, 60, 2, "Sulik", FGP_OBJ_CRITTER, kAct | FGP_OF_PARTY));
    r.set_conditions({"combat", "player_turn"});
    r.fh.state.ap = 8;
    r.tick();
    r.tick();
    REQUIRE(r.top() == "combat.turn");
    r.click(FGP_BTN_DPAD_RIGHT);
    r.click(FGP_BTN_DPAD_RIGHT);
    r.click(FGP_BTN_DPAD_RIGHT);
    char *json = nullptr;
    REQUIRE(fgp_debug_state_json(r.ctx, &json) == FGP_OK);
    std::string s(json);
    fgp_free(json);
    CHECK(s.find("\"order\":[\"0x2\",\"0x3\",\"0x1\"]") != std::string::npos);
}

namespace {
std::string state_json(WRig &r) {
    char *json = nullptr;
    REQUIRE(fgp_debug_state_json(r.ctx, &json) == FGP_OK);
    std::string s(json);
    fgp_free(json);
    return s;
}
} // namespace

TEST_CASE("world focus: cycle.empty_loot skip steps only the full container; pointing reaches "
          "all") {
    struct Mode {
        const char *name;
        double value;
        std::vector<fgp_handle> round;
        const char *label;
    };
    /* 1 empty (north, nearest), 2 full (east), 3 empty (south-south-west, farthest). The
       automatic focus starts on 1; the rounds: off 1 2 3, demote 2 1 3, skip 2. */
    const Mode modes[] = {{"off", 0, {2, 3, 1}, "\"pos\":1,\"count\":3"},
                          {"demote", 1, {3, 2, 1}, "\"pos\":2,\"count\":3"},
                          {"skip", 2, {2, 2, 2}, "\"pos\":1,\"count\":1"}};
    for (const Mode &m : modes) {
        CAPTURE(m.name);
        WRig r;
        r.add(thing(1, 0, 60, 2, "Empty box", FGP_OBJ_CONTAINER));
        r.add(thing(2, 90, 90, 3, "Full chest", FGP_OBJ_CONTAINER, kAct | FGP_OF_HAS_LOOT));
        r.add(thing(3, 200, 150, 5, "Empty crate", FGP_OBJ_CONTAINER));
        REQUIRE(fgp_tunable_set(r.ctx, "cycle.empty_loot", m.value) == FGP_OK);
        r.tick();
        r.tick();
        REQUIRE(r.info().handle == 1);
        std::vector<fgp_handle> seen;
        for (int i = 0; i < 3; ++i) {
            r.click(FGP_BTN_DPAD_RIGHT);
            seen.push_back(r.info().handle);
            check_outline_is_target(r);
        }
        CHECK(seen == m.round);
        const std::string js = state_json(r);
        CHECK(js.find(m.label) != std::string::npos);
        CHECK(js.find(std::string("\"empty_loot\":\"") + m.name + "\"") != std::string::npos);
        CHECK(js.find("\"filter\":\"all\"") != std::string::npos);
        /* the right stick reaches every container, the empty ones too */
        for (const auto &t :
             {std::make_pair(fgp_handle(1), 0.0), std::make_pair(fgp_handle(3), 200.0),
              std::make_pair(fgp_handle(2), 90.0)}) {
            CAPTURE(t.first);
            r.point(t.second);
            r.tick();
            r.tick();
            CHECK(r.info().browsing);
            CHECK(r.info().shown == t.first);
            r.stick_r(0, 0);
            r.tick();
            r.tick();
            CHECK(r.info().handle == t.first);
            CHECK(r.info().source == wf::Source::Browse);
            check_outline_is_target(r);
        }
    }
}

TEST_CASE("world focus: cycle.empty_loot never treats a locked container as empty") {
    /* 1 locked and empty (nearest, the automatic focus), 2 empty, 3 locked and full, 4 full.
       Owner (F4): a locked container keeps its secret, so demote and skip treat 1 as a full
       one. Were it counted empty, demote would step 2 3 4 1 and skip would drop it. */
    struct Mode {
        const char *name;
        double value;
        std::vector<fgp_handle> step_set;
        std::vector<fgp_handle> round;
    };
    const Mode modes[] = {{"off", 0, {1, 2, 3, 4}, {2, 3, 4, 1}},
                          {"demote", 1, {1, 2, 3, 4}, {3, 4, 2, 1}},
                          {"skip", 2, {1, 3, 4}, {3, 4, 1, 3}}};
    for (const Mode &m : modes) {
        CAPTURE(m.name);
        WRig r;
        r.add(thing(1, 0, 60, 2, "Locked footlocker", FGP_OBJ_CONTAINER, kAct | FGP_OF_LOCKED));
        r.add(thing(2, 90, 90, 3, "Empty box", FGP_OBJ_CONTAINER));
        r.add(thing(3, 200, 150, 4, "Locked chest", FGP_OBJ_CONTAINER,
                    kAct | FGP_OF_LOCKED | FGP_OF_HAS_LOOT));
        r.add(thing(4, 300, 150, 5, "Full crate", FGP_OBJ_CONTAINER, kAct | FGP_OF_HAS_LOOT));
        REQUIRE(fgp_tunable_set(r.ctx, "cycle.empty_loot", m.value) == FGP_OK);
        r.tick();
        r.tick();
        REQUIRE(r.info().handle == 1);
        CHECK(wf::step_set(*r.ctx, cyc::Filter::All) == m.step_set);
        std::vector<fgp_handle> seen;
        for (int i = 0; i < 4; ++i) {
            r.click(FGP_BTN_DPAD_RIGHT);
            seen.push_back(r.info().handle);
        }
        CHECK(seen == m.round);
    }
}

TEST_CASE("world focus: cycle.empty_loot skip keeps an empty container only the D-pad reaches") {
    WRig r;
    r.add(thing(1, 90, 40, 2, "Rock"));
    r.add(thing(2, 90, 100, 5, "Empty chest", FGP_OBJ_CONTAINER)); /* straight behind the rock */
    r.add(thing(3, 200, 60, 3, "Empty crate", FGP_OBJ_CONTAINER));
    r.add(thing(4, 0, 80, 4, "Full chest", FGP_OBJ_CONTAINER, kAct | FGP_OF_HAS_LOOT));
    REQUIRE(fgp_tunable_set(r.ctx, "cycle.empty_loot", 2) == FGP_OK);
    r.tick();
    r.tick();
    /* the crate is pointable, so skipped; the chest behind the rock is kept, last */
    CHECK(wf::step_set(*r.ctx, cyc::Filter::All) == std::vector<fgp_handle>{1, 4, 2});
    std::vector<fgp_handle> seen;
    for (int i = 0; i < 3; ++i) {
        r.click(FGP_BTN_DPAD_RIGHT);
        seen.push_back(r.info().handle);
    }
    std::sort(seen.begin(), seen.end());
    CHECK(seen == std::vector<fgp_handle>{1, 2, 4});
}

TEST_CASE("world focus: cycle.empty_loot step_set and a filter change") {
    WRig r;
    r.add(thing(1, 0, 60, 2, "Empty box", FGP_OBJ_CONTAINER));
    r.add(thing(2, 90, 90, 3, "Full chest", FGP_OBJ_CONTAINER, kAct | FGP_OF_HAS_LOOT));
    r.add(thing(3, 200, 150, 5, "Door", FGP_OBJ_DOOR));
    r.tick();
    r.tick();
    CHECK(wf::step_set(*r.ctx, cyc::Filter::All) == std::vector<fgp_handle>{1, 2, 3});
    CHECK(wf::step_set(*r.ctx, cyc::Filter::Loot) == std::vector<fgp_handle>{2});
    r.click(FGP_BTN_DPAD_RIGHT);
    REQUIRE(r.info().handle == 2);
    /* skip while the order is frozen: the empty box drops out of it, nothing reshuffles */
    REQUIRE(fgp_tunable_set(r.ctx, "cycle.empty_loot", 2) == FGP_OK);
    CHECK(wf::step_set(*r.ctx, cyc::Filter::All) == std::vector<fgp_handle>{2, 3});
    r.click(FGP_BTN_DPAD_RIGHT);
    CHECK(r.info().handle == 3);
    r.click(FGP_BTN_DPAD_RIGHT);
    CHECK(r.info().handle == 2); /* wrapped past the dropped box */
    CHECK(state_json(r).find("\"order\":[\"0x2\",\"0x3\"]") != std::string::npos);
}

namespace {
/* 2 full containers, 1 empty, 1 corpse with loot, 1 ground item, 1 living critter, 1 door */
void loot_scene(WRig &r) {
    r.add(thing(1, 0, 50, 1, "Villager", FGP_OBJ_CRITTER));
    r.add(thing(2, 40, 70, 2, "Full chest", FGP_OBJ_CONTAINER, kAct | FGP_OF_HAS_LOOT));
    r.add(thing(3, 90, 80, 3, "Empty box", FGP_OBJ_CONTAINER));
    r.add(thing(4, 140, 90, 4, "Corpse", FGP_OBJ_CRITTER, kAct | FGP_OF_DEAD | FGP_OF_HAS_LOOT));
    r.add(thing(5, 190, 100, 5, "Door", FGP_OBJ_DOOR));
    r.add(thing(6, 240, 110, 6, "Knife"));
    r.add(thing(7, 300, 120, 7, "Full crate", FGP_OBJ_CONTAINER, kAct | FGP_OF_HAS_LOOT));
}

int count_events(const WRig &r, const std::string &needle) {
    int n = 0;
    for (const std::string &ev : r.events)
        n += ev.find(needle) != std::string::npos;
    return n;
}

const std::string kWrapBump = "{\"event\":\"bump\",\"module\":\"world_focus\",\"why\":\"wrap\"}";
} // namespace

TEST_CASE("world focus: hold LB steps only lootables; label counts lootables") {
    WRig r;
    loot_scene(r);
    r.tick();
    r.tick();
    REQUIRE(r.info().handle == 1); /* the automatic focus: the nearest, the villager */
    CHECK(wf::step_set(*r.ctx, cyc::Filter::Loot) == std::vector<fgp_handle>{2, 4, 6, 7});
    r.down(FGP_BTN_LSHOULDER);
    r.tick();
    REQUIRE(r.top() == "world.loot");
    std::vector<fgp_handle> seen;
    for (int i = 0; i < 4; ++i) {
        r.click(FGP_BTN_DPAD_RIGHT);
        seen.push_back(r.info().handle);
        CHECK(r.info().source == wf::Source::Step);
        check_outline_is_target(r);
        const std::string js = state_json(r);
        CHECK(js.find("\"pos\":" + std::to_string(i + 1) + ",\"count\":4") != std::string::npos);
        CHECK(js.find("\"filter\":\"loot\"") != std::string::npos);
    }
    CHECK(seen == std::vector<fgp_handle>{2, 4, 6, 7});
    CHECK(count_events(r, kWrapBump) == 0);
    r.click(FGP_BTN_DPAD_RIGHT); /* wrap */
    CHECK(r.info().handle == 2);
    CHECK(count_events(r, kWrapBump) == 1);
    r.click(FGP_BTN_DPAD_LEFT);
    CHECK(r.info().handle == 7);
    r.up(FGP_BTN_LSHOULDER);
    r.tick();
    CHECK(r.top() == "world.walk");
    /* A acts on the stepped lootable as on any chosen focus */
    CHECK(wf::press_target(*r.ctx) == 7);
}

TEST_CASE("world focus: hold LB steps a locked container whatever it holds") {
    WRig r;
    r.add(thing(1, 0, 60, 2, "Locked footlocker", FGP_OBJ_CONTAINER, kAct | FGP_OF_LOCKED));
    r.add(thing(2, 90, 90, 3, "Empty box", FGP_OBJ_CONTAINER, kAct));
    r.add(thing(3, 200, 150, 4, "Locked chest", FGP_OBJ_CONTAINER,
                kAct | FGP_OF_LOCKED | FGP_OF_HAS_LOOT));
    r.add(thing(4, 300, 150, 5, "Full crate", FGP_OBJ_CONTAINER, kAct | FGP_OF_HAS_LOOT));
    r.add(thing(5, 340, 160, 6, "Bare corpse", FGP_OBJ_CRITTER, kAct | FGP_OF_DEAD));
    r.tick();
    r.tick();
    /* the locked empty footlocker counts like the locked full chest; the empty box and the
       bare corpse do not */
    CHECK(wf::step_set(*r.ctx, cyc::Filter::Loot) == std::vector<fgp_handle>{1, 3, 4});
    r.down(FGP_BTN_LSHOULDER);
    r.tick();
    REQUIRE(r.top() == "world.loot");
    std::vector<fgp_handle> seen;
    for (int i = 0; i < 3; ++i) {
        r.click(FGP_BTN_DPAD_RIGHT);
        seen.push_back(r.info().handle);
        CHECK(state_json(r).find("\"count\":3") != std::string::npos);
    }
    std::sort(seen.begin(), seen.end());
    CHECK(seen == std::vector<fgp_handle>{1, 3, 4});
    r.up(FGP_BTN_LSHOULDER);
    r.tick();
}

TEST_CASE("world focus: releasing LB returns to the full set with a fresh order") {
    WRig r;
    loot_scene(r);
    r.tick();
    r.tick();
    r.down(FGP_BTN_LSHOULDER);
    r.tick();
    r.click(FGP_BTN_DPAD_RIGHT);
    r.click(FGP_BTN_DPAD_RIGHT);
    REQUIRE(r.info().handle == 4);
    r.up(FGP_BTN_LSHOULDER);
    r.tick();
    /* a plain step: the whole set, a fresh round from the current focus */
    r.click(FGP_BTN_DPAD_RIGHT);
    CHECK(r.info().handle == 5); /* the door, next after the corpse in the full order */
    std::string js = state_json(r);
    CHECK(js.find("\"filter\":\"all\"") != std::string::npos);
    CHECK(js.find("\"count\":7") != std::string::npos);
    /* LB again: a fresh loot round; the door is not in it, so the round starts at its first
       lootable (cycle.cc), and the full order does not leak into it */
    r.down(FGP_BTN_LSHOULDER);
    r.tick();
    r.click(FGP_BTN_DPAD_RIGHT);
    CHECK(r.info().handle == 2);
    js = state_json(r);
    CHECK(js.find("\"filter\":\"loot\"") != std::string::npos);
    CHECK(js.find("\"count\":4") != std::string::npos);
    r.up(FGP_BTN_LSHOULDER);
    r.tick();
}

TEST_CASE("world focus: nothing to loot bumps and toasts") {
    WRig r;
    r.add(thing(1, 0, 50, 1, "Villager", FGP_OBJ_CRITTER));
    r.add(thing(2, 90, 80, 3, "Empty box", FGP_OBJ_CONTAINER));
    r.add(thing(3, 190, 100, 5, "Door", FGP_OBJ_DOOR));
    r.tick();
    r.tick();
    REQUIRE(r.info().handle == 1);
    r.down(FGP_BTN_LSHOULDER);
    r.tick();
    r.click(FGP_BTN_DPAD_RIGHT);
    CHECK(r.info().handle == 1); /* nothing chosen, the focus unchanged */
    CHECK(r.info().source == wf::Source::Auto);
    CHECK(count_events(r, "\"why\":\"nothing\"") == 1);
    CHECK(count_events(r, "Nothing to loot") == 1);
    CHECK(count_events(r, "Nothing nearby") == 0);
    r.up(FGP_BTN_LSHOULDER);
    r.tick();
    /* the plain D-pad still steps the whole set */
    r.click(FGP_BTN_DPAD_RIGHT);
    CHECK(r.info().handle == 2);
}

TEST_CASE("world focus: with the right stick pointing, loot steps page like target steps") {
    WRig r;
    REQUIRE(fgp_tunable_set(r.ctx, "select.max_slots", 12) == FGP_OK);
    for (int i = 0; i < 20; ++i)
        r.add(thing(fgp_handle(i + 1), i * 18.0, 40 + 10 * i, 1 + i, "thing"));
    r.tick();
    r.tick();
    const fgp_handle before = r.info().handle;
    r.down(FGP_BTN_LSHOULDER);
    r.tick();
    REQUIRE(r.top() == "world.loot");
    r.point(14 * 18.0);
    r.tick();
    CHECK(wf::browse_status(*r.ctx).find("1-12 of 20") != std::string::npos);
    r.click(FGP_BTN_DPAD_RIGHT);
    CHECK(wf::browse_status(*r.ctx).find("13-20 of 20") != std::string::npos);
    r.click(FGP_BTN_DPAD_LEFT);
    CHECK(wf::browse_status(*r.ctx).find("1-12 of 20") != std::string::npos);
    CHECK(r.info().handle == before); /* paged, not stepped */
    r.stick_r(0, 0);
    r.tick();
    r.up(FGP_BTN_LSHOULDER);
    r.tick();
}

TEST_CASE("world focus: loot steps bound in combat step nothing") {
    WRig r({R"({"bindings":{"contexts":{"combat.turn":{"inputs":{
        "dpad_left":{"press":"target.prev_loot"}}}}}})"});
    loot_scene(r);
    r.set_conditions({"combat", "player_turn"});
    r.fh.state.ap = 8;
    r.tick();
    r.tick();
    REQUIRE(r.top() == "combat.turn");
    const fgp_handle before = r.info().handle;
    r.click(FGP_BTN_DPAD_LEFT);
    CHECK(r.info().handle == before);
    CHECK(count_events(r, "\"why\":\"no_loot_here\"") == 1);
}

TEST_CASE("stick clicks: R3 is ignored while LB or LT hold the right stick or a wheel is open") {
    /* R3 is bindable only where the right stick is idle: a layer that gives it no bare job and
       binds the held browse on LB (the defaults browse on the bare stick, so R3 is refused) */
    WRig r({R"({"bindings":{"contexts":{"world":{"sticks":{"rs":"off"},"inputs":{
        "r3":"host:inventory","lb":{"held":"select.browse","aim":"right"}}},
        "world.walk":{"inputs":{"lb":{"held":"select.browse","aim":"right"}}}}}})"});
    r.add(thing(1, 0, 60, 2, "Pot"));
    r.tick();
    r.tick();
    REQUIRE(bd::lookup(*r.ctx, FGP_BTN_RSTICK));
    r.click(FGP_BTN_RSTICK);
    CHECK(bd::queued_commands(*r.ctx) == 1); /* idle right stick: R3 works */
    /* LB held (browse) */
    r.down(FGP_BTN_LSHOULDER);
    r.tick();
    CHECK(r.top() == "world.select");
    r.click(FGP_BTN_RSTICK);
    CHECK(bd::queued_commands(*r.ctx) == 1);
    r.up(FGP_BTN_LSHOULDER);
    r.tick();
    /* LT held (camera look) */
    r.pad.axes[FGP_AXIS_LT] = 1.0f;
    r.run(50);
    CHECK(r.top() == "world.look");
    r.click(FGP_BTN_RSTICK);
    CHECK(bd::queued_commands(*r.ctx) == 1);
    r.pad.axes[FGP_AXIS_LT] = 0;
    r.run(50);
    /* hold RB: the action wheel opens (the right stick steers it) */
    r.down(FGP_BTN_RSHOULDER);
    r.run(600);
    CHECK(r.top() == "radial.object");
    r.click(FGP_BTN_RSTICK);
    CHECK(bd::queued_commands(*r.ctx) == 1);
    r.up(FGP_BTN_RSHOULDER);
    r.run(50);
    r.click(FGP_BTN_EAST);
    r.run(50);
    /* idle again */
    r.click(FGP_BTN_RSTICK);
    CHECK(bd::queued_commands(*r.ctx) == 2);
}
