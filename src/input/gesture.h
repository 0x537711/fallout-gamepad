/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Gesture engine (architecture 3.2, UX 2.2). Turns per-tick digital input (buttons, triggers past
 * their hysteresis, left-stick menu directions) plus the two sticks into gesture events. It knows
 * nothing about actions: the binding layer (L06) tells it, per input, which gesture *shape* the
 * input has in the active context (a Spec) and maps the events back to actions through the
 * opaque Spec::binding id.
 *
 * Shapes (Spec::kind):
 *   Press        Press on down; optional navigation or adjuster repeat (Repeat events).
 *   TapHold      Tap on release before the threshold; Hold once at the threshold while held.
 *   HoldConfirm  Tap on release before the threshold (if enabled); Confirm when the confirm time
 *                completes; a release in between does nothing. progress() is 0..1.
 *   HoldRelease  Wheels: Tap on release before the threshold; Open at the threshold; Release on
 *                the release after that, carrying the latched aim (what the stick pointed at).
 *                With Spec::toggle the release after Open reports nothing.
 *   HeldMode     LT camera, LB loot, a held select.browse: Enter on down, Exit on release (with the
 *                latched aim). A release before the threshold with the mode unused (no aim
 *                engaged, no mark_used) also reports Tap, after Exit. Only one held mode can be
 *                active: a second held-mode input pressed meanwhile is ignored until released.
 *
 * Rules shared by all shapes:
 *   - Latch: the Spec in force when the input went down owns everything up to its release, even
 *     if set_spec changes it meanwhile.
 *   - Suppression: release_all() (context/screen/modal change, focus loss, disconnect, ...) and
 *     cancel() report Cancel for an input in an open/active/confirming state and then ignore
 *     every held input until it is released. release_all() also holds both sticks until each
 *     returns to neutral (ls_live(), rs_live()). Triggers and the RS up/down need no extra gate:
 *     as held inputs they are suppressed until released.
 *   - Recovery chord: View (FGP_BTN_BACK) + Menu (FGP_BTN_START) both down. From that moment
 *     neither button reports anything until it is released (a pending gesture of either is
 *     cancelled, an active one reports Cancel); held for hold.recovery_chord_ms, one Chord event.
 *     A Press-shaped binding on either button already fired on its own down.
 *   - Every hold threshold (Spec::threshold, Spec::confirm, the chord) is multiplied by
 *     hold.scale. Repeat timings and aim latches are not hold thresholds and do not scale.
 *
 * Aim (HoldRelease, HeldMode): from the input's down, the chosen stick's direction is tracked.
 * It engages at aim_engage and lets go below aim_release (hysteresis); after letting go the last
 * direction still counts for aim_latch ms, so letting go of stick and button together keeps it.
 *
 * Every threshold is a tunable key (data/tunables.json); Spec carries keys, resolved by set_spec.
 * Defaults: threshold hold.face_ms (triggers: hold.rt_ms); aim radial.deadzone / radial.latch_ms.
 *
 * Module `gestures` owns one Engine per context and runs right after the device module. Its tick
 * feeds the merged device state into update(); the binding layer reads the tick's events with
 * events() and sets Specs with engine(). reset hooks call release_all().
 */
#ifndef FGP_INPUT_GESTURE_H
#define FGP_INPUT_GESTURE_H

#include "core/ctx_internal.h"

#include <cstdint>
#include <vector>

namespace fgp {
namespace gesture {

/** Digital inputs: 0 .. FGP_BTN_COUNT-1 are fgp_button, then the triggers, the left-stick
 *  menu directions and the right stick's up / down. */
enum Input : int {
    kLT = FGP_BTN_COUNT,
    kRT,
    kLsUp,
    kLsDown,
    kLsLeft,
    kLsRight,
    kRsUp,
    kRsDown,
    kInputCount
};
static_assert(kInputCount <= 64, "Frame::down is a 64-bit set");

const char *input_name(int input);

enum class Kind : uint8_t { None, Press, TapHold, HoldConfirm, HoldRelease, HeldMode };
enum class Repeat : uint8_t { None, Nav, Adjust };
enum class AimStick : uint8_t { None, Left, Right, Either };

const char *kind_name(Kind k);

/** What an input means in the active context. Keys are tunable keys (or aliases); nullptr picks
 *  the default. Unknown keys are logged by set_spec and fall back to the default. */
struct Spec {
    Kind kind = Kind::None;
    int32_t binding = 0;          /* opaque, reported with every event of this input */
    Repeat repeat = Repeat::None; /* Press only */
    bool tap = true;              /* TapHold, HoldConfirm, HoldRelease, HeldMode: report Tap */
    bool hold = true;             /* TapHold: report Hold */
    bool toggle = false; /* HoldRelease: no Release event after Open (the wheel stays open) */
    const char *threshold = nullptr; /* tap/hold boundary, ms */
    const char *confirm = nullptr;   /* HoldConfirm completion time, ms (default: threshold) */
    AimStick aim = AimStick::None;
    const char *aim_engage = nullptr;  /* deflection, default radial.deadzone */
    const char *aim_release = nullptr; /* deflection, default = aim_engage */
    const char *aim_latch = nullptr;   /* ms, default radial.latch_ms */
};

enum class Ev : uint8_t {
    Press,
    Repeat,
    Tap,
    Hold,
    Confirm,
    Open,
    Release,
    Enter,
    Exit,
    Cancel,
    Chord
};

const char *ev_name(Ev e);

struct Event {
    Ev type;
    int input;       /* -1 for Chord */
    int32_t binding; /* of the Spec latched at the input's down */
    uint64_t t_us;
    bool aimed;   /* Release, Exit: the stick pointed somewhere (latched) */
    float ax, ay; /* that direction (unit vector, +y down) */
};

/** One tick of input. Sticks are after deadzones (0 inside the deadzone), -1..1, +y down. */
struct Frame {
    uint64_t down = 0; /* bit i = Input i down */
    float lx = 0, ly = 0, rx = 0, ry = 0;
    /* a pad is connected; a frame without one reads 0 but is not a neutral stick (the gates
       stay shut across a disconnect until the reconnected pad reads neutral) */
    bool connected = true;
};

class Engine {
public:
    /** Resolve the default keys. Call once with a context that has the tunables module. */
    void init(Ctx &ctx);

    /** Meaning of `input` from now on (does not affect an input already down: latch). */
    void set_spec(Ctx &ctx, int input, const Spec &spec);
    /** Every input back to Kind::None. */
    void clear_specs();

    /** Process one tick. Returns the events of this tick, including those produced by
     *  release_all/cancel since the previous update. */
    const std::vector<Event> &update(Ctx &ctx, const Frame &f, uint64_t now_us);
    const std::vector<Event> &events() const { return events_; }

    /** Release-all: Cancel active gestures, ignore held inputs until released, hold the left
     *  stick until neutral. */
    void release_all(uint64_t now_us);
    /** Cancel one input's gesture (e.g. B while a bumper is held); it is ignored until
     *  released. */
    void cancel(int input, uint64_t now_us);
    /** Mark a HeldMode as used (e.g. the camera panned): its release is no longer a tap. */
    void mark_used(int input);

    bool down(int input) const;
    bool suppressed(int input) const;
    /** HoldRelease past its threshold, HeldMode entered. */
    bool active(int input) const;
    /** 0..1 towards the hold threshold (HoldConfirm: the confirm time); 0 when not pending. */
    float progress(int input) const;
    /** The left stick counts (false after release_all until it has been neutral). */
    bool ls_live() const { return !ls_gate_; }
    /** The right stick counts (false after release_all until it has been neutral). */
    bool rs_live() const { return !rs_gate_; }
    /** Hold the left stick until it has been neutral, without releasing anything else (a wheel
     *  steered by the left stick has closed: walking must not resume under a deflected stick). */
    void gate_ls() { ls_gate_ = true; }
    /** The same for the right stick (hold RB's action wheel, steered by it, has closed: a stick
     *  still pointing at the picked wedge must not start a browse). */
    void gate_rs() { rs_gate_ = true; }
    /** The held-mode input owning the right stick, or -1. */
    int held_mode() const { return held_mode_; }
    /** Current aim of `input` (latched included). */
    bool aim(int input, float *x, float *y) const;
    bool chord_down() const { return chord_on_; }

    void dump(cJSON *obj) const;

private:
    struct Resolved {
        Kind kind = Kind::None;
        int32_t binding = 0;
        Repeat repeat = Repeat::None;
        bool tap = true, hold = true, toggle = false;
        int threshold = -1, confirm = -1;
        AimStick aim = AimStick::None;
        int aim_engage = -1, aim_release = -1, aim_latch = -1;
    };
    struct Btn {
        bool down = false;
        bool suppressed = false; /* ignore until released */
        bool done = false;       /* hold/confirm fired: release reports nothing (or Release) */
        bool open = false;       /* HoldRelease opened, HeldMode entered */
        bool used = false;       /* HeldMode: aim engaged or mark_used */
        uint64_t t_down = 0;
        uint64_t next_repeat = 0;
        float progress = 0;
        Resolved spec; /* latched at down */
        /* aim */
        bool aim_on = false, aim_valid = false;
        float ax = 0, ay = 0;
        uint64_t aim_off_t = 0;
    };

    int resolve(Ctx &ctx, const char *key, int fallback, int input) const;
    double ms(Ctx &ctx, int idx) const;
    double hold_ms(Ctx &ctx, int idx) const;
    void push(Ev type, int input, uint64_t t, const Btn *b = nullptr);
    void on_down(Ctx &ctx, int i, uint64_t now);
    void on_up(Ctx &ctx, int i, uint64_t now);
    void on_held(Ctx &ctx, int i, uint64_t now);
    void track_aim(Ctx &ctx, Btn &b, const Frame &f, uint64_t now);
    void abort(int i, uint64_t now);
    bool aim_latched(Ctx &ctx, const Btn &b, uint64_t now) const;

    Resolved specs_[kInputCount];
    Btn btn_[kInputCount];
    std::vector<Event> events_, pending_;
    int t_face_ = -1, t_rt_ = -1, t_scale_ = -1, t_chord_ = -1;
    int t_nav_delay_ = -1, t_nav_rate_ = -1, t_nav_fast_ = -1, t_nav_fast_after_ = -1;
    int t_adj_delay_ = -1, t_adj_rate_ = -1;
    int t_aim_engage_ = -1, t_aim_latch_ = -1;
    bool ls_gate_ = false;
    bool rs_gate_ = false;
    int held_mode_ = -1;
    bool chord_on_ = false, chord_fired_ = false;
    uint64_t chord_t_ = 0;
    bool inited_ = false;
    bool in_update_ = false;
};

/** The context's engine (nullptr when the module is not running). */
Engine *engine(Ctx &ctx);
/** Feed one frame at ctx.now_us (the module tick does this from the device state). A Chord
 *  event runs fgp::reset_all(RecoveryChord) and emits {"event":"release_all",...}. */
const std::vector<Event> &run(Ctx &ctx, const Frame &f);
/** Events of the current tick (empty when the module is not running). */
const std::vector<Event> &events(Ctx &ctx);

/** Optional per-tick input remap (the binding layer: southpaw, mirrored or swapped buttons).
 *  The module tick calls it on the frame built from the merged device state, before update(). */
using FrameFilter = void (*)(Ctx &ctx, Frame &f);
void set_frame_filter(Ctx &ctx, FrameFilter filter);

} // namespace gesture
} // namespace fgp

#endif
