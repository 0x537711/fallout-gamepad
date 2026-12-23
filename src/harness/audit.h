/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * `choose_audit [report=NAME] [still=DUR]`: the choosing-things audit on the live scene
 * (architecture §6.7, UX §8.4 layer 1, task R02). The same gates as the offline
 * tools/choose-audit, but driven through the script device against the running game, so NPCs keep
 * moving and the engine answers every query:
 *
 *   still      no input for DUR (default 60 s): the focus never changes; then the right stick
 *              held still on the first slot's direction for kBrowseStillUs: the highlight
 *              never changes
 *   stepping   from the automatic focus, D-pad right n times and (after B and the freeze time)
 *              D-pad left n times, n = the stepping set's size at the start of the round
 *              (focus::step_set, cycle.empty_loot applied): every member present for the whole
 *              round is visited exactly once (when the set lost a member
 *              during the round, its frozen order is shorter and a repeat is not a failure)
 *   pointing   per browse page (the pages the module snapshotted when the push began browsing): the
 * right stick swept through 360 degrees in 1 degree steps, one step per poll, highlights every slot
 * of the page; and for every slot, pointing at its assigned direction and letting the stick centre
 * chooses it (a candidate that vanished meanwhile is skipped); a slot behind a nearer thing must
 * be in the stepping set (cycle.empty_loot) highlight  every poll outside
 * browsing: the things outlined FGP_HL_FOCUS (by the library) among the candidates are exactly the
 * focus, and it is what an A press acts on drawn      every poll while browsing: the draw list
 * holds only the world focus label and hint loot_stepping  exploration only (T3.3): the button
 * holding target.loot in world.walk (default LB) held, D-pad right n times and (after a settle)
 * left n times, n = |focus::step_set(Filter::Loot)| at the round's start: every visited thing is a
 * lootable, each lootable present for the whole round is visited once, step.count == n after each
 * press; released, the next plain step counts the full stepping set (skipped with a note in
 * combat, without lootables or without the binding) Data (no pass mark): slice widths, share beyond
 * page 1, direction error, steps to reach. The set is `interactable` (`targets` in combat, the
 * module's rule). A gate failure is a script failure; the report goes to NAME.json in the dump dir
 * (default choose-audit-<NN>).
 */
#ifndef FGP_HARNESS_AUDIT_H
#define FGP_HARNESS_AUDIT_H

#include "core/ctx_internal.h"

#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace fgp {
namespace harness {

constexpr uint64_t kAuditStillUs = 60ull * 1000000; /* UX §8.4: 60 s of a live scene */
constexpr uint64_t kBrowseStillUs = 2000000;
constexpr int kAuditInputPolls = 3; /* polls after an input has drained before reading state */

class LiveAudit {
public:
    LiveAudit(const std::string &report, uint64_t still_us);

    /** Advance; true when the audit is finished. */
    bool tick(Ctx &ctx);
    std::string waiting_for() const { return why_; }
    const std::string &report_name() const { return report_; }
    char *report_json(Ctx &ctx) const;
    const std::vector<std::string> &failures() const { return failures_all_; }
    std::string summary_line() const;

private:
    using Step = std::function<bool(Ctx &)>;
    void plan(Ctx &ctx);
    void check_tick(Ctx &ctx);
    /** The candidates (pointing, highlight, report names). */
    std::vector<fgp_handle> set_now(Ctx &ctx) const;
    /** The stepping set: focus::step_set (cycle.empty_loot applied). */
    std::vector<fgp_handle> step_set_now(Ctx &ctx) const;
    std::string name(fgp_handle h) const;
    static void add(std::vector<std::string> &v, const std::string &m);

    /* step builders */
    void push(Step s) { steps_.push_back(std::move(s)); }
    /** From inside a running step: run `s` right after it (in insertion order). */
    void insert(Step s) { insert_.push_back(std::move(s)); }
    Step page_step(int pi);
    Step choose_step(fgp_handle h);
    Step settle();
    Step loot_step(int dir);

    std::string report_, why_;
    uint64_t still_us_;
    bool started_ = false, done_ = false;
    std::deque<Step> steps_;
    std::vector<Step> insert_;
    uint32_t polls_ = 0;
    uint64_t start_us_ = 0, end_us_ = 0;

    /* scene */
    bool combat_ = false;
    std::vector<fgp_handle> want_point_; /* the candidates at the start */
    std::vector<fgp_handle> want_step_;  /* the stepping set at the start */
    std::map<fgp_handle, std::string> names_;
    fgp_handle auto_focus_ = FGP_HANDLE_NONE;

    /* step-local scratch */
    int counter_ = 0;
    uint64_t mark_us_ = 0;
    uint32_t mark_poll_ = 0;
    fgp_handle mark_h_ = FGP_HANDLE_NONE, mark_h2_ = FGP_HANDLE_NONE;
    double deg_ = 0;
    int pg_ = 0, pg_count_ = 0; /* choose step: h's page when browsing began, of how many */
    std::string choose_ctx_;    /* choose step: what was highlighted before the release */
    bool flag_ = false;
    std::vector<fgp_handle> seen_;
    std::vector<fgp_handle> round_set_;
    int page_count_ = 0;

    /* gates */
    std::vector<std::string> fail_step_, fail_point_, fail_hl_, fail_still_, fail_drawn_,
        fail_loot_;
    int loot_btn_ = -1;        /* the physical loot modifier (-1: none bound) */
    int loot_n_ = 0;           /* the loot round's length (its set at the round's start) */
    int loot_candidates_ = -1; /* |step_set(Filter::Loot)| at the first round; -1 skipped */
    std::vector<std::string> notes_;
    std::vector<std::string> failures_all_;
    bool browsing_seen_ = false;
    uint64_t still_changes_ = 0;
    /* data */
    std::vector<double> widths_, dir_err_;
    std::map<fgp_handle, int> steps_to_;
    std::set<fgp_handle> reached_;
    std::set<fgp_handle> left_in_sweep_; /* out of the set at some sweep poll (a critter walked
                                            off): the browser dropped it for that browse */
    std::set<fgp_handle> in_pages_;
    std::set<fgp_handle> shadowed_; /* a nearer thing within select.tie_deg of its bearing */
    int pages_ = 0, beyond_first_ = 0, scope_total_ = 0;
    int chosen_ok_ = 0, chosen_tried_ = 0;
};

} // namespace harness
} // namespace fgp

#endif
