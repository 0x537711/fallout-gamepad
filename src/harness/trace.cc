/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Per-tick motion and camera trace (T1.1). See trace.h. */

#include "harness/trace.h"

#include "cJSON.h"
#include "input/bindings.h"
#include "tuning/tunables.h"
#include "world/camera.h"
#include "world/walk.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>

namespace fgp {
namespace harness {

namespace {

constexpr double kPer20Hexes = 20.0;
constexpr double kUsPerMs = 1000.0;

bool walking_pose(int p) {
    return p == kPoseWalk || p == kPoseRun;
}

/* One validator's runs of consecutive defective shown samples. */
struct Run {
    bool open = false;
    /* true when this sample starts a new event */
    bool hit(bool defective, uint64_t *events, uint64_t *frames) {
        if (!defective) {
            open = false;
            return false;
        }
        ++*frames;
        if (open)
            return false;
        open = true;
        ++*events;
        return true;
    }
};

bool in_steady(const std::vector<StickLeg> &legs, uint64_t t) {
    for (const StickLeg &l : legs)
        if (t >= l.start_us && t <= l.end_us)
            return true;
    return false;
}

/* an axis moving against the stick by more than kAgainstPx */
bool against(double c, float stick) {
    return double(stick) * c < 0 && std::fabs(c) > kAgainstPx;
}

void count_cause(DropStats *d, bool steady, bool issue_near, bool move_active) {
    const int cause = issue_near ? 0 : !move_active ? 1 : 2;
    (cause == 0 ? d->reissue : cause == 1 ? d->path_end : d->other)++;
    if (steady) {
        ++d->steady_events;
        (cause == 0 ? d->steady_reissue : cause == 1 ? d->steady_path_end : d->steady_other)++;
    }
}

double per20(uint64_t events, uint64_t hexes) {
    return hexes ? std::round(double(events) * kPer20Hexes / double(hexes) * 100) / 100 : 0;
}

} // namespace

TraceStats analyse(const std::vector<TraceSample> &v, const std::vector<StickLeg> &steady) {
    TraceStats st;
    TraceStats::Motion &m = st.motion;
    TraceStats::Camera &cam = st.camera;
    for (const TraceSample &s : v)
        if (s.pose >= 0)
            m.available = true;
    uint64_t steady_hexes = 0;
    for (const StickLeg &l : steady)
        steady_hexes += l.hexes;
    m.pose_drops.steady_hexes = m.cycle_resets.steady_hexes = steady_hexes;

    Run pose, cycle, snap, multi, pan, follow, release, foreign;
    bool pose_open_cont = false;  /* the pose-drop run may go on */
    std::map<int, int> max_frame; /* highest frame per animation over the trace: its cycle end */
    for (const TraceSample &s : v)
        if (walking_pose(s.pose) && s.anim >= 0) {
            int &mx = max_frame[s.anim];
            mx = std::max(mx, s.frame);
        }
    bool have_issue = false;
    uint64_t last_issue_us = 0;
    uint64_t acc_steps = 0, acc_centers = 0, acc_issues = 0, acc_scrolls = 0, acc_settles = 0;
    int64_t acc_settle_x = 0, acc_settle_y = 0;
    bool have_heading = false;
    double hx = 0, hy = 0;
    /* release window */
    bool after = false;
    int grace = 0;
    int64_t park_x = 0, park_y = 0;
    const TraceSample *p = nullptr; /* previous shown sample */
    /* px motion: the last nonzero Follow move's sign per axis; the settle measurement */
    int last_sx = 0, last_sy = 0;
    uint64_t last_move_us = 0;
    bool awaiting_zero = false, seen_move = false; /* a subject move since the last reset */

    for (size_t i = 0; i < v.size(); ++i) {
        const TraceSample &s = v[i];
        acc_steps += s.cam_scroll_steps_delta;
        acc_centers += s.cam_centers_delta;
        acc_scrolls += s.cam_scrolls_delta;
        acc_settles += s.cam_settle_moves_delta;
        acc_settle_x += s.cam_settle_px_x;
        acc_settle_y += s.cam_settle_px_y;
        acc_issues += s.issues_accepted_delta;
        cam.centers += s.cam_centers_delta;
        if (s.issues_accepted_delta) {
            have_issue = true;
            last_issue_us = s.t_us;
        }
        if (i > 0 && v[i - 1].tile >= 0 && s.tile >= 0 && v[i - 1].map_gen == s.map_gen &&
            s.tile != v[i - 1].tile)
            ++m.hexes;
        const bool shown = i == 0 || s.presented < 0 || s.presented != v[i - 1].presented;
        if (!shown) {
            ++m.unshown_samples;
            continue;
        }
        ++m.shown_samples;
        const bool issue_near =
            acc_issues > 0 || (have_issue && s.t_us >= last_issue_us &&
                               s.t_us - last_issue_us <= kPoseDropCauseWindowUs);
        const bool judged = p && s.tile >= 0 && p->tile >= 0 && p->map_gen == s.map_gen;
        if (!judged) {
            /* the first sample, off the map, a new map: a new reference */
            pose = cycle = snap = multi = pan = follow = release = foreign = Run();
            pose_open_cont = false;
            have_heading = false;
            after = false;
            last_sx = last_sy = 0;
            awaiting_zero = seen_move = false;
        } else {
            const bool is_steady = in_steady(steady, s.t_us);
            /* 1 pose drop */
            if (m.available) {
                const bool stand_walking =
                    s.pose == kPoseStand && s.walk_engaged && s.walk_phase == kWalkWalking;
                const bool start = stand_walking && walking_pose(p->pose);
                const bool def = start || (pose_open_cont && stand_walking);
                if (pose.hit(def, &m.pose_drops.events, &m.pose_drops.frames)) {
                    count_cause(&m.pose_drops, is_steady, issue_near, s.walk_move_active);
                }
                pose_open_cont = def;
                /* 2 cycle reset */
                bool reset = false;
                if (walking_pose(s.pose) && walking_pose(p->pose) && s.anim == p->anim &&
                    s.anim >= 0 && s.frame == 0 && p->frame > 0 && issue_near) {
                    auto it = max_frame.find(p->anim);
                    reset = it == max_frame.end() || p->frame < it->second;
                }
                if (cycle.hit(reset, &m.cycle_resets.events, &m.cycle_resets.frames)) {
                    count_cause(&m.cycle_resets, is_steady, issue_near, s.walk_move_active);
                }
            }
            /* 3 snap-back */
            const bool same_anchor =
                s.anchor_valid && p->anchor_valid && s.anchor_tile == p->anchor_tile;
            bool back = false;
            if (same_anchor && s.moving && p->moving) {
                const double dx = s.wx - p->wx, dy = s.wy - p->wy;
                if (have_heading && dx * hx + dy * hy < -kSnapBackPx)
                    back = true;
                const double len = std::hypot(dx, dy);
                if (len > 0) {
                    hx = dx / len;
                    hy = dy / len;
                    have_heading = true;
                }
            } else {
                have_heading = false;
            }
            snap.hit(back, &m.snap_backs, &m.snap_back_frames);

            /* 4-7 camera */
            if (same_anchor) {
                const double cx = -(double(s.ax) - p->ax), cy = -(double(s.ay) - p->ay);
                const bool moved = cx != 0 || cy != 0;
                const int steps = int(std::max(std::lround(std::fabs(cx) / kStepXPx),
                                               std::lround(std::fabs(cy) / kStepYPx)));
                ++cam.step_histogram[std::min(steps, 3)];
                if (acc_centers == 0) {
                    const int32_t px = int32_t(std::max(std::fabs(cx), std::fabs(cy)));
                    const int bin = px == 0    ? 0
                                    : px <= 2  ? 1
                                    : px <= 4  ? 2
                                    : px <= 8  ? 3
                                    : px <= 16 ? 4
                                    : px <= 32 ? 5
                                               : 6;
                    ++cam.px_histogram[bin];
                    cam.max_px_per_frame = std::max(cam.max_px_per_frame, px);
                }
                if (s.cam_mode == kCamFollow && p->cam_mode == kCamFollow && acc_centers == 0) {
                    const int sx = cx > 0 ? 1 : cx < 0 ? -1 : 0, sy = cy > 0 ? 1 : cy < 0 ? -1 : 0;
                    if (sx != 0) {
                        if (last_sx != 0 && sx != last_sx)
                            ++cam.reversals_x;
                        last_sx = sx;
                    }
                    if (sy != 0) {
                        if (last_sy != 0 && sy != last_sy)
                            ++cam.reversals_y;
                        last_sy = sy;
                    }
                } else {
                    last_sx = last_sy = 0;
                }
                /* the settle: from the player's point last moving to the offset reaching 0 */
                if (s.wx != p->wx || s.wy != p->wy) {
                    last_move_us = s.t_us;
                    seen_move = true;
                }
                if (s.off_known) {
                    if (s.off_x != 0 || s.off_y != 0) {
                        awaiting_zero = true;
                    } else if (awaiting_zero) {
                        awaiting_zero = false;
                        if (seen_move && s.wx == p->wx && s.wy == p->wy) {
                            cam.settle_ms_measured = double(s.t_us - last_move_us) / kUsPerMs;
                            ++cam.settles_measured;
                        }
                    }
                }
                multi.hit(steps > 1 && acc_centers == 0, &cam.multi_step, &cam.multi_step_frames);
                foreign.hit(moved && acc_steps == 0 && acc_centers == 0, &cam.foreign,
                            &cam.foreign_frames);
                const bool look = s.cam_mode == kCamLook && p->cam_mode == kCamLook &&
                                  (p->pan_x != 0 || p->pan_y != 0);
                pan.hit(look && (against(cx, p->pan_x) || against(cy, p->pan_y)), &cam.against_pan,
                        &cam.against_pan_frames);
                const bool fol =
                    s.cam_mode == kCamFollow && p->cam_mode == kCamFollow && p->walk_engaged;
                follow.hit(fol && (against(cx, p->walk_sx) || against(cy, p->walk_sy)),
                           &cam.follow_against_walk, &cam.follow_against_walk_frames);
                /* 6 the release window */
                if (p->cam_mode == kCamLook && s.cam_mode != kCamLook) {
                    after = true;
                    grace = kReleaseGraceSamples;
                    park_x = park_y = 0;
                }
                bool rel = false;
                if (after) {
                    if (grace > 0) {
                        --grace;
                    } else if (s.cam_mode == kCamParked) {
                        /* the px settle to the grid is designed (it runs at rest, parked too);
                           an interval moved by settle commands alone is not a release drift */
                        /* within the request per axis: a foreign scroll in the same interval
                           (larger, or the other way) is not hidden */
                        const auto within = [](double c, int64_t req) {
                            return c >= double(std::min<int64_t>(0, req)) &&
                                   c <= double(std::max<int64_t>(0, req));
                        };
                        const bool settle_only = acc_settles > 0 && acc_settles == acc_scrolls &&
                                                 within(cx, acc_settle_x) &&
                                                 within(cy, acc_settle_y);
                        rel = moved && acc_centers == 0 && !settle_only;
                        if (moved && acc_centers == 0 && settle_only)
                            ++cam.after_release_settle_frames;
                        cam.parked_ms += double(s.t_us - p->t_us) / kUsPerMs;
                        if (acc_centers == 0) {
                            park_x += int64_t(cx);
                            park_y += int64_t(cy);
                        }
                        cam.parked_max_px = std::max<int32_t>(
                            cam.parked_max_px,
                            int32_t(std::max(std::llabs(park_x), std::llabs(park_y))));
                    } else if (s.cam_mode == kCamReturn) {
                        if (moved)
                            ++cam.return_samples;
                    } else {
                        after = false; /* follow again, or a new look */
                    }
                }
                release.hit(rel, &cam.after_release, &cam.after_release_frames);
            } else {
                multi = pan = follow = release = foreign = Run();
                last_sx = last_sy = 0;
                awaiting_zero = seen_move = false;
                if (p->cam_mode == kCamLook && s.cam_mode != kCamLook) {
                    after = true;
                    grace = kReleaseGraceSamples;
                    park_x = park_y = 0;
                }
            }
        }
        acc_steps = acc_centers = acc_issues = acc_scrolls = acc_settles = 0;
        acc_settle_x = acc_settle_y = 0;
        p = &s;
    }
    m.pose_drops.per_20_hexes = per20(m.pose_drops.steady_events, steady_hexes);
    m.cycle_resets.per_20_hexes = per20(m.cycle_resets.steady_events, steady_hexes);
    m.pose_drops.reissue_per_20_hexes = per20(m.pose_drops.steady_reissue, steady_hexes);
    m.cycle_resets.reissue_per_20_hexes = per20(m.cycle_resets.steady_reissue, steady_hexes);
    return st;
}

namespace {

cJSON *drops_json(const DropStats &d) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "events", double(d.events));
    cJSON_AddNumberToObject(o, "frames", double(d.frames));
    cJSON_AddNumberToObject(o, "steady_events", double(d.steady_events));
    cJSON_AddNumberToObject(o, "steady_hexes", double(d.steady_hexes));
    cJSON_AddNumberToObject(o, "per_20_hexes", d.per_20_hexes);
    cJSON *c = cJSON_AddObjectToObject(o, "by_cause");
    cJSON_AddNumberToObject(c, "reissue", double(d.reissue));
    cJSON_AddNumberToObject(c, "path_end", double(d.path_end));
    cJSON_AddNumberToObject(c, "other", double(d.other));
    cJSON *sc = cJSON_AddObjectToObject(o, "steady_by_cause");
    cJSON_AddNumberToObject(sc, "reissue", double(d.steady_reissue));
    cJSON_AddNumberToObject(sc, "path_end", double(d.steady_path_end));
    cJSON_AddNumberToObject(sc, "other", double(d.steady_other));
    cJSON_AddNumberToObject(o, "reissue_per_20_hexes", d.reissue_per_20_hexes);
    return o;
}

} // namespace

cJSON *motion_json(const TraceStats &s) {
    const TraceStats::Motion &m = s.motion;
    cJSON *o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "available", m.available);
    if (m.available) {
        cJSON_AddItemToObject(o, "pose_drops", drops_json(m.pose_drops));
        cJSON_AddItemToObject(o, "cycle_resets", drops_json(m.cycle_resets));
    } else {
        cJSON_AddNullToObject(o, "pose_drops");
        cJSON_AddNullToObject(o, "cycle_resets");
    }
    cJSON_AddNumberToObject(o, "snap_backs", double(m.snap_backs));
    cJSON_AddNumberToObject(o, "snap_back_frames", double(m.snap_back_frames));
    cJSON_AddNumberToObject(o, "shown_samples", double(m.shown_samples));
    cJSON_AddNumberToObject(o, "unshown_samples", double(m.unshown_samples));
    cJSON_AddNumberToObject(o, "hexes", double(m.hexes));
    return o;
}

cJSON *camera_json(const TraceStats &s) {
    const TraceStats::Camera &c = s.camera;
    cJSON *o = cJSON_CreateObject();
    cJSON *h = cJSON_AddArrayToObject(o, "step_histogram");
    for (uint64_t n : c.step_histogram)
        cJSON_AddItemToArray(h, cJSON_CreateNumber(double(n)));
    cJSON_AddNumberToObject(o, "multi_step", double(c.multi_step));
    cJSON_AddNumberToObject(o, "centers", double(c.centers));
    cJSON_AddNumberToObject(o, "against_pan", double(c.against_pan));
    cJSON_AddNumberToObject(o, "follow_against_walk", double(c.follow_against_walk));
    cJSON_AddNumberToObject(o, "after_release", double(c.after_release));
    cJSON_AddNumberToObject(o, "return_samples", double(c.return_samples));
    cJSON_AddNumberToObject(o, "foreign", double(c.foreign));
    cJSON_AddNumberToObject(o, "parked_ms", std::round(c.parked_ms));
    cJSON_AddNumberToObject(o, "parked_max_px", c.parked_max_px);
    cJSON *ph = cJSON_AddArrayToObject(o, "px_histogram");
    for (uint64_t n : c.px_histogram)
        cJSON_AddItemToArray(ph, cJSON_CreateNumber(double(n)));
    cJSON_AddNumberToObject(o, "max_px_per_frame", c.max_px_per_frame);
    cJSON_AddNumberToObject(o, "reversals_x", double(c.reversals_x));
    cJSON_AddNumberToObject(o, "reversals_y", double(c.reversals_y));
    cJSON_AddNumberToObject(o, "settles_measured", double(c.settles_measured));
    if (c.settles_measured)
        cJSON_AddNumberToObject(o, "settle_ms_measured", std::round(c.settle_ms_measured));
    else
        cJSON_AddNullToObject(o, "settle_ms_measured");
    cJSON *f = cJSON_AddObjectToObject(o, "frames");
    cJSON_AddNumberToObject(f, "multi_step", double(c.multi_step_frames));
    cJSON_AddNumberToObject(f, "against_pan", double(c.against_pan_frames));
    cJSON_AddNumberToObject(f, "follow_against_walk", double(c.follow_against_walk_frames));
    cJSON_AddNumberToObject(f, "after_release", double(c.after_release_frames));
    cJSON_AddNumberToObject(f, "foreign", double(c.foreign_frames));
    cJSON_AddNumberToObject(f, "after_release_settle", double(c.after_release_settle_frames));
    return o;
}

/* ---- the sampler --------------------------------------------------------------------------- */

void MotionTrace::begin(Ctx &ctx) {
    on_ = true;
    samples_.clear();
    warnings_.clear();
    map_gen_ = ctx.host_state.map_generation;
    anchor_ = ctx.host_state.player_tile;
    const camera::Probe cp = camera::probe(ctx);
    steps_ = cp.scroll_steps;
    centers_ = cp.centers;
    scrolls_ = cp.scrolls;
    settles_ = cp.settle_moves;
    settle_px_x_ = cp.settle_px_x;
    settle_px_y_ = cp.settle_px_y;
    accepted_ = world::walk::measure(ctx).accepted;
    start_us_ = end_us_ = ctx.now_us;
    t_inv_x_ = tunables::find(ctx, "camera.invert_x");
    t_inv_y_ = tunables::find(ctx, "camera.invert_y");
}

void MotionTrace::end(Ctx &ctx) {
    if (on_)
        end_us_ = ctx.now_us;
    on_ = false;
}

void MotionTrace::sample(Ctx &ctx) {
    if (!on_)
        return;
    if (samples_.size() >= kMaxTraceSamples) {
        if (warnings_.empty())
            warnings_.push_back("trace: " + std::to_string(kMaxTraceSamples) +
                                " samples recorded, the rest of the run is not traced");
        return;
    }
    end_us_ = ctx.now_us;
    const fgp_host_state &hs = ctx.host_state;
    TraceSample s;
    s.t_us = ctx.now_us;
    s.map_gen = hs.map_generation;
    s.tile = hs.player_tile;
    s.x = hs.player_x;
    s.y = hs.player_y;
    if (s.map_gen != map_gen_ || anchor_ < 0) {
        map_gen_ = s.map_gen;
        anchor_ = hs.player_tile;
    }
    s.anchor_tile = anchor_;
    fgp_tile_info ti;
    std::memset(&ti, 0, sizeof ti);
    if (s.tile >= 0 && anchor_ >= 0 && ctx.host.query_tile &&
        ctx.host.query_tile(ctx.host.user, anchor_, &ti) == 1 && ti.valid) {
        s.anchor_valid = true;
        s.ax = ti.x;
        s.ay = ti.y;
        s.wx = s.x - ti.x;
        s.wy = s.y - ti.y;
    }
    if (ctx.host.query_int) {
        int32_t val = 0;
        if (ctx.host.query_int(ctx.host.user, "frames.presented", 0, &val) == 1)
            s.presented = val;
        if (ctx.host.query_int(ctx.host.user, "player.pose", 0, &val) == 1)
            s.pose = val;
        if (ctx.host.query_int(ctx.host.user, "player.anim", 0, &val) == 1)
            s.anim = val;
        if (ctx.host.query_int(ctx.host.user, "player.frame", 0, &val) == 1)
            s.frame = val;
    }
    s.moving = (hs.player_flags & FGP_PF_MOVING) != 0;
    s.running = (hs.player_flags & FGP_PF_RUNNING) != 0;
    const world::walk::Probe wp = world::walk::probe(ctx);
    s.walk_engaged = wp.engaged;
    s.walk_move_active = wp.move_active;
    s.walk_phase = int(wp.phase);
    s.walk_sx = wp.sx;
    s.walk_sy = wp.sy;
    const camera::Probe cp = camera::probe(ctx);
    s.cam_mode = int(cp.mode);
    s.off_known = cp.px;
    s.off_x = hs.map_offset_x;
    s.off_y = hs.map_offset_y;
    float px = 0, py = 0;
    bindings::stick(ctx, bindings::Role::Pan, &px, &py);
    if (t_inv_x_ >= 0 && tunables::value(ctx, t_inv_x_) != 0)
        px = -px;
    if (t_inv_y_ >= 0 && tunables::value(ctx, t_inv_y_) != 0)
        py = -py;
    s.pan_x = px;
    s.pan_y = py;
    s.cam_scroll_steps_delta = uint32_t(cp.scroll_steps - std::min(steps_, cp.scroll_steps));
    s.cam_centers_delta = uint32_t(cp.centers - std::min(centers_, cp.centers));
    s.cam_scrolls_delta = uint32_t(cp.scrolls - std::min(scrolls_, cp.scrolls));
    s.cam_settle_moves_delta = uint32_t(cp.settle_moves - std::min(settles_, cp.settle_moves));
    if (s.cam_settle_moves_delta > 0) { /* (a module reset re-bases the sums with no delta) */
        s.cam_settle_px_x = int32_t(cp.settle_px_x - settle_px_x_);
        s.cam_settle_px_y = int32_t(cp.settle_px_y - settle_px_y_);
    }
    const uint64_t acc = world::walk::measure(ctx).accepted;
    s.issues_accepted_delta = uint32_t(acc - std::min(accepted_, acc));
    steps_ = cp.scroll_steps;
    centers_ = cp.centers;
    scrolls_ = cp.scrolls;
    settles_ = cp.settle_moves;
    settle_px_x_ = cp.settle_px_x;
    settle_px_y_ = cp.settle_px_y;
    accepted_ = acc;
    samples_.push_back(s);
}

std::string MotionTrace::csv() const {
    std::string o =
        "t_us,presented,map_gen,tile,x,y,anchor_tile,anchor_valid,ax,ay,wx,wy,pose,anim,frame,"
        "moving,running,walk_engaged,walk_move_active,walk_phase,walk_sx,walk_sy,cam_mode,pan_x,"
        "pan_y,cam_scroll_steps_delta,cam_centers_delta,issues_accepted_delta,off_known,off_x,off_"
        "y,cam_scrolls_delta,cam_settle_moves_delta,cam_settle_px_x,cam_settle_px_y\n";
    o.reserve(o.size() + samples_.size() * 96);
    char b[320];
    for (const TraceSample &s : samples_) {
        std::snprintf(
            b, sizeof b,
            "%llu,%lld,%u,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%.3f,%.3f,%d,"
            "%.3f,%.3f,%u,%u,%u,%d,%d,%d,%u,%u,%d,%d\n",
            static_cast<unsigned long long>(s.t_us), static_cast<long long>(s.presented), s.map_gen,
            s.tile, s.x, s.y, s.anchor_tile, s.anchor_valid ? 1 : 0, s.ax, s.ay, s.wx, s.wy, s.pose,
            s.anim, s.frame, s.moving ? 1 : 0, s.running ? 1 : 0, s.walk_engaged ? 1 : 0,
            s.walk_move_active ? 1 : 0, s.walk_phase, double(s.walk_sx), double(s.walk_sy),
            s.cam_mode, double(s.pan_x), double(s.pan_y), s.cam_scroll_steps_delta,
            s.cam_centers_delta, s.issues_accepted_delta, s.off_known ? 1 : 0, s.off_x, s.off_y,
            s.cam_scrolls_delta, s.cam_settle_moves_delta, s.cam_settle_px_x, s.cam_settle_px_y);
        o += b;
    }
    return o;
}

bool MotionTrace::write_csv(Ctx &ctx, const std::string &path) const {
    if (!ctx.host.write_file)
        return false;
    const std::string c = csv();
    return ctx.host.write_file(ctx.host.user, path.c_str(), c.data(), c.size()) == 1;
}

} // namespace harness
} // namespace fgp
