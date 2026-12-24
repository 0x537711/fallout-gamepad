/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Input contexts (architecture §3.3, UX §2.8). Data: data/contexts.json, plus "contexts" /
 * "rules" sections of any config layer (a higher layer overrides a context by id, and its rules
 * are evaluated before lower layers' rules).
 *
 * The context stack:
 *
 *   base       resolved every tick by the ordered rules (first match wins) from host state:
 *              condition bits, screen tag, top-window tag, engine cursor mode, the hex map, and
 *              library mode variables (set_var).
 *   overlays   pushed on top while a held mode or a wheel is active (push/pop; the binding
 *              layer pushes the contexts whose `pushed_by` names an action that just started).
 *              An overlay without a parent sits on whatever is below it (world.look inherits
 *              the active world context); one with a parent replaces what is below it
 *              (radial.object -> global).
 *
 * chain() is the binding lookup order, innermost first. A change of the *base* context is a
 * context change in the UX sense: the module runs reset_all(ContextChange) (held buttons are
 * suppressed until released, synthetic input is released, overlays are dropped) and emits
 * {"event":"context",...}. Pushing or popping an overlay is not: the held button that pushed it
 * must keep working. Any release-all (focus loss, recovery chord, ...) drops the overlays.
 *
 * Names are resolved at the first tick (conditions are registered by then). Problems are
 * collected in issues() with a stable code and logged; an unknown condition is a warning and
 * never matches, so an adapter that does not report a condition simply never enters that
 * context.
 *
 * Module `context` runs after `gestures` and before `bindings`.
 */
#ifndef FGP_CONTEXT_CONTEXT_H
#define FGP_CONTEXT_CONTEXT_H

#include "core/ctx_internal.h"

#include <cstdint>
#include <string>
#include <vector>

namespace fgp {

/** A data problem found while loading contexts or bindings. Codes are stable (tests, the
 *  validator and the remap screen key on them). */
struct Issue {
    bool error;        /* false: warning */
    std::string code;  /* e.g. "ctx.unknown_parent", "bind.stick_click" */
    std::string where; /* "<origin>: <json path>" */
    std::string message;
};

namespace context {

struct Def {
    std::string id;
    std::string parent; /* "" = root (or, for an overlay, whatever is below it) */
    bool overlay = false;
    std::vector<std::string> pushed_by;
    bool has_requires = false;
    std::vector<std::string> required;
    std::string entry_guard; /* tunable key (ms) or "" */
    std::string doc, origin;
    int parent_index = -1; /* resolved */
};

/** Number of contexts; definition by index; index of an id (-1 if unknown). */
int count(Ctx &ctx);
const Def *def(Ctx &ctx, int index);
int find(Ctx &ctx, const char *id);
const char *id_of(Ctx &ctx, int index); /* "" for an invalid index */
/** True when some rule can resolve to context `index` (a base context the player can be in). */
bool resolvable(Ctx &ctx, int index);

/** Binding lookup order, innermost first (top overlay ... base ... root). */
const std::vector<int> &chain(Ctx &ctx);
/** The resolved base context and the top of the stack (-1 before the first tick). */
int base(Ctx &ctx);
int top(Ctx &ctx);
/** Changes whenever chain() changes. */
uint32_t generation(Ctx &ctx);
/** Changes on every combat turn boundary the host reports (FGP_N_PLAYER_TURN_BEGIN / _END,
 *  B3). A turn may pass with no tick (a host that does not tick during the other combatants'
 *  turns, or combatants that never animate), so a module that keys a turn-start or turn-end rule
 *  on seeing a non-combat.turn tick in between also compares this with the value it saw last: a
 *  change means "the player's turn ended since my last tick". 0 until the first notification;
 *  never changes for a host that sends none.
 *
 *  Turn changes (F1): a base change between combat.turn and combat.wait (the host ticks during
 *  the other turns) keeps the overlays and calls no reset_all, as a turn with no tick in between
 *  always did, unless the tunable combat.release_on_turn_change is on: then it clears them and
 *  calls reset_all(TurnBoundary), and a reported boundary that no tick saw does so once at the
 *  next combat.turn tick. State JSON turn_notify.{changes, resets}. */
uint32_t turn_generation(Ctx &ctx);
/** ctx.now_us at which the base context last changed. */
uint64_t base_since(Ctx &ctx);
/** The base context changed during the current tick. */
bool base_changed_this_tick(Ctx &ctx);

/** Push an overlay context (no-op if already on the stack). false if unknown. */
bool push(Ctx &ctx, int index);
/** Remove an overlay wherever it is on the stack. false if it was not there. */
bool pop(Ctx &ctx, int index);
/** Overlays currently pushed, bottom first. */
const std::vector<int> &overlays(Ctx &ctx);

/** Library mode variables used by rules ("targeting.attack", "ui.unmapped", ...).
 *  Takes effect at the next resolution. */
void set_var(Ctx &ctx, const char *name, int value);
int var(Ctx &ctx, const char *name);

/** Evaluate the rules against `hs` (and the current variables) without changing anything. */
int resolve(Ctx &ctx, const fgp_host_state &hs);

/** Re-read the data now (it is also re-read whenever the config generation changes). */
void reload(Ctx &ctx);

/** Load problems (contexts and rules). */
const std::vector<Issue> &issues(Ctx &ctx);

/** Changes when the context definitions are reloaded. */
uint32_t data_generation(Ctx &ctx);

} // namespace context
} // namespace fgp

#endif
