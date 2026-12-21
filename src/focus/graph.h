/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Focus-graph model and compiler (architecture §3.5, UX §3).
 *
 * Screen files (data/screens/<profile>/<screen>.json, schema data/schema/screen.schema.json) are
 * compiled into an immutable Screen: every name reference (node, list, region) is resolved to
 * an index, every key name optionally resolved to an engine key code, every string form parsed.
 * The runtime (L11), the validator (L10) and the live walker (L13) only ever read compiled
 * screens; none of them re-parses JSON.
 *
 * Layering of one screen, lowest first:
 *   1. the file named by "extends" (recursively: fo1in2 -> fo2), same screen id
 *   2. the profile's own file, applied as a JSON merge patch (RFC 7386: objects merge per key,
 *      anything else replaces, null deletes)
 *   3. mod patches (fgp_load_data documents with a "screens" object), in load order, same rule
 *
 * Diagnostics name the file that supplied the offending value and its JSON path, e.g.
 *   screens/fo2/mainmenu.json: $.nodes.intro.edges.up: unknown node 'exitt'
 * and carry a stable code (DiagCode) so the validator can map them to its own error codes.
 *
 * Index conventions: -1 means "none" everywhere. List item indices in edges are 0-based;
 * negative indices count from the end (-1 = last item).
 */
#ifndef FGP_FOCUS_GRAPH_H
#define FGP_FOCUS_GRAPH_H

#include "fallout_gamepad/fallout_gamepad.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct cJSON;

namespace fgp {
namespace focus {

/* ---- diagnostics ------------------------------------------------------------------------ */

enum class DiagCode {
    Parse,            /* JSON syntax error */
    Type,             /* wrong JSON type */
    UnknownKey,       /* key not in the schema (typo guard) */
    Missing,          /* required key absent */
    BadValue,         /* value out of its domain (unknown enum, bad syntax of a string form) */
    UnknownRef,       /* node / list / region name that does not exist */
    WrongRefKind,     /* name exists but is the wrong kind (e.g. "[i]" on a non-list) */
    Duplicate,        /* duplicate id, two commit nodes, node in two regions, ... */
    MissingDirection, /* focusable node without all four directions */
    Extends,          /* extends target missing or cyclic */
    UnknownCondition, /* condition name not registered with the host */
    UnknownKeyName    /* "key:<name>" the host cannot resolve */
};

const char *diag_code_name(DiagCode c);

struct Diag {
    DiagCode code;
    std::string origin; /* file (or fgp_load_data origin) that supplied the value */
    std::string path;   /* JSON path, "$.nodes.intro.edges.up" */
    std::string message;
    std::string str() const; /* "<origin>: <path>: <message>" */
};

/* ---- compiled model --------------------------------------------------------------------- */

enum class Dir { Up, Down, Left, Right, PageUp, PageDown };
constexpr int kDirCount = 6;
constexpr int kNavDirCount = 4; /* Up..Right are mandatory on focusable nodes */
const char *dir_name(Dir d);

enum class NodeType { Button, List, Toggle, Adjuster, Info, TextField };
const char *node_type_name(NodeType t);

/** Engine event-code slots of fgp_ui_element, in this order. */
enum class CodeSlot { Enter, Exit, Down, Up, RDown, RUp };
constexpr int kCodeSlots = 6;
const char *code_slot_name(CodeSlot s); /* "code_enter", ... */
int32_t element_code(const fgp_ui_element &e, CodeSlot s);

/** One code constraint: a value, a "key:<name>" (resolved to an engine key code), or an
 *  inclusive range {from, to} (lists: one item per matching element, ordered by code). */
struct CodeMatch {
    bool set = false;
    int32_t lo = -1, hi = -1; /* lo == hi unless a range; -1/-1 for an unresolved key */
    std::string key;          /* "i" for "key:i", else empty */
    bool is_range() const { return lo != hi; }
    bool matches(int32_t code) const { return set && lo >= 0 && code >= lo && code <= hi; }
};

/** Which window a selector or region is relative to. */
struct WindowRef {
    enum Kind { Screen, Any, Tag } kind = Screen; /* Screen = the window the screen matched */
    std::string tag;
};

/** Selects engine elements: every set code must match. nth (>= 0) picks one of several matches
 *  in reading order (top-to-bottom, then left-to-right); -1 = all matches. */
struct ElementSel {
    WindowRef window;
    CodeMatch codes[kCodeSlots];
    int32_t nth = -1;
    bool has_range() const;
    bool any_code() const;
    bool matches(const fgp_ui_element &e) const; /* codes only, not window or nth */
};

enum class BindKind {
    Element,         /* engine element(s) by event code */
    Region,          /* window-relative rect */
    RegionList,      /* N synthetic rows */
    ScrollControlOf, /* a list's scroll arrow: covered by the list, never a focus stop */
    AdjustControlOf, /* an adjuster's +/- button: covered by the adjuster, never a focus stop */
    Virtual          /* glyph anchor only */
};
const char *bind_kind_name(BindKind k);

struct Bind {
    BindKind kind = BindKind::Element;
    ElementSel element;             /* Element, ScrollControlOf, AdjustControlOf */
    WindowRef window;               /* Region, RegionList */
    fgp_rect rect{0, 0, 0, 0};      /* Region: window-relative rect; RegionList: first row */
    int32_t step_x = 0, step_y = 0; /* RegionList: offset between rows */
    int32_t count = -1;             /* RegionList: fixed row count, or -1 = count_query */
    bool require_element = false;   /* Region: present only while an element of its window has
                                       its centre inside the rect (a code-less button the engine
                                       makes only sometimes) */
    std::string count_query;        /* RegionList: host query_int name */
    int owner = -1;                 /* *ControlOf: the list / adjuster node */
    Dir role = Dir::Up;             /* ScrollControlOf: Up/Down/PageUp/PageDown;
                                       AdjustControlOf: Left (= dec) / Right (= inc) */
    int anchor_node = -1;           /* Virtual */
    int32_t offset_x = 0, offset_y = 0, size_w = 0, size_h = 0; /* Virtual */
};

/** The highlight rect, when it differs from the clickable one (e.g. a round button plus the label
 *  to its right). Computed from the bound rect, the window, or both. */
struct FocusRect {
    enum Kind {
        Bound,      /* the bound rect itself (default) */
        Pad,        /* bound rect grown by l, t, r, b (negative shrinks) */
        ElementRel, /* x, y relative to the bound rect's top-left; w, h absolute size */
        WindowRel   /* rect relative to the bound window's top-left */
    } kind = Bound;
    int32_t v[4] = {0, 0, 0, 0}; /* Pad: l t r b; *Rel: x y w h */
    fgp_rect apply(const fgp_rect &bound, const fgp_rect &window) const;
};

/* Lib: "lib:<verb>[:args]", handled inside the library by the library-drawn screens
 * (widgets/libscreens.h): open/close pages, adjust a value, save. Never reaches the engine. */
struct Rule {
    enum Op { NonZero, Zero, Eq, Ne, Lt, Le, Gt, Ge } op = NonZero;
    bool condition = false; /* "cond:" form */
    std::string name;
    int32_t arg = 0;
    bool arg_set = false;  /* "name(n)"; else If activations pass the focused item's identity */
    bool arg_code = false; /* "name(@code)": asked with the target's element code (list items:
                              their slot's code; single nodes: the code their bind selects) */
    int32_t value = 0;
    uint64_t bit = 0; /* condition, when a resolver was given */
    std::string text;
};

enum class ActKind {
    None,
    Click,
    RightClick,
    HoldClick,
    Key,
    Host,
    Cmd,
    OpenOsk,
    Seq,
    Lib,
    Drag,
    If,
    Focus,
    Menu
};
const char *act_kind_name(ActKind k);

struct Activation {
    ActKind kind = ActKind::None;
    std::string arg;  /* Key: key name; Host: action; Cmd: command text; Lib: verb; Menu: the
                         query giving the verb's icon index in the engine's press-and-hold menu
                         (asked with the target's element code; < 0 = not offered) */
    int32_t key = -1; /* Key: resolved engine key (-1 = unresolved / no resolver) */
    int target = -1;  /* Click kinds: node whose element is clicked (-1 = this node); Drag: the node
                         whose element is the drop point; Focus: the node focus moves to */
    std::string label;           /* hint/badge label key ("hint.take_all"), may be empty */
    std::vector<Activation> seq; /* Seq: steps, none of them Seq; If: then, else */
    Rule rule;                   /* If: the condition */
};

enum class EdgeKind {
    None,         /* not declared (only PageUp/PageDown may be absent) */
    Node,         /* "<node>" */
    ListIndex,    /* "<list>[i]" (arg = i, negative from the end) */
    ListMemory,   /* "<list>@memory" */
    ListNearest,  /* "<list>@nearest" */
    RegionMemory, /* "<region>@memory" (target = region index) */
    Edge,         /* "edge": declared edge, bump + nav.bump */
    Wrap,         /* "wrap": to the other end of the list (or region order) */
    Scroll,       /* "scroll": scroll the list one step, focus stays */
    Adjust,       /* "adjust:+n" / "adjust:-n" (arg = signed n) */
    Exit,         /* "exit:<node>": leave the list / adjuster to <node> */
    Computed      /* "computed": nearest in that direction, else next in ring order */
};
const char *edge_kind_name(EdgeKind k);

struct Edge {
    EdgeKind kind = EdgeKind::None;
    int target = -1; /* node index, or region index for RegionMemory */
    int32_t arg = 0;
    std::string text; /* as written, for diagnostics and dumps */
};

/** A host query expression: "name", "!name", "name(arg)", "name OP value" with OP one of
 *  == != < <= > >=, or "cond:<condition>" for a registered condition bit. */

struct Entry {
    enum Kind { Fixed, Memory, RuleKind } kind = Fixed;
    Edge target;            /* Fixed / Memory: Node, ListIndex, ListMemory or RegionMemory */
    std::string memory_key; /* Memory: subject query ("loot.container"), empty = screen only */
    Rule rule;              /* RuleKind */
    std::unique_ptr<Entry> then_entry, else_entry;
};

struct Back {
    enum Kind { Bump, ActivateNode, Focus, Act, RuleKind } kind = Bump; /* Bump = "edge" */
    int node = -1;                                                      /* ActivateNode */
    Edge focus;     /* Focus: where focus moves ("focus:replies[-1]") */
    Activation act; /* Act: key:/host:/cmd: */
    Rule rule;
    std::unique_ptr<Back> then_back, else_back;
};

enum class Anchor {
    Unset,
    None,
    OnButton,
    TopLeft,
    TopRight,
    BottomLeft,
    BottomRight,
    LeftOuter,
    RightOuter,
    Above,
    Below,
    Center,
    Ends,   /* both ends (adjusters, sliders, tab rows) */
    Between /* between two controls (scroll arrow pair) */
};
const char *anchor_name(Anchor a);

/* Badge placement against a node's click rect (UX §6.1): corner anchors overlap the corner by
 * kBadgeOverlap px, outer anchors keep kBadgeOutside px off; on_button / center centre it. */
constexpr int kBadgeOverlap = 2;
constexpr int kBadgeOutside = 2;
/* gap between two badges of one node: the focus glyph sits right of the always-on one */
constexpr int kBadgeGap = 3;
/** Where a gw x gh badge goes for anchor `a` against rect `r` (offset dx, dy). Ends and Between
 *  are drawn specially by the hud and get the centred rect here. */
fgp_rect badge_rect(Anchor a, const fgp_rect &r, int gw, int gh, int dx = 0, int dy = 0);

struct Node;
/** The badge a node shows when focused: glyph.focus, else "nav.activate" for an activatable
 *  node that wears only an always-on badge (A next to the focused button), else "". */
std::string focus_badge_action(const Node &n);

struct Glyph {
    Anchor anchor = Anchor::Unset;
    std::string focus;  /* action shown on the focused node, e.g. "nav.activate" */
    std::string always; /* action shown permanently, e.g. "nav.back" on Cancel */
    int32_t dx = 0, dy = 0;
    std::string reason; /* Anchor::None */
};

/** On-screen keyboard request data of a text field (UX §4.23; the OSK itself is O01). */
struct OskSpec {
    enum Charset { Text, Name, Digits } charset = Text;
    int32_t max_len = -1;   /* -1 = whatever the engine's field takes */
    bool auto_open = false; /* open when focus lands on the field at screen entry (pad only) */
};
const char *osk_charset_name(OskSpec::Charset c);

struct Binding {
    std::string gesture; /* L05/L06 gesture name, e.g. "lb", "menu", "hold_y" */
    std::string action;  /* L06 action, e.g. "nav.region_prev", "activate:next" */
};

struct Node {
    std::string id;
    std::string path;   /* JSON path of the node, "$.nodes.intro" */
    std::string origin; /* file that defined it */
    NodeType type = NodeType::Button;
    NodeType item_type = NodeType::Button; /* List: the type of its items */
    Bind bind;
    FocusRect focus_rect;
    Edge edges[kDirCount];
    uint32_t asym = 0;    /* bit per Dir: symmetry check waived */
    int fallback = -1;    /* where incoming edges go when this node is absent */
    Activation activate;  /* A (default Click; None for info nodes) */
    Activation secondary; /* X */
    Activation tertiary;  /* Y */
    Activation on_focus;  /* run when focus lands (e.g. select a row to show its card) */
    /* Hold A (V01, nav.hold_menu): the engine's own press-and-hold menu on this node's element.
     * At the hold: `prepare` (when `prepare_when` holds), then the pointer presses on the element
     * and stays down; while held, up/down move the held pointer one menu step
     * (pointer.menu_step_px); the release lets go and the engine picks the highlighted icon.
     * If prepare ran, `restore` runs once the screen is back on top with the pointer idle, if
     * `restore_when` holds then (activations on the screen wait for it; a prompt the verb opened
     * is waited out; leaving the UI drops it). `highlight`: host query prefix giving the
     * highlighted icon's rect (<p>.count/.x/.y/.w/.h) for its A badge. */
    struct HoldMenu {
        bool on = false;
        Activation prepare, restore;
        Rule prepare_when, restore_when; /* empty name: always */
        std::string highlight;
    } hold_menu;
    /* Hold A on this node opens a library wheel (radial.open:item, widgets/wheel.h) whose wedges
     * are this node's verbs, placed by data/wheels/<wheel>.json. A verb is offered while its
     * `when` rule holds (no rule: always); picking it runs `act` on the target the wheel opened
     * on. A Menu activation ("menu:<query>") picks the verb in the engine's own press-and-hold
     * menu with the held pointer, using this node's hold_menu prepare / restore / highlight.
     * name_query: host query_text naming the target (first line), asked with its element code. */
    struct WheelVerb {
        std::string id;
        bool has_when = false;
        Rule when;
        Activation act;
    };
    struct HoldWheel {
        bool on = false;
        std::string wheel;
        std::string name_query;
        std::string label; /* word beside the held-A badge on the focused node ("Actions") */
        std::vector<WheelVerb> verbs;
    } hold_wheel;
    std::vector<Binding> bindings;
    Glyph glyph;
    bool commit = false;
    int region = -1;
    std::string label; /* debug display name */
    /* lists */
    Edge empty_fallback;
    std::string item_key; /* query giving each item's identity; empty = element code / row */
    /* overlay/describe: host query_text naming what is focused here (the item description box),
     * asked with the element code (list items: their slot's code; single nodes: the bind's
     * code) or the row (region lists). Empty = no box. */
    std::string describe;
    std::vector<int> scroll_controls; /* nodes bound as scroll_control_of this list */
    /* adjusters */
    Activation inc, dec;        /* how one step is made, when not by a +/- control */
    std::string value_query;    /* "name", "name(arg)" or "lib:<node>"; see value_arg */
    int32_t value_arg = 0;      /* the "(arg)" part */
    bool value_arg_set = false; /* false: list items pass their identity, other nodes 0 */
    /* text fields */
    OskSpec osk;
    std::vector<int> adjust_controls; /* nodes bound as adjust_control_of this adjuster */

    /** A focus stop: not a scroll/adjust control or a virtual anchor. */
    bool focusable() const {
        return bind.kind != BindKind::ScrollControlOf && bind.kind != BindKind::AdjustControlOf &&
               bind.kind != BindKind::Virtual;
    }
    bool is_list() const { return type == NodeType::List; }
};

struct Region {
    std::string id;
    std::vector<int> nodes; /* in declared order */
    int entry = -1;         /* landing node without memory (default: first) */
    int tab = -1;           /* the tab node of this region, if it is a tab */
};

struct Match {
    std::string screen_tag; /* empty = any */
    std::string window_tag; /* empty = any */
    int32_t window_w = -1, window_h = -1;
    struct Cond {
        std::string name;
        bool negate = false;
        uint64_t bit = 0;
    };
    std::vector<Cond> conditions;
    std::vector<ElementSel> has_elements; /* each must match an element of the window */
    int modal = -1;                       /* -1 any, 0 non-modal, 1 modal window */
};

struct Ignore {
    ElementSel element;
    std::string reason;
};

struct Guard {
    enum Kind { EntryGuard, ReplySet } kind = EntryGuard;
    int list = -1;       /* ReplySet: the list whose identity set restarts the guard */
    std::string tunable; /* duration, a tunables key (never a literal) */
};

/** Text that scrolls but is no node's list (the dialogue's speech, S-dialog): RS and LT/RT
 *  run one step of it, whatever node has focus, unless that node scrolls or pages itself (a
 *  list with scroll controls, a declared page edge). The engine pages such text one arrow
 *  press at a time, so LT/RT make the same step as RS. */
struct TextScroll {
    bool on = false;
    Activation up, down;
    std::string label; /* debug display name */
};

struct Screen {
    std::string id, profile;
    std::string origin;              /* most-derived file */
    std::vector<std::string> layers; /* every contributing origin, base first */
    std::string context;             /* context pushed while active */
    bool root = false;               /* no B path required (main menu) */
    Match match;
    Entry entry;
    std::vector<int> fallback_chain;
    std::vector<Region> regions;
    std::vector<Node> nodes; /* in file order */
    Back back;
    std::vector<Ignore> ignore;
    std::vector<Guard> guards;
    std::vector<Binding> bindings;
    TextScroll text_scroll;
    int commit_node = -1;

    int node_index(const char *id) const;
    int region_index(const char *id) const;
    bool has_adjusters() const;
};

/** All compiled screens of one profile. Immutable once built. */
struct GraphSet {
    std::string profile;
    std::vector<std::unique_ptr<const Screen>> screens; /* sorted by id */
    const Screen *find(const char *id) const;
};

/* ---- sources and compilation ------------------------------------------------------------ */

/** Screen documents by (profile, screen id). Owns the parsed JSON. */
class SourceSet {
public:
    SourceSet() = default;
    SourceSet(const SourceSet &) = delete;
    SourceSet &operator=(const SourceSet &) = delete;
    ~SourceSet();

    /** Parse and add a screen file. The screen id is `id` (the file stem); a "screen" member, if
     *  present, must equal it. false + diagnostic on a syntax error or a non-object. */
    bool add_text(const std::string &profile, const std::string &id, const std::string &origin,
                  const char *text, size_t len, std::vector<Diag> *diags);
    /** Add a document; takes ownership of root (must be an object). */
    void add(const std::string &profile, const std::string &id, const std::string &origin,
             cJSON *root);
    /** Add a mod patch for screen `id` (any profile). Patches apply in call order. Takes
     *  ownership. */
    void add_patch(const std::string &id, const std::string &origin, cJSON *root);
    /** Add every embedded data file "screens/<profile>/<id>.json". */
    bool add_embedded(std::vector<Diag> *diags);

    struct Doc {
        std::string profile, id, origin;
        cJSON *root;
    };
    const Doc *find(const std::string &profile, const std::string &id) const;
    std::vector<std::string> ids(const std::string &profile) const; /* sorted */
    std::vector<std::string> profiles() const;                      /* sorted */
    const std::vector<Doc> &patches() const { return patches_; }

private:
    std::vector<Doc> docs_;
    std::vector<Doc> patches_;
};

/** Host-side name resolution used while compiling. Every member may be null: unresolved key
 *  names keep code -1, condition names keep bit 0, and no diagnostic is raised for them. */
struct CompileOptions {
    void *user = nullptr;
    int32_t (*resolve_key)(void *user, const char *name) = nullptr;
    bool (*condition_bit)(void *user, const char *name, uint64_t *bit) = nullptr;
    /** compile_profile leaves these screen ids out (harness `graph off`: the fallback ladder
     *  runs on a screen that has a graph). */
    std::vector<std::string> skip;
};

/** Compile one screen of `profile`. nullptr when it has errors (all are appended to diags). */
std::unique_ptr<const Screen> compile_screen(const SourceSet &src, const std::string &profile,
                                             const std::string &id, const CompileOptions &opt,
                                             std::vector<Diag> *diags);

/** Compile every screen of `profile`, plus screens that exist only as mod patches. Screens with
 *  errors are left out (their diagnostics appended); the rest are returned. */
std::unique_ptr<const GraphSet> compile_profile(const SourceSet &src, const std::string &profile,
                                                const CompileOptions &opt,
                                                std::vector<Diag> *diags);

/** Convenience for tests and tools: compile a single document (no extends support beyond what
 *  `src` holds). */
std::unique_ptr<const Screen> compile_text(const char *text, const std::string &profile,
                                           const std::string &id, const CompileOptions &opt,
                                           std::vector<Diag> *diags);

/** RFC 7386 merge patch: returns a new tree (caller deletes). */
cJSON *merge_patch(const cJSON *base, const cJSON *patch);

/* ---- parsers for the string forms (exposed for the validator and tests) ---------------- */

/** Edge syntax only (names are not resolved): fills kind, arg and the name part. */
bool parse_edge_syntax(const char *s, EdgeKind *kind, std::string *name, int32_t *arg);
bool parse_rule(const char *s, Rule *out, std::string *err);

} // namespace focus
} // namespace fgp

#endif
