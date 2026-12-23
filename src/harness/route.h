/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * `walk_route ROUTE.json [report=NAME] [trace_csv=on|off]`: the mechanical walk report
 * (architecture §6.6, UX §1.3 step 1, task R02). A route (data/schema/route.schema.json) is a list
 * of legs played on the left stick through the script device, so the walk module (world/walk.h)
 * sees exactly what a pad would give it:
 *
 *   {"stick": [X, Y], "ms": N}  deflect for N ms (X, Y in -1..1, +y down). A stick leg followed
 *                               directly by another stick leg hands over without passing through
 *                               neutral (a heading change while walking); otherwise the stick
 *                               returns to neutral at its end (a release: one overshoot trial)
 *   {"settle": N}               wait until the player is at rest and the walk idle, at most N ms;
 *                               still moving or not idle then = a "settle_timeout" stuck event
 *   {"wait": N}                 wait N ms
 *   {"repeat": K, "legs": [...]}  the legs K times
 * Every leg may carry a "label". A relative ROUTE path is taken from the script's directory.
 *
 * While the route runs, the walk observer (walk::set_observer) and the walk's aggregate counters
 * (walk::measure, deltas over the route) give:
 *   defects     bounds violations (player tile not in_scroll_bounds, every frame, with tiles),
 *               stuck events (deflected 1 s with a destination and no hex entered; still moving
 *               1 s after a performed stop; a settle timeout), with leg and tile
 *   data        path requests (accepted share, reasons for the rest), release overshoot in hexes
 *               (walk / run), input-to-movement latency (from the first frame of a new heading,
 *               from rest or a turn of more than kHeadingChangeDeg, to the first frame whose
 *               camera-free motion is within kMotionMatchDeg of it; also the walk's own
 *               accept-to-motion latency), animation restarts per 20 hexes on stick legs of at
 *               least kSteadyLegMs, frame hitches (frame time > 2 x the median while moving), map
 *               changes and the nearest exit grid seen on each leg
 * The route also runs the per-tick motion and camera trace (harness/trace.h, T1.1): report
 * sections "motion" (pose drops, per 20 hexes on the steady legs; cycle resets; snap-backs;
 * shown / unshown samples) and "camera" (scroll steps per shown frame 0 / 1 / 2 / 3+, multi-step
 * frames, centres, motion against the pan or walk stick, after the LT release, foreign scrolls),
 * and with trace_csv=on (the default) every sample as NAME.trace.csv.
 * No pass mark on the data (the trace numbers included). The defects are script failures
 * (exit 1), an early end a warning; the report is written either way, as NAME.json and NAME.md in
 * the dump dir (default route-<route name>[-<preset>]), format
 * data/schema/route-report.schema.json.
 * The route stops early (report "aborted") when the walk loses the map for kLostMapUs (a screen,
 * dialogue, combat, the world map after an exit grid). A map change is counted, and the route
 * goes on; leaving the hex map is counted as "left_map".
 */
#ifndef FGP_HARNESS_ROUTE_H
#define FGP_HARNESS_ROUTE_H

#include "core/ctx_internal.h"
#include "harness/trace.h"
#include "world/walk.h"

#include <cstdint>
#include <string>
#include <vector>

namespace fgp {
namespace harness {

/* Measurement definitions (not feel values). */
constexpr double kHeadingChangeDeg = 20;       /* a new heading for the latency trial */
constexpr double kMotionMatchDeg = 60;         /* motion "in the new direction" */
constexpr uint64_t kLatencyGiveUpUs = 1000000; /* no matching motion within: unmatched */
constexpr uint64_t kSteadyLegMs = 2000;        /* stick legs counted for restarts */
constexpr uint64_t kLegOverlapUs = 60000;      /* stick-to-stick hand-over overlap */
constexpr uint64_t kLostMapUs = 3000000;       /* walk off the map this long: abort */
constexpr int kSettlePolls = 3;                /* at rest this many polls = settled */
constexpr int kExitSamplePolls = 6;            /* exit-grid distance sampled every N polls */
constexpr size_t kMaxRouteLegs = 4000;         /* after repeat expansion */

struct RouteLeg {
    enum class Kind { Stick, Settle, Wait } kind = Kind::Wait;
    float x = 0, y = 0;
    uint64_t us = 0;
    std::string label;
};

struct Route {
    std::string name, profile, map, save, description;
    int32_t start_tile = -1;
    std::vector<RouteLeg> legs; /* repeats expanded */
};

/** Parse a route file. false with *err (path-free message) on anything malformed. */
bool parse_route(const char *text, size_t len, Route *out, std::string *err);

/** min / median / max / mean of a sample (n = 0: all 0). Median = the lower middle value. */
struct Dist {
    size_t n = 0;
    double min = 0, median = 0, max = 0, mean = 0;
};
Dist dist(std::vector<double> v);

class RouteWalker {
public:
    /** `path` as written in the script; `report` = NAME or empty. */
    RouteWalker(const std::string &path, const std::string &report);
    /** The route's motion trace (samples kept after the route ends). */
    const MotionTrace &trace() const { return trace_; }
    ~RouteWalker();

    /** Advance; true when the route is finished (or could not start). */
    bool tick(Ctx &ctx);
    std::string waiting_for() const { return why_; }

    /** Report file base name (without extension), known after the first tick. */
    const std::string &report_name() const { return report_; }
    /** The report as JSON (malloc'd, caller frees) and as a short markdown table. */
    char *report_json(Ctx &ctx) const;
    std::string report_md(Ctx &ctx) const;

    const std::vector<std::string> &failures() const { return failures_; }
    const std::vector<std::string> &warnings() const { return warnings_; }
    /** One line for the log. */
    std::string summary_line() const;

    /* ---- observer callbacks (public for the C-style trampolines) ---- */
    void on_frame(const world::walk::FrameRecord &f);
    void on_issue(const world::walk::IssueRecord &r);
    void on_stop(const world::walk::StopRecord &r);

    struct StuckEvent {
        int leg;
        int32_t tile;
        std::string kind; /* deflected, after_release, settle_timeout */
    };
    struct LegResult {
        int32_t start_tile = -1, end_tile = -1;
        uint64_t hexes = 0, accepted = 0, restarts = 0, rejected = 0;
        int32_t min_exit_hexes = -1; /* nearest exit grid on screen during the leg; -1 none */
        bool map_changed = false, skipped = false;
        double ms = 0;
        uint64_t start_us = 0, end_us = 0;
    };
    struct BoundsEvent {
        int leg;
        int32_t tile;
        uint64_t frames;
        int32_t dest, from, path_len; /* the last accepted destination then */
        std::string why;
        bool engaged, moving;
        std::vector<int32_t> trail; /* the tiles entered before it, oldest first, then `tile` */
        std::string recent;         /* the last walk issues and stops before it, oldest first */
    };
    struct Hitch {
        double ms;
        int32_t tile;
        int leg;
    };

private:
    bool start(Ctx &ctx);
    void finish(Ctx &ctx);
    bool run_leg(Ctx &ctx, uint64_t now);
    void sample(Ctx &ctx);

    std::string path_, report_, why_;
    Route route_;
    bool started_ = false, done_ = false, observing_ = false;
    Ctx *ctx_ = nullptr;
    std::vector<std::string> failures_, warnings_;
    std::string aborted_;
    std::string preset_;
    std::vector<std::pair<std::string, double>> tunables_;

    /* progress */
    size_t leg_ = 0;
    bool leg_entered_ = false;
    uint64_t leg_start_us_ = 0, route_start_us_ = 0, route_end_us_ = 0;
    int settle_polls_ = 0;
    uint64_t lost_since_us_ = 0;
    uint32_t polls_ = 0;
    int32_t actual_start_tile_ = -1;
    uint32_t map_gen_ = 0;

    /* the motion and camera trace (T1.1), analysed in finish() */
    MotionTrace trace_;
    TraceStats tstats_;

    /* measure snapshots */
    world::walk::Measure base_, last_;
    bool have_last_ = false;

    /* results */
    std::vector<LegResult> legs_;
    std::vector<StuckEvent> stuck_;
    std::vector<int32_t> bounds_tiles_;
    std::vector<BoundsEvent> bounds_events_;
    bool in_violation_ = false;
    world::walk::IssueRecord last_accepted_{};
    bool have_accepted_ = false;
    std::vector<int32_t> trail_;      /* the last kTrail tiles entered */
    std::vector<std::string> recent_; /* the last kRecent issues / stops, as text */
    void note_recent(std::string s);
    uint64_t left_map_ = 0;
    bool was_on_map_ = true;
    uint64_t map_changes_ = 0;
    std::vector<double> over_walk_, over_run_;
    std::vector<double> lat_rest_, lat_turn_;
    uint64_t lat_unmatched_ = 0;
    std::vector<double> frame_ms_;
    std::vector<Hitch> frames_;

    /* observer state */
    bool have_prev_frame_ = false;
    world::walk::FrameRecord prev_frame_{};
    bool prev_engaged_ = false;
    double prev_angle_ = 0;
    bool lat_open_ = false, lat_turn_open_ = false;
    uint64_t lat_t0_ = 0;
    double lat_dx_ = 0, lat_dy_ = 0;
    std::vector<std::pair<uint64_t, bool>> stop_running_; /* stop seq -> running at release */
};

} // namespace harness
} // namespace fgp

#endif
