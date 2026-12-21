/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Focus runtime: the `focus` module. See runtime.h. */

#include "focus/runtime.h"

#include "context/context.h"
#include "focus/fallback.h"
#include "focus/module.h"
#include "focus/ui.h"
#include "input/bindings.h"
#include "overlay/drawlist.h"
#include "pointer/arbiter.h"
#include "pointer/driver.h"
#include "tuning/tunables.h"
#include "widgets/libscreens.h"

#include "cJSON.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <new>
#include <set>
#include <string>
#include <vector>

namespace fgp {
namespace focus {

namespace {

constexpr double kUsPerMs = 1000.0;

struct Tgt {
    int node = -1;
    int item = -1;
    bool ok() const { return node >= 0; }
};

/* Session memory of one screen (UX §3.3), by node and region id so it survives a recompile. */
struct Memo {
    std::string node;
    int32_t identity = -1;
    int item = -1;
    std::map<std::string, std::pair<std::string, int32_t>> regions; /* region -> node, identity */
    std::map<std::string, std::pair<int32_t, int>> lists;           /* list -> identity, row */
};

/* The scroll a list made last: if the next one in the same direction finds the identity set
   unchanged, that scroll changed nothing and the list is at its true end. */
struct ScrollPend {
    bool set = false;
    int list = -1;
    Dir dir = Dir::Down;
    uint32_t sig = 0;
};

/* Repeated presses of one direction over "computed" edges: the targets landed on so far are
   skipped, so the run visits every member of the ring before it repeats one (UX §4.17). */
struct Streak {
    bool on = false;
    Dir dir = Dir::Up;
    int node = -1, item = -1; /* where the last computed move landed */
    std::vector<std::pair<int, int32_t>> seen;
};

/* An adjuster step whose effect is checked through its value_query once the engine had it. */
struct AdjPend {
    bool set = false;
    int node = -1;
    int32_t identity = -1;
    int32_t before = 0;
    Dir dir = Dir::Right;
    int ticks = 0;
};

/* Ticks an injected adjuster key or click gets before its value is compared (the engine reads
   injected input on its next poll). Mechanics, not feel. */
constexpr int kAdjustSettleTicks = 2;
/* Ticks a tab's content gets to appear after the tab was clicked (LB/RB onto a tab region). */
constexpr int kTabSettleTicks = 10;

struct Frame {
    std::string screen_id;
    const Screen *screen = nullptr;
    int32_t window_id = -1;
    std::string memory_key;
    bool entered = false;
    bool restore = false; /* uncovered by a pop: put the cursor back on its focus */
    int node = -1, item = -1;
    int32_t identity = -1;
    bool pinned = false; /* after a scroll: keep the row, not the identity */
    ScrollPend scroll;
    Streak streak;
    AdjPend adj;
    uint64_t hold_since = 0; /* press time of the direction being held (adjuster acceleration) */
    std::string hold_action;
    fgp_rect last_rect{0, 0, 0, 0};
    std::vector<std::pair<int, int32_t>> region_mem; /* per region: node, identity */
    std::map<int, std::pair<int32_t, int>> list_mem; /* list node -> identity, item */
    uint64_t entry_until = 0, reply_until = 0;
    bool reply_seen = false;
    std::vector<int32_t> reply_set;
    int pending_region = -1;
    int pending_ticks = 0;
    int request_node = -1, request_item = -1;
    int request_scroll = -1; /* list node a module asked to scroll (request_scroll) */
    Dir request_scroll_dir = Dir::Down;
    int request_scroll_clicks = 1;
};

/* This tick's resolution of the top frame. */
struct Live {
    UiState ui;
    int window = -1;
    std::vector<Resolved> res;
    std::vector<int32_t> ids; /* per res: the identity focus is tracked by */
    std::vector<std::vector<int>> by_node;
};

enum class Op { Click, Right, Hold, Place, Drag, Press, Move, Release };
struct PtrOp {
    Op op;
    int32_t x, y;
    int32_t x2 = 0, y2 = 0; /* Drag: where the button is released */
};

enum class Mode { Off, Graph, Fallback };

/* Hold A (nav.hold_menu, V01): the engine's own press-and-hold menu, driven with the held
   pointer. */
struct HoldMenuSt {
    bool held = false;    /* the pointer is (being) held on the element */
    bool restore = false; /* prepare ran: restore once the screen is back on top */
    const Screen *screen = nullptr;
    size_t depth = 0; /* stack depth of the frame it was opened on */
    int node = -1;
    int32_t x = 0, y = 0; /* the press point */
    int32_t dy = 0;       /* where the held pointer is now, relative to the press */
};

/* A menu: activation (item wheel verb): the engine's press-and-hold menu, opened with the held
   pointer, stepped to the verb's icon and released there (menu_pick_tick). */
struct MenuPickSt {
    bool active = false;
    bool opened = false;     /* the engine reported its menu open */
    bool cancelling = false; /* timed out: heading for the last icon (Cancel) */
    const Screen *screen = nullptr;
    size_t depth = 0;
    int node = -1;
    int32_t x = 0, y = 0, dy = 0; /* press point; the held pointer's offset from it */
    int32_t target = 0;           /* icon index to release on */
    std::string hl;               /* hold_menu.highlight query prefix (.count, .index) */
    uint64_t deadline_us = 0;
    int settle = 0; /* ticks left before the index is read again after a move */
};

/* The target an item wheel opened on (wheel_target) and the verb picked there (run_wheel_verb). */
struct WheelSrc {
    bool set = false;
    const Screen *screen = nullptr;
    size_t depth = 0;
    int node = -1, item = -1;
    int32_t identity = -1;
    uint32_t token = 0;
    std::string pending;   /* verb id to run at the next tick */
    bool activate = false; /* request_activate: the focused node's A at the next tick */
};

/* Ticks a menu step gets before the engine's highlighted icon is read again (the engine reads
   the moved pointer on its next poll). Mechanics, not feel. */
constexpr int kMenuStepSettleTicks = 2;

struct State {
    uint32_t graph_gen = 0;
    std::vector<Frame> stack;
    std::map<std::string, Memo> memory;
    Ladder ladder;
    Mode mode = Mode::Off;
    Live live;
    bool live_ok = false;
    std::deque<PtrOp> ops;
    bool had_pad = false;
    std::set<std::string> warned;
    uint32_t bumps = 0;        /* nav.bump events emitted (the live walker counts them) */
    uint32_t text_scrolls = 0; /* steps of a screen's text scroll (RS, LT/RT) */
    /* on-screen keyboard seam (runtime.h) */
    OskProvider osk;
    bool osk_on = false;
    size_t osk_depth = 0; /* stack depth of the frame the keyboard was opened for */
    std::string osk_screen, osk_node;
    TextInput text_input; /* the engine's text entry (FGP_N_TEXT_INPUT_BEGIN / END) */
    HoldMenuSt hm;
    MenuPickSt mp;
    WheelSrc wheel;
    uint32_t wheel_tokens = 0;
    bool scroll_failed = false; /* the last request_scroll found no control or the true end */
};

const char *mode_name(Mode m) {
    return m == Mode::Graph ? "graph" : (m == Mode::Fallback ? "fallback" : "off");
}

overlay::NudgeDir nudge_dir(Dir d) {
    switch (d) {
    case Dir::Up:
    case Dir::PageUp:
        return overlay::NudgeDir::Up;
    case Dir::Down:
    case Dir::PageDown:
        return overlay::NudgeDir::Down;
    case Dir::Left:
        return overlay::NudgeDir::Left;
    case Dir::Right:
        return overlay::NudgeDir::Right;
    }
    return overlay::NudgeDir::Up;
}

/* Geometric direction of a (possibly page) direction. */
Dir plane_dir(Dir d) {
    return d == Dir::PageUp ? Dir::Up : (d == Dir::PageDown ? Dir::Down : d);
}

bool backward(Dir d) {
    return d == Dir::Up || d == Dir::Left || d == Dir::PageUp;
}

void emit_json(Ctx &ctx, cJSON *o) {
    char *s = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    if (s) {
        emit_event(ctx, s);
        cJSON_free(s);
    }
}

cJSON *rect_json(const fgp_rect &r) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "x", r.x);
    cJSON_AddNumberToObject(o, "y", r.y);
    cJSON_AddNumberToObject(o, "w", r.w);
    cJSON_AddNumberToObject(o, "h", r.h);
    return o;
}

uint32_t hash_ids(const std::vector<int32_t> &ids) {
    uint32_t h = 0;
    for (int32_t v : ids)
        h = h * 31u + static_cast<uint32_t>(v) + 1u; /* order-sensitive signature */
    return h;
}

/* Does any branch of the entry rule enter by memory? */
bool uses_memory(const Entry &e) {
    if (e.kind == Entry::Memory)
        return true;
    if (e.kind != Entry::RuleKind)
        return false;
    return (e.then_entry && uses_memory(*e.then_entry)) ||
           (e.else_entry && uses_memory(*e.else_entry));
}

bool in_ui_context(Ctx &ctx) {
    int ui = context::find(ctx, "ui");
    if (ui < 0)
        return false;
    for (int c : context::chain(ctx))
        if (c == ui)
            return true;
    return false;
}

/* A frame lives as long as its window exists. A hidden window still does: the engine hides a
   screen while it runs a child screen in a window of its own (the main menu under Preferences)
   and shows it again afterwards, and that return is a restore (UX §3.6), not a fresh entry.
   Only a destroyed window ends the frame; a re-created one is entered anew (UX §3.3). */
bool window_exists(const UiState &ui, int32_t id) {
    for (const UiWindow &w : ui.windows)
        if (w.win.window_id == id)
            return true;
    return false;
}

/* One tick's work on the context's state. */
class Rt {
public:
    Rt(Ctx &c, State &s) : ctx(c), st(s), L(s.live) {}

    void tick();

    Ctx &ctx;
    State &st;
    Live &L;

    /* ---- frame helpers ---- */
    Frame &top() { return st.stack.back(); }
    const Screen &scr() { return *top().screen; }
    const Node &node(int i) { return scr().nodes[static_cast<size_t>(i)]; }
    int nodes() { return static_cast<int>(scr().nodes.size()); }

    void warn_once(const std::string &key, const std::string &msg) {
        if (st.warned.insert(key).second)
            logf(ctx, FGP_LOG_WARN, "focus: %s", msg.c_str());
    }

    /* ---- stack ---- */
    void leave_all();
    bool sync_stack(const GraphSet *set);
    void push(const Screen *s, int32_t window_id);
    std::string memory_key_for(const Entry &e);

    /* ---- resolution ---- */
    void resolve();
    int count(int n) {
        return n >= 0 && n < static_cast<int>(L.by_node.size())
                   ? static_cast<int>(L.by_node[static_cast<size_t>(n)].size())
                   : 0;
    }
    int res_at(Tgt t) {
        if (t.node < 0 || t.node >= static_cast<int>(L.by_node.size()))
            return -1;
        const std::vector<int> &v = L.by_node[static_cast<size_t>(t.node)];
        if (v.empty())
            return -1;
        if (!node(t.node).is_list())
            return v[0];
        if (t.item < 0 || t.item >= static_cast<int>(v.size()))
            return -1;
        return v[static_cast<size_t>(t.item)];
    }
    bool usable(int ri) {
        if (ri < 0)
            return false;
        const Resolved &r = L.res[static_cast<size_t>(ri)];
        return !r.disabled && node(r.node).focusable();
    }
    bool valid(Tgt t) { return t.ok() && usable(res_at(t)); }
    Tgt cur() { return Tgt{top().node, top().item}; }
    Tgt of_res(int ri) {
        const Resolved &r = L.res[static_cast<size_t>(ri)];
        return Tgt{r.node, node(r.node).is_list() ? r.item : -1};
    }

    /* ---- targets ---- */
    Tgt land_node(int n, Dir d, int hops);
    Tgt target_of_edge(const Edge &e, Dir d, int hops);
    Tgt list_memory(int n);
    Tgt list_by_identity(int n, int32_t identity);
    Tgt list_nearest(int n);
    Tgt region_land(int r);
    Tgt nearest(Dir d);
    std::vector<int> ring_res(int from_node);
    Tgt computed(Dir d);
    Tgt wrap(Dir d);
    Tgt first_usable();

    /* ---- focus ---- */
    void set_focus(Tgt t, bool run_on_focus);
    void remember();
    void place_cursor();
    void enter();
    void keep_valid();
    void rehome();
    bool eval_rule(const Rule &r, int32_t arg);
    bool eval_rule(const Rule &r) {
        return eval_rule(r, r.arg_code && !st.stack.empty() ? rule_arg(r, cur()) : r.arg);
    }
    bool target_code(Tgt t, int32_t *out);
    int32_t rule_arg(const Rule &r, Tgt t);

    /* ---- actions ---- */
    void handle(const std::string &a, bindings::Phase p);
    void move(Dir d);
    void page(Dir d);
    void apply_edge(const Edge &e, Dir d);
    bool try_scroll(int list, Dir d, bool pin = true, int line_clicks = 1);
    void adjust(int32_t n, Dir d);
    void check_adjust();
    int32_t step_mult = 1; /* adjuster acceleration of the action being handled */
    void region_step(int step);
    void back(const Back &b);
    /* false only for a lib: activation that changed nothing */
    bool act(const Activation &a, Tgt t);
    void bump(Dir d, const char *dir_name_override = nullptr);
    bool open_osk(Tgt t, bool auto_opened);
    void osk_tick(bool stack_changed);
    void osk_end(bool by_runtime);
    void guards();
    void hold_menu(bindings::Phase p);
    void hold_menu_tick();
    void start_menu_pick(const Activation &a, Tgt t);
    void menu_pick_tick();
    void run_pending_wheel_verb();
    void flush_ops();
    void draw();
};

/* ---- stack ------------------------------------------------------------------------------ */

void Rt::leave_all() {
    osk_end(true);
    st.hm = HoldMenuSt(); /* out of the UI: no menu is held, nothing to restore */
    st.mp = MenuPickSt();
    st.wheel = WheelSrc();
    st.stack.clear();
    st.live_ok = false;
    st.ops.clear();
    if (st.ladder.active())
        st.ladder.leave();
}

std::string Rt::memory_key_for(const Entry &e) {
    const Entry *p = &e;
    while (p) {
        if (p->kind == Entry::Memory) {
            if (p->memory_key.empty() || !ctx.host.query_int)
                return std::string();
            int32_t v = 0;
            if (ctx.host.query_int(ctx.host.user, p->memory_key.c_str(), 0, &v) != 1)
                v = -1;
            return "|" + std::to_string(v);
        }
        if (p->kind != Entry::RuleKind)
            return std::string();
        p = eval_rule(p->rule) ? p->then_entry.get() : p->else_entry.get();
    }
    return std::string();
}

void Rt::push(const Screen *s, int32_t window_id) {
    Frame f;
    f.screen_id = s->id;
    f.screen = s;
    f.window_id = window_id;
    f.region_mem.assign(s->regions.size(), std::make_pair(-1, -1));
    st.stack.push_back(f);
    top().memory_key = s->id + memory_key_for(s->entry);
    /* Screens entered by memory get their regions' and lists' memory back too (UX §3.3). */
    auto it = st.memory.find(top().memory_key);
    if (uses_memory(s->entry) && it != st.memory.end()) {
        for (const auto &rm : it->second.regions) {
            int r = s->region_index(rm.first.c_str());
            int n = s->node_index(rm.second.first.c_str());
            if (r >= 0 && n >= 0)
                top().region_mem[static_cast<size_t>(r)] = std::make_pair(n, rm.second.second);
        }
        for (const auto &lm : it->second.lists) {
            int n = s->node_index(lm.first.c_str());
            if (n >= 0 && s->nodes[static_cast<size_t>(n)].is_list())
                top().list_mem[n] = lm.second;
        }
    }
    for (const Guard &g : s->guards) {
        if (g.kind != Guard::EntryGuard)
            continue;
        double ms = tunables::get(ctx, g.tunable.c_str(), 0);
        top().entry_until = ctx.now_us + static_cast<uint64_t>(ms * kUsPerMs);
    }
    bool overrides = !s->bindings.empty();
    for (const Node &n : s->nodes)
        overrides = overrides || !n.bindings.empty();
    if (overrides)
        warn_once("bindings:" + s->id, "screen '" + s->id +
                                           "': per-screen and per-node `bindings` overrides are "
                                           "not applied yet (the context bindings stay in force)");
    logf(ctx, FGP_LOG_DEBUG, "focus: push '%s' (window %d, depth %d)", s->id.c_str(), window_id,
         static_cast<int>(st.stack.size()));
}

/* Returns true when the stack (or graph/fallback mode) changed. */
bool Rt::sync_stack(const GraphSet *set) {
    int wi = -1;
    const Screen *s = set ? find_screen(*set, L.ui, &wi) : nullptr;
    const Mode before = st.mode;
    bool changed = false;
    if (s) {
        const int32_t wid = L.ui.windows[static_cast<size_t>(wi)].win.window_id;
        int k = -1;
        for (int i = static_cast<int>(st.stack.size()) - 1; i >= 0; --i)
            if (st.stack[static_cast<size_t>(i)].screen_id == s->id) {
                k = i;
                break;
            }
        if (k >= 0) {
            while (static_cast<int>(st.stack.size()) > k + 1) {
                logf(ctx, FGP_LOG_DEBUG, "focus: pop '%s'", top().screen_id.c_str());
                st.stack.pop_back();
                changed = true;
            }
            /* Uncovered by a pop, or back from an unmapped (fallback) screen: the frame keeps
               its focus and the cursor goes back to it. */
            if (changed || before != Mode::Graph)
                top().restore = true;
            top().window_id = wid;
        } else {
            push(s, wid);
            changed = true;
        }
        /* Frames below the top whose window was destroyed are gone for good. */
        for (size_t i = st.stack.size() - 1; i-- > 0;)
            if (!window_exists(L.ui, st.stack[i].window_id))
                st.stack.erase(st.stack.begin() + static_cast<std::ptrdiff_t>(i));
        L.window = wi;
        st.mode = Mode::Graph;
        if (st.ladder.active())
            st.ladder.leave();
    } else {
        /* Unmapped top scope: frames stay underneath while their windows exist (hidden too). */
        for (size_t i = st.stack.size(); i-- > 0;)
            if (!window_exists(L.ui, st.stack[i].window_id))
                st.stack.erase(st.stack.begin() + static_cast<std::ptrdiff_t>(i));
        st.mode = Mode::Fallback;
    }
    return changed || before != st.mode;
}

/* ---- resolution --------------------------------------------------------------------------- */

void Rt::resolve() {
    const Screen &s = scr();
    resolve_nodes(s, L.ui, L.window, ctx.host.query_int, ctx.host.user, &L.res);
    L.by_node.assign(s.nodes.size(), std::vector<int>());
    L.ids.assign(L.res.size(), -1);
    for (size_t i = 0; i < L.res.size(); ++i) {
        const Resolved &r = L.res[i];
        const Node &n = s.nodes[static_cast<size_t>(r.node)];
        L.by_node[static_cast<size_t>(r.node)].push_back(static_cast<int>(i));
        int32_t id = r.identity;
        if (r.item >= 0 && !n.item_key.empty() && ctx.host.query_int) {
            int32_t v = 0;
            if (ctx.host.query_int(ctx.host.user, n.item_key.c_str(), r.identity, &v) == 1)
                id = v;
        }
        L.ids[i] = id;
    }
    st.live_ok = true;
}

/* ---- targets ------------------------------------------------------------------------------ */

Tgt Rt::first_usable() {
    for (size_t i = 0; i < L.res.size(); ++i)
        if (usable(static_cast<int>(i)))
            return of_res(static_cast<int>(i));
    return Tgt();
}

Tgt Rt::list_by_identity(int n, int32_t identity) {
    const int c = count(n);
    for (int i = 0; i < c; ++i) {
        int ri = L.by_node[static_cast<size_t>(n)][static_cast<size_t>(i)];
        if (L.ids[static_cast<size_t>(ri)] == identity && usable(ri))
            return Tgt{n, i};
    }
    return Tgt();
}

Tgt Rt::list_memory(int n) {
    const int c = count(n);
    auto it = top().list_mem.find(n);
    if (it != top().list_mem.end()) {
        Tgt t = list_by_identity(n, it->second.first);
        if (t.ok())
            return t;
        if (c > 0) {
            Tgt k{n, std::min(std::max(it->second.second, 0), c - 1)};
            if (valid(k))
                return k;
        }
    }
    for (int i = 0; i < c; ++i)
        if (valid(Tgt{n, i}))
            return Tgt{n, i};
    return Tgt();
}

Tgt Rt::list_nearest(int n) {
    int ri = res_at(cur());
    if (ri < 0)
        return list_memory(n);
    int32_t x, y;
    rect_center(L.res[static_cast<size_t>(ri)].rect, &x, &y);
    Tgt best;
    int32_t best_d = 0;
    const int c = count(n);
    for (int i = 0; i < c; ++i) {
        int r = L.by_node[static_cast<size_t>(n)][static_cast<size_t>(i)];
        if (!usable(r))
            continue;
        int32_t cx, cy;
        rect_center(L.res[static_cast<size_t>(r)].rect, &cx, &cy);
        int32_t d = std::abs(cy - y);
        if (!best.ok() || d < best_d)
            best = Tgt{n, i}, best_d = d;
    }
    return best;
}

Tgt Rt::land_node(int n, Dir d, int hops) {
    if (n < 0 || n >= nodes() || hops > nodes())
        return Tgt();
    const Node &nd = node(n);
    if (!nd.focusable())
        return Tgt();
    if (nd.is_list()) {
        if (count(n) == 0)
            return target_of_edge(nd.empty_fallback, d, hops + 1);
        Tgt t = list_memory(n);
        if (t.ok())
            return t;
    } else if (valid(Tgt{n, -1})) {
        return Tgt{n, -1};
    }
    if (nd.fallback >= 0)
        return land_node(nd.fallback, d, hops + 1);
    return Tgt();
}

Tgt Rt::target_of_edge(const Edge &e, Dir d, int hops) {
    switch (e.kind) {
    case EdgeKind::Node:
    case EdgeKind::Exit:
        return land_node(e.target, d, hops);
    case EdgeKind::ListIndex: {
        const int c = count(e.target);
        if (c == 0)
            return land_node(e.target, d, hops);
        int i = e.arg < 0 ? c + e.arg : e.arg;
        i = std::min(std::max(i, 0), c - 1);
        Tgt t{e.target, i};
        return valid(t) ? t : land_node(e.target, d, hops);
    }
    case EdgeKind::ListMemory:
        return land_node(e.target, d, hops);
    case EdgeKind::ListNearest: {
        Tgt t = list_nearest(e.target);
        return t.ok() ? t : land_node(e.target, d, hops);
    }
    case EdgeKind::RegionMemory:
        return region_land(e.target);
    default:
        return Tgt();
    }
}

Tgt Rt::region_land(int r) {
    if (r < 0 || r >= static_cast<int>(scr().regions.size()))
        return Tgt();
    const Region &g = scr().regions[static_cast<size_t>(r)];
    const std::pair<int, int32_t> &m = top().region_mem[static_cast<size_t>(r)];
    /* a tab region lands on its content: a memory that is the tab itself does not count */
    if (m.first >= 0 && m.first != g.tab) {
        Tgt t = node(m.first).is_list() ? list_by_identity(m.first, m.second) : Tgt{m.first, -1};
        if (valid(t))
            return t;
        t = land_node(m.first, Dir::Down, 0);
        if (t.ok())
            return t;
    }
    if (g.entry >= 0) {
        Tgt t = land_node(g.entry, Dir::Down, 0);
        if (t.ok())
            return t;
    }
    for (int n : g.nodes) {
        Tgt t = land_node(n, Dir::Down, 0);
        if (t.ok())
            return t;
    }
    return Tgt();
}

Tgt Rt::nearest(Dir d) {
    int from = res_at(cur());
    fgp_rect fr = from >= 0 ? L.res[static_cast<size_t>(from)].rect : top().last_rect;
    std::vector<fgp_rect> rects;
    std::vector<int> map;
    for (size_t i = 0; i < L.res.size(); ++i) {
        if (static_cast<int>(i) == from || !usable(static_cast<int>(i)))
            continue;
        rects.push_back(L.res[i].rect);
        map.push_back(static_cast<int>(i));
    }
    int k = pick_direction(fr, rects, plane_dir(d), geo_tuning(ctx));
    return k >= 0 ? of_res(map[static_cast<size_t>(k)]) : Tgt();
}

/* The ring a "computed" edge picks from: the resolved targets of the source node's region (in
   the region's declared order), else of the whole screen (file order); list items in row
   order. Same scope as the validator's computed_ring check. */
std::vector<int> Rt::ring_res(int from_node) {
    std::vector<int> out;
    const int r = from_node >= 0 ? node(from_node).region : -1;
    std::vector<int> ns;
    if (r >= 0) {
        ns = scr().regions[static_cast<size_t>(r)].nodes;
    } else {
        for (int i = 0; i < nodes(); ++i)
            ns.push_back(i);
    }
    for (int n : ns)
        if (n >= 0 && n < static_cast<int>(L.by_node.size()) && node(n).focusable())
            for (int ri : L.by_node[static_cast<size_t>(n)])
                out.push_back(ri);
    return out;
}

/* "computed": the nearest ring member that way (§3.6 rung-1 rule), else the next one in ring
   order. Within a run of presses in one direction, members already visited are skipped, so
   holding one direction visits every member (UX §4.17); once all were, the run starts over. */
Tgt Rt::computed(Dir d) {
    Frame &f = top();
    const Tgt from_t = cur();
    const int from = res_at(from_t);
    Streak &k = f.streak;
    if (!k.on || k.dir != d || k.node != from_t.node || k.item != from_t.item) {
        k = Streak();
        k.on = true;
        k.dir = d;
        k.seen.push_back(std::make_pair(from_t.node, f.identity));
    }
    const std::vector<int> ring = ring_res(f.node);
    auto seen = [&](int ri) {
        const std::pair<int, int32_t> key(L.res[static_cast<size_t>(ri)].node,
                                          L.ids[static_cast<size_t>(ri)]);
        return std::find(k.seen.begin(), k.seen.end(), key) != k.seen.end();
    };
    auto pick = [&]() -> int {
        std::vector<fgp_rect> rects;
        std::vector<int> map;
        for (int ri : ring) {
            if (ri == from || !usable(ri) || seen(ri))
                continue;
            rects.push_back(L.res[static_cast<size_t>(ri)].rect);
            map.push_back(ri);
        }
        const fgp_rect fr = from >= 0 ? L.res[static_cast<size_t>(from)].rect : f.last_rect;
        int c = pick_direction(fr, rects, plane_dir(d), geo_tuning(ctx));
        if (c >= 0)
            return map[static_cast<size_t>(c)];
        /* nothing that way: the next member in ring order */
        const int n = static_cast<int>(ring.size());
        int pos = -1;
        for (int i = 0; i < n; ++i)
            if (ring[static_cast<size_t>(i)] == from)
                pos = i;
        for (int j = 1; j <= n; ++j) {
            int ri = ring[static_cast<size_t>(((pos + j) % n + n) % n)];
            if (ri != from && usable(ri) && !seen(ri))
                return ri;
        }
        return -1;
    };
    int ri = pick();
    if (ri < 0) { /* every member visited: a new round */
        k.seen.assign(1, std::make_pair(from_t.node, f.identity));
        ri = pick();
    }
    if (ri < 0)
        return Tgt();
    const Tgt t = of_res(ri);
    k.seen.push_back(std::make_pair(t.node, L.ids[static_cast<size_t>(ri)]));
    k.node = t.node;
    k.item = t.item;
    return t;
}

Tgt Rt::wrap(Dir d) {
    const Node &n = node(top().node);
    if (n.is_list() && top().item >= 0) {
        const int c = count(top().node);
        if (c == 0)
            return Tgt();
        Tgt t{top().node, backward(d) ? c - 1 : 0};
        return valid(t) ? t : Tgt();
    }
    if (n.region >= 0) {
        const std::vector<int> &ns = scr().regions[static_cast<size_t>(n.region)].nodes;
        if (backward(d)) {
            for (size_t i = ns.size(); i-- > 0;) {
                Tgt t = land_node(ns[i], d, 0);
                if (t.ok())
                    return t;
            }
        } else {
            for (int k : ns) {
                Tgt t = land_node(k, d, 0);
                if (t.ok())
                    return t;
            }
        }
    }
    return Tgt();
}

/* ---- focus -------------------------------------------------------------------------------- */

bool Rt::eval_rule(const Rule &r, int32_t arg) {
    int32_t v = 0;
    if (r.condition) {
        uint64_t bit = r.bit;
        if (!bit && !condition_bit(ctx, r.name.c_str(), &bit))
            warn_once("cond:" + r.name, "rule '" + r.text + "': unknown condition");
        v = (bit && (ctx.host_state.conditions & bit)) ? 1 : 0;
    } else if (!ctx.host.query_int ||
               ctx.host.query_int(ctx.host.user, r.name.c_str(), arg, &v) != 1) {
        warn_once("query:" + r.name, "rule '" + r.text + "': the host does not answer query '" +
                                         r.name + "' (taken as 0)");
        v = 0;
    }
    switch (r.op) {
    case Rule::NonZero:
        return v != 0;
    case Rule::Zero:
        return v == 0;
    case Rule::Eq:
        return v == r.value;
    case Rule::Ne:
        return v != r.value;
    case Rule::Lt:
        return v < r.value;
    case Rule::Le:
        return v <= r.value;
    case Rule::Gt:
        return v > r.value;
    case Rule::Ge:
        return v >= r.value;
    }
    return false;
}

/* The element code of a target: list items their slot's code (the range slot), single element
   nodes the code their bind selects. */
bool Rt::target_code(Tgt t, int32_t *out) {
    const int ri = res_at(t);
    if (ri < 0)
        return false;
    const Resolved &r = L.res[static_cast<size_t>(ri)];
    if (r.item >= 0) {
        *out = r.identity;
        return r.identity >= 0;
    }
    for (const CodeMatch &c : node(t.node).bind.element.codes)
        if (c.set && c.lo >= 0) {
            *out = c.lo;
            return true;
        }
    return false;
}

/* The argument a rule is asked with on target t: (@code) the element code, (n) n, else the
   item's identity on lists (item_key, else its element code) and 0 off them. */
int32_t Rt::rule_arg(const Rule &r, Tgt t) {
    if (r.arg_code) {
        int32_t c = -1;
        return target_code(t, &c) ? c : -1;
    }
    if (!r.arg_set && t.item >= 0) {
        const int ri = res_at(t);
        if (ri >= 0)
            return L.ids[static_cast<size_t>(ri)];
    }
    return r.arg;
}

void Rt::remember() {
    Frame &f = top();
    if (f.node < 0)
        return;
    const Node &n = node(f.node);
    if (n.is_list())
        f.list_mem[f.node] = std::make_pair(f.identity, f.item);
    if (n.region >= 0)
        f.region_mem[static_cast<size_t>(n.region)] = std::make_pair(f.node, f.identity);
    Memo &m = st.memory[f.memory_key];
    m.node = n.id;
    m.identity = f.identity;
    m.item = f.item;
    if (n.is_list())
        m.lists[n.id] = std::make_pair(f.identity, f.item);
    if (n.region >= 0)
        m.regions[scr().regions[static_cast<size_t>(n.region)].id] =
            std::make_pair(n.id, f.identity);
}

void Rt::place_cursor() {
    int ri = res_at(cur());
    if (ri < 0)
        return;
    int32_t x, y;
    rect_center(L.res[static_cast<size_t>(ri)].rect, &x, &y);
    pointer::place(ctx, x, y);
}

void Rt::set_focus(Tgt t, bool run_on_focus) {
    Frame &f = top();
    const int ri = res_at(t);
    const bool moved = f.node != t.node || f.item != t.item;
    f.node = t.node;
    f.item = t.item;
    f.identity = ri >= 0 ? L.ids[static_cast<size_t>(ri)] : -1;
    f.pinned = false;
    if (f.scroll.set && f.scroll.list != t.node)
        f.scroll = ScrollPend(); /* left the list: its end detection starts over */
    if (ri >= 0)
        f.last_rect = L.res[static_cast<size_t>(ri)].rect;
    remember();
    place_cursor();
    if (moved) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "event", "focus");
        cJSON_AddStringToObject(o, "screen", scr().id.c_str());
        cJSON_AddStringToObject(o, "node", node(t.node).id.c_str());
        if (t.item >= 0)
            cJSON_AddNumberToObject(o, "item", t.item);
        emit_json(ctx, o);
    }
    if (run_on_focus && node(t.node).on_focus.kind != ActKind::None)
        act(node(t.node).on_focus, t);
}

void Rt::enter() {
    const Screen &s = scr();
    Tgt t;
    /* Walk the entry rule. */
    const Entry *e = &s.entry;
    while (e && !t.ok()) {
        if (e->kind == Entry::RuleKind) {
            e = eval_rule(e->rule) ? e->then_entry.get() : e->else_entry.get();
            continue;
        }
        if (e->kind == Entry::Memory) {
            auto it = st.memory.find(top().memory_key);
            if (it != st.memory.end()) {
                int n = s.node_index(it->second.node.c_str());
                if (n >= 0 && node(n).is_list()) {
                    t = list_by_identity(n, it->second.identity);
                    if (!t.ok() && count(n) > 0) {
                        Tgt k{n, std::min(std::max(it->second.item, 0), count(n) - 1)};
                        t = valid(k) ? k : Tgt();
                    }
                } else if (n >= 0 && valid(Tgt{n, -1})) {
                    t = Tgt{n, -1};
                }
            }
        }
        if (!t.ok()) {
            Tgt k = target_of_edge(e->target, Dir::Down, 0);
            /* the entry node itself must be present and enabled; its own fallback does not
               apply here, the screen's chain does */
            if (k.ok() && (e->target.kind != EdgeKind::Node || k.node == e->target.target))
                t = k;
        }
        break;
    }
    for (size_t i = 0; !t.ok() && i < s.fallback_chain.size(); ++i)
        t = land_node(s.fallback_chain[i], Dir::Down, 0);
    if (!t.ok())
        t = first_usable();
    if (!t.ok())
        return; /* nothing resolved yet: retry next tick */
    top().entered = true;
    set_focus(t, true);
}

void Rt::rehome() {
    Frame &f = top();
    const Node &n = node(f.node);
    Tgt t;
    if (n.is_list() && count(f.node) == 0)
        t = target_of_edge(n.empty_fallback, Dir::Down, 0);
    if (!t.ok() && n.fallback >= 0)
        t = land_node(n.fallback, Dir::Down, 0);
    for (size_t i = 0; !t.ok() && i < scr().fallback_chain.size(); ++i)
        t = land_node(scr().fallback_chain[i], Dir::Down, 0);
    if (!t.ok())
        t = nearest(Dir::Down);
    if (!t.ok())
        t = first_usable();
    if (t.ok())
        set_focus(t, false);
}

void Rt::keep_valid() {
    Frame &f = top();
    const bool busy = pointer::busy(ctx);
    if (f.request_node >= 0) {
        Tgt t = node(f.request_node).is_list()
                    ? (f.request_item >= 0 ? Tgt{f.request_node, f.request_item}
                                           : land_node(f.request_node, Dir::Down, 0))
                    : Tgt{f.request_node, -1};
        f.request_node = -1;
        if (valid(t))
            set_focus(t, true);
    }
    if (f.pending_region >= 0 && !busy) {
        const int r = f.pending_region;
        const Region &g = scr().regions[static_cast<size_t>(r)];
        Tgt t = region_land(r);
        /* the content may take a few engine frames after the tab's click */
        if (t.ok() && t.node == g.tab && ++f.pending_ticks < kTabSettleTicks)
            t = Tgt();
        else
            f.pending_region = -1;
        if (t.ok() && f.node == g.tab) {
            set_focus(t, true);
            return;
        }
    }
    const Node &n = node(f.node);
    if (n.is_list()) {
        const int c = count(f.node);
        if (f.pinned && c > 0) {
            f.item = std::min(std::max(f.item, 0), c - 1);
            f.identity = L.ids[static_cast<size_t>(res_at(cur()))];
            if (!busy)
                f.pinned = false;
            remember();
            if (usable(res_at(cur())))
                return;
        } else {
            Tgt t = list_by_identity(f.node, f.identity);
            if (t.ok()) {
                const bool row_moved = f.item != t.item;
                f.item = t.item;
                f.last_rect = L.res[static_cast<size_t>(res_at(t))].rect;
                if (row_moved && !busy) {
                    remember();
                    place_cursor(); /* refilled or scrolled: the cursor follows the item */
                }
                return;
            }
        }
        if (busy)
            return;
        if (c > 0) {
            Tgt k{f.node, std::min(std::max(f.item, 0), c - 1)};
            if (valid(k)) {
                set_focus(k, false);
                return;
            }
        }
        rehome();
        return;
    }
    if (valid(cur())) {
        f.last_rect = L.res[static_cast<size_t>(res_at(cur()))].rect;
        return;
    }
    if (!busy)
        rehome();
}

/* ---- actions ------------------------------------------------------------------------------ */

void Rt::bump(Dir d, const char *dir_override) {
    ++st.bumps;
    if (overlay::OverlayState *ov = overlay::state(ctx))
        if (!dir_override)
            ov->frame.nudge(nudge_dir(d), ctx.now_us);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "event", "nav.bump");
    cJSON_AddStringToObject(o, "screen", scr().id.c_str());
    cJSON_AddStringToObject(o, "node", top().node >= 0 ? node(top().node).id.c_str() : "");
    cJSON_AddStringToObject(o, "dir", dir_override ? dir_override : dir_name(d));
    emit_json(ctx, o);
}

bool Rt::act(const Activation &a, Tgt t) {
    switch (a.kind) {
    case ActKind::None:
        return true;
    case ActKind::OpenOsk:
        if (open_osk(t, false))
            return true;
        /* no keyboard: click the field, a physical keyboard still types into it */
        /* fall through */
    case ActKind::Click:
    case ActKind::RightClick:
    case ActKind::HoldClick: {
        int ri = a.target >= 0
                     ? (count(a.target) ? L.by_node[static_cast<size_t>(a.target)][0] : -1)
                     : res_at(t);
        if (ri < 0) {
            logf(ctx, FGP_LOG_DEBUG, "focus: activation target not on screen");
            return true;
        }
        int32_t x, y;
        rect_center(L.res[static_cast<size_t>(ri)].rect, &x, &y);
        const Op op = a.kind == ActKind::RightClick
                          ? Op::Right
                          : (a.kind == ActKind::HoldClick ? Op::Hold : Op::Click);
        st.ops.push_back(PtrOp{op, x, y});
        return true;
    }
    case ActKind::Drag: {
        int src = res_at(t);
        int dst =
            a.target >= 0 && count(a.target) ? L.by_node[static_cast<size_t>(a.target)][0] : -1;
        if (src < 0 || dst < 0) {
            logf(ctx, FGP_LOG_DEBUG, "focus: drag source or drop target not on screen");
            return true;
        }
        PtrOp o{Op::Drag, 0, 0, 0, 0};
        rect_center(L.res[static_cast<size_t>(src)].rect, &o.x, &o.y);
        rect_center(L.res[static_cast<size_t>(dst)].rect, &o.x2, &o.y2);
        st.ops.push_back(o);
        return true;
    }
    case ActKind::Focus: {
        /* lands like an edge to <node> (list memory, fallback) and runs its on_focus */
        const Tgt nt = land_node(a.target, Dir::Right, 0);
        if (!nt.ok()) {
            logf(ctx, FGP_LOG_DEBUG, "focus: focus target not on screen");
            return true;
        }
        set_focus(nt, true);
        return true;
    }
    case ActKind::Key: {
        int32_t k = a.key >= 0 ? a.key : ctx.host.resolve_key(ctx.host.user, a.arg.c_str());
        if (k < 0) {
            warn_once("key:" + a.arg, "the host does not know key '" + a.arg + "'");
            return true;
        }
        ctx.host.inject_key(ctx.host.user, k, 1);
        ctx.host.inject_key(ctx.host.user, k, 0);
        return true;
    }
    case ActKind::Host:
    case ActKind::Cmd: {
        std::string text = (a.kind == ActKind::Host ? "host:" : "cmd:") + a.arg;
        std::string err;
        if (!bindings::run_text(ctx, text.c_str(), &err))
            warn_once("run:" + text, text + ": " + err);
        return true;
    }
    case ActKind::Lib:
        /* library-drawn screens (widgets/libscreens.h): handled here, never by the engine */
        return libscreens::run(ctx, a.arg);
    case ActKind::If: {
        /* the item's identity (item_key, else its element code) when the rule names no arg;
           (@code): the target's element code */
        const Activation &b = a.seq[eval_rule(a.rule, rule_arg(a.rule, t)) ? 0 : 1];
        return act(b, t);
    }
    case ActKind::Menu:
        start_menu_pick(a, t);
        return true;
    case ActKind::Seq: {
        bool any = false;
        for (const Activation &s : a.seq)
            any = act(s, t) || any;
        return any;
    }
    }
    return true;
}

/* One scroll step of `list` in direction d through its scroll control: the page control for a
   page direction if there is one, else the line control (clicked visible rows - 1 times for a
   page). pin: focus keeps its row (nav moves at the visible end); RS scrolling (pin = false)
   lets focus follow its item and clamps it to the visible rows instead. line_clicks: clicks
   of the line control for a line direction (request_scroll). false: no enabled control, or
   the last scroll that way changed nothing (the true end; needs item_key). */
bool Rt::try_scroll(int list, Dir d, bool pin, int line_clicks) {
    if (list < 0 || !node(list).is_list())
        return false;
    const Node &ln = node(list);
    const Dir wants[] = {d, plane_dir(d)}; /* a page control, else the line control */
    int ctrl = -1;
    Dir got = d;
    for (const Dir want : wants) {
        if (ctrl >= 0)
            break;
        for (int c : ln.scroll_controls) {
            if (node(c).bind.role != want || count(c) == 0)
                continue;
            int ri = L.by_node[static_cast<size_t>(c)][0];
            if (!L.res[static_cast<size_t>(ri)].disabled) {
                ctrl = ri;
                got = want;
                break;
            }
        }
    }
    if (ctrl < 0)
        return false;
    Frame &f = top();
    /* A page made of line steps: one row fewer than is visible, so the boundary row stays. */
    const int clicks = got != d ? std::max(1, count(list) - 1) : std::max(1, line_clicks);
    const bool in_flight = !st.ops.empty() || pointer::busy(ctx);
    if (!ln.item_key.empty() && !in_flight) {
        /* With real item identities a scroll that changed nothing means the true end. While a
           scroll is still in flight its effect cannot be seen yet: queue, do not judge. */
        std::vector<int32_t> ids;
        for (int ri : L.by_node[static_cast<size_t>(list)])
            ids.push_back(L.ids[static_cast<size_t>(ri)]);
        const uint32_t sig = hash_ids(ids);
        if (f.scroll.set && f.scroll.list == list && f.scroll.dir == d && f.scroll.sig == sig)
            return false;
        f.scroll.set = true;
        f.scroll.list = list;
        f.scroll.dir = d;
        f.scroll.sig = sig;
    }
    int32_t x, y;
    rect_center(L.res[static_cast<size_t>(ctrl)].rect, &x, &y);
    for (int i = 0; i < clicks; ++i)
        st.ops.push_back(PtrOp{Op::Click, x, y});
    /* The scroll click leaves the pointer on the arrow; the cursor belongs on the focus (the next
       A click, the hover art and the walker's cursor check all start from there). */
    int fr = res_at(cur());
    if (fr >= 0 && fr != ctrl) {
        int32_t fx, fy;
        rect_center(L.res[static_cast<size_t>(fr)].rect, &fx, &fy);
        st.ops.push_back(PtrOp{Op::Place, fx, fy});
    }
    if (pin && f.node == list)
        f.pinned = true;
    return true;
}

void Rt::adjust(int32_t n, Dir d) {
    Frame &f = top();
    const Node &nd = node(f.node);
    const bool inc = n > 0;
    const int32_t steps = (n < 0 ? -n : n) * std::max(step_mult, 1);
    const Activation &a = inc ? nd.inc : nd.dec;
    /* The value before the step, to see a limit (no change) once the engine had it. Library
       pages report "no change" from the activation itself. */
    int32_t before = 0;
    const bool watch = a.kind != ActKind::Lib && adjuster_value(ctx, nd, f.identity, &before);
    bool stepped = false;
    if (a.kind != ActKind::None) {
        bool changed = false;
        for (int32_t i = 0; i < steps; ++i)
            changed = act(a, cur()) || changed;
        if (!changed) {
            bump(d); /* a library adjuster at its limit: a declared edge */
            return;
        }
        stepped = true;
    } else {
        for (int c : nd.adjust_controls) {
            if (node(c).bind.role != (inc ? Dir::Right : Dir::Left) || count(c) == 0)
                continue;
            /* one +/- pair per row (as many controls as rows): the focused row's; else the
               shared pair */
            const std::vector<int> &cv = L.by_node[static_cast<size_t>(c)];
            int ri = cv[0];
            if (nd.is_list() && f.item >= 0 && static_cast<int>(cv.size()) == count(f.node))
                ri = cv[static_cast<size_t>(f.item)];
            if (L.res[static_cast<size_t>(ri)].disabled)
                break;
            int32_t x, y;
            rect_center(L.res[static_cast<size_t>(ri)].rect, &x, &y);
            /* The engine takes a press only on a button it has seen the pointer enter, and a
               button that is not under the cursor yet needs more than the click's own hover
               poll: rest on it first. */
            st.ops.push_back(PtrOp{Op::Place, x, y});
            for (int32_t i = 0; i < steps; ++i)
                st.ops.push_back(PtrOp{Op::Click, x, y});
            /* the +/- button is not the focus: the cursor goes back to it after the clicks */
            const int fr = res_at(cur());
            if (fr >= 0 && fr != ri) {
                int32_t fx, fy;
                rect_center(L.res[static_cast<size_t>(fr)].rect, &fx, &fy);
                st.ops.push_back(PtrOp{Op::Place, fx, fy});
            }
            stepped = true;
            break;
        }
    }
    if (!stepped) {
        bump(d);
        return;
    }
    f.adj = AdjPend();
    if (watch) {
        f.adj.set = true;
        f.adj.node = f.node;
        f.adj.identity = f.identity;
        f.adj.before = before;
        f.adj.dir = d;
    }
}

/* A watched step whose value did not change hit the adjuster's limit: a declared edge. */
void Rt::check_adjust() {
    Frame &f = top();
    AdjPend &p = f.adj;
    if (!p.set || !st.ops.empty() || pointer::busy(ctx) || ++p.ticks < kAdjustSettleTicks)
        return;
    p.set = false;
    if (p.node != f.node || p.identity != f.identity)
        return;
    int32_t v = 0;
    if (adjuster_value(ctx, node(f.node), f.identity, &v) && v == p.before)
        bump(p.dir);
}

void Rt::apply_edge(const Edge &e, Dir d) {
    switch (e.kind) {
    case EdgeKind::None:
    case EdgeKind::Edge:
        bump(d);
        return;
    case EdgeKind::Node:
    case EdgeKind::Exit:
    case EdgeKind::ListIndex:
    case EdgeKind::ListMemory:
    case EdgeKind::ListNearest:
    case EdgeKind::RegionMemory: {
        Tgt t = target_of_edge(e, d, 0);
        if (!t.ok())
            t = nearest(d); /* absent target without a fallback: nearest that way */
        if (t.ok())
            set_focus(t, true);
        else
            bump(d);
        return;
    }
    case EdgeKind::Wrap: {
        Tgt t = wrap(d);
        if (t.ok())
            set_focus(t, true);
        else
            bump(d);
        return;
    }
    case EdgeKind::Scroll:
        if (!try_scroll(top().node, d))
            bump(d);
        return;
    case EdgeKind::Adjust:
        adjust(e.arg, d);
        return;
    case EdgeKind::Computed: {
        Tgt t = computed(d);
        if (t.ok())
            set_focus(t, true);
        else
            bump(d);
        return;
    }
    }
}

void Rt::move(Dir d) {
    Frame &f = top();
    const Node &n = node(f.node);
    /* List rows step on up/down, unless the list's up/down are "computed" (a geometric ring,
       e.g. town-map entrances: every direction is spatial). */
    if (n.is_list() && f.item >= 0 && (d == Dir::Up || d == Dir::Down) &&
        n.edges[static_cast<size_t>(d)].kind != EdgeKind::Computed) {
        const int c = count(f.node);
        const int step = d == Dir::Down ? 1 : -1;
        bool rows_beyond = false; /* visible rows that way, all of them disabled */
        for (int i = f.item + step; i >= 0 && i < c; i += step) {
            if (valid(Tgt{f.node, i})) {
                set_focus(Tgt{f.node, i}, true);
                return;
            }
            rows_beyond = true;
        }
        /* Empty rows past the focus show where the list ends (the world map's location list
           would scroll its last place out of view): no scroll, take the edge. */
        if (!rows_beyond && try_scroll(f.node, d))
            return;
    }
    apply_edge(n.edges[static_cast<size_t>(d)], d);
}

void Rt::page(Dir d) {
    Frame &f = top();
    const Node &n = node(f.node);
    const Edge &e = n.edges[static_cast<size_t>(d)];
    if (e.kind != EdgeKind::None) {
        apply_edge(e, d);
        return;
    }
    if (n.is_list() && f.item >= 0) {
        const int c = count(f.node);
        Tgt t{f.node, d == Dir::PageUp ? 0 : c - 1};
        if (t.item != f.item && valid(t))
            set_focus(t, true);
        else if (!try_scroll(f.node, d))
            bump(d);
    }
}

void Rt::region_step(int step) {
    const Screen &s = scr();
    const int nr = static_cast<int>(s.regions.size());
    const Dir nd = step > 0 ? Dir::Right : Dir::Left;
    if (nr <= 1) {
        bump(nd, step > 0 ? "region_next" : "region_prev");
        return;
    }
    const int cur_r = node(top().node).region;
    const int start = cur_r >= 0 ? cur_r : (step > 0 ? nr - 1 : 0);
    for (int k = 1; k <= nr; ++k) {
        const int r = ((start + step * k) % nr + nr) % nr;
        if (r == cur_r)
            break;
        const Region &g = s.regions[static_cast<size_t>(r)];
        if (g.tab >= 0) {
            Tgt tab = land_node(g.tab, nd, 0);
            if (!tab.ok())
                continue;
            act(node(g.tab).activate, tab); /* show the tab's content */
            Tgt t = region_land(r);
            if (t.ok() && t.node != g.tab) {
                set_focus(t, true);
            } else {
                /* Focus waits on the tab until the content has swapped, then lands on the
                   region's remembered node (the tab itself is not that memory). */
                const std::pair<int, int32_t> mem = top().region_mem[static_cast<size_t>(r)];
                set_focus(tab, false);
                top().region_mem[static_cast<size_t>(r)] = mem;
                top().pending_region = r;
                top().pending_ticks = 0;
            }
            return;
        }
        Tgt t = region_land(r);
        if (t.ok()) {
            set_focus(t, true);
            return;
        }
    }
    bump(nd, step > 0 ? "region_next" : "region_prev");
}

void Rt::back(const Back &b) {
    switch (b.kind) {
    case Back::Bump:
        bump(Dir::Down, "back"); /* declared edge: reported, no nudge, nothing else */
        return;
    case Back::ActivateNode:
        if (count(b.node) > 0)
            act(node(b.node).activate, Tgt{b.node, node(b.node).is_list() ? 0 : -1});
        return;
    case Back::Focus: {
        Tgt t = target_of_edge(b.focus, Dir::Down, 0);
        if (t.ok())
            set_focus(t, true);
        return;
    }
    case Back::Act:
        act(b.act, cur());
        return;
    case Back::RuleKind: {
        const Back *n = eval_rule(b.rule) ? b.then_back.get() : b.else_back.get();
        if (n)
            back(*n);
        return;
    }
    }
}

void Rt::handle(const std::string &a, bindings::Phase p) {
    if (a == "nav.hold_menu" && p != bindings::Phase::Open && p != bindings::Phase::Enter) {
        hold_menu(p); /* the release always goes through */
        return;
    }
    Frame &f = top();
    if (f.node < 0)
        return;
    if (st.hm.restore && !st.hm.held && f.screen == st.hm.screen && a != "nav.up" &&
        a != "nav.down" && a != "nav.left" && a != "nav.right") {
        /* the engine is still in the state `prepare` made (the restore runs once the pointer
           is idle): an activation now would act in that state */
        logf(ctx, FGP_LOG_DEBUG, "focus: '%s' ignored (hold menu restore pending)", a.c_str());
        return;
    }
    if (a == "nav.hold_menu") {
        hold_menu(p);
        return;
    }
    if (st.mp.active) {
        logf(ctx, FGP_LOG_DEBUG, "focus: '%s' ignored (engine menu pick in progress)", a.c_str());
        return;
    }
    if (st.hm.held) {
        /* the engine's held menu has the pad: up/down step the held pointer, nothing else */
        if (a == "nav.up" || a == "nav.down") {
            const int32_t step =
                static_cast<int32_t>(tunables::get(ctx, "pointer.menu_step_px", 0));
            st.hm.dy += a == "nav.up" ? -step : step;
            st.ops.push_back(PtrOp{Op::Move, st.hm.x, st.hm.y + st.hm.dy});
        }
        return;
    }
    if (ctx.now_us < f.entry_until) {
        logf(ctx, FGP_LOG_DEBUG, "focus: '%s' ignored (entry guard)", a.c_str());
        return;
    }
    const bool repeat = p == bindings::Phase::Repeat;
    /* Adjuster acceleration: a held step grows after repeat.adjust_accel_ms (UX §4.13). */
    if (!repeat || a != f.hold_action) {
        f.hold_action = a;
        f.hold_since = ctx.now_us;
    }
    step_mult = 1;
    if (repeat) {
        const double after_ms = tunables::get(ctx, "repeat.adjust_accel_ms", 0);
        if (after_ms > 0 && ctx.now_us - f.hold_since >= static_cast<uint64_t>(after_ms * kUsPerMs))
            step_mult = static_cast<int32_t>(tunables::get(
                ctx,
                (a == "nav.page_up" || a == "nav.page_down") ? "repeat.adjust_page_accel_x"
                                                             : "repeat.adjust_accel_x",
                1));
    }
    struct DirAct {
        const char *name;
        Dir d;
    };
    static const DirAct dirs[] = {{"nav.up", Dir::Up},
                                  {"nav.down", Dir::Down},
                                  {"nav.left", Dir::Left},
                                  {"nav.right", Dir::Right}};
    for (const DirAct &da : dirs)
        if (a == da.name) {
            move(da.d);
            return;
        }
    if (a == "nav.page_up" || a == "nav.page_down" || a == "nav.scroll_up" ||
        a == "nav.scroll_down") {
        /* the screen's text scroll (the dialogue's speech) takes RS and LT/RT unless the focused
           node scrolls or pages itself */
        const TextScroll &ts = scr().text_scroll;
        const Node &n = node(f.node);
        const bool page_dir = a == "nav.page_up" || a == "nav.page_down";
        const bool up = a == "nav.page_up" || a == "nav.scroll_up";
        const bool own =
            (n.is_list() && !n.scroll_controls.empty()) ||
            (page_dir &&
             n.edges[static_cast<size_t>(up ? Dir::PageUp : Dir::PageDown)].kind != EdgeKind::None);
        if (ts.on && !own) {
            ++st.text_scrolls;
            act(up ? ts.up : ts.down, cur());
            return;
        }
    }
    if (a == "nav.page_up" || a == "nav.page_down") {
        page(a == "nav.page_up" ? Dir::PageUp : Dir::PageDown);
        return;
    }
    if (a == "nav.scroll_up" || a == "nav.scroll_down") {
        /* RS: scroll the focused list; focus follows its item, clamped to the visible rows */
        try_scroll(f.node, a == "nav.scroll_up" ? Dir::Up : Dir::Down, false);
        return;
    }
    if (repeat)
        return; /* activations never repeat */
    if (a == "nav.region_prev" || a == "nav.region_next") {
        region_step(a == "nav.region_next" ? 1 : -1);
        return;
    }
    if (a == "nav.back") {
        back(scr().back);
        return;
    }
    const bool guarded = ctx.now_us < f.reply_until;
    if (a == "nav.activate" || a == "nav.commit") {
        if (guarded) {
            logf(ctx, FGP_LOG_DEBUG, "focus: '%s' ignored (reply guard)", a.c_str());
            return;
        }
        if (a == "nav.activate") {
            act(node(f.node).activate, cur());
        } else if (scr().commit_node >= 0) {
            int c = scr().commit_node;
            act(node(c).activate, Tgt{c, node(c).is_list() ? 0 : -1});
        }
        return;
    }
    if (a == "nav.secondary")
        act(node(f.node).secondary, cur());
    else if (a == "nav.tertiary")
        act(node(f.node).tertiary, cur());
}

/* nav.hold_menu: Open at the hold threshold, Release / Cancel when A comes up. The Tap of the same
   button is nav.activate (bindings), so a short press stays whatever A was. */
void Rt::hold_menu(bindings::Phase p) {
    HoldMenuSt &hm = st.hm;
    if (p == bindings::Phase::Release || p == bindings::Phase::Cancel ||
        p == bindings::Phase::Exit) {
        if (!hm.held)
            return;
        hm.held = false;
        if (p == bindings::Phase::Cancel && hm.dy != 0) /* back on the first icon */
            st.ops.push_back(PtrOp{Op::Move, hm.x, hm.y});
        st.ops.push_back(PtrOp{Op::Release, 0, 0});
        logf(ctx, FGP_LOG_DEBUG, "focus: hold menu released (dy %d)", hm.dy);
        return;
    }
    if (p != bindings::Phase::Open && p != bindings::Phase::Enter)
        return;
    Frame &f = top();
    if (ctx.now_us < f.entry_until || ctx.now_us < f.reply_until || st.mp.active)
        return;
    const Node &n = node(f.node);
    if (!n.hold_menu.on) {
        act(n.activate, cur()); /* no menu here: a held A is a plain A */
        return;
    }
    const int ri = res_at(cur());
    if (ri < 0)
        return;
    hm = HoldMenuSt();
    const bool prep =
        n.hold_menu.prepare.kind != ActKind::None &&
        (n.hold_menu.prepare_when.name.empty() || eval_rule(n.hold_menu.prepare_when));
    if (prep)
        act(n.hold_menu.prepare, cur());
    rect_center(L.res[static_cast<size_t>(ri)].rect, &hm.x, &hm.y);
    st.ops.push_back(PtrOp{Op::Press, hm.x, hm.y});
    hm.held = true;
    hm.restore = prep;
    hm.screen = f.screen;
    hm.depth = st.stack.size();
    hm.node = f.node;
    logf(ctx, FGP_LOG_DEBUG, "focus: hold menu on '%s' at %d,%d", n.id.c_str(), hm.x, hm.y);
}

/* After the release: once the engine has run the picked verb (and any prompt it opened is gone)
   and the pointer is idle, undo `prepare` with `restore` if restore_when holds. */
void Rt::hold_menu_tick() {
    HoldMenuSt &hm = st.hm;
    if (hm.held && pointer::input_mode(ctx) != pointer::InputMode::Pad) {
        hm = HoldMenuSt(); /* the mouse took over and dropped the held button */
        return;
    }
    if (hm.held || !hm.restore)
        return;
    /* A prompt the verb opened (the quantity box) may replace the screen's frame for a while:
       wait until the screen is on top again. Leaving the UI (leave_all) drops the restore. */
    if (st.stack.empty() || top().screen != hm.screen || !st.ops.empty() || pointer::busy(ctx) ||
        top().node < 0 || st.mp.active)
        return;
    if (hm.node >= static_cast<int>(scr().nodes.size()))
        return;
    const Node &n = node(hm.node);
    hm.restore = false;
    /* restore_when false once the engine is idle: it already left the prepared state */
    if (n.hold_menu.restore_when.name.empty() || eval_rule(n.hold_menu.restore_when))
        act(n.hold_menu.restore, cur());
}

/* menu:<query> (an item wheel verb): the verb is icon <query>(element code) of the engine's own
   press-and-hold menu on the target. As the mouse does it: the node's hold_menu prepare (to the
   arrow cursor), press and hold on the element until the engine opens its menu, move the held
   pointer one step at a time until the engine highlights that icon, let go there. The engine
   then runs the verb itself (a Drop of a stack asks for the quantity first), and the hold_menu
   restore runs once the screen is idle again (hold_menu_tick). */
void Rt::start_menu_pick(const Activation &a, Tgt t) {
    if (st.mp.active || st.hm.held) {
        logf(ctx, FGP_LOG_DEBUG, "focus: menu:%s ignored (a menu is already in use)",
             a.arg.c_str());
        return;
    }
    const int ri = res_at(t);
    int32_t code = -1, index = -1;
    if (ri < 0 || !target_code(t, &code)) {
        logf(ctx, FGP_LOG_DEBUG, "focus: menu:%s target not on screen", a.arg.c_str());
        return;
    }
    if (!ctx.host.query_int ||
        ctx.host.query_int(ctx.host.user, a.arg.c_str(), code, &index) != 1 || index < 0) {
        logf(ctx, FGP_LOG_INFO, "focus: menu:%s: the engine's menu has no such verb for %d",
             a.arg.c_str(), code);
        return;
    }
    const Node &n = node(t.node);
    if (n.hold_menu.highlight.empty()) {
        warn_once("menu:" + n.id, "menu: on '" + n.id + "' needs its hold_menu.highlight query");
        return;
    }
    const bool prep =
        n.hold_menu.prepare.kind != ActKind::None &&
        (n.hold_menu.prepare_when.name.empty() || eval_rule(n.hold_menu.prepare_when));
    if (prep)
        act(n.hold_menu.prepare, t);
    MenuPickSt &mp = st.mp;
    mp = MenuPickSt();
    mp.active = true;
    mp.screen = top().screen;
    mp.depth = st.stack.size();
    mp.node = t.node;
    mp.target = index;
    mp.hl = n.hold_menu.highlight;
    mp.deadline_us = ctx.now_us + static_cast<uint64_t>(
                                      tunables::get(ctx, "pointer.menu_timeout_ms", 0) * kUsPerMs);
    rect_center(L.res[static_cast<size_t>(ri)].rect, &mp.x, &mp.y);
    st.ops.push_back(PtrOp{Op::Press, mp.x, mp.y});
    /* the restore afterwards is the held menu's (hold_menu_tick) */
    HoldMenuSt &hm = st.hm;
    hm = HoldMenuSt();
    hm.restore = prep;
    hm.screen = mp.screen;
    hm.depth = mp.depth;
    hm.node = t.node;
    hm.x = mp.x;
    hm.y = mp.y;
    logf(ctx, FGP_LOG_DEBUG, "focus: menu:%s on '%s' (%d): icon %d", a.arg.c_str(), n.id.c_str(),
         code, index);
}

void Rt::menu_pick_tick() {
    MenuPickSt &mp = st.mp;
    if (!mp.active)
        return;
    if (pointer::input_mode(ctx) != pointer::InputMode::Pad) {
        mp = MenuPickSt(); /* the mouse took over and dropped the held button */
        return;
    }
    if (!st.ops.empty() || pointer::queued(ctx))
        return; /* the press or the last move is still on its way */
    if (mp.settle > 0) {
        --mp.settle;
        return;
    }
    int32_t count = 0, index = -1;
    if (!ctx.host.query_int ||
        ctx.host.query_int(ctx.host.user, (mp.hl + ".count").c_str(), 0, &count) != 1)
        count = 0;
    if (count > 0 && ctx.host.query_int(ctx.host.user, (mp.hl + ".index").c_str(), 0, &index) != 1)
        index = -1;
    const bool late = ctx.now_us >= mp.deadline_us;
    if (count <= 0 || index < 0) {
        if (!late && !mp.opened)
            return; /* the engine opens its menu once the press has been held a while */
        logf(ctx, FGP_LOG_WARN, "focus: engine menu %s; letting go",
             mp.opened ? "closed or unreadable" : "did not open");
        st.ops.push_back(PtrOp{Op::Release, 0, 0});
        mp.active = false;
        return;
    }
    mp.opened = true;
    if (late && !mp.cancelling) {
        logf(ctx, FGP_LOG_WARN, "focus: engine menu stuck on icon %d of %d (wanted %d); cancelling",
             index, count, mp.target);
        mp.cancelling = true;
        mp.target = count - 1; /* the last icon is Cancel */
        mp.deadline_us =
            ctx.now_us +
            static_cast<uint64_t>(tunables::get(ctx, "pointer.menu_timeout_ms", 0) * kUsPerMs);
    } else if (late) {
        st.ops.push_back(PtrOp{Op::Release, 0, 0});
        mp.active = false;
        return;
    }
    if (index == mp.target) {
        st.ops.push_back(PtrOp{Op::Release, 0, 0});
        mp.active = false;
        logf(ctx, FGP_LOG_DEBUG, "focus: engine menu released on icon %d", index);
        return;
    }
    const int32_t step = static_cast<int32_t>(tunables::get(ctx, "pointer.menu_step_px", 0));
    mp.dy += index < mp.target ? step : -step;
    st.ops.push_back(PtrOp{Op::Move, mp.x, mp.y + mp.dy});
    mp.settle = kMenuStepSettleTicks;
}

/* The verb an item wheel picked (run_wheel_verb), on the target it opened on: still focused,
   same identity, still offered. */
void Rt::run_pending_wheel_verb() {
    WheelSrc &w = st.wheel;
    if (w.activate) {
        w.activate = false;
        if (ctx.now_us >= top().entry_until && ctx.now_us >= top().reply_until)
            act(node(top().node).activate, cur());
    }
    if (w.pending.empty())
        return;
    const std::string verb = w.pending;
    w.pending.clear();
    Frame &f = top();
    if (!w.set || f.screen != w.screen || st.stack.size() != w.depth || f.node != w.node ||
        f.item != w.item || f.identity != w.identity || f.node < 0) {
        logf(ctx, FGP_LOG_INFO, "focus: wheel verb '%s' dropped (the target changed)",
             verb.c_str());
        return;
    }
    for (const Node::WheelVerb &v : node(f.node).hold_wheel.verbs) {
        if (v.id != verb)
            continue;
        if (v.has_when && !eval_rule(v.when, rule_arg(v.when, cur()))) {
            logf(ctx, FGP_LOG_INFO, "focus: wheel verb '%s' no longer offered", verb.c_str());
            return;
        }
        logf(ctx, FGP_LOG_DEBUG, "focus: wheel verb '%s' on '%s'", verb.c_str(),
             node(f.node).id.c_str());
        act(v.act, cur());
        return;
    }
    logf(ctx, FGP_LOG_INFO, "focus: wheel verb '%s' unknown on '%s'", verb.c_str(),
         node(f.node).id.c_str());
}

void Rt::guards() {
    Frame &f = top();
    for (const Guard &g : scr().guards) {
        if (g.kind != Guard::ReplySet || g.list < 0)
            continue;
        std::vector<int32_t> ids;
        for (int ri : L.by_node[static_cast<size_t>(g.list)])
            ids.push_back(L.ids[static_cast<size_t>(ri)]);
        std::sort(ids.begin(), ids.end());
        if ((!f.reply_seen || ids != f.reply_set) && !ids.empty()) {
            double ms = tunables::get(ctx, g.tunable.c_str(), 0);
            f.reply_until = ctx.now_us + static_cast<uint64_t>(ms * kUsPerMs);
        }
        f.reply_seen = true;
        f.reply_set.swap(ids);
    }
}

/* ---- on-screen keyboard seam ------------------------------------------------------------------
 */

bool Rt::open_osk(Tgt t, bool auto_opened) {
    if (!st.osk.open) {
        warn_once("osk", "open_osk: no on-screen keyboard registered; clicking the field instead");
        return false;
    }
    if (st.osk_on)
        return true;
    const int ri = res_at(t);
    if (ri < 0)
        return false;
    const Node &n = node(t.node);
    OskRequest rq;
    rq.screen = scr().id;
    rq.node = n.id;
    rq.item = t.item;
    rq.field = L.res[static_cast<size_t>(ri)].rect;
    if (L.window >= 0 && L.window < static_cast<int>(L.ui.windows.size()))
        rq.window = L.ui.windows[static_cast<size_t>(L.window)].win.rect;
    rq.spec = n.osk;
    rq.engine = st.text_input;
    rq.auto_opened = auto_opened;
    if (!st.osk.open(ctx, st.osk.user, rq)) {
        warn_once("osk-refused:" + n.id, "the on-screen keyboard refused field '" + n.id + "'");
        return false;
    }
    st.osk_on = true;
    st.osk_depth = st.stack.size();
    st.osk_screen = rq.screen;
    st.osk_node = rq.node;
    context::set_var(ctx, "osk", 1);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "event", "osk");
    cJSON_AddStringToObject(o, "state", "open");
    cJSON_AddStringToObject(o, "screen", rq.screen.c_str());
    cJSON_AddStringToObject(o, "node", rq.node.c_str());
    cJSON_AddBoolToObject(o, "auto", auto_opened);
    emit_json(ctx, o);
    return true;
}

void Rt::osk_end(bool by_runtime) {
    if (!st.osk_on)
        return;
    if (by_runtime && st.osk.close)
        st.osk.close(ctx, st.osk.user);
    st.osk_on = false;
    context::set_var(ctx, "osk", 0);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "event", "osk");
    cJSON_AddStringToObject(o, "state", "closed");
    cJSON_AddStringToObject(o, "screen", st.osk_screen.c_str());
    cJSON_AddStringToObject(o, "node", st.osk_node.c_str());
    cJSON_AddBoolToObject(o, "by_runtime", by_runtime);
    emit_json(ctx, o);
    /* The press that closed the keyboard (B, Menu) never reaches the prompt underneath: the
       variable switches the base context back, and that change releases and suppresses every
       held button (context module, next tick, before any binding fires). */
    if (!st.stack.empty())
        top().restore = true;
}

/* Once per tick in graph mode: end the session when the keyboard closed itself, or close it
   when the field's frame is gone or covered. */
void Rt::osk_tick(bool stack_changed) {
    if (!st.osk_on)
        return;
    const bool open = st.osk.is_open && st.osk.is_open(ctx, st.osk.user);
    if (!open) {
        osk_end(false);
        return;
    }
    if (st.mode != Mode::Graph || st.stack.size() != st.osk_depth ||
        top().screen_id != st.osk_screen || stack_changed)
        osk_end(true);
}

void Rt::flush_ops() {
    while (!st.ops.empty()) {
        const PtrOp &o = st.ops.front();
        bool ok = false;
        switch (o.op) {
        case Op::Click:
            ok = pointer::click(ctx, o.x, o.y);
            break;
        case Op::Right:
            ok = pointer::right_click(ctx, o.x, o.y);
            break;
        case Op::Hold:
            ok = pointer::hold_click(ctx, o.x, o.y) && pointer::release(ctx);
            break;
        case Op::Place:
            ok = pointer::place(ctx, o.x, o.y);
            break;
        case Op::Drag:
            /* press, move onto the drop point, release: the engines' drag-and-drop lists */
            ok = pointer::hold_click(ctx, o.x, o.y) && pointer::drag_to(ctx, o.x2, o.y2) &&
                 pointer::release(ctx);
            break;
        case Op::Press: /* the hold menu: press and keep the button down */
            ok = pointer::hold_click(ctx, o.x, o.y);
            break;
        case Op::Move:
            ok = pointer::drag_to(ctx, o.x, o.y);
            break;
        case Op::Release:
            ok = pointer::release(ctx);
            break;
        }
        if (!ok) {
            if (pointer::input_mode(ctx) != pointer::InputMode::Pad)
                st.ops.clear(); /* the mouse took over: drop, do not replay later */
            return;
        }
        st.ops.pop_front();
    }
}

void Rt::draw() {
    if (pointer::input_mode(ctx) != pointer::InputMode::Pad)
        return;
    overlay::OverlayState *ov = overlay::state(ctx);
    if (!ov)
        return;
    FocusInfo fi;
    if (current(ctx, &fi))
        ov->frame.emit(ov->list, fi.focus, ctx.now_us);
}

void Rt::tick() {
    const uint32_t gen = graph_generation(ctx);
    if (gen != st.graph_gen) {
        st.graph_gen = gen;
        st.stack.clear(); /* screens were recompiled; memory (by node id) survives */
        st.live_ok = false;
    }
    if (!in_ui_context(ctx) || !enumerate_ui(ctx, &L.ui)) {
        if (st.mode != Mode::Off)
            logf(ctx, FGP_LOG_DEBUG, "focus: off");
        leave_all();
        st.mode = Mode::Off;
        return;
    }
    /* The resume point belongs to whoever owns focus: here, only inside UI contexts. */
    int32_t rx = 0, ry = 0;
    const bool resume = pointer::take_resume_point(ctx, &rx, &ry);
    const bool first_pad = resume && !st.had_pad;
    if (resume)
        st.had_pad = true;
    const Mode was = st.mode;
    const bool stack_changed = sync_stack(graphs(ctx));
    if (stack_changed) {
        st.ops.clear();
        if (st.mp.active) {
            st.mp = MenuPickSt();
            pointer::release(ctx); /* never leave the button held */
        }
        /* Entering the UI goes with a base-context change, which already released everything
           (and a second release would hold the left stick again). */
        if (was != Mode::Off && !context::base_changed_this_tick(ctx))
            reset_all(ctx, ResetReason::ContextChange);
    }
    if (st.osk_on && st.mode != Mode::Graph)
        osk_end(true);

    const std::vector<bindings::ActionEvent> &evs = bindings::actions(ctx);
    if (st.mode == Mode::Fallback) {
        st.live_ok = false;
        st.ladder.update(ctx, L.ui);
        bool swallow = false;
        if (resume && !first_pad)
            swallow = st.ladder.focus_at(ctx, rx, ry);
        if (!swallow)
            for (const bindings::ActionEvent &e : evs) {
                if (e.phase != bindings::Phase::Press && e.phase != bindings::Phase::Repeat &&
                    e.phase != bindings::Phase::Tap)
                    continue;
                const std::string &n = e.action->name;
                if (e.phase == bindings::Phase::Repeat && n != "nav.up" && n != "nav.down" &&
                    n != "nav.left" && n != "nav.right")
                    continue; /* activations never repeat */
                st.ladder.on_action(ctx, e.action->name);
            }
        draw(); /* the focus frame; the hud puts the A badge on it and draws the toast */
        return;
    }

    resolve();
    osk_tick(stack_changed);
    Frame &f = top();
    if (!f.entered) {
        enter();
        /* a text field entered with "auto_open" opens the keyboard, when the pad is in use */
        if (f.entered && f.node >= 0 && node(f.node).osk.auto_open &&
            pointer::input_mode(ctx) == pointer::InputMode::Pad)
            open_osk(cur(), true);
    }
    if (!f.entered)
        return;
    keep_valid();
    if (f.restore) {
        f.restore = false;
        place_cursor();
    }
    guards();
    check_adjust();
    if (st.osk_on) { /* the keyboard has the pad; the graph waits underneath */
        flush_ops();
        draw();
        return;
    }

    bool swallow = false;
    if (resume)
        logf(ctx, FGP_LOG_DEBUG, "focus: resume at %d,%d (first %d)", rx, ry, first_pad);
    if (resume) {
        if (!first_pad) {
            for (size_t i = 0; i < L.res.size() && !swallow; ++i) {
                if (!usable(static_cast<int>(i)) || !rect_contains(L.res[i].rect, rx, ry))
                    continue;
                Tgt t = of_res(static_cast<int>(i));
                if (t.node != f.node || t.item != f.item) {
                    set_focus(t, true);
                    swallow = true;
                }
            }
        }
        if (!swallow)
            place_cursor(); /* the pad owns the pointer again: put it on the focus */
    }
    if (!swallow)
        for (const bindings::ActionEvent &e : evs) {
            if (e.action->kind != bindings::ActKind::Named)
                continue;
            if (e.phase != bindings::Phase::Press && e.phase != bindings::Phase::Repeat &&
                e.phase != bindings::Phase::Tap && e.action->name != "nav.hold_menu")
                continue;
            if (st.stack.empty() || top().node < 0)
                break;
            handle(e.action->name, e.phase);
        }
    if (!st.stack.empty() && top().node >= 0 && !st.hm.restore && !st.mp.active)
        run_pending_wheel_verb();
    hold_menu_tick();
    if (!st.stack.empty()) {
        /* a module's scroll request, once no click is in flight (its effect must be visible
           to the end detection first) */
        Frame &rf = top();
        if (rf.request_scroll >= 0 && st.ops.empty() && !pointer::busy(ctx)) {
            const int n = rf.request_scroll;
            rf.request_scroll = -1;
            st.scroll_failed =
                !try_scroll(n, rf.request_scroll_dir, false, rf.request_scroll_clicks);
        }
    }
    flush_ops();
    menu_pick_tick();
    flush_ops();
    draw();
}

/* ---- module ------------------------------------------------------------------------------- */

bool rt_init(Ctx &ctx, void **out) {
    State *s = new (std::nothrow) State();
    if (!s)
        return fail(ctx, FGP_E_NO_MEMORY, "focus: out of memory") == FGP_OK;
    *out = s;
    return true;
}

void rt_tick(Ctx &ctx, void *p, uint64_t) {
    State &st = *static_cast<State *>(p);
    Rt(ctx, st).tick();
}

void rt_notify(Ctx &, void *p, fgp_notify_kind kind, int32_t a, const fgp_rect *rect) {
    State &st = *static_cast<State *>(p);
    if (kind == FGP_N_TEXT_INPUT_BEGIN) {
        st.text_input.active = true;
        st.text_input.max_len = a > 0 ? a : -1;
        st.text_input.rect = rect ? *rect : fgp_rect{0, 0, 0, 0};
    } else if (kind == FGP_N_TEXT_INPUT_END) {
        st.text_input = TextInput();
    }
}

void rt_reset(Ctx &, void *p, ResetReason why) {
    State &st = *static_cast<State *>(p);
    st.ops.clear();
    st.hm.held = false;   /* a reset releases every button; a pending restore stays (a prompt the
                             picked verb opened is a context change) */
    st.mp = MenuPickSt(); /* the held button is gone: a menu pick cannot go on */
    if (why == ResetReason::RecoveryChord && !st.stack.empty())
        st.stack.back().entered = false; /* back to the entry node */
}

void rt_dump(Ctx &ctx, void *p, cJSON *obj) {
    State &st = *static_cast<State *>(p);
    cJSON_AddStringToObject(obj, "mode", mode_name(st.mode));
    FocusInfo fi;
    bool has = current(ctx, &fi);
    if (has && fi.screen && fi.node >= 0) {
        cJSON_AddStringToObject(obj, "screen", fi.screen->id.c_str());
        cJSON_AddStringToObject(obj, "node",
                                fi.screen->nodes[static_cast<size_t>(fi.node)].id.c_str());
        cJSON_AddNumberToObject(obj, "item", fi.item);
        cJSON_AddNumberToObject(obj, "identity", fi.identity);
        if (fi.has_value)
            cJSON_AddNumberToObject(obj, "value", fi.value);
    } else {
        cJSON_AddNullToObject(obj, "screen");
        cJSON_AddNullToObject(obj, "node");
    }
    if (has) {
        cJSON_AddItemToObject(obj, "rect", rect_json(fi.rect));
        cJSON_AddItemToObject(obj, "focus_rect", rect_json(fi.focus));
    }
    /* The focused screen's engine window as last enumerated: z 0 is the top-most window, so a
       script can check that the screen it is focused on is the one in front and that the frame
       lies on it (focus_inside). */
    if (st.mode == Mode::Graph && !st.stack.empty()) {
        const std::vector<UiWindow> &wins = st.live.ui.windows;
        for (size_t i = 0; i < wins.size(); ++i) {
            if (wins[i].win.window_id != st.stack.back().window_id)
                continue;
            const fgp_rect &wr = wins[i].win.rect;
            cJSON *w = cJSON_AddObjectToObject(obj, "window");
            cJSON_AddNumberToObject(w, "id", wins[i].win.window_id);
            cJSON_AddItemToObject(w, "rect", rect_json(wr));
            cJSON_AddNumberToObject(w, "z", static_cast<double>(i));
            cJSON_AddBoolToObject(w, "hidden", wins[i].hidden());
            if (has)
                cJSON_AddBoolToObject(w, "focus_inside",
                                      fi.focus.x >= wr.x && fi.focus.y >= wr.y &&
                                          fi.focus.x + fi.focus.w <= wr.x + wr.w &&
                                          fi.focus.y + fi.focus.h <= wr.y + wr.h);
            break;
        }
    }
    cJSON *stack = cJSON_AddArrayToObject(obj, "stack");
    for (const Frame &f : st.stack) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "screen", f.screen_id.c_str());
        cJSON_AddNumberToObject(o, "window", f.window_id);
        if (f.screen && f.node >= 0)
            cJSON_AddStringToObject(o, "node",
                                    f.screen->nodes[static_cast<size_t>(f.node)].id.c_str());
        else
            cJSON_AddNullToObject(o, "node");
        cJSON_AddItemToArray(stack, o);
    }
    cJSON_AddNumberToObject(obj, "queued_clicks", static_cast<double>(st.ops.size()));
    cJSON_AddNumberToObject(obj, "text_scrolls", st.text_scrolls);
    cJSON_AddBoolToObject(obj, "osk", st.osk_on);
    if (st.mode == Mode::Fallback)
        st.ladder.dump(cJSON_AddObjectToObject(obj, "fallback"));
}

void rt_shutdown(Ctx &, void *p) {
    delete static_cast<State *>(p);
}

} // namespace

} // namespace focus
} // namespace fgp

extern const fgp::Module fgp_module_focus;
const fgp::Module fgp_module_focus = {
    "focus",
    fgp::focus::rt_init,
    nullptr,
    fgp::focus::rt_tick,
    fgp::focus::rt_notify,
    nullptr,
    fgp::focus::rt_reset,
    fgp::focus::rt_dump,
    fgp::focus::rt_shutdown,
};

namespace fgp {
namespace focus {

namespace {
State *state(Ctx &ctx) {
    return module_state<State>(ctx, fgp_module_focus);
}
} // namespace

bool current(Ctx &ctx, FocusInfo *out) {
    *out = FocusInfo();
    State *st = state(ctx);
    if (!st)
        return false;
    out->depth = static_cast<int>(st->stack.size());
    if (st->mode == Mode::Fallback) {
        out->fallback = true;
        out->rung = st->ladder.rung();
        if (!st->ladder.focus_rect(&out->rect))
            return false;
        out->focus = out->rect;
        return true;
    }
    if (st->mode != Mode::Graph || st->stack.empty() || !st->live_ok)
        return false;
    const Frame &f = st->stack.back();
    if (f.node < 0)
        return false;
    out->screen = f.screen;
    out->node = f.node;
    out->item = f.item;
    out->identity = f.identity;
    const Live &L = st->live;
    if (f.node >= static_cast<int>(L.by_node.size()))
        return false;
    const std::vector<int> &v = L.by_node[static_cast<size_t>(f.node)];
    int idx = f.screen->nodes[static_cast<size_t>(f.node)].is_list() ? f.item : 0;
    if (idx < 0 || idx >= static_cast<int>(v.size()))
        return false;
    const Resolved &r = L.res[static_cast<size_t>(v[static_cast<size_t>(idx)])];
    out->window_id = r.window_id;
    out->element_id = r.element_id;
    out->rect = r.rect;
    out->focus = r.focus;
    const Node &n = f.screen->nodes[static_cast<size_t>(f.node)];
    if (n.type == NodeType::Adjuster || (n.is_list() && n.item_type == NodeType::Adjuster))
        out->has_value = adjuster_value(ctx, n, f.identity, &out->value);
    out->adjusting = f.adj.set;
    return true;
}

bool adjuster_value(Ctx &ctx, const Node &n, int32_t identity, int32_t *out) {
    *out = 0;
    const std::string &q = n.value_query;
    if (q.empty())
        return false;
    static const char kLib[] = "lib:";
    if (q.rfind(kLib, 0) == 0) /* library-drawn pages answer their own values */
        return libscreens::query_value(ctx, q.c_str() + std::strlen(kLib), out);
    if (!ctx.host.query_int)
        return false;
    const int32_t arg = n.value_arg_set ? n.value_arg : (n.is_list() ? identity : 0);
    return ctx.host.query_int(ctx.host.user, q.c_str(), arg, out) == 1;
}

void set_osk_provider(Ctx &ctx, const OskProvider *p) {
    State *st = state(ctx);
    if (!st)
        return;
    if (st->osk_on) { /* the session belongs to the old provider: close it */
        if (st->osk.close)
            st->osk.close(ctx, st->osk.user);
        st->osk_on = false;
        context::set_var(ctx, "osk", 0);
    }
    st->osk = p ? *p : OskProvider();
}

bool osk_open(Ctx &ctx) {
    State *st = state(ctx);
    return st && st->osk_on;
}

bool live_view(Ctx &ctx, LiveView *out) {
    *out = LiveView();
    State *st = state(ctx);
    if (!st || st->mode != Mode::Graph || st->stack.empty() || !st->live_ok ||
        !st->stack.back().screen)
        return false;
    out->screen = st->stack.back().screen;
    out->ui = &st->live.ui;
    out->window = st->live.window;
    out->res = &st->live.res;
    return true;
}

bool hold_menu(Ctx &ctx, HoldMenuInfo *out) {
    *out = HoldMenuInfo();
    State *st = state(ctx);
    if (!st || !st->hm.held || st->mode != Mode::Graph || st->stack.size() != st->hm.depth ||
        st->stack.back().screen != st->hm.screen || !st->hm.screen ||
        st->hm.node >= static_cast<int>(st->hm.screen->nodes.size()))
        return false;
    out->screen = st->hm.screen;
    out->node = st->hm.node;
    return true;
}

bool wheel_target(Ctx &ctx, WheelTarget *out) {
    *out = WheelTarget();
    State *st = state(ctx);
    if (!st || st->mode != Mode::Graph || st->stack.empty() || !st->live_ok ||
        !st->stack.back().screen || st->mp.active || st->hm.held || st->hm.restore)
        return false;
    Rt rt(ctx, *st);
    const Frame &f = rt.top();
    if (f.node < 0)
        return false;
    const Node &n = rt.node(f.node);
    const int ri = rt.res_at(rt.cur());
    if (!n.hold_wheel.on || ri < 0)
        return false;
    out->wheel = n.hold_wheel.wheel;
    out->rect = st->live.res[static_cast<size_t>(ri)].rect;
    int32_t code = -1;
    if (!n.hold_wheel.name_query.empty() && ctx.host.query_text &&
        rt.target_code(rt.cur(), &code)) {
        char buf[256];
        if (ctx.host.query_text(ctx.host.user, n.hold_wheel.name_query.c_str(), code, buf,
                                static_cast<int32_t>(sizeof buf)) == 1) {
            buf[sizeof buf - 1] = 0;
            out->name = buf;
            const size_t nl = out->name.find('\n');
            if (nl != std::string::npos)
                out->name.resize(nl);
        }
    }
    for (const Node::WheelVerb &v : n.hold_wheel.verbs) {
        WheelVerbView vv;
        vv.id = v.id;
        vv.offered = !v.has_when || rt.eval_rule(v.when, rt.rule_arg(v.when, rt.cur()));
        out->verbs.push_back(vv);
    }
    WheelSrc &w = st->wheel;
    w = WheelSrc();
    w.set = true;
    w.screen = f.screen;
    w.depth = st->stack.size();
    w.node = f.node;
    w.item = f.item;
    w.identity = f.identity;
    w.token = ++st->wheel_tokens;
    out->token = w.token;
    return true;
}

std::string badge_label(Ctx &ctx, const std::string &action) {
    State *st = state(ctx);
    if (!st || st->mode != Mode::Graph || st->stack.empty() || !st->live_ok ||
        !st->stack.back().screen)
        return std::string();
    Rt rt(ctx, *st);
    const Frame &f = rt.top();
    if (f.node < 0)
        return std::string();
    const Node &n = rt.node(f.node);
    if (action == "hold")
        return n.hold_wheel.on ? n.hold_wheel.label : std::string();
    const Activation *a = action == "nav.activate"    ? &n.activate
                          : action == "nav.secondary" ? &n.secondary
                          : action == "nav.tertiary"  ? &n.tertiary
                                                      : nullptr;
    if (!a)
        return std::string();
    /* an if: the branch the rule picks for the focused target now; nested ifs too */
    while (a->kind == ActKind::If && a->seq.size() == 2) {
        const Activation &b = a->seq[rt.eval_rule(a->rule, rt.rule_arg(a->rule, rt.cur())) ? 0 : 1];
        if (b.label.empty() && b.kind != ActKind::If)
            return a->label;
        a = &b;
    }
    return a->label;
}

bool run_wheel_verb(Ctx &ctx, uint32_t token, const std::string &verb) {
    State *st = state(ctx);
    if (!st || !st->wheel.set || st->wheel.token != token || verb.empty())
        return false;
    st->wheel.pending = verb;
    return true;
}

bool request_activate(Ctx &ctx) {
    State *st = state(ctx);
    if (!st || st->mode != Mode::Graph || st->stack.empty())
        return false;
    st->wheel.activate = true;
    return true;
}

bool menu_pick_busy(Ctx &ctx) {
    State *st = state(ctx);
    return st && (st->mp.active || (st->hm.restore && !st->hm.held));
}

const char *mode(Ctx &ctx) {
    State *st = state(ctx);
    return st ? mode_name(st->mode) : "off";
}

uint32_t bump_count(Ctx &ctx) {
    State *st = state(ctx);
    return st ? st->bumps : 0;
}

bool request_scroll(Ctx &ctx, const char *node_id, bool down, int clicks) {
    State *st = state(ctx);
    if (!st || st->mode != Mode::Graph || st->stack.empty() || !st->stack.back().screen || !node_id)
        return false;
    Frame &f = st->stack.back();
    const int n = f.screen->node_index(node_id);
    if (n < 0 || !f.screen->nodes[static_cast<size_t>(n)].is_list())
        return false;
    f.request_scroll = n;
    f.request_scroll_dir = down ? Dir::Down : Dir::Up;
    f.request_scroll_clicks = std::max(1, clicks);
    st->scroll_failed = false;
    return true;
}

ScrollState scroll_state(Ctx &ctx) {
    State *st = state(ctx);
    if (!st)
        return ScrollState::Idle;
    if ((!st->stack.empty() && st->stack.back().request_scroll >= 0) || !st->ops.empty() ||
        pointer::busy(ctx))
        return ScrollState::Busy;
    return st->scroll_failed ? ScrollState::Failed : ScrollState::Idle;
}

bool request_focus(Ctx &ctx, const char *node_id, int item) {
    State *st = state(ctx);
    if (!st || st->stack.empty() || !st->stack.back().screen || !node_id)
        return false;
    Frame &f = st->stack.back();
    int n = f.screen->node_index(node_id);
    if (n < 0)
        return false;
    f.request_node = n;
    f.request_item = item;
    return true;
}

} // namespace focus
} // namespace fgp
