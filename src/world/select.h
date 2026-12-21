/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Browse on hold LB (architecture §3.7 "Browse", UX §4.3 "Browse (hold LB)"). The right stick
 * chooses a thing by direction from the character; the only feedback is the normal focus
 * highlight (the world focus module draws it, the hud puts "[A] <verb>" beside its label).
 * Nothing here draws.
 *
 * Pure: a function of (the snapshot taken at LB down, the stick history, the tunables), so the
 * offline audit replays it on scene dumps.
 *
 *   scope      candidates with hex_distance <= select.radius_hexes (0 = no limit). The caller
 *              passes the on-screen set of the context (interactable, or targets in combat).
 *   pages      the scope sorted by screen distance from the origin (hex distance, then handle
 *              break ties), cut into pages of select.max_slots.
 *   directions on a page, nearest first: a thing keeps its true angle when no nearer thing is
 *              within select.min_sep_deg of it; otherwise it takes the next free min_sep slot
 *              beside the nearer thing it collides with, alternating sides, starting on the side
 *              where it really lies (exactly equal angles: clockwise first). With n x min_sep >
 *              360 the separation is 360/n. A slot is free when it is at least the separation
 *              from every assigned angle; if no lattice slot is free, the middle of the widest
 *              gap is used. Each thing owns the slice between the midpoints to its neighbours.
 *   stick      engaged above select.engage, centred below select.release (raw deflection). The
 *              angle is smoothed over select.smooth_ms (vector average, time constant). Engaged,
 *              the highlighted thing is the one whose assigned angle is closest to the stick,
 *              if within select.max_angle_deg; moving off the current one needs the other to be
 *              closer by select.hysteresis_deg (capped at half the gap between the two assigned
 *              angles, so a stick held exactly on a thing's direction always reaches it).
 *   stability  the assigned angles are fixed when the page is entered; things or the character
 *              moving never change them. A thing that disappears drops out of its page.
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
    double max_angle_deg = 0, min_sep_deg = 0, hysteresis_deg = 0;
    double smooth_ms = 0, latch_ms = 0;
    double radius_hexes = 0;
    int max_slots = 1;
};

/** The select.* tunables now. */
Params params(Ctx &ctx);

struct Slot {
    fgp_handle handle = FGP_HANDLE_NONE;
    int hex = 0;
    double dist_px = 0;
    double true_deg = 0; /* direction of the hot point from the origin */
    double deg = 0;      /* assigned direction */
    double lo = 0;       /* slice: from lo clockwise for `width` degrees */
    double width = 0;
};

using Page = std::vector<Slot>;

/** Members of `set` within radius_hexes (0 = all). */
std::vector<fgp_object> scope(const std::vector<fgp_object> &set, double radius_hexes);

/** Sort by screen distance from the origin and cut into pages, each with its directions
 *  assigned. */
std::vector<Page> paginate(const std::vector<fgp_object> &scope, double ox, double oy,
                           const Params &p);

/** Assign directions and slices of one page (nearest first). Slots must be sorted by
 *  distance. */
void assign(Page &page, double min_sep_deg);

/** Index of the slot a stick at `deg` highlights, given the current one (-1 = none), or -1. */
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
