/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * The engine UI as the focus graph sees it: one enumeration of windows and elements, screen
 * matching and node resolution against it. Shared by fgp_debug_dump_screen, the validator's
 * snapshot coverage (L10) and the runtime (L11), so all three agree on what a node is bound to.
 */
#ifndef FGP_FOCUS_UI_H
#define FGP_FOCUS_UI_H

#include "core/ctx_internal.h"
#include "focus/graph.h"

#include <string>
#include <vector>

namespace fgp {
namespace focus {

struct UiWindow {
    fgp_ui_window win; /* win.tag is not kept; use tag */
    std::string tag;
    std::vector<fgp_ui_element> elements;
    bool hidden() const { return (win.flags & FGP_WIN_HIDDEN) != 0; }
    bool modal() const { return (win.flags & FGP_WIN_MODAL) != 0; }
};

struct UiState {
    int32_t screen_w = 0, screen_h = 0;
    std::string screen_tag;
    uint64_t conditions = 0;
    std::vector<UiWindow> windows; /* top-most first, as enumerated (hidden ones included) */

    /** Windows [0, scope_end()) are reachable: everything down to and including the first
     *  visible modal window. */
    size_t scope_end() const;
};

/** Enumerate through the host (enum_windows / enum_elements) using ctx.host_state for the
 *  screen tag, size and conditions. false (and an empty state) when the host has no UI
 *  enumeration. */
bool enumerate_ui(Ctx &ctx, UiState *out);

/** Index of the window `screen` matches in `ui` (top-most first, within scope), or -1. A screen
 *  without window criteria (window_tag, window_size, modal, has_element) binds to the top-most
 *  visible window. */
int match_window(const Screen &screen, const UiState &ui);

/** The first screen of `set` matching the top-most possible window: windows are tried top-down,
 *  screens in id order for each. */
const Screen *find_screen(const GraphSet &set, const UiState &ui, int *window_index);

/** One resolved focus target: a node, or one item of a list node. */
struct Resolved {
    int node = -1;
    int item = -1;              /* list item index, -1 for single nodes */
    int32_t window_id = -1;     /* -1 when the window could not be found */
    int32_t element_id = -1;    /* -1 for region / region_list / virtual binds */
    int32_t identity = -1;      /* list items: the element code of the range slot, or the row */
    fgp_rect rect{0, 0, 0, 0};  /* what is clicked (absolute logical) */
    fgp_rect focus{0, 0, 0, 0}; /* what is highlighted */
    bool disabled = false;
};

/** host query_int, for region_list count queries; may be null (count unknown -> 0 rows). */
typedef int (*QueryIntFn)(void *user, const char *name, int32_t arg, int32_t *out);

/** Resolve every node of `screen` (bound to window `window_index` of `ui`) against the UI.
 *  Nodes that resolve to nothing are absent from the output. Order: node order, then item. */
void resolve_nodes(const Screen &screen, const UiState &ui, int window_index, QueryIntFn query,
                   void *query_user, std::vector<Resolved> *out);

/** Elements of the scope that `sel` selects (relative to the screen window `window_index`),
 *  in reading order, or code order when sel has a range. Pairs of (window index, element
 *  index). */
void select_elements(const ElementSel &sel, const UiState &ui, int window_index,
                     std::vector<std::pair<int, int>> *out);

/** Snapshot JSON (data/schema/snapshot.schema.json) of `ui`, with a "focus" section when
 *  `screen` is given. Set condition bits are named from ctx's registered conditions (ctx may be
 *  null: no conditions listed). */
std::string snapshot_json(const UiState &ui, const char *profile, const Ctx *ctx,
                          const Screen *screen, int window_index,
                          const std::vector<Resolved> &resolved);

} // namespace focus
} // namespace fgp

#endif
