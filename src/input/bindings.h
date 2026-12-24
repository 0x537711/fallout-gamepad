/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Bindings and action dispatch (architecture §3.2-3.3, UX §2, §7 Remapping).
 *
 * DATA. A binding set (data/bindings/default.json) maps, per context, each input to a gesture
 * shape and actions; schema data/schema/bindings.schema.json. Layers, lowest first:
 *   data/bindings/default.json -> the preset (data/bindings/<preset>.json, chosen by the highest
 *   layer's "bindings": {"preset": ...}) -> the "bindings" sections of the profile, mod and user
 *   layers (fallout-gamepad.json: remapping is a user diff in MVP).
 * Each layer replaces whole input entries and stick roles; "remap" and "swap_sticks" are taken
 * from the highest layer that sets them.
 *
 * An input entry is an action string (press shape), "none" (blocks inheritance), or an object:
 *   press [+ repeat nav|adjust]          Press
 *   tap and/or hold [+ threshold]        TapHold
 *   hold_confirm [+ tap] [+ confirm]     HoldConfirm (progress ring)
 *   wheel [+ tap] [+ aim] [+ toggle]     HoldRelease (wheels)
 *   held [+ tap] [+ aim]                 HeldMode (LT camera, LB loot, a held select.browse)
 * plus "variants": {"tunable": "<enum or bool key>", "<value>": {entry}}: the toggle versions
 * of wheels, camera and end turn are variants selected by the hold.*_mode tunables.
 *
 * LOOKUP. For each input, the active context chain (context::chain, innermost first) is walked;
 * the first context with an entry wins. The result is handed to the gesture engine as a Spec
 * whenever the chain, the data or a tunable changes.
 *
 * ACTIONS. Every gesture event becomes an action with a phase:
 *   key:<name>       resolve_key at load; inject_key down+up on press/repeat/tap/hold/confirm,
 *                    down on enter and up on exit for held shapes
 *   host:<name>      resolve_action at load; FGP_CMD_HOST_ACTION queued for fgp_safe_point
 *   cmd:<type>[:a[:b]]  an fgp_command without a target (stop_move, center_on, ...), queued
 *   seq:[a,b,...]    (or a JSON array) each in order
 *   movie.skip:<a>   the first press arms (toast "Press again to skip"); a second press within
 *                    guard.movie_skip_window_ms runs <a> once
 *   radial.close, radial.pick, select.cancel   handled here (overlay stack, gesture cancel);
 *                    the wheel widget (widgets/wheel.h) also reads the radial.* events

 *   any other id     (nav.*, world.*, camera.*, ...) queued for this tick in
 *                    actions() for the module that implements it; ids are checked against the
 *                    UX vocabulary at load
 * An action that some context lists in `pushed_by` pushes that overlay when it starts (enter,
 * open, or a one-shot phase) and pops it when it ends (exit, cancel, or a wheel release that
 * picked something). Wheels released with nothing aimed stay open (UX §2.4): radial.pick or
 * radial.close (A / B inside the wheel) end them.
 *
 * RULES ENFORCED.
 *   - A base-context change drops the events of that tick; the gesture engine has already
 *     suppressed every held input (entry suppression, UX §2.2).
 *   - entry_guard (contexts.json): inputs are ignored for that long after the context opens.
 *   - Stick clicks (UX §2.2, §5.4): L3 can never be bound or remapped onto; R3 can be bound only
 *     where the context gives the right stick no job, and at run time it is ignored while a held
 *     mode or overlay gives the right stick one. Stick clicks follow their stick under
 *     swap_sticks.
 *   - Context `requires`: every listed action stays bound in that context and its descendants;
 *     a layer that unbinds one has its entries for the offending contexts dropped.
 *
 * Module `bindings` runs after `context`. Consumers (focus runtime, world modules, overlay)
 * read actions() in their own tick and the stick roles with stick().
 */
#ifndef FGP_INPUT_BINDINGS_H
#define FGP_INPUT_BINDINGS_H

#include "context/context.h"
#include "core/ctx_internal.h"
#include "input/gesture.h"

#include <cstdint>
#include <string>
#include <vector>

namespace fgp {
namespace bindings {

/** Gesture slots of one input entry. */
enum class Slot : uint8_t { Press, Tap, Hold, Confirm, Wheel, Held, Count };
const char *slot_name(Slot s);

enum class Phase : uint8_t {
    Press,
    Repeat,
    Tap,
    Hold,
    Confirm,
    Open,
    Release,
    Enter,
    Exit,
    Cancel
};
const char *phase_name(Phase p);

/** Stick roles (architecture v4 §3.3). */
enum class Role : uint8_t { Inherit, Off, Walk, Dest, SteerParty, Select, Pan, Scroll, Nav, Wheel };
const char *role_name(Role r);
enum class Stick : uint8_t { Left, Right };

enum class ActKind : uint8_t { None, Named, Key, Host, Cmd, Seq, MovieSkip };

struct Action {
    ActKind kind = ActKind::None;
    std::string text;  /* as written (Seq: the joined children) */
    std::string name;  /* Named: the id; Key/Host: the name; Cmd: the type name */
    int32_t code = -1; /* Key: resolved key; Host: action id; Cmd: fgp_command_type */
    int32_t arg = 0, arg2 = 0;
    bool resolved = true;      /* Key/Host resolved by the host */
    std::vector<Action> items; /* Seq children; MovieSkip: [0] = the skip action */
};

/** One input's effective entry in one context (variant already selected). */
struct Binding {
    int input = -1;
    int context = -1;
    bool none = false;    /* "none": blocks inheritance, binds nothing */
    bool pending = false; /* consumer not built yet */
    gesture::Spec spec;   /* key strings point into the strings below */
    Action act[int(Slot::Count)];
    std::string threshold, confirm;
    std::string origin, path; /* where the entry was defined */
    std::string label;
};

/** A named action that fired this tick (consumers read these). */
struct ActionEvent {
    const Action *action; /* valid during the tick */
    Phase phase;
    int input;
    int context; /* context the binding came from */
    bool aimed;
    float ax, ay;
    uint64_t t_us;
};

/** Named actions of the current tick, in order. */
const std::vector<ActionEvent> &actions(Ctx &ctx);
/** True when `id` fired this tick in one of the given phases (test and consumer helper). */
bool fired(Ctx &ctx, const char *id, Phase phase);

/** Effective binding of `input` in the active chain (nullptr: unbound or blocked). */
const Binding *lookup(Ctx &ctx, int input);
/** Effective binding of `input` for the chain that starts at context `index`. */
const Binding *lookup_in(Ctx &ctx, int context_index, int input);

/** Logical role of a stick in the active chain (never Inherit; Off when nothing says). */
Role stick_role(Ctx &ctx, Stick logical);
/** Logical role of a stick for the chain that starts at context `index` (as lookup_in). */
Role stick_role_in(Ctx &ctx, int context_index, Stick logical);

/** Changes at every (re)load of the binding tables: preset, layers, contexts or tunables
 *  (variants). Consumers that cache something built from the tables compare it. */
uint32_t generation(Ctx &ctx);
/** The stick (after remapping) that has `role` now, from the merged device state. false (and
 *  0, 0) when no stick has the role. */
bool stick(Ctx &ctx, Role role, float *x, float *y);

/** Active binding preset ("default" unless a layer chooses another). */
const char *preset(Ctx &ctx);
/** Session override of the preset (nullptr or "" = back to the layered choice). */
int set_preset(Ctx &ctx, const char *name);

/** Data problems from the last load (codes "bind.*"). */
const std::vector<Issue> &issues(Ctx &ctx);

/** The physical input a pad must press to produce logical `input` under the active remap and
 *  swap_sticks (identity without them); -1 when no physical input maps there. Logical
 *  left-stick directions come from the right stick under swap_sticks: *right_stick is set and
 *  the direction is returned unchanged. The logical right-stick steps (rs_up, rs_down) come from
 *  the left stick's up / down then: ls_up / ls_down is returned. For the live walker, which
 *  presses through the device, and the HUD's glyphs. */
int physical_input(Ctx &ctx, int logical, bool *right_stick);

/** The physical pad button whose binding in context `context_id` (with inheritance) holds the
 *  held mode `action` (a "held" slot), or -1 when no button does. The choose-audit's
 *  loot-stepping gate finds the loot modifier (target.loot in world.walk) with it. */
int physical_button_for_held(Ctx &ctx, const char *context_id, const char *action);

/** true when the active bindings swap the sticks (swap_sticks, e.g. the southpaw preset). */
bool sticks_swapped(Ctx &ctx);

/** The physical input name a pad must press for logical `input`: the full inverse of the
 *  remap and swap_sticks (frame_filter). Under swap_sticks the logical left-stick directions
 *  come from the right stick ("rs_up", "rs_down", "rs_left", "rs_right"; these four are not
 *  input names) and the logical right-stick up/down from the left stick ("ls_up", "ls_down");
 *  L3 and R3 swap. *right_stick is set when the physical input is on the right stick. "" when
 *  no physical input maps there. The Controls help page names inputs with it. */
std::string physical_name(Ctx &ctx, int logical, bool *right_stick);

/** Input index by name ("a", "dpad_up", "lt", "ls_left", ...) or -1. */
int input_index(const char *name);

/** Run one action written like a binding action ("key:<k>", "host:<a>", "cmd:<c>", "seq:[...]")
 *  once, as a press, on behalf of another module (the focus runtime's key:/host:/cmd:
 *  activations). Host commands join the queue performed at the next fgp_safe_point. Named
 *  actions are refused. false (with *err) when the text does not parse or is refused. */
bool run_text(Ctx &ctx, const char *text, std::string *err);

/** Close every open wheel overlay (radial.object, radial.shortcuts) as radial.close does, and
 *  gate the left stick until neutral. The wheel widget uses it when it closes on its own. */
void close_wheels(Ctx &ctx);

/** Raw deflection of logical stick `logical` (after the device deadzones and swap_sticks,
 *  ignoring roles and the left-stick gate). The wheel widget steers with it. */
bool logical_stick(Ctx &ctx, Stick logical, float *x, float *y);

/** Queue a ready-made command (a target, phases, map_generation already set by the caller) for
 *  the next fgp_safe_point of a phase it lists. The world acts (world/act.cc) use it.
 *  A FGP_PHASE_COMBAT_WAIT safe point (F1: the other combatants' turns) runs what lists that
 *  phase and drops the rest instead of keeping it, with the toast "Enemy turn"; state JSON
 *  wait_dropped counts them. */
bool enqueue(Ctx &ctx, const fgp_command &cmd);

/** Queued commands not yet performed (tests, state dump). */
int queued_commands(Ctx &ctx);

} // namespace bindings
} // namespace fgp

#endif
