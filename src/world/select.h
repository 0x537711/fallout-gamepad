/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Browse with the right stick (architecture §3.7 "Browse", UX §4.3; a bare push since v4.3). It
 * chooses a thing by direction from the character; the only feedback is the normal focus
 * highlight (the world focus module draws it, the hud puts "[A] <verb>" beside its label).
 * Nothing here draws.
 *
 * Pure: a function of (the snapshot taken at LB down, the stick history, the tunables), so the
 * offline audit replays it on scene dumps.
 *
 * THE RULE (screen space, measured from the character):
 *   The highlighted thing is the candidate whose on-screen bearing from the character is closest
 *   to the stick's bearing, if that is within select.max_angle_deg. Candidates whose bearings are
 *   within select.tie_deg of the closest one count as tied; of those the nearest on screen wins
 *   (then hex distance, then handle). Nothing else moves a thing's direction: no slots, no
 *   spreading, no "nearer wins" beyond the tie band.
 *
 *   origin     the character as seen on screen: the point of its own sprite where the engine's
 *              hot point of any sprite starts (the middle column, 3/5 of the way down; adapter
 *              hotPoint), taken from the player's sprite rect (enum_objects FGP_Q_SELF), so it
 *              is the same kind of point as the candidates' hot points. Also when the camera has
 *              been panned and the character is off screen. Without a player sprite rect it is
 *              fgp_host_state.player_x/y (the character's hex centre on screen), and only without
 *              any player position (player_tile < 0) the view centre. Never the camera centre or
 *              the previous focus.
 *   point      each candidate's hot point (fgp_object.hot_x/y): a visible pixel of its sprite
 *              around the middle column, 3/5 down the on-screen part (exit grids: their hex
 *              centre). The angle is atan2 on screen pixels (geometry.h), so stick-up means
 *              screen-up whatever the hex grid's skew.
 *   bearing    degrees clockwise from screen-up, the same convention as the stick (+y down).
 *
 *   scope      candidates with hex_distance <= select.radius_hexes (0 = no limit). The caller
 *              passes the on-screen set of the context (interactable, or targets in combat).
 *   pages      the scope sorted by screen distance from the origin (hex distance, then bearing,
 *              then handle break ties). With select.max_slots = 0 (the default) everything is on
 *              one page; otherwise pages of max_slots (D-pad pages them).
 *   stick      engaged above select.engage, centred below select.release (raw deflection). The
 *              angle is smoothed over select.smooth_ms (vector average, time constant). Engaged,
 *              the highlight follows THE RULE; moving off the current thing needs the rule's pick
 *              to be closer to the stick by select.hysteresis_deg (capped at half the angle
 *              between the two, so a stick held exactly on a thing's bearing reaches it unless a
 *              nearer thing lies within tie_deg of that bearing: Slot::shadowed; D-pad stepping
 *              reaches those).
 *   stability  bearings are fixed when LB goes down; things or the character moving never change
 *              them. A thing that disappears drops out.
 *   release    the thing highlighted while engaged, or within select.latch_ms of the stick
 *              centring, becomes the choice; otherwise nothing changes.
 */
#ifndef FGP_WORLD_SELECT_H
#define FGP_WORLD_SELECT_H

#include "core/ctx_internal.h"

#include <cstdint>
#include <vector>

namespace fgp {
namespace world {
namespace sel {

struct Params {
    double engage = 0, release = 0;
    double max_angle_deg = 0, tie_deg = 0, hysteresis_deg = 0;
    double smooth_ms = 0, latch_ms = 0;
    double radius_hexes = 0;
    int max_slots = 0; /* 0 = one page */
};

/** The select.* tunables now. */
Params params(Ctx &ctx);

struct Slot {
    fgp_handle handle = FGP_HANDLE_NONE;
    int hex = 0;
    double dist_px = 0;
    double true_deg = 0; /* bearing of the thing's hot point from the origin */
    double deg = 0;      /* the direction that points at it: its bearing (== true_deg) */
    double lo = 0;       /* slice of stick angles nearest to it: lo clockwise for `width` */
    double width = 0;
    bool shadowed = false; /* a nearer thing on the page lies within tie_deg of `deg`, so
                              pointing at `deg` highlights that one (D-pad steps reach it) */
};

using Page = std::vector<Slot>;

/** The origin for a character whose sprite has rect `r` (see "origin"). False for an empty
 *  rect. */
bool sprite_origin(const fgp_rect &r, double *x, double *y);

/** Members of `set` within radius_hexes (0 = all). */
std::vector<fgp_object> scope(const std::vector<fgp_object> &set, double radius_hexes);

/** Sort by screen distance from the origin and cut into pages (max_slots 0: one page), each
 *  with its slices and shadows filled in. */
std::vector<Page> paginate(const std::vector<fgp_object> &scope, double ox, double oy,
                           const Params &p);

/** The members of `set` that browsing cannot reach from the origin: beyond radius_hexes, or
 *  behind a nearer thing within tie_deg (Slot::shadowed). Only D-pad stepping reaches them
 *  (cycle.empty_loot skip keeps them, cyc::step_filter). The player is never pointable. */
std::vector<fgp_handle> unpointable(const std::vector<fgp_object> &set, double ox, double oy,
                                    const Params &p);

/** Fill in the slices and shadows of one page. Slots must be sorted by distance. Directions
 *  are the true bearings; nothing is moved. */
void assign(Page &page, double tie_deg);

/** Index of the slot a stick at `deg` highlights (THE RULE), given the current one (-1 = none),
 *  or -1 when nothing lies within max_angle_deg. */
int pick(const Page &page, double deg, int current, const Params &p);

class Browser {
public:
    /** Snapshot at LB down. Returns false when the scope is empty (the mode stays inert). */
    bool begin(const std::vector<fgp_object> &set, double ox, double oy, fgp_handle previous,
               const Params &p, uint64_t now_us);
    /** Change page by delta (wraps). false when there is only one page. */
    bool page(int delta);
    /** A thing vanished: it drops out of every page. */
    void drop(fgp_handle h);
    /** One tick of the right stick (raw, after deadzones; +y down). */
    void update(float x, float y, uint64_t now_us, const Params &p);
    /** LB released: the chosen thing, or FGP_HANDLE_NONE for "no change". Ends the mode. */
    fgp_handle release(uint64_t now_us, const Params &p);
    /** B or a reset: ends the mode, nothing chosen. */
    void cancel();

    bool active() const { return active_; }
    bool empty() const { return total_ == 0; }
    bool engaged() const { return engaged_; }
    /** The thing highlighted now (FGP_HANDLE_NONE: show the previous focus). */
    fgp_handle highlighted() const;
    /** Engaged with no thing within max_angle_deg: "Nothing that way". */
    bool nothing_that_way() const { return active_ && engaged_ && cur_ < 0; }
    fgp_handle previous() const { return previous_; }
    int page_index() const { return page_; }
    int page_count() const { return static_cast<int>(pages_.size()); }
    int total() const { return total_; }
    /** First and last 1-based positions of the current page in the scope ("1-12 of 31"). */
    int first_pos() const;
    int last_pos() const;
    const Page *current_page() const;
    const std::vector<Page> &pages() const { return pages_; }
    double stick_deg() const { return deg_; }
    double origin_x() const { return ox_; }
    double origin_y() const { return oy_; }

private:
    std::vector<Page> pages_;
    bool active_ = false;
    int page_ = 0, total_ = 0;
    double ox_ = 0, oy_ = 0;
    fgp_handle previous_ = FGP_HANDLE_NONE;
    /* stick */
    bool engaged_ = false;
    double sx_ = 0, sy_ = 0, deg_ = 0; /* smoothed vector and its angle */
    uint64_t last_us_ = 0;
    int cur_ = -1;                         /* index on the current page */
    fgp_handle latched_ = FGP_HANDLE_NONE; /* highlighted when the stick let go */
    uint64_t let_go_us_ = 0;
};

} // namespace sel
} // namespace world
} // namespace fgp

#endif
