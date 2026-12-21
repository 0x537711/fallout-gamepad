/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Combat targeting acts (architecture §3.7 "Combat specifics", §3.13; UX §2.3 combat column,
 * §4.4; task X01). Module `combat`, after `world_act`.
 *
 * The target is the world focus (focus.h): in combat.turn its set is `targets` (hostiles, other
 * critters, objects), stepped with the D-pad and browsed with hold LB, and the automatic focus
 * follows first_target() instead of the walking heuristics (focus.cc). The action wheel (hold A,
 * hold RB) opens on the same focus (widgets/wheel.h), never on the destination hex.
 *
 *   attack.fire   RT tap   FGP_CMD_ATTACK on the focused target (arg 0; phase COMBAT_TURN). The
 *                          engine's own attack runs (AP, ammo, range, refusals unchanged).
 *   attack.aimed  RT hold  the same with arg 1: the host opens its body-part screen.
 *                 Neither fires when there is no target: the first press only selects
 *                 first_target(). A target that vanished, or a focus that was replaced
 *                 automatically within combat.retarget_guard_ms (the old one died or left the
 *                 screen), drops the press ({"event":"bump","module":"combat","why":"retarget"}).
 *                 A target without FGP_OF_HOSTILE gets arg2 = 1 while combat.confirm_nonhostile
 *                 is on: the host asks "Attack <name>?" first, with No focused.
 *   Exploration (world.walk, UX §4.4 "Out-of-combat attack"): while
 *                 query_int("player.attack_ready") is 1 (the active hand attacks: a weapon or
 *                 unarmed, not reloading) and the focus is a living critter or a door, RT tap /
 *                 hold queue the same FGP_CMD_ATTACK in FGP_PHASE_WORLD: the engine's crosshair
 *                 click, which starts combat with the player's attack (aimed: the body-part
 *                 screen in the first turn). Same non-hostile confirm. Otherwise RT tap queues
 *                 host action "use_active_item" (the item button) and hold RT does nothing.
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
 *
 * State JSON `combat`: active, target, panel, can_end, tile_attack_legal, ground, last{type,
 * target, aimed, confirm, tile}, counts{attacks, aimed, selects, dropped, end_turns, end_combats,
 * ground_attacks, explore_attacks, item_uses}. Events {"event":"combat","what":"attack"|"aimed"|
 * "select"|"end_turn"|"end_combat"|"ground"|"use_item"}.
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

} // namespace combat
} // namespace world
} // namespace fgp

extern const fgp::Module fgp_module_combat;

#endif
