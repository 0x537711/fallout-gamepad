/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Gesture engine and the `gestures` module (see gesture.h). */

#include "input/gesture.h"

#include "device/device.h"
#include "tuning/tunables.h"

#include "cJSON.h"

#include <cmath>
#include <new>

extern const fgp::Module fgp_module_gestures;

namespace fgp {
namespace gesture {

namespace {

constexpr double kUsPerMs = 1000.0;

inline uint64_t bit(int i) {
    return uint64_t(1) << i;
}

const uint64_t kLsDirBits = bit(kLsUp) | bit(kLsDown) | bit(kLsLeft) | bit(kLsRight);
const uint64_t kRsDirBits = bit(kRsUp) | bit(kRsDown);

const char *const kInputNames[kInputCount] = {
    "a",         "b",         "x",          "y",     "view",      "guide",
    "menu",      "l3",        "r3",         "lb",    "rb",        "dpad_up",
    "dpad_down", "dpad_left", "dpad_right", "misc1", "paddle_l4", "paddle_r4",
    "paddle_l5", "paddle_r5", "touchpad",   "lt",    "rt",        "ls_up",
    "ls_down",   "ls_left",   "ls_right",   "rs_up", "rs_down"};
static_assert(sizeof kInputNames / sizeof kInputNames[0] == kInputCount, "input names");

} // namespace

const char *input_name(int input) {
    return input >= 0 && input < kInputCount ? kInputNames[input] : "?";
}

const char *kind_name(Kind k) {
    switch (k) {
    case Kind::None:
        return "none";
    case Kind::Press:
        return "press";
    case Kind::TapHold:
        return "tap_hold";
    case Kind::HoldConfirm:
        return "hold_confirm";
    case Kind::HoldRelease:
        return "hold_release";
    case Kind::HeldMode:
        return "held_mode";
    }
    return "?";
}

const char *ev_name(Ev e) {
    switch (e) {
    case Ev::Press:
        return "press";
    case Ev::Repeat:
        return "repeat";
    case Ev::Tap:
        return "tap";
    case Ev::Hold:
        return "hold";
    case Ev::Confirm:
        return "confirm";
    case Ev::Open:
        return "open";
    case Ev::Release:
        return "release";
    case Ev::Enter:
        return "enter";
    case Ev::Exit:
        return "exit";
    case Ev::Cancel:
        return "cancel";
    case Ev::Chord:
        return "chord";
    }
    return "?";
}

/* ---- Engine ------------------------------------------------------------------------------- */

void Engine::init(Ctx &ctx) {
    t_face_ = tunables::find(ctx, "hold.face_ms");
    t_rt_ = tunables::find(ctx, "hold.rt_ms");
    t_scale_ = tunables::find(ctx, "hold.scale");
    t_chord_ = tunables::find(ctx, "hold.recovery_chord_ms");
    t_nav_delay_ = tunables::find(ctx, "repeat.nav_delay_ms");
    t_nav_rate_ = tunables::find(ctx, "repeat.nav_rate_ms");
    t_nav_fast_ = tunables::find(ctx, "repeat.nav_fast_ms");
    t_nav_fast_after_ = tunables::find(ctx, "repeat.nav_fast_after_ms");
    t_adj_delay_ = tunables::find(ctx, "repeat.adjust_delay_ms");
    t_adj_rate_ = tunables::find(ctx, "repeat.adjust_rate_ms");
    t_aim_engage_ = tunables::find(ctx, "radial.deadzone");
    t_aim_latch_ = tunables::find(ctx, "radial.latch_ms");
    inited_ = true;
}

int Engine::resolve(Ctx &ctx, const char *key, int fallback, int input) const {
    if (!key)
        return fallback;
    int idx = tunables::find(ctx, key);
    if (idx < 0) {
        logf(ctx, FGP_LOG_WARN, "gesture: input '%s': unknown tunable '%s', using the default",
             input_name(input), key);
        return fallback;
    }
    return idx;
}

void Engine::set_spec(Ctx &ctx, int input, const Spec &s) {
    if (input < 0 || input >= kInputCount)
        return;
    if (!inited_)
        init(ctx);
    Resolved r;
    r.kind = s.kind;
    r.binding = s.binding;
    r.repeat = s.kind == Kind::Press ? s.repeat : Repeat::None;
    r.tap = s.tap;
    r.hold = s.hold;
    r.toggle = s.toggle;
    int def_thr = (input == kLT || input == kRT) ? t_rt_ : t_face_;
    r.threshold = resolve(ctx, s.threshold, def_thr, input);
    r.confirm = resolve(ctx, s.confirm, r.threshold, input);
    r.aim = s.aim;
    r.aim_engage = resolve(ctx, s.aim_engage, t_aim_engage_, input);
    r.aim_release = resolve(ctx, s.aim_release, r.aim_engage, input);
    r.aim_latch = resolve(ctx, s.aim_latch, t_aim_latch_, input);
    specs_[input] = r;
}

void Engine::clear_specs() {
    for (Resolved &r : specs_)
        r = Resolved();
}

double Engine::ms(Ctx &ctx, int idx) const {
    return tunables::value(ctx, idx);
}

double Engine::hold_ms(Ctx &ctx, int idx) const {
    return tunables::value(ctx, idx) * tunables::value(ctx, t_scale_);
}

void Engine::push(Ev type, int input, uint64_t t, const Btn *b) {
    Event e{};
    e.type = type;
    e.input = input;
    e.binding = b ? b->spec.binding : 0;
    e.t_us = t;
    (in_update_ ? events_ : pending_).push_back(e);
}

bool Engine::aim_latched(Ctx &ctx, const Btn &b, uint64_t now) const {
    if (b.aim_on)
        return true;
    if (!b.aim_valid)
        return false;
    return double(now - b.aim_off_t) <= ms(ctx, b.spec.aim_latch) * kUsPerMs;
}

void Engine::track_aim(Ctx &ctx, Btn &b, const Frame &f, uint64_t now) {
    if (b.spec.aim == AimStick::None)
        return;
    float x = 0, y = 0;
    float ml = std::hypot(f.lx, f.ly), mr = std::hypot(f.rx, f.ry);
    switch (b.spec.aim) {
    case AimStick::Left:
        x = f.lx, y = f.ly;
        break;
    case AimStick::Right:
        x = f.rx, y = f.ry;
        break;
    case AimStick::Either:
        if (mr > ml)
            x = f.rx, y = f.ry;
        else
            x = f.lx, y = f.ly;
        break;
    case AimStick::None:
        break;
    }
    float m = std::hypot(x, y);
    double engage = tunables::value(ctx, b.spec.aim_engage);
    double release = tunables::value(ctx, b.spec.aim_release);
    if (release > engage)
        release = engage;
    if (m > 0 && (b.aim_on ? m >= release : m >= engage)) {
        b.aim_on = true;
        b.aim_valid = true;
        b.used = true;
        b.ax = x / m;
        b.ay = y / m;
    } else if (b.aim_on) {
        b.aim_on = false;
        b.aim_off_t = now;
    }
}

void Engine::abort(int i, uint64_t now) {
    Btn &b = btn_[i];
    if (!b.down || b.suppressed)
        return;
    bool visible = b.open || (b.spec.kind == Kind::HoldConfirm && !b.done);
    if (visible)
        push(Ev::Cancel, i, now, &b);
    if (held_mode_ == i)
        held_mode_ = -1;
    b.suppressed = true;
    b.open = false;
    b.progress = 0;
}

void Engine::on_down(Ctx &ctx, int i, uint64_t now) {
    Btn &b = btn_[i];
    b = Btn();
    b.down = true;
    b.t_down = now;
    b.spec = specs_[i];
    switch (b.spec.kind) {
    case Kind::None:
        break;
    case Kind::Press:
        push(Ev::Press, i, now, &b);
        if (b.spec.repeat == Repeat::Nav)
            b.next_repeat = now + uint64_t(ms(ctx, t_nav_delay_) * kUsPerMs);
        else if (b.spec.repeat == Repeat::Adjust)
            b.next_repeat = now + uint64_t(ms(ctx, t_adj_delay_) * kUsPerMs);
        break;
    case Kind::HeldMode:
        if (held_mode_ >= 0 && held_mode_ != i) {
            b.suppressed = true; /* another held mode owns the stick */
            break;
        }
        held_mode_ = i;
        b.open = true;
        push(Ev::Enter, i, now, &b);
        break;
    case Kind::TapHold:
    case Kind::HoldConfirm:
    case Kind::HoldRelease:
        break;
    }
}

void Engine::on_held(Ctx &ctx, int i, uint64_t now) {
    Btn &b = btn_[i];
    if (b.suppressed)
        return;
    double el = double(now - b.t_down);
    switch (b.spec.kind) {
    case Kind::None:
    case Kind::HeldMode:
        break;
    case Kind::Press: {
        if (b.spec.repeat == Repeat::None || now < b.next_repeat)
            break;
        bool nav = b.spec.repeat == Repeat::Nav;
        double rate = ms(ctx, nav ? t_nav_rate_ : t_adj_rate_);
        if (rate <= 0) {
            b.spec.repeat = Repeat::None; /* repeat off */
            break;
        }
        push(Ev::Repeat, i, now, &b);
        if (nav) {
            double fast = ms(ctx, t_nav_fast_);
            if (fast > 0 &&
                double(b.next_repeat - b.t_down) >= ms(ctx, t_nav_fast_after_) * kUsPerMs)
                rate = fast;
        }
        uint64_t step = uint64_t(rate * kUsPerMs);
        b.next_repeat += step;
        if (b.next_repeat <= now)
            b.next_repeat = now + step; /* a long tick: no burst */
        break;
    }
    case Kind::TapHold: {
        if (b.done || !b.spec.hold)
            break;
        double thr = hold_ms(ctx, b.spec.threshold) * kUsPerMs;
        if (el >= thr) {
            b.done = true;
            b.progress = 0;
            push(Ev::Hold, i, now, &b);
        } else {
            b.progress = float(el / thr);
        }
        break;
    }
    case Kind::HoldConfirm: {
        if (b.done)
            break;
        double thr = hold_ms(ctx, b.spec.confirm) * kUsPerMs;
        if (el >= thr) {
            b.done = true;
            b.progress = 0;
            push(Ev::Confirm, i, now, &b);
        } else {
            b.progress = float(el / thr);
        }
        break;
    }
    case Kind::HoldRelease: {
        if (b.open)
            break;
        double thr = hold_ms(ctx, b.spec.threshold) * kUsPerMs;
        if (el >= thr) {
            b.open = true;
            b.progress = 0;
            push(Ev::Open, i, now, &b);
        } else {
            b.progress = float(el / thr);
        }
        break;
    }
    }
}

void Engine::on_up(Ctx &ctx, int i, uint64_t now) {
    Btn &b = btn_[i];
    if (b.suppressed) {
        b = Btn();
        return;
    }
    /* a threshold reached exactly at the release (or within a long tick) still counts */
    if (b.spec.kind != Kind::Press)
        on_held(ctx, i, now);
    b.down = false;
    b.progress = 0;
    double el = double(now - b.t_down);
    double thr = hold_ms(ctx, b.spec.threshold) * kUsPerMs;
    bool short_press = el < thr;
    switch (b.spec.kind) {
    case Kind::None:
    case Kind::Press:
        break;
    case Kind::TapHold:
    case Kind::HoldConfirm:
        if (!b.done && short_press && b.spec.tap)
            push(Ev::Tap, i, now, &b);
        break;
    case Kind::HoldRelease:
        if (b.open) {
            if (!b.spec.toggle) {
                push(Ev::Release, i, now, &b);
                Event &e = events_.back();
                e.aimed = aim_latched(ctx, b, now);
                e.ax = e.aimed ? b.ax : 0;
                e.ay = e.aimed ? b.ay : 0;
            }
        } else if (short_press && b.spec.tap) {
            push(Ev::Tap, i, now, &b);
        }
        break;
    case Kind::HeldMode: {
        push(Ev::Exit, i, now, &b);
        Event &e = events_.back();
        e.aimed = aim_latched(ctx, b, now);
        e.ax = e.aimed ? b.ax : 0;
        e.ay = e.aimed ? b.ay : 0;
        if (held_mode_ == i)
            held_mode_ = -1;
        if (short_press && !b.used && b.spec.tap)
            push(Ev::Tap, i, now, &b);
        break;
    }
    }
    b.open = false;
}

const std::vector<Event> &Engine::update(Ctx &ctx, const Frame &f, uint64_t now) {
    if (!inited_)
        init(ctx);
    events_.swap(pending_);
    pending_.clear();
    in_update_ = true;

    /* the left stick counts again once it has been neutral */
    if (ls_gate_ && f.connected && f.lx == 0 && f.ly == 0)
        ls_gate_ = false;
    Frame g = f;
    if (ls_gate_) {
        g.down &= ~kLsDirBits;
        g.lx = g.ly = 0;
    }
    /* the same for the right stick (its analogue value and the RS up/down) */
    if (rs_gate_ && f.connected && f.rx == 0 && f.ry == 0)
        rs_gate_ = false;
    if (rs_gate_) {
        g.down &= ~kRsDirBits;
        g.rx = g.ry = 0;
    }

    /* recovery chord: neither button's own gesture while both are down */
    const int kView = FGP_BTN_BACK, kMenu = FGP_BTN_START;
    bool both = (g.down & bit(kView)) && (g.down & bit(kMenu));
    if (both && !chord_on_) {
        chord_on_ = true;
        chord_fired_ = false;
        chord_t_ = now;
        for (int i : {kView, kMenu}) {
            if (btn_[i].down) {
                abort(i, now);
            } else {
                btn_[i] = Btn();
                btn_[i].down = true;
                btn_[i].t_down = now;
                btn_[i].suppressed = true;
            }
        }
    } else if (!both) {
        chord_on_ = false;
    }

    for (int i = 0; i < kInputCount; ++i) {
        bool d = (g.down & bit(i)) != 0;
        Btn &b = btn_[i];
        if (d && !b.down) {
            on_down(ctx, i, now);
            if (!b.suppressed)
                track_aim(ctx, b, g, now);
        } else if (!d && b.down) {
            if (!b.suppressed)
                track_aim(ctx, b, g, now);
            on_up(ctx, i, now);
        } else if (d) {
            if (!b.suppressed)
                track_aim(ctx, b, g, now);
            on_held(ctx, i, now);
        }
    }

    if (chord_on_ && !chord_fired_ && double(now - chord_t_) >= hold_ms(ctx, t_chord_) * kUsPerMs) {
        chord_fired_ = true;
        push(Ev::Chord, -1, now);
    }

    in_update_ = false;
    return events_;
}

void Engine::release_all(uint64_t now) {
    for (int i = 0; i < kInputCount; ++i)
        abort(i, now);
    held_mode_ = -1;
    ls_gate_ = true;
    rs_gate_ = true;
}

void Engine::cancel(int input, uint64_t now) {
    if (input >= 0 && input < kInputCount)
        abort(input, now);
}

void Engine::mark_used(int input) {
    if (input >= 0 && input < kInputCount && btn_[input].down)
        btn_[input].used = true;
}

bool Engine::down(int input) const {
    return input >= 0 && input < kInputCount && btn_[input].down;
}

bool Engine::suppressed(int input) const {
    return input >= 0 && input < kInputCount && btn_[input].down && btn_[input].suppressed;
}

bool Engine::active(int input) const {
    return input >= 0 && input < kInputCount && btn_[input].down && !btn_[input].suppressed &&
           btn_[input].open;
}

float Engine::progress(int input) const {
    if (input < 0 || input >= kInputCount || !btn_[input].down || btn_[input].suppressed)
        return 0;
    return btn_[input].progress;
}

bool Engine::aim(int input, float *x, float *y) const {
    if (input < 0 || input >= kInputCount)
        return false;
    const Btn &b = btn_[input];
    if (!b.down || b.suppressed || !b.aim_valid)
        return false;
    if (x)
        *x = b.ax;
    if (y)
        *y = b.ay;
    return true;
}

void Engine::dump(cJSON *obj) const {
    cJSON_AddBoolToObject(obj, "ls_live", !ls_gate_);
    cJSON_AddBoolToObject(obj, "rs_live", !rs_gate_);
    cJSON_AddStringToObject(obj, "held_mode", held_mode_ >= 0 ? input_name(held_mode_) : "");
    cJSON_AddBoolToObject(obj, "chord_down", chord_on_);
    cJSON *held = cJSON_AddArrayToObject(obj, "held");
    for (int i = 0; i < kInputCount; ++i) {
        const Btn &b = btn_[i];
        if (!b.down)
            continue;
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "input", input_name(i));
        cJSON_AddStringToObject(o, "kind", kind_name(b.spec.kind));
        cJSON_AddNumberToObject(o, "binding", b.spec.binding);
        cJSON_AddNumberToObject(o, "since_us", static_cast<double>(b.t_down));
        cJSON_AddBoolToObject(o, "suppressed", b.suppressed);
        cJSON_AddBoolToObject(o, "active", b.open);
        cJSON_AddBoolToObject(o, "done", b.done);
        cJSON_AddNumberToObject(o, "progress", b.progress);
        cJSON_AddItemToArray(held, o);
    }
}

/* ---- module ------------------------------------------------------------------------------- */

namespace {

struct State {
    Engine engine;
    FrameFilter filter = nullptr;
};

State *state(Ctx &ctx) {
    return module_state<State>(ctx, fgp_module_gestures);
}

bool g_init(Ctx &, void **out) {
    State *s = new (std::nothrow) State();
    if (!s)
        return false;
    *out = s;
    return true;
}

void g_start(Ctx &ctx, void *st) {
    static_cast<State *>(st)->engine.init(ctx);
}

const std::vector<Event> &run_impl(Ctx &ctx, State &s, const Frame &f);

/* Feed the merged device state of this tick (the device module runs just before). */
void g_tick(Ctx &ctx, void *st, uint64_t) {
    const device::Input &in = device::input(ctx);
    Frame f;
    f.down = in.buttons;
    if (in.lt_down)
        f.down |= bit(kLT);
    if (in.rt_down)
        f.down |= bit(kRT);
    if (in.menu_dirs & device::kMenuUp)
        f.down |= bit(kLsUp);
    if (in.menu_dirs & device::kMenuDown)
        f.down |= bit(kLsDown);
    if (in.menu_dirs & device::kMenuLeft)
        f.down |= bit(kLsLeft);
    if (in.menu_dirs & device::kMenuRight)
        f.down |= bit(kLsRight);
    if (in.rs_menu_dirs & device::kMenuUp)
        f.down |= bit(kRsUp);
    if (in.rs_menu_dirs & device::kMenuDown)
        f.down |= bit(kRsDown);
    f.lx = in.lx;
    f.ly = in.ly;
    f.rx = in.rx;
    f.ry = in.ry;
    f.connected = in.connected;
    State &s = *static_cast<State *>(st);
    if (s.filter)
        s.filter(ctx, f);
    run_impl(ctx, s, f);
}

void g_reset(Ctx &ctx, void *st, ResetReason) {
    static_cast<State *>(st)->engine.release_all(ctx.now_us);
}

void g_dump(Ctx &, void *st, cJSON *obj) {
    static_cast<State *>(st)->engine.dump(obj);
}

void g_shutdown(Ctx &, void *st) {
    delete static_cast<State *>(st);
}

} // namespace

Engine *engine(Ctx &ctx) {
    State *s = state(ctx);
    return s ? &s->engine : nullptr;
}

namespace {
const std::vector<Event> &run_impl(Ctx &ctx, State &s, const Frame &f) {
    const std::vector<Event> &ev = s.engine.update(ctx, f, ctx.now_us);
    for (const Event &e : ev) {
        if (e.type != Ev::Chord)
            continue;
        logf(ctx, FGP_LOG_INFO, "gesture: recovery chord, releasing everything");
        emit_event(ctx, "{\"event\":\"release_all\",\"reason\":\"recovery_chord\"}");
        reset_all(ctx, ResetReason::RecoveryChord); /* Cancel events arrive next tick */
    }
    return ev;
}
} // namespace

const std::vector<Event> &run(Ctx &ctx, const Frame &f) {
    static const std::vector<Event> kNone;
    State *s = state(ctx);
    return s ? run_impl(ctx, *s, f) : kNone;
}

void set_frame_filter(Ctx &ctx, FrameFilter filter) {
    if (State *s = state(ctx))
        s->filter = filter;
}

const std::vector<Event> &events(Ctx &ctx) {
    static const std::vector<Event> kNone;
    State *s = state(ctx);
    return s ? s->engine.events() : kNone;
}

} // namespace gesture
} // namespace fgp

extern const fgp::Module fgp_module_gestures = {
    "gestures", fgp::gesture::g_init,  fgp::gesture::g_start, fgp::gesture::g_tick,    nullptr,
    nullptr,    fgp::gesture::g_reset, fgp::gesture::g_dump,  fgp::gesture::g_shutdown};
