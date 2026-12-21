/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Live graph walker: the `walk_graph` harness command (architecture §6.5).
 *
 * On the screen the focus runtime has on top when the command starts, the walker
 *
 *   1. validates the live-resolved graph: validate_screen() on the compiled screen (with the
 *      embedded contexts and bindings, default.json plus the active preset) and
 *      validate_snapshot() against a live enumerate_ui() with the source "live". Errors are walk
 *      failures, warnings are walk warnings. The snapshot check's node_unresolved is replaced by
 *      node_unresolved_live: a node counts only when it stays unresolved for
 *      kUnresolvedLiveUs while the screen is active (the walk lingers until that is decided).
 *   2. walks every focus stop breadth-first from the focused node by pressing the inputs the
 *      active bindings give nav.up/down/left/right (and nav.page_up/down where a page edge is
 *      declared) on the script device, so presses go through the real pipeline. Getting to the
 *      next node to test uses only transitions already observed in this walk; when none
 *      leads to a node with something left, the focused node's computed directions are probed
 *      in turn (a ring whose presses keep landing on other items of the same list).
 *   3. per press checks what the declared edge says:
 *        "<node>", exit:, list targets    focus lands on that node
 *        "edge"                           focus stays, one nav.bump
 *        wrap, computed                   focus moves (computed: or bumps)
 *        scroll, adjust:                  focus stays (adjust: the value_query changes sign-wise
 *                                         when the host answers it)
 *      and on every landing that the engine cursor is inside the node's click rect and the
 *      element reports FGP_EL_HOVERED. List nodes with more than one row are walked at node
 *      level (their up/down are row moves and are skipped, unless they are "computed": such a
 *      list has no row order). A direction the active contexts bind no input to is skipped
 *      (the world map binds D-pad left/right to place stepping). Screens with two or more
 *      regions also get nav.region_next/prev from each region, expecting a node of the next
 *      region. Statically, a computed edge reaches its whole ring (the region, else the screen).
 *   4. activate=safe: each whitelisted node is activated with the nav.activate input; the
 *      screen must change, then the nav.back input (looked up in the new context) must bring
 *      back this screen with focus on that node.
 *
 * Unvisited present nodes are failures; absent ones are not (the live warning covers them).
 * The report (data/schema/walk-report.schema.json) goes to the dump dir; frames=on adds
 * <report stem>-<node>.png per visited node (and -<node>-activated.png).
 *
 * Synchronisation is on the fgp_tick clock and poll counts, like the runner. The bounds below
 * only limit how long a broken walk takes to fail; they are not feel values.
 */
#ifndef FGP_HARNESS_WALKER_H
#define FGP_HARNESS_WALKER_H

#include "core/ctx_internal.h"
#include "harness/script.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace fgp {
namespace harness {

constexpr uint64_t kWalkSettleUs = 2000000; /* a press's effect must be complete by then */
constexpr uint32_t kWalkStayPolls = 3;      /* polls after a release that must stay put */
constexpr int kWalkProbeRun = 12; /* presses per direction when probing a computed ring (more than
                                     its largest: ten town entrances and Town/World) */
constexpr uint64_t kWalkActivateUs = 10000000;  /* activation: screen must change by then */
constexpr uint64_t kUnresolvedLiveUs = 2000000; /* node_unresolved_live (architecture §3.5.2) */

struct WalkSummary {
    std::string screen, report;
    bool ok = false;
    int nodes = 0, visited = 0, absent = 0;
    int edges = 0, edges_ok = 0, edges_failed = 0, edges_skipped = 0;
    int activations = 0, activations_ok = 0;
    int validation_errors = 0, validation_warnings = 0;
    int presses = 0;
};

class Walker {
public:
    /** `dump_dir` may be empty: no frames, and the caller cannot write the report. */
    Walker(const WalkArgs &args, const std::string &dump_dir);
    ~Walker();
    Walker(const Walker &) = delete;
    Walker &operator=(const Walker &) = delete;

    /** One harness tick. true once the walk has finished (then the accessors below are final). */
    bool tick(Ctx &ctx);

    /** What the walk is waiting for (for timeout messages). */
    std::string waiting_for() const;

    const std::vector<std::string> &failures() const;
    const std::vector<std::string> &warnings() const;
    /** Files requested in the dump dir (PNG frames), relative to it. */
    const std::vector<std::string> &files() const;
    const WalkSummary &summary() const;
    /** The report file name (report= or walk-<screen>.json). */
    std::string report_name() const;
    /** The report JSON (malloc'd, free with std::free); nullptr on OOM. */
    char *report_json(Ctx &ctx) const;

    struct Impl;

private:
    std::unique_ptr<Impl> p_;
};

} // namespace harness
} // namespace fgp

#endif
