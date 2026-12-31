/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* T1.1: the motion and camera trace validators (harness/trace.h) on synthetic sample sequences.
 * Run with -tc='trace:*'. */

#include "doctest.h"

#include "harness/trace.h"

#include <vector>

namespace h = fgp::harness;

namespace {

constexpr uint64_t kTickUs = 16000;

/* A walking player on one map, each sample one shown frame (presented +1). */
struct Seq {
    std::vector<h::TraceSample> v;
    h::TraceSample cur;
    Seq() {
        cur.map_gen = 1;
        cur.tile = 100;
        cur.anchor_tile = 100;
        cur.anchor_valid = true;
        cur.ax = 300;
        cur.ay = 200;
        cur.presented = 0;
        cur.anim = 1;
        cur.frame = 0;
    }
    /* the walk engaged and moving east, pose walk, frame cycling 0..7 */
    Seq &walk(int n, int pose = h::kPoseWalk) {
        for (int i = 0; i < n; ++i) {
            cur.pose = pose;
            cur.moving = pose != h::kPoseStand;
            cur.walk_engaged = true;
            cur.walk_move_active = true;
            cur.walk_phase = h::kWalkWalking;
            cur.walk_sx = 1;
            cur.walk_sy = 0;
            cur.wx += 2;
            if (pose == h::kPoseWalk || pose == h::kPoseRun)
                cur.frame = (cur.frame + 1) % 8;
            push();
        }
        return *this;
    }
    Seq &push(bool shown = true) {
        cur.t_us += kTickUs;
        if (shown)
            cur.presented++;
        v.push_back(cur);
        cur.issues_accepted_delta = 0;
        cur.cam_scroll_steps_delta = 0;
        cur.cam_centers_delta = 0;
        cur.cam_scrolls_delta = 0;
        cur.cam_settle_moves_delta = 0;
        cur.cam_settle_px_x = cur.cam_settle_px_y = 0;
        return *this;
    }
};

} // namespace

TEST_CASE("trace: one standing frame mid-walk is one pose drop (cause reissue)") {
    {
        Seq s;
        s.walk(9);
        s.cur.issues_accepted_delta = 1; /* the re-issue, one sample before the stand */
        s.walk(1);
        s.walk(1, h::kPoseStand);
        s.walk(10);
        const h::TraceStats st = h::analyse(s.v, {});
        CHECK(st.motion.available);
        CHECK(st.motion.pose_drops.events == 1);
        CHECK(st.motion.pose_drops.frames == 1);
        CHECK(st.motion.pose_drops.reissue == 1);
        CHECK(st.motion.pose_drops.path_end == 0);
        CHECK(st.motion.pose_drops.other == 0);
        const h::TraceStats sl = h::analyse(s.v, {{0, 1000000000, 20}});
        CHECK(sl.motion.pose_drops.steady_reissue == 1);
        CHECK(sl.motion.pose_drops.reissue_per_20_hexes == doctest::Approx(1.0));
    }
    {
        Seq s;
        s.walk(9);
        s.cur.issues_accepted_delta = 1;
        s.walk(1);
        s.walk(3, h::kPoseStand);
        s.walk(10);
        const h::TraceStats st = h::analyse(s.v, {});
        CHECK(st.motion.pose_drops.events == 1);
        CHECK(st.motion.pose_drops.frames == 3);
        CHECK(st.motion.pose_drops.reissue == 1);
    }
    { /* steady legs: per 20 hexes over their hexes */
        Seq s;
        s.walk(10);
        s.walk(1, h::kPoseStand);
        s.walk(10);
        const h::TraceStats st = h::analyse(s.v, {{0, 1000000000, 40}});
        CHECK(st.motion.pose_drops.steady_events == 1);
        CHECK(st.motion.pose_drops.steady_hexes == 40);
        CHECK(st.motion.pose_drops.per_20_hexes == doctest::Approx(0.5));
        CHECK(st.motion.pose_drops.other == 1); /* no issue, the move still runs */
        CHECK(st.motion.pose_drops.steady_other == 1);
        CHECK(st.motion.pose_drops.steady_reissue == 0);
        CHECK(st.motion.pose_drops.reissue_per_20_hexes == 0);
    }
    { /* the move of ours has ended: path_end */
        Seq s;
        s.walk(10);
        s.cur.walk_move_active = false;
        s.cur.pose = h::kPoseStand;
        s.cur.t_us += kTickUs;
        s.cur.presented++;
        s.v.push_back(s.cur);
        const h::TraceStats st = h::analyse(s.v, {});
        CHECK(st.motion.pose_drops.events == 1);
        CHECK(st.motion.pose_drops.path_end == 1);
    }
}

TEST_CASE("trace: standing at the start, after release and while blocked is not a drop") {
    Seq s;
    /* at rest, engaged: the walk starts from a standing pose */
    s.cur.pose = h::kPoseStand;
    s.cur.walk_engaged = true;
    s.cur.walk_phase = h::kWalkWalking;
    s.push().push();
    s.walk(10);
    /* released: Stopping, then idle */
    s.cur.pose = h::kPoseStand;
    s.cur.walk_engaged = false;
    s.cur.walk_phase = h::kWalkStopping;
    s.push();
    s.cur.walk_phase = h::kWalkIdle;
    s.push();
    s.walk(10);
    /* pushing at a wall: Blocked */
    s.cur.pose = h::kPoseStand;
    s.cur.walk_phase = h::kWalkBlocked;
    s.push().push();
    /* knocked down ("other") while engaged */
    s.walk(5);
    s.walk(2, h::kPoseOther);
    s.walk(5);
    const h::TraceStats st = h::analyse(s.v, {});
    CHECK(st.motion.pose_drops.events == 0);
    CHECK(st.motion.pose_drops.frames == 0);
}

TEST_CASE("trace: unshown samples are not judged") {
    Seq s;
    s.walk(10);
    s.cur.issues_accepted_delta = 1;
    s.cur.pose = h::kPoseStand;
    s.push(false); /* presented did not advance: this state was never on screen */
    s.walk(10);
    const h::TraceStats st = h::analyse(s.v, {});
    CHECK(st.motion.pose_drops.events == 0);
    CHECK(st.motion.unshown_samples == 1);
    CHECK(st.motion.shown_samples == 20);
    /* an unknown counter (-1): every sample counts as shown */
    Seq u;
    u.walk(5);
    for (h::TraceSample &x : u.v)
        x.presented = -1;
    u.v[3].pose = h::kPoseStand;
    const h::TraceStats su = h::analyse(u.v, {});
    CHECK(su.motion.pose_drops.events == 1);
    CHECK(su.motion.unshown_samples == 0);
}

TEST_CASE("trace: one reversal against the pan stick is counted once") {
    Seq s;
    s.cur.cam_mode = h::kCamLook;
    s.cur.pan_x = 1;
    s.push();
    for (int i = 0; i < 12; ++i) {
        s.cur.ax += i == 6 ? 32 : -32; /* the view moves +x (with the stick), once -x */
        s.cur.cam_scroll_steps_delta = 1;
        s.push();
    }
    const h::TraceStats st = h::analyse(s.v, {});
    CHECK(st.camera.against_pan == 1);
    CHECK(st.camera.against_pan_frames == 1);
    CHECK(st.camera.step_histogram[1] == 12);
    CHECK(st.camera.multi_step == 0);
    CHECK(st.camera.foreign == 0);
    CHECK(st.camera.after_release == 0);
}

TEST_CASE("trace: a two-step scroll is one multi_step; a CENTER_ON jump is not") {
    Seq s;
    s.push();
    s.cur.ax -= 64; /* two x steps in one frame */
    s.cur.cam_scroll_steps_delta = 2;
    s.push();
    s.push();
    s.cur.ax += 320; /* a centre: ten steps at once */
    s.cur.ay -= 96;
    s.cur.cam_centers_delta = 1;
    s.push();
    s.push();
    const h::TraceStats st = h::analyse(s.v, {});
    CHECK(st.camera.step_histogram[0] == 2);
    CHECK(st.camera.step_histogram[1] == 0);
    CHECK(st.camera.step_histogram[2] == 1);
    CHECK(st.camera.step_histogram[3] == 1);
    CHECK(st.camera.multi_step == 1);
    CHECK(st.camera.centers == 1);
    CHECK(st.camera.foreign == 0);
}

TEST_CASE("trace: motion while parked after release counts once; the grace sample and the "
          "return ease do not") {
    Seq s;
    s.cur.cam_mode = h::kCamLook;
    s.cur.pan_y = 1;
    s.push();
    s.cur.ay -= 24;
    s.cur.cam_scroll_steps_delta = 1;
    s.push();
    /* LT released: the first parked sample still carries the last pan step (grace) */
    s.cur.cam_mode = h::kCamParked;
    s.cur.pan_y = 0;
    s.cur.ay -= 24;
    s.cur.cam_scroll_steps_delta = 1;
    s.push();
    s.push().push();
    /* something moves the view while parked: two consecutive frames = one event */
    s.cur.ax -= 32;
    s.cur.cam_scroll_steps_delta = 1;
    s.push();
    s.cur.ax -= 32;
    s.cur.cam_scroll_steps_delta = 1;
    s.push();
    s.push().push();
    /* the return eases back */
    s.cur.cam_mode = h::kCamReturn;
    for (int i = 0; i < 3; ++i) {
        s.cur.ax += 32;
        s.cur.cam_scroll_steps_delta = 1;
        s.push();
    }
    s.cur.cam_mode = h::kCamFollow;
    s.push();
    s.cur.ax += 32; /* following again: outside the release window */
    s.cur.cam_scroll_steps_delta = 1;
    s.push();
    const h::TraceStats st = h::analyse(s.v, {});
    CHECK(st.camera.after_release == 1);
    CHECK(st.camera.after_release_frames == 2);
    CHECK(st.camera.return_samples == 3);
    CHECK(st.camera.parked_max_px == 64);
    CHECK(st.camera.parked_ms == doctest::Approx(6 * 16.0));
}

TEST_CASE("trace: cycle reset and snap-back are counted on a re-issue") {
    Seq s;
    s.walk(12); /* frames 1..7, 0..4: the cycle is 0..7 */
    REQUIRE(s.cur.frame == 4);
    s.cur.issues_accepted_delta = 1;
    s.cur.frame = -1; /* walk() advances it to 0: the cycle restarts */
    s.cur.wx -= 18;   /* walk() adds 2: the sprite steps back 16 px */
    s.walk(1);
    s.walk(5);
    const h::TraceStats st = h::analyse(s.v, {});
    CHECK(st.motion.cycle_resets.events == 1);
    CHECK(st.motion.cycle_resets.reissue == 1);
    CHECK(st.motion.snap_backs == 1);
    CHECK(st.motion.pose_drops.events == 0);
    /* the cycle's own wrap (from the highest frame seen) is not a reset */
    Seq w;
    w.walk(20);
    for (h::TraceSample &x : w.v)
        x.issues_accepted_delta = 1;
    CHECK(h::analyse(w.v, {}).motion.cycle_resets.events == 0);
    CHECK(h::analyse(w.v, {}).motion.snap_backs == 0);
}

TEST_CASE("trace: no player.pose query gives motion.available false") {
    Seq s;
    s.walk(10);
    for (h::TraceSample &x : s.v) {
        x.pose = h::kPoseUnknown;
        x.anim = x.frame = -1;
    }
    s.v[5].pose = h::kPoseUnknown;
    const h::TraceStats st = h::analyse(s.v, {});
    CHECK_FALSE(st.motion.available);
    CHECK(st.motion.pose_drops.events == 0);
    CHECK(st.motion.cycle_resets.events == 0);
    CHECK(st.motion.shown_samples == 10);
}

TEST_CASE("trace: a map change or an off-map sample starts a new reference") {
    Seq s;
    s.push();
    s.cur.map_gen = 2; /* new map, new anchor centre far away: not a camera step */
    s.cur.ax += 900;
    s.push();
    s.cur.tile = -1; /* the world map */
    s.cur.anchor_valid = false;
    s.push();
    s.cur.tile = 100;
    s.cur.anchor_valid = true;
    s.cur.ax -= 500;
    s.push();
    s.push();
    const h::TraceStats st = h::analyse(s.v, {});
    CHECK(st.camera.step_histogram[0] == 1);
    CHECK(st.camera.step_histogram[3] == 0);
    CHECK(st.camera.foreign == 0);
}

TEST_CASE("trace: px moves fill the px histogram, the max and the follow reversals") {
    Seq s;
    s.push();
    /* known per-frame x moves in Follow (the view moves by -d: ax decreases by d) */
    const int xs[] = {0, 1, 2, 3, 5, 9, 17, 33, 0, 4, -4, -4, 4, 4};
    for (int d : xs) {
        s.cur.ax -= d;
        s.push();
    }
    /* a y-only reversal pair, and a move while Look is not a follow reversal */
    s.cur.ay -= 2;
    s.push();
    s.cur.ay += 2;
    s.push();
    s.cur.cam_mode = h::kCamLook;
    s.cur.ax += 6;
    s.push();
    s.cur.ax -= 6;
    s.push();
    /* a CENTER_ON jump is not a px move: it is in neither the histogram's tail nor the max */
    s.cur.cam_mode = h::kCamFollow;
    s.cur.ax += 500;
    s.cur.cam_centers_delta = 1;
    s.push();
    const h::TraceStats st = h::analyse(s.v, {});
    const h::TraceStats::Camera &c = st.camera;
    /* judged frames: 14 x moves, 2 y moves, 2 Look moves (the CENTER_ON frame is not a px move) */
    CHECK(c.px_histogram[0] == 2); /* the two 0 moves */
    CHECK(c.px_histogram[1] == 4); /* 1, 2 and the two y moves of 2 */
    CHECK(c.px_histogram[2] == 6); /* 3, and 4 five times */
    CHECK(c.px_histogram[3] == 3); /* 5 and the two Look moves of 6 */
    CHECK(c.px_histogram[4] == 1); /* 9 */
    CHECK(c.px_histogram[5] == 1); /* 17 */
    CHECK(c.px_histogram[6] == 1); /* 33 */
    CHECK(c.max_px_per_frame == 33);
    CHECK(c.reversals_x == 2); /* +4 -> -4 and -4 -> +4, in Follow only */
    CHECK(c.reversals_y == 1);
}

/* Parked after a px look: 4 settle frames (one SCROLL_PX of the settle each), then optionally a
   drift of one px move that is not the settle. The first parked sample is the release grace
   (kReleaseGraceSamples == 1): it carries the last pan move and is never judged, so the settle
   frames start after it. */
static h::TraceStats parked_px(bool drift, bool mixed) {
    Seq s;
    s.cur.off_known = true;
    s.cur.cam_mode = h::kCamLook;
    s.cur.pan_x = 1;
    s.push();
    s.cur.ax -= 12;
    s.cur.cam_scrolls_delta = 1;
    s.push();
    s.cur.cam_mode = h::kCamParked; /* released; the grace sample carries the last pan move */
    s.cur.pan_x = 0;
    s.cur.ax -= 12;
    s.cur.cam_scrolls_delta = 1;
    s.push();
    s.push().push();
    for (int i = 0; i < 4; ++i) { /* the settle eases the view 8 px left, back to the grid */
        s.cur.ax += 2;
        s.cur.cam_scrolls_delta = 1;
        s.cur.cam_settle_moves_delta = 1;
        s.cur.cam_settle_px_x = -2;
        s.push();
    }
    s.push().push();
    if (drift) { /* a px move that is not the settle (e.g. the stick) */
        s.cur.ax -= 3;
        s.cur.cam_scrolls_delta = 1;
        s.push();
    }
    if (mixed) { /* settle and another command in one shown interval: counts */
        s.cur.ax -= 3;
        s.cur.cam_scrolls_delta = 2;
        s.cur.cam_settle_moves_delta = 1;
        s.cur.cam_settle_px_x = 3;
        s.push();
    }
    s.push();
    return h::analyse(s.v, {});
}

/* Parked: one settle command asking for (req_x, 0) px, while the view moves by (mv_x, 0) in the
   same shown interval (the rest a foreign scroll, e.g. the mouse). */
static h::TraceStats parked_settle_with(int req_x, int mv_x) {
    Seq s;
    s.cur.off_known = true;
    s.cur.cam_mode = h::kCamLook;
    s.push();
    s.cur.cam_mode = h::kCamParked;
    s.push().push();  /* the grace sample (kReleaseGraceSamples == 1), then a judged still one */
    s.cur.ax -= mv_x; /* the view moving right by mv_x: the anchor moves left */
    s.cur.cam_scrolls_delta = 1;
    s.cur.cam_settle_moves_delta = 1;
    s.cur.cam_settle_px_x = req_x;
    s.push();
    s.push();
    return h::analyse(s.v, {});
}

TEST_CASE("trace: the px settle while parked is not a release drift; any other motion is") {
    const h::TraceStats ok = parked_px(false, false);
    CHECK(ok.camera.after_release == 0);
    CHECK(ok.camera.after_release_frames == 0);
    CHECK(ok.camera.after_release_settle_frames == 4);
    CHECK(ok.camera.parked_max_px == 8); /* parked motion is still measured */
    const h::TraceStats drift = parked_px(true, false);
    CHECK(drift.camera.after_release == 1);
    CHECK(drift.camera.after_release_frames == 1);
    CHECK(drift.camera.after_release_settle_frames == 4);
    const h::TraceStats mixed = parked_px(false, true);
    CHECK(mixed.camera.after_release == 1);
    /* a foreign scroll (no command of ours) while parked still counts */
    Seq f;
    f.cur.cam_mode = h::kCamLook;
    f.push();
    f.cur.cam_mode = h::kCamParked;
    f.push().push();
    f.cur.ax -= 32;
    f.push();
    f.push();
    CHECK(h::analyse(f.v, {}).camera.after_release == 1);
}

TEST_CASE("trace: a foreign scroll in the same interval as a settle command still counts") {
    /* the settle's own move (and a partial one, refused at a limit): excluded */
    CHECK(parked_settle_with(3, 3).camera.after_release == 0);
    CHECK(parked_settle_with(3, 3).camera.after_release_settle_frames == 1);
    CHECK(parked_settle_with(3, 1).camera.after_release == 0);
    /* a mouse step on top of a 3 px settle: larger than asked */
    CHECK(parked_settle_with(3, 35).camera.after_release == 1);
    CHECK(parked_settle_with(3, 35).camera.after_release_settle_frames == 0);
    /* the opposite way */
    CHECK(parked_settle_with(3, -29).camera.after_release == 1);
}

TEST_CASE("trace: settle_ms_measured runs from the subject stopping to the offset reaching 0") {
    Seq s;
    s.walk(5);
    for (int i = 0; i < 4; ++i) { /* the player stands, the view still has an offset */
        s.cur.off_known = true;
        s.cur.off_x = 20;
        s.push();
    }
    s.cur.off_x = 8;
    s.push();
    s.cur.off_x = 0;
    s.push();
    s.cur.off_x = 0;
    s.push();
    const h::TraceStats st = h::analyse(s.v, {});
    /* the last walk sample (t = 5 ticks) is the last move; the offset is 0 at t = 11 ticks */
    CHECK(st.camera.settle_ms_measured == doctest::Approx(6 * kTickUs / 1000.0));
    CHECK(st.camera.settles_measured == 1);

    Seq n; /* no offset data (host without camera.scroll_px): nothing measured */
    n.walk(5);
    n.push();
    CHECK(h::analyse(n.v, {}).camera.settles_measured == 0);
}

TEST_CASE("trace: no settle is measured without a subject move since the last reset") {
    Seq s; /* the offset runs down to 0 while the player has never been seen moving */
    s.cur.off_known = true;
    s.cur.off_x = 10;
    s.push();
    s.push();
    s.cur.off_x = 0;
    s.push();
    CHECK(h::analyse(s.v, {}).camera.settles_measured == 0);
}
