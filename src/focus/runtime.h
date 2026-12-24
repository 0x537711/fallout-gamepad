/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Focus runtime (architecture §3.5, §3.5.1, §3.6; UX §3): moves focus over live engine screens.
 *
 * Module `focus` runs after the pointer arbiter (so a pad press this tick already owns the
 * pointer) and before the pointer driver (so a click requested this tick starts this poll).
 * Per tick, only while the context chain contains `ui`:
 *
 *   1. Enumerate windows and elements (focus/ui.h); the scope is everything down to the first
 *      visible modal window.
 *   2. Screen stack. The top-most screen matching the scope (find_screen) is the top frame. A
 *      screen not on the stack is pushed and entered; one already on the stack pops every frame
 *      above it (their focus is remembered) and gets its own focus back; so does a frame coming
 *      back from an unmapped (fallback) screen. Frames whose window was destroyed are dropped;
 *      a hidden window keeps its frame (the engine hides the main menu under Preferences), and
 *      a re-created window is a fresh entry. Any push or pop, and any switch between graph and
 *      fallback, runs reset_all(ContextChange): held buttons are suppressed until released (so
 *      the press that closed a popup cannot act on the parent), synthetic input and queued
 *      clicks are dropped. No screen matches -> the fallback ladder (focus/fallback.h) for that
 *      scope.
 *   3. Resolve the top frame's nodes (resolve_nodes). Focus is kept by node and, for list
 *      items, by identity: the item's identity code, or `item_key` queried as
 *      query_int(item_key, <identity code>). A vanished item clamps to its old row; an emptied
 *      list goes to its empty_fallback; a vanished or disabled node follows its `fallback`,
 *      else the screen's fallback_chain, else the nearest target. Nothing is re-homed while the
 *      pointer driver is busy (a click in flight may be swapping the content).
 *   4. Entry (on push and after the recovery chord): fixed, memory|<node> (memory per screen,
 *      keyed further by the subject query's value), rule (host query or cond: bit) with
 *      then/else; an absent or disabled result walks fallback_chain.
 *   5. Actions of this tick (bindings::actions, phases press / repeat / tap):
 *        nav.up/down/left/right   list rows first (at the visible end: scroll via the list's
 *                                 scroll control, focus stays on the boundary row; at the true
 *                                 end: the declared edge), then the node's edge: node, list[i],
 *                                 list@memory, list@nearest, region@memory, exit:, wrap,
 *                                 scroll, adjust:+-n, computed, edge (frame nudge + nav.bump).
 *                                 A list whose up/down are "computed" has no row order.
 *        nav.page_up/down         the page edges; on a list without them: first/last visible
 *                                 row, then a page of scrolling (the page control, else the line
 *                                 control clicked visible rows - 1 times)
 *        nav.region_prev/next     cyclic regions (LB/RB), landing on the region's remembered
 *                                 node; a region with a tab clicks the tab first and lands on
 *                                 the content once it is there (up to a few polls). One region
 *                                 or none: a declared edge (nav.bump dir region_prev/next)
 *        nav.activate             the node's activation; nav.secondary / nav.tertiary its X / Y
 *        nav.commit               the screen's commit node
 *        nav.back                 the screen's back rule ("edge": nav.bump, nothing else)
 *        nav.scroll_up/down       one step of the focused list's scroll control; focus follows
 *                                 its item and is clamped to the visible rows
 *      Activations: click / right_click / hold_click (on the node's or the named node's
 *      element, through the pointer driver), key: (inject_key), host: and cmd: (queued for
 *      fgp_safe_point via bindings::run_text), open_osk (clicks the field until the OSK
 *      exists), sequences.
 *      List ends: with item_key, a scroll whose next press finds the identity set unchanged
 *      was the true end (the last scroll per list and direction is remembered; leaving the list
 *      forgets it). A press while a scroll click is still in flight queues one more scroll and
 *      is never taken for the end.
 *      Adjusters: inc/dec activations, else the adjust_control_of +/- button (one per row when
 *      bound by a code range). With a value_query (adjuster_value) a step whose value is
 *      unchanged after the engine had it is the limit: a declared-edge bump. A held step grows
 *      by repeat.adjust_accel_x (page steps repeat.adjust_page_accel_x) after
 *      repeat.adjust_accel_ms. The value is in FocusInfo and the state JSON.
 *      Computed edges: the nearest member of the node's ring (its region, else the screen)
 *      that way, else the next in ring order; a run of presses in one direction skips members
 *      already visited in that run, so it visits all of them (UX §4.17).
 *      Memory: per screen (and subject key) the node, every region's node and every list's
 *      item; screens entered by memory get all three back.
 *   6. Guards: an `entry` guard ignores nav actions for its tunable after the push; a
 *      `reply_set` guard ignores activations for its tunable whenever the list's identity set
 *      changes (not only on entry).
 *   7. The cursor follows focus (pointer::place at the hotspot = the centre of the click rect).
 *      Resume from mouse: after a mouse -> pad switch (except the context's first), focus jumps
 *      to the bound element under the cursor and that tick's actions are swallowed.
 *   8. In pad mode the focus frame (overlay, L14) is drawn around the highlight rect.
 *
 * Not applied yet (logged once per screen): screen and node `bindings` overrides; adjusters
 * repeat at the nav rate of the ui bindings (repeat.adjust_delay_ms / _rate_ms are not switched
 * in per node). Glyph badges are drawn by the overlay hud (overlay/hud.h) from live_view();
 * there is no hint bar (owner decision 2026-12-19).
 *
 * State JSON (modules.focus): mode ("off" | "graph" | "fallback"), screen, node (the harness
 * `focus` alias), item, identity, value (adjusters with a value_query), rect, focus_rect,
 * stack, queued_clicks, osk, fallback.
 */
#ifndef FGP_FOCUS_RUNTIME_H
#define FGP_FOCUS_RUNTIME_H

#include "core/ctx_internal.h"
#include "focus/graph.h"
#include "focus/ui.h"

#include <cstdint>
#include <string>
#include <vector>

namespace fgp {
namespace focus {

struct FocusInfo {
    const Screen *screen = nullptr; /* top frame's screen; null in fallback mode or when off */
    int node = -1, item = -1;
    int32_t identity = -1;
    int32_t window_id = -1, element_id = -1;
    fgp_rect rect{0, 0, 0, 0};  /* click rect */
    fgp_rect focus{0, 0, 0, 0}; /* highlight rect */
    bool has_value = false;     /* an adjuster whose value_query answered */
    int32_t value = 0;
    bool adjusting =
        false; /* a watched step is waiting for its value check (limit bump comes later) */
    bool fallback = false;
    int rung = 0;
    int depth = 0; /* screen stack depth */
};

/** Value of adjuster `n` (its value_query: "name" asks query_int(name, arg) with arg = the
 *  "(arg)" part, else the list item's identity, else 0; "lib:<node>" asks the library-drawn
 *  page). false when the node has no value_query or nobody answers. The runtime and the live
 *  walker share it. */
bool adjuster_value(Ctx &ctx, const Node &n, int32_t identity, int32_t *out);

/* ---- on-screen keyboard seam (UX §4.23; the keyboard itself is O01, dropped) ---------------
 *
 * A text field's open_osk activation (A or X by default) asks the registered provider to open
 * the keyboard for that field. The runtime owns the session:
 *   - it sets the context variable "osk" while the keyboard is open, emits
 *     {"event":"osk","state":"open"|"closed",...}, and routes no action to the graph meanwhile.
 *     No rule reads the variable since the `osk` binding context was deleted (owner, F4); a
 *     provider that wants its own bindings has to add that context and rule back;
 *   - it asks the provider every tick whether the keyboard is still open; once it is not
 *     (Done, B, or a physical keyboard), it clears the variable (the base context changes
 *     back, which suppresses held buttons: the B that closed it never reaches the prompt) and
 *     puts the cursor back on the field;
 *   - it closes the keyboard itself (provider close) when the field's screen goes away or the
 *     UI context ends.
 * Without a provider, open_osk clicks the field (a physical keyboard still types into it) and
 * logs once. The provider types through the host (inject_key); the runtime never does. */
struct TextInput {
    bool active = false; /* between FGP_N_TEXT_INPUT_BEGIN and _END */
    int32_t max_len = -1;
    fgp_rect rect{0, 0, 0, 0}; /* the engine's field, logical */
};

struct OskRequest {
    std::string screen, node;    /* graph screen and text-field node ids */
    int item = -1;               /* list row, for lists of text fields */
    fgp_rect field{0, 0, 0, 0};  /* the node's click rect */
    fgp_rect window{0, 0, 0, 0}; /* its screen window (place the keyboard above or below) */
    OskSpec spec;                /* charset, max_len, auto_open from the graph */
    TextInput engine;            /* the engine's own text entry, when it reported one */
    bool auto_opened = false;    /* opened by "auto_open" on entry, not by a press */
};

struct OskProvider {
    void *user = nullptr;
    /** Open for `req`; false = refused (the runtime then clicks the field). */
    bool (*open)(Ctx &ctx, void *user, const OskRequest &req) = nullptr;
    /** Polled every tick while a session is open. */
    bool (*is_open)(Ctx &ctx, void *user) = nullptr;
    /** Close without accepting (the field's screen went away). */
    void (*close)(Ctx &ctx, void *user) = nullptr;
};

/** Register the keyboard; nullptr unregisters (closing an open session). Unused: the OSK (task O01)
 *  was dropped by the owner on 2026-12-19; the seam is kept only so existing screens and tests stay
 * valid. */
void set_osk_provider(Ctx &ctx, const OskProvider *p);

/** A keyboard session is open (the runtime routes nothing to the graph). */
bool osk_open(Ctx &ctx);

/** What has focus after the last tick. false when nothing has (outside UI contexts, or the
 *  module is not running). */
bool current(Ctx &ctx, FocusInfo *out);

/** The top frame's resolution of this tick, for the badges (overlay hud, task G02): every
 *  resolved node of the screen and the UI state it was resolved against. Valid until the focus
 *  module's next tick. false outside graph mode. */
struct LiveView {
    const Screen *screen = nullptr;
    const UiState *ui = nullptr;
    int window = -1; /* index into ui->windows of the window the screen matched */
    const std::vector<Resolved> *res = nullptr;
};
bool live_view(Ctx &ctx, LiveView *out);

/** The engine menu held with A (nav.hold_menu, V01): the screen and node it was opened on.
 *  false when none is held. For the badge on the highlighted icon. */
struct HoldMenuInfo {
    const Screen *screen = nullptr;
    int node = -1;
};
bool hold_menu(Ctx &ctx, HoldMenuInfo *out);

/** The item wheel (hold A on a node with hold_wheel, widgets/wheel.h): what the focused node
 *  offers right now. wheel_target() snapshots the target (screen, node, item, identity) and
 *  evaluates every verb's `when` rule; run_wheel_verb() queues a verb for that snapshot, run at
 *  the focus module's next tick only if the same target still has focus (else dropped, logged).
 *  false: no graph frame, or the focused node has no hold_wheel. */
struct WheelVerbView {
    std::string id;
    bool offered = false;
};
struct WheelTarget {
    std::string wheel;         /* data/wheels/<wheel>.json */
    std::string name;          /* first line of hold_wheel.name_query, "" without one */
    fgp_rect rect{0, 0, 0, 0}; /* the target's click rect (absolute logical) */
    std::vector<WheelVerbView> verbs;
    uint32_t token = 0; /* pass back to run_wheel_verb */
};
bool wheel_target(Ctx &ctx, WheelTarget *out);
bool run_wheel_verb(Ctx &ctx, uint32_t token, const std::string &verb);
/** Run the focused node's A activation at the next tick, as a tap of A would (a hold of A that
 *  opens no wheel: the node has no hold_wheel). false when there is no graph frame. */
bool request_activate(Ctx &ctx);

/** The word beside a badge of the focused node (overlay/hud.h): `action` "nav.activate",
 *  "nav.secondary" or "nav.tertiary" gives that activation's label (an if activation: the label
 *  of the branch its rule picks now for the focused target, else its own); "hold" gives
 *  hold_wheel.label. "" when there is none, or no graph frame. */
std::string badge_label(Ctx &ctx, const std::string &action);

/** A menu: activation (the engine's press-and-hold menu, picked with the held pointer) is in
 *  progress; the screen takes no other activation meanwhile. */
bool menu_pick_busy(Ctx &ctx);

/** "off", "graph" or "fallback". */
const char *mode(Ctx &ctx);

/** nav.bump events emitted so far (declared edges, back "edge", failed moves). The live walker
 *  (harness/walker.h) compares it across a press. */
uint32_t bump_count(Ctx &ctx);

/** Move focus on the top frame to `node` (item for lists, -1 = remembered/first). Applied at
 *  the next tick's resolution; false if there is no frame or no such node. For tests and the
 *  live walker. */
bool request_focus(Ctx &ctx, const char *node, int item);

/** Scroll list `node` of the top frame by `clicks` line steps (down or up) through its scroll
 *  control, as RS does (focus follows its item, clamped to the visible rows). Applied at a
 *  later tick, once no click is in flight. false if there is no graph frame or no such list.
 *  For modules that keep a list in step with their own selection (world map, WM1). */
bool request_scroll(Ctx &ctx, const char *node, bool down, int clicks);

/** Busy: a request_scroll is waiting or a click is in flight. Failed: the last request found
 *  no enabled scroll control or the list's true end. Idle otherwise. */
enum class ScrollState { Idle, Busy, Failed };
ScrollState scroll_state(Ctx &ctx);

} // namespace focus
} // namespace fgp

#endif
