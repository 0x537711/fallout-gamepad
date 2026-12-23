/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * D-pad stepping (architecture §3.7 "Stepping", UX §4.3 "Stepping"): target.prev / target.next
 * move the focus through every candidate, with no aim.
 *
 *   order    cycle.order: distance (hex distance, nearest first; ties clockwise from screen-up
 *            around the origin, then handle), clockwise (angle from screen-up, then distance)
 *            or left_to_right (hot point x, then y). With groups (combat, targeting.attack) the
 *            target groups come first (hostiles, other critters, objects), each in that order.
 *   start    from the current focus: next = the next one in the order, prev = the one before.
 *            With no focus in the order: next = the first, prev = the last.
 *   frozen   the order is snapshotted at the first press and kept until cycle.freeze_ms after
 *            the last press, or until the player has walked cycle.freeze_hexes since the
 *            snapshot. Newcomers append at the end, vanished entries drop out; it never
 *            reshuffles while stepping.
 *   wrap     past the end comes the start (a wrap is reported, the caller bumps).
 *   filter   step_filter() narrows the set first: cycle.empty_loot (empty containers and empty
 *            corpses as any other thing, last within their group, or left out unless browsing
 *            cannot reach them) and a Filter
 *            (All, or Loot: only candidates::is_lootable()). The caller applies it outside
 *            targeting.use; pointing and the ambient focus always see the whole set.
 *
 * Pure: the caller passes the set, the origin, the clock and the walked-hex counter.
 */
#ifndef FGP_WORLD_CYCLE_H
#define FGP_WORLD_CYCLE_H

#include "core/ctx_internal.h"

#include <cstdint>
#include <vector>

namespace fgp {
namespace world {
namespace cyc {

enum class Order { Distance, Clockwise, LeftToRight };

/** cycle.empty_loot: empty containers / corpses (candidates::is_empty_loot) when stepping. */
enum class EmptyLoot { Off, Demote, Skip };
/** Which stepping set: everything, or loot only (candidates::is_lootable). */
enum class Filter { All, Loot };

const char *empty_loot_name(EmptyLoot e); /* "off", "demote", "skip" */
const char *filter_name(Filter f);        /* "all", "loot" */

struct Params {
    Order order = Order::Distance;
    double freeze_ms = 0, freeze_hexes = 0;
    EmptyLoot empty_loot = EmptyLoot::Off;
};

Params params(Ctx &ctx);

/** The set in stepping order around the origin. `groups`: target groups first. */
std::vector<fgp_handle> order(const std::vector<fgp_object> &set, Order o, double ox, double oy,
                              bool groups);
/** The same with caller-given groups (one per set entry, lower first; empty = no groups). The
 *  use-on set (use.h) groups Self first. */
std::vector<fgp_handle> order(const std::vector<fgp_object> &set, Order o, double ox, double oy,
                              const std::vector<int> &groups);

/** The stepping set, in place: `set` with its `groups` (one per entry; empty = all 0, and on
 *  return still empty when nothing changed them). Pure. Filter::Loot keeps only
 *  is_lootable(). Then EmptyLoot: Skip drops is_empty_loot(), except the handles in
 *  `d_pad_only` (sel::unpointable: browsing cannot reach them, so skipping would leave them
 *  reachable by nothing), which stay and go last within their group as under Demote; Demote
 *  maps each group g to 2g + (empty ? 1 : 0), so empties go last within their group
 *  (exploration: after everything; combat: after the other objects, before Ground); Off
 *  leaves it. The kept entries keep their relative order; `set` and `groups` stay
 *  index-aligned. */
void step_filter(std::vector<fgp_object> *set, std::vector<int> *groups, EmptyLoot e, Filter f,
                 const std::vector<fgp_handle> &d_pad_only = {});

/** target_group per entry (combat and targeting.attack), as `order` with groups = true uses. */
std::vector<int> target_groups(const std::vector<fgp_object> &set);

struct StepResult {
    fgp_handle handle = FGP_HANDLE_NONE; /* NONE: nothing to step to */
    bool wrapped = false;
    int pos = 0, count = 0; /* 1-based position in the frozen order, its length */
};

class Stepper {
public:
    /** One press. dir +1 = next, -1 = prev. `walked` is the caller's walked-hex counter. */
    StepResult step(int dir, fgp_handle current, const std::vector<fgp_object> &set, double ox,
                    double oy, bool groups, uint64_t now_us, double walked, const Params &p);
    /** The same with caller-given groups (see order()). */
    StepResult step(int dir, fgp_handle current, const std::vector<fgp_object> &set, double ox,
                    double oy, const std::vector<int> &groups, uint64_t now_us, double walked,
                    const Params &p);
    /** Whether the frozen order is still in force (for the state dump and the count label). */
    bool frozen(uint64_t now_us, double walked, const Params &p) const;
    void reset() { order_.clear(); }
    const std::vector<fgp_handle> &frozen_order() const { return order_; }

private:
    std::vector<fgp_handle> order_;
    uint64_t last_press_us_ = 0;
    double walked_at_ = 0;
};

} // namespace cyc
} // namespace world
} // namespace fgp

#endif
