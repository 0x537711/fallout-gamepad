/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Harness runner: executes a parsed .fgps script against the live pipeline. See runner.h. */

#include "harness/runner.h"

#include "core/state_json.h"
#include "device/device.h"
#include "device/script.h"
#include "focus/module.h"
#include "focus/runtime.h"
#include "harness/audit.h"
#include "harness/drill.h"
#include "harness/framecheck.h"
#include "harness/probe.h"
#include "harness/route.h"
#include "harness/script.h"
#include "harness/trace.h"
#include "harness/walker.h"
#include "overlay/png.h"
#include "tuning/report.h"
#include "widgets/libscreens.h"

#include "cJSON.h"

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <string>
#include <vector>

namespace fgp {
namespace harness {
namespace {

/* Harness limits (not feel values: they only bound how long a broken run takes to fail). */
constexpr uint64_t kDefaultTimeoutUs = 240ull * 1000000; /* below fo-dev-run's 300 s default */
constexpr uint64_t kWatchdogUs = 10ull * 1000000;        /* slack for input and host actions */
constexpr int kDefaultStepPolls = 2;
/* dump: how long the next command waits for the frame that carries the dump's PNG */
constexpr uint64_t kDumpFrameWaitUs = 2ull * 1000000;
constexpr size_t kMaxShownValue = 200;

/* Predicate aliases: short names for state-JSON paths. Modules that own these sections fill
   them in their dump_state (context: L06, focus: L11). */
struct Alias {
    const char *name;
    const char *path;
};
const Alias kAliases[] = {
    {"screen", "host.screen_tag"},
    {"context", "modules.context.active"},
    {"focus", "modules.focus.node"},
};

enum class Phase { Idle, Loaded, Running, Done };
enum class Res { Done, Block, Stop };
enum class HostCmd { None, Queued, Performed };

struct Note {
    int line;
    std::string command, message;
};

/* Walk trail (W01): player tiles entered since the last move_to. */
struct Trail {
    bool active = false;
    int32_t start = -1, target = -1;
    bool run = false;
    std::vector<int32_t> tiles;
    int32_t last = -1;
    int stop_index = -1; /* tiles.size() when the stop was performed; -1 = no stop yet */
    int32_t stop_from = -1;
};

struct PathResult {
    bool have = false;
    int ok = 0;        /* query_path's return */
    int32_t from = -1; /* player tile when queried */
    int32_t to = -1;
    fgp_path p{};
};

struct TileResult {
    bool have = false;
    int ok = 0;
    int32_t tile = -1;
    fgp_tile_info t{};
};

struct Timing {
    int line;
    std::string command;
    uint64_t start_us, dur_us;
    uint32_t polls;
};

struct Runner {
    Phase phase = Phase::Idle;
    Script script;
    std::string load_error;
    int load_error_line = 0;

    size_t pc = 0;
    uint32_t polls = 0; /* harness ticks while running */
    uint64_t start_us = 0, deadline_us = 0;

    /* the current command */
    bool entered = false;
    uint64_t cmd_start_us = 0, cmd_deadline_us = 0; /* 0 = only the script deadline */
    uint32_t cmd_start_poll = 0;
    int iter = 0;
    bool scheduled = false, drained = false;
    uint32_t drained_poll = 0, target_poll = 0;
    uint64_t target_us = 0;
    int stable = 0;
    std::string sig, last_why;
    HostCmd host = HostCmd::None;
    fgp_command host_cmd{};
    int host_result = 0;
    std::string host_what; /* what the queued command is, for the refusal message */

    /* walk primitives (W01) */
    Trail trail;
    PathResult path;
    TileResult tile;

    /* results */
    std::vector<Note> failures, warnings;
    bool has_error = false;
    Note error{0, std::string(), std::string()};
    std::vector<Timing> timings;
    std::vector<std::string> files;
    std::vector<WalkSummary> walks;
    std::vector<int> walk_lines;
    std::unique_ptr<Walker> walker;     /* the walk_graph in progress */
    std::unique_ptr<RouteWalker> route; /* the walk_route in progress */
    /* trace start/stop (T1.1): the open trace, and the summary of the last one stopped */
    std::unique_ptr<MotionTrace> trace;
    std::string trace_name;
    bool have_trace_stats = false;
    TraceStats trace_stats;
    std::unique_ptr<LiveAudit> audit; /* the choose_audit in progress */
    int audit_seq = 0;
    bool drill_started = false; /* the drill command in progress */
    int32_t drill_family = FGP_FAMILY_XBOX;
    Probe probe; /* hex_probe, pin */
    int exit_code = -1;
    const char *status = "idle";
    int dump_seq = 0;
    bool warned_no_dir = false;
    uint32_t dump_frame = 0; /* sdl2 overlay frame count when the dump's PNG was asked for */
    uint32_t fc_frame = 0;   /* frame_check: the frame count when its captures were asked for */
};

Runner *state(Ctx &ctx);

std::string fmt(const char *f, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 1, 2)))
#endif
    ;

std::string fmt(const char *f, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, f);
    std::vsnprintf(buf, sizeof buf, f, ap);
    va_end(ap);
    return buf;
}

double ms(uint64_t us) {
    return static_cast<double>(us) / 1000.0;
}

const Command *current(Runner &r) {
    return r.pc < r.script.cmds.size() ? &r.script.cmds[r.pc] : nullptr;
}

void warn(Ctx &ctx, Runner &r, const Command *c, const std::string &msg) {
    r.warnings.push_back({c ? c->line : 0, c ? c->text : std::string(), msg});
    logf(ctx, FGP_LOG_WARN, "fgps:%d: %s", c ? c->line : 0, msg.c_str());
}

void failure(Ctx &ctx, Runner &r, const Command &c, const std::string &msg) {
    r.failures.push_back({c.line, c.text, msg});
    logf(ctx, FGP_LOG_WARN, "fgps:%d: FAIL %s: %s", c.line, c.text.c_str(), msg.c_str());
}

/* ---- output files ----------------------------------------------------------------------- */

std::string out_path(Ctx &ctx, const std::string &file) {
    std::string p = ctx.dump_dir;
    if (!p.empty() && p.back() != '/')
        p += '/';
    return p + file;
}

bool have_dump_dir(Ctx &ctx, Runner &r, const Command *c) {
    if (!ctx.dump_dir.empty())
        return true;
    if (!r.warned_no_dir) {
        r.warned_no_dir = true;
        warn(ctx, r, c, "no dump dir (FGP_DUMP_DIR): output files are not written");
    }
    return false;
}

bool write_out(Ctx &ctx, Runner &r, const Command *c, const std::string &file, const char *data) {
    if (!have_dump_dir(ctx, r, c))
        return false;
    if (!ctx.host.write_file) {
        warn(ctx, r, c, "host has no write_file: " + file + " not written");
        return false;
    }
    const std::string path = out_path(ctx, file);
    if (!ctx.host.write_file(ctx.host.user, path.c_str(), data, std::strlen(data))) {
        warn(ctx, r, c, "write failed: " + path);
        return false;
    }
    r.files.push_back(file);
    return true;
}

void write_result(Ctx &ctx, Runner &r) {
    cJSON *root = cJSON_CreateObject();
    if (!root)
        return;
    cJSON_AddStringToObject(root, "format", "fgp-result");
    cJSON_AddNumberToObject(root, "version", 1);
    cJSON_AddStringToObject(root, "script", ctx.script_path.c_str());
    cJSON_AddStringToObject(root, "profile", ctx.profile.c_str());
    cJSON_AddStringToObject(root, "status", r.status);
    cJSON_AddNumberToObject(root, "exit_code", r.exit_code);
    const Command *c = current(r);
    cJSON_AddNumberToObject(root, "line", c ? c->line : 0);
    if (r.has_error) {
        cJSON *e = cJSON_AddObjectToObject(root, "error");
        cJSON_AddNumberToObject(e, "line", r.error.line);
        cJSON_AddStringToObject(e, "command", r.error.command.c_str());
        cJSON_AddStringToObject(e, "message", r.error.message.c_str());
    } else {
        cJSON_AddNullToObject(root, "error");
    }
    const std::vector<Note> *lists[] = {&r.failures, &r.warnings};
    const char *names[] = {"failures", "warnings"};
    for (int k = 0; k < 2; ++k) {
        cJSON *arr = cJSON_AddArrayToObject(root, names[k]);
        for (const Note &n : *lists[k]) {
            cJSON *o = cJSON_CreateObject();
            cJSON_AddNumberToObject(o, "line", n.line);
            cJSON_AddStringToObject(o, "command", n.command.c_str());
            cJSON_AddStringToObject(o, "message", n.message.c_str());
            cJSON_AddItemToArray(arr, o);
        }
    }
    cJSON *t = cJSON_AddObjectToObject(root, "timings");
    cJSON_AddNumberToObject(t, "start_us", static_cast<double>(r.start_us));
    cJSON_AddNumberToObject(t, "end_us", static_cast<double>(ctx.now_us));
    cJSON_AddNumberToObject(t, "duration_ms", ms(ctx.now_us - r.start_us));
    cJSON_AddNumberToObject(t, "polls", r.polls);
    cJSON *cmds = cJSON_AddArrayToObject(t, "commands");
    for (const Timing &tm : r.timings) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "line", tm.line);
        cJSON_AddStringToObject(o, "command", tm.command.c_str());
        cJSON_AddNumberToObject(o, "start_ms", ms(tm.start_us - r.start_us));
        cJSON_AddNumberToObject(o, "duration_ms", ms(tm.dur_us));
        cJSON_AddNumberToObject(o, "polls", tm.polls);
        cJSON_AddItemToArray(cmds, o);
    }
    cJSON *walks = cJSON_AddArrayToObject(root, "walks");
    for (size_t i = 0; i < r.walks.size(); ++i) {
        const WalkSummary &w = r.walks[i];
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "line", r.walk_lines[i]);
        cJSON_AddStringToObject(o, "screen", w.screen.c_str());
        cJSON_AddStringToObject(o, "report", w.report.c_str());
        cJSON_AddBoolToObject(o, "ok", w.ok);
        cJSON_AddNumberToObject(o, "nodes", w.nodes);
        cJSON_AddNumberToObject(o, "visited", w.visited);
        cJSON_AddNumberToObject(o, "absent", w.absent);
        cJSON_AddNumberToObject(o, "edges", w.edges);
        cJSON_AddNumberToObject(o, "edges_ok", w.edges_ok);
        cJSON_AddNumberToObject(o, "edges_failed", w.edges_failed);
        cJSON_AddNumberToObject(o, "edges_skipped", w.edges_skipped);
        cJSON_AddNumberToObject(o, "activations", w.activations);
        cJSON_AddNumberToObject(o, "activations_ok", w.activations_ok);
        cJSON_AddNumberToObject(o, "validation_errors", w.validation_errors);
        cJSON_AddNumberToObject(o, "validation_warnings", w.validation_warnings);
        cJSON_AddItemToArray(walks, o);
    }
    cJSON *files = cJSON_AddArrayToObject(root, "files");
    for (const std::string &f : r.files)
        cJSON_AddItemToArray(files, cJSON_CreateString(f.c_str()));

    char *text = print_json_malloc(root, true);
    cJSON_Delete(root);
    if (text) {
        write_out(ctx, r, nullptr, "result.json", text);
        std::free(text);
    }
}

/* ---- end of script ---------------------------------------------------------------------- */

void finish(Ctx &ctx, Runner &r, int code, const char *status, const std::string &msg = "",
            bool request = true) {
    if (r.phase == Phase::Done)
        return;
    const Command *c = current(r);
    r.exit_code = code;
    r.status = status;
    if (!msg.empty()) {
        r.has_error = true;
        r.error.line = c ? c->line : r.load_error_line;
        r.error.command = c ? c->text : std::string();
        r.error.message = msg;
        logf(ctx, FGP_LOG_ERROR, "fgps:%d: %s", r.error.line, msg.c_str());
    }
    const bool was_running = r.phase == Phase::Running;
    r.phase = Phase::Done;
    if (was_running)
        device::script::end(ctx);
    logf(ctx, FGP_LOG_INFO, "fgps: %s (exit %d, %zu failure(s)) after %.1f ms, %u polls", status,
         code, r.failures.size(), ms(ctx.now_us - r.start_us), r.polls);
    write_result(ctx, r);
    if (request && (ctx.init_flags & FGP_IF_HARNESS_EXIT) && ctx.host.request_exit)
        ctx.host.request_exit(ctx.host.user, code);
}

void error(Ctx &ctx, Runner &r, const std::string &msg) {
    finish(ctx, r, 2, "error", msg);
}

void timeout(Ctx &ctx, Runner &r, const std::string &msg) {
    finish(ctx, r, 3, "timeout", msg);
}

/* ---- predicates ------------------------------------------------------------------------- */

const cJSON *walk(const cJSON *node, const char *rest) {
    if (!node)
        return nullptr;
    if (*rest == '\0')
        return node;
    if (*rest == '[') {
        char *end = nullptr;
        const long idx = std::strtol(rest + 1, &end, 10);
        if (!end || end == rest + 1 || *end != ']' || !cJSON_IsArray(node) || idx < 0)
            return nullptr;
        ++end;
        if (*end == '.')
            ++end;
        return walk(cJSON_GetArrayItem(node, static_cast<int>(idx)), end);
    }
    if (cJSON_IsArray(node)) { /* "list.2.name" also indexes */
        char *end = nullptr;
        const long idx = std::strtol(rest, &end, 10);
        if (!end || end == rest || (*end != '\0' && *end != '.' && *end != '[') || idx < 0)
            return nullptr;
        if (*end == '.')
            ++end;
        return walk(cJSON_GetArrayItem(node, static_cast<int>(idx)), end);
    }
    if (!cJSON_IsObject(node))
        return nullptr;
    /* Keys may contain dots (tunable names): try every key that matches a prefix of `rest` at a
       separator, longest first, and backtrack. */
    const cJSON *best = nullptr;
    size_t best_len = 0;
    for (const cJSON *ch = node->child; ch; ch = ch->next) {
        if (!ch->string)
            continue;
        const size_t n = std::strlen(ch->string);
        if (std::strncmp(rest, ch->string, n) != 0)
            continue;
        const char sep = rest[n];
        if (sep != '\0' && sep != '.' && sep != '[')
            continue;
        const cJSON *hit = walk(ch, rest + n + (sep == '.' ? 1 : 0));
        if (hit && (!best || n > best_len)) {
            best = hit;
            best_len = n;
        }
    }
    return best;
}

std::string resolve_alias(const std::string &path) {
    for (const Alias &a : kAliases)
        if (path == a.name)
            return a.path;
    return path;
}

const cJSON *lookup(const cJSON *root, const std::string &path, std::string *used) {
    *used = resolve_alias(path);
    const cJSON *n = walk(root, used->c_str());
    if (!n && used->compare(0, 8, "modules.") != 0) {
        const std::string alt = "modules." + *used;
        n = walk(root, alt.c_str());
        if (n)
            *used = alt;
    }
    return n;
}

std::string shown(const cJSON *n) {
    char *p = cJSON_PrintUnformatted(n);
    std::string s = p ? p : "?";
    cJSON_free(p);
    if (s.size() > kMaxShownValue)
        s = s.substr(0, kMaxShownValue) + "...";
    return s;
}

bool parse_bool(const std::string &v, bool *out) {
    if (v == "true" || v == "1" || v == "yes" || v == "on") {
        *out = true;
        return true;
    }
    if (v == "false" || v == "0" || v == "no" || v == "off") {
        *out = false;
        return true;
    }
    return false;
}

bool order(Cmp c, double a, double b) {
    switch (c) {
    case Cmp::Eq:
        return a == b;
    case Cmp::Ne:
        return a != b;
    case Cmp::Lt:
        return a < b;
    case Cmp::Le:
        return a <= b;
    case Cmp::Gt:
        return a > b;
    case Cmp::Ge:
        return a >= b;
    }
    return false;
}

/* The list form `conditions=a,!b`. */
bool eval_condition_list(const cJSON *root, const Predicate &p, std::string *why) {
    const cJSON *conds = cJSON_GetObjectItemCaseSensitive(root, "conditions");
    size_t pos = 0;
    while (pos <= p.value.size()) {
        size_t comma = p.value.find(',', pos);
        if (comma == std::string::npos)
            comma = p.value.size();
        std::string name = p.value.substr(pos, comma - pos);
        pos = comma + 1;
        bool want = true;
        if (!name.empty() && name[0] == '!') {
            want = false;
            name.erase(0, 1);
        }
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(conds, name.c_str());
        const bool have = cJSON_IsTrue(v);
        if (have != want) {
            *why = "condition " + name + (have ? " is set" : " is not set");
            return false;
        }
    }
    return true;
}

bool eval(const cJSON *root, const Predicate &p, std::string *why) {
    if (p.path == "conditions")
        return eval_condition_list(root, p, why);
    std::string used;
    const cJSON *n = lookup(root, p.path, &used);
    const std::string where = used == p.path ? p.path : p.path + " (" + used + ")";
    if (!n) {
        /* `=none` / `!=none` also test presence (V01: an item gone from a host JSON map) */
        if ((p.value == "none" || p.value == "null") && (p.cmp == Cmp::Eq || p.cmp == Cmp::Ne)) {
            if (p.cmp == Cmp::Eq)
                return true;
            *why = where + " is not in the state";
            return false;
        }
        *why = where + " is not in the state";
        return false;
    }
    bool ok = false;
    if (cJSON_IsNull(n)) {
        const bool is_null_value = p.value == "null" || p.value == "none";
        if (p.cmp == Cmp::Eq || p.cmp == Cmp::Ne)
            ok = (p.cmp == Cmp::Eq) == is_null_value;
    } else if (cJSON_IsBool(n)) {
        bool want;
        if (!parse_bool(p.value, &want)) {
            *why = where + " is a boolean; '" + p.value + "' is not";
            return false;
        }
        if (p.cmp == Cmp::Eq || p.cmp == Cmp::Ne)
            ok = (cJSON_IsTrue(n) == want) == (p.cmp == Cmp::Eq);
    } else if (cJSON_IsNumber(n)) {
        char *end = nullptr;
        const double want = std::strtod(p.value.c_str(), &end);
        if (!end || *end != '\0') {
            *why = where + " is a number; '" + p.value + "' is not";
            return false;
        }
        ok = order(p.cmp, n->valuedouble, want);
    } else if (cJSON_IsString(n)) {
        if (p.cmp != Cmp::Eq && p.cmp != Cmp::Ne) {
            *why = where + " is a string; only = and != apply";
            return false;
        }
        ok = (p.value == n->valuestring) == (p.cmp == Cmp::Eq);
    } else {
        *why = where + " is an object or array, not a value";
        return false;
    }
    if (!ok)
        *why = "expected " + p.path + cmp_text(p.cmp) + p.value + ", got " + shown(n);
    return ok;
}

/* `engine.<path>` predicates (V01) read the host JSON (host->dump_host_json, the same text `dump`
 * writes as NAME.host.json): it is fetched once per evaluation, only when a predicate needs it,
 * and hung under "engine" in the tree. */
void attach_engine_json(Ctx &ctx, const Command &c, cJSON *root) {
    bool want = false;
    for (const Predicate &p : c.preds)
        want = want || p.path.compare(0, 7, "engine.") == 0;
    if (!want || !ctx.host.dump_host_json)
        return;
    char *hj = nullptr;
    if (ctx.host.dump_host_json(ctx.host.user, &hj) && hj) {
        if (cJSON *eng = cJSON_Parse(hj))
            cJSON_AddItemToObject(root, "engine", eng);
    }
    if (hj && ctx.host.free_buffer)
        ctx.host.free_buffer(ctx.host.user, hj);
}

/* Evaluate all predicates; on the first false one, *why says why. */
bool eval_all(Ctx &ctx, const Command &c, std::string *why, std::vector<std::string> *all_why) {
    cJSON *root = state_json_tree(ctx);
    if (!root) {
        *why = "out of memory building the state";
        return false;
    }
    attach_engine_json(ctx, c, root);
    bool ok = true;
    for (const Predicate &p : c.preds) {
        std::string w;
        if (!eval(root, p, &w)) {
            if (ok)
                *why = w;
            ok = false;
            if (all_why)
                all_why->push_back(w);
            else
                break;
        }
    }
    cJSON_Delete(root);
    return ok;
}

/* Condition names in predicates must be registered (checked once, at start). */
bool check_condition_names(Ctx &ctx, Runner &r) {
    for (size_t i = 0; i < r.script.cmds.size(); ++i) {
        const Command &c = r.script.cmds[i];
        for (const Predicate &p : c.preds) {
            std::vector<std::string> names;
            if (p.path == "conditions") {
                if (p.cmp != Cmp::Eq) {
                    r.pc = i;
                    error(ctx, r, "conditions=LIST only supports '='");
                    return false;
                }
                size_t pos = 0;
                while (pos <= p.value.size()) {
                    size_t comma = p.value.find(',', pos);
                    if (comma == std::string::npos)
                        comma = p.value.size();
                    std::string n = p.value.substr(pos, comma - pos);
                    if (!n.empty() && n[0] == '!')
                        n.erase(0, 1);
                    names.push_back(n);
                    pos = comma + 1;
                }
            } else if (p.path.compare(0, 11, "conditions.") == 0) {
                names.push_back(p.path.substr(11));
            }
            for (const std::string &n : names) {
                if (!condition_bit(ctx, n.c_str(), nullptr)) {
                    r.pc = i;
                    error(ctx, r, "unknown condition '" + n + "'");
                    return false;
                }
            }
        }
    }
    return true;
}

/* Screen signature for `step`: anything a screen change would move. */
std::string screen_signature(Ctx &ctx) {
    const fgp_host_state &hs = ctx.host_state;
    std::string s = fmt("%s|%llx|%u|%u", hs.screen_tag ? hs.screen_tag : "-",
                        static_cast<unsigned long long>(hs.conditions), hs.map_generation,
                        hs.overlay_suppressed);
    if (ctx.host.enum_windows) {
        fgp_ui_window wins[32];
        std::memset(wins, 0, sizeof wins);
        const int n = ctx.host.enum_windows(ctx.host.user, wins, 32);
        s += fmt("|%d", n);
        for (int i = 0; i < n && i < 32; ++i)
            s += fmt(":%d/%x", wins[i].window_id, wins[i].flags);
    }
    return s;
}

/* ---- commands --------------------------------------------------------------------------- */

void enter(Ctx &ctx, Runner &r, const Command &c) {
    r.entered = true;
    r.cmd_start_us = ctx.now_us;
    r.cmd_start_poll = r.polls;
    r.cmd_deadline_us = 0;
    r.iter = 0;
    r.scheduled = false;
    r.drained = false;
    r.stable = 0;
    r.sig.clear();
    r.last_why.clear();
    logf(ctx, FGP_LOG_INFO, "fgps:%d: %s", c.line, c.text.c_str());
    switch (c.op) {
    case Op::WaitUntil:
        if (c.has_dur)
            r.cmd_deadline_us = ctx.now_us + c.dur_us;
        break;
    case Op::Wait:
        r.target_poll = r.polls + static_cast<uint32_t>(c.ival);
        r.target_us = ctx.now_us + c.dur_us;
        break;
    case Op::Press:
    case Op::Hold:
    case Op::Stick:
    case Op::Trigger:
    case Op::HoldWith:
        r.cmd_deadline_us = ctx.now_us + c.dur_us * static_cast<uint64_t>(c.count) + kWatchdogUs;
        break;
    case Op::Host:
    case Op::MoveTo:
    case Op::StopMove:
        r.cmd_deadline_us = ctx.now_us + kWatchdogUs;
        break;
    default:
        break;
    }
}

bool schedule_input(Ctx &ctx, const Command &c) {
    namespace sd = device::script;
    switch (c.op) {
    case Op::Press:
        return sd::press(ctx, static_cast<fgp_button>(c.ival));
    case Op::Hold:
        return sd::hold(ctx, static_cast<fgp_button>(c.ival), c.dur_us);
    case Op::Stick:
        return sd::stick(ctx, c.ival, c.x, c.y, c.dur_us);
    case Op::Trigger:
        return sd::trigger(ctx, c.ival, c.x, c.dur_us);
    case Op::HoldWith: {
        /* the parts one after the other from kHoldWithLeadUs; the button until the end */
        uint64_t t = kHoldWithLeadUs;
        for (const Command &p : c.with) {
            bool ok = true;
            switch (p.op) {
            case Op::Stick:
                ok = sd::stick(ctx, p.ival, p.x, p.y, p.dur_us, t);
                t += p.dur_us;
                break;
            case Op::Press:
                for (int i = 0; i < p.count && ok; ++i) {
                    ok = sd::hold(ctx, static_cast<fgp_button>(p.ival), kHoldWithTapUs, t);
                    t += 2 * kHoldWithTapUs;
                }
                break;
            case Op::Hold:
                ok = sd::hold(ctx, static_cast<fgp_button>(p.ival), p.dur_us, t);
                t += p.dur_us;
                break;
            default: /* Wait */
                t += p.dur_us;
                break;
            }
            if (!ok)
                return false;
        }
        return sd::hold(ctx, static_cast<fgp_button>(c.ival), t);
    }
    default:
        return false;
    }
}

/* Pad input: schedule, wait until the timeline drained, then one more poll so the release is
   seen by the pipeline. `press N` repeats that N times. */
Res exec_input(Ctx &ctx, Runner &r, const Command &c) {
    if (!r.scheduled) {
        if (!schedule_input(ctx, c)) {
            error(ctx, r, "the script device refused the input (queue full or not running)");
            return Res::Stop;
        }
        r.scheduled = true;
        r.drained = false;
        if (c.nowait)
            return Res::Done;
        return Res::Block;
    }
    if (device::script::pending(ctx) > 0)
        return Res::Block;
    if (!r.drained) {
        r.drained = true;
        r.drained_poll = r.polls;
        return Res::Block;
    }
    if (r.polls <= r.drained_poll)
        return Res::Block;
    if (++r.iter < c.count) {
        r.scheduled = false;
        return exec_input(ctx, r, c);
    }
    return Res::Done;
}

/* The host fills a capture_frame request at its next presented frame (the sdl2 overlay hook),
   not now. Until then the dump holds the script: otherwise the next command (a key that closes
   the screen, say) may act first, and the PNG shows a later screen than the dump's JSON. Hosts
   without the overlay hook (no frame ever counted) are not waited for. */
/* NAME.state.json and NAME.host.json (dump, frame_check). */
void write_state_files(Ctx &ctx, Runner &r, const Command &c, const std::string &name) {
    char *json = nullptr;
    if (cJSON *tree = state_json_tree(ctx)) {
        json = print_json_malloc(tree, true);
        cJSON_Delete(tree);
    }
    if (json) {
        write_out(ctx, r, &c, name + ".state.json", json);
        std::free(json);
    }
    if (ctx.host.dump_host_json) {
        char *hj = nullptr;
        if (ctx.host.dump_host_json(ctx.host.user, &hj) && hj)
            write_out(ctx, r, &c, name + ".host.json", hj);
        else
            warn(ctx, r, &c, "dump_host_json failed");
        if (hj && ctx.host.free_buffer)
            ctx.host.free_buffer(ctx.host.user, hj);
    }
}

Res exec_dump(Ctx &ctx, Runner &r, const Command &c) {
    if (r.iter > 0) {
        if (ctx.sdl2_render.frames != r.dump_frame)
            return Res::Done;
        if (ctx.now_us - r.cmd_start_us < kDumpFrameWaitUs) {
            r.last_why = "waiting for a presented frame (the dump's PNG)";
            return Res::Block;
        }
        warn(ctx, r, &c, "no frame presented for the PNG yet: it may show a later screen");
        return Res::Done;
    }
    const std::string name = c.name.empty() ? fmt("dump-%02d", ++r.dump_seq) : c.name;
    if (!have_dump_dir(ctx, r, &c))
        return Res::Done;
    write_state_files(ctx, r, c, name);
    if (ctx.host.capture_frame) {
        const std::string png = name + ".png";
        if (ctx.host.capture_frame(ctx.host.user, out_path(ctx, png).c_str(), 1)) {
            r.files.push_back(png);
            if (ctx.sdl2_render.frames > 0) {
                r.iter = 1;
                r.dump_frame = ctx.sdl2_render.frames;
                return Res::Block;
            }
        } else
            warn(ctx, r, &c, "capture_frame refused " + png);
    } else {
        warn(ctx, r, &c, "host has no capture_frame: no PNG");
    }
    return Res::Done;
}

/* ---- frame_check (T1.6) ------------------------------------------------------------------ */

/* Read and decode a capture the host wrote; false with *why on failure. */
bool read_png(Ctx &ctx, const std::string &file, std::vector<uint8_t> *rgba, int *w, int *h,
              std::string *why) {
    char *data = nullptr;
    size_t len = 0;
    const std::string path = out_path(ctx, file);
    if (!ctx.host.read_file(ctx.host.user, path.c_str(), &data, &len) || !data) {
        *why = "cannot read " + file;
        return false;
    }
    const bool ok = overlay::decode_png(reinterpret_cast<const uint8_t *>(data), len, *rgba, w, h);
    if (ctx.host.free_buffer)
        ctx.host.free_buffer(ctx.host.user, data);
    if (!ok)
        *why = "cannot decode " + file;
    return ok;
}

cJSON *rect_json(const fgp_rect &r) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "x", r.x);
    cJSON_AddNumberToObject(o, "y", r.y);
    cJSON_AddNumberToObject(o, "w", r.w);
    cJSON_AddNumberToObject(o, "h", r.h);
    return o;
}

cJSON *size_json(int w, int h) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "w", w);
    cJSON_AddNumberToObject(o, "h", h);
    return o;
}

/* Iteration 0 asks for the raw and the composited capture in this tick (the host serves both
   from the same presented frame) and marks that frame, so the sdl2 overlay renderer records its
   geometry (viewport, overlay bounds). Later iterations wait for the record, then compare. */
Res exec_frame_check(Ctx &ctx, Runner &r, const Command &c) {
    auto &sr = ctx.sdl2_render;
    const std::string raw_png = c.name + ".raw.png", out_png = c.name + ".png";
    if (r.iter == 0) {
        if (!ctx.host.capture_frame || !ctx.host.read_file) {
            error(ctx, r, "frame_check: the host has no capture_frame or read_file");
            return Res::Stop;
        }
        uint64_t movie = 0;
        if (condition_bit(ctx, "movie", &movie) && (ctx.host_state.conditions & movie)) {
            warn(ctx, r, &c,
                 "frame_check skipped: a movie plays (its overlay is not in the raw frame)");
            return Res::Done;
        }
        if (!have_dump_dir(ctx, r, &c)) {
            failure(ctx, r, c, "no dump dir: nothing to capture and compare");
            return Res::Done;
        }
        write_state_files(ctx, r, c, c.name);
        if (!ctx.host.capture_frame(ctx.host.user, out_path(ctx, raw_png).c_str(), 0) ||
            !ctx.host.capture_frame(ctx.host.user, out_path(ctx, out_png).c_str(), 1)) {
            failure(ctx, r, c, "capture_frame refused the captures");
            return Res::Done;
        }
        r.files.push_back(raw_png);
        r.files.push_back(out_png);
        if (sr.frames == 0) {
            failure(ctx, r, c, "no overlay frame was ever presented (no sdl2 overlay hook)");
            return Res::Done;
        }
        sr.marked.valid = false;
        sr.mark = true;
        r.fc_frame = sr.frames;
        r.iter = 1;
        return Res::Block;
    }
    if (!sr.marked.valid || sr.marked.frame == r.fc_frame) {
        if (ctx.now_us - r.cmd_start_us < kDumpFrameWaitUs) {
            r.last_why = "waiting for a presented frame (the frame_check captures)";
            return Res::Block;
        }
        sr.mark = false;
        failure(ctx, r, c, "no frame presented for the captures");
        return Res::Done;
    }
    const auto &g = sr.marked;
    std::vector<uint8_t> raw, out;
    int rw = 0, rh = 0, ow = 0, oh = 0;
    std::string why;
    if (!read_png(ctx, raw_png, &raw, &rw, &rh, &why) ||
        !read_png(ctx, out_png, &out, &ow, &oh, &why)) {
        failure(ctx, r, c, why);
        return Res::Done;
    }
    const int want_rw = g.log_w > 0 ? g.log_w : g.out_w, want_rh = g.log_h > 0 ? g.log_h : g.out_h;
    if (rw != want_rw || rh != want_rh || ow != g.out_w || oh != g.out_h) {
        failure(ctx, r, c,
                fmt("capture sizes raw %dx%d, composited %dx%d; the frame's are %dx%d and %dx%d",
                    rw, rh, ow, oh, want_rw, want_rh, g.out_w, g.out_h));
        return Res::Done;
    }
    FrameCheckIn in;
    in.raw = raw.data();
    in.raw_w = rw;
    in.raw_h = rh;
    in.out = out.data();
    in.out_w = ow;
    in.out_h = oh;
    in.vp_out = g.vp_out;
    in.excluded = g.bounds;
    in.margin_px = c.frame.margin >= 0 ? c.frame.margin : kFrameCheckMarginPx;
    in.check_margins = c.frame.margins_black;
    const FrameCheckOut excl = frame_check(in);
    FrameCheckOut res = excl;
    if (!c.frame.exclude) {
        in.excluded.clear();
        res = frame_check(in);
    }

    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "format", "fgp-frame-check");
    cJSON_AddNumberToObject(root, "version", 1);
    cJSON_AddStringToObject(root, "name", c.name.c_str());
    cJSON_AddStringToObject(root, "raw", raw_png.c_str());
    cJSON_AddStringToObject(root, "composited", out_png.c_str());
    cJSON_AddNumberToObject(root, "frame", g.frame);
    cJSON_AddNumberToObject(root, "resets", sr.resets);
    cJSON_AddItemToObject(root, "raw_size", size_json(rw, rh));
    cJSON_AddItemToObject(root, "out_size", size_json(ow, oh));
    cJSON_AddItemToObject(root, "logical_size", size_json(g.log_w, g.log_h));
    cJSON_AddItemToObject(root, "vp_out", rect_json(g.vp_out));
    cJSON_AddBoolToObject(root, "integer_scale", res.integer_scale);
    cJSON_AddBoolToObject(root, "exclude", c.frame.exclude);
    cJSON_AddNumberToObject(root, "margin_px", in.margin_px);
    cJSON_AddStringToObject(root, "margins", c.frame.margins_black ? "black" : "skip");
    cJSON_AddNumberToObject(root, "checked", double(res.checked));
    cJSON_AddNumberToObject(root, "excluded", double(res.excluded));
    cJSON_AddNumberToObject(root, "mismatches", double(res.mismatches));
    /* exclude=off: how many of them lie outside the overlay rects (0 = all inside) */
    if (!c.frame.exclude)
        cJSON_AddNumberToObject(root, "mismatches_outside_overlay", double(excl.mismatches));
    cJSON *rects = cJSON_AddArrayToObject(root, "excluded_rects");
    for (const fgp_rect &b : g.bounds)
        cJSON_AddItemToArray(rects, rect_json(b));
    cJSON *first = cJSON_AddArrayToObject(root, "first_mismatches");
    for (const FrameMismatch &m : res.first) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "ox", m.ox);
        cJSON_AddNumberToObject(o, "oy", m.oy);
        cJSON_AddNumberToObject(o, "rx", m.rx);
        cJSON_AddNumberToObject(o, "ry", m.ry);
        cJSON_AddStringToObject(o, "raw",
                                fmt("#%02x%02x%02x", m.raw[0], m.raw[1], m.raw[2]).c_str());
        cJSON_AddStringToObject(o, "out",
                                fmt("#%02x%02x%02x", m.out[0], m.out[1], m.out[2]).c_str());
        cJSON_AddItemToArray(first, o);
    }
    if (char *json = print_json_malloc(root, true)) {
        write_out(ctx, r, &c, c.name + ".frame-check.json", json);
        std::free(json);
    }
    cJSON_Delete(root);

    logf(ctx, FGP_LOG_INFO,
         "fgps:%d: frame_check %s: %llu checked, %llu excluded, %llu mismatches (vp %d,%d %dx%d, "
         "%s scale)",
         c.line, c.name.c_str(), static_cast<unsigned long long>(res.checked),
         static_cast<unsigned long long>(res.excluded),
         static_cast<unsigned long long>(res.mismatches), g.vp_out.x, g.vp_out.y, g.vp_out.w,
         g.vp_out.h, res.integer_scale ? "integer" : "fractional");
    if (c.frame.exclude && res.mismatches > 0) {
        const FrameMismatch &m = res.first.front();
        failure(ctx, r, c,
                fmt("%llu pixel(s) differ outside the overlay; first at output %d,%d: raw "
                    "#%02x%02x%02x, "
                    "composited #%02x%02x%02x",
                    static_cast<unsigned long long>(res.mismatches), m.ox, m.oy, m.raw[0], m.raw[1],
                    m.raw[2], m.out[0], m.out[1], m.out[2]));
    }
    return Res::Done;
}

Res exec_snapshot(Ctx &ctx, Runner &r, const Command &c) {
    const bool ui = c.op == Op::SnapshotUi;
    char *json = nullptr;
    const int rc = ui ? fgp_debug_dump_screen(&ctx, &json) : fgp_debug_dump_scene(&ctx, &json);
    if (rc == FGP_OK && json) {
        write_out(ctx, r, &c, c.name + (ui ? ".snapshot.json" : ".scene.json"), json);
        fgp_free(json);
    } else if (rc == FGP_E_UNSUPPORTED) {
        warn(ctx, r, &c,
             std::string(ui ? "snapshot ui" : "snapshot scene") +
                 " is not available in this build yet");
    } else {
        failure(ctx, r, c, fmt("snapshot failed: %s", ctx.last_error.c_str()));
    }
    return Res::Done;
}

Res exec_walk(Ctx &ctx, Runner &r, const Command &c) {
    if (!r.walker) {
        r.walker.reset(new (std::nothrow) Walker(c.walk, ctx.dump_dir));
        if (!r.walker) {
            error(ctx, r, "walk_graph: out of memory");
            return Res::Stop;
        }
    }
    if (!r.walker->tick(ctx)) {
        r.last_why = r.walker->waiting_for();
        return Res::Block;
    }
    const Walker &w = *r.walker;
    if (char *json = w.report_json(ctx)) {
        write_out(ctx, r, &c, w.report_name(), json);
        std::free(json);
    }
    for (const std::string &f : w.files())
        r.files.push_back(f);
    for (const std::string &m : w.failures())
        failure(ctx, r, c, m);
    for (const std::string &m : w.warnings())
        warn(ctx, r, &c, m);
    const WalkSummary &s = w.summary();
    logf(ctx, FGP_LOG_INFO,
         "fgps:%d: walk_graph %s: %s, %d/%d nodes visited, edges %d ok %d failed %d skipped, "
         "validation %d error(s) %d warning(s)",
         c.line, s.screen.c_str(), s.ok ? "ok" : "FAILED", s.visited, s.nodes, s.edges_ok,
         s.edges_failed, s.edges_skipped, s.validation_errors, s.validation_warnings);
    r.walks.push_back(s);
    r.walk_lines.push_back(c.line);
    r.walker.reset();
    return Res::Done;
}

/* walk_route (R02): see route.h */
Res exec_route(Ctx &ctx, Runner &r, const Command &c) {
    if (!r.route) {
        r.route.reset(new (std::nothrow) RouteWalker(c.path, c.name));
        if (!r.route) {
            error(ctx, r, "walk_route: out of memory");
            return Res::Stop;
        }
    }
    if (!r.route->tick(ctx)) {
        r.last_why = r.route->waiting_for();
        return Res::Block;
    }
    RouteWalker &w = *r.route;
    if (!w.report_name().empty()) {
        if (char *json = w.report_json(ctx)) {
            write_out(ctx, r, &c, w.report_name() + ".json", json);
            std::free(json);
        }
        const std::string md = w.report_md(ctx);
        if (!md.empty())
            write_out(ctx, r, &c, w.report_name() + ".md", md.c_str());
        if (c.trace_csv && !w.trace().samples().empty())
            write_out(ctx, r, &c, w.report_name() + ".trace.csv", w.trace().csv().c_str());
    }
    for (const std::string &m : w.failures())
        failure(ctx, r, c, m);
    for (const std::string &m : w.warnings())
        warn(ctx, r, &c, m);
    logf(ctx, FGP_LOG_INFO, "fgps:%d: %s", c.line, w.summary_line().c_str());
    r.route.reset();
    return Res::Done;
}

/* trace start NAME / trace stop (T1.1): see trace.h. The parser makes sure they pair up. */
Res exec_trace(Ctx &ctx, Runner &r, const Command &c) {
    if (c.ival == 1) {
        if (r.trace || r.route) {
            error(ctx, r, "trace start: a trace is already open");
            return Res::Stop;
        }
        r.trace.reset(new (std::nothrow) MotionTrace());
        if (!r.trace) {
            error(ctx, r, "trace: out of memory");
            return Res::Stop;
        }
        r.trace_name = c.name;
        r.trace->begin(ctx);
        return Res::Done;
    }
    if (!r.trace) {
        error(ctx, r, "trace stop without an open trace");
        return Res::Stop;
    }
    MotionTrace &t = *r.trace;
    t.end(ctx);
    r.trace_stats = t.stats();
    r.have_trace_stats = true;
    cJSON *j = cJSON_CreateObject();
    cJSON_AddStringToObject(j, "format", "fgp-trace-report");
    cJSON_AddNumberToObject(j, "version", 1);
    cJSON_AddStringToObject(j, "name", r.trace_name.c_str());
    cJSON_AddStringToObject(j, "profile", ctx.profile.c_str());
    cJSON_AddNumberToObject(j, "duration_ms", std::round(ms(t.end_us() - t.start_us())));
    cJSON_AddNumberToObject(j, "samples", double(t.samples().size()));
    cJSON *wa = cJSON_AddArrayToObject(j, "warnings");
    for (const std::string &w : t.warnings())
        cJSON_AddItemToArray(wa, cJSON_CreateString(w.c_str()));
    cJSON_AddItemToObject(j, "motion", motion_json(r.trace_stats));
    cJSON_AddItemToObject(j, "camera", camera_json(r.trace_stats));
    if (char *json = cJSON_Print(j)) {
        write_out(ctx, r, &c, r.trace_name + ".trace.json", json);
        std::free(json);
    }
    cJSON_Delete(j);
    write_out(ctx, r, &c, r.trace_name + ".trace.csv", t.csv().c_str());
    for (const std::string &w : t.warnings())
        warn(ctx, r, &c, w);
    const TraceStats::Camera &cs = r.trace_stats.camera;
    logf(ctx, FGP_LOG_INFO,
         "fgps:%d: trace %s: %zu samples, camera steps %llu/%llu/%llu/%llu, against_pan %llu, "
         "after_release %llu",
         c.line, r.trace_name.c_str(), t.samples().size(),
         static_cast<unsigned long long>(cs.step_histogram[0]),
         static_cast<unsigned long long>(cs.step_histogram[1]),
         static_cast<unsigned long long>(cs.step_histogram[2]),
         static_cast<unsigned long long>(cs.step_histogram[3]),
         static_cast<unsigned long long>(cs.against_pan),
         static_cast<unsigned long long>(cs.after_release));
    r.trace.reset();
    return Res::Done;
}

/* choose_audit (R02): see audit.h */
Res exec_audit(Ctx &ctx, Runner &r, const Command &c) {
    if (!r.audit) {
        const std::string name = c.name.empty() ? fmt("choose-audit-%02d", ++r.audit_seq) : c.name;
        r.audit.reset(new (std::nothrow) LiveAudit(name, c.dur_us));
        if (!r.audit) {
            error(ctx, r, "choose_audit: out of memory");
            return Res::Stop;
        }
    }
    if (!r.audit->tick(ctx)) {
        r.last_why = r.audit->waiting_for();
        return Res::Block;
    }
    LiveAudit &a = *r.audit;
    if (char *json = a.report_json(ctx)) {
        write_out(ctx, r, &c, a.report_name() + ".json", json);
        std::free(json);
    }
    for (const std::string &m : a.failures())
        failure(ctx, r, c, m);
    logf(ctx, FGP_LOG_INFO, "fgps:%d: %s", c.line, a.summary_line().c_str());
    r.audit.reset();
    return Res::Done;
}

/* drill choose (R03): see drill.h. Blocks until the trials are done. With human=on the script
 * device steps aside (the real pad works) and comes back afterwards. */
Res exec_drill(Ctx &ctx, Runner &r, const Command &c) {
    if (!r.drill_started) {
        std::string err;
        if (c.drill.human) {
            if (device::ScriptState *ss = device::script_state(ctx))
                r.drill_family = ss->family;
            device::script::end(ctx);
        }
        if (!drill::start(ctx, c.drill, &err)) {
            if (c.drill.human)
                device::script::begin(ctx, r.drill_family);
            failure(ctx, r, c, "drill choose: " + err);
            return Res::Done;
        }
        r.drill_started = true;
    }
    if (!drill::finished(ctx)) {
        r.last_why = "drill choose: " + drill::summary_line(ctx);
        return Res::Block;
    }
    r.drill_started = false;
    if (c.drill.human)
        device::script::begin(ctx, r.drill_family);
    const std::string name = drill::report_name(ctx);
    if (char *json = drill::report_json(ctx)) {
        write_out(ctx, r, &c, name + ".json", json);
        std::free(json);
    }
    const std::string md = drill::report_md(ctx);
    if (!md.empty())
        write_out(ctx, r, &c, name + ".md", md.c_str());
    if (!drill::failure(ctx).empty())
        failure(ctx, r, c, "drill choose: " + drill::failure(ctx));
    logf(ctx, FGP_LOG_INFO, "fgps:%d: %s", c.line, drill::summary_line(ctx).c_str());
    return Res::Done;
}

/* ---- walk primitives (W01) -------------------------------------------------------------- */

void queue_cmd(Ctx &ctx, Runner &r, int32_t type, int32_t arg, int32_t arg2, uint32_t phases,
               const std::string &what) {
    std::memset(&r.host_cmd, 0, sizeof r.host_cmd);
    r.host_cmd.struct_size = sizeof r.host_cmd;
    r.host_cmd.type = type;
    r.host_cmd.arg = arg;
    r.host_cmd.arg2 = arg2;
    r.host_cmd.phases = phases;
    r.host_cmd.map_generation = ctx.host_state.map_generation;
    r.host = HostCmd::Queued;
    r.host_what = what;
    r.last_why = what + " not performed: no fgp_safe_point was reached";
}

Res finish_cmd(Ctx &ctx, Runner &r, const Command &c) {
    if (r.host == HostCmd::Queued)
        return Res::Block;
    r.host = HostCmd::None;
    if (!r.host_result)
        failure(ctx, r, c, "host refused " + r.host_what);
    return Res::Done;
}

std::string tile_text(const Command &c) {
    return c.tile_rel ? fmt("@%d,%d", c.tile_dx, c.tile_dy) : fmt("%d", c.ival);
}

/* The player's tile right now (a fresh get_state: the cached host state is from the tick). */
int32_t live_player_tile(Ctx &ctx) {
    fgp_host_state hs;
    std::memset(&hs, 0, sizeof hs);
    hs.struct_size = sizeof hs;
    hs.player_tile = -1;
    hs.ap = hs.ap_max = hs.camera_center_tile = -1;
    ctx.host.get_state(ctx.host.user, &hs);
    return hs.player_tile;
}

/* TILE argument -> tile number (-1 = none there). false = script error (already reported). */
bool resolve_tile(Ctx &ctx, Runner &r, const Command &c, int32_t *out) {
    if (!c.tile_rel) {
        *out = c.ival;
        return true;
    }
    if (!ctx.host.query_tile || !ctx.host.screen_to_tile) {
        error(ctx, r, "@DX,DY needs the host's query_tile and screen_to_tile");
        return false;
    }
    *out = -1;
    const int32_t from = ctx.host_state.player_tile;
    fgp_tile_info ti;
    std::memset(&ti, 0, sizeof ti);
    if (from < 0 || !ctx.host.query_tile(ctx.host.user, from, &ti) || !ti.valid)
        return true;
    *out = ctx.host.screen_to_tile(ctx.host.user, ti.x + c.tile_dx, ti.y + c.tile_dy);
    return true;
}

Res exec_query(Ctx &ctx, Runner &r, const Command &c) {
    const bool path = c.op == Op::QueryPath;
    if (path ? !ctx.host.query_path : !ctx.host.query_tile) {
        error(ctx, r, path ? "the host has no query_path" : "the host has no query_tile");
        return Res::Stop;
    }
    int32_t tile = -1;
    if (!resolve_tile(ctx, r, c, &tile))
        return Res::Stop;
    if (path) {
        r.path = PathResult();
        r.path.have = true;
        r.path.from = ctx.host_state.player_tile;
        r.path.to = tile;
        if (tile >= 0)
            r.path.ok = ctx.host.query_path(ctx.host.user, tile, &r.path.p);
        if (r.path.p.tile_count < 0 || r.path.p.tile_count > FGP_PATH_MAX_TILES)
            r.path.p.tile_count = 0;
    } else {
        r.tile = TileResult();
        r.tile.have = true;
        r.tile.tile = tile;
        if (tile >= 0)
            r.tile.ok = ctx.host.query_tile(ctx.host.user, tile, &r.tile.t);
    }
    if (tile < 0)
        failure(ctx, r, c, "no tile at " + tile_text(c));
    return Res::Done;
}

void trail_sample(Trail &t, int32_t tile) {
    if (!t.active || tile < 0 || tile == t.last)
        return;
    t.tiles.push_back(tile);
    t.last = tile;
}

/* How the trail compares with the last path query from the same start tile. */
const char *path_match(const Runner &r) {
    const Trail &t = r.trail;
    if (!t.active || !r.path.have || !r.path.ok || !r.path.p.reachable || r.path.from != t.start)
        return "none";
    const fgp_path &p = r.path.p;
    const size_t n = t.tiles.size();
    if (n > static_cast<size_t>(p.length))
        return "diverged";
    for (size_t i = 0; i < n && i < static_cast<size_t>(p.tile_count); ++i)
        if (t.tiles[i] != p.tiles[i])
            return "diverged";
    return n == static_cast<size_t>(p.length) ? "full" : "prefix";
}

Res exec(Ctx &ctx, Runner &r, const Command &c) {
    switch (c.op) {
    case Op::Profile:
        if (ctx.profile != c.name) {
            error(ctx, r, "script is for profile '" + c.name + "', running '" + ctx.profile + "'");
            return Res::Stop;
        }
        return Res::Done;
    case Op::Device:
        if (device::ScriptState *s = device::script_state(ctx))
            s->family = c.ival;
        return Res::Done;
    case Op::Timeout:
        r.deadline_us = r.start_us + c.dur_us;
        return Res::Done;
    case Op::Preset:
        if (fgp_preset_apply(&ctx, c.name.c_str()) != FGP_OK) {
            error(ctx, r, "preset '" + c.name + "' not applied: " + ctx.last_error);
            return Res::Stop;
        }
        return Res::Done;
    case Op::WaitUntil: {
        std::string why;
        if (eval_all(ctx, c, &why, nullptr))
            return Res::Done;
        r.last_why = why;
        return Res::Block;
    }
    case Op::Wait:
        if (c.polls ? r.polls >= r.target_poll : ctx.now_us >= r.target_us)
            return Res::Done;
        return Res::Block;
    case Op::Expect: {
        std::string first;
        std::vector<std::string> all;
        if (!eval_all(ctx, c, &first, &all))
            for (const std::string &w : all)
                failure(ctx, r, c, w);
        return Res::Done;
    }
    case Op::Press:
    case Op::Hold:
    case Op::Stick:
    case Op::Trigger:
    case Op::HoldWith:
        return exec_input(ctx, r, c);
    case Op::Key: {
        const int32_t key = ctx.host.resolve_key(ctx.host.user, c.name.c_str());
        if (key < 0) {
            error(ctx, r, "unknown key '" + c.name + "'");
            return Res::Stop;
        }
        if (c.ival != 2)
            ctx.host.inject_key(ctx.host.user, key, 1);
        if (c.ival != 1)
            ctx.host.inject_key(ctx.host.user, key, 0);
        return Res::Done;
    }
    case Op::Host:
        if (r.host == HostCmd::None) {
            const int32_t id = ctx.host.resolve_action(ctx.host.user, c.name.c_str());
            if (id < 0) {
                error(ctx, r, "unknown host action '" + c.name + "'");
                return Res::Stop;
            }
            queue_cmd(ctx, r, FGP_CMD_HOST_ACTION, id, 0,
                      FGP_PHASE_WORLD | FGP_PHASE_COMBAT_TURN | FGP_PHASE_WORLDMAP,
                      "action '" + c.name + "'");
            return Res::Block;
        }
        return finish_cmd(ctx, r, c);
    case Op::MoveTo:
        if (r.host == HostCmd::None) {
            int32_t tile = -1;
            if (!resolve_tile(ctx, r, c, &tile))
                return Res::Stop;
            if (tile < 0) {
                failure(ctx, r, c, "no tile at " + tile_text(c));
                return Res::Done;
            }
            queue_cmd(ctx, r, FGP_CMD_MOVE_TO_TILE, tile, c.run ? 1 : 0,
                      FGP_PHASE_WORLD | FGP_PHASE_COMBAT_TURN, fmt("move to tile %d", tile));
            return Res::Block;
        }
        return finish_cmd(ctx, r, c);
    case Op::StopMove:
        if (r.host == HostCmd::None) {
            queue_cmd(ctx, r, FGP_CMD_STOP_MOVE, 0, 0, FGP_PHASE_WORLD | FGP_PHASE_COMBAT_TURN,
                      "stop move");
            return Res::Block;
        }
        return finish_cmd(ctx, r, c);
    case Op::QueryPath:
    case Op::QueryTile:
        return exec_query(ctx, r, c);
    case Op::Dump:
        return exec_dump(ctx, r, c);
    case Op::FrameCheck:
        return exec_frame_check(ctx, r, c);
    case Op::SnapshotUi:
    case Op::SnapshotScene:
        return exec_snapshot(ctx, r, c);
    case Op::Step: {
        const int need = c.ival > 0 ? c.ival : kDefaultStepPolls;
        const bool drained = device::script::pending(ctx) == 0 && r.host != HostCmd::Queued;
        const std::string sig = screen_signature(ctx);
        if (drained && sig == r.sig)
            ++r.stable;
        else
            r.stable = drained ? 1 : 0;
        r.sig = sig;
        r.last_why = "input not drained or screen not stable";
        return r.stable >= need ? Res::Done : Res::Block;
    }
    case Op::WalkGraph:
        return exec_walk(ctx, r, c);
    case Op::WalkRoute:
        if (r.trace) {
            error(ctx, r, "walk_route inside trace start/stop");
            return Res::Stop;
        }
        return exec_route(ctx, r, c);
    case Op::Trace:
        return exec_trace(ctx, r, c);
    case Op::ChooseAudit:
        return exec_audit(ctx, r, c);
    case Op::Drill:
        return exec_drill(ctx, r, c);
    case Op::HexProbe: {
        if (c.probe_off) {
            probe_stop(ctx, r.probe);
            return Res::Done;
        }
        TileSpec cur, out, clk;
        if (!c.probe_cursor.empty())
            parse_tile_spec(c.probe_cursor, &cur);
        if (!c.probe_outline.empty())
            parse_tile_spec(c.probe_outline, &out);
        if (!c.probe_click.empty())
            parse_tile_spec(c.probe_click, &clk);
        std::string err;
        if ((cur.kind != TileSpec::None || out.kind != TileSpec::None) &&
            !probe_start(ctx, r.probe, cur, out, &err)) {
            failure(ctx, r, c, "hex_probe: " + err);
            return Res::Done;
        }
        if (clk.kind != TileSpec::None && !probe_click(ctx, r.probe, clk, &err))
            failure(ctx, r, c, "hex_probe: " + err);
        return Res::Done;
    }
    case Op::Pin: {
        std::string err;
        if (!probe_pin(ctx, r.probe, c.name, &err))
            failure(ctx, r, c, "pin: " + err);
        return Res::Done;
    }
    case Op::Exit:
        return Res::Done;
    case Op::OpenScreen:
        if (!libscreens::open(ctx, c.name.c_str())) {
            error(ctx, r, "no library screen '" + c.name + "'");
            return Res::Stop;
        }
        return Res::Done;
    case Op::Focus:
        if (!focus::request_focus(ctx, c.name.c_str(), -1)) {
            error(ctx, r, "no node '" + c.name + "' on the focused screen");
            return Res::Stop;
        }
        return Res::Done;
    case Op::Graph:
        if (!focus::set_screen_enabled(ctx, c.name, c.ival != 0)) {
            error(ctx, r,
                  c.ival ? "graph on: screen '" + c.name + "' is not off"
                         : "graph off: no compiled graph '" + c.name + "'");
            return Res::Stop;
        }
        return Res::Done;
    case Op::Report: {
        std::string path, err;
        if (!report::write(ctx, "on_demand", &path, &err))
            failure(ctx, r, c, "report not written: " + err);
        else
            logf(ctx, FGP_LOG_INFO, "fgps:%d: report %s", c.line, path.c_str());
        return Res::Done;
    }
    }
    return Res::Done;
}

/* ---- module hooks ----------------------------------------------------------------------- */

bool h_init(Ctx &ctx, void **out) {
    Runner *r = new (std::nothrow) Runner();
    if (!r)
        return false;
    *out = r;
    if (ctx.script_path.empty())
        return true;
    r->phase = Phase::Loaded;
    r->status = "running";
    char *data = nullptr;
    size_t len = 0;
    if (!ctx.host.read_file) {
        r->load_error = "host has no read_file: cannot read " + ctx.script_path;
        return true;
    }
    if (!ctx.host.read_file(ctx.host.user, ctx.script_path.c_str(), &data, &len) || !data) {
        r->load_error = "cannot read script " + ctx.script_path;
        return true;
    }
    ParseError pe;
    if (!parse(data, len, &r->script, &pe)) {
        r->load_error = ctx.script_path + ":" + std::to_string(pe.line) + ": " + pe.message;
        r->load_error_line = pe.line;
        r->script.cmds.clear();
    }
    if (ctx.host.free_buffer)
        ctx.host.free_buffer(ctx.host.user, data);
    logf(ctx, FGP_LOG_INFO, "fgps: %s: %zu command(s)%s", ctx.script_path.c_str(),
         r->script.cmds.size(), r->load_error.empty() ? "" : " (not runnable)");
    return true;
}

void h_start(Ctx &ctx, void *p) {
    Runner &r = *static_cast<Runner *>(p);
    if (r.phase != Phase::Loaded)
        return;
    r.start_us = ctx.now_us;
    r.deadline_us = r.start_us + kDefaultTimeoutUs;
    if (!r.load_error.empty()) {
        error(ctx, r, r.load_error);
        return;
    }
    if (!check_condition_names(ctx, r))
        return;
    r.pc = 0;
    if (!device::script_state(ctx)) {
        error(ctx, r, "the device module is not running: no script device");
        return;
    }
    /* The pad connects as the family of a `device` line that precedes all pad input, so even
       the first poll reports it. */
    int32_t family = FGP_FAMILY_XBOX;
    for (const Command &c : r.script.cmds) {
        if (c.op == Op::Device)
            family = c.ival;
        if (c.op == Op::Device || c.op == Op::Press || c.op == Op::Hold || c.op == Op::Stick ||
            c.op == Op::Trigger || c.op == Op::HoldWith)
            break;
    }
    device::script::begin(ctx, family);
    r.phase = Phase::Running;
}

void h_tick(Ctx &ctx, void *p, uint64_t now_us) {
    Runner &r = *static_cast<Runner *>(p);
    if (r.phase != Phase::Running)
        return;
    ++r.polls;
    trail_sample(r.trail, ctx.host_state.player_tile);
    probe_tick(ctx, r.probe);
    if (r.trace)
        r.trace->sample(ctx); /* every tick of the open trace, before its commands run */
    while (r.phase == Phase::Running) {
        const Command *c = current(r);
        if (now_us >= r.deadline_us) {
            std::string msg = fmt("script timeout after %.1f s", ms(now_us - r.start_us) / 1000);
            if (c && r.entered && !r.last_why.empty())
                msg += ": " + r.last_why;
            timeout(ctx, r, msg);
            return;
        }
        if (!c) {
            finish(ctx, r, r.failures.empty() ? 0 : 1, r.failures.empty() ? "pass" : "fail");
            return;
        }
        if (!r.entered)
            enter(ctx, r, *c);
        const Res res = exec(ctx, r, *c);
        if (res == Res::Stop)
            return;
        if (res == Res::Block) {
            if (r.cmd_deadline_us && now_us >= r.cmd_deadline_us) {
                std::string msg = fmt("%s timed out after %.1f s", c->text.c_str(),
                                      ms(now_us - r.cmd_start_us) / 1000);
                if (!r.last_why.empty())
                    msg += ": " + r.last_why;
                timeout(ctx, r, msg);
            }
            return;
        }
        r.timings.push_back({c->line, c->text, r.cmd_start_us, now_us - r.cmd_start_us,
                             r.polls - r.cmd_start_poll});
        r.entered = false;
        if (c->op == Op::Exit) {
            finish(ctx, r, r.failures.empty() ? 0 : 1, r.failures.empty() ? "pass" : "fail");
            return;
        }
        ++r.pc;
    }
}

void h_safe_point(Ctx &ctx, void *p, fgp_phase phase) {
    Runner &r = *static_cast<Runner *>(p);
    if (r.phase != Phase::Running || r.host != HostCmd::Queued)
        return;
    if (!(r.host_cmd.phases & static_cast<uint32_t>(phase)))
        return;
    const bool move = r.host_cmd.type == FGP_CMD_MOVE_TO_TILE;
    const bool stop = r.host_cmd.type == FGP_CMD_STOP_MOVE;
    const int32_t before = (move || stop) ? live_player_tile(ctx) : -1;
    if (stop)
        trail_sample(r.trail, before); /* a tile entered since the last tick is not "after" */
    r.host_result = ctx.host.perform(ctx.host.user, &r.host_cmd);
    r.host = HostCmd::Performed;
    if (move && r.host_result) {
        r.trail = Trail();
        r.trail.active = true;
        r.trail.start = before;
        r.trail.last = before;
        r.trail.target = r.host_cmd.arg;
        r.trail.run = r.host_cmd.arg2 != 0;
    } else if (stop && r.trail.active) {
        r.trail.stop_index = static_cast<int>(r.trail.tiles.size());
        r.trail.stop_from = before;
    }
}

void add_tiles(cJSON *obj, const char *key, const int32_t *tiles, size_t n) {
    cJSON *arr = cJSON_AddArrayToObject(obj, key);
    for (size_t i = 0; arr && i < n; ++i)
        cJSON_AddItemToArray(arr, cJSON_CreateNumber(tiles[i]));
}

/* modules.harness.{trail,path,tile} (W01). */
void dump_walk(const Runner &r, cJSON *obj) {
    const Trail &t = r.trail;
    cJSON *tr = cJSON_AddObjectToObject(obj, "trail");
    if (tr) {
        cJSON_AddBoolToObject(tr, "active", t.active);
        cJSON_AddNumberToObject(tr, "start", t.start);
        cJSON_AddNumberToObject(tr, "target", t.target);
        cJSON_AddBoolToObject(tr, "run", t.run);
        add_tiles(tr, "tiles", t.tiles.data(), t.tiles.size());
        cJSON_AddNumberToObject(tr, "count", static_cast<double>(t.tiles.size()));
        cJSON_AddNumberToObject(tr, "last", t.last);
        cJSON_AddBoolToObject(tr, "stopped", t.stop_index >= 0);
        cJSON_AddNumberToObject(tr, "stop_from", t.stop_from);
        cJSON_AddNumberToObject(
            tr, "after_stop",
            t.stop_index >= 0 ? static_cast<double>(t.tiles.size()) - t.stop_index : -1);
        cJSON_AddStringToObject(tr, "path_match", path_match(r));
    }
    cJSON *pa = cJSON_AddObjectToObject(obj, "path");
    if (pa) {
        cJSON_AddBoolToObject(pa, "have", r.path.have);
        cJSON_AddNumberToObject(pa, "ok", r.path.ok);
        cJSON_AddNumberToObject(pa, "from", r.path.from);
        cJSON_AddNumberToObject(pa, "to", r.path.to);
        cJSON_AddBoolToObject(pa, "reachable", r.path.p.reachable != 0);
        cJSON_AddNumberToObject(pa, "length", r.path.p.length);
        cJSON_AddNumberToObject(pa, "ap_cost", r.path.p.ap_cost);
        add_tiles(pa, "tiles", r.path.p.tiles, static_cast<size_t>(r.path.p.tile_count));
    }
    cJSON *ti = cJSON_AddObjectToObject(obj, "tile");
    if (ti) {
        cJSON_AddBoolToObject(ti, "have", r.tile.have);
        cJSON_AddNumberToObject(ti, "ok", r.tile.ok);
        cJSON_AddNumberToObject(ti, "tile", r.tile.tile);
        cJSON_AddBoolToObject(ti, "valid", r.tile.t.valid != 0);
        cJSON_AddNumberToObject(ti, "x", r.tile.t.x);
        cJSON_AddNumberToObject(ti, "y", r.tile.t.y);
        cJSON_AddBoolToObject(ti, "walkable", r.tile.t.walkable != 0);
        cJSON_AddBoolToObject(ti, "in_scroll_bounds", r.tile.t.in_scroll_bounds != 0);
    }
}

void h_dump(Ctx &, void *p, cJSON *obj) {
    const Runner &r = *static_cast<Runner *>(p);
    cJSON_AddBoolToObject(obj, "running", r.phase == Phase::Loaded || r.phase == Phase::Running);
    cJSON_AddStringToObject(obj, "status", r.status);
    cJSON_AddNumberToObject(obj, "exit_code", r.exit_code);
    const Command *c = r.pc < r.script.cmds.size() ? &r.script.cmds[r.pc] : nullptr;
    cJSON_AddNumberToObject(obj, "line", c ? c->line : 0);
    cJSON_AddStringToObject(obj, "command", c ? c->text.c_str() : "");
    cJSON_AddNumberToObject(obj, "polls", r.polls);
    probe_dump(r.probe, obj);
    cJSON *f = cJSON_AddArrayToObject(obj, "failures");
    for (const Note &n : r.failures)
        cJSON_AddItemToArray(f,
                             cJSON_CreateString(fmt("%d: %s", n.line, n.message.c_str()).c_str()));
    dump_walk(r, obj);
    /* modules.harness.trace (T1.1): the open trace and the summary of the last one stopped */
    if (r.trace || r.have_trace_stats) {
        cJSON *t = cJSON_AddObjectToObject(obj, "trace");
        cJSON_AddBoolToObject(t, "open", r.trace != nullptr);
        cJSON_AddStringToObject(t, "name", r.trace_name.c_str());
        if (r.have_trace_stats) {
            cJSON_AddItemToObject(t, "motion", motion_json(r.trace_stats));
            cJSON_AddItemToObject(t, "camera", camera_json(r.trace_stats));
        }
    }
}

void h_shutdown(Ctx &ctx, void *p) {
    Runner *r = static_cast<Runner *>(p);
    if (r->phase == Phase::Running || r->phase == Phase::Loaded) {
        /* The game quit under the script: leave a result behind, but do not ask to exit. */
        r->exit_code = 3;
        r->status = "aborted";
        r->has_error = true;
        const Command *c = current(*r);
        r->error = {c ? c->line : 0, c ? c->text : std::string(),
                    "the context was destroyed before the script finished"};
        r->phase = Phase::Done;
        write_result(ctx, *r);
    }
    delete r;
}

} // namespace

bool running(Ctx &ctx) {
    const Runner *r = state(ctx);
    return r && (r->phase == Phase::Loaded || r->phase == Phase::Running);
}

int exit_code(Ctx &ctx) {
    const Runner *r = state(ctx);
    return r ? r->exit_code : -1;
}

const char *status(Ctx &ctx) {
    const Runner *r = state(ctx);
    return r ? r->status : "idle";
}

} // namespace harness
} // namespace fgp

extern const fgp::Module fgp_module_harness = {"harness",
                                               fgp::harness::h_init,
                                               fgp::harness::h_start,
                                               fgp::harness::h_tick,
                                               nullptr,
                                               fgp::harness::h_safe_point,
                                               nullptr,
                                               fgp::harness::h_dump,
                                               fgp::harness::h_shutdown};

namespace fgp {
namespace harness {
namespace {
Runner *state(Ctx &ctx) {
    return module_state<Runner>(ctx, fgp_module_harness);
}
} // namespace
} // namespace harness
} // namespace fgp

extern "C" int fgp_harness_running(fgp_ctx *ctx) {
    return ctx && fgp::harness::running(*ctx) ? 1 : 0;
}
