/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* walk_route: the mechanical walk report. See route.h. */

#include "harness/route.h"

#include "device/script.h"
#include "tuning/tunables.h"
#include "world/candidates.h"

#include "cJSON.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace fgp {
namespace harness {

namespace wk = world::walk;

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kUsPerMs = 1000.0;
constexpr int kMaxDepth = 4;           /* nested repeats */
constexpr size_t kMaxListed = 50;      /* tiles / events listed in the report */
constexpr double kHitchFactor = 2.0;   /* "frame time > 2x the median" (UX §1.3) */
constexpr double kRestartHexes = 20.0; /* "restarts per 20 hexes" (UX §1.3) */
constexpr int32_t kExitNearHexes = 2;  /* "routes that pass within 2 hexes of an exit grid" */

bool num_ms(const cJSON *v, uint64_t *us) {
    if (!cJSON_IsNumber(v) || !std::isfinite(v->valuedouble) || v->valuedouble < 0 ||
        v->valuedouble > 3600e3)
        return false;
    *us = uint64_t(std::llround(v->valuedouble * kUsPerMs));
    return true;
}

bool parse_legs(const cJSON *arr, int depth, std::vector<RouteLeg> *out, std::string *err) {
    if (!cJSON_IsArray(arr)) {
        *err = "\"legs\" must be an array";
        return false;
    }
    if (depth > kMaxDepth) {
        *err = "repeats nested too deeply";
        return false;
    }
    int idx = 0;
    const cJSON *l;
    cJSON_ArrayForEach(l, arr) {
        ++idx;
        const std::string where = "leg " + std::to_string(idx) + ": ";
        if (!cJSON_IsObject(l)) {
            *err = where + "not an object";
            return false;
        }
        const cJSON *lab = cJSON_GetObjectItem(l, "label");
        const std::string label = cJSON_IsString(lab) ? lab->valuestring : "";
        const cJSON *stick = cJSON_GetObjectItem(l, "stick");
        const cJSON *settle = cJSON_GetObjectItem(l, "settle");
        const cJSON *wait = cJSON_GetObjectItem(l, "wait");
        const cJSON *rep = cJSON_GetObjectItem(l, "repeat");
        const int kinds = (stick ? 1 : 0) + (settle ? 1 : 0) + (wait ? 1 : 0) + (rep ? 1 : 0);
        if (kinds != 1) {
            *err = where + "needs exactly one of stick, settle, wait, repeat";
            return false;
        }
        if (rep) {
            if (!cJSON_IsNumber(rep) || rep->valueint < 1 || rep->valueint > 1000) {
                *err = where + "repeat must be 1..1000";
                return false;
            }
            std::vector<RouteLeg> body;
            if (!parse_legs(cJSON_GetObjectItem(l, "legs"), depth + 1, &body, err)) {
                *err = where + *err;
                return false;
            }
            for (int k = 0; k < rep->valueint; ++k) {
                if (out->size() + body.size() > kMaxRouteLegs) {
                    *err = "more than " + std::to_string(kMaxRouteLegs) + " legs";
                    return false;
                }
                out->insert(out->end(), body.begin(), body.end());
            }
            continue;
        }
        RouteLeg leg;
        leg.label = label;
        if (stick) {
            if (!cJSON_IsArray(stick) || cJSON_GetArraySize(stick) != 2 ||
                !cJSON_IsNumber(cJSON_GetArrayItem(stick, 0)) ||
                !cJSON_IsNumber(cJSON_GetArrayItem(stick, 1))) {
                *err = where + "stick must be [X, Y]";
                return false;
            }
            const double x = cJSON_GetArrayItem(stick, 0)->valuedouble;
            const double y = cJSON_GetArrayItem(stick, 1)->valuedouble;
            if (!(x >= -1 && x <= 1 && y >= -1 && y <= 1)) {
                *err = where + "stick values must be in -1..1";
                return false;
            }
            leg.kind = RouteLeg::Kind::Stick;
            leg.x = float(x);
            leg.y = float(y);
            if (!num_ms(cJSON_GetObjectItem(l, "ms"), &leg.us) || leg.us == 0) {
                *err = where + "stick needs \"ms\" > 0";
                return false;
            }
        } else if (settle) {
            leg.kind = RouteLeg::Kind::Settle;
            if (!num_ms(settle, &leg.us)) {
                *err = where + "settle must be a duration in ms";
                return false;
            }
        } else {
            leg.kind = RouteLeg::Kind::Wait;
            if (!num_ms(wait, &leg.us)) {
                *err = where + "wait must be a duration in ms";
                return false;
            }
        }
        if (out->size() >= kMaxRouteLegs) {
            *err = "more than " + std::to_string(kMaxRouteLegs) + " legs";
            return false;
        }
        out->push_back(leg);
    }
    return true;
}

std::string str_of(const cJSON *o, const char *k) {
    const cJSON *v = cJSON_GetObjectItem(o, k);
    return cJSON_IsString(v) ? v->valuestring : "";
}

double angle_of(double x, double y) {
    return std::atan2(y, x);
}

double angle_diff_deg(double a, double b) {
    double d = std::fabs(a - b) * 180.0 / kPi;
    while (d > 360)
        d -= 360;
    return d > 180 ? 360 - d : d;
}

double round1(double v) {
    return std::round(v * 10) / 10;
}

void add_dist(cJSON *o, const char *key, const std::vector<double> &v) {
    const Dist d = dist(v);
    cJSON *j = cJSON_AddObjectToObject(o, key);
    cJSON_AddNumberToObject(j, "n", double(d.n));
    cJSON_AddNumberToObject(j, "min", round1(d.min));
    cJSON_AddNumberToObject(j, "median", round1(d.median));
    cJSON_AddNumberToObject(j, "max", round1(d.max));
    cJSON_AddNumberToObject(j, "mean", std::round(d.mean * 100) / 100);
}

std::string fmt_dist(const std::vector<double> &v, const char *unit = "") {
    if (v.empty())
        return "-";
    const Dist d = dist(v);
    char buf[96];
    std::snprintf(buf, sizeof buf, "%g / %g / %g%s (n=%zu)", round1(d.min), round1(d.median),
                  round1(d.max), unit, d.n);
    return buf;
}

std::string script_dir(const std::string &script) {
    const size_t s = script.find_last_of('/');
    return s == std::string::npos ? std::string() : script.substr(0, s + 1);
}

std::string safe_name(const std::string &s) {
    std::string o;
    for (char c : s)
        o += (std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || c == '.')
                 ? c
                 : '_';
    return o;
}

} // namespace

/* ---- parsing ---------------------------------------------------------------------------- */

bool parse_route(const char *text, size_t len, Route *out, std::string *err) {
    cJSON *j = cJSON_ParseWithLength(text, len);
    if (!j) {
        *err = "not JSON";
        return false;
    }
    bool ok = false;
    do {
        const cJSON *f = cJSON_GetObjectItem(j, "format");
        if (!cJSON_IsString(f) || std::strcmp(f->valuestring, "fgp-route") != 0) {
            *err = "not an fgp-route file (\"format\": \"fgp-route\")";
            break;
        }
        const cJSON *v = cJSON_GetObjectItem(j, "version");
        if (!cJSON_IsNumber(v) || v->valueint != 1) {
            *err = "only version 1 is supported";
            break;
        }
        out->name = str_of(j, "name");
        if (out->name.empty()) {
            *err = "\"name\" is required";
            break;
        }
        out->profile = str_of(j, "profile");
        out->map = str_of(j, "map");
        out->save = str_of(j, "save");
        out->description = str_of(j, "description");
        const cJSON *st = cJSON_GetObjectItem(j, "start_tile");
        out->start_tile = cJSON_IsNumber(st) ? st->valueint : -1;
        out->legs.clear();
        if (!parse_legs(cJSON_GetObjectItem(j, "legs"), 0, &out->legs, err))
            break;
        if (out->legs.empty()) {
            *err = "the route has no legs";
            break;
        }
        ok = true;
    } while (false);
    cJSON_Delete(j);
    return ok;
}

Dist dist(std::vector<double> v) {
    Dist d;
    d.n = v.size();
    if (v.empty())
        return d;
    std::sort(v.begin(), v.end());
    d.min = v.front();
    d.max = v.back();
    d.median = v[(v.size() - 1) / 2];
    double s = 0;
    for (double x : v)
        s += x;
    d.mean = s / double(v.size());
    return d;
}

/* ---- the walker --------------------------------------------------------------------------- */

RouteWalker::RouteWalker(const std::string &path, const std::string &report)
    : path_(path), report_(report) {}

RouteWalker::~RouteWalker() {
    if (observing_ && ctx_)
        wk::clear_observer(*ctx_);
}

bool RouteWalker::start(Ctx &ctx) {
    ctx_ = &ctx;
    started_ = true;
    std::string full = path_;
    if (!full.empty() && full[0] != '/')
        full = script_dir(ctx.script_path) + full;
    char *data = nullptr;
    size_t len = 0;
    if (!ctx.host.read_file || !ctx.host.read_file(ctx.host.user, full.c_str(), &data, &len) ||
        !data) {
        failures_.push_back("walk_route: cannot read " + full);
        return false;
    }
    std::string err;
    const bool ok = parse_route(data, len, &route_, &err);
    if (ctx.host.free_buffer)
        ctx.host.free_buffer(ctx.host.user, data);
    if (!ok) {
        failures_.push_back("walk_route: " + full + ": " + err);
        return false;
    }
    if (!route_.profile.empty() && route_.profile != ctx.profile)
        warnings_.push_back("route profile " + route_.profile + " differs from the running " +
                            ctx.profile);
    preset_ = tunables::active_preset(ctx);
    if (report_.empty())
        report_ = "route-" + safe_name(route_.name) + (preset_.empty() ? "" : "-" + preset_);
    for (int i = 0; i < tunables::count(ctx); ++i) {
        const tunables::Def *d = tunables::def(ctx, i);
        if (d && d->key.compare(0, 5, "walk.") == 0)
            tunables_.push_back({d->key, tunables::value(ctx, i)});
    }
    actual_start_tile_ = ctx.host_state.player_tile;
    if (route_.start_tile >= 0 && actual_start_tile_ != route_.start_tile)
        warnings_.push_back("start tile " + std::to_string(actual_start_tile_) +
                            ", the route expects " + std::to_string(route_.start_tile));
    map_gen_ = ctx.host_state.map_generation;
    base_ = wk::measure(ctx);
    legs_.assign(route_.legs.size(), LegResult());
    wk::Observer o;
    o.user = this;
    o.frame = [](void *u, const wk::FrameRecord &f) { static_cast<RouteWalker *>(u)->on_frame(f); };
    o.issue = [](void *u, const wk::IssueRecord &r) { static_cast<RouteWalker *>(u)->on_issue(r); };
    o.stop = [](void *u, const wk::StopRecord &r) { static_cast<RouteWalker *>(u)->on_stop(r); };
    wk::set_observer(ctx, o);
    observing_ = true;
    route_start_us_ = ctx.now_us;
    trace_.begin(ctx);
    logf(ctx, FGP_LOG_INFO, "walk_route: %s (%zu legs), preset '%s', start tile %d",
         route_.name.c_str(), route_.legs.size(), preset_.c_str(), actual_start_tile_);
    return true;
}

void RouteWalker::finish(Ctx &ctx) {
    done_ = true;
    route_end_us_ = ctx.now_us;
    device::script::clear(ctx);
    if (observing_) {
        wk::clear_observer(ctx);
        observing_ = false;
    }
    last_ = wk::measure(ctx);
    have_last_ = true;
    trace_.end(ctx);
    if (leg_ < legs_.size() && leg_entered_) { /* ended early in this leg */
        legs_[leg_].start_us = leg_start_us_;
        legs_[leg_].end_us = ctx.now_us;
    }
    /* the legs of "restarts per 20 hexes" (report_json) */
    std::vector<StickLeg> steady;
    for (size_t i = 0; i < legs_.size(); ++i)
        if (route_.legs[i].kind == RouteLeg::Kind::Stick &&
            route_.legs[i].us >= kSteadyLegMs * 1000 && !legs_[i].skipped)
            steady.push_back({legs_[i].start_us, legs_[i].end_us, legs_[i].hexes});
    tstats_ = trace_.stats(steady);
    for (const std::string &w : trace_.warnings())
        warnings_.push_back("walk_route " + route_.name + ": " + w);
    /* defects are failures */
    const uint64_t bounds = last_.bounds_violations - base_.bounds_violations;
    if (bounds)
        failures_.push_back("walk_route " + route_.name + ": " + std::to_string(bounds) +
                            " frame(s) with the player outside the scrollable area");
    if (!stuck_.empty())
        failures_.push_back("walk_route " + route_.name + ": " + std::to_string(stuck_.size()) +
                            " stuck event(s)");
    /* an early end (an exit grid to the world map, a dialogue) is reported, not a defect */
    if (!aborted_.empty())
        warnings_.push_back("walk_route " + route_.name + " ended early: " + aborted_);
}

/* Measure deltas each poll: stuck events, bounds tiles, map changes, per-leg counters. */
void RouteWalker::sample(Ctx &ctx) {
    const wk::Measure &m = wk::measure(ctx);
    const wk::Measure &p = have_last_ ? last_ : base_;
    const int leg = int(std::min(leg_, legs_.empty() ? size_t(0) : legs_.size() - 1));
    const int32_t tile = ctx.host_state.player_tile;
    for (uint64_t k = p.stuck; k < m.stuck; ++k)
        stuck_.push_back({leg, m.last_stuck_tile, "deflected"});
    for (uint64_t k = p.stuck_after_release; k < m.stuck_after_release; ++k)
        stuck_.push_back({leg, tile, "after_release"});
    for (size_t k = p.violation_tiles.size(); k < m.violation_tiles.size(); ++k)
        if (bounds_tiles_.size() < kMaxListed)
            bounds_tiles_.push_back(m.violation_tiles[k]);
    if (m.map_changes > p.map_changes && !legs_.empty())
        legs_[size_t(leg)].map_changed = true;
    if (!legs_.empty()) {
        LegResult &lr = legs_[size_t(leg)];
        lr.hexes += m.hexes_entered - p.hexes_entered;
        lr.accepted += m.accepted - p.accepted;
        lr.restarts += m.restarts - p.restarts;
        lr.rejected += m.rejected - p.rejected;
    }
    if (ctx.host_state.map_generation != map_gen_) {
        map_gen_ = ctx.host_state.map_generation;
        ++map_changes_;
        if (!legs_.empty())
            legs_[size_t(leg)].map_changed = true;
    }
    /* nearest exit grid on screen while a stick leg runs */
    if (!legs_.empty() && leg_ < route_.legs.size() &&
        route_.legs[leg_].kind == RouteLeg::Kind::Stick && polls_ % kExitSamplePolls == 0) {
        for (const fgp_object &o : world::candidates(ctx, world::Set::Interactable))
            if (o.kind == FGP_OBJ_EXIT_GRID) {
                LegResult &lr = legs_[size_t(leg)];
                if (lr.min_exit_hexes < 0 || o.hex_distance < lr.min_exit_hexes)
                    lr.min_exit_hexes = o.hex_distance;
            }
    }
    last_ = m;
    have_last_ = true;
}

bool RouteWalker::tick(Ctx &ctx) {
    if (done_)
        return true;
    if (!started_ && !start(ctx)) {
        done_ = true;
        return true;
    }
    ++polls_;
    sample(ctx);
    trace_.sample(ctx);
    const uint64_t now = ctx.now_us;
    /* the walk needs the hex map, no screen and no combat (ap >= 0: the stick then chooses a
     * destination hex) */
    const bool on_map = ctx.host_state.player_tile >= 0 && ctx.host_state.screen_tag == nullptr &&
                        ctx.host_state.ap < 0;
    /* off the hex map (the world map after an exit grid): counted with the map changes */
    const bool hex_map = ctx.host_state.player_tile >= 0;
    if (was_on_map_ && !hex_map) {
        ++left_map_;
        if (!legs_.empty())
            legs_[std::min(leg_, legs_.size() - 1)].map_changed = true;
    }
    was_on_map_ = hex_map;
    if (on_map) {
        lost_since_us_ = 0;
    } else if (!lost_since_us_) {
        lost_since_us_ = now;
    } else if (now - lost_since_us_ >= kLostMapUs) {
        char buf[160];
        std::snprintf(buf, sizeof buf, "the walk lost the map at leg %zu (screen %s, tile %d, %s)",
                      leg_ + 1, ctx.host_state.screen_tag ? ctx.host_state.screen_tag : "none",
                      ctx.host_state.player_tile, ctx.host_state.ap >= 0 ? "combat" : "no combat");
        aborted_ = buf;
        finish(ctx);
        return true;
    }
    while (leg_ < route_.legs.size()) {
        if (!run_leg(ctx, now))
            return false;
        legs_[leg_].ms = double(now - leg_start_us_) / kUsPerMs;
        legs_[leg_].start_us = leg_start_us_;
        legs_[leg_].end_us = now;
        legs_[leg_].end_tile = ctx.host_state.player_tile;
        ++leg_;
        leg_entered_ = false;
    }
    /* the last release still has to come to rest for its overshoot */
    if (device::script::pending(ctx) > 0) {
        why_ = "the last stick input";
        return false;
    }
    finish(ctx);
    return true;
}

/* true when leg_ is done */
bool RouteWalker::run_leg(Ctx &ctx, uint64_t now) {
    const RouteLeg &leg = route_.legs[leg_];
    const bool moving = (ctx.host_state.player_flags & FGP_PF_MOVING) != 0;
    if (!leg_entered_) {
        leg_entered_ = true;
        leg_start_us_ = now;
        settle_polls_ = 0;
        legs_[leg_].start_tile = ctx.host_state.player_tile;
        if (leg.kind == RouteLeg::Kind::Stick) {
            const bool chained = leg_ + 1 < route_.legs.size() &&
                                 route_.legs[leg_ + 1].kind == RouteLeg::Kind::Stick;
            if (ctx.host_state.player_tile < 0 || ctx.host_state.screen_tag)
                legs_[leg_].skipped = true;
            if (!device::script::stick(ctx, 0, leg.x, leg.y,
                                       leg.us + (chained ? kLegOverlapUs : 0))) {
                warnings_.push_back("leg " + std::to_string(leg_ + 1) +
                                    ": the script device refused the stick input");
                return true;
            }
        }
    }
    switch (leg.kind) {
    case RouteLeg::Kind::Stick: {
        const bool chained =
            leg_ + 1 < route_.legs.size() && route_.legs[leg_ + 1].kind == RouteLeg::Kind::Stick;
        if (now - leg_start_us_ < leg.us) {
            why_ = "stick leg " + std::to_string(leg_ + 1);
            return false;
        }
        /* a release must reach the pipeline before the next leg begins */
        if (!chained && device::script::pending(ctx) > 0) {
            why_ = "stick leg " + std::to_string(leg_ + 1) + " release";
            return false;
        }
        return true;
    }
    case RouteLeg::Kind::Settle: {
        const bool idle = wk::phase(ctx) == wk::Phase::Idle && wk::destination(ctx) < 0;
        if (device::script::pending(ctx) == 0 && !moving && idle)
            ++settle_polls_;
        else
            settle_polls_ = 0;
        if (settle_polls_ >= kSettlePolls)
            return true;
        if (now - leg_start_us_ >= leg.us) {
            stuck_.push_back({int(leg_), ctx.host_state.player_tile, "settle_timeout"});
            warnings_.push_back("leg " + std::to_string(leg_ + 1) + ": not at rest after " +
                                std::to_string(leg.us / 1000) + " ms (walk phase " +
                                wk::phase_name(wk::phase(ctx)) + ")");
            return true;
        }
        why_ = "settle (leg " + std::to_string(leg_ + 1) + ")";
        return false;
    }
    case RouteLeg::Kind::Wait:
        if (now - leg_start_us_ < leg.us) {
            why_ = "wait (leg " + std::to_string(leg_ + 1) + ")";
            return false;
        }
        return true;
    }
    return true;
}

/* ---- observer ------------------------------------------------------------------------------ */

namespace {
constexpr size_t kTrail = 8, kRecent = 6; /* bounds event context */
}

void RouteWalker::on_frame(const wk::FrameRecord &f) {
    const int leg = int(std::min(leg_, legs_.empty() ? size_t(0) : legs_.size() - 1));
    /* frame times while moving */
    if (have_prev_frame_ && f.moving && prev_frame_.moving && f.t_us > prev_frame_.t_us) {
        const double ms = double(f.t_us - prev_frame_.t_us) / kUsPerMs;
        frame_ms_.push_back(ms);
        frames_.push_back({ms, f.tile, leg});
    }
    if (!have_prev_frame_ || f.tile != prev_frame_.tile) {
        if (trail_.size() >= kTrail)
            trail_.erase(trail_.begin());
        if (have_prev_frame_ && prev_frame_.tile >= 0)
            trail_.push_back(prev_frame_.tile);
    }
    /* bounds: one event per run of frames outside, with the destination that led there */
    if (!f.in_bounds) {
        if (!in_violation_ && bounds_events_.size() < kMaxListed) {
            BoundsEvent e;
            e.leg = leg;
            e.tile = f.tile;
            e.frames = 0;
            e.dest = have_accepted_ ? last_accepted_.tile : -1;
            e.from = have_accepted_ ? last_accepted_.from_tile : -1;
            e.path_len = have_accepted_ ? last_accepted_.path_len : 0;
            e.why = have_accepted_ ? wk::why_name(last_accepted_.why) : "";
            e.engaged = f.engaged;
            e.moving = f.moving;
            e.trail = trail_;
            e.trail.push_back(f.tile);
            for (const std::string &x : recent_)
                e.recent += (e.recent.empty() ? "" : "; ") + x;
            bounds_events_.push_back(e);
        }
        if (!bounds_events_.empty())
            bounds_events_.back().frames++;
        in_violation_ = true;
    } else {
        in_violation_ = false;
    }
    /* input-to-movement latency */
    const double defl = std::hypot(double(f.stick_x), double(f.stick_y));
    if (f.engaged && defl > 0) {
        const double a = angle_of(f.stick_x, f.stick_y);
        const bool from_rest = !prev_engaged_;
        if (from_rest || angle_diff_deg(a, prev_angle_) > kHeadingChangeDeg) {
            if (lat_open_)
                ++lat_unmatched_; /* superseded before any matching motion */
            lat_open_ = true;
            lat_turn_open_ = !from_rest;
            lat_t0_ = f.t_us;
            lat_dx_ = f.stick_x / defl;
            lat_dy_ = f.stick_y / defl;
            prev_angle_ = a;
        }
    } else if (lat_open_) {
        lat_open_ = false; /* released before moving that way: not a latency sample */
        ++lat_unmatched_;
    }
    if (lat_open_ && have_prev_frame_ && f.anchor_valid && prev_frame_.anchor_valid &&
        f.anchor_tile == prev_frame_.anchor_tile && f.t_us > lat_t0_) {
        const double dx = f.wx - prev_frame_.wx, dy = f.wy - prev_frame_.wy;
        const double len = std::hypot(dx, dy);
        if (len > 0) {
            const double c = (dx * lat_dx_ + dy * lat_dy_) / len;
            if (std::acos(std::max(-1.0, std::min(1.0, c))) * 180.0 / kPi <= kMotionMatchDeg) {
                const double ms = double(f.t_us - lat_t0_) / kUsPerMs;
                (lat_turn_open_ ? lat_turn_ : lat_rest_).push_back(ms);
                lat_open_ = false;
            }
        }
    }
    if (lat_open_ && f.t_us - lat_t0_ > kLatencyGiveUpUs) {
        lat_open_ = false;
        ++lat_unmatched_;
    }
    prev_engaged_ = f.engaged && defl > 0;
    prev_frame_ = f;
    have_prev_frame_ = true;
}

void RouteWalker::note_recent(std::string s) {
    if (recent_.size() >= kRecent)
        recent_.erase(recent_.begin());
    recent_.push_back(std::move(s));
}

void RouteWalker::on_issue(const wk::IssueRecord &r) {
    if (r.result != wk::Result::Pending) {
        char b[160];
        std::snprintf(b, sizeof b, "%s %s %d->%d len %d", wk::why_name(r.why),
                      r.result == wk::Result::Accepted ? "accepted" : "not accepted",
                      int(r.from_tile), int(r.tile), int(r.path_len));
        note_recent(b);
    }
    if (r.result == wk::Result::Accepted) {
        last_accepted_ = r;
        have_accepted_ = true;
    }
}

void RouteWalker::on_stop(const wk::StopRecord &r) {
    if (!r.settled) {
        char b[96];
        std::snprintf(b, sizeof b, "stop on %d%s", int(r.tile), r.performed ? "" : " (pending)");
        note_recent(b);
        if (stop_running_.size() < 4096)
            stop_running_.push_back({r.seq, prev_frame_.running});
        return;
    }
    if (r.cause != wk::StopCause::Release || r.overshoot < 0)
        return;
    bool running = false;
    for (const auto &p : stop_running_)
        if (p.first == r.seq)
            running = p.second;
    (running ? over_run_ : over_walk_).push_back(r.overshoot);
}

/* ---- report --------------------------------------------------------------------------------- */

char *RouteWalker::report_json(Ctx &ctx) const {
    const wk::Measure &b = base_;
    const wk::Measure &m = have_last_ ? last_ : base_;
    cJSON *j = cJSON_CreateObject();
    cJSON_AddStringToObject(j, "format", "fgp-route-report");
    cJSON_AddNumberToObject(j, "version", 1);
    cJSON_AddStringToObject(j, "route", route_.name.c_str());
    cJSON_AddStringToObject(j, "profile", ctx.profile.c_str());
    cJSON_AddStringToObject(j, "map", route_.map.c_str());
    cJSON_AddStringToObject(j, "save", route_.save.c_str());
    if (preset_.empty())
        cJSON_AddNullToObject(j, "preset");
    else
        cJSON_AddStringToObject(j, "preset", preset_.c_str());
    cJSON *tj = cJSON_AddObjectToObject(j, "tunables");
    for (const auto &t : tunables_)
        cJSON_AddNumberToObject(tj, t.first.c_str(), t.second);
    cJSON_AddBoolToObject(j, "completed", aborted_.empty() && leg_ >= route_.legs.size());
    if (aborted_.empty())
        cJSON_AddNullToObject(j, "aborted");
    else
        cJSON_AddStringToObject(j, "aborted", aborted_.c_str());
    cJSON_AddNumberToObject(j, "legs_total", double(route_.legs.size()));
    cJSON_AddNumberToObject(j, "legs_run", double(std::min(leg_, route_.legs.size())));
    cJSON_AddNumberToObject(j, "start_tile", route_.start_tile);
    cJSON_AddNumberToObject(j, "actual_start_tile", actual_start_tile_);
    cJSON_AddNumberToObject(
        j, "duration_ms",
        std::round(double((route_end_us_ ? route_end_us_ : ctx.now_us) - route_start_us_) /
                   kUsPerMs));

    /* defects */
    cJSON *dj = cJSON_AddObjectToObject(j, "defects");
    cJSON_AddNumberToObject(dj, "bounds_violations",
                            double(m.bounds_violations - b.bounds_violations));
    cJSON *bt = cJSON_AddArrayToObject(dj, "bounds_tiles");
    for (int32_t t : bounds_tiles_)
        cJSON_AddItemToArray(bt, cJSON_CreateNumber(t));
    cJSON *be = cJSON_AddArrayToObject(dj, "bounds_events");
    for (const BoundsEvent &e : bounds_events_) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "leg", e.leg + 1);
        cJSON_AddNumberToObject(o, "tile", e.tile);
        cJSON_AddNumberToObject(o, "frames", double(e.frames));
        cJSON_AddNumberToObject(o, "destination", e.dest);
        cJSON_AddNumberToObject(o, "from", e.from);
        cJSON_AddNumberToObject(o, "path_len", e.path_len);
        cJSON_AddStringToObject(o, "why", e.why.c_str());
        cJSON_AddBoolToObject(o, "engaged", e.engaged);
        cJSON_AddBoolToObject(o, "moving", e.moving);
        cJSON *tr = cJSON_AddArrayToObject(o, "trail");
        for (int32_t t : e.trail)
            cJSON_AddItemToArray(tr, cJSON_CreateNumber(t));
        cJSON_AddStringToObject(o, "recent", e.recent.c_str());
        cJSON_AddItemToArray(be, o);
    }
    uint64_t n_defl = 0, n_after = 0, n_settle = 0;
    for (const StuckEvent &e : stuck_)
        (e.kind == "deflected" ? n_defl : e.kind == "after_release" ? n_after : n_settle)++;
    cJSON_AddNumberToObject(dj, "stuck", double(stuck_.size()));
    cJSON_AddNumberToObject(dj, "stuck_deflected", double(n_defl));
    cJSON_AddNumberToObject(dj, "stuck_after_release", double(n_after));
    cJSON_AddNumberToObject(dj, "settle_timeouts", double(n_settle));
    cJSON *se = cJSON_AddArrayToObject(dj, "stuck_events");
    for (size_t i = 0; i < stuck_.size() && i < kMaxListed; ++i) {
        cJSON *e = cJSON_CreateObject();
        cJSON_AddNumberToObject(e, "leg", stuck_[i].leg + 1);
        cJSON_AddNumberToObject(e, "tile", stuck_[i].tile);
        cJSON_AddStringToObject(e, "kind", stuck_[i].kind.c_str());
        cJSON_AddItemToArray(se, e);
    }

    /* path requests */
    cJSON *pj = cJSON_AddObjectToObject(j, "path_requests");
    const double attempts = double(m.attempts - b.attempts);
    const double accepted = double(m.accepted - b.accepted);
    const double refused = double(m.refused - b.refused);
    const double rejected = double(m.rejected - b.rejected);
    cJSON_AddNumberToObject(pj, "attempts", attempts);
    cJSON_AddNumberToObject(pj, "accepted", accepted);
    cJSON_AddNumberToObject(pj, "refused", refused);
    cJSON_AddNumberToObject(pj, "rejected", rejected);
    cJSON_AddNumberToObject(pj, "same_skipped", double(m.same_skipped - b.same_skipped));
    cJSON_AddNumberToObject(pj, "dropped", double(m.dropped - b.dropped));
    const double decided = accepted + refused + rejected;
    cJSON_AddNumberToObject(pj, "accepted_share",
                            decided > 0 ? std::round(accepted / decided * 1000) / 1000 : 0);
    cJSON_AddNumberToObject(pj, "slides", double(m.slides - b.slides));
    cJSON_AddNumberToObject(pj, "shortened", double(m.shortened - b.shortened));
    cJSON *wj = cJSON_AddObjectToObject(pj, "why");
    for (int i = 0; i < wk::kWhyCount; ++i)
        cJSON_AddNumberToObject(wj, wk::why_name(wk::Why(i)), double(m.why[i] - b.why[i]));
    cJSON *rj = cJSON_AddObjectToObject(pj, "rejections");
    const wk::Rejections &mr = m.rejections, &br = b.rejections;
    cJSON_AddNumberToObject(rj, "off_grid", mr.off_grid - br.off_grid);
    cJSON_AddNumberToObject(rj, "blocked", mr.blocked - br.blocked);
    cJSON_AddNumberToObject(rj, "bounds", mr.bounds - br.bounds);
    cJSON_AddNumberToObject(rj, "path_bounds", mr.path_bounds - br.path_bounds);
    cJSON_AddNumberToObject(rj, "unreachable", mr.unreachable - br.unreachable);
    cJSON_AddNumberToObject(rj, "detour", mr.detour - br.detour);
    cJSON_AddNumberToObject(rj, "query_budget", mr.query_budget - br.query_budget);

    /* overshoot */
    cJSON *oj = cJSON_AddObjectToObject(j, "overshoot_hexes");
    std::vector<double> all = over_walk_;
    all.insert(all.end(), over_run_.begin(), over_run_.end());
    add_dist(oj, "all", all);
    add_dist(oj, "walk", over_walk_);
    add_dist(oj, "run", over_run_);

    /* latency */
    cJSON *lj = cJSON_AddObjectToObject(j, "latency_ms");
    add_dist(lj, "from_rest", lat_rest_);
    add_dist(lj, "turn", lat_turn_);
    cJSON_AddNumberToObject(lj, "unmatched", double(lat_unmatched_));
    std::vector<double> acc;
    for (size_t i = b.latency_ms.size(); i < m.latency_ms.size(); ++i)
        acc.push_back(m.latency_ms[i]);
    add_dist(lj, "accept_to_motion", acc);

    /* restarts on steady legs */
    uint64_t hexes = 0, restarts = 0, steady = 0;
    for (size_t i = 0; i < legs_.size(); ++i)
        if (route_.legs[i].kind == RouteLeg::Kind::Stick &&
            route_.legs[i].us >= kSteadyLegMs * 1000 && !legs_[i].skipped) {
            ++steady;
            hexes += legs_[i].hexes;
            restarts += legs_[i].restarts;
        }
    cJSON *sj = cJSON_AddObjectToObject(j, "restarts");
    cJSON_AddNumberToObject(sj, "steady_legs", double(steady));
    cJSON_AddNumberToObject(sj, "hexes", double(hexes));
    cJSON_AddNumberToObject(sj, "restarts", double(restarts));
    cJSON_AddNumberToObject(
        sj, "per_20_hexes",
        hexes ? std::round(double(restarts) * kRestartHexes / double(hexes) * 100) / 100 : 0);
    cJSON_AddNumberToObject(sj, "all_hexes", double(m.hexes_entered - b.hexes_entered));
    cJSON_AddNumberToObject(sj, "all_restarts", double(m.restarts - b.restarts));

    /* the motion and camera trace (T1.1) */
    cJSON_AddItemToObject(j, "motion", motion_json(tstats_));
    cJSON_AddItemToObject(j, "camera", camera_json(tstats_));

    /* hitches */
    const Dist fd = dist(frame_ms_);
    cJSON *hj = cJSON_AddObjectToObject(j, "hitches");
    cJSON_AddNumberToObject(hj, "frames", double(fd.n));
    cJSON_AddNumberToObject(hj, "median_ms", std::round(fd.median * 10) / 10);
    std::vector<Hitch> hs;
    for (const Hitch &h : frames_)
        if (fd.n && h.ms > kHitchFactor * fd.median)
            hs.push_back(h);
    cJSON_AddNumberToObject(hj, "count", double(hs.size()));
    cJSON_AddNumberToObject(hj, "worst_ms", std::round(fd.max * 10) / 10);
    std::sort(hs.begin(), hs.end(), [](const Hitch &a, const Hitch &c) { return a.ms > c.ms; });
    cJSON *hw = cJSON_AddArrayToObject(hj, "worst");
    for (size_t i = 0; i < hs.size() && i < 10; ++i) {
        cJSON *e = cJSON_CreateObject();
        cJSON_AddNumberToObject(e, "ms", std::round(hs[i].ms * 10) / 10);
        cJSON_AddNumberToObject(e, "tile", hs[i].tile);
        cJSON_AddNumberToObject(e, "leg", hs[i].leg + 1);
        cJSON_AddItemToArray(hw, e);
    }

    /* exits */
    int near = 0;
    int32_t min_exit = -1;
    for (const LegResult &l : legs_) {
        if (l.min_exit_hexes >= 0 && l.min_exit_hexes <= kExitNearHexes)
            ++near;
        if (l.min_exit_hexes >= 0 && (min_exit < 0 || l.min_exit_hexes < min_exit))
            min_exit = l.min_exit_hexes;
    }
    cJSON *ej = cJSON_AddObjectToObject(j, "exits");
    cJSON_AddNumberToObject(ej, "map_changes", double(map_changes_));
    cJSON_AddNumberToObject(ej, "walk_map_changes", double(m.map_changes - b.map_changes));
    cJSON_AddNumberToObject(ej, "left_map", double(left_map_));
    cJSON_AddNumberToObject(ej, "legs_within_2_hexes", near);
    cJSON_AddNumberToObject(ej, "nearest_exit_hexes", min_exit);

    /* legs */
    cJSON *la = cJSON_AddArrayToObject(j, "legs");
    for (size_t i = 0; i < legs_.size() && i < leg_; ++i) {
        const RouteLeg &rl = route_.legs[i];
        const LegResult &l = legs_[i];
        cJSON *e = cJSON_CreateObject();
        cJSON_AddNumberToObject(e, "leg", double(i + 1));
        cJSON_AddStringToObject(e, "kind",
                                rl.kind == RouteLeg::Kind::Stick    ? "stick"
                                : rl.kind == RouteLeg::Kind::Settle ? "settle"
                                                                    : "wait");
        if (!rl.label.empty())
            cJSON_AddStringToObject(e, "label", rl.label.c_str());
        if (rl.kind == RouteLeg::Kind::Stick) {
            cJSON *s = cJSON_AddArrayToObject(e, "stick");
            cJSON_AddItemToArray(s, cJSON_CreateNumber(rl.x));
            cJSON_AddItemToArray(s, cJSON_CreateNumber(rl.y));
        }
        cJSON_AddNumberToObject(e, "ms", std::round(l.ms));
        cJSON_AddNumberToObject(e, "start_tile", l.start_tile);
        cJSON_AddNumberToObject(e, "end_tile", l.end_tile);
        cJSON_AddNumberToObject(e, "hexes", double(l.hexes));
        cJSON_AddNumberToObject(e, "accepted", double(l.accepted));
        cJSON_AddNumberToObject(e, "rejected", double(l.rejected));
        cJSON_AddNumberToObject(e, "restarts", double(l.restarts));
        cJSON_AddNumberToObject(e, "nearest_exit_hexes", l.min_exit_hexes);
        cJSON_AddBoolToObject(e, "map_changed", l.map_changed);
        cJSON_AddBoolToObject(e, "skipped", l.skipped);
        cJSON_AddItemToArray(la, e);
    }
    char *out = cJSON_Print(j);
    cJSON_Delete(j);
    return out;
}

std::string RouteWalker::report_md(Ctx &ctx) const {
    char *js = report_json(ctx);
    cJSON *j = js ? cJSON_Parse(js) : nullptr;
    std::free(js);
    if (!j)
        return std::string();
    auto num = [&](const char *a, const char *b) {
        const cJSON *o = cJSON_GetObjectItem(j, a);
        const cJSON *v = o ? cJSON_GetObjectItem(o, b) : nullptr;
        return cJSON_IsNumber(v) ? v->valuedouble : 0.0;
    };
    std::vector<double> all = over_walk_;
    all.insert(all.end(), over_run_.begin(), over_run_.end());
    const cJSON *rj = cJSON_GetObjectItem(cJSON_GetObjectItem(j, "path_requests"), "rejections");
    std::string rej;
    const cJSON *r;
    cJSON_ArrayForEach(r, rj) {
        if (cJSON_IsNumber(r) && r->valuedouble > 0) {
            char b[64];
            std::snprintf(b, sizeof b, "%s%s %g", rej.empty() ? "" : ", ", r->string,
                          r->valuedouble);
            rej += b;
        }
    }
    std::string s;
    char buf[512];
    std::snprintf(buf, sizeof buf, "# Walk report: %s, preset %s\n\n", route_.name.c_str(),
                  preset_.empty() ? "(none)" : preset_.c_str());
    s += buf;
    std::snprintf(buf, sizeof buf,
                  "Map `%s`, save `%s`, profile %s. Measurements only (UX §1.3 step 1); no pass "
                  "mark on the data rows.\n\n",
                  route_.map.c_str(), route_.save.c_str(), ctx.profile.c_str());
    s += buf;
    s += "| Property | Value |\n|---|---|\n";
    std::snprintf(buf, sizeof buf, "| Route completed | %s (%zu of %zu legs)%s |\n",
                  aborted_.empty() && leg_ >= route_.legs.size() ? "yes" : "no",
                  std::min(leg_, route_.legs.size()), route_.legs.size(),
                  aborted_.empty() ? "" : (", " + aborted_).c_str());
    s += buf;
    std::snprintf(buf, sizeof buf, "| Bounds violations (frames) | %g |\n",
                  num("defects", "bounds_violations"));
    s += buf;
    std::snprintf(buf, sizeof buf,
                  "| Stuck events | %g (deflected %g, after release %g, settle timeouts %g) |\n",
                  num("defects", "stuck"), num("defects", "stuck_deflected"),
                  num("defects", "stuck_after_release"), num("defects", "settle_timeouts"));
    s += buf;
    std::snprintf(buf, sizeof buf,
                  "| Path requests | %g attempts, %g accepted (%.1f%% of decided), %g refused, %g "
                  "rejected; candidate points turned down: %s |\n",
                  num("path_requests", "attempts"), num("path_requests", "accepted"),
                  num("path_requests", "accepted_share") * 100, num("path_requests", "refused"),
                  num("path_requests", "rejected"), rej.empty() ? "none" : rej.c_str());
    s += buf;
    s += "| Release overshoot, hexes (min / median / max) | all " + fmt_dist(all) + "; walk " +
         fmt_dist(over_walk_) + "; run " + fmt_dist(over_run_) + " |\n";
    s += "| Input-to-movement latency, ms (min / median / max) | from rest " + fmt_dist(lat_rest_) +
         "; turn " + fmt_dist(lat_turn_) + " |\n";
    std::snprintf(buf, sizeof buf,
                  "| Animation restarts per 20 hexes (steady legs) | %g (%g restarts in %g hexes) "
                  "|\n",
                  num("restarts", "per_20_hexes"), num("restarts", "restarts"),
                  num("restarts", "hexes"));
    s += buf;
    {
        const TraceStats::Motion &tm = tstats_.motion;
        if (tm.available)
            std::snprintf(buf, sizeof buf,
                          "| Pose drops per 20 hexes (steady legs) | %g (%llu in %llu hexes, %llu "
                          "after a re-issue: %g per 20 hexes; all legs %llu events, %llu frames; "
                          "reissue %llu, path end %llu, other %llu; shown samples %llu of %llu) "
                          "|\n",
                          tm.pose_drops.per_20_hexes,
                          static_cast<unsigned long long>(tm.pose_drops.steady_events),
                          static_cast<unsigned long long>(tm.pose_drops.steady_hexes),
                          static_cast<unsigned long long>(tm.pose_drops.steady_reissue),
                          tm.pose_drops.reissue_per_20_hexes,
                          static_cast<unsigned long long>(tm.pose_drops.events),
                          static_cast<unsigned long long>(tm.pose_drops.frames),
                          static_cast<unsigned long long>(tm.pose_drops.reissue),
                          static_cast<unsigned long long>(tm.pose_drops.path_end),
                          static_cast<unsigned long long>(tm.pose_drops.other),
                          static_cast<unsigned long long>(tm.shown_samples),
                          static_cast<unsigned long long>(tm.shown_samples + tm.unshown_samples));
        else
            std::snprintf(buf, sizeof buf,
                          "| Pose drops per 20 hexes (steady legs) | n/a (the host does not answer "
                          "player.pose) |\n");
        s += buf;
        const TraceStats::Camera &tc = tstats_.camera;
        std::snprintf(buf, sizeof buf,
                      "| Camera steps per frame 0/1/2/3+ | %llu / %llu / %llu / %llu (multi-step "
                      "%llu, centres %llu, foreign %llu) |\n",
                      static_cast<unsigned long long>(tc.step_histogram[0]),
                      static_cast<unsigned long long>(tc.step_histogram[1]),
                      static_cast<unsigned long long>(tc.step_histogram[2]),
                      static_cast<unsigned long long>(tc.step_histogram[3]),
                      static_cast<unsigned long long>(tc.multi_step),
                      static_cast<unsigned long long>(tc.centers),
                      static_cast<unsigned long long>(tc.foreign));
        s += buf;
    }
    std::snprintf(buf, sizeof buf, "| Frame hitches (> 2x median %.1f ms) | %g, worst %.1f ms |\n",
                  num("hitches", "median_ms"), num("hitches", "count"), num("hitches", "worst_ms"));
    s += buf;
    std::snprintf(buf, sizeof buf,
                  "| Map changes | %g, left the hex map %g (legs within 2 hexes of an exit grid: "
                  "%g; nearest %g) |\n",
                  num("exits", "map_changes"), num("exits", "left_map"),
                  num("exits", "legs_within_2_hexes"), num("exits", "nearest_exit_hexes"));
    s += buf;
    s += "\nActive walk values:";
    for (const auto &t : tunables_) {
        std::snprintf(buf, sizeof buf, " `%s` %g", t.first.c_str(), t.second);
        s += buf;
    }
    s += ".\n";
    cJSON_Delete(j);
    return s;
}

std::string RouteWalker::summary_line() const {
    char buf[256];
    std::vector<double> all = over_walk_;
    all.insert(all.end(), over_run_.begin(), over_run_.end());
    const uint64_t bounds = have_last_ ? last_.bounds_violations - base_.bounds_violations : 0;
    std::snprintf(buf, sizeof buf,
                  "walk_route %s: %s, legs %zu/%zu, bounds %llu, stuck %zu, map changes %llu, "
                  "overshoot trials %zu",
                  route_.name.c_str(), aborted_.empty() ? "completed" : "ABORTED",
                  std::min(leg_, route_.legs.size()), route_.legs.size(),
                  static_cast<unsigned long long>(bounds), stuck_.size(),
                  static_cast<unsigned long long>(map_changes_), all.size());
    return buf;
}

} // namespace harness
} // namespace fgp
