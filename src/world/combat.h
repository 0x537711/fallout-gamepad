/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Combat targeting acts (architecture §3.7 "Combat specifics", §3.13; UX §2.3 combat column,
 * §4.4; task X01). Module `combat`, after `world_act`.
 *
 * The target is the world focus (focus.h): in combat.turn its set is `targets` (hostiles, other
 * critters, objects), stepped with the D-pad and browsed with the right stick, and the automatic
 * focus follows first_target() instead of the walking heuristics (focus.cc). The action wheel (hold
 * A, hold RB) opens on the same focus (widgets/wheel.h), never on the destination hex.
 *
 *   attack.fire   RT tap   FGP_CMD_ATTACK on the focused target (arg 0; phase COMBAT_TURN) when
 *                          it is a living critter. The engine's own attack runs (AP, ammo, range,
 *                          refusals unchanged).
 *   attack.aimed  RT hold  the same with arg 1: the host opens its body-part screen.
 *                 Neither fires when there is no target: the first press only selects
 *                 first_target(). A target that vanished, or a focus that was replaced
 *                 automatically within combat.retarget_guard_ms (the old one died or left the
 *                 screen), drops the press ({"event":"bump","module":"combat","why":"retarget"}).
 *                 On a focus that is not a living critter (a door, container, scenery, item or
 *                 corpse) RT does nothing ({"event":"bump",...,"why":"not_critter"}; owner
 *                 feedback 2026-12-21: RT kept attacking doors). Not the item button either: with
 *                 a weapon that arms the engine's crosshair.
 *                 A target without FGP_OF_HOSTILE gets arg2 = 1 while combat.confirm_nonhostile
 *                 is on: the host asks "Attack <name>?" first, with No focused.
 *   Exploration (world.walk, UX §4.4 "Out-of-combat attack"): RT never attacks. Tap RT queues
 *                 host action "use_active_item" (the item button: with a weapon or unarmed the
 *                 engine enters combat without an attack, with a tool or drug it uses it); hold
 *                 RT does nothing. Hold Y or the item button starts combat; RT then attacks.
 *   combat.end    Y hold-to-confirm: query_int("combat.can_end") 1 queues host action
 *                 "end_combat", else "end_turn". Unknown query: "end_turn".
 *
 * Ground (tier 3). While query_int("combat.tile_attack_legal") is 1 (asked once per turn) and the
 * combat.ground_target tunable is on, a "Ground" pseudo-candidate (handle kGroundHandle, no
 * outline) closes the target list while the destination hex is shown; RT on it queues
 * FGP_CMD_ATTACK_TILE (arg = the destination tile). The fallout2-ce adapter reports 0: the engine
 * attacks only objects (a critter or a door), never a hex, so Ground never shows there.
 *
 * Panel (UX §4.4 "Target panel"). In combat.turn, below the focus label: hit chance, the AP cost
 * of the current mode and "blocked" / "out of range" from query_target (combat.panel).
 *   Reach (T3.2, combat.approach_panel). A living critter out of range while the current mode is
 *   melee or unarmed (query_int "combat.melee_mode" 1) reads "Reach N + attack M = T AP", plus
 *   "  K AP short" when T exceeds the AP left (free move pays only for walking). N is
 *   query_int("combat.approach.ap", target tile): the AP after free move of the engine's own
 *   path to the hex before the target. The reach queries run only when (target, its tile,
 *   player tile, AP, map generation) changes.
 *
 *   combat.approach  (unbound by default; the action wheel's down-right Approach wedge is the
 *                 same verb) Press/Tap/Hold: the attack press guard (browsing, press_target,
 *                 retarget guard, revalidate, a living critter), then the host's
 *                 FGP_RADIAL_APPROACH entry from query_object_actions is sent as
 *                 FGP_CMD_RADIAL_PICK (phase COMBAT_TURN), the same command the wedge sends. The
 *                 host walks to the target as a mouse move-click on its hex would (same AP + free
 *                 move budget, walk/run choice and stopping hex). Without the entry: bump
 *                 "no_approach". Never followed by an attack (no chaining). walk.run_source and
 *                 the stick do not apply: the run rule is the host's (the mouse's).
 *
 * State JSON `combat`: active, target, panel, can_end, tile_attack_legal, ground, last{type,
 * target, aimed, confirm, tile}, reach{steps, ap, landing_steps, melee}, counts{attacks, aimed,
 * selects, dropped, end_turns, end_combats, ground_attacks, not_critter, item_uses, approaches}.
 * Events {"event":"combat","what":"attack"|"aimed"|"select"|"end_turn"|"end_combat"|"ground"|
 * "use_item"|"approach"}.
 */
#ifndef FGP_WORLD_COMBAT_H
#define FGP_WORLD_COMBAT_H

#include "core/ctx_internal.h"

#include <string>
#include <vector>

namespace fgp {
namespace world {
namespace combat {

/** The library's pseudo handle for "Ground" (never a host handle). */
constexpr fgp_handle kGroundHandle = ~fgp_handle(0);

/** First selection of a turn (UX §4.4 Target list): `last` if it is in `set` as a living critter,
 *  else the nearest living conscious hostile in line of sight, else the nearest such hostile,
 *  else FGP_HANDLE_NONE. `set` is the `targets` set (any order). Pure. */
fgp_handle first_target(const std::vector<fgp_object> &set, fgp_handle last);

/** The "Ground" pseudo-candidate when it is offered now (see above). */
bool ground(Ctx &ctx, fgp_object *out);

/** Draw commands / items (the panel) the module emitted in the last tick (the audit's gate). */
int drawn_cmds(Ctx &ctx);
int drawn_items(Ctx &ctx);

/** The panel text for a target ("75%  4 AP  blocked"), "" when there is nothing to say. Pure. */
std::string panel_text(const fgp_target_info &ti);

/** The approach to an out-of-range target (host queries combat.approach.*; -1 = unknown). */
struct Reach {
    int32_t steps = -1, ap = -1, landing_steps = -1;
    bool melee = false;
};

/** With a reach (melee, steps > 0, ap and ti.ap_cost known): "Reach N + attack M = T AP", then
 *  "  K AP short" when T > ti.ap_have, then "  blocked". Otherwise panel_text(ti). Pure. */
std::string panel_text(const fgp_target_info &ti, const Reach &r);

} // namespace combat
} // namespace world
} // namespace fgp

extern const fgp::Module fgp_module_combat;

#endif
