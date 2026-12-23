/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * choose-audit: the offline choosing-things audit (architecture §6.7, UX §8.4, task P01).
 *
 *   choose-audit [--set KEY=VALUE]... [--preset NAME] [--json] [--quiet] SCENE|DIR...
 *
 * Each scene dump (fgp-scene JSON from `snapshot scene`, data/schema/scene.schema.json; a DIR
 * is searched recursively for *.json) is loaded into a stand-in host and the real library runs
 * on it: every module, the real bindings, the world_focus module with its cycle and select
 * code, driven by synthesised pad input through fgp_feed_device. Tunables are the defaults plus
 * --preset and --set (enum values by name, booleans as true/false), so any ambient.*, cycle.*
 * or select.* change can be audited at once.
 *
 * Gates (any failure: exit 1):
 *   stepping   from the automatic focus, D-pad right and D-pad left each visit every candidate
 *              of the stepping set (cycle.empty_loot applied) exactly once per round
 *              (interactable; targets in combat scenes)
 *   pointing   on every browse page, the right stick swept through 360 degrees in 1 degree
 *              steps at full deflection highlights every candidate in scope; and for every
 *              candidate, pointing the bare right stick at its direction and letting it
 *              centre makes it the focus; a candidate pointing cannot reach (behind a nearer
 *              thing within select.tie_deg, or beyond select.radius_hexes) must be in the
 *              stepping set
 *   highlight  on every tick outside browsing exactly the focus is outlined and it is what an
 *              A press acts on; while browsing at most one thing is outlined; B while pointing
 *              changes nothing
 *   still      with no input for 60 s the focus never changes; with the right stick held still
 *              for 2 s the highlight never changes
 *   drawn      while browsing the draw list holds only the world focus module's label and hint
 *              line (counted on the draw list, not pixels)
 *   loot_stepping  exploration scenes only (T3.3): with the button bound to the held
 *              target.loot in world.walk held (default LB), D-pad right n times and, after a
 *              settle, D-pad left n times, n = |focus::step_set(Filter::Loot)|: every visited
 *              thing is_lootable, every lootable is visited exactly once per round, and
 *              modules.world_focus.step.count == n after each click; then, released, the next
 *              plain D-pad step counts the full stepping set (the frozen order was reset).
 *              Skipped with a note in combat scenes, without lootables or without the binding
 * Data (reported, no pass mark): slice widths, share of candidates beyond the first page,
 * direction error (true angle vs the middle of the assigned slice), steps to reach each
 * candidate from the automatic focus.
 *
 * Exit: 0 all gates pass, 1 a gate failed, 2 usage or input problem.
 */

#include "cJSON.h"
#include "context/context.h"
#include "core/ctx_internal.h"
#include "fallout_gamepad/fallout_gamepad.h"
#include "input/bindings.h"
#include "overlay/hud.h"
#include "tuning/tunables.h"
#include "world/candidates.h"
#include "world/cycle.h"
#include "world/focus.h"
#include "world/geometry.h"
#include "world/select.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace w = fgp::world;

namespace {

constexpr uint64_t kTickUs = 16000;
constexpr int kStillTicks = 3750;      /* 60 s */
constexpr int kStillBrowseTicks = 125; /* 2 s */
constexpr uint64_t kCondCombat = 1, kCondTurn = 2;

/* ---- stand-in host over one scene ---- */

struct Scene {
    std::string path, profile;
    int w = 640, h = 480;
    int player_tile = -1, player_x = 0, player_y = 0;
    fgp_rect player_rect = {0, 0, 0, 0}; /* empty: the dump has none */
    bool combat = false;
    std::vector<fgp_object> objs;
};

struct Host {
    const Scene *sc = nullptr;
    std::map<fgp_handle, int32_t> style;
    std::vector<std::string> logs;
};

Host *H(void *u) {
    return static_cast<Host *>(u);
}

fgp_host make_host(Host *h) {
    fgp_host x;
    fgp_host_defaults(&x);
    x.user = h;
    x.get_state = [](void *u, fgp_host_state *s) {
        const Scene &sc = *H(u)->sc;
        s->screen_w = sc.w;
        s->screen_h = sc.h;
        s->player_tile = sc.player_tile;
        s->player_x = sc.player_x;
        s->player_y = sc.player_y;
        s->map_generation = 1;
        s->conditions = sc.combat ? (kCondCombat | kCondTurn) : 0;
        if (sc.combat)
            s->ap = s->ap_max = 10;
    };
    x.resolve_key = [](void *, const char *) -> int32_t { return 1; };
    x.resolve_action = [](void *, const char *) -> int32_t { return 1; };
    x.inject_key = [](void *, int32_t, int32_t) {};
    x.perform = [](void *, const fgp_command *) -> int { return 1; };
    x.log = [](void *u, int32_t level, const char *msg) {
        if (level >= FGP_LOG_WARN)
            H(u)->logs.push_back(msg);
    };
    x.enum_objects = [](void *u, uint32_t filter, fgp_object *out, int cap) -> int {
        const Scene &sc = *H(u)->sc;
        if (filter == FGP_Q_SELF) { /* the player alone, when the dump has its rect */
            if (sc.player_rect.w <= 0 || sc.player_rect.h <= 0)
                return 0;
            if (cap > 0) {
                std::memset(out, 0, sizeof *out);
                out->handle = 0xFFFFFFF0u;
                out->kind = FGP_OBJ_PLAYER;
                out->sprite_rect = sc.player_rect;
                out->tile = sc.player_tile;
            }
            return 1;
        }
        int n = 0;
        for (const fgp_object &o : sc.objs) {
            if (n < cap)
                out[n] = o;
            ++n;
        }
        return n;
    };
    x.query_object = [](void *u, fgp_handle hd, fgp_object *out) -> int {
        for (const fgp_object &o : H(u)->sc->objs)
            if (o.handle == hd) {
                *out = o;
                return 1;
            }
        return 0;
    };
    x.query_target = [](void *u, fgp_handle hd, fgp_target_info *out) -> int {
        for (const fgp_object &o : H(u)->sc->objs)
            if (o.handle == hd) {
                std::memset(out, 0, sizeof *out);
                std::snprintf(out->name, sizeof out->name, "%s", o.name);
                return 1;
            }
        return 0;
    };
    x.query_tile = [](void *u, int32_t tile, fgp_tile_info *out) -> int {
        const Scene &sc = *H(u)->sc;
        std::memset(out, 0, sizeof *out);
        if (tile != sc.player_tile)
            return 0;
        out->valid = out->walkable = out->in_scroll_bounds = 1;
        out->x = sc.player_x;
        out->y = sc.player_y;
        return 1;
    };
    x.set_object_highlight = [](void *u, fgp_handle hd, int32_t s) {
        if (s == FGP_HL_NONE)
            H(u)->style.erase(hd);
        else
            H(u)->style[hd] = s;
    };
    return x;
}

bool load_scene(const std::string &path, Scene *sc, std::string *err) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        *err = "cannot read";
        return false;
    }
    std::stringstream ss;
    ss << f.rdbuf();
    cJSON *j = cJSON_Parse(ss.str().c_str());
    if (!j) {
        *err = "not JSON";
        return false;
    }
    const cJSON *fmt = cJSON_GetObjectItem(j, "format");
    if (!cJSON_IsString(fmt) || std::strcmp(fmt->valuestring, "fgp-scene") != 0) {
        cJSON_Delete(j);
        *err = "not an fgp-scene dump";
        return false;
    }
    auto num = [](const cJSON *o, const char *k, int def) {
        const cJSON *v = o ? cJSON_GetObjectItem(o, k) : nullptr;
        return cJSON_IsNumber(v) ? v->valueint : def;
    };
    sc->path = path;
    const cJSON *pr = cJSON_GetObjectItem(j, "profile");
    sc->profile = cJSON_IsString(pr) ? pr->valuestring : "";
    const cJSON *scr = cJSON_GetObjectItem(j, "screen");
    sc->w = num(scr, "w", 640);
    sc->h = num(scr, "h", 480);
    const cJSON *pl = cJSON_GetObjectItem(j, "player");
    sc->player_tile = num(pl, "tile", -1);
    sc->player_x = num(pl, "x", 0);
    sc->player_y = num(pl, "y", 0);
    if (const cJSON *pr = pl ? cJSON_GetObjectItem(pl, "rect") : nullptr)
        sc->player_rect = {num(pr, "x", 0), num(pr, "y", 0), num(pr, "w", 0), num(pr, "h", 0)};
    sc->combat = cJSON_IsTrue(cJSON_GetObjectItem(j, "in_combat"));
    const cJSON *cands = cJSON_GetObjectItem(j, "candidates");
    const cJSON *c;
    cJSON_ArrayForEach(c, cands) {
        fgp_object o;
        std::memset(&o, 0, sizeof o);
        const cJSON *hd = cJSON_GetObjectItem(c, "handle");
        if (!cJSON_IsString(hd)) {
            cJSON_Delete(j);
            *err = "candidate without a handle";
            return false;
        }
        o.handle = std::strtoull(hd->valuestring, nullptr, 16);
        const cJSON *k = cJSON_GetObjectItem(c, "kind");
        o.kind = cJSON_IsString(k) ? w::kind_from_name(k->valuestring) : 0;
        const cJSON *nm = cJSON_GetObjectItem(c, "name");
        std::snprintf(o.name, sizeof o.name, "%s", cJSON_IsString(nm) ? nm->valuestring : "");
        const cJSON *hot = cJSON_GetObjectItem(c, "hot");
        o.hot_x = num(hot, "x", 0);
        o.hot_y = num(hot, "y", 0);
        const cJSON *rc = cJSON_GetObjectItem(c, "rect");
        o.sprite_rect = {num(rc, "x", 0), num(rc, "y", 0), num(rc, "w", 0), num(rc, "h", 0)};
        o.tile = num(c, "tile", -1);
        o.hex_distance = num(c, "hex_distance", 0);
        const cJSON *fl;
        cJSON_ArrayForEach(fl, cJSON_GetObjectItem(c, "flags")) {
            if (cJSON_IsString(fl))
                o.flags |= w::flag_from_name(fl->valuestring);
        }
        o.flags |= FGP_OF_ON_SCREEN;
        sc->objs.push_back(o);
    }
    cJSON_Delete(j);
    return true;
}

/* ---- audit of one scene ---- */

struct Override {
    std::string key, value;
};

struct Audit {
    Scene sc;
    Host host;
    fgp_ctx *ctx = nullptr;
    fgp_device_state pad{};
    uint64_t now = 0;
    bool browsing_seen = false;

    /* gate failures */
    std::vector<std::string> fail_step, fail_point, fail_hl, fail_still, fail_drawn, fail_loot;
    std::vector<std::string> notes;
    /* data */
    std::vector<double> widths, dir_err;
    std::map<fgp_handle, int> steps_to;
    int pages = 0, beyond_first = 0;
    int loot_candidates = -1; /* |step_set(Filter::Loot)|; -1: the gate was skipped */

    ~Audit() {
        if (ctx)
            fgp_destroy(ctx);
    }

    std::string name(fgp_handle h) const {
        for (const fgp_object &o : sc.objs)
            if (o.handle == h) {
                char buf[96];
                std::snprintf(buf, sizeof buf, "%s (0x%llx)", o.name, (unsigned long long)h);
                return buf;
            }
        char buf[32];
        std::snprintf(buf, sizeof buf, "0x%llx", (unsigned long long)h);
        return buf;
    }

    std::set<fgp_handle> outlined() const {
        std::set<fgp_handle> s;
        for (const auto &kv : host.style)
            if (kv.second == FGP_HL_FOCUS)
                s.insert(kv.first);
        return s;
    }

    void tick() {
        now += kTickUs;
        fgp_feed_device(ctx, 0, &pad);
        fgp_tick(ctx, now);
        fgp_safe_point(ctx, sc.combat ? FGP_PHASE_COMBAT_TURN : FGP_PHASE_WORLD);
        check_tick();
    }
    void run(int n) {
        for (int i = 0; i < n; ++i)
            tick();
    }
    void check_tick() {
        const w::focus::Info i = w::focus::info(*ctx);
        const std::set<fgp_handle> out = outlined();
        if (i.browsing) {
            browsing_seen = true;
            if (out.size() > 1)
                add(fail_hl, "browsing: more than one thing outlined");
            const fgp_draw_list *dl = fgp_get_draw_list(ctx);
            /* the focus label (world focus) and its "[A] <verb>" badge (hud) */
            const int mine = w::focus::drawn_cmds(*ctx) + fgp::overlay::hud::drawn_cmds(*ctx);
            const int items = w::focus::drawn_items(*ctx) + fgp::overlay::hud::drawn_items(*ctx);
            if (dl->cmd_count != mine || items > 2)
                add(fail_drawn, "browsing: the draw list holds " + std::to_string(dl->cmd_count) +
                                    " commands, " + std::to_string(mine) +
                                    " of them the focus label and hint (" + std::to_string(items) +
                                    " items)");
            return;
        }
        const fgp_handle target = w::focus::press_target(*ctx);
        const bool ok = i.handle == FGP_HANDLE_NONE
                            ? out.empty() && target == FGP_HANDLE_NONE
                            : out.size() == 1 && out.count(i.handle) && target == i.handle;
        if (!ok)
            add(fail_hl, "outline != focus != A target (focus " + name(i.handle) + ", A " +
                             name(target) + ", " + std::to_string(out.size()) + " outlined)");
    }
    static void add(std::vector<std::string> &v, const std::string &m) {
        if (std::find(v.begin(), v.end(), m) == v.end() && v.size() < 20)
            v.push_back(m);
    }
    void click(int b) {
        pad.buttons |= 1u << b;
        tick();
        pad.buttons &= ~(1u << b);
        tick();
    }
    void stick(double deg, float mag) {
        const double r = w::deg_to_rad(deg);
        pad.axes[FGP_AXIS_RX] = float(mag * std::sin(r));
        pad.axes[FGP_AXIS_RY] = float(-mag * std::cos(r));
    }
    void centre() { pad.axes[FGP_AXIS_RX] = pad.axes[FGP_AXIS_RY] = 0; }
    /* back to a clean automatic focus: B drops a chosen focus, the step order thaws */
    void settle() {
        centre();
        pad.buttons = 0;
        run(4);
        if (w::focus::info(*ctx).chosen)
            click(FGP_BTN_EAST);
        run(int(fgp::tunables::get(*ctx, "cycle.freeze_ms", 0) * 1000 / kTickUs) + 2);
    }
};

/* select.h "origin": the character, also off screen; the view centre only without one */
void scene_origin(const Audit &a, double *ox, double *oy) {
    *ox = a.sc.player_x;
    *oy = a.sc.player_y;
    if (a.sc.player_tile < 0) {
        *ox = a.sc.w / 2.0;
        *oy = a.sc.h / 2.0;
    } else {
        w::sel::sprite_origin(a.sc.player_rect, ox, oy);
    }
}

/* The sets the gates expect: `point` every candidate (pointing), `step` the stepping set
   (cycle.empty_loot applied with the same cyc::step_filter the module uses). */
struct Expected {
    std::vector<fgp_handle> point, step;
};

Expected expected_set(Audit &a) {
    std::vector<fgp_object> all = w::build_all(a.sc.objs.data(), int(a.sc.objs.size()));
    std::vector<fgp_object> set =
        w::select(all, a.sc.combat ? w::Set::Targets : w::Set::Interactable);
    Expected e;
    for (const fgp_object &o : set)
        e.point.push_back(o.handle);
    std::vector<int> groups = a.sc.combat ? w::cyc::target_groups(set) : std::vector<int>();
    double ox = 0, oy = 0;
    scene_origin(a, &ox, &oy);
    w::cyc::step_filter(&set, &groups, w::cyc::params(*a.ctx).empty_loot, w::cyc::Filter::All,
                        w::sel::unpointable(set, ox, oy, w::sel::params(*a.ctx)));
    for (const fgp_object &o : set)
        e.step.push_back(o.handle);
    return e;
}

bool apply_overrides(fgp_ctx *ctx, const std::string &preset, const std::vector<Override> &ovs,
                     std::string *err) {
    if (!preset.empty() && fgp_preset_apply(ctx, preset.c_str()) != FGP_OK) {
        *err = "unknown preset '" + preset + "'";
        return false;
    }
    for (const Override &o : ovs) {
        const int idx = fgp::tunables::find(*ctx, o.key.c_str());
        const fgp::tunables::Def *d = idx >= 0 ? fgp::tunables::def(*ctx, idx) : nullptr;
        if (!d) {
            *err = "unknown tunable '" + o.key + "'";
            return false;
        }
        double v = 0;
        if (d->type == fgp::tunables::Type::Enum) {
            auto it = std::find(d->values.begin(), d->values.end(), o.value);
            if (it == d->values.end()) {
                *err = o.key + ": '" + o.value + "' is not one of its values";
                return false;
            }
            v = double(it - d->values.begin());
        } else if (o.value == "true" || o.value == "on") {
            v = 1;
        } else if (o.value == "false" || o.value == "off") {
            v = 0;
        } else {
            char *end = nullptr;
            v = std::strtod(o.value.c_str(), &end);
            if (!end || *end) {
                *err = o.key + ": '" + o.value + "' is not a number";
                return false;
            }
        }
        if (fgp::tunables::set(*ctx, idx, v) != FGP_OK) {
            *err = "cannot set " + o.key;
            return false;
        }
    }
    return true;
}

void audit_stepping(Audit &a, const std::vector<fgp_handle> &want) {
    const size_t n = want.size();
    for (int dir : {1, -1}) {
        a.settle();
        const fgp_handle start = w::focus::info(*a.ctx).handle;
        std::vector<fgp_handle> seen;
        for (size_t i = 0; i < n; ++i) {
            a.click(dir > 0 ? FGP_BTN_DPAD_RIGHT : FGP_BTN_DPAD_LEFT);
            seen.push_back(w::focus::info(*a.ctx).handle);
        }
        std::multiset<fgp_handle> ms(seen.begin(), seen.end());
        for (fgp_handle h : want)
            if (ms.count(h) != 1)
                Audit::add(a.fail_step, std::string(dir > 0 ? "right" : "left") + ": " + a.name(h) +
                                            " visited " + std::to_string(ms.count(h)) +
                                            " times in one round");
        if (seen.size() != n)
            Audit::add(a.fail_step, "round length differs");
        /* data: steps from the automatic focus */
        for (size_t i = 0; i < seen.size(); ++i) {
            const int steps = seen[i] == start ? 0 : int(i) + 1;
            auto it = a.steps_to.find(seen[i]);
            if (it == a.steps_to.end() || steps < it->second)
                a.steps_to[seen[i]] = steps;
        }
        if (start != FGP_HANDLE_NONE)
            a.steps_to[start] = 0;
    }
}

/* modules.world_focus.step (the dump the live harness reads) */
void step_dump(Audit &a, int *count, std::string *filter) {
    *count = -1;
    filter->clear();
    char *json = nullptr;
    if (fgp_debug_state_json(a.ctx, &json) != FGP_OK || !json)
        return;
    cJSON *root = cJSON_Parse(json);
    fgp_free(json);
    const cJSON *m = cJSON_GetObjectItem(root, "modules");
    const cJSON *wf = m ? cJSON_GetObjectItem(m, "world_focus") : nullptr;
    const cJSON *st = wf ? cJSON_GetObjectItem(wf, "step") : nullptr;
    const cJSON *c = st ? cJSON_GetObjectItem(st, "count") : nullptr;
    const cJSON *f = st ? cJSON_GetObjectItem(st, "filter") : nullptr;
    if (cJSON_IsNumber(c))
        *count = c->valueint;
    if (cJSON_IsString(f))
        *filter = f->valuestring;
    cJSON_Delete(root);
}

void audit_loot(Audit &a, size_t full_step) {
    if (a.sc.combat) {
        a.notes.push_back("loot_stepping: skipped (combat scene; the loot modifier is exploration "
                          "only)");
        return;
    }
    const int lb = fgp::bindings::physical_button_for_held(*a.ctx, "world.walk", "target.loot");
    if (lb < 0) {
        a.notes.push_back("loot_stepping: skipped (no input holds target.loot in world.walk)");
        return;
    }
    a.settle();
    const std::vector<fgp_handle> want = w::focus::step_set(*a.ctx, w::cyc::Filter::Loot);
    const size_t n = want.size();
    a.loot_candidates = int(n);
    if (n == 0) {
        a.notes.push_back("loot_stepping: skipped (nothing to loot in the scene)");
        return;
    }
    std::map<fgp_handle, const fgp_object *> objs;
    for (const fgp_object &o : a.sc.objs)
        objs[o.handle] = &o;
    for (int dir : {1, -1}) {
        a.settle();
        a.pad.buttons |= 1u << lb;
        a.run(2);
        if (fgp::context::id_of(*a.ctx, fgp::context::top(*a.ctx)) != std::string("world.loot"))
            Audit::add(a.fail_loot, "holding the loot modifier did not push world.loot");
        const char *side = dir > 0 ? "right" : "left";
        std::vector<fgp_handle> seen;
        for (size_t i = 0; i < n; ++i) {
            a.click(dir > 0 ? FGP_BTN_DPAD_RIGHT : FGP_BTN_DPAD_LEFT);
            const fgp_handle h = w::focus::info(*a.ctx).handle;
            seen.push_back(h);
            auto it = objs.find(h);
            if (it == objs.end() || !w::is_lootable(*it->second))
                Audit::add(a.fail_loot,
                           std::string(side) + ": stepped to " + a.name(h) + ", not a lootable");
            int count = 0;
            std::string filter;
            step_dump(a, &count, &filter);
            if (count != int(n) || filter != "loot")
                Audit::add(a.fail_loot, std::string(side) + ": step.count " +
                                            std::to_string(count) + " (filter " + filter +
                                            "), want " + std::to_string(n) + " (loot)");
        }
        std::multiset<fgp_handle> ms(seen.begin(), seen.end());
        for (fgp_handle h : want)
            if (ms.count(h) != 1)
                Audit::add(a.fail_loot, std::string(side) + ": " + a.name(h) + " visited " +
                                            std::to_string(ms.count(h)) + " times in one round");
        /* released: the next plain step is a fresh round over the full stepping set */
        a.pad.buttons &= ~(1u << lb);
        a.run(2);
        a.click(dir > 0 ? FGP_BTN_DPAD_RIGHT : FGP_BTN_DPAD_LEFT);
        int count = 0;
        std::string filter;
        step_dump(a, &count, &filter);
        if (count != int(full_step) || filter != "all")
            Audit::add(a.fail_loot, std::string(side) + ": after the release step.count " +
                                        std::to_string(count) + " (filter " + filter + "), want " +
                                        std::to_string(full_step) + " (all)");
    }
}

void audit_pointing(Audit &a, const std::vector<fgp_handle> &want,
                    const std::vector<fgp_handle> &step) {
    const w::sel::Params p = w::sel::params(*a.ctx);
    a.settle();
    /* the pages as the module will build them (same code, same origin) */
    std::vector<fgp_object> set;
    {
        std::vector<fgp_object> all = w::build_all(a.sc.objs.data(), int(a.sc.objs.size()));
        set = w::select(all, a.sc.combat ? w::Set::Targets : w::Set::Interactable);
    }
    const std::vector<fgp_object> scope = w::sel::scope(set, p.radius_hexes);
    double ox = 0, oy = 0;
    scene_origin(a, &ox, &oy);
    const std::vector<w::sel::Page> pages = w::sel::paginate(scope, ox, oy, p);
    a.pages = int(pages.size());
    a.beyond_first = pages.empty() ? 0 : int(scope.size() - pages[0].size());
    for (const w::sel::Page &pg : pages)
        for (const w::sel::Slot &s : pg) {
            a.widths.push_back(s.width);
            a.dir_err.push_back(w::ang_dist(s.true_deg, w::wrap_deg(s.lo + s.width / 2)));
        }

    /* after a jump of the stick the smoothed angle needs a few time constants to arrive */
    const int settle_ticks = std::max(8, int(5 * p.smooth_ms * 1000 / kTickUs) + 1);

    /* sweep */
    std::set<fgp_handle> reached;
    for (size_t pi = 0; pi < pages.size(); ++pi) {
        a.settle();
        const fgp_handle f0 = w::focus::info(*a.ctx).handle;
        a.stick(0, 1.0f); /* a bare push of the right stick starts the browse */
        a.run(2);
        for (size_t k = 0; k < pi; ++k)
            a.click(FGP_BTN_DPAD_RIGHT);
        for (int d = 0; d < 360; ++d) {
            a.stick(d, 1.0f);
            a.tick();
            const fgp_handle s = w::focus::info(*a.ctx).browse_highlight;
            if (s != FGP_HANDLE_NONE)
                reached.insert(s);
        }
        /* still: stick held at one direction for 2 s, the highlight must not change */
        if (!pages[pi].empty()) {
            a.stick(pages[pi][0].deg, 1.0f);
            a.run(settle_ticks);
            const fgp_handle h = w::focus::info(*a.ctx).shown;
            for (int i = 0; i < kStillBrowseTicks; ++i) {
                a.tick();
                if (w::focus::info(*a.ctx).shown != h) {
                    Audit::add(a.fail_still, "browse highlight changed with the stick still");
                    break;
                }
            }
        }
        /* B while pointing, then centring: nothing changes */
        a.click(FGP_BTN_EAST);
        a.centre();
        a.run(int(p.latch_ms * 1000 / kTickUs) + 3);
        if (w::focus::info(*a.ctx).handle != f0)
            Audit::add(a.fail_hl, "B while pointing changed the focus");
    }
    std::set<fgp_handle> shadowed; /* behind a nearer thing within select.tie_deg: D-pad only */
    for (const w::sel::Page &pg : pages)
        for (const w::sel::Slot &s : pg)
            if (s.shadowed)
                shadowed.insert(s.handle);
    for (fgp_handle h : want) {
        bool in_scope = false;
        for (const fgp_object &o : scope)
            in_scope |= o.handle == h;
        if (in_scope && !reached.count(h) && !shadowed.count(h))
            Audit::add(a.fail_point, "sweep never highlights " + a.name(h));
        /* a shadowed or out-of-scope thing is the D-pad's: it must then be in the stepping set
           (cycle.empty_loot skip could leave it reachable by neither) */
        if ((!in_scope || shadowed.count(h)) &&
            std::find(step.begin(), step.end(), h) == step.end())
            Audit::add(a.fail_point, a.name(h) +
                                         " is reached neither by pointing (behind a nearer thing "
                                         "or out of reach) nor by stepping");
    }
    /* engage / release: point at each candidate's direction, let the stick centre */
    for (size_t pi = 0; pi < pages.size(); ++pi)
        for (const w::sel::Slot &s : pages[pi]) {
            if (s.shadowed)
                continue; /* pointing at its bearing highlights the nearer thing, by the rule */
            a.settle();
            a.stick(s.deg, 1.0f);
            a.run(2);
            for (size_t k = 0; k < pi; ++k)
                a.click(FGP_BTN_DPAD_RIGHT);
            a.run(settle_ticks);
            a.centre();
            a.run(2);
            const w::focus::Info i = w::focus::info(*a.ctx);
            if (i.handle != s.handle)
                Audit::add(a.fail_point,
                           "point at " + a.name(s.handle) + " + centre chose " + a.name(i.handle));
        }
}

void audit_still(Audit &a) {
    a.settle();
    const fgp_handle f = w::focus::info(*a.ctx).handle;
    const size_t hl = a.host.style.size();
    for (int i = 0; i < kStillTicks; ++i) {
        a.tick();
        if (w::focus::info(*a.ctx).handle != f) {
            Audit::add(a.fail_still, "the focus changed with no input");
            break;
        }
    }
    if (a.host.style.size() != hl)
        Audit::add(a.fail_still, "outlines changed with no input");
}

double median(std::vector<double> v) {
    if (v.empty())
        return 0;
    std::sort(v.begin(), v.end());
    return v[v.size() / 2];
}

cJSON *gate(const std::vector<std::string> &fails) {
    cJSON *g = cJSON_CreateObject();
    cJSON_AddBoolToObject(g, "pass", fails.empty());
    cJSON *arr = cJSON_AddArrayToObject(g, "failures");
    for (const std::string &f : fails)
        cJSON_AddItemToArray(arr, cJSON_CreateString(f.c_str()));
    return g;
}

/* returns 0 pass, 1 gate failure, 2 problem */
int audit_one(const std::string &path, const std::string &preset, const std::vector<Override> &ovs,
              cJSON *report, bool quiet) {
    Audit a;
    std::string err;
    if (!load_scene(path, &a.sc, &err)) {
        std::fprintf(stderr, "choose-audit: %s: %s\n", path.c_str(), err.c_str());
        return 2;
    }
    a.host.sc = &a.sc;
    fgp_host h = make_host(&a.host);
    fgp_init init;
    fgp_init_defaults(&init);
    init.profile = a.sc.profile.c_str();
    a.ctx = fgp_create(&h, &init);
    if (!a.ctx) {
        std::fprintf(stderr, "choose-audit: fgp_create: %s\n", fgp_last_error(nullptr));
        return 2;
    }
    fgp_register_condition(a.ctx, "combat", kCondCombat);
    fgp_register_condition(a.ctx, "player_turn", kCondTurn);
    a.pad.struct_size = sizeof a.pad;
    a.pad.connected = 1;
    a.tick(); /* first tick: configuration done */
    if (!apply_overrides(a.ctx, preset, ovs, &err)) {
        std::fprintf(stderr, "choose-audit: %s\n", err.c_str());
        return 2;
    }
    a.run(10);
    const Expected ex = expected_set(a);
    const std::vector<fgp_handle> &want = ex.point;
    const fgp_handle auto_focus = w::focus::info(*a.ctx).handle;

    audit_still(a);
    audit_stepping(a, ex.step);
    audit_pointing(a, want, ex.step);
    audit_loot(a, ex.step.size());
    if (!want.empty() && !a.browsing_seen)
        Audit::add(a.fail_drawn, "browsing never started");

    std::vector<double> steps;
    for (fgp_handle hd : ex.step) {
        auto it = a.steps_to.find(hd);
        steps.push_back(it == a.steps_to.end() ? -1 : it->second);
    }
    const bool pass = a.fail_step.empty() && a.fail_point.empty() && a.fail_hl.empty() &&
                      a.fail_still.empty() && a.fail_drawn.empty() && a.fail_loot.empty();

    cJSON *r = cJSON_CreateObject();
    cJSON_AddStringToObject(r, "scene", path.c_str());
    cJSON_AddStringToObject(r, "profile", a.sc.profile.c_str());
    cJSON_AddBoolToObject(r, "pass", pass);
    cJSON_AddStringToObject(r, "set", a.sc.combat ? "targets" : "interactable");
    cJSON_AddNumberToObject(r, "candidates", double(want.size()));
    cJSON_AddNumberToObject(r, "stepping_candidates", double(ex.step.size()));
    cJSON_AddStringToObject(r, "empty_loot",
                            w::cyc::empty_loot_name(w::cyc::params(*a.ctx).empty_loot));
    cJSON_AddStringToObject(r, "automatic_focus", a.name(auto_focus).c_str());
    cJSON *g = cJSON_AddObjectToObject(r, "gates");
    cJSON_AddItemToObject(g, "stepping", gate(a.fail_step));
    cJSON_AddItemToObject(g, "pointing", gate(a.fail_point));
    cJSON_AddItemToObject(g, "highlight", gate(a.fail_hl));
    cJSON_AddItemToObject(g, "still", gate(a.fail_still));
    cJSON_AddItemToObject(g, "drawn", gate(a.fail_drawn));
    cJSON_AddItemToObject(g, "loot_stepping", gate(a.fail_loot));
    cJSON *nj = cJSON_AddArrayToObject(r, "notes");
    for (const std::string &n : a.notes)
        cJSON_AddItemToArray(nj, cJSON_CreateString(n.c_str()));
    cJSON *d = cJSON_AddObjectToObject(r, "data");
    cJSON_AddNumberToObject(d, "pages", a.pages);
    cJSON_AddNumberToObject(d, "loot_candidates", a.loot_candidates);
    cJSON_AddNumberToObject(d, "share_beyond_first_page",
                            want.empty() ? 0 : double(a.beyond_first) / double(want.size()));
    cJSON_AddNumberToObject(d, "slice_width_min_deg",
                            a.widths.empty() ? 0
                                             : *std::min_element(a.widths.begin(), a.widths.end()));
    cJSON_AddNumberToObject(d, "slice_width_median_deg", median(a.widths));
    cJSON_AddNumberToObject(
        d, "direction_error_max_deg",
        a.dir_err.empty() ? 0 : *std::max_element(a.dir_err.begin(), a.dir_err.end()));
    cJSON_AddNumberToObject(d, "direction_error_median_deg", median(a.dir_err));
    cJSON_AddNumberToObject(d, "steps_max",
                            steps.empty() ? 0 : *std::max_element(steps.begin(), steps.end()));
    cJSON_AddNumberToObject(d, "steps_median", median(steps));
    cJSON_AddItemToArray(report, r);

    if (!quiet) {
        std::printf("%s %s: %zu candidates, %d page(s), automatic focus %s\n",
                    pass ? "PASS" : "FAIL", path.c_str(), want.size(), a.pages,
                    a.name(auto_focus).c_str());
        const struct {
            const char *n;
            const std::vector<std::string> *f;
        } gs[] = {{"stepping", &a.fail_step}, {"pointing", &a.fail_point},
                  {"highlight", &a.fail_hl},  {"still", &a.fail_still},
                  {"drawn", &a.fail_drawn},   {"loot", &a.fail_loot}};
        for (const auto &x : gs) {
            std::printf("  %-9s %s\n", x.n, x.f->empty() ? "pass" : "FAIL");
            for (const std::string &m : *x.f)
                std::printf("            - %s\n", m.c_str());
        }
        for (const std::string &m : a.notes)
            std::printf("  note      %s\n", m.c_str());
        std::printf("  data      slice min %.1f / median %.1f deg, direction error max %.1f / "
                    "median %.1f deg, steps max %.0f / median %.0f, beyond page 1: %d\n",
                    a.widths.empty() ? 0 : *std::min_element(a.widths.begin(), a.widths.end()),
                    median(a.widths),
                    a.dir_err.empty() ? 0 : *std::max_element(a.dir_err.begin(), a.dir_err.end()),
                    median(a.dir_err),
                    steps.empty() ? 0 : *std::max_element(steps.begin(), steps.end()),
                    median(steps), a.beyond_first);
    }
    return pass ? 0 : 1;
}

int usage() {
    std::fprintf(stderr, "usage: choose-audit [--set KEY=VALUE]... [--preset NAME] [--json] "
                         "[--quiet] SCENE|DIR...\n");
    return 2;
}

} // namespace

int main(int argc, char **argv) {
    std::vector<Override> ovs;
    std::string preset;
    bool json = false, quiet = false;
    std::vector<std::string> files;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--set" && i + 1 < argc) {
            const std::string kv = argv[++i];
            const size_t eq = kv.find('=');
            if (eq == std::string::npos)
                return usage();
            ovs.push_back({kv.substr(0, eq), kv.substr(eq + 1)});
        } else if (a == "--preset" && i + 1 < argc) {
            preset = argv[++i];
        } else if (a == "--json") {
            json = true;
        } else if (a == "--quiet") {
            quiet = true;
        } else if (a == "-h" || a == "--help") {
            return usage();
        } else if (!a.empty() && a[0] == '-') {
            return usage();
        } else {
            std::error_code ec;
            if (fs::is_directory(a, ec)) {
                std::vector<std::string> found;
                for (const auto &e : fs::recursive_directory_iterator(a, ec))
                    if (e.is_regular_file() && e.path().extension() == ".json")
                        found.push_back(e.path().string());
                std::sort(found.begin(), found.end());
                files.insert(files.end(), found.begin(), found.end());
            } else {
                files.push_back(a);
            }
        }
    }
    if (files.empty())
        return usage();
    cJSON *report = cJSON_CreateArray();
    int worst = 0;
    for (const std::string &f : files)
        worst = std::max(worst, audit_one(f, preset, ovs, report, quiet || json));
    if (json) {
        char *t = cJSON_Print(report);
        std::printf("%s\n", t);
        cJSON_free(t);
    }
    cJSON_Delete(report);
    if (!quiet && !json)
        std::printf("choose-audit: %zu scene(s), %s\n", files.size(),
                    worst == 0   ? "all gates pass"
                    : worst == 1 ? "GATE FAILURES"
                                 : "errors");
    return worst;
}
