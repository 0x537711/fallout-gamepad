/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Geometric focus and the fallback ladder for unmapped screens (architecture §3.6, UX §3.9).
 *
 * pick_direction() is the one geometric rule, shared by the ladder (rung 1), the runtime's
 * "computed" edges and its absent-node fallback: over the candidates' centres, those at least
 * nav.geo_min_along_px ahead score along + nav.geo_across_weight * across and the lowest wins;
 * when none is that far ahead, the nearest candidate in the half-plane is taken.
 *
 * The Ladder runs when the focus runtime is in a UI context and no screen graph matches the top
 * window scope (every window down to the first modal one):
 *
 *   rung 1  geometric    enabled elements that are not catch-alls (an element covering more
 *                        than fallback.catch_all_pct of its window). D-pad moves geometrically;
 *                        with nothing that way it sends the arrow key (rung 2 for that press).
 *                        LB/RB cycle every element in reading order. A clicks.
 *                        Areas: a catch-all that covers at most fallback.area_max_pct of its
 *                        window (a list that reads the mouse position, e.g. the save slots) is
 *                        a focus stop too, entered first when there is no memory. While an area
 *                        has focus the D-pad sends arrow keys and A sends Enter (rung 2 for those
 *                        presses), so the game's own list keys move its selection; LB/RB leave.
 *                        Confirm boxes enter on the safe button, ignoring focus memory, so a
 *                        stray A never confirms: with no area, the button whose left-up code is
 *                        the Escape key; else, in a modal scope with exactly two buttons, the
 *                        rightmost one (Fallout's boxes put Yes/Done first, No/Cancel last).
 *   rung 2  keys         no elements and no cell grid: D-pad -> arrows, A -> Enter.
 *   rung 3  cell grid    no elements and fallback.cell_grid: cells of fallback.cell_px over the
 *                        modal (else top-most) window, starting at the centre, remembered per
 *                        signature. A clicks the cell centre, Y right-clicks it; past the grid's
 *                        border the D-pad sends the arrow key.
 *   every rung           B -> Escape, LT/RT -> Page Up / Page Down, Menu (nav.commit) -> Enter,
 *                        X (nav.secondary / fallback.digit) steps through the digits 1-9.
 *                        The hold-B Escape guarantee is a binding of the `fallback` context.
 *
 * Every use emits {"event":"nav.fallback_used","rung":N,"signature":S,"action":A}. The first time
 * a signature lands on the ladder a toast event is emitted and the HUD shows it
 * (overlay/hud.h), which also puts the A badge on the focused control or cell. No hint line (owner
 * decision 2026-12-19: glyph badges only). The
 * signature is "<w>x<h>:<hash>": the top window's size and an FNV-1a hash of the scope's sorted
 * element codes.
 *
 * Key names asked of host->resolve_key: arrow_up, arrow_down, arrow_left, arrow_right, return,
 * escape, page_up, page_down, 1 ... 9.
 */
#ifndef FGP_FOCUS_FALLBACK_H
#define FGP_FOCUS_FALLBACK_H

#include "core/ctx_internal.h"
#include "focus/graph.h"
#include "focus/ui.h"

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace fgp {
namespace focus {

struct GeoTuning {
    double across_weight = 0;
    int32_t min_along = 0;
};

/** Current nav.geo_* tunables. */
GeoTuning geo_tuning(Ctx &ctx);

/** Best candidate from `from` in direction d (Up, Down, Left or Right), or -1. Candidates equal
 *  to `skip` (an index) are ignored. */
int pick_direction(const fgp_rect &from, const std::vector<fgp_rect> &cands, Dir d,
                   const GeoTuning &t, int skip = -1);

/** Centre of a rect (the click hotspot). */
void rect_center(const fgp_rect &r, int32_t *x, int32_t *y);
bool rect_contains(const fgp_rect &r, int32_t x, int32_t y);

class Ladder {
public:
    /** Refresh from this tick's enumeration; the ladder is in charge this tick. */
    void update(Ctx &ctx, const UiState &ui);
    /** Handle one named action (nav.*, fallback.*). True when consumed. */
    bool on_action(Ctx &ctx, const std::string &action);
    /** Resume from the mouse: focus the element under (x, y). True if one was there. */
    bool focus_at(Ctx &ctx, int32_t x, int32_t y);
    /** The ladder is no longer in charge (a graph matched, or the UI context ended). */
    void leave();

    bool active() const { return active_; }
    /** True when the focused element is an area (D-pad sends arrow keys, A sends Enter). */
    bool on_area() const;
    int rung() const { return rung_; }
    const std::string &signature() const { return signature_; }
    /** Highlight rect of the current element or cell. */
    bool focus_rect(fgp_rect *out) const;
    void dump(cJSON *obj) const;

private:
    struct Cand {
        int32_t window_id, element_id;
        fgp_rect rect;
        bool area;
        int32_t code_up;
    };
    struct Memo {
        int index = -1; /* rung 1: reading-order index */
        int col = -1, row = -1;
    };
    void used(Ctx &ctx, const char *action, int rung);
    bool key(Ctx &ctx, const char *name);
    void focus_index(Ctx &ctx, int i);
    /** The safe entry of a confirm box (see the header comment), or -1. */
    int safe_entry(Ctx &ctx, bool modal) const;
    void focus_cell(Ctx &ctx, int col, int row);
    fgp_rect cell_rect(int col, int row) const;

    bool active_ = false;
    int rung_ = 0;
    std::string signature_;
    std::vector<Cand> cands_;
    int index_ = -1; /* into cands_ */
    fgp_rect grid_{0, 0, 0, 0};
    int cols_ = 0, rows_ = 0, col_ = -1, row_ = -1;
    int digit_ = 0;
    std::map<std::string, Memo> memory_;
    std::set<std::string> toasted_;
    std::set<std::string> missing_keys_;
    uint32_t uses_ = 0;
};

} // namespace focus
} // namespace fgp

#endif
