/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Focus-graph loader and compiler (graph.h). */

#include "focus/graph.h"

#include "config/embedded.h"
#include "config/json.h"

#include "cJSON.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>

namespace fgp {
namespace focus {

/* ---- names ------------------------------------------------------------------------------ */

const char *diag_code_name(DiagCode c) {
    switch (c) {
    case DiagCode::Parse:
        return "parse";
    case DiagCode::Type:
        return "type";
    case DiagCode::UnknownKey:
        return "unknown_key";
    case DiagCode::Missing:
        return "missing";
    case DiagCode::BadValue:
        return "bad_value";
    case DiagCode::UnknownRef:
        return "unknown_ref";
    case DiagCode::WrongRefKind:
        return "wrong_ref_kind";
    case DiagCode::Duplicate:
        return "duplicate";
    case DiagCode::MissingDirection:
        return "missing_direction";
    case DiagCode::Extends:
        return "extends";
    case DiagCode::UnknownCondition:
        return "unknown_condition";
    case DiagCode::UnknownKeyName:
        return "unknown_key_name";
    }
    return "?";
}

std::string Diag::str() const {
    return origin + ": " + path + ": " + message;
}

static const char *const kDirNames[kDirCount] = {"up",    "down",    "left",
                                                 "right", "page_up", "page_down"};

const char *dir_name(Dir d) {
    return kDirNames[static_cast<int>(d)];
}

static const char *const kNodeTypeNames[] = {"button",   "list", "toggle",
                                             "adjuster", "info", "text_field"};

const char *osk_charset_name(OskSpec::Charset c) {
    switch (c) {
    case OskSpec::Text:
        return "text";
    case OskSpec::Name:
        return "name";
    case OskSpec::Digits:
        return "digits";
    }
    return "?";
}

const char *node_type_name(NodeType t) {
    return kNodeTypeNames[static_cast<int>(t)];
}

static const char *const kCodeSlotNames[kCodeSlots] = {"code_enter", "code_exit",  "code_down",
                                                       "code_up",    "code_rdown", "code_rup"};

const char *code_slot_name(CodeSlot s) {
    return kCodeSlotNames[static_cast<int>(s)];
}

int32_t element_code(const fgp_ui_element &e, CodeSlot s) {
    switch (s) {
    case CodeSlot::Enter:
        return e.code_enter;
    case CodeSlot::Exit:
        return e.code_exit;
    case CodeSlot::Down:
        return e.code_down;
    case CodeSlot::Up:
        return e.code_up;
    case CodeSlot::RDown:
        return e.code_rdown;
    case CodeSlot::RUp:
        return e.code_rup;
    }
    return -1;
}

const char *bind_kind_name(BindKind k) {
    switch (k) {
    case BindKind::Element:
        return "element";
    case BindKind::Region:
        return "region";
    case BindKind::RegionList:
        return "region_list";
    case BindKind::ScrollControlOf:
        return "scroll_control_of";
    case BindKind::AdjustControlOf:
        return "adjust_control_of";
    case BindKind::Virtual:
        return "virtual";
    }
    return "?";
}

const char *act_kind_name(ActKind k) {
    switch (k) {
    case ActKind::None:
        return "none";
    case ActKind::Click:
        return "click";
    case ActKind::RightClick:
        return "right_click";
    case ActKind::HoldClick:
        return "hold_click";
    case ActKind::Drag:
        return "drag";
    case ActKind::Key:
        return "key";
    case ActKind::Host:
        return "host";
    case ActKind::Cmd:
        return "cmd";
    case ActKind::OpenOsk:
        return "open_osk";
    case ActKind::Seq:
        return "seq";
    case ActKind::Lib:
        return "lib";
    case ActKind::If:
        return "if";
    case ActKind::Focus:
        return "focus";
    case ActKind::Menu:
        return "menu";
    }
    return "?";
}

const char *edge_kind_name(EdgeKind k) {
    switch (k) {
    case EdgeKind::None:
        return "none";
    case EdgeKind::Node:
        return "node";
    case EdgeKind::ListIndex:
        return "list_index";
    case EdgeKind::ListMemory:
        return "list_memory";
    case EdgeKind::ListNearest:
        return "list_nearest";
    case EdgeKind::RegionMemory:
        return "region_memory";
    case EdgeKind::Edge:
        return "edge";
    case EdgeKind::Wrap:
        return "wrap";
    case EdgeKind::Scroll:
        return "scroll";
    case EdgeKind::Adjust:
        return "adjust";
    case EdgeKind::Exit:
        return "exit";
    case EdgeKind::Computed:
        return "computed";
    }
    return "?";
}

static const char *const kAnchorNames[] = {
    "unset",       "none",         "on_button",  "top_left",    "top_right",
    "bottom_left", "bottom_right", "left_outer", "right_outer", "above",
    "below",       "center",       "ends",       "between"};

const char *anchor_name(Anchor a) {
    return kAnchorNames[static_cast<int>(a)];
}

std::string focus_badge_action(const Node &n) {
    if (!n.glyph.focus.empty())
        return n.glyph.focus;
    if (!n.glyph.always.empty() && n.activate.kind != ActKind::None)
        return "nav.activate";
    return std::string();
}

fgp_rect badge_rect(Anchor a, const fgp_rect &r, int gw, int gh, int dx, int dy) {
    int x = r.x + r.w / 2 - gw / 2, y = r.y + r.h / 2 - gh / 2;
    switch (a) {
    case Anchor::TopLeft:
        x = r.x - gw + kBadgeOverlap;
        y = r.y - gh + kBadgeOverlap;
        break;
    case Anchor::TopRight:
        x = r.x + r.w - kBadgeOverlap;
        y = r.y - gh + kBadgeOverlap;
        break;
    case Anchor::BottomLeft:
        x = r.x - gw + kBadgeOverlap;
        y = r.y + r.h - kBadgeOverlap;
        break;
    case Anchor::BottomRight:
        x = r.x + r.w - kBadgeOverlap;
        y = r.y + r.h - kBadgeOverlap;
        break;
    case Anchor::LeftOuter:
        x = r.x - gw - kBadgeOutside;
        break;
    case Anchor::RightOuter:
        x = r.x + r.w + kBadgeOutside;
        break;
    case Anchor::Above:
        y = r.y - gh - kBadgeOutside;
        break;
    case Anchor::Below:
        y = r.y + r.h + kBadgeOutside;
        break;
    default: /* OnButton, Center, Ends, Between */
        break;
    }
    return fgp_rect{x + dx, y + dy, gw, gh};
}

/* ---- model helpers ---------------------------------------------------------------------- */

bool ElementSel::has_range() const {
    for (const CodeMatch &c : codes)
        if (c.set && c.is_range())
            return true;
    return false;
}

bool ElementSel::any_code() const {
    for (const CodeMatch &c : codes)
        if (c.set)
            return true;
    return false;
}

bool ElementSel::matches(const fgp_ui_element &e) const {
    if (!any_code())
        return false;
    for (int i = 0; i < kCodeSlots; ++i)
        if (codes[i].set && !codes[i].matches(element_code(e, static_cast<CodeSlot>(i))))
            return false;
    return true;
}

fgp_rect FocusRect::apply(const fgp_rect &b, const fgp_rect &w) const {
    switch (kind) {
    case Bound:
        return b;
    case Pad:
        return fgp_rect{b.x - v[0], b.y - v[1], b.w + v[0] + v[2], b.h + v[1] + v[3]};
    case ElementRel:
        return fgp_rect{b.x + v[0], b.y + v[1], v[2], v[3]};
    case WindowRel:
        return fgp_rect{w.x + v[0], w.y + v[1], v[2], v[3]};
    }
    return b;
}

int Screen::node_index(const char *id) const {
    for (size_t i = 0; i < nodes.size(); ++i)
        if (nodes[i].id == id)
            return static_cast<int>(i);
    return -1;
}

int Screen::region_index(const char *id) const {
    for (size_t i = 0; i < regions.size(); ++i)
        if (regions[i].id == id)
            return static_cast<int>(i);
    return -1;
}

bool Screen::has_adjusters() const {
    for (const Node &n : nodes)
        if (n.type == NodeType::Adjuster ||
            (n.type == NodeType::List && n.item_type == NodeType::Adjuster))
            return true;
    return false;
}

const Screen *GraphSet::find(const char *id) const {
    for (const auto &s : screens)
        if (s->id == id)
            return s.get();
    return nullptr;
}

/* ---- merge patch ------------------------------------------------------------------------ */

cJSON *merge_patch(const cJSON *base, const cJSON *patch) {
    if (!cJSON_IsObject(patch))
        return cJSON_Duplicate(patch, 1);
    cJSON *out = cJSON_IsObject(base) ? cJSON_Duplicate(base, 1) : cJSON_CreateObject();
    if (!out)
        return nullptr;
    for (const cJSON *m = patch->child; m; m = m->next) {
        if (cJSON_IsNull(m)) {
            cJSON_DeleteItemFromObjectCaseSensitive(out, m->string);
            continue;
        }
        cJSON *existing = cJSON_GetObjectItemCaseSensitive(out, m->string);
        cJSON *merged = merge_patch(existing, m);
        if (!merged)
            continue;
        if (existing)
            cJSON_ReplaceItemInObjectCaseSensitive(out, m->string, merged);
        else
            cJSON_AddItemToObject(out, m->string, merged);
    }
    return out;
}

/* ---- string forms ----------------------------------------------------------------------- */

namespace {

bool is_name_char(char c, bool first) {
    return (c >= 'a' && c <= 'z') || (!first && ((c >= '0' && c <= '9') || c == '_'));
}

bool valid_name(const std::string &s) {
    if (s.empty())
        return false;
    for (size_t i = 0; i < s.size(); ++i)
        if (!is_name_char(s[i], i == 0))
            return false;
    return true;
}

bool parse_int(const char *s, size_t n, int32_t *out) {
    if (n == 0 || n > 11)
        return false;
    char buf[16];
    std::memcpy(buf, s, n);
    buf[n] = '\0';
    char *end = nullptr;
    long v = std::strtol(buf, &end, 10);
    if (*end || end == buf)
        return false;
    *out = static_cast<int32_t>(v);
    return true;
}

bool starts_with(const char *s, const char *prefix) {
    return std::strncmp(s, prefix, std::strlen(prefix)) == 0;
}

} // namespace

bool parse_edge_syntax(const char *s, EdgeKind *kind, std::string *name, int32_t *arg) {
    name->clear();
    *arg = 0;
    if (!s || !*s)
        return false;
    if (!std::strcmp(s, "edge")) {
        *kind = EdgeKind::Edge;
        return true;
    }
    if (!std::strcmp(s, "wrap")) {
        *kind = EdgeKind::Wrap;
        return true;
    }
    if (!std::strcmp(s, "scroll")) {
        *kind = EdgeKind::Scroll;
        return true;
    }
    if (!std::strcmp(s, "computed")) {
        *kind = EdgeKind::Computed;
        return true;
    }
    if (starts_with(s, "adjust:")) {
        const char *v = s + 7;
        if (*v != '+' && *v != '-')
            return false;
        int32_t n = 0;
        if (!parse_int(v + 1, std::strlen(v + 1), &n) || n < 1 || v[1] == '+' || v[1] == '-')
            return false;
        *kind = EdgeKind::Adjust;
        *arg = *v == '-' ? -n : n;
        return true;
    }
    if (starts_with(s, "exit:")) {
        *name = s + 5;
        *kind = EdgeKind::Exit;
        return valid_name(*name);
    }
    const char *at = std::strchr(s, '@');
    const char *br = std::strchr(s, '[');
    if (at) {
        name->assign(s, static_cast<size_t>(at - s));
        if (!std::strcmp(at, "@memory"))
            *kind = EdgeKind::ListMemory; /* or RegionMemory, decided by the resolver */
        else if (!std::strcmp(at, "@nearest"))
            *kind = EdgeKind::ListNearest;
        else
            return false;
        return valid_name(*name);
    }
    if (br) {
        size_t len = std::strlen(s);
        if (s[len - 1] != ']')
            return false;
        name->assign(s, static_cast<size_t>(br - s));
        if (!parse_int(br + 1, len - static_cast<size_t>(br - s) - 2, arg))
            return false;
        *kind = EdgeKind::ListIndex;
        return valid_name(*name);
    }
    *name = s;
    *kind = EdgeKind::Node;
    return valid_name(*name);
}

bool parse_rule(const char *s, Rule *out, std::string *err) {
    *out = Rule();
    out->text = s ? s : "";
    std::string t;
    for (const char *p = s ? s : ""; *p; ++p)
        if (*p != ' ' && *p != '\t')
            t += *p;
    size_t i = 0;
    bool negate = false;
    if (i < t.size() && t[i] == '!') {
        negate = true;
        ++i;
    }
    if (t.compare(i, 5, "cond:") == 0) {
        out->condition = true;
        i += 5;
    }
    size_t start = i;
    while (i < t.size() &&
           (is_name_char(t[i], i == start) || t[i] == '.' || (t[i] >= '0' && t[i] <= '9')))
        ++i;
    out->name = t.substr(start, i - start);
    if (out->name.empty()) {
        *err = "expected a query name";
        return false;
    }
    if (i < t.size() && t[i] == '(') {
        size_t close = t.find(')', i);
        if (close != std::string::npos && !out->condition &&
            t.compare(i, close - i + 1, "(@code)") == 0) {
            out->arg_code = true;
        } else if (close == std::string::npos || out->condition ||
                   !parse_int(t.c_str() + i + 1, close - i - 1, &out->arg)) {
            *err = "malformed argument, expected name(<int>) or name(@code)";
            return false;
        }
        out->arg_set = true;
        i = close + 1;
    }
    if (i == t.size()) {
        out->op = negate ? Rule::Zero : Rule::NonZero;
        return true;
    }
    if (negate || out->condition) {
        *err = "'!' and 'cond:' cannot be combined with a comparison";
        return false;
    }
    struct OpName {
        const char *s;
        Rule::Op op;
    };
    static const OpName ops[] = {{"==", Rule::Eq}, {"!=", Rule::Ne}, {"<=", Rule::Le},
                                 {">=", Rule::Ge}, {"<", Rule::Lt},  {">", Rule::Gt}};
    for (const OpName &o : ops) {
        size_t n = std::strlen(o.s);
        if (t.compare(i, n, o.s) == 0) {
            if (!parse_int(t.c_str() + i + n, t.size() - i - n, &out->value)) {
                *err = "expected an integer after the comparison";
                return false;
            }
            out->op = o.op;
            return true;
        }
    }
    *err = "expected a comparison (== != < <= > >=) or the end";
    return false;
}

/* ---- sources ---------------------------------------------------------------------------- */

SourceSet::~SourceSet() {
    for (Doc &d : docs_)
        cJSON_Delete(d.root);
    for (Doc &d : patches_)
        cJSON_Delete(d.root);
}

void SourceSet::add(const std::string &profile, const std::string &id, const std::string &origin,
                    cJSON *root) {
    for (Doc &d : docs_) {
        if (d.profile == profile && d.id == id) {
            cJSON_Delete(d.root);
            d.root = root;
            d.origin = origin;
            return;
        }
    }
    docs_.push_back(Doc{profile, id, origin, root});
}

void SourceSet::add_patch(const std::string &id, const std::string &origin, cJSON *root) {
    patches_.push_back(Doc{std::string(), id, origin, root});
}

bool SourceSet::add_text(const std::string &profile, const std::string &id,
                         const std::string &origin, const char *text, size_t len,
                         std::vector<Diag> *diags) {
    std::string err;
    cJSON *root = json::parse(text, len, origin.c_str(), &err);
    if (root && !cJSON_IsObject(root)) {
        cJSON_Delete(root);
        if (diags)
            diags->push_back(Diag{DiagCode::Type, origin, "$", "expected an object"});
        return false;
    }
    if (!root) {
        if (diags)
            diags->push_back(Diag{DiagCode::Parse, origin, "$", err});
        return false;
    }
    add(profile, id, origin, root);
    return true;
}

bool SourceSet::add_embedded(std::vector<Diag> *diags) {
    bool ok = true;
    for (const embedded::File *f = embedded::kFiles; f->path; ++f) {
        const char *p = f->path;
        if (!starts_with(p, "screens/"))
            continue;
        const char *prof = p + 8;
        const char *slash = std::strchr(prof, '/');
        size_t plen = std::strlen(p);
        if (!slash || std::strchr(slash + 1, '/') || plen < 5 ||
            std::strcmp(p + plen - 5, ".json") != 0)
            continue;
        std::string profile(prof, static_cast<size_t>(slash - prof));
        std::string id(slash + 1, std::strlen(slash + 1) - 5);
        ok =
            add_text(profile, id, p, reinterpret_cast<const char *>(f->data), *f->len, diags) && ok;
    }
    return ok;
}

const SourceSet::Doc *SourceSet::find(const std::string &profile, const std::string &id) const {
    for (const Doc &d : docs_)
        if (d.profile == profile && d.id == id)
            return &d;
    return nullptr;
}

std::vector<std::string> SourceSet::ids(const std::string &profile) const {
    std::vector<std::string> out;
    for (const Doc &d : docs_)
        if (d.profile == profile)
            out.push_back(d.id);
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<std::string> SourceSet::profiles() const {
    std::set<std::string> s;
    for (const Doc &d : docs_)
        s.insert(d.profile);
    return std::vector<std::string>(s.begin(), s.end());
}

/* ---- compiler --------------------------------------------------------------------------- */

namespace {

struct Layer {
    std::string origin;
    const cJSON *root;
};

struct Seg {
    std::string key; /* empty: array index */
    int index;
};

class Compiler {
public:
    Compiler(const CompileOptions &opt, std::vector<Diag> *diags, const std::vector<Layer> &layers)
        : opt_(opt), diags_(diags), layers_(layers) {}

    bool ok() const { return ok_; }
    std::unique_ptr<Screen> run(const cJSON *root, const std::string &profile,
                                const std::string &id);

private:
    /* path handling */
    struct Scope {
        Compiler &c;
        Scope(Compiler &cc, const char *key) : c(cc) { c.path_.push_back(Seg{key, -1}); }
        Scope(Compiler &cc, int i) : c(cc) { c.path_.push_back(Seg{std::string(), i}); }
        ~Scope() { c.path_.pop_back(); }
    };

    std::string path_str() const;
    std::string origin_for() const;
    void error(DiagCode code, const char *fmt, ...)
#if defined(__GNUC__)
        __attribute__((format(printf, 3, 4)))
#endif
        ;

    /* generic readers; each reports at the member's path */
    bool expect_object(const cJSON *v);
    void check_keys(const cJSON *obj, const char *const *allowed);
    const cJSON *member(const cJSON *obj, const char *key, bool required);
    bool get_string(const cJSON *obj, const char *key, bool required, std::string *out);
    bool get_int(const cJSON *obj, const char *key, bool required, int32_t *out);
    bool get_bool(const cJSON *obj, const char *key, bool required, bool *out);
    bool get_ints(const cJSON *obj, const char *key, bool required, int n, int32_t *out);

    /* parts */
    void collect_names(const cJSON *nodes, const cJSON *regions);
    void parse_match(const cJSON *v);
    bool parse_element_sel(const cJSON *v, ElementSel *out);
    bool parse_code(const cJSON *v, CodeMatch *out);
    bool parse_window(const cJSON *obj, WindowRef *out);
    void parse_node(const cJSON *v, Node &n, int self);
    void parse_bind(const cJSON *v, Node &n, int self);
    void parse_focus_rect(const cJSON *v, FocusRect *out);
    void parse_glyph(const cJSON *v, Glyph *out);
    bool parse_activation(const cJSON *v, Activation *out, bool allow_seq = true);
    bool parse_act_string(const char *s, Activation *out);
    bool resolve_edge(const char *s, Edge *out);
    bool parse_edge(const cJSON *v, Edge *out);
    void parse_entry(const cJSON *v, Entry *out);
    void parse_back(const cJSON *v, Back *out);
    bool parse_rule_value(const cJSON *v, Rule *out);
    void parse_regions(const cJSON *v);
    void parse_value_query(Node &n, NodeType eff);
    void parse_osk(const cJSON *v, Node &n, NodeType eff);
    void parse_bindings(const cJSON *v, std::vector<Binding> *out);
    void parse_text_scroll(const cJSON *v);
    void parse_ignore(const cJSON *v);
    void parse_guards(const cJSON *v);
    int node_ref(const cJSON *v); /* string naming a node; -1 + diagnostic otherwise */
    void link();

    const CompileOptions &opt_;
    std::vector<Diag> *diags_;
    const std::vector<Layer> &layers_;
    std::vector<Seg> path_;
    bool ok_ = true;
    Screen *s_ = nullptr;
};

std::string Compiler::path_str() const {
    std::string p = "$";
    for (const Seg &s : path_)
        p = s.key.empty() ? json::index(p, s.index) : json::member(p, s.key.c_str());
    return p;
}

/* Which layer supplied the merged value at the current path. Merge patches descend into objects
 * only; any other value (array, scalar, null) replaces what lies below it, and an object
 * replaces a lower non-object. So the owner is the most-derived layer that either holds the full
 * path or holds a surviving non-object value on a prefix of it. When no layer has it at all, the
 * most-derived file is blamed (that is where it would be added). */
std::string Compiler::origin_for() const {
    if (layers_.empty())
        return std::string("?");
    size_t reach = 0; /* deepest prefix at which a more-derived layer holds an object */
    for (size_t li = layers_.size(); li-- > 0;) {
        const cJSON *v = layers_[li].root;
        size_t depth = 0;
        bool owner = true;
        for (const Seg &s : path_) {
            if (!cJSON_IsObject(v)) {
                /* This layer's value replaces everything below, unless a more-derived layer
                   put an object here (which then replaced this value). */
                owner = depth > reach || depth == 0;
                break;
            }
            const cJSON *next =
                s.key.empty() ? nullptr : cJSON_GetObjectItemCaseSensitive(v, s.key.c_str());
            if (!next) {
                owner = false;
                break;
            }
            v = next;
            ++depth;
        }
        if (owner)
            return layers_[li].origin;
        if (depth > reach)
            reach = depth;
    }
    return layers_.back().origin;
}

void Compiler::error(DiagCode code, const char *fmt, ...) {
    ok_ = false;
    if (!diags_)
        return;
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    diags_->push_back(Diag{code, origin_for(), path_str(), buf});
}

bool Compiler::expect_object(const cJSON *v) {
    if (cJSON_IsObject(v))
        return true;
    error(DiagCode::Type, "expected an object, got %s", json::type_name(v));
    return false;
}

void Compiler::check_keys(const cJSON *obj, const char *const *allowed) {
    for (const cJSON *m = obj->child; m; m = m->next) {
        const char *k = m->string;
        if (k[0] == '_' || !std::strcmp(k, "$comment") || !std::strcmp(k, "description"))
            continue;
        bool found = false;
        for (const char *const *a = allowed; *a && !found; ++a)
            found = !std::strcmp(*a, k);
        if (!found) {
            Scope sc(*this, k);
            error(DiagCode::UnknownKey, "unknown key '%s'", k);
        }
    }
}

const cJSON *Compiler::member(const cJSON *obj, const char *key, bool required) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!v && required) {
        Scope sc(*this, key);
        error(DiagCode::Missing, "required");
    }
    return v;
}

bool Compiler::get_string(const cJSON *obj, const char *key, bool required, std::string *out) {
    const cJSON *v = member(obj, key, required);
    if (!v)
        return false;
    Scope sc(*this, key);
    if (!cJSON_IsString(v)) {
        error(DiagCode::Type, "expected a string, got %s", json::type_name(v));
        return false;
    }
    *out = v->valuestring;
    return true;
}

bool Compiler::get_int(const cJSON *obj, const char *key, bool required, int32_t *out) {
    const cJSON *v = member(obj, key, required);
    if (!v)
        return false;
    Scope sc(*this, key);
    if (!cJSON_IsNumber(v) || v->valuedouble != static_cast<double>(v->valueint)) {
        error(DiagCode::Type, "expected an integer, got %s", json::type_name(v));
        return false;
    }
    *out = v->valueint;
    return true;
}

bool Compiler::get_bool(const cJSON *obj, const char *key, bool required, bool *out) {
    const cJSON *v = member(obj, key, required);
    if (!v)
        return false;
    Scope sc(*this, key);
    if (!cJSON_IsBool(v)) {
        error(DiagCode::Type, "expected true or false, got %s", json::type_name(v));
        return false;
    }
    *out = cJSON_IsTrue(v);
    return true;
}

bool Compiler::get_ints(const cJSON *obj, const char *key, bool required, int n, int32_t *out) {
    const cJSON *v = member(obj, key, required);
    if (!v)
        return false;
    Scope sc(*this, key);
    if (!cJSON_IsArray(v) || cJSON_GetArraySize(v) != n) {
        error(DiagCode::Type, "expected an array of %d integers", n);
        return false;
    }
    int i = 0;
    for (const cJSON *e = v->child; e; e = e->next, ++i) {
        if (!cJSON_IsNumber(e) || e->valuedouble != static_cast<double>(e->valueint)) {
            Scope si(*this, i);
            error(DiagCode::Type, "expected an integer, got %s", json::type_name(e));
            return false;
        }
        out[i] = e->valueint;
    }
    return true;
}

int Compiler::node_ref(const cJSON *v) {
    if (!cJSON_IsString(v)) {
        error(DiagCode::Type, "expected a node name, got %s", json::type_name(v));
        return -1;
    }
    int i = s_->node_index(v->valuestring);
    if (i < 0) {
        if (s_->region_index(v->valuestring) >= 0)
            error(DiagCode::WrongRefKind, "'%s' is a region, not a node", v->valuestring);
        else
            error(DiagCode::UnknownRef, "unknown node '%s'", v->valuestring);
    }
    return i;
}

/* Pass 1: node and region names, node types (edges need them to resolve). */
void Compiler::collect_names(const cJSON *nodes, const cJSON *regions) {
    if (cJSON_IsObject(nodes)) {
        Scope sc(*this, "nodes");
        for (const cJSON *m = nodes->child; m; m = m->next) {
            if (m->string[0] == '_' || !std::strcmp(m->string, "$comment"))
                continue;
            Node n;
            n.id = m->string;
            {
                Scope sn(*this, m->string);
                n.path = path_str();
                n.origin = origin_for();
                if (!valid_name(n.id))
                    error(DiagCode::BadValue, "node names are [a-z][a-z0-9_]*");
                const cJSON *t =
                    cJSON_IsObject(m) ? cJSON_GetObjectItemCaseSensitive(m, "type") : nullptr;
                if (cJSON_IsString(t)) {
                    for (int k = 0; k < 6; ++k)
                        if (!std::strcmp(t->valuestring, kNodeTypeNames[k]))
                            n.type = static_cast<NodeType>(k);
                }
            }
            s_->nodes.push_back(std::move(n));
        }
    }
    if (cJSON_IsArray(regions)) {
        Scope sc(*this, "regions");
        int i = 0;
        for (const cJSON *r = regions->child; r; r = r->next, ++i) {
            Region reg;
            const cJSON *id =
                cJSON_IsObject(r) ? cJSON_GetObjectItemCaseSensitive(r, "id") : nullptr;
            if (cJSON_IsString(id)) {
                reg.id = id->valuestring;
                Scope si(*this, i);
                Scope sk(*this, "id");
                if (!valid_name(reg.id))
                    error(DiagCode::BadValue, "region names are [a-z][a-z0-9_]*");
                else if (s_->node_index(reg.id.c_str()) >= 0)
                    error(DiagCode::Duplicate, "'%s' is already a node name", reg.id.c_str());
                else if (s_->region_index(reg.id.c_str()) >= 0)
                    error(DiagCode::Duplicate, "duplicate region '%s'", reg.id.c_str());
            }
            s_->regions.push_back(std::move(reg));
        }
    }
}

bool Compiler::parse_code(const cJSON *v, CodeMatch *out) {
    out->set = true;
    if (cJSON_IsNumber(v)) {
        if (v->valuedouble != static_cast<double>(v->valueint) || v->valueint == -1) {
            error(DiagCode::BadValue, "expected an event code (an integer other than -1)");
            return false;
        }
        out->lo = out->hi = v->valueint;
        return true;
    }
    if (cJSON_IsString(v)) {
        if (!starts_with(v->valuestring, "key:") || !v->valuestring[4]) {
            error(DiagCode::BadValue, "expected an integer, \"key:<name>\" or {from, to}");
            return false;
        }
        out->key = v->valuestring + 4;
        out->lo = out->hi = -1;
        if (opt_.resolve_key) {
            int32_t k = opt_.resolve_key(opt_.user, out->key.c_str());
            if (k < 0) {
                error(DiagCode::UnknownKeyName, "the host does not know key '%s'",
                      out->key.c_str());
                return false;
            }
            out->lo = out->hi = k;
        }
        return true;
    }
    if (cJSON_IsObject(v)) {
        static const char *const keys[] = {"from", "to", nullptr};
        check_keys(v, keys);
        int32_t from = 0, to = 0;
        bool a = get_int(v, "from", true, &from);
        bool b = get_int(v, "to", true, &to);
        if (!a || !b)
            return false;
        if (from > to || from < 0) {
            error(DiagCode::BadValue, "range needs 0 <= from <= to");
            return false;
        }
        out->lo = from;
        out->hi = to;
        return true;
    }
    error(DiagCode::Type, "expected an integer, \"key:<name>\" or {from, to}, got %s",
          json::type_name(v));
    return false;
}

bool Compiler::parse_window(const cJSON *obj, WindowRef *out) {
    std::string w;
    if (!get_string(obj, "window", false, &w))
        return true;
    if (w == "screen")
        out->kind = WindowRef::Screen;
    else if (w == "any")
        out->kind = WindowRef::Any;
    else if (!w.empty()) {
        out->kind = WindowRef::Tag;
        out->tag = w;
    } else {
        Scope sc(*this, "window");
        error(DiagCode::BadValue, "expected \"screen\", \"any\" or a window tag");
        return false;
    }
    return true;
}

bool Compiler::parse_element_sel(const cJSON *v, ElementSel *out) {
    if (!expect_object(v))
        return false;
    static const char *const keys[] = {"code_enter", "code_exit",  "code_down",
                                       "code_up",    "code_rdown", "code_rup",
                                       "nth",        "window",     nullptr};
    check_keys(v, keys);
    bool ok = parse_window(v, &out->window);
    for (int i = 0; i < kCodeSlots; ++i) {
        const cJSON *c = cJSON_GetObjectItemCaseSensitive(v, kCodeSlotNames[i]);
        if (!c)
            continue;
        Scope sc(*this, kCodeSlotNames[i]);
        ok = parse_code(c, &out->codes[i]) && ok;
    }
    if (!out->any_code()) {
        error(DiagCode::Missing, "an element selector needs at least one code_* member");
        ok = false;
    }
    if (get_int(v, "nth", false, &out->nth) && out->nth < 0) {
        Scope sc(*this, "nth");
        error(DiagCode::BadValue, "nth is 0-based and must be >= 0");
        ok = false;
    }
    return ok;
}

void Compiler::parse_match(const cJSON *v) {
    Scope sc(*this, "match");
    if (!expect_object(v))
        return;
    static const char *const keys[] = {"screen_tag",  "window_tag", "window_size", "conditions",
                                       "has_element", "modal",      nullptr};
    check_keys(v, keys);
    Match &m = s_->match;
    get_string(v, "screen_tag", false, &m.screen_tag);
    get_string(v, "window_tag", false, &m.window_tag);
    int32_t wh[2];
    if (get_ints(v, "window_size", false, 2, wh)) {
        m.window_w = wh[0];
        m.window_h = wh[1];
    }
    bool modal = false;
    if (get_bool(v, "modal", false, &modal))
        m.modal = modal ? 1 : 0;
    if (const cJSON *c = member(v, "conditions", false)) {
        Scope sc2(*this, "conditions");
        if (!cJSON_IsArray(c)) {
            error(DiagCode::Type, "expected an array of condition names");
        } else {
            int i = 0;
            for (const cJSON *e = c->child; e; e = e->next, ++i) {
                Scope si(*this, i);
                if (!cJSON_IsString(e)) {
                    error(DiagCode::Type, "expected a condition name");
                    continue;
                }
                Match::Cond cond;
                const char *name = e->valuestring;
                if (*name == '!') {
                    cond.negate = true;
                    ++name;
                }
                cond.name = name;
                if (cond.name.empty()) {
                    error(DiagCode::BadValue, "empty condition name");
                    continue;
                }
                if (opt_.condition_bit && !opt_.condition_bit(opt_.user, name, &cond.bit))
                    error(DiagCode::UnknownCondition, "condition '%s' is not registered", name);
                m.conditions.push_back(cond);
            }
        }
    }
    if (const cJSON *h = member(v, "has_element", false)) {
        Scope sc2(*this, "has_element");
        if (cJSON_IsArray(h)) {
            int i = 0;
            for (const cJSON *e = h->child; e; e = e->next, ++i) {
                Scope si(*this, i);
                ElementSel sel;
                if (parse_element_sel(e, &sel))
                    m.has_elements.push_back(sel);
            }
        } else {
            ElementSel sel;
            if (parse_element_sel(h, &sel))
                m.has_elements.push_back(sel);
        }
    }
    if (m.screen_tag.empty() && m.window_tag.empty() && m.window_w < 0 && m.conditions.empty() &&
        m.has_elements.empty())
        error(DiagCode::Missing,
              "match needs at least one of screen_tag, window_tag, window_size, conditions, "
              "has_element");
}

bool Compiler::parse_act_string(const char *s, Activation *out) {
    struct Simple {
        const char *name;
        ActKind kind;
    };
    static const Simple simple[] = {{"none", ActKind::None},
                                    {"click", ActKind::Click},
                                    {"right_click", ActKind::RightClick},
                                    {"hold_click", ActKind::HoldClick},
                                    {"open_osk", ActKind::OpenOsk}};
    for (const Simple &sm : simple) {
        size_t n = std::strlen(sm.name);
        if (std::strncmp(s, sm.name, n) != 0)
            continue;
        if (s[n] == '\0') {
            out->kind = sm.kind;
            return true;
        }
        if (s[n] == ':' && (sm.kind == ActKind::Click || sm.kind == ActKind::RightClick ||
                            sm.kind == ActKind::HoldClick)) {
            out->kind = sm.kind;
            int t = s_->node_index(s + n + 1);
            if (t < 0) {
                error(DiagCode::UnknownRef, "unknown node '%s'", s + n + 1);
                return false;
            }
            out->target = t;
            return true;
        }
    }
    if (starts_with(s, "drag:") || starts_with(s, "focus:")) {
        /* drag: press here, move onto <node>'s element, release; focus: move focus to <node> */
        const bool drag = s[0] == 'd';
        const char *name = s + (drag ? 5 : 6);
        int t = s_->node_index(name);
        if (t < 0) {
            error(DiagCode::UnknownRef, "unknown node '%s'", name);
            return false;
        }
        out->kind = drag ? ActKind::Drag : ActKind::Focus;
        out->target = t;
        return true;
    }
    struct Prefixed {
        const char *prefix;
        ActKind kind;
    };
    static const Prefixed prefixed[] = {{"key:", ActKind::Key},
                                        {"host:", ActKind::Host},
                                        {"cmd:", ActKind::Cmd},
                                        {"lib:", ActKind::Lib},
                                        {"menu:", ActKind::Menu}};
    for (const Prefixed &p : prefixed) {
        if (!starts_with(s, p.prefix))
            continue;
        const char *arg = s + std::strlen(p.prefix);
        if (!*arg) {
            error(DiagCode::BadValue, "'%s' needs an argument", p.prefix);
            return false;
        }
        out->kind = p.kind;
        out->arg = arg;
        if (p.kind == ActKind::Key && opt_.resolve_key) {
            out->key = opt_.resolve_key(opt_.user, arg);
            if (out->key < 0) {
                error(DiagCode::UnknownKeyName, "the host does not know key '%s'", arg);
                return false;
            }
        }
        return true;
    }
    error(DiagCode::BadValue,
          "unknown activation '%s' (click[:node], right_click[:node], hold_click[:node], "
          "drag:<node>, focus:<node>, key:<k>, host:<a>, cmd:<c>, lib:<v>, menu:<query>, open_osk, "
          "none, or an array for a "
          "sequence)",
          s);
    return false;
}

bool Compiler::parse_activation(const cJSON *v, Activation *out, bool allow_seq) {
    *out = Activation();
    if (cJSON_IsString(v))
        return parse_act_string(v->valuestring, out);
    if (cJSON_IsArray(v)) {
        if (!allow_seq) {
            error(DiagCode::BadValue, "sequences cannot nest");
            return false;
        }
        out->kind = ActKind::Seq;
        int i = 0;
        bool ok = true;
        for (const cJSON *e = v->child; e; e = e->next, ++i) {
            Scope si(*this, i);
            Activation step;
            if (parse_activation(e, &step, false))
                out->seq.push_back(std::move(step));
            else
                ok = false;
        }
        if (out->seq.empty() && ok) {
            error(DiagCode::BadValue, "empty sequence");
            ok = false;
        }
        return ok;
    }
    if (cJSON_IsObject(v) && member(v, "if", false)) {
        /* {"if": rule, "then": act, "else": act}: chosen when it runs; a rule without "(n)"
           is asked with the focused item's identity (0 off lists) */
        static const char *const keys[] = {"if", "then", "else", nullptr};
        check_keys(v, keys);
        out->kind = ActKind::If;
        out->seq.resize(2);
        bool ok;
        {
            Scope si(*this, "if");
            ok = parse_rule_value(member(v, "if", false), &out->rule);
        }
        const char *const branch[2] = {"then", "else"};
        for (int b = 0; b < 2; ++b) {
            const cJSON *a = member(v, branch[b], b == 0);
            if (!a) {
                ok = ok && b == 1;
                continue;
            }
            Scope sb(*this, branch[b]);
            ok = parse_activation(a, &out->seq[static_cast<size_t>(b)], allow_seq) && ok;
        }
        return ok;
    }
    if (cJSON_IsObject(v)) {
        static const char *const keys[] = {"do", "label", nullptr};
        check_keys(v, keys);
        std::string label;
        get_string(v, "label", false, &label);
        const cJSON *d = member(v, "do", true);
        if (!d)
            return false;
        bool ok;
        {
            Scope sd(*this, "do");
            if (cJSON_IsObject(d)) {
                error(DiagCode::Type, "expected a string or an array");
                return false;
            }
            ok = parse_activation(d, out, allow_seq);
        }
        out->label = label;
        return ok;
    }
    error(DiagCode::Type,
          "expected an activation string, array, {do, label} or {if, then, else}, got %s",
          json::type_name(v));
    return false;
}

bool Compiler::resolve_edge(const char *s, Edge *out) {
    *out = Edge();
    out->text = s;
    std::string name;
    if (!parse_edge_syntax(s, &out->kind, &name, &out->arg)) {
        error(DiagCode::BadValue,
              "malformed edge '%s' (node, list[i], list@memory, list@nearest, region@memory, "
              "edge, wrap, scroll, adjust:+n, adjust:-n, exit:node, computed)",
              s);
        out->kind = EdgeKind::None;
        return false;
    }
    if (name.empty())
        return true;
    int node = s_->node_index(name.c_str());
    int region = s_->region_index(name.c_str());
    switch (out->kind) {
    case EdgeKind::ListMemory:
        if (region >= 0) {
            out->kind = EdgeKind::RegionMemory;
            out->target = region;
            return true;
        }
        /* fallthrough */
    case EdgeKind::ListNearest:
    case EdgeKind::ListIndex:
        if (node < 0) {
            error(DiagCode::UnknownRef, "unknown %s '%s'",
                  out->kind == EdgeKind::ListMemory ? "list or region" : "list", name.c_str());
            return false;
        }
        if (!s_->nodes[static_cast<size_t>(node)].is_list()) {
            error(DiagCode::WrongRefKind, "'%s' is not a list", name.c_str());
            return false;
        }
        out->target = node;
        return true;
    default:
        break;
    }
    if (node < 0) {
        if (region >= 0)
            error(DiagCode::WrongRefKind, "'%s' is a region; use '%s@memory'", name.c_str(),
                  name.c_str());
        else
            error(DiagCode::UnknownRef, "unknown node '%s'", name.c_str());
        return false;
    }
    out->target = node;
    return true;
}

bool Compiler::parse_edge(const cJSON *v, Edge *out) {
    if (!cJSON_IsString(v)) {
        error(DiagCode::Type, "expected an edge string, got %s", json::type_name(v));
        return false;
    }
    return resolve_edge(v->valuestring, out);
}

void Compiler::parse_focus_rect(const cJSON *v, FocusRect *out) {
    if (!expect_object(v))
        return;
    static const char *const keys[] = {"pad", "element_rect", "window_rect", nullptr};
    check_keys(v, keys);
    int found = 0;
    if (get_ints(v, "pad", false, 4, out->v)) {
        out->kind = FocusRect::Pad;
        ++found;
    }
    if (get_ints(v, "element_rect", false, 4, out->v)) {
        out->kind = FocusRect::ElementRel;
        ++found;
    }
    if (get_ints(v, "window_rect", false, 4, out->v)) {
        out->kind = FocusRect::WindowRel;
        ++found;
    }
    if (found != 1)
        error(DiagCode::BadValue, "focus_rect needs exactly one of pad, element_rect, window_rect");
    else if (out->kind != FocusRect::Pad && (out->v[2] <= 0 || out->v[3] <= 0))
        error(DiagCode::BadValue, "focus_rect width and height must be > 0");
}

void Compiler::parse_glyph(const cJSON *v, Glyph *out) {
    if (!expect_object(v))
        return;
    static const char *const keys[] = {"anchor", "focus", "always", "offset", "reason", nullptr};
    check_keys(v, keys);
    std::string a;
    if (get_string(v, "anchor", true, &a)) {
        bool found = false;
        for (int i = 1; i < static_cast<int>(sizeof kAnchorNames / sizeof *kAnchorNames); ++i) {
            if (a == kAnchorNames[i]) {
                out->anchor = static_cast<Anchor>(i);
                found = true;
            }
        }
        if (!found) {
            Scope sc(*this, "anchor");
            error(DiagCode::BadValue, "unknown anchor '%s'", a.c_str());
        }
    }
    get_string(v, "focus", false, &out->focus);
    get_string(v, "always", false, &out->always);
    int32_t off[2];
    if (get_ints(v, "offset", false, 2, off)) {
        out->dx = off[0];
        out->dy = off[1];
    }
    get_string(v, "reason", false, &out->reason);
    if (out->anchor == Anchor::None && out->reason.empty()) {
        Scope sc(*this, "reason");
        error(DiagCode::Missing, "anchor \"none\" needs a reason");
    }
    if (out->anchor == Anchor::None && (!out->focus.empty() || !out->always.empty()))
        error(DiagCode::BadValue, "anchor \"none\" cannot show a focus or always glyph");
}

void Compiler::parse_bind(const cJSON *v, Node &n, int self) {
    Scope sc(*this, "bind");
    if (!expect_object(v))
        return;
    static const char *const kinds[] = {
        "element",           "region",  "region_list", "scroll_control_of",
        "adjust_control_of", "virtual", nullptr};
    check_keys(v, kinds);
    int count = 0;
    const cJSON *body = nullptr;
    for (int i = 0; kinds[i]; ++i) {
        if (const cJSON *b = cJSON_GetObjectItemCaseSensitive(v, kinds[i])) {
            ++count;
            body = b;
            n.bind.kind = static_cast<BindKind>(i);
        }
    }
    if (count != 1) {
        error(DiagCode::BadValue,
              "bind needs exactly one of element, region, region_list, scroll_control_of, "
              "adjust_control_of, virtual");
        return;
    }
    Bind &b = n.bind;
    Scope sk(*this, bind_kind_name(b.kind));
    switch (b.kind) {
    case BindKind::Element:
        parse_element_sel(body, &b.element);
        break;
    case BindKind::Region: {
        if (!expect_object(body))
            return;
        static const char *const keys[] = {"window", "rect", "require_element", nullptr};
        check_keys(body, keys);
        parse_window(body, &b.window);
        get_bool(body, "require_element", false, &b.require_element);
        int32_t r[4];
        if (get_ints(body, "rect", true, 4, r)) {
            b.rect = fgp_rect{r[0], r[1], r[2], r[3]};
            if (r[2] <= 0 || r[3] <= 0) {
                Scope sr(*this, "rect");
                error(DiagCode::BadValue, "rect width and height must be > 0");
            }
        }
        break;
    }
    case BindKind::RegionList: {
        if (!expect_object(body))
            return;
        static const char *const keys[] = {"window", "origin",      "size", "step",
                                           "count",  "count_query", nullptr};
        check_keys(body, keys);
        parse_window(body, &b.window);
        int32_t o[2] = {0, 0}, sz[2] = {0, 0}, st[2] = {0, 0};
        get_ints(body, "origin", true, 2, o);
        if (get_ints(body, "size", true, 2, sz) && (sz[0] <= 0 || sz[1] <= 0)) {
            Scope sr(*this, "size");
            error(DiagCode::BadValue, "row width and height must be > 0");
        }
        if (get_ints(body, "step", true, 2, st) && st[0] == 0 && st[1] == 0) {
            Scope sr(*this, "step");
            error(DiagCode::BadValue, "step cannot be [0, 0]");
        }
        b.rect = fgp_rect{o[0], o[1], sz[0], sz[1]};
        b.step_x = st[0];
        b.step_y = st[1];
        bool has_count = get_int(body, "count", false, &b.count);
        bool has_query = get_string(body, "count_query", false, &b.count_query);
        if (has_count == has_query)
            error(DiagCode::BadValue, "region_list needs exactly one of count, count_query");
        else if (has_count && b.count < 0) {
            Scope sr(*this, "count");
            error(DiagCode::BadValue, "count must be >= 0");
        }
        if (!has_count)
            b.count = -1;
        break;
    }
    case BindKind::ScrollControlOf:
    case BindKind::AdjustControlOf: {
        if (!expect_object(body))
            return;
        bool scroll = b.kind == BindKind::ScrollControlOf;
        static const char *const skeys[] = {"list", "scrolls", "element", nullptr};
        static const char *const akeys[] = {"node", "role", "element", nullptr};
        check_keys(body, scroll ? skeys : akeys);
        const char *owner_key = scroll ? "list" : "node";
        if (const cJSON *o = member(body, owner_key, true)) {
            Scope so(*this, owner_key);
            b.owner = node_ref(o);
            if (b.owner >= 0) {
                const Node &on = s_->nodes[static_cast<size_t>(b.owner)];
                if (b.owner == self)
                    error(DiagCode::BadValue, "a control cannot control itself");
                else if (scroll && !on.is_list())
                    error(DiagCode::WrongRefKind, "'%s' is not a list", on.id.c_str());
                else if (!scroll && on.type != NodeType::Adjuster &&
                         !(on.is_list() && on.item_type == NodeType::Adjuster))
                    error(DiagCode::WrongRefKind, "'%s' is not an adjuster", on.id.c_str());
            }
        }
        std::string role;
        const char *role_key = scroll ? "scrolls" : "role";
        if (get_string(body, role_key, true, &role)) {
            Scope sr(*this, role_key);
            if (scroll && role == "up")
                b.role = Dir::Up;
            else if (scroll && role == "down")
                b.role = Dir::Down;
            else if (scroll && role == "page_up")
                b.role = Dir::PageUp;
            else if (scroll && role == "page_down")
                b.role = Dir::PageDown;
            else if (!scroll && role == "dec")
                b.role = Dir::Left;
            else if (!scroll && role == "inc")
                b.role = Dir::Right;
            else
                error(DiagCode::BadValue, "unknown %s '%s' (%s)", role_key, role.c_str(),
                      scroll ? "up, down, page_up, page_down" : "inc, dec");
        }
        if (const cJSON *e = member(body, "element", true)) {
            Scope se(*this, "element");
            if (parse_element_sel(e, &b.element) && b.element.has_range()) {
                /* a code range = one control per row, in code order (SPECIAL-style +/- pairs) */
                if (scroll)
                    error(DiagCode::BadValue, "a scroll control is one element, not a range");
                else if (b.owner >= 0 && !s_->nodes[static_cast<size_t>(b.owner)].is_list())
                    error(DiagCode::BadValue,
                          "a range of +/- buttons (one per row) needs a list of adjusters");
            }
        }
        break;
    }
    case BindKind::Virtual: {
        if (!expect_object(body))
            return;
        static const char *const keys[] = {"anchor_node", "offset", "size", nullptr};
        check_keys(body, keys);
        if (const cJSON *a = member(body, "anchor_node", true)) {
            Scope sa(*this, "anchor_node");
            b.anchor_node = node_ref(a);
            if (b.anchor_node == self)
                error(DiagCode::BadValue, "a virtual node cannot anchor to itself");
        }
        int32_t off[2], sz[2];
        if (get_ints(body, "offset", false, 2, off)) {
            b.offset_x = off[0];
            b.offset_y = off[1];
        }
        if (get_ints(body, "size", false, 2, sz)) {
            b.size_w = sz[0];
            b.size_h = sz[1];
        }
        break;
    }
    }
}

void Compiler::parse_node(const cJSON *v, Node &n, int self) {
    if (!expect_object(v))
        return;
    static const char *const keys[] = {
        "type",     "item_type",   "bind",      "focus_rect",     "edges",    "asym",
        "fallback", "activate",    "secondary", "tertiary",       "on_focus", "bindings",
        "glyph",    "commit",      "label",     "empty_fallback", "item_key", "inc",
        "dec",      "value_query", "osk",       "hold_menu",      "describe", "hold_wheel",
        nullptr};
    check_keys(v, keys);

    std::string type;
    if (get_string(v, "type", false, &type)) {
        bool found = false;
        for (int k = 0; k < 6; ++k)
            found = found || type == kNodeTypeNames[k];
        if (!found) {
            Scope st(*this, "type");
            error(DiagCode::BadValue, "unknown node type '%s'", type.c_str());
        }
    }
    std::string item_type;
    if (get_string(v, "item_type", false, &item_type)) {
        Scope st(*this, "item_type");
        bool found = false;
        for (int k = 0; k < 6; ++k) {
            if (item_type == kNodeTypeNames[k] && k != static_cast<int>(NodeType::List)) {
                n.item_type = static_cast<NodeType>(k);
                found = true;
            }
        }
        if (!found)
            error(DiagCode::BadValue, "unknown item type '%s'", item_type.c_str());
        else if (!n.is_list())
            error(DiagCode::BadValue, "item_type is only valid on lists");
    }

    if (const cJSON *b = member(v, "bind", true))
        parse_bind(b, n, self);
    if (n.is_list() && n.bind.kind != BindKind::Element && n.bind.kind != BindKind::RegionList) {
        Scope sb(*this, "bind");
        error(DiagCode::BadValue, "a list binds to element(s) or a region_list");
    }

    if (const cJSON *f = member(v, "focus_rect", false)) {
        Scope sf(*this, "focus_rect");
        parse_focus_rect(f, &n.focus_rect);
    }

    const cJSON *edges = member(v, "edges", false);
    if (!n.focusable()) {
        if (edges) {
            Scope se(*this, "edges");
            error(DiagCode::BadValue, "%s nodes are never focus stops and take no edges",
                  bind_kind_name(n.bind.kind));
        }
    } else if (!edges) {
        Scope se(*this, "edges");
        error(DiagCode::MissingDirection, "a focusable node declares up, down, left and right");
    } else {
        Scope se(*this, "edges");
        if (expect_object(edges)) {
            static const char *const dkeys[] = {"up",      "down",      "left", "right",
                                                "page_up", "page_down", nullptr};
            check_keys(edges, dkeys);
            for (int d = 0; d < kDirCount; ++d) {
                const cJSON *e = cJSON_GetObjectItemCaseSensitive(edges, kDirNames[d]);
                if (!e) {
                    if (d < kNavDirCount) {
                        Scope sd(*this, kDirNames[d]);
                        error(DiagCode::MissingDirection, "direction '%s' is not declared",
                              kDirNames[d]);
                    }
                    continue;
                }
                Scope sd(*this, kDirNames[d]);
                parse_edge(e, &n.edges[d]);
            }
        }
    }

    if (const cJSON *a = member(v, "asym", false)) {
        Scope sa(*this, "asym");
        if (cJSON_IsTrue(a)) {
            n.asym = (1u << kDirCount) - 1;
        } else if (cJSON_IsArray(a)) {
            int i = 0;
            for (const cJSON *e = a->child; e; e = e->next, ++i) {
                Scope si(*this, i);
                bool found = false;
                for (int d = 0; d < kDirCount; ++d) {
                    if (cJSON_IsString(e) && !std::strcmp(e->valuestring, kDirNames[d])) {
                        n.asym |= 1u << d;
                        found = true;
                    }
                }
                if (!found)
                    error(DiagCode::BadValue, "expected a direction name");
            }
        } else {
            error(DiagCode::Type, "expected true or an array of directions");
        }
    }

    if (const cJSON *f = member(v, "fallback", false)) {
        Scope sf(*this, "fallback");
        n.fallback = node_ref(f);
        if (n.fallback == self)
            error(DiagCode::BadValue, "a node cannot be its own fallback");
    }

    /* Default activation by type. */
    NodeType eff = n.is_list() ? n.item_type : n.type;
    if (eff == NodeType::Info || eff == NodeType::Adjuster || !n.focusable())
        n.activate.kind = ActKind::None;
    else if (eff == NodeType::TextField)
        n.activate.kind = ActKind::OpenOsk;
    else
        n.activate.kind = ActKind::Click;
    if (eff == NodeType::TextField && n.focusable())
        n.secondary.kind = ActKind::OpenOsk; /* A or X opens the keyboard (UX §3.2) */
    struct ActField {
        const char *key;
        Activation *dst;
    };
    const ActField acts[] = {{"activate", &n.activate}, {"secondary", &n.secondary},
                             {"tertiary", &n.tertiary}, {"on_focus", &n.on_focus},
                             {"inc", &n.inc},           {"dec", &n.dec}};
    for (const ActField &af : acts) {
        if (const cJSON *a = member(v, af.key, false)) {
            Scope sa(*this, af.key);
            parse_activation(a, af.dst);
            bool adj_field = af.dst == &n.inc || af.dst == &n.dec;
            if (adj_field && eff != NodeType::Adjuster)
                error(DiagCode::BadValue, "only adjusters take inc/dec");
        }
    }

    if (const cJSON *b = member(v, "bindings", false)) {
        Scope sb(*this, "bindings");
        parse_bindings(b, &n.bindings);
    }
    if (const cJSON *hm = member(v, "hold_menu", false)) {
        Scope sh(*this, "hold_menu");
        if (expect_object(hm)) {
            static const char *const hkeys[] = {"prepare",      "prepare_when", "restore",
                                                "restore_when", "highlight",    nullptr};
            check_keys(hm, hkeys);
            n.hold_menu.on = true;
            if (const cJSON *a = member(hm, "prepare", false)) {
                Scope sa(*this, "prepare");
                parse_activation(a, &n.hold_menu.prepare);
            }
            if (const cJSON *a = member(hm, "restore", false)) {
                Scope sa(*this, "restore");
                parse_activation(a, &n.hold_menu.restore);
            }
            if (const cJSON *r = member(hm, "prepare_when", false)) {
                Scope sr(*this, "prepare_when");
                parse_rule_value(r, &n.hold_menu.prepare_when);
            }
            if (const cJSON *r = member(hm, "restore_when", false)) {
                Scope sr(*this, "restore_when");
                parse_rule_value(r, &n.hold_menu.restore_when);
            }
            get_string(hm, "highlight", false, &n.hold_menu.highlight);
            if (!n.focusable() || eff == NodeType::Adjuster || eff == NodeType::Info)
                error(DiagCode::BadValue, "hold_menu needs a clickable focus stop");
        }
    }
    if (const cJSON *hw = member(v, "hold_wheel", false)) {
        Scope sh(*this, "hold_wheel");
        if (expect_object(hw)) {
            static const char *const wkeys[] = {"wheel", "name_query", "label", "verbs", nullptr};
            check_keys(hw, wkeys);
            n.hold_wheel.on = true;
            get_string(hw, "wheel", true, &n.hold_wheel.wheel);
            get_string(hw, "name_query", false, &n.hold_wheel.name_query);
            get_string(hw, "label", false, &n.hold_wheel.label);
            const cJSON *vs = member(hw, "verbs", true);
            if (vs) {
                Scope sv(*this, "verbs");
                if (expect_object(vs)) {
                    for (const cJSON *m = vs->child; m; m = m->next) {
                        Scope sm(*this, m->string);
                        if (!expect_object(m))
                            continue;
                        static const char *const vkeys[] = {"when", "do", nullptr};
                        check_keys(m, vkeys);
                        Node::WheelVerb wv;
                        wv.id = m->string;
                        if (const cJSON *r = member(m, "when", false)) {
                            Scope sr(*this, "when");
                            wv.has_when = parse_rule_value(r, &wv.when);
                        }
                        const cJSON *d = member(m, "do", true);
                        if (!d)
                            continue;
                        Scope sd(*this, "do");
                        if (parse_activation(d, &wv.act))
                            n.hold_wheel.verbs.push_back(std::move(wv));
                    }
                }
            }
            if (!n.focusable() || eff == NodeType::Adjuster || eff == NodeType::Info ||
                n.bind.kind != BindKind::Element)
                error(DiagCode::BadValue, "hold_wheel needs a focus stop bound to an element");
        }
    }
    if (const cJSON *g = member(v, "glyph", false)) {
        Scope sg(*this, "glyph");
        parse_glyph(g, &n.glyph);
    }
    get_bool(v, "commit", false, &n.commit);
    get_string(v, "label", false, &n.label);
    get_string(v, "item_key", false, &n.item_key);
    if (get_string(v, "describe", false, &n.describe)) {
        Scope sd(*this, "describe");
        if (!n.focusable() ||
            (n.bind.kind != BindKind::Element && n.bind.kind != BindKind::RegionList))
            error(DiagCode::BadValue, "describe needs a focus stop bound to an element or rows");
        else if (n.describe.empty())
            error(DiagCode::BadValue, "describe needs a query name");
    }
    if (get_string(v, "value_query", false, &n.value_query)) {
        Scope sq(*this, "value_query");
        parse_value_query(n, eff);
    }
    if (const cJSON *o = member(v, "osk", false)) {
        Scope so(*this, "osk");
        parse_osk(o, n, eff);
    }
    if (const cJSON *e = member(v, "empty_fallback", false)) {
        Scope se(*this, "empty_fallback");
        if (!n.is_list())
            error(DiagCode::BadValue, "empty_fallback is only valid on lists");
        else if (parse_edge(e, &n.empty_fallback) && n.empty_fallback.target == self &&
                 n.empty_fallback.kind != EdgeKind::RegionMemory)
            error(DiagCode::BadValue, "a list cannot fall back to itself");
    }
    if (!n.is_list()) {
        if (!n.item_key.empty()) {
            Scope sk(*this, "item_key");
            error(DiagCode::BadValue, "item_key is only valid on lists");
        }
    }
    if (n.commit && !n.focusable()) {
        Scope sk(*this, "commit");
        error(DiagCode::BadValue, "only focusable nodes can be the commit node");
    }
}

/* "name", "name(arg)" or "lib:<node>" (library-drawn screens answer their own values). */
void Compiler::parse_value_query(Node &n, NodeType eff) {
    if (eff != NodeType::Adjuster) {
        error(DiagCode::BadValue, "value_query is only valid on adjusters (or lists of them)");
        return;
    }
    const std::string &q = n.value_query;
    if (q.compare(0, 4, "lib:") == 0) {
        if (q.size() == 4)
            error(DiagCode::BadValue, "'lib:' needs a node name");
        return;
    }
    Rule r;
    std::string err;
    if (!parse_rule(q.c_str(), &r, &err) || r.condition || r.op != Rule::NonZero) {
        error(DiagCode::BadValue,
              "malformed value_query '%s' (expected a host query name, name(arg) or lib:<node>)",
              q.c_str());
        return;
    }
    const size_t paren = q.find('(');
    n.value_arg_set = paren != std::string::npos;
    n.value_arg = r.arg;
    n.value_query = r.name;
}

void Compiler::parse_osk(const cJSON *v, Node &n, NodeType eff) {
    if (eff != NodeType::TextField) {
        error(DiagCode::BadValue, "osk is only valid on text fields (or lists of them)");
        return;
    }
    if (!expect_object(v))
        return;
    static const char *const keys[] = {"charset", "max_len", "auto_open", nullptr};
    check_keys(v, keys);
    std::string cs;
    if (get_string(v, "charset", false, &cs)) {
        Scope sc(*this, "charset");
        if (cs == "text")
            n.osk.charset = OskSpec::Text;
        else if (cs == "name")
            n.osk.charset = OskSpec::Name;
        else if (cs == "digits")
            n.osk.charset = OskSpec::Digits;
        else
            error(DiagCode::BadValue, "unknown charset '%s' (text, name, digits)", cs.c_str());
    }
    if (get_int(v, "max_len", false, &n.osk.max_len) && n.osk.max_len < 1) {
        Scope sm(*this, "max_len");
        error(DiagCode::BadValue, "max_len must be at least 1");
    }
    get_bool(v, "auto_open", false, &n.osk.auto_open);
}

bool Compiler::parse_rule_value(const cJSON *v, Rule *out) {
    if (!cJSON_IsString(v)) {
        error(DiagCode::Type, "expected a query expression, got %s", json::type_name(v));
        return false;
    }
    std::string err;
    if (!parse_rule(v->valuestring, out, &err)) {
        error(DiagCode::BadValue, "malformed rule '%s': %s", v->valuestring, err.c_str());
        return false;
    }
    if (out->condition && opt_.condition_bit &&
        !opt_.condition_bit(opt_.user, out->name.c_str(), &out->bit)) {
        error(DiagCode::UnknownCondition, "condition '%s' is not registered", out->name.c_str());
        return false;
    }
    return true;
}

static bool entry_target_ok(const Edge &e) {
    return e.kind == EdgeKind::Node || e.kind == EdgeKind::ListIndex ||
           e.kind == EdgeKind::ListMemory || e.kind == EdgeKind::RegionMemory;
}

void Compiler::parse_entry(const cJSON *v, Entry *out) {
    if (cJSON_IsString(v)) {
        const char *s = v->valuestring;
        if (starts_with(s, "memory|")) {
            out->kind = Entry::Memory;
            s += 7;
        } else {
            out->kind = Entry::Fixed;
        }
        if (resolve_edge(s, &out->target) && !entry_target_ok(out->target))
            error(DiagCode::BadValue, "an entry names a node, list[i], list@memory or "
                                      "region@memory");
        return;
    }
    if (!expect_object(v))
        return;
    static const char *const keys[] = {"fixed", "memory", "key", "rule", "then", "else", nullptr};
    check_keys(v, keys);
    bool has_fixed = member(v, "fixed", false) != nullptr;
    bool has_memory = member(v, "memory", false) != nullptr;
    bool has_rule = member(v, "rule", false) != nullptr;
    if (has_fixed + has_memory + has_rule != 1) {
        error(DiagCode::BadValue, "entry needs exactly one of fixed, memory, rule");
        return;
    }
    if (has_rule) {
        out->kind = Entry::RuleKind;
        {
            Scope sr(*this, "rule");
            parse_rule_value(cJSON_GetObjectItemCaseSensitive(v, "rule"), &out->rule);
        }
        const char *branches[] = {"then", "else"};
        for (const char *br : branches) {
            const cJSON *b = member(v, br, true);
            if (!b)
                continue;
            Scope sb(*this, br);
            std::unique_ptr<Entry> e(new Entry());
            parse_entry(b, e.get());
            (br[0] == 't' ? out->then_entry : out->else_entry) = std::move(e);
        }
        return;
    }
    if (member(v, "then", false) || member(v, "else", false))
        error(DiagCode::BadValue, "then/else only go with rule");
    const char *key = has_fixed ? "fixed" : "memory";
    out->kind = has_fixed ? Entry::Fixed : Entry::Memory;
    std::string target;
    if (get_string(v, key, true, &target)) {
        Scope sk(*this, key);
        if (resolve_edge(target.c_str(), &out->target) && !entry_target_ok(out->target))
            error(DiagCode::BadValue, "an entry names a node, list[i], list@memory or "
                                      "region@memory");
    }
    if (get_string(v, "key", false, &out->memory_key) && has_fixed) {
        Scope sk(*this, "key");
        error(DiagCode::BadValue, "a memory key only applies to memory entries");
    }
}

void Compiler::parse_back(const cJSON *v, Back *out) {
    if (cJSON_IsString(v)) {
        const char *s = v->valuestring;
        if (!std::strcmp(s, "edge")) {
            out->kind = Back::Bump;
        } else if (starts_with(s, "focus:")) {
            out->kind = Back::Focus;
            if (resolve_edge(s + 6, &out->focus) && !entry_target_ok(out->focus))
                error(DiagCode::BadValue, "focus: names a node, list[i], list@memory or "
                                          "region@memory");
        } else if (starts_with(s, "key:") || starts_with(s, "host:") || starts_with(s, "cmd:") ||
                   starts_with(s, "lib:")) {
            out->kind = Back::Act;
            parse_act_string(s, &out->act);
        } else {
            out->kind = Back::ActivateNode;
            out->node = node_ref(v);
        }
        return;
    }
    if (!expect_object(v))
        return;
    static const char *const keys[] = {"rule", "then", "else", nullptr};
    check_keys(v, keys);
    out->kind = Back::RuleKind;
    if (const cJSON *r = member(v, "rule", true)) {
        Scope sr(*this, "rule");
        parse_rule_value(r, &out->rule);
    }
    const char *branches[] = {"then", "else"};
    for (const char *br : branches) {
        const cJSON *b = member(v, br, true);
        if (!b)
            continue;
        Scope sb(*this, br);
        std::unique_ptr<Back> e(new Back());
        parse_back(b, e.get());
        (br[0] == 't' ? out->then_back : out->else_back) = std::move(e);
    }
}

void Compiler::parse_regions(const cJSON *v) {
    Scope sc(*this, "regions");
    if (!cJSON_IsArray(v)) {
        error(DiagCode::Type, "expected an array of regions");
        return;
    }
    int i = 0;
    for (const cJSON *r = v->child; r; r = r->next, ++i) {
        Scope si(*this, i);
        Region &reg = s_->regions[static_cast<size_t>(i)];
        if (!expect_object(r))
            continue;
        static const char *const keys[] = {"id", "nodes", "entry", "tab", nullptr};
        check_keys(r, keys);
        std::string id;
        get_string(r, "id", true, &id);
        if (const cJSON *ns = member(r, "nodes", true)) {
            Scope sn(*this, "nodes");
            if (!cJSON_IsArray(ns) || !ns->child) {
                error(DiagCode::Type, "expected a non-empty array of node names");
            } else {
                int j = 0;
                for (const cJSON *e = ns->child; e; e = e->next, ++j) {
                    Scope sj(*this, j);
                    int ni = node_ref(e);
                    if (ni < 0)
                        continue;
                    Node &n = s_->nodes[static_cast<size_t>(ni)];
                    if (!n.focusable()) {
                        error(DiagCode::BadValue, "'%s' is not a focus stop", n.id.c_str());
                    } else if (n.region >= 0) {
                        error(DiagCode::Duplicate, "'%s' is already in region '%s'", n.id.c_str(),
                              s_->regions[static_cast<size_t>(n.region)].id.c_str());
                    } else {
                        n.region = i;
                        reg.nodes.push_back(ni);
                    }
                }
            }
        }
        if (const cJSON *e = member(r, "entry", false)) {
            Scope se(*this, "entry");
            reg.entry = node_ref(e);
            if (reg.entry >= 0 &&
                std::find(reg.nodes.begin(), reg.nodes.end(), reg.entry) == reg.nodes.end())
                error(DiagCode::BadValue, "the entry node must be one of the region's nodes");
        } else if (!reg.nodes.empty()) {
            reg.entry = reg.nodes.front();
        }
        if (const cJSON *t = member(r, "tab", false)) {
            Scope st(*this, "tab");
            reg.tab = node_ref(t);
            if (reg.tab >= 0) {
                const Node &tn = s_->nodes[static_cast<size_t>(reg.tab)];
                if (!tn.focusable() || tn.is_list())
                    error(DiagCode::BadValue,
                          "a tab is a plain focus stop (its A shows the region's content); '%s' "
                          "is not",
                          tn.id.c_str());
                for (int k = 0; k < i; ++k)
                    if (s_->regions[static_cast<size_t>(k)].tab == reg.tab)
                        error(DiagCode::Duplicate, "'%s' is already the tab of region '%s'",
                              tn.id.c_str(), s_->regions[static_cast<size_t>(k)].id.c_str());
            }
        }
    }
}

void Compiler::parse_text_scroll(const cJSON *v) {
    Scope st(*this, "text_scroll");
    if (!cJSON_IsObject(v)) {
        error(DiagCode::Type, "expected an object, got %s", json::type_name(v));
        return;
    }
    static const char *const keys[] = {"up", "down", "label", nullptr};
    check_keys(v, keys);
    TextScroll &t = s_->text_scroll;
    get_string(v, "label", false, &t.label);
    const struct {
        const char *key;
        Activation *out;
    } steps[] = {{"up", &t.up}, {"down", &t.down}};
    bool ok = true;
    for (const auto &st2 : steps) {
        const cJSON *a = member(v, st2.key, true);
        if (!a) {
            ok = false;
            continue;
        }
        Scope sa(*this, st2.key);
        if (!parse_activation(a, st2.out, true)) {
            ok = false;
        } else if (st2.out->kind == ActKind::None || st2.out->kind == ActKind::OpenOsk ||
                   st2.out->kind == ActKind::Drag || st2.out->kind == ActKind::HoldClick) {
            error(DiagCode::BadValue, "a text scroll step is a key, click, host or cmd activation");
            ok = false;
        }
    }
    t.on = ok;
}

void Compiler::parse_bindings(const cJSON *v, std::vector<Binding> *out) {
    if (!expect_object(v))
        return;
    for (const cJSON *m = v->child; m; m = m->next) {
        Scope sm(*this, m->string);
        if (!cJSON_IsString(m) || !m->valuestring[0]) {
            error(DiagCode::Type, "expected an action name");
            continue;
        }
        out->push_back(Binding{m->string, m->valuestring});
    }
}

void Compiler::parse_ignore(const cJSON *v) {
    Scope sc(*this, "ignore");
    if (!cJSON_IsArray(v)) {
        error(DiagCode::Type, "expected an array of {element, reason}");
        return;
    }
    int i = 0;
    for (const cJSON *h = v->child; h; h = h->next, ++i) {
        Scope si(*this, i);
        if (!expect_object(h))
            continue;
        static const char *const keys[] = {"element", "reason", nullptr};
        check_keys(h, keys);
        Ignore ig;
        bool ok = false;
        if (const cJSON *e = member(h, "element", true)) {
            Scope se(*this, "element");
            ok = parse_element_sel(e, &ig.element);
        }
        if (get_string(h, "reason", true, &ig.reason) && ig.reason.empty()) {
            Scope sr(*this, "reason");
            error(DiagCode::Missing, "an ignored element needs a reason");
            ok = false;
        }
        if (ok)
            s_->ignore.push_back(ig);
    }
}

void Compiler::parse_guards(const cJSON *v) {
    Scope sc(*this, "guards");
    if (!cJSON_IsArray(v)) {
        error(DiagCode::Type, "expected an array of guards");
        return;
    }
    int i = 0;
    for (const cJSON *g = v->child; g; g = g->next, ++i) {
        Scope si(*this, i);
        if (!expect_object(g))
            continue;
        static const char *const keys[] = {"kind", "list", "tunable", nullptr};
        check_keys(g, keys);
        Guard guard;
        std::string kind;
        if (get_string(g, "kind", true, &kind)) {
            Scope sk(*this, "kind");
            if (kind == "entry")
                guard.kind = Guard::EntryGuard;
            else if (kind == "reply_set")
                guard.kind = Guard::ReplySet;
            else
                error(DiagCode::BadValue, "unknown guard kind '%s' (entry, reply_set)",
                      kind.c_str());
        }
        get_string(g, "tunable", true, &guard.tunable);
        const cJSON *l = member(g, "list", guard.kind == Guard::ReplySet);
        if (l) {
            Scope sl(*this, "list");
            guard.list = node_ref(l);
            if (guard.list >= 0 && !s_->nodes[static_cast<size_t>(guard.list)].is_list())
                error(DiagCode::WrongRefKind, "'%s' is not a list", l->valuestring);
        }
        s_->guards.push_back(guard);
    }
}

/* Back-references: lists know their scroll controls, adjusters their +/- controls. */
void Compiler::link() {
    for (size_t i = 0; i < s_->nodes.size(); ++i) {
        const Bind &b = s_->nodes[i].bind;
        if (b.owner < 0)
            continue;
        Node &owner = s_->nodes[static_cast<size_t>(b.owner)];
        if (b.kind == BindKind::ScrollControlOf)
            owner.scroll_controls.push_back(static_cast<int>(i));
        else if (b.kind == BindKind::AdjustControlOf)
            owner.adjust_controls.push_back(static_cast<int>(i));
    }
}

std::unique_ptr<Screen> Compiler::run(const cJSON *root, const std::string &profile,
                                      const std::string &id) {
    std::unique_ptr<Screen> screen(new Screen());
    s_ = screen.get();
    s_->id = id;
    s_->profile = profile;
    s_->origin = layers_.empty() ? std::string() : layers_.back().origin;
    for (const Layer &l : layers_)
        s_->layers.push_back(l.origin);

    static const char *const keys[] = {
        "screen", "extends", "context", "root",   "match",  "entry",    "fallback_chain", "regions",
        "nodes",  "back",    "hints",   "ignore", "guards", "bindings", "text_scroll",    nullptr};
    check_keys(root, keys);
    std::string sid;
    if (get_string(root, "screen", false, &sid) && sid != id) {
        Scope sc(*this, "screen");
        error(DiagCode::BadValue, "screen id '%s' does not match the file name '%s'", sid.c_str(),
              id.c_str());
    }
    get_string(root, "context", true, &s_->context);
    get_bool(root, "root", false, &s_->root);

    const cJSON *nodes = member(root, "nodes", true);
    const cJSON *regions = member(root, "regions", false);
    if (nodes && !cJSON_IsObject(nodes)) {
        Scope sc(*this, "nodes");
        error(DiagCode::Type, "expected an object of nodes, got %s", json::type_name(nodes));
    } else if (nodes && !nodes->child) {
        Scope sc(*this, "nodes");
        error(DiagCode::Missing, "a screen needs at least one node");
    }
    collect_names(nodes, regions);

    if (const cJSON *m = member(root, "match", true))
        parse_match(m);

    /* Lists' item types first: adjust_control_of checks them. */
    if (cJSON_IsObject(nodes)) {
        size_t i = 0;
        for (const cJSON *m = nodes->child; m; m = m->next) {
            if (m->string[0] == '_' || !std::strcmp(m->string, "$comment"))
                continue;
            const cJSON *it =
                cJSON_IsObject(m) ? cJSON_GetObjectItemCaseSensitive(m, "item_type") : nullptr;
            if (cJSON_IsString(it))
                for (int k = 0; k < 6; ++k)
                    if (!std::strcmp(it->valuestring, kNodeTypeNames[k]) && k != 1)
                        s_->nodes[i].item_type = static_cast<NodeType>(k);
            ++i;
        }
        Scope sc(*this, "nodes");
        i = 0;
        for (const cJSON *m = nodes->child; m; m = m->next) {
            if (m->string[0] == '_' || !std::strcmp(m->string, "$comment"))
                continue;
            Scope sn(*this, m->string);
            parse_node(m, s_->nodes[i], static_cast<int>(i));
            if (s_->nodes[i].commit) {
                if (s_->commit_node >= 0) {
                    Scope sk(*this, "commit");
                    error(DiagCode::Duplicate, "'%s' is already the commit node",
                          s_->nodes[static_cast<size_t>(s_->commit_node)].id.c_str());
                } else {
                    s_->commit_node = static_cast<int>(i);
                }
            }
            ++i;
        }
    }
    if (regions)
        parse_regions(regions);
    if (const cJSON *e = member(root, "entry", true)) {
        Scope se(*this, "entry");
        parse_entry(e, &s_->entry);
    }
    if (const cJSON *f = member(root, "fallback_chain", false)) {
        Scope sf(*this, "fallback_chain");
        if (!cJSON_IsArray(f)) {
            error(DiagCode::Type, "expected an array of node names");
        } else {
            int i = 0;
            for (const cJSON *e = f->child; e; e = e->next, ++i) {
                Scope si(*this, i);
                int n = node_ref(e);
                if (n >= 0)
                    s_->fallback_chain.push_back(n);
            }
        }
    }
    if (const cJSON *b = member(root, "back", true)) {
        Scope sb(*this, "back");
        parse_back(b, &s_->back);
    }
    /* "hints" (the retired hint bar's list, owner decision 2026-12-19) is accepted and ignored:
       hints are glyph badges only */
    if (const cJSON *ig = member(root, "ignore", false))
        parse_ignore(ig);
    if (const cJSON *g = member(root, "guards", false))
        parse_guards(g);
    if (const cJSON *b = member(root, "bindings", false)) {
        Scope sb(*this, "bindings");
        parse_bindings(b, &s_->bindings);
    }
    if (const cJSON *t = member(root, "text_scroll", false))
        parse_text_scroll(t);
    link();
    s_ = nullptr;
    if (!ok_)
        return nullptr;
    return screen;
}

/* Build the layer list (base first) of `profile`/`id`, following "extends". Returns the merged
 * document (caller deletes) or nullptr with a diagnostic. */
cJSON *build_layers(const SourceSet &src, const std::string &profile, const std::string &id,
                    std::vector<Layer> *layers, std::vector<Diag> *diags) {
    std::vector<const SourceSet::Doc *> chain;
    std::string prof = profile;
    for (;;) {
        const SourceSet::Doc *d = src.find(prof, id);
        if (!d) {
            if (chain.empty())
                break; /* no base file: patches only */
            const SourceSet::Doc *child = chain.back();
            if (diags)
                diags->push_back(Diag{DiagCode::Extends, child->origin, "$.extends",
                                      "profile '" + prof + "' has no screen '" + id + "'"});
            return nullptr;
        }
        for (const SourceSet::Doc *c : chain) {
            if (c == d) {
                if (diags)
                    diags->push_back(Diag{DiagCode::Extends, d->origin, "$.extends",
                                          "extends cycle through profile '" + prof + "'"});
                return nullptr;
            }
        }
        chain.push_back(d);
        const cJSON *ext = cJSON_GetObjectItemCaseSensitive(d->root, "extends");
        if (!ext)
            break;
        if (!cJSON_IsString(ext) || !ext->valuestring[0]) {
            if (diags)
                diags->push_back(
                    Diag{DiagCode::Type, d->origin, "$.extends", "expected a profile name"});
            return nullptr;
        }
        prof = ext->valuestring;
    }
    cJSON *merged = nullptr;
    for (size_t i = chain.size(); i-- > 0;) {
        layers->push_back(Layer{chain[i]->origin, chain[i]->root});
        cJSON *next = merge_patch(merged, chain[i]->root);
        cJSON_Delete(merged);
        merged = next;
    }
    for (const SourceSet::Doc &p : src.patches()) {
        if (p.id != id)
            continue;
        layers->push_back(Layer{p.origin, p.root});
        cJSON *next = merge_patch(merged, p.root);
        cJSON_Delete(merged);
        merged = next;
    }
    if (merged)
        cJSON_DeleteItemFromObjectCaseSensitive(merged, "extends");
    return merged;
}

} // namespace

std::unique_ptr<const Screen> compile_screen(const SourceSet &src, const std::string &profile,
                                             const std::string &id, const CompileOptions &opt,
                                             std::vector<Diag> *diags) {
    std::vector<Layer> layers;
    cJSON *merged = build_layers(src, profile, id, &layers, diags);
    if (!merged) {
        if (layers.empty() && diags && !src.find(profile, id))
            diags->push_back(Diag{DiagCode::Missing, profile + "/" + id, "$",
                                  "no screen '" + id + "' in profile '" + profile + "'"});
        return nullptr;
    }
    Compiler c(opt, diags, layers);
    std::unique_ptr<Screen> s = c.run(merged, profile, id);
    cJSON_Delete(merged);
    return std::unique_ptr<const Screen>(s.release());
}

std::unique_ptr<const GraphSet> compile_profile(const SourceSet &src, const std::string &profile,
                                                const CompileOptions &opt,
                                                std::vector<Diag> *diags) {
    std::unique_ptr<GraphSet> set(new GraphSet());
    set->profile = profile;
    std::vector<std::string> ids = src.ids(profile);
    for (const SourceSet::Doc &p : src.patches())
        if (std::find(ids.begin(), ids.end(), p.id) == ids.end())
            ids.push_back(p.id);
    std::sort(ids.begin(), ids.end());
    for (const std::string &id : ids) {
        if (std::find(opt.skip.begin(), opt.skip.end(), id) != opt.skip.end())
            continue;
        if (std::unique_ptr<const Screen> s = compile_screen(src, profile, id, opt, diags))
            set->screens.push_back(std::move(s));
    }
    return std::unique_ptr<const GraphSet>(set.release());
}

std::unique_ptr<const Screen> compile_text(const char *text, const std::string &profile,
                                           const std::string &id, const CompileOptions &opt,
                                           std::vector<Diag> *diags) {
    SourceSet src;
    std::string origin = "screens/" + profile + "/" + id + ".json";
    if (!src.add_text(profile, id, origin, text, std::strlen(text), diags))
        return nullptr;
    return compile_screen(src, profile, id, opt, diags);
}

} // namespace focus
} // namespace fgp
