/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Use-on targeting (architecture §3.13 `targeting.use`, UX §4.5, task U01). Module `world_use`,
 * after `candidates` and before `world_focus`.
 *
 * The engine waits for a target for a skill or an item (its use cursor: a skill picked in the
 * Skilldex, or the active hand's item when that item is used on something). There is no marker:
 * the target is the world focus (focus.h), which in this context ranges over the legal set built
 * here, chosen by D-pad stepping or LB browsing. A applies, B cancels.
 *
 *   mode     query_text "use.mode": first_aid doctor lockpick steal traps science repair, or
 *            item (also when the host does not answer). query_text "use.label" names it for the
 *            badge ("[A] Lockpick"); without it an English default.
 *   set      enum_objects(FGP_Q_INTERACTABLE | FGP_Q_SELF | FGP_Q_SCRIPTED, on screen) at
 *            candidates.enum_hz while the context is active, filtered by the mode (UX §4.5 table):
 *              first_aid, doctor   Self, living critters
 *              lockpick            doors, containers
 *              steal               living critters, then containers
 *              traps               doors, containers, scenery, ground items
 *              science, repair     usable scenery, living critters
 *              item                Self, every candidate but exit grids, plus scripted scenery
 *            Self (the player, named "Self") is always first where listed; then the mode's
 *            groups; stepping orders each group by cycle.order.
 *   first    on entry: the exploration focus if it is legal, else Self where listed, else the
 *            nearest (focus.cc applies it, source "use").
 *   A        targeting.confirm: FGP_CMD_USE_SKILL_ON (skill modes) or FGP_CMD_USE_ITEM_ON (item)
 *            on the focused target with arg -1, "what the engine is waiting with": the host runs
 *            exactly what its own click in that mode runs (walk there, AP, scripts, XP), and
 *            drops the use cursor. A direct command rather than a click on the hot point, because
 *            a hot point is not always clickable (live: a door at the top of the view sat in the
 *            engine's clipped map-edge area, and the click hit nothing and dropped the mode).
 *            With nothing focused A does nothing. One command per press.
 *   B        targeting.cancel: FGP_CMD_HOST_ACTION "cancel_use" (the engine drops its use
 *            cursor, nothing is spent).
 *
 * Events: {"event":"targeting_use","phase":"enter"|"exit"|"confirm"|"cancel"|"refused",...}.
 * State JSON `world_use`: {active, mode, label, count, targets[{handle, name, kind, hex, tile,
 * x, y, group}], focus{handle, name, tile}, entries, confirms, cancels, refused, enums, last{phase,
 * mode, target, name, x, y}}.
 */
#ifndef FGP_WORLD_USE_H
#define FGP_WORLD_USE_H

#include "core/ctx_internal.h"

#include <string>
#include <vector>

namespace fgp {
namespace world {
namespace use {

enum class Mode { Item, FirstAid, Doctor, Lockpick, Steal, Traps, Science, Repair };

/** "first_aid" ... "item"; unknown names are Item. */
Mode mode_from_name(const char *name);
const char *mode_name(Mode m);
/** The badge word when the host gives none ("First Aid", "Use", ...). */
const char *default_label(Mode m);
/** Self is a target (and first) for this mode. */
bool self_first(Mode m);

/** Whether a thing is a legal target in this mode (the player counts as Self). */
bool legal(const fgp_object &o, Mode m);
/** Stepping group: 0 Self, then the mode's groups (steal: critters 1, containers 2; else 1). */
int group(const fgp_object &o, Mode m);
/** An enum_objects result -> the legal set: on screen only, Self first and named "Self", then by
 *  group, hex distance and handle. */
std::vector<fgp_object> build(const fgp_object *objs, int n, Mode m);
/** First selection on entry: `focus` when in the set, else Self when in it, else the nearest
 *  (FGP_HANDLE_NONE for an empty set). */
fgp_handle first_selection(const std::vector<fgp_object> &set, fgp_handle focus);

/** The context is active and the hex map is up. */
bool active(Ctx &ctx);
/** The legal set now (empty when not active). */
std::vector<fgp_object> targets(Ctx &ctx);
/** Stepping groups for a set (one per entry, see group()). */
std::vector<int> groups(Ctx &ctx, const std::vector<fgp_object> &set);
/** Re-enumerate now (stepping or browsing starts). False when not active. */
bool refresh(Ctx &ctx);
/** The badge word while active, else "". */
std::string verb(Ctx &ctx);

} // namespace use
} // namespace world
} // namespace fgp

extern const fgp::Module fgp_module_world_use;

#endif
