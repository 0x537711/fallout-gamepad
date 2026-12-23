/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* choose_audit: the live choosing-things audit. See audit.h. */

#include "harness/audit.h"

#include "context/context.h"
#include "device/script.h"
#include "input/bindings.h"
#include "overlay/hud.h"
#include "tuning/tunables.h"
#include "world/candidates.h"
#include "world/cycle.h"
#include "world/focus.h"
#include "world/geometry.h"
#include "world/select.h"

#include "cJSON.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace fgp {
namespace harness {

namespace w = world;

namespace {

constexpr uint64_t kHoldLongUs = 600ull * 1000000; /* stick "held": ended by script::clear */
constexpr int kBrowseStartPolls = 30;              /* stick pushed -> browsing, at most */
constexpr int kMaxPages = 16;
constexpr int kSweepSteps = 360;
constexpr uint64_t kSettleSlackUs = 200000;
constexpr size_t kMaxMessages = 20;

double median(std::vector<double> v) {
    if (v.empty())
        return 0;
    std::sort(v.begin(), v.end());
    return v[(v.size() - 1) / 2];
}

cJSON *gate(const std::vector<std::string> &fails) {
    cJSON *g = cJSON_CreateObject();
    cJSON_AddBoolToObject(g, "pass", fails.empty());
    cJSON *arr = cJSON_AddArrayToObject(g, "failures");
    for (const std::string &f : fails)
        cJSON_AddItemToArray(arr, cJSON_CreateString(f.c_str()));
    return g;
}

bool on_map(const Ctx &ctx) {
    return ctx.host_state.player_tile >= 0 && ctx.host_state.screen_tag == nullptr;
}

void stick_deg(Ctx &ctx, double deg, uint64_t hold_us) {
    const double r = w::deg_to_rad(deg);
    device::script::stick(ctx, 1, float(std::sin(r)), float(-std::cos(r)), hold_us);
}

} // namespace

LiveAudit::LiveAudit(const std::string &report, uint64_t still_us)
    : report_(report), still_us_(still_us ? still_us : kAuditStillUs) {}

void LiveAudit::add(std::vector<std::string> &v, const std::string &m) {
    if (std::find(v.begin(), v.end(), m) == v.end() && v.size() < kMaxMessages)
        v.push_back(m);
}

std::vector<fgp_handle> LiveAudit::set_now(Ctx &ctx) const {
    std::vector<fgp_handle> out;
    for (const fgp_object &o : w::candidates(ctx, combat_ ? w::Set::Targets : w::Set::Interactable))
        out.push_back(o.handle);
    return out;
}

std::vector<fgp_handle> LiveAudit::step_set_now(Ctx &ctx) const {
    return w::focus::step_set(ctx, w::cyc::Filter::All);
}

std::string LiveAudit::name(fgp_handle h) const {
    char buf[128];
    auto it = names_.find(h);
    std::snprintf(buf, sizeof buf, "%s (0x%llx)", it == names_.end() ? "?" : it->second.c_str(),
                  static_cast<unsigned long long>(h));
    return h == FGP_HANDLE_NONE ? std::string("nothing") : std::string(buf);
}

/* ---- step builders ------------------------------------------------------------------------ */

/* B when the focus is chosen, then the step order thaws (cycle.freeze_ms). */
LiveAudit::Step LiveAudit::settle() {
    return [this](Ctx &ctx) {
        why_ = "choose_audit: settle";
        if (counter_ == 0) {
            device::script::clear(ctx);
            if (w::focus::info(ctx).chosen)
                device::script::press(ctx, FGP_BTN_EAST);
            mark_us_ = ctx.now_us;
            counter_ = 1;
            return false;
        }
        if (device::script::pending(ctx) > 0)
            return false;
        const double freeze = tunables::get(ctx, "cycle.freeze_ms", 0) * 1000;
        return double(ctx.now_us - mark_us_) >= freeze + double(kSettleSlackUs);
    };
}

/* ---- the plan ------------------------------------------------------------------------------- */

void LiveAudit::plan(Ctx &ctx) {
    combat_ = (ctx.host_state.ap >= 0);
    push(settle());
    /* the scene */
    push([this](Ctx &c) {
        for (const fgp_object &o :
             w::candidates(c, combat_ ? w::Set::Targets : w::Set::Interactable))
            names_[o.handle] = o.name;
        want_point_ = set_now(c);
        want_step_ = step_set_now(c);
        auto_focus_ = w::focus::info(c).handle;
        return true;
    });

    /* still: no input for still_us_ */
    push([this](Ctx &c) {
        why_ = "choose_audit: still";
        const fgp_handle h = w::focus::info(c).handle;
        if (counter_ == 0) {
            mark_us_ = c.now_us;
            mark_h_ = h;
            counter_ = 1;
            return false;
        }
        if (h != mark_h_) {
            ++still_changes_;
            add(fail_still_,
                "the focus changed with no input: " + name(mark_h_) + " -> " + name(h));
            mark_h_ = h;
        }
        return c.now_us - mark_us_ >= still_us_;
    });

    /* stepping, right then left */
    for (int dir : {1, -1}) {
        push(settle());
        push([this, dir](Ctx &c) {
            why_ = "choose_audit: stepping";
            if (counter_ == 0) {
                round_set_ = step_set_now(c);
                seen_.clear();
                mark_h_ = w::focus::info(c).handle;
                for (fgp_handle h : round_set_)
                    if (!names_.count(h))
                        names_[h] = "?";
                for (const fgp_object &o :
                     w::candidates(c, combat_ ? w::Set::Targets : w::Set::Interactable))
                    names_[o.handle] = o.name;
                if (round_set_.empty())
                    return true;
                counter_ = 1;
            }
            if (counter_ % 2 == 1) {
                device::script::press(c, dir > 0 ? FGP_BTN_DPAD_RIGHT : FGP_BTN_DPAD_LEFT);
                mark_poll_ = polls_;
                ++counter_;
                return false;
            }
            if (device::script::pending(c) > 0) {
                mark_poll_ = polls_;
                return false;
            }
            if (polls_ - mark_poll_ < uint32_t(kAuditInputPolls))
                return false;
            seen_.push_back(w::focus::info(c).handle);
            if (seen_.size() < round_set_.size()) {
                ++counter_;
                return false;
            }
            /* evaluate the round */
            const std::vector<fgp_handle> end = step_set_now(c);
            bool shrank = false;
            for (fgp_handle h : round_set_)
                shrank |= std::find(end.begin(), end.end(), h) == end.end();
            const char *side = dir > 0 ? "right" : "left";
            for (fgp_handle h : round_set_) {
                if (std::find(end.begin(), end.end(), h) == end.end()) {
                    add(notes_,
                        std::string(side) + ": " + name(h) + " left the set during the round");
                    continue;
                }
                const long n = std::count(seen_.begin(), seen_.end(), h);
                if (n == 0 || (n > 1 && !shrank))
                    add(fail_step_, std::string(side) + ": " + name(h) + " visited " +
                                        std::to_string(n) + " times in one round");
            }
            for (size_t i = 0; i < seen_.size(); ++i) {
                const int steps = seen_[i] == mark_h_ ? 0 : int(i) + 1;
                auto it = steps_to_.find(seen_[i]);
                if (it == steps_to_.end() || steps < it->second)
                    steps_to_[seen_[i]] = steps;
            }
            if (mark_h_ != FGP_HANDLE_NONE)
                steps_to_[mark_h_] = 0;
            return true;
        });
    }

    /* loot stepping (T3.3), exploration only: the loot modifier held, right then left */
    if (!combat_)
        for (int dir : {1, -1}) {
            push(settle());
            push(loot_step(dir));
        }
    else
        add(notes_, "loot_stepping: skipped (combat; the loot modifier is exploration only)");

    /* pointing: a sweep per page (each page step inserts the next), then the pointed choices */
    push(settle());
    push(page_step(0));
    push([this](Ctx &c) {
        const std::vector<fgp_handle> now = set_now(c);
        for (fgp_handle h : in_pages_) {
            if (std::find(now.begin(), now.end(), h) == now.end()) {
                add(notes_, "pointing: " + name(h) + " left the set before the check");
                continue;
            }
            if (!reached_.count(h)) {
                if (shadowed_.count(h))
                    add(notes_, "pointing: " + name(h) +
                                    " lies behind a nearer thing (within select.tie_deg); the "
                                    "D-pad steps reach it");
                else if (left_in_sweep_.count(h))
                    add(notes_, "pointing: " + name(h) +
                                    " left the set during its sweep; not held against it");
                else
                    add(fail_point_, "sweep never highlights " + name(h));
            }
        }
        /* the D-pad's things (behind a nearer one) must be in the stepping set: cycle.empty_loot
           skip could otherwise leave one reachable by neither */
        for (fgp_handle h : shadowed_)
            if (std::find(now.begin(), now.end(), h) != now.end() &&
                std::find(want_step_.begin(), want_step_.end(), h) == want_step_.end())
                add(fail_point_, name(h) + " lies behind a nearer thing and is not in the "
                                           "stepping set: reached by neither");
        for (fgp_handle h : in_pages_) {
            if (shadowed_.count(h))
                continue; /* pointing at its bearing highlights the nearer thing, by the rule */
            insert(settle());
            insert(choose_step(h));
        }
        insert(settle());
        return true;
    });
}

/* One loot-stepping round (see audit.h). Phases in counter_: 1 the modifier is held and settles,
 * then odd: press the D-pad, even: wait for it and record; then the release and one plain step. */
LiveAudit::Step LiveAudit::loot_step(int dir) {
    return [this, dir](Ctx &c) {
        why_ = "choose_audit: loot stepping";
        const char *side = dir > 0 ? "right" : "left";
        const fgp_button pad = dir > 0 ? FGP_BTN_DPAD_RIGHT : FGP_BTN_DPAD_LEFT;
        if (counter_ == 0) {
            loot_btn_ = bindings::physical_button_for_held(c, "world.walk", "target.loot");
            if (loot_btn_ < 0) {
                if (dir > 0)
                    add(notes_, "loot_stepping: skipped (no input holds target.loot in "
                                "world.walk)");
                return true;
            }
            round_set_ = w::focus::step_set(c, w::cyc::Filter::Loot);
            for (const fgp_object &o : w::candidates(c, w::Set::Interactable))
                names_[o.handle] = o.name;
            if (dir > 0)
                loot_candidates_ = int(round_set_.size());
            if (round_set_.empty()) {
                if (dir > 0)
                    add(notes_, "loot_stepping: skipped (nothing to loot)");
                return true;
            }
            seen_.clear();
            loot_n_ = int(round_set_.size());
            device::script::hold(c, fgp_button(loot_btn_), kHoldLongUs);
            mark_poll_ = polls_;
            counter_ = 1;
            return false;
        }
        const int n = loot_n_; /* round_set_ becomes the full set after the release */
        if (counter_ == 1) {
            if (polls_ - mark_poll_ < uint32_t(kAuditInputPolls))
                return false;
            if (std::string(context::id_of(c, context::top(c))) != "world.loot")
                add(fail_loot_, std::string(side) +
                                    ": holding the loot modifier did not push "
                                    "world.loot (top " +
                                    context::id_of(c, context::top(c)) + ")");
            counter_ = 2;
        }
        if (counter_ < 2 + 2 * n) {
            /* the held modifier is one pending entry for the whole round */
            if (counter_ % 2 == 0) {
                device::script::press(c, pad);
                mark_poll_ = polls_;
                ++counter_;
                return false;
            }
            if (device::script::pending(c) > 1) {
                mark_poll_ = polls_;
                return false;
            }
            if (polls_ - mark_poll_ < uint32_t(kAuditInputPolls))
                return false;
            const w::focus::Info i = w::focus::info(c);
            seen_.push_back(i.handle);
            const std::vector<fgp_handle> now = w::focus::step_set(c, w::cyc::Filter::Loot);
            if (std::find(now.begin(), now.end(), i.handle) == now.end() &&
                std::find(round_set_.begin(), round_set_.end(), i.handle) == round_set_.end())
                add(fail_loot_,
                    std::string(side) + ": stepped to " + name(i.handle) + ", not a lootable");
            if (i.step_filter != w::cyc::Filter::Loot)
                add(fail_loot_, std::string(side) + ": the step used filter " +
                                    w::cyc::filter_name(i.step_filter));
            else if (i.step_count != n && now.size() == round_set_.size())
                add(fail_loot_, std::string(side) + ": step.count " + std::to_string(i.step_count) +
                                    ", want " + std::to_string(n));
            ++counter_;
            if (counter_ < 2 + 2 * n)
                return false;
            /* evaluate the round, as the stepping gate does */
            const std::vector<fgp_handle> end = w::focus::step_set(c, w::cyc::Filter::Loot);
            bool shrank = false;
            for (fgp_handle h : round_set_)
                shrank |= std::find(end.begin(), end.end(), h) == end.end();
            for (fgp_handle h : round_set_) {
                if (std::find(end.begin(), end.end(), h) == end.end()) {
                    add(notes_, std::string("loot_stepping ") + side + ": " + name(h) +
                                    " left the set during the round");
                    continue;
                }
                const long k = std::count(seen_.begin(), seen_.end(), h);
                if (k == 0 || (k > 1 && !shrank))
                    add(fail_loot_, std::string(side) + ": " + name(h) + " visited " +
                                        std::to_string(k) + " times in one round");
            }
            /* release the modifier */
            device::script::clear(c);
            mark_poll_ = polls_;
            return false;
        }
        const int release = 2 + 2 * n;
        if (counter_ == release) {
            if (polls_ - mark_poll_ < uint32_t(kAuditInputPolls))
                return false;
            round_set_ = step_set_now(c); /* the full stepping set the plain step must count */
            device::script::press(c, pad);
            mark_poll_ = polls_;
            ++counter_;
            return false;
        }
        if (device::script::pending(c) > 0) {
            mark_poll_ = polls_;
            return false;
        }
        if (polls_ - mark_poll_ < uint32_t(kAuditInputPolls))
            return false;
        const w::focus::Info i = w::focus::info(c);
        const int full = int(step_set_now(c).size());
        if (i.step_filter != w::cyc::Filter::All)
            add(fail_loot_, std::string(side) + ": after the release the step used filter " +
                                w::cyc::filter_name(i.step_filter));
        else if (i.step_count != int(round_set_.size()) && full == int(round_set_.size()))
            add(fail_loot_, std::string(side) + ": after the release step.count " +
                                std::to_string(i.step_count) + ", want the full set's " +
                                std::to_string(round_set_.size()));
        return true;
    };
}

/* One browse page: the right stick pushed (a bare push starts browsing), page presses, the 360
 * degree sweep, the still check, B while pointing (changes nothing). Inserts the next page while
 * there is one. */
LiveAudit::Step LiveAudit::page_step(int pi) {
    return [this, pi](Ctx &c) {
        why_ = "choose_audit: pointing sweep, page " + std::to_string(pi + 1);
        const w::sel::Params p = w::sel::params(c);
        const int settle_polls = std::max(8, int(5 * p.smooth_ms / 16) + 1);
        const w::focus::Info info = w::focus::info(c);
        const int sweep0 = 3, still0 = sweep0 + kSweepSteps + settle_polls;
        if (counter_ == 0) {
            mark_h_ = info.handle; /* F0 */
            stick_deg(c, 0, kHoldLongUs);
            mark_poll_ = polls_;
            counter_ = 1;
            return false;
        }
        if (counter_ == 1) {
            if (!info.browsing) {
                if (polls_ - mark_poll_ > uint32_t(kBrowseStartPolls)) {
                    if (!set_now(c).empty())
                        add(fail_drawn_, "browsing never started (right stick pushed)");
                    device::script::clear(c);
                    return true;
                }
                return false;
            }
            const std::vector<w::sel::Page> pages = w::focus::browse_pages(c);
            if (pi == 0) {
                page_count_ = int(pages.size());
                pages_ = page_count_;
                scope_total_ = 0;
                for (const w::sel::Page &pg : pages) {
                    scope_total_ += int(pg.size());
                    for (const w::sel::Slot &s : pg) {
                        widths_.push_back(s.width);
                        dir_err_.push_back(
                            w::ang_dist(s.true_deg, w::wrap_deg(s.lo + s.width / 2)));
                        in_pages_.insert(s.handle);
                        if (s.shadowed)
                            shadowed_.insert(s.handle);
                    }
                }
                beyond_first_ = pages.empty() ? 0 : scope_total_ - int(pages[0].size());
            }
            if (pi >= int(pages.size())) {
                device::script::clear(c);
                return true;
            }
            seen_.assign(size_t(pi), FGP_HANDLE_NONE); /* page presses still to make */
            mark_poll_ = polls_;
            counter_ = 2;
            return false;
        }
        if (counter_ == 2) {                      /* page presses, one poll apart */
            if (device::script::pending(c) > 1) { /* the stick is one */
                mark_poll_ = polls_;
                return false;
            }
            if (polls_ - mark_poll_ < 2)
                return false;
            if (!seen_.empty()) {
                seen_.pop_back();
                device::script::press(c, FGP_BTN_DPAD_RIGHT);
                mark_poll_ = polls_; /* a one-poll tap: the next one waits for the release */
                return false;
            }
            counter_ = sweep0;
            return false;
        }
        if (counter_ < still0) {
            const int d = counter_ - sweep0;
            if (d < kSweepSteps)
                stick_deg(c, double(d), 0);
            if (d > 0 && info.browse_highlight != FGP_HANDLE_NONE)
                reached_.insert(info.browse_highlight);
            const std::vector<fgp_handle> now = set_now(c);
            for (fgp_handle h : in_pages_)
                if (std::find(now.begin(), now.end(), h) == now.end())
                    left_in_sweep_.insert(h);
            ++counter_;
            return false;
        }
        if (counter_ == still0) {
            const std::vector<w::sel::Page> pages = w::focus::browse_pages(c);
            if (pi < int(pages.size()) && !pages[size_t(pi)].empty())
                stick_deg(c, pages[size_t(pi)][0].deg, kBrowseStillUs + 2000000);
            mark_poll_ = polls_;
            counter_++;
            return false;
        }
        if (counter_ == still0 + 1) {
            if (polls_ - mark_poll_ < uint32_t(settle_polls))
                return false;
            mark_us_ = c.now_us;
            mark_h2_ = info.shown;
            counter_++;
            return false;
        }
        if (counter_ == still0 + 2) {
            if (info.shown != mark_h2_) {
                add(fail_still_, "browse highlight changed with the stick still: " +
                                     name(mark_h2_) + " -> " + name(info.shown));
                mark_h2_ = info.shown;
            }
            if (c.now_us - mark_us_ < kBrowseStillUs)
                return false;
            /* B while the stick still points: the browse ends with nothing chosen */
            device::script::press(c, FGP_BTN_EAST);
            mark_poll_ = polls_;
            counter_++;
            return false;
        }
        if (counter_ == still0 + 3) {
            if (device::script::pending(c) > 1) { /* the stick is one */
                mark_poll_ = polls_;
                return false;
            }
            if (polls_ - mark_poll_ < 2)
                return false;
            device::script::clear(c); /* then the stick centres */
            mark_poll_ = polls_;
            counter_++;
            return false;
        }
        if (device::script::pending(c) > 0) {
            mark_poll_ = polls_;
            return false;
        }
        if (polls_ - mark_poll_ < uint32_t(kAuditInputPolls))
            return false;
        if (w::focus::info(c).handle != mark_h_)
            add(fail_hl_, "B while pointing changed the focus: " + name(mark_h_) + " -> " +
                              name(w::focus::info(c).handle));
        if (pi + 1 < page_count_ && pi + 1 < kMaxPages) {
            insert(settle());
            insert(page_step(pi + 1));
        }
        return true;
    };
}

/* Push the right stick (a bare push starts browsing), point at h's bearing (on whatever page it
 * is), let the stick centre: h must become the focus. */
LiveAudit::Step LiveAudit::choose_step(fgp_handle h) {
    return [this, h](Ctx &cc) {
        why_ = "choose_audit: point at " + name(h);
        const w::sel::Params p = w::sel::params(cc);
        const int settle_polls = std::max(8, int(5 * p.smooth_ms / 16) + 1);
        if (counter_ == 0) {
            const std::vector<fgp_handle> now = set_now(cc);
            if (std::find(now.begin(), now.end(), h) == now.end()) {
                add(notes_, "choose: " + name(h) + " left the set; not tried");
                return true;
            }
            stick_deg(cc, 0, kHoldLongUs);
            mark_poll_ = polls_;
            counter_ = 1;
            return false;
        }
        if (counter_ == 1) {
            if (!w::focus::info(cc).browsing) {
                if (polls_ - mark_poll_ > uint32_t(kBrowseStartPolls)) {
                    device::script::clear(cc);
                    add(fail_point_, "choose " + name(h) + ": browsing never started");
                    return true;
                }
                return false;
            }
            const std::vector<w::sel::Page> pages = w::focus::browse_pages(cc);
            int pg = -1;
            for (size_t i = 0; i < pages.size() && pg < 0; ++i)
                for (const w::sel::Slot &s : pages[i])
                    if (s.handle == h) {
                        pg = int(i);
                        deg_ = s.deg;
                    }
            if (pg < 0) {
                device::script::clear(cc);
                add(notes_, "choose: " + name(h) + " not on any page when browsing began");
                return true;
            }
            ++chosen_tried_;
            pg_ = pg;
            pg_count_ = int(pages.size());
            seen_.assign(size_t(pg), FGP_HANDLE_NONE);
            mark_poll_ = polls_;
            counter_ = 2;
            return false;
        }
        if (counter_ == 2) {
            if (device::script::pending(cc) > 1) {
                mark_poll_ = polls_;
                return false;
            }
            if (polls_ - mark_poll_ < 2)
                return false;
            if (!seen_.empty()) {
                seen_.pop_back();
                device::script::press(cc, FGP_BTN_DPAD_RIGHT);
                mark_poll_ = polls_; /* a one-poll tap: the next one waits for the release */
                return false;
            }
            stick_deg(cc, deg_, 10000000);
            mark_poll_ = polls_;
            counter_ = 3;
            return false;
        }
        if (counter_ == 3) {
            if (polls_ - mark_poll_ < uint32_t(settle_polls))
                return false;
            {
                const w::focus::Info fi = w::focus::info(cc);
                const std::vector<w::sel::Page> pages = w::focus::browse_pages(cc);
                char b[200];
                std::snprintf(b, sizeof b,
                              " (page %d of %d at the push, pointed %.0f deg; page %d of %d and ",
                              pg_ + 1, pg_count_, deg_, w::focus::browse_page(cc) + 1,
                              int(pages.size()));
                choose_ctx_ = b + name(fi.browse_highlight) + " highlighted before the release)";
            }
            device::script::clear(cc); /* the stick lets go */
            mark_poll_ = polls_;
            counter_ = 4;
            return false;
        }
        if (polls_ - mark_poll_ < uint32_t(kAuditInputPolls))
            return false;
        const fgp_handle got = w::focus::info(cc).handle;
        if (got == h)
            ++chosen_ok_;
        else
            add(fail_point_, "point at " + name(h) + " + centre chose " + name(got) + choose_ctx_);
        return true;
    };
}

/* ---- per-poll gates --------------------------------------------------------------------- */

void LiveAudit::check_tick(Ctx &ctx) {
    if (!on_map(ctx))
        return;
    const w::focus::Info i = w::focus::info(ctx);
    std::set<fgp_handle> out;
    std::vector<fgp_handle> look = set_now(ctx);
    look.push_back(i.handle);
    look.push_back(i.shown);
    for (fgp_handle h : look)
        if (h != FGP_HANDLE_NONE && w::highlight_of(ctx, h) == FGP_HL_FOCUS)
            out.insert(h);
    if (i.browsing) {
        browsing_seen_ = true;
        if (out.size() > 1)
            add(fail_hl_, "browsing: more than one thing outlined");
        const fgp_draw_list *dl = fgp_get_draw_list(&ctx);
        const int cmds = dl ? int(dl->cmd_count) : 0;
        /* the focus label (world focus) and its "[A] <verb>" badge (hud) */
        const int mine = w::focus::drawn_cmds(ctx) + fgp::overlay::hud::drawn_cmds(ctx);
        const int items = w::focus::drawn_items(ctx) + fgp::overlay::hud::drawn_items(ctx);
        if (cmds != mine || items > 2)
            add(fail_drawn_, "browsing: the draw list holds " + std::to_string(cmds) +
                                 " commands, " + std::to_string(mine) +
                                 " of them the focus label and hint (" + std::to_string(items) +
                                 " items)");
        return;
    }
    const fgp_handle target = w::focus::press_target(ctx);
    const bool ok = i.handle == FGP_HANDLE_NONE
                        ? out.empty() && target == FGP_HANDLE_NONE
                        : out.size() == 1 && out.count(i.handle) && target == i.handle;
    if (!ok)
        add(fail_hl_, "outline != focus != A target (focus " + name(i.handle) + ", A " +
                          name(target) + ", " + std::to_string(out.size()) + " outlined)");
}

bool LiveAudit::tick(Ctx &ctx) {
    if (done_)
        return true;
    if (!started_) {
        started_ = true;
        start_us_ = ctx.now_us;
        plan(ctx);
    }
    ++polls_;
    check_tick(ctx);
    while (!steps_.empty()) {
        Step s = steps_.front();
        if (!s(ctx)) {
            /* a step may only insert when it completes */
            insert_.clear();
            return false;
        }
        steps_.pop_front();
        steps_.insert(steps_.begin(), insert_.begin(), insert_.end());
        insert_.clear();
        counter_ = 0;
        flag_ = false;
    }
    done_ = true;
    end_us_ = ctx.now_us;
    device::script::clear(ctx);
    auto collect = [this](const char *g, const std::vector<std::string> &v) {
        for (const std::string &m : v)
            failures_all_.push_back(std::string("choose_audit ") + g + ": " + m);
    };
    collect("stepping", fail_step_);
    collect("pointing", fail_point_);
    collect("highlight", fail_hl_);
    collect("still", fail_still_);
    collect("drawn", fail_drawn_);
    collect("loot_stepping", fail_loot_);
    return true;
}

char *LiveAudit::report_json(Ctx &ctx) const {
    std::vector<double> steps;
    for (fgp_handle h : want_step_) {
        auto it = steps_to_.find(h);
        steps.push_back(it == steps_to_.end() ? -1 : it->second);
    }
    const bool pass = fail_step_.empty() && fail_point_.empty() && fail_hl_.empty() &&
                      fail_still_.empty() && fail_drawn_.empty() && fail_loot_.empty();
    cJSON *r = cJSON_CreateObject();
    cJSON_AddStringToObject(r, "format", "fgp-choose-audit");
    cJSON_AddNumberToObject(r, "version", 1);
    cJSON_AddBoolToObject(r, "live", true);
    cJSON_AddStringToObject(r, "profile", ctx.profile.c_str());
    cJSON_AddNumberToObject(r, "player_tile", ctx.host_state.player_tile);
    cJSON_AddBoolToObject(r, "pass", pass);
    cJSON_AddStringToObject(r, "set", combat_ ? "targets" : "interactable");
    cJSON_AddNumberToObject(r, "candidates", double(want_point_.size()));
    cJSON_AddNumberToObject(r, "stepping_candidates", double(want_step_.size()));
    cJSON_AddStringToObject(r, "empty_loot",
                            w::cyc::empty_loot_name(w::cyc::params(ctx).empty_loot));
    cJSON_AddStringToObject(r, "automatic_focus", name(auto_focus_).c_str());
    cJSON_AddNumberToObject(r, "still_s", double(still_us_) / 1e6);
    cJSON_AddNumberToObject(r, "duration_s", std::round(double(end_us_ - start_us_) / 1e5) / 10);
    cJSON *names = cJSON_AddArrayToObject(r, "names");
    for (fgp_handle h : want_point_)
        cJSON_AddItemToArray(names, cJSON_CreateString(name(h).c_str()));
    cJSON *g = cJSON_AddObjectToObject(r, "gates");
    cJSON_AddItemToObject(g, "stepping", gate(fail_step_));
    cJSON_AddItemToObject(g, "pointing", gate(fail_point_));
    cJSON_AddItemToObject(g, "highlight", gate(fail_hl_));
    cJSON_AddItemToObject(g, "still", gate(fail_still_));
    cJSON_AddItemToObject(g, "drawn", gate(fail_drawn_));
    cJSON_AddItemToObject(g, "loot_stepping", gate(fail_loot_));
    cJSON *nj = cJSON_AddArrayToObject(r, "notes");
    for (const std::string &n : notes_)
        cJSON_AddItemToArray(nj, cJSON_CreateString(n.c_str()));
    cJSON *d = cJSON_AddObjectToObject(r, "data");
    cJSON_AddNumberToObject(d, "pages", pages_);
    cJSON_AddNumberToObject(d, "loot_candidates", loot_candidates_);
    cJSON_AddNumberToObject(d, "share_beyond_first_page",
                            scope_total_ ? double(beyond_first_) / double(scope_total_) : 0);
    cJSON_AddNumberToObject(d, "slice_width_min_deg",
                            widths_.empty() ? 0
                                            : *std::min_element(widths_.begin(), widths_.end()));
    cJSON_AddNumberToObject(d, "slice_width_median_deg", median(widths_));
    cJSON_AddNumberToObject(d, "direction_error_max_deg",
                            dir_err_.empty() ? 0
                                             : *std::max_element(dir_err_.begin(), dir_err_.end()));
    cJSON_AddNumberToObject(d, "direction_error_median_deg", median(dir_err_));
    cJSON_AddNumberToObject(d, "steps_max",
                            steps.empty() ? 0 : *std::max_element(steps.begin(), steps.end()));
    cJSON_AddNumberToObject(d, "steps_median", median(steps));
    cJSON_AddNumberToObject(d, "still_focus_changes", double(still_changes_));
    cJSON_AddNumberToObject(d, "pointed_choices", chosen_tried_);
    cJSON_AddNumberToObject(d, "pointed_choices_ok", chosen_ok_);
    char *out = cJSON_Print(r);
    cJSON_Delete(r);
    return out;
}

std::string LiveAudit::summary_line() const {
    char buf[256];
    std::snprintf(buf, sizeof buf,
                  "choose_audit: %zu candidates, %d page(s); stepping %s, pointing %s, highlight "
                  "%s, still %s, drawn %s, loot_stepping %s",
                  want_point_.size(), pages_, fail_step_.empty() ? "pass" : "FAIL",
                  fail_point_.empty() ? "pass" : "FAIL", fail_hl_.empty() ? "pass" : "FAIL",
                  fail_still_.empty() ? "pass" : "FAIL", fail_drawn_.empty() ? "pass" : "FAIL",
                  fail_loot_.empty() ? "pass" : "FAIL");
    return buf;
}

} // namespace harness
} // namespace fgp
