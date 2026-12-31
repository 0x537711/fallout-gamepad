/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Per-tick motion and camera trace (T1.1, architecture §6.4 `trace`, §6.6). Read-only
 * measurement: nothing here changes what a pad does in the game.
 *
 * MotionTrace samples once per tick (from walk_route, or between `trace start` and `trace stop`):
 * the player's tile, hot point and camera-free position, the pose (query_int "player.pose",
 * "player.anim", "player.frame"), the host's present counter ("frames.presented"), the walk's
 * and the camera's state (world/walk.h, world/camera.h probes) and the screen centre of an
 * anchor tile (query_tile). The anchor is the player's tile at begin and at each map change; its
 * centre moves exactly with the camera, so the camera's screen motion between two samples is
 * c = -(delta of the anchor centre). The host needs no camera data for it.
 *
 * Which ticks were shown. fgp_tick runs inside the engine's input poll, before the tickers
 * animate objects; the safe point follows; the frame is presented last. So a tick reads the
 * state that the previous loop's present showed. A sample counts as shown when the present
 * counter advanced since the previous sample (or when the counter is unknown: -1). Only shown
 * samples are judged, each against the previous shown one; its deltas cover everything since.
 *
 * analyse() (pure, unit-tested) counts, on shown samples (a run of consecutive defective shown
 * samples is one event; `frames` counts the samples):
 *   1 pose drop      pose stand while the walk is engaged in phase Walking, the previous shown
 *                    pose walk or run (starting from rest, a release, Blocked and Stopping are
 *                    not drops). Cause: reissue (an accepted walk issue within
 *                    kPoseDropCauseWindowUs before, or in the same interval), path_end (no
 *                    move of ours is running any more), other. Also on steady legs, per 20 hexes
 *   2 cycle reset    (data) pose walk/run in two consecutive shown samples with the same
 *                    animation, the frame falls to 0 (not from the highest frame of that animation
 *                    in the trace: the cycle's own wrap) within the cause window after an issue
 *   3 snap-back      (data) camera-free motion against the previous shown motion's heading by
 *                    more than kSnapBackPx while moving
 *   4 camera steps   steps = max(|c.x| / kStepXPx, |c.y| / kStepYPx) rounded, histogram
 *                    0 / 1 / 2 / 3+; multi_step = steps > 1 without a CENTER_ON (centres are
 *                    deliberate cuts, counted as `centers`)
 *   5 against_pan    Look with a nonzero pan stick (the previous shown sample's: the input that
 *                    caused the motion), an axis moving against it by more than kAgainstPx;
 *                    follow_against_walk the same in Follow against the walk stick (data: a
 *                    detour or a wall slide may do it)
 *   6 after_release  after Look ends (kReleaseGraceSamples shown samples skipped: the last pan
 *                    step performed at the last Look tick's safe point), any camera motion
 *                    while Parked that is not a centre and not the px settle to the grid (an
 *                    interval whose camera scroll commands were all settle moves and whose
 *                    motion lies, per axis, between 0 and what those commands asked for: the
 *                    designed settle at rest, counted as after_release_settle_frames). Motion
 *                    from any other command, from none (a foreign scroll), or beyond or against
 *                    the settle's request in the same interval still counts. Return (the
 *                    ease back) is allowed and counted as return_samples; parked_ms,
 *                    parked_max_px (all parked motion, the settle included)
 *   7 foreign        (data) camera motion with no scroll step and no centre of ours since the
 *                    previous shown sample: the engine or a real mouse scrolled
 *   8 px motion      (data) per judged frame max(|c.x|, |c.y|) in a histogram with bins 0, 1-2,
 * 3-4, 5-8, 9-16, 17-32, >32 px (CENTER_ON frames excluded), max_px_per_frame; reversals_x / _y:
 * consecutive nonzero Follow moves on that axis in opposite directions; settle_ms_measured: the
 * last time from the player's camera-free point last moving to host_state.map_offset reaching (0,0)
 * (samples carry off_x/off_y; unmeasured when the host reports no px scrolling), counted in
 *                    settles_measured. Only measured when a move of that point was seen since the
 * last reset (a new map or a break in the samples). This is measured from the frame records, not
 * from the camera module's counters. Without "player.pose" (motion.available false) 1 and 2 are not
 * counted (null, not zero). No pass marks here; walk_route reports the numbers as data,
 * k01-camera-trace expects some.
 */
#ifndef FGP_HARNESS_TRACE_H
#define FGP_HARNESS_TRACE_H

#include "core/ctx_internal.h"

#include <cstdint>
#include <string>
#include <vector>

struct cJSON;

namespace fgp {
namespace harness {

/* Pose classes of query_int "player.pose" (the engine glue's mapping of the fid's animation). */
constexpr int kPoseUnknown = -1;
constexpr int kPoseStand = 0;
constexpr int kPoseWalk = 1;
constexpr int kPoseRun = 2;
constexpr int kPoseOther = 3;

/* Measurement definitions (not feel values, no pass marks). */
constexpr int kStepXPx = 32;                       /* one engine scroll step (gamepad_camera.cc) */
constexpr int kStepYPx = 24;                       /* ... in y */
constexpr int kPxBins = 7;                         /* bins of the px-per-frame histogram */
constexpr int kAgainstPx = 1;                      /* motion against the stick beyond: reversal */
constexpr int kReleaseGraceSamples = 1;            /* shown samples after Look ends not judged */
constexpr int kSnapBackPx = 4;                     /* camera-free motion back beyond: snap-back */
constexpr uint64_t kPoseDropCauseWindowUs = 50000; /* an issue this soon before: cause reissue */
constexpr size_t kMaxTraceSamples = 216000;        /* 1 h at 60 Hz */

/* Camera modes in the samples (camera::Mode as an int, so this header stays pure). */
constexpr int kCamFollow = 0, kCamLook = 1, kCamParked = 2, kCamReturn = 3;
/* Walk phases in the samples (walk::Phase as an int). */
constexpr int kWalkIdle = 0, kWalkWalking = 1, kWalkBlocked = 2, kWalkStopping = 3;

struct TraceSample {
    uint64_t t_us = 0;
    int64_t presented = -1; /* "frames.presented", -1 unknown */
    uint32_t map_gen = 0;
    int32_t tile = -1;
    int32_t x = 0, y = 0; /* player hot point on screen */
    int32_t anchor_tile = -1;
    bool anchor_valid = false;
    int32_t ax = 0, ay = 0; /* the anchor tile's centre on screen */
    int32_t wx = 0, wy = 0; /* x - ax, y - ay: camera-free */
    int pose = kPoseUnknown;
    int anim = -1, frame = -1; /* -1 unknown */
    bool moving = false, running = false;
    bool walk_engaged = false, walk_move_active = false;
    int walk_phase = kWalkIdle;
    float walk_sx = 0, walk_sy = 0;
    int cam_mode = kCamFollow;
    float pan_x = 0, pan_y = 0; /* the pan-role stick, after camera.invert_x / _y */
    uint32_t cam_scroll_steps_delta = 0, cam_centers_delta = 0, issues_accepted_delta = 0;
    /* camera scroll commands performed since the previous sample, and how many of them were the
     * px settle to the grid (camera::Probe scrolls, settle_moves) */
    uint32_t cam_scrolls_delta = 0, cam_settle_moves_delta = 0;
    /* the view motion those settle commands asked for (px, +x right, +y down) */
    int32_t cam_settle_px_x = 0, cam_settle_px_y = 0;
    /* the view's offset from the host grid position (host_state.map_offset_x/y); off_known is
     * false when the host cannot scroll in px (the offset is then always 0 and unmeasured) */
    bool off_known = false;
    int32_t off_x = 0, off_y = 0;
};

/** A stick leg counted as steady (route.h kSteadyLegMs): its time window and hexes entered. */
struct StickLeg {
    uint64_t start_us = 0, end_us = 0;
    uint64_t hexes = 0;
};

struct DropStats {
    uint64_t events = 0, frames = 0;
    uint64_t steady_events = 0, steady_hexes = 0;
    double per_20_hexes = 0;
    uint64_t reissue = 0, path_end = 0, other = 0;                      /* by cause */
    uint64_t steady_reissue = 0, steady_path_end = 0, steady_other = 0; /* by cause, steady legs */
    double reissue_per_20_hexes = 0; /* steady_reissue x 20 / steady_hexes (the T3.1 gate) */
};

struct TraceStats {
    struct Motion {
        bool available = false;
        uint64_t shown_samples = 0, unshown_samples = 0, hexes = 0;
        DropStats pose_drops, cycle_resets;
        uint64_t snap_backs = 0, snap_back_frames = 0;
    } motion;
    struct Camera {
        uint64_t step_histogram[4] = {0, 0, 0, 0};
        uint64_t multi_step = 0, centers = 0, against_pan = 0, follow_against_walk = 0,
                 after_release = 0, return_samples = 0, foreign = 0;
        uint64_t multi_step_frames = 0, against_pan_frames = 0, follow_against_walk_frames = 0,
                 after_release_frames = 0, foreign_frames = 0;
        /* parked frames after release whose motion came only from the px settle (not counted
         * in after_release; data) */
        uint64_t after_release_settle_frames = 0;
        double parked_ms = 0;
        int32_t parked_max_px = 0;
        /* px motion (data, no pass marks): per judged frame max(|dx|, |dy|) of the view without
         * CENTER_ON frames, in bins 0, 1-2, 3-4, 5-8, 9-16, 17-32, >32 */
        uint64_t px_histogram[kPxBins] = {0, 0, 0, 0, 0, 0, 0};
        int32_t max_px_per_frame = 0;
        uint64_t reversals_x = 0, reversals_y = 0; /* direction flips of consecutive Follow moves */
        /* the last interval from the player standing still to the offset reaching 0, in ms
         * (valid when settles_measured > 0) */
        double settle_ms_measured = 0;
        uint64_t settles_measured = 0;
    } camera;
};

/** Count everything (see the header comment). `steady` = the steady stick legs (may be empty:
 *  the steady numbers are then 0). Pure. */
TraceStats analyse(const std::vector<TraceSample> &samples, const std::vector<StickLeg> &steady);

/** {"available", ...} and {"step_histogram", ...} as in route-report / trace-report schemas. */
cJSON *motion_json(const TraceStats &s);
cJSON *camera_json(const TraceStats &s);

class MotionTrace {
public:
    /** Start (or restart) recording: drops old samples, takes the anchor. */
    void begin(Ctx &ctx);
    /** One sample of this tick (no-op when not recording or past kMaxTraceSamples). */
    void sample(Ctx &ctx);
    /** Stop recording (the samples stay). */
    void end(Ctx &ctx);
    bool recording() const { return on_; }

    const std::vector<TraceSample> &samples() const { return samples_; }
    TraceStats stats(const std::vector<StickLeg> &steady = {}) const {
        return analyse(samples_, steady);
    }
    /** The samples as CSV (header line first). */
    std::string csv() const;
    /** csv() through host->write_file; false when the host cannot write. */
    bool write_csv(Ctx &ctx, const std::string &path) const;
    const std::vector<std::string> &warnings() const { return warnings_; }
    uint64_t start_us() const { return start_us_; }
    uint64_t end_us() const { return end_us_; }

private:
    bool on_ = false;
    std::vector<TraceSample> samples_;
    std::vector<std::string> warnings_;
    uint32_t map_gen_ = 0;
    int32_t anchor_ = -1;
    uint64_t steps_ = 0, centers_ = 0, accepted_ = 0, scrolls_ = 0, settles_ = 0;
    int64_t settle_px_x_ = 0, settle_px_y_ = 0;
    uint64_t start_us_ = 0, end_us_ = 0;
    int t_inv_x_ = -1, t_inv_y_ = -1;
};

} // namespace harness
} // namespace fgp

#endif
