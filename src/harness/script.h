/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * `.fgps` harness scripts, v1 grammar (architecture §6.4). Parsing only; runner.h executes.
 *
 * One command per line. `#` starts a comment (at the start of a line or of a token). Tokens are
 * separated by blanks; "double quotes" keep blanks inside a token. A first comment of the form
 * `# fgps vN` declares the grammar version; only v1 is accepted. Unknown commands, bad arguments
 * and unknown names are errors carrying the 1-based line number.
 *
 *   Durations   <number><unit>, unit ms | s | m: 500ms, 1.5s, 2m
 *   Predicates  <path><op><value>, op = != < <= > >=. <path> is a state-JSON path (dots, [n] for
 *               array elements; keys containing dots such as tunable names match greedily) or an
 *               alias: screen, context, focus (runner.cc kAliases). `conditions=a,!b` holds
 *               when condition a is set and b is not. A path starting `engine.` reads the host
 *               JSON instead (host->dump_host_json, what `dump` writes as NAME.host.json), e.g.
 *               `engine.inv.item1.pid=8` (V01). `PATH=none` also holds when PATH is absent
 *               (an item gone from a map), `PATH!=none` needs it present and not null.
 *
 *   profile NAME              the script's profile; a different running profile is a script error
 *   device FAMILY             script pad family: generic xbox playstation nintendo steamdeck
 *                             steam_controller
 *   timeout DUR               whole-script watchdog, from the first tick (default 240 s)
 *   preset NAME               fgp_preset_apply
 *   wait_until PRED... [DUR]  block until every predicate holds; DUR bounds the wait (exit 3)
 *   wait DUR | wait N polls   block for a time or a number of polls
 *   expect PRED...            record a failure (exit 1 at the end) for each predicate that fails
 *   press BUTTON [N]          N one-poll taps, each followed by a release poll
 *   hold BUTTON DUR           hold, then release
 *   stick left|right X Y DUR  deflect (X, Y in -1..1, +y down), then neutral
 *   trigger lt|rt V DUR       pull to V (0..1), then release
 *   hold_with BUTTON PART [then PART]...
 *                             hold BUTTON while the parts run one after the other, then release
 *                             BUTTON together with the end of the last part (P01: browse is
 *                             `hold_with lb stick right 0 -1 300ms`). A PART is
 *                             `stick left|right X Y DUR`, `press BUTTON [N]` (taps of
 *                             kHoldWithTapUs, each followed by as long a gap), `hold BUTTON DUR`
 *                             or `wait DUR`. The first part starts kHoldWithLeadUs after BUTTON
 *                             goes down, so BUTTON's own gesture (a held mode) has begun.
 *                             hold, stick and trigger take a trailing `nowait`: the input is
 *                             scheduled and the script goes on at once (overlapping inputs, e.g.
 *                             LT held while the right stick pans); a later blocking input waits
 *                             until everything scheduled has finished
 *   key NAME [down|up]        engine logical key via host->inject_key (default: down then up)
 *   host ACTION               FGP_CMD_HOST_ACTION at the next safe point
 *   dump [NAME]               NAME.state.json, NAME.host.json and NAME.png into the dump dir
 *                             (the PNG is the next frame the host presents: the script waits
 *                             for it, up to 2 s, so the next command cannot change the screen
 *                             first)
 *   frame_check NAME [margin=N] [margins=black|skip] [exclude=on|off]
 *                             T1.6: NAME.raw.png (the engine frame) and NAME.png (the composited
 *                             output) of the same presented frame, plus NAME.state.json,
 *                             NAME.host.json and NAME.frame-check.json (harness/framecheck.h).
 *                             Any output pixel that differs from the scaled raw frame (RGB)
 *                             outside the overlay's drawn rects, each grown by N px (default
 *                             kFrameCheckMarginPx), is a failure; margins=black (default) also
 *                             needs the letterbox black. exclude=off compares the overlay rects
 *                             too and only records the count (the negative control: it must
 *                             find mismatches wherever the overlay drew). Needs the host's
 *                             capture_frame and read_file (else a script error) and the sdl2
 *                             overlay hook; skipped with a warning while a movie plays
 *   snapshot ui NAME          fgp_debug_dump_screen -> NAME.snapshot.json
 *   snapshot scene NAME       fgp_debug_dump_scene -> NAME.scene.json
 *   step [N]                  block until input is drained and the screen is stable for N polls
 *   walk_graph [OPTION=VALUE]...  live walk of the focused screen's graph (harness/walker.h):
 *                             report=FILE   walk report in the dump dir (default
 *                                           walk-<screen>.json)
 *                             frames=on|off one composited PNG per visited node (default off)
 *                             activate=none|safe  safe: activate each node named by safe=,
 *                                           back out with the nav.back binding, confirm the
 *                                           return (default none)
 *                             safe=NODE[,NODE...]  the activation whitelist (activate=safe)
 *                             screen=ID     the screen that must be on top (default: any)
 *                             lists=node|run  run: a list's up/down are tested too, pressed
 *                                           repeatedly until its end answers (the declared
 *                                           target or a bump; default node: skipped)
 *   move_to TILE [walk|run]   FGP_CMD_MOVE_TO_TILE at the next WORLD or COMBAT_TURN safe point
 *                             (default walk); refused = failure. Starts a new walk trail.
 *   stop_move                 FGP_CMD_STOP_MOVE at the next safe point; marks the trail
 *   query_path TILE           host->query_path -> state JSON modules.harness.path
 *   query_tile TILE           host->query_tile -> state JSON modules.harness.tile
 *   hex_probe [cursor=TILE] [outline=TILE] [click=TILE] | hex_probe off
 *                             world probe (harness/probe.h, C01): the engine's hex cursor via
 *                             pointer placement on query_tile(t).x/y and/or FGP_DRAW_HEX_OUTLINE
 *                             at a tile; click= one left click there through the pointer (the
 *                             mouse's own move-click path, T3.1)
 *   pin NAME                  pin the nearest candidate named NAME; state harness.pin.valid
 *                             follows query_object on its handle
 *   open_screen PAGE          open a library-drawn screen (controller | tuning | help; T01,
 *                             T3.4) on top,
 *                             the debug way in when the game's own entry (Options, Y) is not
 *                             reachable from the script
 *   graph off|on SCREEN       leave the focus graph of SCREEN (a screen id) out, or put it back:
 *                             with its graph out the screen runs the fallback ladder like an
 *                             unmapped one (focus.mode=fallback), so the ladder stays testable
 *                             on known screens. Error when SCREEN has no compiled graph (off)
 *                             or is not off (on). Lasts for the run unless turned back on
 *   focus NODE                move focus on the top screen to NODE (graph node id), e.g. to
 *                             reach a row after walk_graph left focus elsewhere; error when
 *                             no screen is focused or it has no such node
 *   walk_route ROUTE [report=NAME] [trace_csv=on|off]
 *                             mechanical walk report (harness/route.h, R02): play the route
 *                             file's stick legs (a relative ROUTE is taken from the script's
 *                             directory) and write NAME.json + NAME.md into the dump dir
 *                             (default route-<route name>[-<active preset>]); bounds violations
 *                             and stuck events are failures. The report carries the motion and
 *                             camera trace (harness/trace.h); trace_csv=on (default) also writes
 *                             every sample as NAME.trace.csv. Not allowed inside trace start/stop
 *   trace start NAME | trace stop
 *                             per-tick motion and camera trace (harness/trace.h, T1.1) of the
 *                             commands in between; stop writes NAME.trace.json
 *                             (data/schema/trace-report.schema.json) and NAME.trace.csv into the
 *                             dump dir and publishes the summary as state JSON
 *                             modules.harness.trace.{motion,camera} (so `expect
 *                             harness.trace.camera.after_release=0`). A start while a trace is
 *                             open, a stop without one, or a trace left open at the end of the
 *                             script is a parse error
 *   choose_audit [report=NAME] [still=DUR]
 *                             the choosing-things audit on the live scene (harness/audit.h,
 *                             R02): still (no input for DUR, default 60s), stepping, pointing,
 *                             highlight and drawn gates; NAME.json in the dump dir (default
 *                             choose-audit-NN); a failed gate is a failure
 *   drill choose SCENE [trials=N] [values=SET[,SET]...] [block=K] [seed=N] [walking=on]
 *               [human=on] [bot=on] [report=NAME]
 *                             the choose drill (harness/drill.h, R03; an owner tool): a flashing
 *                             arrow marks one random candidate, the player focuses it by any
 *                             means and presses A (intercepted: nothing happens in the game);
 *                             N trials (default 20) per value set, K trials per block (default
 *                             N, so set 1 then set 2 back to back; 1 alternates). SCENE is
 *                             sparse|row|crowd|stacked|fight (a label: the script loads the
 *                             save). A SET is a preset name, `default` (no overrides),
 *                             `current` (the values as they are) or `key=val;key=val`.
 *                             human=on lets the real pad through while the drill runs.
 *                             bot=on makes the script device do the choosing (D-pad right until
 *                             the focus is on the arrow's thing, then A): the smoke test.
 *                             Records drill-choose-SCENE.json/.md (or report=NAME) in the dump
 *                             dir. The command blocks until the trials are done.
 *   report [NAME]             write the session report now (tuning/report.h); NAME is
 *                             ignored by the writer and only labels the script line
 *   exit                      end the script here
 *
 * TILE (W01) is a tile number, or @DX,DY: the tile under the point DX, DY logical px from the
 * centre of the player's tile (query_tile(player_tile) + offset -> screen_to_tile), resolved
 * when the command runs. The walk trail (modules.harness.trail) lists every player tile entered
 * after move_to, how many after the stop was performed, and how it compares with the last
 * query_path (path_match: full, prefix, diverged, none).
 *
 * Buttons use positional names (the Xbox labels name the positions): a b x y (or south east west
 * north), lb rb, ls rs (stick clicks), view menu guide (or back start), dpad_up dpad_down
 * dpad_left dpad_right, misc1, paddle_l4 paddle_r4 paddle_l5 paddle_r5, touchpad.
 *
 * Adding a command (later tasks): add an Op, one row to kCommands in script.cc with its parser,
 * and its execution in runner.cc.
 */
#ifndef FGP_HARNESS_SCRIPT_H
#define FGP_HARNESS_SCRIPT_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace fgp {
namespace harness {

enum class Op {
    Profile,
    Device,
    Timeout,
    Preset,
    WaitUntil,
    Wait,
    Expect,
    Press,
    Hold,
    Stick,
    Trigger,
    Key,
    Host,
    Dump,
    SnapshotUi,
    SnapshotScene,
    Step,
    WalkGraph,
    MoveTo,
    StopMove,
    QueryPath,
    QueryTile,
    HexProbe,
    Pin,
    Exit,
    OpenScreen,
    Report,
    Focus,
    Graph,
    HoldWith,
    WalkRoute,
    ChooseAudit,
    Drill,
    FrameCheck,
    Trace
};

/* hold_with timing (harness pacing, not feel values) */
constexpr uint64_t kHoldWithLeadUs = 80000;
constexpr uint64_t kHoldWithTapUs = 60000;

enum class Cmp { Eq, Ne, Lt, Le, Gt, Ge };

const char *cmp_text(Cmp c);

struct Predicate {
    std::string path; /* as written (alias or state-JSON path) */
    Cmp cmp = Cmp::Eq;
    std::string value; /* as written, unquoted */
};

/** walk_graph options. */
struct WalkArgs {
    std::string report; /* file in the dump dir; empty = walk-<screen>.json */
    bool frames = false;
    bool activate_safe = false;
    std::vector<std::string> safe; /* node ids activated with activate=safe */
    std::string screen;            /* required top screen id; empty = any */
    bool list_runs = false;        /* lists=run */
};

/** `drill choose` arguments (the script parser fills them; drill.h runs them). */
struct DrillArgs {
    std::string scene;
    int trials = 20;               /* per value set */
    int block = 0;                 /* trials per block; 0 = trials */
    std::vector<std::string> sets; /* value sets, as written; empty = the values as they are */
    uint64_t seed = 0;             /* 0 = taken from the clock at start */
    bool walking = false;          /* only labels the records: the owner walks while choosing */
    bool human = false;            /* real pads stay on during the drill */
    bool bot = false;              /* the script device chooses (smoke tests): A when the focus is
                                      on the arrow's thing, else D-pad right */
    std::string report;            /* file stem in the dump dir; empty = drill-choose-<scene> */
};

/** frame_check options. */
struct FrameCheckArgs {
    int margin = -1;           /* px around each overlay rect; -1 = kFrameCheckMarginPx */
    bool margins_black = true; /* margins=black; false = skip */
    bool exclude = true;       /* exclude=off: compare the overlay rects too, only record */
};

struct Command {
    Op op = Op::Exit;
    int line = 0;
    std::string text;     /* the source line without its comment, trimmed */
    std::string name;     /* profile, preset, key, host action, dump/snapshot name */
    int32_t ival = 0;     /* button, family, stick/trigger side (0 left, 1 right), key phase
                             (0 tap, 1 down, 2 up), step/wait poll count, trace (1 start,
                             0 stop) */
    int32_t count = 1;    /* press repetitions */
    float x = 0, y = 0;   /* stick deflection; x = trigger value */
    uint64_t dur_us = 0;  /* duration (wait, hold, stick, trigger, timeout, wait_until) */
    bool has_dur = false; /* wait_until: an explicit bound was given */
    bool polls = false;   /* wait: ival counts polls instead of dur_us */
    std::vector<Predicate> preds;
    WalkArgs walk; /* walk_graph */
    /* move_to, query_path, query_tile: tile number in ival, or relative (@DX,DY) */
    bool tile_rel = false;
    int32_t tile_dx = 0, tile_dy = 0;
    bool run = false;    /* move_to */
    bool nowait = false; /* hold, stick, trigger: do not wait for the input to finish */
    /* hex_probe: specs as written (empty = not given); off = "hex_probe off" */
    std::string probe_cursor, probe_outline, probe_click;
    bool probe_off = false;
    /* hold_with: the button in ival, the parts here (ops Stick, Press, Hold, Wait), the whole
       hold in dur_us */
    std::vector<Command> with;
    /* walk_route: the route file as written; trace_csv=on|off */
    std::string path;
    bool trace_csv = true;
    DrillArgs drill;      /* drill choose */
    FrameCheckArgs frame; /* frame_check (NAME in name) */
};

struct Script {
    std::vector<Command> cmds;
};

struct ParseError {
    int line = 0; /* 1-based; 0 = not tied to a line */
    std::string message;
};

/** A TILE argument (tile number or @DX,DY) as hex_probe keeps it. kind None = not given;
 *  Player = relative to the player's tile centre. */
struct TileSpec {
    enum Kind { None, Tile, Player } kind = None;
    int32_t tile = -1;
    int32_t dx = 0, dy = 0;
};

/** "123" or "@-64,32" -> spec. false on anything else. */
bool parse_tile_spec(const std::string &s, TileSpec *out);

/** Parse a whole script. Returns false on the first error and fills *err. */
bool parse(const char *text, size_t len, Script *out, ParseError *err);

/** "500ms", "1.5s", "2m" -> microseconds. false on anything else. */
bool parse_duration(const std::string &s, uint64_t *us);

/** Button name -> fgp_button, or -1. */
int button_from_name(const std::string &name);

/** Family name -> fgp_family, or -1. */
int family_from_name(const std::string &name);

} // namespace harness
} // namespace fgp

#endif
