/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Geometric focus and the fallback ladder. See fallback.h. */

#include "focus/fallback.h"
#include "overlay/hud.h"

#include "overlay/drawlist.h"
#include "pointer/driver.h"
#include "tuning/tunables.h"

#include "cJSON.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace fgp {
namespace focus {

namespace {

constexpr int32_t kHalf = 2;       /* centre of a rect: halve its size */
constexpr int kDigits = 9;         /* X steps through the digit keys 1..9 */
constexpr double kPercent = 100.0; /* fallback.catch_all_pct is a percentage */
constexpr uint32_t kFnvBasis = 2166136261u;
constexpr uint32_t kFnvPrime = 16777619u;
constexpr uint32_t kByteMask = 0xFFu;
constexpr int kByteBits = 8;
constexpr int kCodeBytes = 4;
const char *const kToastText = "This screen is not mapped for gamepad yet";

void emit_json(Ctx &ctx, cJSON *o) {
    char *s = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    if (s) {
        emit_event(ctx, s);
        cJSON_free(s);
    }
}

uint32_t fnv(uint32_t h, int32_t v) {
    uint32_t u = static_cast<uint32_t>(v);
    for (int i = 0; i < kCodeBytes; ++i) {
        h ^= (u >> (i * kByteBits)) & kByteMask;
        h *= kFnvPrime;
    }
    return h;
}

} // namespace

GeoTuning geo_tuning(Ctx &ctx) {
    GeoTuning t;
    t.across_weight = tunables::get(ctx, "nav.geo_across_weight", t.across_weight);
    t.min_along = static_cast<int32_t>(std::lround(tunables::get(ctx, "nav.geo_min_along_px", 0)));
    return t;
}

void rect_center(const fgp_rect &r, int32_t *x, int32_t *y) {
    *x = r.x + r.w / kHalf;
    *y = r.y + r.h / kHalf;
}

bool rect_contains(const fgp_rect &r, int32_t x, int32_t y) {
    return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
}

int pick_direction(const fgp_rect &from, const std::vector<fgp_rect> &cands, Dir d,
                   const GeoTuning &t, int skip) {
    int32_t fx, fy;
    rect_center(from, &fx, &fy);
    int best = -1, near = -1;
    double best_score = 0, near_dist = 0;
    for (size_t i = 0; i < cands.size(); ++i) {
        if (static_cast<int>(i) == skip)
            continue;
        int32_t cx, cy;
        rect_center(cands[i], &cx, &cy);
        const double dx = cx - fx, dy = cy - fy;
        double along = 0, across = 0;
        switch (d) {
        case Dir::Up:
            along = -dy, across = std::fabs(dx);
            break;
        case Dir::Down:
            along = dy, across = std::fabs(dx);
            break;
        case Dir::Left:
            along = -dx, across = std::fabs(dy);
            break;
        case Dir::Right:
            along = dx, across = std::fabs(dy);
            break;
        default:
            return -1;
        }
        if (along <= 0)
            continue;
        if (along > t.min_along) {
            double score = along + t.across_weight * across;
            if (best < 0 || score < best_score)
                best = static_cast<int>(i), best_score = score;
        }
        double dist = dx * dx + dy * dy;
        if (near < 0 || dist < near_dist)
            near = static_cast<int>(i), near_dist = dist;
    }
    return best >= 0 ? best : near;
}

/* ---- Ladder ----------------------------------------------------------------------------- */

void Ladder::update(Ctx &ctx, const UiState &ui) {
    const double catch_all =
        tunables::get(ctx, "fallback.catch_all_pct", kPercent) / kPercent; /* share of window */
    const double area_max = tunables::get(ctx, "fallback.area_max_pct", 0) / kPercent;
    const bool grid_on = tunables::get(ctx, "fallback.cell_grid", 1) != 0;
    const int32_t cell =
        static_cast<int32_t>(std::lround(tunables::get(ctx, "fallback.cell_px", 0)));

    std::vector<Cand> cands;
    std::vector<int32_t> codes;
    const UiWindow *top = nullptr, *grid_win = nullptr;
    bool modal = false;
    size_t end = ui.scope_end();
    for (size_t wi = 0; wi < end; ++wi) {
        const UiWindow &w = ui.windows[wi];
        if (w.hidden())
            continue;
        if (!top)
            top = &w;
        if (w.modal())
            grid_win = &w, modal = true;
        const double warea = double(w.win.rect.w) * double(w.win.rect.h);
        for (const fgp_ui_element &e : w.elements) {
            codes.push_back(e.code_up);
            codes.push_back(e.code_down);
            codes.push_back(e.code_enter);
            if (e.flags & FGP_EL_DISABLED)
                continue;
            if (e.rect.w <= 0 || e.rect.h <= 0)
                continue;
            const double share = warea > 0 ? double(e.rect.w) * double(e.rect.h) / warea : 0;
            const bool area = share > catch_all;
            if (area && share > area_max)
                continue; /* a background catch-all */
            cands.push_back(Cand{w.win.window_id, e.element_id, e.rect, area, e.code_up});
        }
    }
    if (!grid_win)
        grid_win = top;
    std::stable_sort(cands.begin(), cands.end(), [](const Cand &a, const Cand &b) {
        return a.rect.y != b.rect.y ? a.rect.y < b.rect.y : a.rect.x < b.rect.x;
    });
    std::sort(codes.begin(), codes.end());
    uint32_t h = kFnvBasis;
    for (int32_t c : codes)
        h = fnv(h, c);
    char sig[64];
    std::snprintf(sig, sizeof sig, "%dx%d:%08x", top ? top->win.rect.w : 0,
                  top ? top->win.rect.h : 0, static_cast<unsigned>(h));

    const bool fresh = !active_ || signature_ != sig;
    if (fresh && active_)
        leave();
    active_ = true;
    signature_ = sig;
    /* No toast for an empty scope (start-up, transitions): nothing on screen is unmapped. */
    if (fresh && top && toasted_.insert(signature_).second) {
        cJSON *t = cJSON_CreateObject();
        cJSON_AddStringToObject(t, "event", "toast");
        cJSON_AddStringToObject(t, "text", kToastText);
        cJSON_AddStringToObject(t, "signature", signature_.c_str());
        emit_json(ctx, t);
        logf(ctx, FGP_LOG_INFO, "focus fallback: unmapped screen %s", signature_.c_str());
        overlay::hud::toast(ctx, kToastText, false); /* drawn by the HUD (G02); event above */
    }

    /* Keep the focused element by identity across ticks; fall back to its index. */
    int keep = -1;
    if (!fresh && index_ >= 0 && index_ < static_cast<int>(cands_.size())) {
        const Cand &old = cands_[static_cast<size_t>(index_)];
        for (size_t i = 0; i < cands.size(); ++i)
            if (cands[i].window_id == old.window_id && cands[i].element_id == old.element_id)
                keep = static_cast<int>(i);
        if (keep < 0 && !cands.empty())
            keep = std::min(index_, static_cast<int>(cands.size()) - 1);
    }
    cands_.swap(cands);

    if (!cands_.empty()) {
        rung_ = 1;
        if (fresh) {
            auto it = memory_.find(signature_);
            int i = safe_entry(ctx, modal);
            if (i < 0)
                i = it != memory_.end() ? it->second.index : -1;
            if (i < 0 || i >= static_cast<int>(cands_.size())) {
                /* No memory: the largest area (the screen's list), else the first in reading
                 * order. */
                i = 0;
                double best = 0;
                for (size_t k = 0; k < cands_.size(); ++k) {
                    const fgp_rect &r = cands_[k].rect;
                    const double a = double(r.w) * double(r.h);
                    if (cands_[k].area && a > best)
                        best = a, i = static_cast<int>(k);
                }
            }
            focus_index(ctx, i);
        } else {
            index_ = keep;
        }
        return;
    }
    index_ = -1;
    if (grid_on && grid_win && cell > 0) {
        rung_ = 3;
        grid_ = grid_win->win.rect;
        int cols = std::max(1, grid_.w / cell), rows = std::max(1, grid_.h / cell);
        if (fresh || cols != cols_ || rows != rows_) {
            cols_ = cols;
            rows_ = rows;
            auto it = memory_.find(signature_);
            if (it != memory_.end() && it->second.col >= 0 && it->second.col < cols_ &&
                it->second.row >= 0 && it->second.row < rows_)
                focus_cell(ctx, it->second.col, it->second.row);
            else
                focus_cell(ctx, cols_ / kHalf, rows_ / kHalf);
        }
        return;
    }
    rung_ = 2;
}

int Ladder::safe_entry(Ctx &ctx, bool modal) const {
    for (const Cand &c : cands_)
        if (c.area)
            return -1; /* a list screen, not a confirm box */
    const int32_t esc = ctx.host.resolve_key(ctx.host.user, "escape");
    if (esc >= 0)
        for (size_t i = 0; i < cands_.size(); ++i)
            if (cands_[i].code_up == esc)
                return static_cast<int>(i);
    constexpr size_t kConfirmButtons = 2; /* Yes/No, Done/Cancel */
    if (!modal || cands_.size() != kConfirmButtons)
        return -1;
    int32_t x0, y0, x1, y1;
    rect_center(cands_[0].rect, &x0, &y0);
    rect_center(cands_[1].rect, &x1, &y1);
    return x1 > x0 || (x1 == x0 && y1 > y0) ? 1 : 0; /* rightmost, else lower */
}

bool Ladder::on_area() const {
    return active_ && rung_ == 1 && index_ >= 0 && index_ < static_cast<int>(cands_.size()) &&
           cands_[static_cast<size_t>(index_)].area;
}

void Ladder::leave() {
    if (active_ && !signature_.empty()) {
        Memo &m = memory_[signature_];
        if (index_ >= 0)
            m.index = index_;
        if (col_ >= 0)
            m.col = col_, m.row = row_;
    }
    active_ = false;
    rung_ = 0;
    cands_.clear();
    index_ = -1;
    cols_ = rows_ = 0;
    col_ = row_ = -1;
    digit_ = 0;
}

fgp_rect Ladder::cell_rect(int col, int row) const {
    const int32_t x0 = grid_.x + grid_.w * col / cols_, x1 = grid_.x + grid_.w * (col + 1) / cols_;
    const int32_t y0 = grid_.y + grid_.h * row / rows_, y1 = grid_.y + grid_.h * (row + 1) / rows_;
    return fgp_rect{x0, y0, x1 - x0, y1 - y0};
}

bool Ladder::focus_rect(fgp_rect *out) const {
    if (!active_)
        return false;
    if (rung_ == 1 && index_ >= 0 && index_ < static_cast<int>(cands_.size())) {
        *out = cands_[static_cast<size_t>(index_)].rect;
        return true;
    }
    if (rung_ == 3 && col_ >= 0) {
        *out = cell_rect(col_, row_);
        return true;
    }
    return false;
}

void Ladder::focus_index(Ctx &ctx, int i) {
    index_ = i;
    memory_[signature_].index = i;
    int32_t x, y;
    rect_center(cands_[static_cast<size_t>(i)].rect, &x, &y);
    pointer::place(ctx, x, y);
}

void Ladder::focus_cell(Ctx &ctx, int col, int row) {
    col_ = col;
    row_ = row;
    Memo &m = memory_[signature_];
    m.col = col;
    m.row = row;
    int32_t x, y;
    rect_center(cell_rect(col, row), &x, &y);
    pointer::place(ctx, x, y);
}

bool Ladder::key(Ctx &ctx, const char *name) {
    int32_t k = ctx.host.resolve_key(ctx.host.user, name);
    if (k < 0) {
        if (missing_keys_.insert(name).second)
            logf(ctx, FGP_LOG_WARN, "focus fallback: the host does not know key '%s'", name);
        return false;
    }
    ctx.host.inject_key(ctx.host.user, k, 1);
    ctx.host.inject_key(ctx.host.user, k, 0);
    return true;
}

void Ladder::used(Ctx &ctx, const char *action, int rung) {
    ++uses_;
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "event", "nav.fallback_used");
    cJSON_AddNumberToObject(o, "rung", rung);
    cJSON_AddStringToObject(o, "signature", signature_.c_str());
    cJSON_AddStringToObject(o, "action", action);
    emit_json(ctx, o);
}

bool Ladder::on_action(Ctx &ctx, const std::string &a) {
    if (!active_)
        return false;
    struct DirName {
        const char *action, *key;
        Dir dir;
    };
    static const DirName dirs[] = {{"nav.up", "arrow_up", Dir::Up},
                                   {"nav.down", "arrow_down", Dir::Down},
                                   {"nav.left", "arrow_left", Dir::Left},
                                   {"nav.right", "arrow_right", Dir::Right}};
    for (const DirName &dn : dirs) {
        if (a != dn.action)
            continue;
        if (on_area()) {
            /* the area's own keys (a list moves its selection) */
        } else if (rung_ == 1 && index_ >= 0) {
            std::vector<fgp_rect> rects;
            for (const Cand &c : cands_)
                rects.push_back(c.rect);
            int i = pick_direction(cands_[static_cast<size_t>(index_)].rect, rects, dn.dir,
                                   geo_tuning(ctx), index_);
            if (i >= 0) {
                focus_index(ctx, i);
                used(ctx, a.c_str(), 1);
                return true;
            }
        } else if (rung_ == 3 && col_ >= 0) {
            int c = col_, r = row_;
            c += dn.dir == Dir::Right ? 1 : (dn.dir == Dir::Left ? -1 : 0);
            r += dn.dir == Dir::Down ? 1 : (dn.dir == Dir::Up ? -1 : 0);
            if (c >= 0 && c < cols_ && r >= 0 && r < rows_) {
                focus_cell(ctx, c, r);
                used(ctx, a.c_str(), 3);
                return true;
            }
        }
        key(ctx, dn.key);
        used(ctx, a.c_str(), 2);
        return true;
    }
    if (a == "nav.activate") {
        int32_t x, y;
        fgp_rect r;
        if (on_area()) {
            key(ctx, "return");
            used(ctx, a.c_str(), 2);
            return true;
        }
        if ((rung_ == 1 || rung_ == 3) && focus_rect(&r)) {
            rect_center(r, &x, &y);
            pointer::click(ctx, x, y);
        } else {
            key(ctx, "return");
        }
        used(ctx, a.c_str(), rung_);
        return true;
    }
    if (a == "nav.tertiary" || a == "fallback.right_click") {
        fgp_rect r;
        if (!focus_rect(&r))
            return false;
        int32_t x, y;
        rect_center(r, &x, &y);
        pointer::right_click(ctx, x, y);
        used(ctx, a.c_str(), rung_);
        return true;
    }
    if (a == "nav.back") {
        key(ctx, "escape");
        used(ctx, a.c_str(), 2);
        return true;
    }
    if (a == "nav.commit") {
        key(ctx, "return");
        used(ctx, a.c_str(), 2);
        return true;
    }
    if (a == "nav.page_up" || a == "nav.page_down") {
        key(ctx, a == "nav.page_up" ? "page_up" : "page_down");
        used(ctx, a.c_str(), 2);
        return true;
    }
    if (a == "nav.secondary" || a == "fallback.digit") {
        digit_ = digit_ % kDigits + 1;
        char name[2] = {static_cast<char>('0' + digit_), '\0'};
        key(ctx, name);
        used(ctx, a.c_str(), 2);
        return true;
    }
    if (a == "nav.region_prev" || a == "nav.region_next") {
        if (rung_ != 1 || cands_.empty())
            return false;
        const int n = static_cast<int>(cands_.size());
        int i = index_ < 0 ? 0 : (index_ + (a == "nav.region_next" ? 1 : n - 1)) % n;
        focus_index(ctx, i);
        used(ctx, a.c_str(), 1);
        return true;
    }
    return false;
}

bool Ladder::focus_at(Ctx &ctx, int32_t x, int32_t y) {
    if (!active_ || rung_ != 1)
        return false;
    int best = -1; /* the smallest element under the point (a button inside an area wins) */
    double best_a = 0;
    for (size_t i = 0; i < cands_.size(); ++i) {
        const fgp_rect &r = cands_[i].rect;
        const double a = double(r.w) * double(r.h);
        if (rect_contains(r, x, y) && (best < 0 || a < best_a))
            best = static_cast<int>(i), best_a = a;
    }
    if (best < 0)
        return false;
    focus_index(ctx, best);
    return true;
}

void Ladder::dump(cJSON *obj) const {
    cJSON_AddNumberToObject(obj, "rung", rung_);
    cJSON_AddStringToObject(obj, "signature", signature_.c_str());
    cJSON_AddNumberToObject(obj, "elements", static_cast<double>(cands_.size()));
    cJSON_AddNumberToObject(obj, "index", index_);
    cJSON_AddBoolToObject(obj, "area", on_area());
    if (rung_ == 3) {
        cJSON_AddNumberToObject(obj, "col", col_);
        cJSON_AddNumberToObject(obj, "row", row_);
    }
    cJSON_AddNumberToObject(obj, "uses", uses_);
}

} // namespace focus
} // namespace fgp
