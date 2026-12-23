/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "fake_host/hex_world.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <string>

namespace fgp_test {

namespace {

/* axial steps E, NE, NW, W, SW, SE (screen +32,0 / +16,-12 / -16,-12 / -32,0 / -16,+12 / +16,+12)
 */
const int32_t kDq[6] = {1, 1, 0, -1, -1, 0};
const int32_t kDr[6] = {0, -1, -1, 0, 1, 1};

/* handles of the exit-grid objects: this plus the tile */
constexpr fgp_handle kExitHandleBase = 0x10000;

HexWorld *world(void *u) {
    return static_cast<HexWorld *>(static_cast<FakeHost *>(u));
}

} // namespace

HexWorld::HexWorld(int32_t cols, int32_t rows) : cols_(cols), rows_(rows) {
    state.player_tile = 0;
    state.map_generation = 1;
    state.screen_w = 1280;
    state.screen_h = 720;
}

void HexWorld::centre(int32_t t, int32_t *x, int32_t *y) const {
    const int32_t q = q_of(t), r = r_of(t);
    *x = origin_x + 32 * q + 16 * r - cam_x;
    *y = origin_y + 12 * r - cam_y;
}

int32_t HexWorld::neighbour(int32_t t, int dir) const {
    const int32_t q = q_of(t) + kDq[dir], r = r_of(t) + kDr[dir];
    return on_map(q, r) ? tile(q, r) : -1;
}

int32_t HexWorld::distance(int32_t a, int32_t b) const {
    const int32_t dq = q_of(b) - q_of(a), dr = r_of(b) - r_of(a);
    return (std::abs(dq) + std::abs(dr) + std::abs(dq + dr)) / 2;
}

void HexWorld::set_wall(int32_t t, bool wall) {
    if (wall)
        walls_.insert(t);
    else
        walls_.erase(t);
}

void HexWorld::set_bounds(int32_t q0, int32_t r0, int32_t q1, int32_t r1) {
    bq0_ = q0;
    br0_ = r0;
    bq1_ = q1;
    br1_ = r1;
}

bool HexWorld::in_bounds(int32_t t) const {
    if (blockers_.count(t))
        return false;
    if (bq0_ < 0)
        return true;
    const int32_t q = q_of(t), r = r_of(t);
    return q >= bq0_ && q <= bq1_ && r >= br0_ && r <= br1_;
}

void HexWorld::place(int32_t t) {
    player = t;
    moving = running = false;
    path.clear();
    progress = 0;
    stop_after = SIZE_MAX;
}

std::vector<int32_t> HexWorld::find_path(int32_t from, int32_t to, bool require_empty_dest) const {
    std::vector<int32_t> out;
    if (from == to || to < 0 || to >= cols_ * rows_)
        return out;
    if (require_empty_dest && is_wall(to))
        return out;
    std::map<int32_t, int32_t> prev;
    std::deque<int32_t> open;
    open.push_back(from);
    prev[from] = -1;
    while (!open.empty()) {
        const int32_t t = open.front();
        open.pop_front();
        if (t == to)
            break;
        for (int d = 0; d < 6; ++d) {
            const int32_t n = neighbour(t, d);
            if (n < 0 || prev.count(n) || (is_wall(n) && n != to))
                continue;
            prev[n] = t;
            open.push_back(n);
        }
    }
    if (!prev.count(to))
        return out;
    for (int32_t t = to; t != from; t = prev[t])
        out.push_back(t);
    std::reverse(out.begin(), out.end());
    return out;
}

void HexWorld::sprite(int32_t *x, int32_t *y) const {
    centre(player, x, y);
    if (moving && !path.empty()) {
        int32_t nx, ny;
        centre(path[0], &nx, &ny);
        *x = int32_t(std::lround(*x + (nx - *x) * progress));
        *y = int32_t(std::lround(*y + (ny - *y) * progress));
    }
}

void HexWorld::set_exit(int32_t t) {
    if (!exits_.insert(t).second)
        return;
    FakeObject o;
    o.obj.handle = kExitHandleBase + fgp_handle(t);
    o.obj.kind = FGP_OBJ_EXIT_GRID;
    o.obj.tile = t;
    std::snprintf(o.obj.name, sizeof o.obj.name, "Exit Grid");
    objects.push_back(o);
}

void HexWorld::advance(double ms) {
    if (!moving)
        return;
    frame = (frame + 1) % 8;
    progress += (running ? run_hps : walk_hps) * ms / 1000.0;
    while (moving && progress >= 1.0) {
        if (is_wall(path.front())) { /* a critter stepped into the next hex */
            progress = 0;
            std::vector<int32_t> again;
            if (!keep_path)
                again = find_path(player, target, true);
            if (again.empty()) {
                moving = running = false;
                path.clear();
                stop_after = SIZE_MAX;
                break;
            }
            path = again;
            stop_after = SIZE_MAX; /* the re-path undoes a stop */
            continue;
        }
        progress -= 1.0;
        player = path.front();
        path.erase(path.begin());
        entered.push_back(player);
        if (is_exit(player)) { /* the engine leaves the map on an exit-grid tile */
            exits_taken.push_back(player);
            moving = running = false;
            path.clear();
            progress = 0;
            stop_after = SIZE_MAX;
            if (exit_to_worldmap) {
                state.player_tile = -1;
            } else {
                player = exit_arrival;
                state.map_generation++;
            }
            break;
        }
        if (stop_after != SIZE_MAX && stop_after > 0)
            --stop_after;
        if (path.empty() || stop_after == 0) {
            moving = running = false;
            path.clear();
            progress = 0;
            stop_after = SIZE_MAX;
        }
    }
}

/* FakeHost's query_int (the int_queries maps), behind HexWorld's own names */
static int (*g_base_query_int)(void *, const char *, int32_t, int32_t *) = nullptr;

fgp_host HexWorld::host() {
    fgp_host h = FakeHost::host();
    g_base_query_int = h.query_int;
    h.get_state = [](void *u, fgp_host_state *out) {
        HexWorld *w = world(u);
        w->get_state_calls++;
        w->presented++;
        w->stand_now = w->stand_pending > 0;
        if (w->stand_pending > 0)
            w->stand_pending--;
        const uint32_t sz = out->struct_size;
        *out = w->state;
        out->struct_size = sz;
        out->screen_tag = w->screen_tag.empty() ? nullptr : w->screen_tag.c_str();
        if (out->player_tile >= 0) {
            out->player_tile = w->player;
            w->sprite(&out->player_x, &out->player_y);
            uint32_t f = 0;
            if (w->moving)
                f |= FGP_PF_MOVING;
            if (w->moving && w->running)
                f |= FGP_PF_RUNNING;
            if (w->sneaking)
                f |= FGP_PF_SNEAKING;
            if (w->can_run)
                f |= FGP_PF_CAN_RUN;
            out->player_flags = f;
        }
    };
    h.query_int = [](void *u, const char *name, int32_t arg, int32_t *out) -> int {
        HexWorld *w = world(u);
        const std::string n = name ? name : "";
        if (w->pose_queries && w->state.player_tile >= 0) {
            const bool stand = w->stand_now || !w->moving;
            if (n == "player.pose") {
                *out = stand ? 0 : w->running ? 2 : 1;
                return 1;
            }
            if (n == "player.anim") {
                *out = stand ? 0 : w->running ? 19 : 1;
                return 1;
            }
            if (n == "player.frame") {
                *out = stand ? 0 : w->frame;
                return 1;
            }
        }
        if (w->pose_queries && n == "frames.presented") {
            *out = w->presented;
            return 1;
        }
        if (out && w->seamless_supported && n == "move.seamless") {
            *out = 1;
            return 1;
        }
        if (out && w->pref_running >= 0 && n == "prefs.running") {
            *out = w->pref_running;
            return 1;
        }
        return g_base_query_int ? g_base_query_int(u, name, arg, out) : 0;
    };
    h.query_tile = [](void *u, int32_t t, fgp_tile_info *out) -> int {
        HexWorld *w = world(u);
        std::memset(out, 0, sizeof *out);
        if (t < 0 || t >= w->cols_ * w->rows_)
            return 0;
        out->valid = 1;
        w->centre(t, &out->x, &out->y);
        out->walkable = w->is_wall(t) ? 0 : 1;
        out->in_scroll_bounds = w->in_bounds(t) ? 1 : 0;
        out->occupant = w->is_exit(t) ? kExitHandleBase + fgp_handle(t) : FGP_HANDLE_NONE;
        return 1;
    };
    h.screen_to_tile = [](void *u, int32_t x, int32_t y) -> int32_t {
        HexWorld *w = world(u);
        const double wx = x + w->cam_x - w->origin_x, wy = y + w->cam_y - w->origin_y;
        const double r = wy / 12.0, q = (wx - 16.0 * r) / 32.0;
        /* cube rounding */
        const double cx = q, cz = r, cy = -q - r;
        double rx = std::round(cx), ry = std::round(cy), rz = std::round(cz);
        const double ex = std::fabs(rx - cx), ey = std::fabs(ry - cy), ez = std::fabs(rz - cz);
        if (ex > ey && ex > ez)
            rx = -ry - rz;
        else if (ey > ez)
            ry = -rx - rz;
        else
            rz = -rx - ry;
        const int32_t qi = int32_t(rx), ri = int32_t(rz);
        return w->on_map(qi, ri) ? w->tile(qi, ri) : -1;
    };
    h.query_path = [](void *u, int32_t to, fgp_path *out) -> int {
        HexWorld *w = world(u);
        std::memset(out, 0, sizeof *out);
        out->ap_cost = -1;
        const std::vector<int32_t> p = w->find_path(w->player, to, true);
        if (p.empty())
            return 1;
        out->reachable = 1;
        out->length = int32_t(p.size());
        out->tile_count = int32_t(std::min<size_t>(p.size(), FGP_PATH_MAX_TILES));
        for (int32_t i = 0; i < out->tile_count; ++i)
            out->tiles[i] = p[size_t(i)];
        if (w->combat_ap)
            out->ap_cost = out->length * w->ap_per_hex;
        return 1;
    };
    h.perform = [](void *u, const fgp_command *cmd) -> int {
        HexWorld *w = world(u);
        int result = w->perform_result;
        if (cmd->type == FGP_CMD_MOVE_TO_TILE) {
            if (w->move_result_override >= 0) {
                result = w->move_result_override;
            } else {
                std::vector<int32_t> p = w->find_path(w->player, cmd->arg, false);
                if (!p.empty() && w->is_wall(p.back()))
                    p.pop_back(); /* a blocked destination: walk to the hex before it */
                if (p.empty()) {
                    result = 0;
                } else {
                    if (w->combat_ap)
                        w->state.ap -= int32_t(p.size()) * w->ap_per_hex;
                    const bool seamless = w->seamless_supported && w->moving &&
                                          (cmd->arg2 & int32_t(FGP_MOVE_SEAMLESS)) != 0;
                    /* a seamless replace heading for the hex the sprite is already walking
                     * into keeps the way covered (the engine keeps the sub-hex offset) */
                    const bool keep_progress = seamless && !w->path.empty() && w->path[0] == p[0];
                    if (w->moving) {
                        w->replaced++;
                        if (seamless)
                            w->seamless_replaced++;
                        else if (w->stand_on_replace)
                            w->stand_pending = 1;
                    }
                    if (!seamless)
                        w->frame = 0;
                    w->moves.push_back({w->player, p});
                    w->path = p;
                    w->target = cmd->arg;
                    w->moving = true;
                    w->running = (cmd->arg2 & int32_t(FGP_MOVE_RUN)) != 0;
                    if (!keep_progress)
                        w->progress = 0;
                    w->stop_after = SIZE_MAX;
                    result = 1;
                }
            }
        } else if (cmd->type == FGP_CMD_STOP_MOVE) {
            if (w->moving)
                w->stop_after = 1;
            result = 1;
        }
        w->performs.push_back({*cmd, result});
        w->perform_ms.push_back(w->now_ms);
        return result;
    };
    return h;
}

} // namespace fgp_test
