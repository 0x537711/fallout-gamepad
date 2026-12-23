/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* The choose drill. See drill.h. */

#include "harness/drill.h"

#include "cJSON.h"
#include "device/script.h"
#include "overlay/drawlist.h"
#include "tuning/report.h"
#include "tuning/tunables.h"
#include "world/act.h"
#include "world/candidates.h"
#include "world/focus.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <new>
#include <utility>
#include <vector>

namespace fgp {
namespace harness {
namespace drill {

namespace w = world;

namespace {

/* Drawing (harness pacing and looks, not control feel). */
constexpr int kArrowLen = 26;
constexpr int kArrowHead = 9;
constexpr int kArrowGap = 6;
constexpr int kHeaderX = 8;
constexpr int kHeaderY = 8;
constexpr int kTopMargin = 14;
constexpr int kBotGapPolls = 8;        /* polls between the bot's presses */
constexpr int kBotPressesPerThing = 3; /* give up after this many D-pad presses per candidate */
constexpr uint32_t kArrowRgba = 0xFF4040FFu;
constexpr uint32_t kRimRgba = 0x000000FFu;
constexpr uint32_t kHeaderRgba = 0xFFD97AFFu;
constexpr const char *kMethods[] = {"auto", "step", "browse", "wheel", "none"};

enum class Kind { Current, Default, Preset, Pairs };

struct Set {
    std::string label;
    Kind kind = Kind::Current;
    std::vector<std::pair<int, double>> pairs;
    std::vector<std::pair<std::string, double>> in_force; /* session overrides after applying */
};

struct Row {
    int set = 0, block = 0, trial = 0; /* trial: 1-based within the set */
    std::string target, handle;
    int hex = 0;
    std::string method;
    double ms = 0;
    int inputs = 0, browses = 0, highlight_changes = 0, retargets = 0;
    std::vector<std::string> wrong;
    bool start_on_target = false;
};

struct Drill {
    DrillArgs args;
    enum class Phase { Idle, Running, Done } phase = Phase::Idle;
    std::string status = "idle", fail, profile;
    uint64_t seed = 0, rng = 0;
    std::vector<Set> sets;
    std::vector<std::pair<int, int>> plan; /* per trial: set, block */
    size_t next = 0;                       /* plan index of the current trial */
    int applied = -1;
    std::vector<int> per_set_done;

    /* what to restore */
    std::string saved_preset;
    std::vector<std::pair<int, double>> saved;
    uint32_t saved_flags = 0;

    /* the trial */
    bool arrow = false;
    uint64_t gap_until = 0, last_us = 0, trial_us = 0, no_cand_us = 0;
    fgp_handle target = FGP_HANDLE_NONE;
    std::string target_name;
    int target_hex = 0;
    fgp_handle last_target = FGP_HANDLE_NONE, last_shown = FGP_HANDLE_NONE;
    uint64_t press_seen = 0;
    uint32_t prev_buttons = 0;
    bool prev_browsing = false, combat = false;
    Row row;
    std::vector<Row> rows;
    int bot_wait = 0, bot_presses = 0;
    fgp_object arrow_obj{};
};

Drill *st(Ctx &ctx) {
    return module_state<Drill>(ctx, fgp_module_drill);
}

bool on_map(const Ctx &ctx) {
    return ctx.host_state.player_tile >= 0 && ctx.host_state.screen_tag == nullptr;
}

uint64_t next_rand(Drill &d) {
    d.rng ^= d.rng >> 12;
    d.rng ^= d.rng << 25;
    d.rng ^= d.rng >> 27;
    return d.rng * 0x2545F4914F6CDD1Dull;
}

double median(std::vector<double> v) {
    if (v.empty())
        return 0;
    std::sort(v.begin(), v.end());
    return v.size() % 2 ? v[v.size() / 2] : (v[v.size() / 2 - 1] + v[v.size() / 2]) / 2;
}

double mean(const std::vector<double> &v) {
    double s = 0;
    for (double x : v)
        s += x;
    return v.empty() ? 0 : s / double(v.size());
}

std::string hex_text(fgp_handle h) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%llx", static_cast<unsigned long long>(h));
    return b;
}

const char *method_of(w::focus::Source s) {
    switch (s) {
    case w::focus::Source::Auto:
        return "auto";
    case w::focus::Source::Step:
        return "step";
    case w::focus::Source::Browse:
        return "browse";
    case w::focus::Source::Wheel:
        return "wheel";
    default:
        return "none";
    }
}

/* ---- tunable value sets --------------------------------------------------------------------- */

void snapshot(Ctx &ctx, Drill &d) {
    d.saved.clear();
    d.saved_preset = tunables::active_preset(ctx);
    for (int i = 0; i < tunables::count(ctx); ++i)
        if (tunables::source(ctx, i) == "session")
            d.saved.push_back({i, tunables::value(ctx, i)});
}

void restore(Ctx &ctx, Drill &d) {
    tunables::clear_overrides(ctx);
    if (!d.saved_preset.empty())
        tunables::apply_preset(ctx, d.saved_preset.c_str());
    for (const auto &p : d.saved)
        tunables::set(ctx, p.first, p.second);
}

void apply_set(Ctx &ctx, Drill &d, int idx) {
    Set &s = d.sets[size_t(idx)];
    if (s.kind == Kind::Current) {
        restore(ctx, d);
    } else {
        tunables::clear_overrides(ctx);
        if (s.kind == Kind::Preset)
            tunables::apply_preset(ctx, s.label.c_str());
        for (const auto &p : s.pairs)
            tunables::set(ctx, p.first, p.second);
    }
    d.applied = idx;
    s.in_force.clear();
    for (int i = 0; i < tunables::count(ctx); ++i)
        if (tunables::source(ctx, i) == "session")
            s.in_force.push_back({tunables::def(ctx, i)->key, tunables::value(ctx, i)});
}

bool parse_sets(Ctx &ctx, Drill &d, std::string *err) {
    std::vector<std::string> specs = d.args.sets;
    if (specs.empty())
        specs.push_back("current");
    for (const std::string &spec : specs) {
        Set s;
        s.label = spec;
        if (spec == "current") {
            s.kind = Kind::Current;
        } else if (spec == "default") {
            s.kind = Kind::Default;
        } else if (spec.find('=') == std::string::npos) {
            s.kind = Kind::Preset;
        } else {
            s.kind = Kind::Pairs;
            size_t from = 0;
            while (from <= spec.size()) {
                size_t semi = spec.find(';', from);
                if (semi == std::string::npos)
                    semi = spec.size();
                const std::string item = spec.substr(from, semi - from);
                from = semi + 1;
                const size_t eq = item.find('=');
                char *end = nullptr;
                const double v =
                    eq == std::string::npos ? 0 : std::strtod(item.c_str() + eq + 1, &end);
                const int idx =
                    eq == std::string::npos ? -1 : tunables::find(ctx, item.substr(0, eq).c_str());
                if (eq == std::string::npos || idx < 0 || !end || end == item.c_str() + eq + 1 ||
                    *end) {
                    *err = "value set '" + spec + "': '" + item +
                           "' is not KEY=NUMBER of a known tunable";
                    return false;
                }
                s.pairs.push_back({idx, v});
            }
        }
        d.sets.push_back(s);
    }
    /* try each one now, so an unknown preset fails the start, not the middle of a trial */
    for (size_t i = 0; i < d.sets.size(); ++i) {
        if (d.sets[i].kind == Kind::Preset) {
            tunables::clear_overrides(ctx);
            const int rc = tunables::apply_preset(ctx, d.sets[i].label.c_str());
            if (rc != FGP_OK) {
                restore(ctx, d);
                *err = "value set '" + d.sets[i].label + "': no such preset";
                return false;
            }
        }
    }
    restore(ctx, d);
    return true;
}

/* ---- trial flow ------------------------------------------------------------------------------ */

void intercept(Ctx &ctx, bool on) {
    w::act::set_intercept(ctx, on);
    if (ctx.host.intercept_actions)
        ctx.host.intercept_actions(ctx.host.user, on ? 1 : 0);
}

void finish(Ctx &ctx, Drill &d, const char *status) {
    if (d.phase != Drill::Phase::Running)
        return;
    d.phase = Drill::Phase::Done;
    d.status = status;
    d.arrow = false;
    intercept(ctx, false);
    restore(ctx, d);
    ctx.init_flags = d.saved_flags | (ctx.init_flags & ~FGP_IF_DISABLE_REAL_DEVICES);
    logf(ctx, FGP_LOG_INFO, "drill choose %s: %s, %zu trial(s)", d.args.scene.c_str(), status,
         d.rows.size());
}

void begin_trial(Ctx &ctx, Drill &d) {
    const std::pair<int, int> p = d.plan[d.next];
    if (p.first != d.applied)
        apply_set(ctx, d, p.first);
    d.combat = ctx.host_state.ap >= 0;
    std::vector<fgp_object> c =
        w::candidates(ctx, d.combat ? w::Set::Targets : w::Set::Interactable);
    if (c.size() > 1)
        c.erase(std::remove_if(c.begin(), c.end(),
                               [&](const fgp_object &o) { return o.handle == d.last_target; }),
                c.end());
    if (c.empty())
        return; /* wait for something to choose */
    const fgp_object &o = c[size_t(next_rand(d) % c.size())];
    d.target = o.handle;
    d.target_name = o.name;
    d.target_hex = o.hex_distance;
    d.arrow_obj = o;
    d.arrow = true;
    d.no_cand_us = 0;
    d.trial_us = 0;
    d.press_seen = w::act::last_press(ctx).count;
    const w::focus::Info fi = w::focus::info(ctx);
    d.last_shown = fi.shown;
    int retargets = d.row.retargets;
    d.row = Row();
    d.row.retargets = retargets;
    d.row.set = p.first;
    d.row.block = p.second;
    d.row.trial = d.per_set_done[size_t(p.first)] + 1;
    d.row.target = d.target_name;
    d.row.handle = hex_text(d.target);
    d.row.hex = d.target_hex;
    d.row.start_on_target = fi.handle == d.target && !fi.browsing;
    d.bot_wait = d.bot_presses = 0;
}

void end_trial(Ctx &ctx, Drill &d, const char *method) {
    Row r = d.row;
    r.method = method;
    r.ms = double(d.trial_us) / 1000.0;
    d.rows.push_back(r);
    ++d.per_set_done[size_t(r.set)];
    report::add(ctx, "drill", "choose_trials", 1);
    report::add(ctx, "drill", "choose_ms", r.ms);
    report::add(ctx, "drill", "choose_inputs", r.inputs);
    report::add(ctx, "drill", "choose_wrong_a", double(r.wrong.size()));
    d.last_target = d.target;
    d.target = FGP_HANDLE_NONE;
    d.arrow = false;
    d.row = Row();
    ++d.next;
    d.gap_until = ctx.now_us + kGapUs;
    w::focus::resume_auto(ctx); /* every trial starts from the automatic focus */
    if (d.next >= d.plan.size())
        finish(ctx, d, "complete");
}

void draw(Ctx &ctx, Drill &d) {
    overlay::OverlayState *ov = overlay::state(ctx);
    if (!ov || !on_map(ctx))
        return;
    overlay::DrawList &dl = ov->list;
    char buf[200];
    const std::pair<int, int> p = d.plan[std::min(d.next, d.plan.size() - 1)];
    std::snprintf(buf, sizeof buf, "DRILL choose %s  trial %d/%d  set %s  (A does nothing)",
                  d.args.scene.c_str(), d.per_set_done[size_t(p.first)] + 1, d.args.trials,
                  d.sets[size_t(p.first)].label.c_str());
    dl.text(FGP_SPACE_LOGICAL, kHeaderX + 1, kHeaderY + 1, buf, kRimRgba);
    dl.text(FGP_SPACE_LOGICAL, kHeaderX, kHeaderY, buf, kHeaderRgba);
    if (!d.arrow || (d.trial_us / kFlashHalfUs) % 2 != 0)
        return;
    const fgp_object &o = d.arrow_obj;
    fgp_rect sr = o.sprite_rect;
    if (sr.w <= 0 || sr.h <= 0)
        sr = {o.hot_x - 8, o.hot_y - 20, 16, 24};
    const int cx = sr.x + sr.w / 2;
    const bool below = sr.y - kArrowGap - kArrowLen < kTopMargin;
    /* above the thing pointing down; under it pointing up when there is no room above */
    const int tip = below ? sr.y + sr.h + kArrowGap : sr.y - kArrowGap;
    const int back = below ? tip + kArrowLen : tip - kArrowLen;
    const int hy = below ? tip + kArrowHead : tip - kArrowHead;
    const fgp_point head[3] = {{cx - kArrowHead, hy}, {cx, tip}, {cx + kArrowHead, hy}};
    dl.line(FGP_SPACE_LOGICAL, cx, back, cx, tip, kRimRgba, 5);
    dl.polyline(FGP_SPACE_LOGICAL, head, 3, kRimRgba, 5);
    dl.line(FGP_SPACE_LOGICAL, cx, back, cx, tip, kArrowRgba, 3);
    dl.polyline(FGP_SPACE_LOGICAL, head, 3, kArrowRgba, 3);
}

uint32_t pad_buttons(const Ctx &ctx) {
    uint32_t b = 0;
    for (int i = 0; i < FGP_MAX_DEVICE_SLOTS; ++i)
        if (ctx.devices[i].connected)
            b |= ctx.devices[i].buttons;
    return b;
}

void d_tick(Ctx &ctx, void *p, uint64_t now_us) {
    Drill &d = *static_cast<Drill *>(p);
    if (d.phase != Drill::Phase::Running)
        return;
    const uint64_t dt = now_us > d.last_us ? now_us - d.last_us : 0;
    d.last_us = now_us;
    const uint32_t buttons = pad_buttons(ctx);
    const uint32_t rising = buttons & ~d.prev_buttons;
    d.prev_buttons = buttons;
    const w::focus::Info fi = w::focus::info(ctx);
    const bool newly_browsing = fi.browsing && !d.prev_browsing;
    d.prev_browsing = fi.browsing;
    if (!on_map(ctx)) { /* a screen is up: the clock stops, nothing is drawn */
        d.press_seen = w::act::last_press(ctx).count;
        return;
    }
    if (!d.arrow) {
        d.press_seen = w::act::last_press(ctx).count;
        if (now_us < d.gap_until)
            return;
        begin_trial(ctx, d);
        if (!d.arrow) {
            d.no_cand_us += dt;
            if (d.no_cand_us >= kNoCandidateUs) {
                d.fail = "no candidate to mark for " + std::to_string(kNoCandidateUs / 1000000) +
                         " s: is the scene loaded?";
                finish(ctx, d, "failed");
            } else {
                draw(ctx, d);
            }
            return;
        }
        d.last_shown = fi.shown;
        draw(ctx, d);
        return;
    }
    d.trial_us += dt;
    /* the arrow's thing is gone: draw another, the clock starts over */
    fgp_object cur;
    if (!w::revalidate(ctx, d.target, &cur)) {
        const int rt = d.row.retargets + 1;
        d.last_target = d.target;
        d.arrow = false;
        d.row.retargets = rt;
        begin_trial(ctx, d);
        d.row.retargets = rt;
        if (!d.arrow)
            d.gap_until = now_us;
        draw(ctx, d);
        return;
    }
    d.arrow_obj = cur;
    d.row.inputs += __builtin_popcount(rising & ~(1u << FGP_BTN_SOUTH));
    if (newly_browsing)
        ++d.row.browses;
    if (fi.shown != d.last_shown) {
        ++d.row.highlight_changes;
        d.last_shown = fi.shown;
    }
    const w::act::PressRecord pr = w::act::last_press(ctx);
    if (pr.count != d.press_seen) {
        d.press_seen = pr.count;
        if (!fi.browsing) { /* A while the right stick browses does nothing in the game */
            if (pr.target == d.target) {
                end_trial(ctx, d, method_of(fi.source));
                return;
            }
            d.row.wrong.push_back(pr.target == FGP_HANDLE_NONE ? std::string("nothing")
                                                               : hex_text(pr.target));
        }
    }
    if (d.args.bot && device::script::active(ctx) && device::script::pending(ctx) == 0 &&
        ++d.bot_wait >= kBotGapPolls && !fi.browsing) {
        d.bot_wait = 0;
        const size_t n =
            w::candidates(ctx, d.combat ? w::Set::Targets : w::Set::Interactable).size();
        if (fi.handle == d.target || size_t(d.bot_presses) >= n * kBotPressesPerThing) {
            if (fi.handle != d.target)
                d.bot_presses = 0;
            device::script::press(ctx, FGP_BTN_SOUTH);
        } else {
            ++d.bot_presses;
            device::script::press(ctx, FGP_BTN_DPAD_RIGHT);
        }
    }
    draw(ctx, d);
}

/* ---- report ------------------------------------------------------------------------------------
 */

struct Agg {
    std::vector<double> ms, inputs, hl;
    int n = 0, wrong = 0, retargets = 0, on_target = 0;
};

void add_row(Agg &a, const Row &r) {
    a.ms.push_back(r.ms);
    a.inputs.push_back(r.inputs);
    a.hl.push_back(r.highlight_changes);
    ++a.n;
    a.wrong += int(r.wrong.size());
    a.retargets += r.retargets;
    a.on_target += r.start_on_target ? 1 : 0;
}

cJSON *agg_json(const Agg &a) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "n", a.n);
    cJSON_AddNumberToObject(o, "ms_median", median(a.ms));
    cJSON_AddNumberToObject(o, "ms_mean", mean(a.ms));
    cJSON_AddNumberToObject(o, "ms_min",
                            a.ms.empty() ? 0 : *std::min_element(a.ms.begin(), a.ms.end()));
    cJSON_AddNumberToObject(o, "ms_max",
                            a.ms.empty() ? 0 : *std::max_element(a.ms.begin(), a.ms.end()));
    cJSON_AddNumberToObject(o, "inputs_median", median(a.inputs));
    cJSON_AddNumberToObject(o, "highlight_changes_median", median(a.hl));
    cJSON_AddNumberToObject(o, "wrong_a", a.wrong);
    cJSON_AddNumberToObject(o, "focus_already_on_target", a.on_target);
    return o;
}

/* aggregates per set, per (set, method) */
void aggregate(const Drill &d, std::vector<Agg> *by_set,
               std::vector<std::map<std::string, Agg>> *by_method) {
    by_set->assign(d.sets.size(), Agg());
    by_method->assign(d.sets.size(), std::map<std::string, Agg>());
    for (const Row &r : d.rows) {
        add_row((*by_set)[size_t(r.set)], r);
        add_row((*by_method)[size_t(r.set)][r.method], r);
    }
}

} // namespace

bool start(Ctx &ctx, const DrillArgs &args, std::string *err) {
    Drill *d = st(ctx);
    if (!d) {
        *err = "the drill module is not running";
        return false;
    }
    if (d->phase == Drill::Phase::Running) {
        *err = "a drill is already running";
        return false;
    }
    *d = Drill();
    d->args = args;
    d->profile = ctx.profile;
    if (d->args.block <= 0)
        d->args.block = d->args.trials;
    snapshot(ctx, *d);
    if (!parse_sets(ctx, *d, err))
        return false;
    d->seed = args.seed ? args.seed : (ctx.now_us ^ 0x9E3779B97F4A7C15ull) | 1;
    d->rng = d->seed;
    d->per_set_done.assign(d->sets.size(), 0);
    int round = 0;
    for (int left = d->args.trials; left > 0; left -= d->args.block, ++round) {
        for (size_t s = 0; s < d->sets.size(); ++s)
            for (int k = 0; k < std::min(d->args.block, left); ++k)
                d->plan.push_back({int(s), round});
    }
    d->saved_flags = ctx.init_flags & FGP_IF_DISABLE_REAL_DEVICES;
    if (args.human)
        ctx.init_flags &= ~FGP_IF_DISABLE_REAL_DEVICES;
    d->phase = Drill::Phase::Running;
    d->status = "running";
    d->last_us = ctx.now_us;
    d->gap_until = ctx.now_us + kGapUs;
    d->prev_buttons = pad_buttons(ctx);
    w::focus::resume_auto(ctx);
    intercept(ctx, true);
    logf(ctx, FGP_LOG_INFO, "drill choose %s: %zu trial(s) over %zu value set(s), seed %llu",
         args.scene.c_str(), d->plan.size(), d->sets.size(),
         static_cast<unsigned long long>(d->seed));
    return true;
}

bool running(Ctx &ctx) {
    Drill *d = st(ctx);
    return d && d->phase == Drill::Phase::Running;
}

bool finished(Ctx &ctx) {
    Drill *d = st(ctx);
    return !d || d->phase == Drill::Phase::Done;
}

void stop(Ctx &ctx) {
    Drill *d = st(ctx);
    if (d && d->phase == Drill::Phase::Running)
        finish(ctx, *d, "aborted");
}

fgp_handle current_target(Ctx &ctx) {
    Drill *d = st(ctx);
    return d && d->arrow ? d->target : FGP_HANDLE_NONE;
}

int trials_done(Ctx &ctx) {
    Drill *d = st(ctx);
    return d ? int(d->rows.size()) : 0;
}

std::string failure(Ctx &ctx) {
    Drill *d = st(ctx);
    return d ? d->fail : std::string();
}

std::string report_name(Ctx &ctx) {
    Drill *d = st(ctx);
    if (!d)
        return std::string();
    return d->args.report.empty() ? "drill-choose-" + d->args.scene : d->args.report;
}

char *report_json(Ctx &ctx) {
    Drill *dp = st(ctx);
    if (!dp)
        return nullptr;
    const Drill &d = *dp;
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "format", "fgp-drill-choose");
    cJSON_AddNumberToObject(root, "version", 1);
    cJSON_AddStringToObject(root, "scene", d.args.scene.c_str());
    cJSON_AddStringToObject(root, "profile", d.profile.c_str());
    cJSON_AddStringToObject(root, "status", d.status.c_str());
    cJSON_AddStringToObject(root, "failure", d.fail.c_str());
    cJSON_AddBoolToObject(root, "walking", d.args.walking);
    cJSON_AddBoolToObject(root, "human", d.args.human);
    cJSON_AddNumberToObject(root, "seed", double(d.seed));
    cJSON_AddNumberToObject(root, "trials_per_set", d.args.trials);
    cJSON_AddNumberToObject(root, "block", d.args.block);
    cJSON_AddNumberToObject(root, "trials_done", double(d.rows.size()));
    cJSON_AddNumberToObject(root, "trials_planned", double(d.plan.size()));
    cJSON *sets = cJSON_AddArrayToObject(root, "sets");
    for (const Set &s : d.sets) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "label", s.label.c_str());
        cJSON *ov = cJSON_AddObjectToObject(o, "session_overrides");
        for (const auto &kv : s.in_force)
            cJSON_AddNumberToObject(ov, kv.first.c_str(), kv.second);
        cJSON_AddItemToArray(sets, o);
    }
    cJSON *rows = cJSON_AddArrayToObject(root, "rows");
    for (const Row &r : d.rows) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "set", d.sets[size_t(r.set)].label.c_str());
        cJSON_AddNumberToObject(o, "block", r.block);
        cJSON_AddNumberToObject(o, "trial", r.trial);
        cJSON_AddStringToObject(o, "target", r.target.c_str());
        cJSON_AddStringToObject(o, "handle", r.handle.c_str());
        cJSON_AddNumberToObject(o, "hex_distance", r.hex);
        cJSON_AddStringToObject(o, "method", r.method.c_str());
        cJSON_AddNumberToObject(o, "ms", r.ms);
        cJSON_AddNumberToObject(o, "inputs", r.inputs);
        cJSON_AddNumberToObject(o, "browses", r.browses);
        cJSON_AddNumberToObject(o, "highlight_changes", r.highlight_changes);
        cJSON_AddNumberToObject(o, "wrong_a", double(r.wrong.size()));
        cJSON *wl = cJSON_AddArrayToObject(o, "wrong_a_on");
        for (const std::string &x : r.wrong)
            cJSON_AddItemToArray(wl, cJSON_CreateString(x.c_str()));
        cJSON_AddNumberToObject(o, "retargets", r.retargets);
        cJSON_AddBoolToObject(o, "focus_already_on_target", r.start_on_target);
        cJSON_AddItemToArray(rows, o);
    }
    std::vector<Agg> by_set;
    std::vector<std::map<std::string, Agg>> by_method;
    aggregate(d, &by_set, &by_method);
    cJSON *sum = cJSON_AddArrayToObject(root, "summary");
    for (size_t s = 0; s < d.sets.size(); ++s) {
        cJSON *o = agg_json(by_set[s]);
        cJSON_AddStringToObject(o, "set", d.sets[s].label.c_str());
        cJSON *m = cJSON_AddObjectToObject(o, "methods");
        for (const auto &kv : by_method[s])
            cJSON_AddItemToObject(m, kv.first.c_str(), agg_json(kv.second));
        cJSON_AddItemToArray(sum, o);
    }
    /* the sets side by side, per method */
    cJSON *cmp = cJSON_AddObjectToObject(root, "compare");
    for (const char *m : kMethods) {
        cJSON *arr = nullptr;
        for (size_t s = 0; s < d.sets.size(); ++s) {
            auto it = by_method[s].find(m);
            if (it == by_method[s].end())
                continue;
            if (!arr)
                arr = cJSON_AddArrayToObject(cmp, m);
            cJSON *o = agg_json(it->second);
            cJSON_AddStringToObject(o, "set", d.sets[s].label.c_str());
            cJSON_AddItemToArray(arr, o);
        }
    }
    char *text = cJSON_Print(root);
    cJSON_Delete(root);
    return text;
}

std::string report_md(Ctx &ctx) {
    Drill *dp = st(ctx);
    if (!dp)
        return std::string();
    const Drill &d = *dp;
    std::vector<Agg> by_set;
    std::vector<std::map<std::string, Agg>> by_method;
    aggregate(d, &by_set, &by_method);
    char b[256];
    std::string md =
        "# Choose drill: " + d.args.scene + (d.args.walking ? " (walking)" : "") + "\n\n";
    std::snprintf(b, sizeof b,
                  "Status: %s. %zu of %zu trials, %d per value set, block %d, seed %llu.\n\n",
                  d.status.c_str(), d.rows.size(), d.plan.size(), d.args.trials, d.args.block,
                  static_cast<unsigned long long>(d.seed));
    md += b;
    if (!d.fail.empty())
        md += "Failure: " + d.fail + "\n\n";
    md += "Numbers only. Medians of trials; time is from the arrow appearing to A on it.\n\n";
    md += "| Value set | Method | Trials | Median ms | Mean ms | Median inputs | Median highlight "
          "changes | Wrong A |\n";
    md += "|---|---|---|---|---|---|---|---|\n";
    for (size_t s = 0; s < d.sets.size(); ++s) {
        auto line = [&](const char *method, const Agg &a) {
            std::snprintf(b, sizeof b, "| %s | %s | %d | %.0f | %.0f | %.1f | %.1f | %d |\n",
                          d.sets[s].label.c_str(), method, a.n, median(a.ms), mean(a.ms),
                          median(a.inputs), median(a.hl), a.wrong);
            md += b;
        };
        for (const auto &kv : by_method[s])
            line(kv.first.c_str(), kv.second);
        line("all", by_set[s]);
    }
    return md;
}

std::string summary_line(Ctx &ctx) {
    Drill *d = st(ctx);
    if (!d)
        return std::string();
    char b[200];
    std::snprintf(b, sizeof b, "drill choose %s: %s, %zu of %zu trial(s), %zu value set(s)",
                  d->args.scene.c_str(), d->status.c_str(), d->rows.size(), d->plan.size(),
                  d->sets.size());
    return b;
}

namespace {

bool d_init(Ctx &, void **state) {
    Drill *d = new (std::nothrow) Drill();
    if (!d)
        return false;
    *state = d;
    return true;
}

void d_dump(Ctx &, void *p, cJSON *obj) {
    const Drill &d = *static_cast<Drill *>(p);
    cJSON_AddStringToObject(obj, "status", d.status.c_str());
    cJSON_AddStringToObject(obj, "scene", d.args.scene.c_str());
    cJSON_AddNumberToObject(obj, "trial", double(d.next));
    cJSON_AddNumberToObject(obj, "trials", double(d.plan.size()));
    cJSON_AddNumberToObject(obj, "rows", double(d.rows.size()));
    cJSON_AddBoolToObject(obj, "arrow", d.arrow);
    cJSON_AddStringToObject(obj, "target", d.arrow ? hex_text(d.target).c_str() : "");
}

void d_shutdown(Ctx &ctx, void *p) {
    Drill *d = static_cast<Drill *>(p);
    if (d->phase == Drill::Phase::Running)
        intercept(ctx, false);
    delete d;
}

} // namespace

} // namespace drill
} // namespace harness
} // namespace fgp

extern const fgp::Module fgp_module_drill = {"drill",
                                             fgp::harness::drill::d_init,
                                             nullptr,
                                             fgp::harness::drill::d_tick,
                                             nullptr,
                                             nullptr,
                                             nullptr,
                                             fgp::harness::drill::d_dump,
                                             fgp::harness::drill::d_shutdown};
