/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Focus-graph validator: the "no dead corners" check (architecture §3.5.2, UX §3.8).
 *
 * One implementation, used by the fgp-validate CLI, the live walker (L13) and, later, data load
 * and the debug overlay. It reads only compiled screens (graph.h), UI states (ui.h, from a
 * snapshot file or a live enumeration) and the binding model below; it never re-parses screen
 * JSON.
 *
 * Every finding carries a stable code (Check, check_name()): tests, CI logs and tools match on
 * the name, so names are never renamed or reused. New checks append.
 *
 * Entry points, smallest first:
 *   report_compile_diags()  map L09 compiler diagnostics onto checks
 *   validate_screen()       static checks on one compiled screen (+ binding data, if loaded)
 *   validate_snapshot()     coverage / geometry / duplicate binding of one screen against a UI
 *                           state (a snapshot, or enumerate_ui() output when live)
 *   validate_binding_data() stick-click rule and interface-bar coverage on the binding model
 *   validate_screen_glyphs(), validate_hint_data()   badges, hints, words and glyph art (G02)
 *   validate_set()          everything above over a whole data tree, profiles and snapshots
 */
#ifndef FGP_FOCUS_VALIDATE_H
#define FGP_FOCUS_VALIDATE_H

#include "focus/graph.h"
#include "focus/ui.h"
#include "overlay/glyphs.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace fgp {
namespace focus {

/* ---- findings ---------------------------------------------------------------------------- */

enum class Severity { Error, Warning };

/** Stable check codes. The name (check_name) is the public identifier. Append only. */
enum class Check {
    /* errors */
    Schema,            /* "schema": malformed screen file (type, unknown key, bad value, ...) */
    UnknownRef,        /* "unknown_ref": a name that does not exist or is the wrong kind */
    MissingDirection,  /* "missing_direction": a focus stop without up/down/left/right */
    UnresolvableName,  /* "unresolvable_name": condition or key name the host cannot resolve */
    Unreachable,       /* "unreachable": not reachable from entry over D-pad + LB/RB */
    DpadOnly,          /* "dpad_only": no adjusters, reachable only with LB/RB */
    AdjusterTrap,      /* "adjuster_trap": adjusters, not reachable with up/down + LB/RB */
    NoBack,            /* "no_back": a non-root screen where B (in some branch) is an edge */
    EdgeMisuse,        /* "edge_misuse": wrap/scroll/adjust/exit where they cannot apply */
    ListEmptyFallback, /* "list_empty_fallback": a list without empty_fallback */
    FallbackChain,     /* "fallback_chain": empty, or not ending at an always-present node */
    DuplicateBinding,  /* "duplicate_binding": two nodes bound to the same element */
    Coverage,          /* "coverage": an enabled element that is no node, control or ignore */
    IgnoreReason,      /* "ignore_reason": an ignore entry without a reason */
    GlyphMissing,      /* "glyph_missing": a focus stop without glyph anchor (or "none"+reason) */
    HintUnbound,       /* "hint_unbound": retired 2026-12-19 with the hint bar, never emitted */
    ActionUnhinted,    /* "action_unhinted": retired 2026-12-19 (see shortcut_badge) */
    IfacebarCoverage,  /* "ifacebar_coverage": an interface-bar element without a world action */
    StickClick,        /* "stick_click": l3 bound anywhere, r3 bound where rs steers */
    ProfileDrift,      /* "profile_drift": a screen in one of fo2/fo1in2 but not the other */
    UnknownContext,    /* "unknown_context": a screen names a context the context list lacks */
    SnapshotMismatch,  /* "snapshot_mismatch": a screen's match does not match its snapshot */
    Data,              /* "data": unreadable/malformed snapshot, contexts or bindings file */
    /* warnings */
    Asymmetric,         /* "asymmetric": A -right-> B but B -left-> is not A (no asym) */
    Geometry,           /* "geometry": an edge leads the opposite way on screen */
    ReachBudget,        /* "reach_budget": > 8 presses, and > 3 after one LB/RB */
    CheckSkipped,       /* "check_skipped": a check needs data that is not there yet */
    NoSnapshot,         /* "no_snapshot": snapshots given, but none for this screen */
    SnapshotUnmatched,  /* "snapshot_unmatched": a snapshot no screen claims */
    NodeUnresolved,     /* "node_unresolved": a node resolves to nothing in a snapshot */
    NodeUnresolvedLive, /* "node_unresolved_live": runtime, unresolved 2 s while active */
    KeyUnresolved,      /* "key_unresolved": the CLI cannot map a key name to a code */
    /* appended by R01 (severity per check_severity, not by position) */
    AdjusterStep, /* error "adjuster_step": an adjust: edge with no way to make that step */
    TextFieldOsk, /* error "text_field_osk": a text field whose A and X both skip the OSK */
    ComputedRing, /* error "computed_ring": a computed edge whose ring has nothing else */
    ListTrueEnd,  /* warning "list_true_end": a scrolling list without item_key (its true end
                     can only be seen by a disabled scroll control) */
    /* errors (G02, appended) */
    GlyphUnbound, /* "glyph_unbound": a badge names an action nothing binds in the context */
    GlyphArt,     /* "glyph_art": a badge needs a glyph the atlas lacks in some family/set */
    HintLabel,    /* "hint_label": retired 2026-12-19 with the hint bar, never emitted */
    HintOverflow, /* "hint_overflow": retired 2026-12-19 with the hint bar, never emitted */
    /* errors (G02c, appended) */
    ShortcutBadge, /* "shortcut_badge": a button a shortcut presses does not wear its glyph */
    BadgeOverlap   /* "badge_overlap": an always-on badge covers another control (snapshot) */
};
constexpr int kCheckCount = static_cast<int>(Check::BadgeOverlap) + 1;

const char *check_name(Check c);
Severity check_severity(Check c);

struct Finding {
    Check check;
    std::string profile, screen; /* empty when not tied to one */
    std::string origin;          /* file that supplied the value */
    std::string path;            /* JSON path inside origin, "$.nodes.intro.edges.up" */
    std::string message;
    Severity severity() const { return check_severity(check); }
    /** "error[unreachable] fo2/mainmenu: screens/fo2/mainmenu.json: $.nodes.x: message" */
    std::string str() const;
};

struct Report {
    std::vector<Finding> findings;
    void add(Check c, const std::string &profile, const std::string &screen,
             const std::string &origin, const std::string &path, const std::string &message);
    int errors() const;
    int warnings() const;
    bool has(Check c) const;
    /** One line per finding, errors first, then a summary line. */
    std::string text() const;
    /** {"ok", "errors", "warnings", "findings": [{code, severity, profile, screen, origin,
     *  path, message}]} */
    std::string json() const;
};

/** Map compiler diagnostics (graph.h DiagCode) of `profile` onto findings. */
void report_compile_diags(const std::vector<Diag> &diags, const std::string &profile, Report *out);

/* ---- binding model (contexts + bindings, L06 data) --------------------------------------- */

struct BoundAction {
    std::string gesture; /* "a", "hold_a", "r3", ... */
    std::string action;  /* "nav.activate", "key:i", ... */
    bool pending = false;
    std::string origin, path;
};

struct ContextDef {
    std::string name, parent;
    std::string ls, rs; /* stick roles; empty = inherit from parent (unknown at the root) */
    std::vector<BoundAction> bindings;
    std::string origin;
    bool declared = false; /* in the context list (not only named by a bindings file) */
};

/** The subset of L06's data the validator reads (data/contexts.json, data/bindings/<name>.json;
 *  schemas data/schema/{contexts,bindings}.schema.json). Loaders read only what they need and
 *  ignore other keys:
 *    contexts.json  {"contexts": [{"id": "<name>", "parent": "ui", ...}]} (an object keyed by
 *                   name works too; "sticks": {"ls", "rs"} may also sit here)
 *    bindings file  {"contexts": {"<ctx>": {"sticks": {"ls": "nav", "rs": "off"},
 *                     "inputs": {"<input>": "<action>" | "none" | [seq] | {slots, variants}}}},
 *                    "remap": {...}, "ifacebar": {"<code_up>": "<action>"}}
 *  Load default.json first, then presets / user diffs: each layer replaces whole input entries
 *  ("none" unbinds). "ifacebar" is a validator-only extension: which world action each
 *  interface-bar button stands for. */
struct BindingData {
    bool contexts_loaded = false, bindings_loaded = false;
    std::vector<ContextDef> contexts;
    std::vector<std::pair<int32_t, std::string>> ifacebar; /* code_up -> action */

    const ContextDef *find(const std::string &name) const;
    /** Effective role of the left (right=false) or right stick in `ctx`, following parents;
     *  empty when nobody declares it. */
    std::string stick_role(const std::string &ctx, bool right) const;
    /** Is `action` bound in `ctx` or any parent? *pending is set when only pending bindings
     *  provide it. */
    bool bound(const std::string &ctx, const std::string &action, bool *pending) const;
    /** Inputs bound to `action` in `ctx` or its parents (an input a child binds to something
     *  else hides the parent's entry), innermost first. */
    std::vector<std::string> inputs_for(const std::string &ctx, const std::string &action) const;
};

bool load_contexts(BindingData *bd, const char *text, size_t len, const std::string &origin,
                   Report *out);
bool load_bindings(BindingData *bd, const char *text, size_t len, const std::string &origin,
                   Report *out);

/** True when the gesture name involves the left (l3) or right (r3) stick click: any token of
 *  the name, split on non-alphanumerics, is "l3" / "r3". */
bool gesture_uses_click(const std::string &gesture, bool right);

/* ---- snapshots and condition names ------------------------------------------------------ */

/** Gives every condition name a stable bit, so compiled screens (CompileOptions.condition_bit)
 *  and parsed snapshots agree without a host. */
class ConditionNames {
public:
    uint64_t bit(const std::string &name); /* 0 once 64 names are taken */
    static bool callback(void *self, const char *name, uint64_t *bit);

private:
    std::vector<std::string> names_;
};

struct Snapshot {
    std::string origin;  /* file */
    std::string name;    /* screen id it was taken for; may be empty */
    std::string profile; /* may be empty (null in the file) */
    UiState ui;
};

/** Parse snapshot JSON (data/schema/snapshot.schema.json). Condition names map through
 *  `names` (may be null: conditions dropped). false + *err ("<path>: <problem>") on failure. */
bool parse_snapshot(const char *text, size_t len, ConditionNames *names, Snapshot *out,
                    std::string *err);

/* ---- checks ----------------------------------------------------------------------------- */

/** Static checks of one screen. `bd` may be null (binding checks are skipped, with one
 *  check_skipped warning each). */
void validate_screen(const Screen &s, const BindingData *bd, Report *out);

/** Checks of one screen against a UI state: the screen must match (window_index < 0 = find it
 *  with match_window), every enabled element in the covered windows is bound, ignored or a
 *  control; no element is bound twice; geometry sanity; nodes that resolve to nothing; every
 *  always-on badge, placed by its anchor at the largest face/shoulder glyph size (with the
 *  node's focus glyph beside it when it has a different one, as the hud draws it when
 *  focused), stays off every other node's rect (badge_overlap; a node on the very same rect is
 *  an alternative drawn in its place, as the library pages' per-section buttons, and is
 *  skipped).
 *  Covered windows: the matched window plus every window a node resolved into. `query` may be
 *  null. `source` names the snapshot (or "live") in messages. */
void validate_snapshot(const Screen &s, const UiState &ui, int window_index, QueryIntFn query,
                       void *query_user, const std::string &source, Report *out);

/** Stick-click rule over every context's bindings; interface-bar coverage over the snapshots
 *  that contain an "ifacebar" window. */
void validate_binding_data(const BindingData &bd, const std::vector<const Snapshot *> &snaps,
                           Report *out);

/** Glyph checks of one screen (G02, G02c): every badge action is bound and has art in every
 *  family and set (glyph_unbound, glyph_art); every button a shortcut presses wears that
 *  shortcut as its always badge (shortcut_badge): the node B activates (back: "<node>") wears
 *  nav.back, a node another node's secondary/tertiary clicks wears nav.secondary/tertiary, and
 *  a node a screen binding activates ("activate:<node>") wears that binding's action. `bd` may be
 *  null (binding parts skipped). */
void validate_screen_glyphs(const Screen &s, const BindingData *bd,
                            const overlay::GlyphAtlas &atlas, Report *out);

/** A whole data tree. */
struct ValidateInput {
    const SourceSet *sources = nullptr;
    std::vector<std::string> profiles; /* profiles to compile and check */
    bool snapshots_given = false;
    std::vector<Snapshot> snapshots;
    const BindingData *bindings = nullptr; /* may be null */
    /* glyph checks (G02); null = skipped */
    const overlay::GlyphAtlas *atlas = nullptr;
    CompileOptions compile;
};

void validate_set(const ValidateInput &in, Report *out);

} // namespace focus
} // namespace fgp

#endif
