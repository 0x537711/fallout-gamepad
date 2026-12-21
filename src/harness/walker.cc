/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Live graph walker (`walk_graph`). See walker.h. */

#include "harness/walker.h"

#include "config/embedded.h"
#include "core/state_json.h"
#include "device/script.h"
#include "focus/graph.h"
#include "focus/module.h"
#include "focus/runtime.h"
#include "focus/ui.h"
#include "focus/validate.h"
#include "input/bindings.h"
#include "input/gesture.h"
#include "pointer/driver.h"

#include "cJSON.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <utility>

namespace fgp {
namespace harness {

using focus::Check;
using focus::Dir;
using focus::Edge;
using focus::EdgeKind;
using focus::Node;
using focus::Screen;

namespace {

/* Walker actions: the four directions, the page directions, regions, activate and back. */
enum Act {
    kUp,
    kDown,
    kLeft,
    kRight,
    kPageUp,
    kPageDown,
    kRegionNext,
    kRegionPrev,
    kActivate,
    kBack,
    kActCount
};
const char *const kActAction[kActCount] = {
    "nav.up",        "nav.down",        "nav.left",        "nav.right",    "nav.page_up",
    "nav.page_down", "nav.region_next", "nav.region_prev", "nav.activate", "nav.back"};
const char *const kActName[kActCount] = {"up",       "down",      "left",        "right",
                                         "page_up",  "page_down", "region_next", "region_prev",
                                         "activate", "back"};

/* What a press is expected to do. */
enum class Exp {
    Land,       /* no press: the focused node must be settled (cursor, hover) */
    Move,       /* focus lands on one of `expected` */
    Bump,       /* focus stays, one nav.bump */
    Stay,       /* focus stays */
    AnyMove,    /* focus moves somewhere on this screen */
    MoveOrBump, /* computed edges: either */
    Leave,      /* activation: this screen is no longer on top */
    Return      /* back: this screen with focus on `from` */
};
const char *exp_name(Exp e) {
    switch (e) {
    case Exp::Land:
        return "land";
    case Exp::Move:
        return "move";
    case Exp::Bump:
        return "bump";
    case Exp::Stay:
        return "stay";
    case Exp::AnyMove:
        return "any_move";
    case Exp::MoveOrBump:
        return "move_or_bump";
    case Exp::Leave:
        return "leave";
    case Exp::Return:
        return "return";
    }
    return "?";
}

enum class Purpose { Initial, Nav, Test, Activate, Back };

std::string fmt(const char *f, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 1, 2)))
#endif
    ;

std::string fmt(const char *f, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, f);
    std::vsnprintf(buf, sizeof buf, f, ap);
    va_end(ap);
    return buf;
}

bool inside(const fgp_rect &r, int32_t x, int32_t y) {
    return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
}

struct Obs {
    bool on_screen = false; /* graph mode, our screen on top */
    std::string mode, screen, tag;
    int node = -1, item = -1;
    int32_t identity = -1;
    fgp_rect rect{0, 0, 0, 0};
    int32_t window_id = -1, element_id = -1;
    int depth = 0;
    int cursor_in = -1;    /* -1 not applicable */
    bool ptr_busy = false; /* the pointer driver still has queued steps or a held button */
    int hovered = -1;      /* -1 not applicable (no element, or no enumeration) */
    int32_t cx = 0, cy = 0;
    uint32_t bumps = 0;
    bool adjusting = false; /* the runtime still owes the limit check of an adjuster step */
};

struct NodeRec {
    bool focusable = false;
    bool ever_present = false, present_now = false;
    bool ever_enabled = false; /* resolved and not disabled at least once */
    bool visited = false;
    int cursor_ok = -1, hovered_ok = -1; /* at the first settled visit; -1 n/a */
    bool reported = false;               /* cursor/hover failure already reported */
    bool adjusted = false;               /* an adjust: step was tested here: the pointer may rest on
                                            the +/- button */
    int next_act = 0;                    /* walker action to consider next */
    std::string unreached_why;
    std::string frame;
    uint64_t unresolved_since = 0; /* 0 = resolved (or never seen on the screen) */
    uint64_t unresolved_max_us = 0;
};

struct EdgeRec {
    int from = -1;
    int act = 0;
    std::string edge_text, kind;
    std::string input; /* the logical input pressed */
    Exp exp = Exp::Move;
    std::vector<int> expected;
    int actual = -1, actual_item = -1;
    std::string actual_screen;
    bool bumped = false;
    bool ok = false, skipped = false;
    std::string message;
    bool has_value = false;
    int32_t value_before = 0, value_after = 0;
    int32_t value_sign = 0;
    double ms = 0;
};

struct ActRec {
    int node = -1;
    bool ok = false;
    std::string left_to;     /* screen tag / focus screen after the activation */
    std::string returned_to; /* node focused after backing out */
    std::string message, frame;
};

struct Pending {
    Purpose purpose = Purpose::Initial;
    int act = -1;
    int from = -1, from_item = -1;
    Exp exp = Exp::Land;
    std::vector<int> expected;
    int edge = -1, actrec = -1;
    int input = -1;
    bool drained = false;
    uint32_t drained_poll = 0;
    uint64_t start_us = 0, deadline_us = 0;
    uint32_t bumps_before = 0;
    std::string tag_before;
    int depth_before = 0;
    bool has_value = false;
    bool adjust = false; /* an adjust: step: the pointer rests on the +/- button it clicked */
    int run_left = 0;    /* lists=run: presses left before a list's up/down is judged */
    int32_t value_before = 0;
};

} // namespace

struct Walker::Impl {
    WalkArgs args;
    std::string dump_dir;

    enum class Phase { Init, Plan, Await, Linger, Done } phase = Phase::Init;
    std::string screen_id, profile;
    uint32_t graph_gen = 0;
    int start_node = -1;
    uint64_t start_us = 0, end_us = 0;
    uint32_t polls = 0;

    std::vector<NodeRec> nodes;
    std::vector<EdgeRec> edges;
    std::vector<ActRec> acts;
    std::vector<bool> static_reach; /* reachable over declared edges from the start node */
    int nav_presses = 0;
    std::vector<bool> region_tested;            /* [region * 2 + (0 next, 1 prev)] */
    std::map<std::pair<int, int>, int> learned; /* (node, act) -> node observed after it */
    int probe_rot = 0;                          /* direction computed_probe presses */
    int probe_presses = 0;                      /* presses of the current probe run */
    int next_run = 0; /* lists=run presses for the edge expectation() just planned */

    focus::Report validation; /* static + live; node_unresolved_live added at the end */
    std::vector<std::string> failures, warnings, files;
    WalkSummary sum;
    Pending pend;
    Obs obs;
    std::string why;
    bool aborted = false;

    const Screen *scr(Ctx &ctx) const {
        const focus::GraphSet *set = focus::graphs(ctx);
        return set ? set->find(screen_id.c_str()) : nullptr;
    }
    std::string node_id(Ctx &ctx, int n) const {
        const Screen *s = scr(ctx);
        return s && n >= 0 && n < static_cast<int>(s->nodes.size())
                   ? s->nodes[static_cast<size_t>(n)].id
                   : std::string(n < 0 ? "(none)" : "?");
    }

    void fail(const std::string &m) { failures.push_back(m); }
    void warn(const std::string &m) {
        for (const std::string &w : warnings)
            if (w == m)
                return;
        warnings.push_back(m);
    }

    /* ---- observation ---- */

    void observe(Ctx &ctx) {
        obs = Obs();
        obs.mode = focus::mode(ctx);
        obs.bumps = focus::bump_count(ctx);
        obs.tag = ctx.host_state.screen_tag ? ctx.host_state.screen_tag : "";
        obs.cx = ctx.host_state.cursor_x;
        obs.cy = ctx.host_state.cursor_y;
        focus::FocusInfo fi;
        if (focus::current(ctx, &fi)) {
            obs.depth = fi.depth;
            if (fi.screen) {
                obs.screen = fi.screen->id;
                obs.node = fi.node;
                obs.item = fi.item;
                obs.identity = fi.identity;
                obs.adjusting = fi.adjusting;
                obs.rect = fi.rect;
                obs.window_id = fi.window_id;
                obs.element_id = fi.element_id;
            }
        }
        obs.ptr_busy = pointer::busy(ctx);
        obs.on_screen = obs.mode == "graph" && !screen_id.empty() && obs.screen == screen_id;
        const Screen *s = scr(ctx);
        if (!s)
            return;
        focus::UiState ui;
        const bool have_ui = focus::enumerate_ui(ctx, &ui);
        if (obs.on_screen && obs.node >= 0) {
            obs.cursor_in = inside(obs.rect, obs.cx, obs.cy) ? 1 : 0;
            if (have_ui && obs.element_id >= 0) {
                for (const focus::UiWindow &w : ui.windows) {
                    if (w.win.window_id != obs.window_id)
                        continue;
                    for (const fgp_ui_element &e : w.elements)
                        if (e.element_id == obs.element_id)
                            obs.hovered = (e.flags & FGP_EL_HOVERED) ? 1 : 0;
                }
            }
        }
        /* node_unresolved_live: only while the screen is on top */
        if (!obs.on_screen || !have_ui)
            return;
        const int wi = focus::match_window(*s, ui);
        std::vector<focus::Resolved> res;
        if (wi >= 0)
            focus::resolve_nodes(*s, ui, wi, ctx.host.query_int, ctx.host.user, &res);
        std::vector<bool> seen(s->nodes.size(), false);
        for (const focus::Resolved &r : res) {
            seen[static_cast<size_t>(r.node)] = true;
            if (!r.disabled && static_cast<size_t>(r.node) < nodes.size())
                nodes[static_cast<size_t>(r.node)].ever_enabled = true;
        }
        for (size_t i = 0; i < nodes.size() && i < s->nodes.size(); ++i) {
            NodeRec &n = nodes[i];
            n.present_now = seen[i];
            if (seen[i]) {
                n.ever_present = true;
                n.unresolved_since = 0;
            } else if (!s->nodes[i].is_list() && s->nodes[i].focusable()) {
                if (!n.unresolved_since)
                    n.unresolved_since = ctx.now_us ? ctx.now_us : 1;
                n.unresolved_max_us =
                    std::max(n.unresolved_max_us, ctx.now_us - n.unresolved_since);
            }
        }
    }

    /* ---- init: validation and the BFS order ---- */

    bool load_binding_data(Ctx &ctx, focus::BindingData *bd) {
        const embedded::File *c = embedded::find("contexts.json");
        const embedded::File *d = embedded::find("bindings/default.json");
        if (!c || !d)
            return false;
        focus::Report scratch;
        focus::load_contexts(bd, reinterpret_cast<const char *>(c->data), *c->len, "contexts.json",
                             &scratch);
        focus::load_bindings(bd, reinterpret_cast<const char *>(d->data), *d->len,
                             "bindings/default.json", &scratch);
        const char *preset = bindings::preset(ctx);
        if (preset && *preset && std::strcmp(preset, "default") != 0) {
            const std::string path = std::string("bindings/") + preset + ".json";
            if (const embedded::File *p = embedded::find(path.c_str()))
                focus::load_bindings(bd, reinterpret_cast<const char *>(p->data), *p->len, path,
                                     &scratch);
        }
        return bd->contexts_loaded && bd->bindings_loaded;
    }

    void init(Ctx &ctx) {
        start_us = ctx.now_us;
        profile = ctx.profile;
        focus::FocusInfo fi;
        const bool has = focus::current(ctx, &fi);
        if (!has || !fi.screen || fi.node < 0) {
            fail(fmt("walk_graph needs a focus-graph screen on top; focus mode is '%s'%s",
                     focus::mode(ctx), has && fi.fallback ? " (fallback ladder)" : ""));
            aborted = true;
            phase = Phase::Done;
            return;
        }
        screen_id = fi.screen->id;
        if (!args.screen.empty() && args.screen != screen_id) {
            fail("walk_graph: screen '" + screen_id + "' is on top, the script asked for '" +
                 args.screen + "'");
            aborted = true;
            phase = Phase::Done;
            return;
        }
        graph_gen = focus::graph_generation(ctx);
        const Screen &s = *fi.screen;
        start_node = fi.node;
        nodes.assign(s.nodes.size(), NodeRec());
        for (size_t i = 0; i < s.nodes.size(); ++i)
            nodes[i].focusable = s.nodes[i].focusable();
        region_tested.assign(s.regions.size() * 2, false);
        for (const std::string &id : args.safe)
            if (s.node_index(id.c_str()) < 0)
                fail("walk_graph: safe= names '" + id + "', which is not a node of '" + screen_id +
                     "'");

        /* 1. validation: static, then live */
        focus::BindingData bd;
        const bool have_bd = load_binding_data(ctx, &bd);
        focus::validate_screen(s, have_bd ? &bd : nullptr, &validation);
        focus::UiState ui;
        if (focus::enumerate_ui(ctx, &ui)) {
            focus::Report live;
            focus::validate_snapshot(s, ui, -1, ctx.host.query_int, ctx.host.user, "live", &live);
            for (const focus::Finding &f : live.findings)
                if (f.check != Check::NodeUnresolved) /* decided over time, see observe() */
                    validation.findings.push_back(f);
        } else {
            warn("the host has no UI enumeration: live coverage, cursor and hover checks "
                 "skipped");
        }
        for (focus::Finding &f : validation.findings)
            if (f.profile.empty())
                f.profile = profile;

        /* 2. which nodes the declared edges reach from the focused node (for the report) */
        std::vector<bool> queued(s.nodes.size(), false);
        std::deque<int> q;
        q.push_back(start_node);
        queued[static_cast<size_t>(start_node)] = true;
        auto add = [&](int n) {
            /* an absent target lands on its fallback (runtime land_node): follow the chain */
            for (int hops = 0; hops <= static_cast<int>(s.nodes.size()) && n >= 0 &&
                               n < static_cast<int>(s.nodes.size());
                 ++hops) {
                if (!queued[static_cast<size_t>(n)] &&
                    s.nodes[static_cast<size_t>(n)].focusable()) {
                    queued[static_cast<size_t>(n)] = true;
                    q.push_back(n);
                }
                n = s.nodes[static_cast<size_t>(n)].fallback;
            }
        };
        while (!q.empty()) {
            const int n = q.front();
            q.pop_front();
            const Node &nd = s.nodes[static_cast<size_t>(n)];
            for (int d = 0; d < focus::kDirCount; ++d) {
                const Edge &e = nd.edges[d];
                if (e.kind == EdgeKind::RegionMemory && e.target >= 0) {
                    for (int m : s.regions[static_cast<size_t>(e.target)].nodes)
                        add(m);
                } else if (e.kind == EdgeKind::Computed) {
                    /* a run of presses visits the whole ring: the region, else the screen */
                    if (nd.region >= 0) {
                        for (int m : s.regions[static_cast<size_t>(nd.region)].nodes)
                            add(m);
                    } else {
                        for (int m = 0; m < static_cast<int>(s.nodes.size()); ++m)
                            add(m);
                    }
                } else if (e.kind == EdgeKind::Node || e.kind == EdgeKind::Exit ||
                           e.kind == EdgeKind::ListIndex || e.kind == EdgeKind::ListMemory ||
                           e.kind == EdgeKind::ListNearest) {
                    add(e.target);
                }
            }
            if (nd.region >= 0 && s.regions.size() >= 2)
                for (const focus::Region &r : s.regions)
                    for (int m : r.nodes)
                        add(m);
        }
        static_reach = queued;

        /* No landing check on the start node yet: until the first pad press the pointer may
           still belong to the mouse. It is checked when the walk comes back to it. */
        phase = Phase::Plan;
    }

    /* ---- pressing ---- */

    /** The input the active chain binds to the walker action (buttons first). -1: none. */
    int input_for(Ctx &ctx, int act) const {
        int best = -1;
        for (int i = 0; i < gesture::kInputCount; ++i) {
            const bindings::Binding *b = bindings::lookup(ctx, i);
            if (!b || b->none)
                continue;
            for (bindings::Slot slot : {bindings::Slot::Press, bindings::Slot::Tap}) {
                const bindings::Action &a = b->act[static_cast<int>(slot)];
                if (a.kind == bindings::ActKind::Named && a.name == kActAction[act]) {
                    if (i < FGP_BTN_COUNT)
                        return i;
                    if (best < 0)
                        best = i;
                }
            }
        }
        return best;
    }

    /** Press logical `input` on the script device, through the active remap. */
    bool schedule(Ctx &ctx, int input) {
        namespace sd = device::script;
        bool right = false;
        const int phys = bindings::physical_input(ctx, input, &right);
        if (phys < 0)
            return false;
        if (phys < FGP_BTN_COUNT)
            return sd::press(ctx, static_cast<fgp_button>(phys));
        const int stick = right ? 1 : 0;
        switch (phys) {
        case gesture::kLT:
            return sd::trigger(ctx, 0, 1.0f, 0);
        case gesture::kRT:
            return sd::trigger(ctx, 1, 1.0f, 0);
        case gesture::kLsUp:
            return sd::stick(ctx, stick, 0.0f, -1.0f, 0);
        case gesture::kLsDown:
            return sd::stick(ctx, stick, 0.0f, 1.0f, 0);
        case gesture::kLsLeft:
            return sd::stick(ctx, stick, -1.0f, 0.0f, 0);
        case gesture::kLsRight:
            return sd::stick(ctx, stick, 1.0f, 0.0f, 0);
        default:
            return false;
        }
    }

    /** Press for `act` from the focused node. false (with a failure recorded by the caller's
     *  message) when nothing is bound or the device refused. */
    bool press(Ctx &ctx, Purpose purpose, int act, Exp exp, std::vector<int> expected,
               std::string *err) {
        const int input = input_for(ctx, act);
        if (input < 0) {
            *err = fmt("no input is bound to %s in the active contexts", kActAction[act]);
            return false;
        }
        if (!schedule(ctx, input)) {
            *err = fmt("the script device refused input '%s' (no physical input maps to it, "
                       "queue full, or not running)",
                       gesture::input_name(input));
            return false;
        }
        ++sum.presses;
        pend = Pending();
        pend.purpose = purpose;
        pend.act = act;
        pend.from = obs.node;
        pend.from_item = obs.item;
        pend.exp = exp;
        pend.input = input;
        pend.expected = std::move(expected);
        pend.start_us = ctx.now_us;
        pend.deadline_us = ctx.now_us + (exp == Exp::Leave || exp == Exp::Return ? kWalkActivateUs
                                                                                 : kWalkSettleUs);
        pend.bumps_before = obs.bumps;
        pend.tag_before = obs.tag;
        pend.depth_before = obs.depth;
        why = fmt("%s from '%s'", kActAction[act], node_id(ctx, obs.node).c_str());
        phase = Phase::Await;
        return true;
    }

    /* ---- planning ---- */

    bool usable_now(Ctx &ctx, int n) const {
        if (n < 0 || n >= static_cast<int>(nodes.size()) ||
            !nodes[static_cast<size_t>(n)].present_now)
            return false;
        const Screen *s = scr(ctx);
        focus::UiState ui;
        if (!s || !focus::enumerate_ui(ctx, &ui))
            return nodes[static_cast<size_t>(n)].present_now;
        const int wi = focus::match_window(*s, ui);
        std::vector<focus::Resolved> res;
        if (wi >= 0)
            focus::resolve_nodes(*s, ui, wi, ctx.host.query_int, ctx.host.user, &res);
        for (const focus::Resolved &r : res)
            if (r.node == n && !r.disabled)
                return true;
        return false;
    }

    int list_rows(Ctx &ctx, int n) const {
        const Screen *s = scr(ctx);
        focus::UiState ui;
        if (!s || !focus::enumerate_ui(ctx, &ui))
            return 0;
        const int wi = focus::match_window(*s, ui);
        std::vector<focus::Resolved> res;
        if (wi >= 0)
            focus::resolve_nodes(*s, ui, wi, ctx.host.query_int, ctx.host.user, &res);
        int c = 0;
        for (const focus::Resolved &r : res)
            c += r.node == n && !r.disabled; /* rows with nothing on them do not count */
        return c;
    }

    void record_skip(int from, int act, const Edge *e, const std::string &msg) {
        EdgeRec r;
        r.from = from;
        r.act = act;
        r.edge_text = e ? e->text : std::string();
        r.kind = e ? focus::edge_kind_name(e->kind) : "";
        r.skipped = true;
        r.message = msg;
        edges.push_back(r);
    }

    /** Expectation of `act` from node n. false: the test is skipped (*skip_why). */
    bool expectation(Ctx &ctx, const Screen &s, int n, int act, Exp *exp, std::vector<int> *expd,
                     std::string *skip_why) {
        const Node &nd = s.nodes[static_cast<size_t>(n)];
        expd->clear();
        if (act == kRegionNext || act == kRegionPrev) {
            const int nr = static_cast<int>(s.regions.size());
            const int r = (nd.region + (act == kRegionNext ? 1 : nr - 1)) % nr;
            *exp = Exp::Move;
            for (int m : s.regions[static_cast<size_t>(r)].nodes)
                if (usable_now(ctx, m))
                    expd->push_back(m);
            if (expd->empty()) {
                *skip_why =
                    "no node of region '" + s.regions[static_cast<size_t>(r)].id + "' is present";
                return false;
            }
            return true;
        }
        const Edge &e = nd.edges[act];
        if (input_for(ctx, act) < 0) {
            /* e.g. the world map binds D-pad left/right to place stepping (WM1) */
            *skip_why = "the active contexts bind no input to this direction";
            return false;
        }
        next_run = 0;
        if (nd.is_list() && (act == kUp || act == kDown) && e.kind != EdgeKind::Computed) {
            const int rows = list_rows(ctx, n);
            if (args.list_runs) {
                /* rows to pass, and the scroll attempts at the end that change nothing */
                next_run = rows + kWalkProbeRun;
            } else if (rows > 1) {
                *skip_why = "list rows: up/down move between rows (lists are walked at node level)";
                return false;
            }
        }
        switch (e.kind) {
        case EdgeKind::None:
        case EdgeKind::Edge:
            *exp = Exp::Bump;
            return true;
        case EdgeKind::Node:
        case EdgeKind::Exit:
        case EdgeKind::ListIndex:
        case EdgeKind::ListMemory:
        case EdgeKind::ListNearest:
            if (!usable_now(ctx, e.target)) {
                /* the runtime lands on the first usable node of the target's fallback chain */
                int fb = s.nodes[static_cast<size_t>(e.target)].fallback;
                for (int hops = 0; fb >= 0 && fb != n && hops <= static_cast<int>(s.nodes.size());
                     ++hops) {
                    if (usable_now(ctx, fb) && !s.nodes[static_cast<size_t>(fb)].is_list()) {
                        *exp = Exp::Move;
                        expd->push_back(fb);
                        return true;
                    }
                    fb = s.nodes[static_cast<size_t>(fb)].fallback;
                }
                *skip_why = "target '" + s.nodes[static_cast<size_t>(e.target)].id +
                            "' is absent or disabled (the runtime falls back)";
                return false;
            }
            *exp = Exp::Move;
            expd->push_back(e.target);
            return true;
        case EdgeKind::RegionMemory:
            *exp = Exp::Move;
            for (int m : s.regions[static_cast<size_t>(e.target)].nodes)
                if (usable_now(ctx, m))
                    expd->push_back(m);
            if (expd->empty()) {
                *skip_why = "no node of the target region is present";
                return false;
            }
            return true;
        case EdgeKind::Wrap:
            *exp = Exp::AnyMove;
            return true;
        case EdgeKind::Scroll:
        case EdgeKind::Adjust:
            *exp = Exp::Stay;
            return true;
        case EdgeKind::Computed:
            *exp = Exp::MoveOrBump;
            return true;
        }
        return false;
    }

    /** The next action still to test on node n (skipping those that do not apply), or -1. */
    int pending_act(const Screen &s, int n) {
        if (n < 0 || n >= static_cast<int>(nodes.size()))
            return -1;
        NodeRec &r = nodes[static_cast<size_t>(n)];
        if (!r.focusable || !r.present_now)
            return -1;
        const Node &nd = s.nodes[static_cast<size_t>(n)];
        for (; r.next_act < kActCount; ++r.next_act) {
            const int a = r.next_act;
            bool want = false;
            if (a <= kRight)
                want = true;
            else if (a == kPageUp || a == kPageDown)
                want = nd.edges[a].kind != EdgeKind::None;
            else if (a == kRegionNext || a == kRegionPrev)
                want = s.regions.size() >= 2 && nd.region >= 0 &&
                       !region_tested[static_cast<size_t>(nd.region) * 2 + (a - kRegionNext)];
            else if (a == kActivate)
                want = args.activate_safe &&
                       std::find(args.safe.begin(), args.safe.end(), nd.id) != args.safe.end();
            if (want)
                return a;
        }
        return -1;
    }

    /** Nearest node (over observed transitions) with something left to test: the first
     *  action towards it and the node that action should land on. false: none reachable. */
    bool nearest_pending(const Screen &s, int from, int *step, int *next) {
        std::map<int, std::pair<int, int>> prev; /* node -> (prev node, act) */
        std::deque<int> q{from};
        prev[from] = std::make_pair(-1, -1);
        while (!q.empty()) {
            const int n = q.front();
            q.pop_front();
            if (n != from && pending_act(s, n) >= 0) {
                int m = n;
                while (prev[m].first != from)
                    m = prev[m].first;
                *step = prev[m].second;
                *next = m;
                return true;
            }
            for (const auto &kv : learned) {
                if (kv.first.first != n || kv.second < 0 || prev.count(kv.second))
                    continue;
                prev[kv.second] = std::make_pair(n, kv.first.second);
                q.push_back(kv.second);
            }
        }
        return false;
    }

    /** A computed direction of node `cur` to probe (rotating), when another node still has
     *  something to test; -1 otherwise. */
    int computed_probe(Ctx &ctx, const Screen &s, int cur) {
        bool left = false;
        for (int n = 0; n < static_cast<int>(s.nodes.size()) && !left; ++n)
            left = n != cur && pending_act(s, n) >= 0;
        if (!left)
            return -1;
        /* One direction for a whole run (a direction change restarts the ring's run at the
           nearest member), then the next one. */
        const Node &nd = s.nodes[static_cast<size_t>(cur)];
        const int run = kWalkProbeRun;
        if (++probe_presses > run) {
            probe_presses = 1;
            ++probe_rot;
        }
        for (int i = 0; i < focus::kDirCount; ++i) {
            const int d = (probe_rot + i) % focus::kDirCount;
            if (nd.edges[d].kind == EdgeKind::Computed && input_for(ctx, d) >= 0) {
                probe_rot = d;
                return d;
            }
        }
        return -1;
    }

    /* Greedy exploration: test what is left on the focused node; otherwise walk (over
       transitions already observed) to the nearest node with something left. */
    void plan(Ctx &ctx) {
        const Screen *sp = scr(ctx);
        if (!sp || focus::graph_generation(ctx) != graph_gen) {
            fail("walk_graph: the screen graphs were reloaded during the walk");
            aborted = true;
            phase = Phase::Linger;
            return;
        }
        const Screen &s = *sp;
        if (!obs.on_screen || obs.node < 0) {
            fail(fmt("walk_graph: focus left '%s' (focus mode '%s', screen '%s', screen tag '%s')",
                     screen_id.c_str(), obs.mode.c_str(), obs.screen.c_str(), obs.tag.c_str()));
            aborted = true;
            phase = Phase::Linger;
            return;
        }
        const int max_nav = 16 * static_cast<int>(s.nodes.size()) + 32;
        for (;;) {
            const int cur = obs.node;
            const int act = pending_act(s, cur);
            if (act < 0) {
                int step = -1, next = -1;
                if (!nearest_pending(s, cur, &step, &next)) {
                    /* Computed edges (a town map's ring) may land on another item of the same
                       node every time: probe them, rotating the direction, until a transition
                       to a node with something left is observed. */
                    const int probe = computed_probe(ctx, s, cur);
                    if (probe >= 0 && nav_presses < max_nav) {
                        ++nav_presses;
                        std::string err;
                        if (press(ctx, Purpose::Nav, probe, Exp::AnyMove, {}, &err))
                            return;
                    }
                    phase = Phase::Linger;
                    why = "deciding node_unresolved_live";
                    return;
                }
                if (nav_presses >= max_nav) {
                    fail(fmt("walk_graph: gave up after %d navigation presses", nav_presses));
                    phase = Phase::Linger;
                    return;
                }
                ++nav_presses;
                std::string err;
                if (!press(ctx, Purpose::Nav, step, Exp::Move, {next}, &err)) {
                    fail("walk_graph: navigation: " + err);
                    phase = Phase::Linger;
                    return;
                }
                return;
            }
            const Node &nd = s.nodes[static_cast<size_t>(cur)];
            ++nodes[static_cast<size_t>(cur)].next_act;
            if (act == kRegionNext || act == kRegionPrev)
                region_tested[static_cast<size_t>(nd.region) * 2 + (act - kRegionNext)] = true;
            if (act == kActivate) {
                ActRec ar;
                ar.node = cur;
                acts.push_back(ar);
                std::string err;
                if (!press(ctx, Purpose::Activate, kActivate, Exp::Leave, {}, &err)) {
                    acts.back().message = err;
                    fail("'" + nd.id + "' activate: " + err);
                    continue;
                }
                pend.actrec = static_cast<int>(acts.size()) - 1;
                return;
            }
            Exp exp;
            std::vector<int> expd;
            std::string skip;
            if (!expectation(ctx, s, cur, act, &exp, &expd, &skip)) {
                record_skip(cur, act, act < focus::kDirCount ? &nd.edges[act] : nullptr, skip);
                continue;
            }
            EdgeRec r;
            r.from = cur;
            r.act = act;
            if (act < focus::kDirCount) {
                r.edge_text = nd.edges[act].text.empty() ? "(none)" : nd.edges[act].text;
                r.kind = focus::edge_kind_name(nd.edges[act].kind);
            } else {
                r.edge_text = kActAction[act];
                r.kind = "region";
            }
            r.exp = exp;
            r.expected = expd;
            std::string err;
            bool has_value = false;
            int32_t value = 0;
            if (act < focus::kDirCount && nd.edges[act].kind == EdgeKind::Adjust) {
                has_value = focus::adjuster_value(ctx, nd, obs.identity, &value);
                r.value_sign = nd.edges[act].arg > 0 ? 1 : -1;
            }
            if (!press(ctx, Purpose::Test, act, exp, expd, &err)) {
                r.ok = false;
                r.message = err;
                edges.push_back(r);
                fail("'" + nd.id + "' " + kActName[act] + ": " + err);
                continue;
            }
            pend.run_left = next_run;
            pend.has_value = has_value;
            pend.adjust = act < focus::kDirCount && nd.edges[act].kind == EdgeKind::Adjust;
            if (pend.adjust)
                nodes[static_cast<size_t>(cur)].adjusted = true;
            pend.value_before = value;
            edges.push_back(r);
            pend.edge = static_cast<int>(edges.size()) - 1;
            return;
        }
    }

    /* ---- awaiting a press's effect ---- */

    /* An adjust: step clicks the node's +/- button, so the pointer is on the button, not in the
       node's own rect. */
    bool landed_ok() const { return pend.adjust || (obs.cursor_in != 0 && obs.hovered != 0); }

    /* An adjust: step is clicks: the walker waits for them to be played and the value checked
       (the runtime compares it two ticks after the last click). */
    bool adjust_settled() const {
        return !pend.adjust || (!obs.ptr_busy && polls - pend.drained_poll >= kWalkStayPolls + 4);
    }

    bool satisfied() const {
        if (!adjust_settled())
            return false;
        const uint32_t after = polls - pend.drained_poll;
        const bool bumped = obs.bumps > pend.bumps_before;
        const bool same = obs.on_screen && obs.node == pend.from;
        const bool moved =
            obs.on_screen && obs.node >= 0 && (obs.node != pend.from || obs.item != pend.from_item);
        switch (pend.exp) {
        case Exp::Land:
            return same && landed_ok() && after >= kWalkStayPolls;
        case Exp::Move:
            return obs.on_screen &&
                   std::find(pend.expected.begin(), pend.expected.end(), obs.node) !=
                       pend.expected.end() &&
                   landed_ok();
        case Exp::Bump:
            return bumped && same && landed_ok() && after >= kWalkStayPolls;
        case Exp::Stay:
            return same && landed_ok() && after >= kWalkStayPolls &&
                   !(pend.has_value && obs.adjusting);
        case Exp::AnyMove:
            return moved && landed_ok();
        case Exp::MoveOrBump:
            return (moved || (bumped && same)) && landed_ok() && after >= kWalkStayPolls;
        case Exp::Leave:
            return !obs.on_screen || obs.depth != pend.depth_before || obs.tag != pend.tag_before;
        case Exp::Return:
            return obs.on_screen && obs.node >= 0 && landed_ok() && after >= kWalkStayPolls;
        }
        return false;
    }

    std::string expected_text(Ctx &ctx) const {
        std::string s;
        for (int n : pend.expected)
            s += (s.empty() ? "'" : " or '") + node_id(ctx, n) + "'";
        return s;
    }

    /** Why the landing is not clean, or "". */
    std::string landing_problem(Ctx &ctx) const {
        const std::string id = node_id(ctx, obs.node);
        if (obs.cursor_in == 0)
            return fmt("'%s' is focused but the engine cursor (%d,%d) is outside its click rect "
                       "%d,%d %dx%d",
                       id.c_str(), obs.cx, obs.cy, obs.rect.x, obs.rect.y, obs.rect.w, obs.rect.h);
        if (obs.hovered == 0)
            return fmt("'%s' is focused but not hovered: element %d in window %d does not report "
                       "FGP_EL_HOVERED (cursor %d,%d)",
                       id.c_str(), obs.element_id, obs.window_id, obs.cx, obs.cy);
        return std::string();
    }

    void visit(Ctx &ctx) {
        if (!obs.on_screen || obs.node < 0 || obs.node >= static_cast<int>(nodes.size()))
            return;
        NodeRec &n = nodes[static_cast<size_t>(obs.node)];
        const std::string problem = landing_problem(ctx);
        if (!problem.empty() && !n.reported && !n.adjusted) {
            n.reported = true;
            fail(problem);
        }
        if (n.visited)
            return;
        n.visited = true;
        n.cursor_ok = obs.cursor_in;
        n.hovered_ok = obs.hovered;
        if (args.frames)
            n.frame = capture(ctx, node_id(ctx, obs.node));
    }

    std::string stem() const {
        std::string r = report_name();
        if (r.size() > 5 && r.compare(r.size() - 5, 5, ".json") == 0)
            r.erase(r.size() - 5);
        return r;
    }

    std::string report_name() const {
        return args.report.empty() ? "walk-" + (screen_id.empty() ? "none" : screen_id) + ".json"
                                   : args.report;
    }

    std::string capture(Ctx &ctx, const std::string &suffix) {
        if (dump_dir.empty() || !ctx.host.capture_frame)
            return std::string();
        const std::string file = stem() + "-" + suffix + ".png";
        std::string path = dump_dir;
        if (path.back() != '/')
            path += '/';
        path += file;
        if (!ctx.host.capture_frame(ctx.host.user, path.c_str(), 1)) {
            warn("capture_frame refused " + file);
            return std::string();
        }
        files.push_back(file);
        return file;
    }

    void await(Ctx &ctx) {
        if (!pend.drained) {
            if (device::script::pending(ctx) > 0)
                return;
            pend.drained = true;
            pend.drained_poll = polls;
            return;
        }
        if (polls <= pend.drained_poll)
            return;
        const bool ok = satisfied();
        if (!ok && pend.run_left > 0 && list_run_step())
            return repress(ctx);
        if (!ok && ctx.now_us < pend.deadline_us)
            return;
        complete(ctx, ok);
    }

    /* lists=run: focus stayed in the list (another row, or a scroll at its end) with no bump
       and nothing in flight: press again before judging. */
    bool list_run_step() const {
        const bool bumped = obs.bumps > pend.bumps_before;
        return obs.on_screen && obs.node == pend.from && !bumped && !obs.ptr_busy &&
               polls - pend.drained_poll >= kWalkStayPolls;
    }

    void repress(Ctx &ctx) {
        const Pending keep = pend;
        std::string err;
        if (!press(ctx, keep.purpose, keep.act, keep.exp, keep.expected, &err)) {
            pend = keep;
            pend.run_left = 0;
            return;
        }
        pend.edge = keep.edge;
        pend.run_left = keep.run_left - 1;
        pend.start_us = keep.start_us;
    }

    void complete(Ctx &ctx, bool ok) {
        const bool bumped = obs.bumps > pend.bumps_before;
        if ((pend.purpose == Purpose::Nav || pend.purpose == Purpose::Test) && pend.from >= 0 &&
            obs.on_screen && obs.node >= 0)
            learned[std::make_pair(pend.from, pend.act)] = obs.node;
        if (pend.purpose != Purpose::Activate)
            visit(ctx);
        const std::string from_id = node_id(ctx, pend.from);
        phase = Phase::Plan;
        switch (pend.purpose) {
        case Purpose::Initial:
        case Purpose::Nav:
            return; /* a wrong navigation step only re-plans; the landing was checked above */
        case Purpose::Test: {
            EdgeRec &r = edges[static_cast<size_t>(pend.edge)];
            r.ms = static_cast<double>(ctx.now_us - pend.start_us) / 1000.0;
            r.input = gesture::input_name(pend.input);
            r.actual = obs.on_screen ? obs.node : -1;
            r.actual_item = obs.on_screen ? obs.item : -1;
            r.actual_screen = obs.screen;
            r.bumped = bumped;
            const std::string actual = obs.on_screen ? "'" + node_id(ctx, obs.node) + "'"
                                                     : fmt("screen '%s' (focus mode %s)",
                                                           obs.screen.c_str(), obs.mode.c_str());
            const std::string what =
                "'" + from_id + "' " + kActName[pend.act] + " (" + r.edge_text + ")";
            r.ok = ok;
            if (ok && pend.has_value) {
                bool has = false;
                int32_t v = 0;
                const Screen *vs = scr(ctx);
                if (vs && pend.from >= 0)
                    has = focus::adjuster_value(ctx, vs->nodes[static_cast<size_t>(pend.from)],
                                                obs.identity, &v);
                r.has_value = has;
                r.value_before = pend.value_before;
                r.value_after = v;
                /* an adjuster at its limit answers with a declared-edge bump instead */
                const bool at_limit = v == pend.value_before && bumped;
                if (has && !at_limit && (v - pend.value_before) * r.value_sign <= 0) {
                    r.ok = false;
                    r.message = fmt("%s: value %d -> %d, expected a change of sign %d",
                                    what.c_str(), pend.value_before, v, r.value_sign);
                }
            }
            if (!ok) {
                const bool same = obs.on_screen && obs.node == pend.from;
                switch (pend.exp) {
                case Exp::Move:
                    r.message =
                        obs.on_screen && std::find(pend.expected.begin(), pend.expected.end(),
                                                   obs.node) != pend.expected.end()
                            ? what + ": " + landing_problem(ctx)
                            : what + ": wrong target: expected " + expected_text(ctx) +
                                  ", focus is on " + actual;
                    break;
                case Exp::Bump:
                    if (!same)
                        r.message =
                            what + ": expected a bump (focus stays), focus moved to " + actual;
                    else if (!bumped)
                        r.message = what + ": no nav.bump was emitted";
                    else
                        r.message = what + ": " + landing_problem(ctx);
                    break;
                case Exp::Stay:
                    r.message = same ? what + ": " + landing_problem(ctx)
                                     : what + ": expected focus to stay, focus is on " + actual;
                    break;
                case Exp::AnyMove:
                case Exp::MoveOrBump:
                    r.message = same || !obs.on_screen
                                    ? what + ": focus did not move (" + actual + ")"
                                    : what + ": " + landing_problem(ctx);
                    break;
                default:
                    r.message = what + ": failed";
                    break;
                }
            }
            if (!r.ok)
                fail(r.message);
            return;
        }
        case Purpose::Activate: {
            ActRec &a = acts[static_cast<size_t>(pend.actrec)];
            if (!ok) {
                a.message = "'" + from_id + "' activate: the screen did not change within " +
                            fmt("%.1f s", static_cast<double>(kWalkActivateUs) / 1e6);
                fail(a.message);
                return;
            }
            a.left_to =
                obs.on_screen ? screen_id : (obs.screen.empty() ? "tag:" + obs.tag : obs.screen);
            if (args.frames)
                a.frame = capture(ctx, from_id + "-activated");
            std::string err;
            const int actrec = pend.actrec;
            const int from = pend.from;
            /* back out from wherever the activation led */
            if (!press(ctx, Purpose::Back, kBack, Exp::Return, {}, &err)) {
                a.message = "'" + from_id + "' activate: cannot back out: " + err;
                fail(a.message);
                aborted = true;
                phase = Phase::Linger;
                return;
            }
            pend.from = from;
            pend.from_item = -1;
            pend.actrec = actrec;
            return;
        }
        case Purpose::Back: {
            ActRec &a = acts[static_cast<size_t>(pend.actrec)];
            if (ok) {
                a.ok = true;
                a.returned_to = node_id(ctx, obs.node);
                if (obs.node != pend.from)
                    warn("'" + from_id + "' activate: back returned to the screen with focus on '" +
                         a.returned_to + "'");
            } else {
                a.message =
                    "'" + from_id + "' activate: back (" + kActAction[kBack] +
                    ") did not return to it" +
                    (obs.on_screen ? ", focus is on '" + node_id(ctx, obs.node) + "'"
                                   : fmt(" (focus mode %s, screen '%s', tag '%s')",
                                         obs.mode.c_str(), obs.screen.c_str(), obs.tag.c_str()));
                fail(a.message);
            }
            return;
        }
        }
    }

    /* ---- the end ---- */

    bool linger_done(Ctx &ctx) const {
        if (!obs.on_screen || aborted)
            return true;
        for (const NodeRec &n : nodes)
            if (n.unresolved_since && n.unresolved_max_us < kUnresolvedLiveUs)
                return false;
        (void)ctx;
        return true;
    }

    void finish(Ctx &ctx) {
        end_us = ctx.now_us;
        const Screen *s = scr(ctx);
        if (s) {
            for (size_t i = 0; i < nodes.size(); ++i) {
                NodeRec &n = nodes[i];
                const Node &nd = s->nodes[i];
                if (!n.focusable)
                    continue;
                if (n.unresolved_max_us >= kUnresolvedLiveUs)
                    validation.add(
                        Check::NodeUnresolvedLive, profile, screen_id, nd.origin, nd.path + ".bind",
                        fmt("'%s' stayed unresolved for %.1f s while the screen was "
                            "active",
                            nd.id.c_str(), static_cast<double>(n.unresolved_max_us) / 1e6));
                ++sum.nodes;
                if (n.visited) {
                    ++sum.visited;
                    if (!aborted && pending_act(*s, static_cast<int>(i)) >= 0) {
                        n.unreached_why = "visited, but no observed transition led back to it to "
                                          "test the rest of its edges";
                        fail("'" + nd.id + "': " + n.unreached_why);
                    }
                } else if (!n.ever_present || !n.ever_enabled) {
                    ++sum.absent; /* never there, or disabled all along (focus skips it) */
                } else if (!aborted) {
                    n.unreached_why =
                        static_reach[i]
                            ? "no observed transition led to it (an edge into it misbehaved)"
                            : "not reachable over the declared edges from '" +
                                  node_id(ctx, start_node) + "'";
                    fail("'" + nd.id + "' was not visited: " + n.unreached_why);
                }
            }
        }
        for (const focus::Finding &f : validation.findings) {
            const std::string line = "validation: " + f.str();
            if (f.severity() == focus::Severity::Error)
                failures.insert(failures.begin(), line);
            else
                warn(line);
        }
        sum.screen = screen_id;
        sum.report = report_name();
        sum.validation_errors = validation.errors();
        sum.validation_warnings = validation.warnings();
        for (const EdgeRec &e : edges) {
            ++sum.edges;
            if (e.skipped)
                ++sum.edges_skipped;
            else if (e.ok)
                ++sum.edges_ok;
            else
                ++sum.edges_failed;
        }
        for (const ActRec &a : acts) {
            ++sum.activations;
            sum.activations_ok += a.ok;
        }
        sum.ok = failures.empty();
        phase = Phase::Done;
    }
};

Walker::Walker(const WalkArgs &args, const std::string &dump_dir) : p_(new Impl()) {
    p_->args = args;
    p_->dump_dir = dump_dir;
}

Walker::~Walker() = default;

bool Walker::tick(Ctx &ctx) {
    Impl &w = *p_;
    if (w.phase == Impl::Phase::Done)
        return true;
    ++w.polls;
    w.observe(ctx);
    if (w.phase == Impl::Phase::Init) {
        w.init(ctx);
        if (w.phase == Impl::Phase::Done) {
            w.finish(ctx);
            return true;
        }
        w.observe(ctx); /* again, now that the screen is known */
    }
    if (w.phase == Impl::Phase::Await)
        w.await(ctx);
    if (w.phase == Impl::Phase::Plan)
        w.plan(ctx);
    if (w.phase == Impl::Phase::Linger && w.linger_done(ctx))
        w.finish(ctx);
    return w.phase == Impl::Phase::Done;
}

std::string Walker::waiting_for() const {
    const Impl &w = *p_;
    if (w.phase == Impl::Phase::Linger)
        return "walk_graph: waiting to decide node_unresolved_live";
    return "walk_graph: waiting for " + w.why + " (" + exp_name(w.pend.exp) + ")";
}

const std::vector<std::string> &Walker::failures() const {
    return p_->failures;
}
const std::vector<std::string> &Walker::warnings() const {
    return p_->warnings;
}
const std::vector<std::string> &Walker::files() const {
    return p_->files;
}
const WalkSummary &Walker::summary() const {
    return p_->sum;
}
std::string Walker::report_name() const {
    return p_->report_name();
}

char *Walker::report_json(Ctx &ctx) const {
    const Impl &w = *p_;
    const Screen *s = w.scr(ctx);
    auto id = [&](int n) { return w.node_id(ctx, n); };
    cJSON *root = cJSON_CreateObject();
    if (!root)
        return nullptr;
    cJSON_AddStringToObject(root, "format", "fgp-walk-report");
    cJSON_AddNumberToObject(root, "version", 1);
    cJSON_AddStringToObject(root, "profile", w.profile.c_str());
    if (w.screen_id.empty())
        cJSON_AddNullToObject(root, "screen");
    else
        cJSON_AddStringToObject(root, "screen", w.screen_id.c_str());
    if (w.start_node >= 0)
        cJSON_AddStringToObject(root, "start", id(w.start_node).c_str());
    else
        cJSON_AddNullToObject(root, "start");
    cJSON_AddBoolToObject(root, "ok", w.sum.ok);
    cJSON_AddBoolToObject(root, "aborted", w.aborted);
    cJSON *opt = cJSON_AddObjectToObject(root, "options");
    cJSON_AddBoolToObject(opt, "frames", w.args.frames);
    cJSON_AddStringToObject(opt, "activate", w.args.activate_safe ? "safe" : "none");
    cJSON_AddStringToObject(opt, "lists", w.args.list_runs ? "run" : "node");
    cJSON *safe = cJSON_AddArrayToObject(opt, "safe");
    for (const std::string &n : w.args.safe)
        cJSON_AddItemToArray(safe, cJSON_CreateString(n.c_str()));

    cJSON *sm = cJSON_AddObjectToObject(root, "summary");
    const WalkSummary &u = w.sum;
    cJSON_AddNumberToObject(sm, "nodes", u.nodes);
    cJSON_AddNumberToObject(sm, "visited", u.visited);
    cJSON_AddNumberToObject(sm, "absent", u.absent);
    cJSON_AddNumberToObject(sm, "edges", u.edges);
    cJSON_AddNumberToObject(sm, "edges_ok", u.edges_ok);
    cJSON_AddNumberToObject(sm, "edges_failed", u.edges_failed);
    cJSON_AddNumberToObject(sm, "edges_skipped", u.edges_skipped);
    cJSON_AddNumberToObject(sm, "activations", u.activations);
    cJSON_AddNumberToObject(sm, "activations_ok", u.activations_ok);
    cJSON_AddNumberToObject(sm, "validation_errors", u.validation_errors);
    cJSON_AddNumberToObject(sm, "validation_warnings", u.validation_warnings);
    cJSON_AddNumberToObject(sm, "presses", u.presses);
    cJSON_AddNumberToObject(sm, "duration_ms", static_cast<double>(w.end_us - w.start_us) / 1000.0);

    cJSON *val = cJSON_AddArrayToObject(root, "validation");
    for (const focus::Finding &f : w.validation.findings) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "code", focus::check_name(f.check));
        cJSON_AddStringToObject(o, "severity",
                                f.severity() == focus::Severity::Error ? "error" : "warning");
        cJSON_AddStringToObject(o, "origin", f.origin.c_str());
        cJSON_AddStringToObject(o, "path", f.path.c_str());
        cJSON_AddStringToObject(o, "message", f.message.c_str());
        cJSON_AddItemToArray(val, o);
    }

    cJSON *ns = cJSON_AddArrayToObject(root, "nodes");
    for (size_t i = 0; s && i < w.nodes.size(); ++i) {
        const NodeRec &n = w.nodes[i];
        if (!n.focusable)
            continue;
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "id", s->nodes[i].id.c_str());
        cJSON_AddStringToObject(o, "type", focus::node_type_name(s->nodes[i].type));
        cJSON_AddBoolToObject(o, "present", n.ever_present);
        cJSON_AddBoolToObject(o, "visited", n.visited);
        auto tri = [&](const char *k, int v) {
            if (v < 0)
                cJSON_AddNullToObject(o, k);
            else
                cJSON_AddBoolToObject(o, k, v != 0);
        };
        tri("cursor_inside", n.visited ? n.cursor_ok : -1);
        tri("hovered", n.visited ? n.hovered_ok : -1);
        if (n.frame.empty())
            cJSON_AddNullToObject(o, "frame");
        else
            cJSON_AddStringToObject(o, "frame", n.frame.c_str());
        if (!n.unreached_why.empty())
            cJSON_AddStringToObject(o, "unreached", n.unreached_why.c_str());
        cJSON_AddItemToArray(ns, o);
    }

    cJSON *es = cJSON_AddArrayToObject(root, "edges");
    for (const EdgeRec &e : w.edges) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "from", id(e.from).c_str());
        cJSON_AddStringToObject(o, "dir", kActName[e.act]);
        cJSON_AddStringToObject(o, "edge", e.edge_text.c_str());
        cJSON_AddStringToObject(o, "kind", e.kind.c_str());
        const char *status = e.skipped ? "skipped" : (e.ok ? "ok" : "failed");
        cJSON_AddStringToObject(o, "status", status);
        if (!e.skipped) {
            cJSON_AddStringToObject(o, "expect", exp_name(e.exp));
            cJSON_AddStringToObject(o, "input", e.input.c_str());
            cJSON *ex = cJSON_AddArrayToObject(o, "expected");
            for (int n : e.expected)
                cJSON_AddItemToArray(ex, cJSON_CreateString(id(n).c_str()));
            if (e.actual >= 0)
                cJSON_AddStringToObject(o, "actual", id(e.actual).c_str());
            else
                cJSON_AddNullToObject(o, "actual");
            cJSON_AddBoolToObject(o, "bumped", e.bumped);
            cJSON_AddNumberToObject(o, "ms", e.ms);
            if (e.has_value) {
                cJSON_AddNumberToObject(o, "value_before", e.value_before);
                cJSON_AddNumberToObject(o, "value_after", e.value_after);
            }
        }
        if (!e.message.empty())
            cJSON_AddStringToObject(o, "message", e.message.c_str());
        cJSON_AddItemToArray(es, o);
    }

    cJSON *as = cJSON_AddArrayToObject(root, "activations");
    for (const ActRec &a : w.acts) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "node", id(a.node).c_str());
        cJSON_AddBoolToObject(o, "ok", a.ok);
        cJSON_AddStringToObject(o, "left_to", a.left_to.c_str());
        cJSON_AddStringToObject(o, "returned_to", a.returned_to.c_str());
        if (a.frame.empty())
            cJSON_AddNullToObject(o, "frame");
        else
            cJSON_AddStringToObject(o, "frame", a.frame.c_str());
        if (!a.message.empty())
            cJSON_AddStringToObject(o, "message", a.message.c_str());
        cJSON_AddItemToArray(as, o);
    }

    cJSON *fs = cJSON_AddArrayToObject(root, "failures");
    for (const std::string &f : w.failures)
        cJSON_AddItemToArray(fs, cJSON_CreateString(f.c_str()));
    cJSON *ws = cJSON_AddArrayToObject(root, "warnings");
    for (const std::string &f : w.warnings)
        cJSON_AddItemToArray(ws, cJSON_CreateString(f.c_str()));

    char *text = print_json_malloc(root, true);
    cJSON_Delete(root);
    return text;
}

} // namespace harness
} // namespace fgp
