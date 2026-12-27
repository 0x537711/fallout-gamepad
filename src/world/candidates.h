/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * World candidates (architecture §3.7 "Candidates", UX §4.3 "Candidates"). The things the world
 * focus can land on, built from host->enum_objects:
 *
 *   all           every on-screen object the host reports for FGP_Q_INTERACTABLE, the player
 *                 excluded. Exit grids are collapsed: of the grid objects with the same name
 *                 (the adapter names them after their destination) only the nearest is kept.
 *   interactable  `all` with FGP_OF_HAS_DEFAULT_ACTION (a default action other than Look).
 *   targets       combat and targeting.attack: living conscious hostiles, then other living
 *                 critters, then interactable objects; each group by hex distance (ties by
 *                 handle, so the order is deterministic). Stepping's own order is cycle.cc's.
 *
 * Budgets (§2.4): the list is re-enumerated at most `candidates.enum_hz` times a second while the
 * hex map is up (fgp_host_state.player_tile >= 0, no screen tag), plus on demand (refresh()).
 * Between enumerations the cached entries are revalidated with query_object at
 * `candidates.revalidate_hz`; revalidate() also runs before any act. A vanished thing (query_object
 * 0, or no longer on screen) drops out at once. A new map_generation empties the list.
 *
 * Highlights go through highlight() so the module knows which outlines it owns: they are cleared
 * when the thing drops out, on a map change and on shutdown.
 *
 * fgp_debug_dump_scene (defined here) writes the scene: player, screen and every candidate with
 * hot point, hex distance, flags, name and set membership (data/schema/scene.schema.json).
 */
#ifndef FGP_WORLD_CANDIDATES_H
#define FGP_WORLD_CANDIDATES_H

#include "core/ctx_internal.h"

#include <cstdint>
#include <vector>

struct cJSON;

namespace fgp {
namespace world {

enum class Set { All, Interactable, Targets };

const char *set_name(Set s);

/** The current candidates of a set (a copy; `all` is the cache itself). Empty off the map. */
std::vector<fgp_object> candidates(Ctx &ctx, Set s);

/** Re-enumerate now (stepping or browsing starts). False when the host has no enum_objects or
 *  the hex map is not up. */
bool refresh(Ctx &ctx);

/** The player's own object (enum_objects with FGP_Q_SELF only, on screen or not), for its
 *  sprite rect. False when the host reports none. */
bool player_object(Ctx &ctx, fgp_object *out);

/** Re-read one thing with query_object. False when the handle is stale or the thing left the
 *  screen; it then also drops out of the cache. *out may be nullptr. */
bool revalidate(Ctx &ctx, fgp_handle h, fgp_object *out);

/** set_object_highlight with bookkeeping. FGP_HL_NONE clears. */
void highlight(Ctx &ctx, fgp_handle h, int32_t style);

/** The style the module last set on h (FGP_HL_NONE when none). */
int32_t highlight_of(Ctx &ctx, fgp_handle h);

/** Number of enumerations / revalidation passes so far (tests, state JSON). */
uint64_t enum_count(Ctx &ctx);
uint64_t revalidation_count(Ctx &ctx);

/* ---- pure helpers (also used by the offline audit) ---- */

/** A raw enum_objects result -> the `all` set: drops the player and off-screen entries, collapses
 *  exit grids by name (nearest kept). Order: hex distance, then handle. */
std::vector<fgp_object> build_all(const fgp_object *objs, int n);

bool in_set(const fgp_object &o, Set s);

/** 0 hostile (living, conscious), 1 other living critter, 2 object, -1 not a target. */
int target_group(const fgp_object &o);

/** A container, or a dead critter, that the adapter reports without FGP_OF_HAS_LOOT (nothing
 *  to take), and not FGP_OF_LOCKED. A locked container never counts as empty (owner, F4): the
 *  engine refuses to open it ("It is locked.", objectUseContainer), so a mouse player cannot
 *  learn its contents, and demote/skip must not tell the pad player either.
 *  cycle.empty_loot (cycle.h step_filter). */
bool is_empty_loot(const fgp_object &o);

/** Something to take things from: a container or a dead critter with FGP_OF_HAS_LOOT, a
 *  container with FGP_OF_LOCKED whatever it holds (owner, F8: as for is_empty_loot, loot
 *  stepping must not tell what a locked container holds), or a ground item (FGP_OBJ_ITEM);
 *  always also FGP_OF_HAS_DEFAULT_ACTION. Loot-only stepping (cyc::Filter::Loot). */
bool is_lootable(const fgp_object &o);

/** The set's members of `all`, in the set's order. */
std::vector<fgp_object> select(const std::vector<fgp_object> &all, Set s);

/** JSON text of an fgp_object kind / the names of its flag bits (scene dump). */
const char *kind_name(uint32_t kind);
void add_flag_names(cJSON *array, uint32_t flags);
/** Inverses for reading scene dumps back (the offline choose-audit): FGP_OBJ_* (0 when
 *  unknown) and one FGP_OF_* bit (0 when unknown). */
uint32_t kind_from_name(const char *name);
uint32_t flag_from_name(const char *name);

} // namespace world
} // namespace fgp

extern const fgp::Module fgp_module_candidates;

#endif
