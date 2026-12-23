/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * The one world focus (architecture §3.7 "The focus", UX §4.3 "One focus, three ways to set
 * it"). Module `world_focus`, after `candidates` and before `overlay`.
 *
 * Exactly one focused thing at a time, set three ways:
 *   auto    ambient.cc, follows walking (never replaces a chosen focus)
 *   step    cycle.cc, target.prev / target.next (D-pad left/right); target.prev_loot /
 *           target.next_loot (the world.loot overlay, default hold LB in exploration) step
 *           cyc::Filter::Loot only, with their own frozen order ("Nothing to loot" when empty;
 *           in combat and targeting.use they bump "no_loot_here" and step nothing)
 *   browse  select.cc, a bare right-stick push (stick_browse; or a held select.browse a layer
 *           binds); the outline follows the stick and its centring chooses (or changes nothing)
 * A stepped or browsed focus is chosen. It stays until another choice, B (world.cancel), the
 * thing is gone or off screen, or the player has walked focus.release_hexes since choosing and
 * the thing is beyond ambient.radius_hexes; then the automatic focus resumes.
 *
 * Output: the native outline (candidates::highlight, FGP_HL_FOCUS) on exactly one thing, a name
 * label above it ("3 / 7" after a step for cycle.count_label_ms), with the hud's "[A] <verb>"
 * badge beside it (overlay/hud.h); nothing else is drawn. The set is `interactable` in
 * exploration, `targets` in combat.turn and targeting.attack (stepping then orders by target
 * group) and the legal use-on set in targeting.use (use.h: Self first, no automatic focus; on
 * entry the focus becomes the first selection, source "use"; Self is reached by stepping, browsing
 * points only at the others). Outside the world contexts (a screen, someone else's turn) the
 * outline is hidden and the focus kept.
 *
 * Invariants (tests and the choose-audit): the outlined thing is always the one press_target()
 * returns, except while the right stick browses (A is ignored then); with no input, focus never
 * changes.
 *
 * Interact (A01) asks press_target() on A: it applies the press guard (an automatic change
 * within ambient.press_guard_ms puts the focus, and the outline, back on the previous thing if
 * that is still valid) and returns the thing to act on, or FGP_HANDLE_NONE (A does nothing).
 */
#ifndef FGP_WORLD_FOCUS_H
#define FGP_WORLD_FOCUS_H

#include "core/ctx_internal.h"
#include "world/cycle.h"
#include "world/select.h"

#include <string>
#include <vector>

namespace fgp {
namespace world {
namespace focus {

enum class Source { None, Auto, Step, Browse, Wheel, Use };
const char *source_name(Source s);

struct Info {
    fgp_handle handle = FGP_HANDLE_NONE; /* the focus */
    Source source = Source::None;
    bool chosen = false;
    fgp_handle shown = FGP_HANDLE_NONE; /* outlined now (the browse highlight while browsing) */
    bool browsing = false;
    fgp_handle browse_highlight = FGP_HANDLE_NONE; /* what the stick points at (NONE: nothing) */
    int step_count = 0;                            /* the last step's "n / m" m (dump step.count) */
    cyc::Filter step_filter = cyc::Filter::All; /* the filter of the frozen order (step.filter) */
};

Info info(Ctx &ctx);

/** The thing an A press acts on, after the press guard. FGP_HANDLE_NONE: A does nothing. */
fgp_handle press_target(Ctx &ctx);

/** The handles the next D-pad step would cycle through with filter `f`: the current set
 *  narrowed by cyc::step_filter() (cycle.empty_loot; not in targeting.use), in the set's order
 *  (not the stepping order). The live audit's stepping gate; loot-only stepping (T3.3). */
std::vector<fgp_handle> step_set(Ctx &ctx, cyc::Filter f);

/** Another module chose a focus (e.g. a wheel picked its target). */
void choose(Ctx &ctx, fgp_handle h, Source source);

/** Drop a chosen focus as B does: the automatic focus resumes (the choose drill starts every
 *  trial from it). Does nothing when the focus is automatic. */
void resume_auto(Ctx &ctx);

/** Browse status while browsing: "1-12 of 31", "Nothing that way", "Nothing here" ("" when
 *  none). State JSON only; nothing draws it. */
std::string browse_status(Ctx &ctx);

/** The name label's box (logical px) when the label was drawn this tick. The hud puts the
 *  "[A] <verb>" badge beside it. */
bool label_rect(Ctx &ctx, fgp_rect *out);

/** Draw commands the module emitted in the last tick, and how many items (the label). The
 *  audit's "nothing drawn" gate adds the hud's (overlay/hud.h), which draws the world badge. */
int drawn_items(Ctx &ctx);
int drawn_cmds(Ctx &ctx);

/** While browsing: the pages snapshotted at LB down (directions as assigned) and the page shown;
 *  empty / -1 otherwise. For the live choose_audit, which points at what the module built. */
std::vector<sel::Page> browse_pages(Ctx &ctx);
int browse_page(Ctx &ctx);

} // namespace focus
} // namespace world
} // namespace fgp

extern const fgp::Module fgp_module_world_focus;

#endif
