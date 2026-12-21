/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Input-mode arbiter. See arbiter.h. */

#include "pointer/arbiter.h"

#include "pointer/driver.h"
#include "tuning/tunables.h"

#include "cJSON.h"

#include <cmath>
#include <new>

namespace fgp {
namespace pointer {
namespace {

/* Values from the tunables registry (see arbiter.h), refreshed when its generation moves. */
struct ArbiterTuning {
    double stick_l_deadzone, stick_r_deadzone, trigger_engage;
    int64_t mouse_motion_px, mouse_motion_window_ms, warp_echo_polls;
};

constexpr uint64_t kUsPerMs = 1000; /* unit conversion, not a feel value */

struct ArbiterState {
    ArbiterTuning tuning{};
    bool tuning_loaded = false;
    uint32_t tuning_generation = 0;
    InputMode mode = InputMode::Mouse;
    uint64_t mode_since_us = 0;
    uint32_t flips = 0; /* mode changes this session (the B5 flap detector builds on this) */

    /* pad edges */
    uint32_t prev_buttons = 0;
    bool prev_trigger[2] = {false, false};
    bool deflected = false;

    /* mouse motion */
    int64_t motion_accum = 0;
    uint64_t motion_last_us = 0;
    bool motion_seen = false;
    uint64_t echo_until_tick = 0; /* motion before this tick_count is a warp echo */
    uint32_t echoes_dropped = 0;
    uint32_t deflected_motion_dropped = 0;

    /* resume-from-mouse */
    bool resume_pending = false;
    int32_t resume_x = 0, resume_y = 0;
};

ArbiterState *state(Ctx &ctx);

void switch_mode(Ctx &ctx, ArbiterState &s, InputMode to, const char *why) {
    if (s.mode == to)
        return;
    s.mode = to;
    s.mode_since_us = ctx.now_us;
    ++s.flips;
    s.motion_accum = 0;
    logf(ctx, FGP_LOG_DEBUG, "input mode -> %s (%s)", input_mode_name(to), why);
    if (to == InputMode::Mouse) {
        s.resume_pending = false;
        abandon(ctx);
        /* Mouse mode shows the engine cursor (the world module may have hidden it for the pad). */
        const fgp_host_state &hs = ctx.host_state;
        if (hs.cursor_hidden && ctx.host.set_engine_cursor) {
            int32_t mode = hs.cursor_mode == FGP_CURSOR_OTHER ? FGP_CURSOR_ARROW : hs.cursor_mode;
            ctx.host.set_engine_cursor(ctx.host.user, 1, mode);
        }
    } else {
        /* The pad never steers a pointer; the driver only places it to click. Hide the engine
           cursor so it does not sit on the focused button (mouse takeover shows it again). A
           module that wants it shown in pad mode (the combat destination hex) asks for it. */
        const fgp_host_state &hs = ctx.host_state;
        if (!hs.cursor_hidden && ctx.host.set_engine_cursor) {
            int32_t mode = hs.cursor_mode == FGP_CURSOR_OTHER ? FGP_CURSOR_ARROW : hs.cursor_mode;
            ctx.host.set_engine_cursor(ctx.host.user, 0, mode);
        }
        s.resume_pending = true;
        s.resume_x = ctx.host_state.cursor_x;
        s.resume_y = ctx.host_state.cursor_y;
    }
}

float stick_mag(float x, float y) {
    return std::sqrt(x * x + y * y);
}

int64_t as_int(double v) {
    return static_cast<int64_t>(std::llround(v));
}

void load_tuning(Ctx &ctx, ArbiterState &s) {
    uint32_t gen = tunables::generation(ctx);
    if (s.tuning_loaded && gen == s.tuning_generation)
        return;
    ArbiterTuning &t = s.tuning;
    t.stick_l_deadzone = tunables::get(ctx, "stick.l.deadzone", t.stick_l_deadzone);
    t.stick_r_deadzone = tunables::get(ctx, "stick.r.deadzone", t.stick_r_deadzone);
    t.trigger_engage = tunables::get(ctx, "trigger.engage", t.trigger_engage);
    t.mouse_motion_px = as_int(
        tunables::get(ctx, "pointer.mouse_motion_px", static_cast<double>(t.mouse_motion_px)));
    t.mouse_motion_window_ms = as_int(tunables::get(ctx, "pointer.mouse_motion_window_ms",
                                                    static_cast<double>(t.mouse_motion_window_ms)));
    t.warp_echo_polls = as_int(
        tunables::get(ctx, "pointer.warp_echo_polls", static_cast<double>(t.warp_echo_polls)));
    s.tuning_generation = gen;
    s.tuning_loaded = true;
}

bool arbiter_init(Ctx &, void **out) {
    ArbiterState *s = new (std::nothrow) ArbiterState();
    if (!s)
        return false;
    *out = s;
    return true;
}

void arbiter_tick(Ctx &ctx, void *p, uint64_t) {
    ArbiterState &s = *static_cast<ArbiterState *>(p);
    load_tuning(ctx, s);
    uint32_t buttons = 0;
    bool trig[2] = {false, false};
    bool deflected = false;
    for (const fgp_device_state &d : ctx.devices) {
        if (!d.connected)
            continue;
        buttons |= d.buttons;
        if (stick_mag(d.axes[FGP_AXIS_LX], d.axes[FGP_AXIS_LY]) > s.tuning.stick_l_deadzone ||
            stick_mag(d.axes[FGP_AXIS_RX], d.axes[FGP_AXIS_RY]) > s.tuning.stick_r_deadzone)
            deflected = true;
        if (d.axes[FGP_AXIS_LT] >= s.tuning.trigger_engage)
            trig[0] = true;
        if (d.axes[FGP_AXIS_RT] >= s.tuning.trigger_engage)
            trig[1] = true;
    }
    /* Buttons and triggers count on the press edge (a button held through a mouse takeover does
       not take the pointer back); a stick counts while it is out of the deadzone. */
    bool pressed = (buttons & ~s.prev_buttons) != 0 || (trig[0] && !s.prev_trigger[0]) ||
                   (trig[1] && !s.prev_trigger[1]);
    s.prev_buttons = buttons;
    s.prev_trigger[0] = trig[0];
    s.prev_trigger[1] = trig[1];
    s.deflected = deflected;
    if (pressed || deflected)
        switch_mode(ctx, s, InputMode::Pad, pressed ? "pad press" : "stick");
}

void arbiter_notify(Ctx &ctx, void *p, fgp_notify_kind kind, int32_t a, const fgp_rect *) {
    ArbiterState &s = *static_cast<ArbiterState *>(p);
    switch (kind) {
    case FGP_N_MOUSE_MOTION: {
        if (ctx.tick_count < s.echo_until_tick) {
            ++s.echoes_dropped;
            return;
        }
        if (s.mode == InputMode::Mouse)
            return;
        if (s.deflected) {
            /* Steam desktop layout: the stick also sends mouse motion. Stay in pad mode. */
            ++s.deflected_motion_dropped;
            s.motion_accum = 0;
            return;
        }
        load_tuning(ctx, s);
        const uint64_t window_us =
            static_cast<uint64_t>(s.tuning.mouse_motion_window_ms) * kUsPerMs;
        if (!s.motion_seen || ctx.now_us - s.motion_last_us > window_us)
            s.motion_accum = 0;
        s.motion_seen = true;
        s.motion_last_us = ctx.now_us;
        s.motion_accum += a < 0 ? -static_cast<int64_t>(a) : a;
        if (s.motion_accum > s.tuning.mouse_motion_px)
            switch_mode(ctx, s, InputMode::Mouse, "mouse motion");
        return;
    }
    case FGP_N_MOUSE_BUTTON:
        switch_mode(ctx, s, InputMode::Mouse, "mouse button");
        return;
    case FGP_N_KEYBOARD:
        switch_mode(ctx, s, InputMode::Mouse, "key");
        return;
    case FGP_N_TOUCH:
        switch_mode(ctx, s, InputMode::Mouse, "touch");
        return;
    default:
        return;
    }
}

void arbiter_dump(Ctx &, void *p, cJSON *obj) {
    ArbiterState &s = *static_cast<ArbiterState *>(p);
    cJSON_AddStringToObject(obj, "mode", input_mode_name(s.mode));
    cJSON_AddNumberToObject(obj, "mode_since_us", static_cast<double>(s.mode_since_us));
    cJSON_AddNumberToObject(obj, "flips", s.flips);
    cJSON_AddBoolToObject(obj, "stick_deflected", s.deflected);
    cJSON_AddNumberToObject(obj, "warp_echoes_dropped", s.echoes_dropped);
    cJSON_AddNumberToObject(obj, "deflected_motion_dropped", s.deflected_motion_dropped);
    cJSON_AddBoolToObject(obj, "resume_pending", s.resume_pending);
}

void arbiter_shutdown(Ctx &, void *p) {
    delete static_cast<ArbiterState *>(p);
}

} // namespace
} // namespace pointer
} // namespace fgp

extern const fgp::Module fgp_module_pointer_arbiter = {"pointer_arbiter",
                                                       fgp::pointer::arbiter_init,
                                                       nullptr,
                                                       fgp::pointer::arbiter_tick,
                                                       fgp::pointer::arbiter_notify,
                                                       nullptr,
                                                       nullptr,
                                                       fgp::pointer::arbiter_dump,
                                                       fgp::pointer::arbiter_shutdown};

namespace fgp {
namespace pointer {
namespace {
ArbiterState *state(Ctx &ctx) {
    return module_state<ArbiterState>(ctx, fgp_module_pointer_arbiter);
}
} // namespace

const char *input_mode_name(InputMode m) {
    return m == InputMode::Pad ? "pad" : "mouse";
}

InputMode input_mode(Ctx &ctx) {
    ArbiterState *s = state(ctx);
    return s ? s->mode : InputMode::Mouse;
}

uint64_t input_mode_since_us(Ctx &ctx) {
    ArbiterState *s = state(ctx);
    return s ? s->mode_since_us : 0;
}

bool stick_deflected(Ctx &ctx) {
    ArbiterState *s = state(ctx);
    return s && s->deflected;
}

bool take_resume_point(Ctx &ctx, int32_t *x, int32_t *y) {
    ArbiterState *s = state(ctx);
    if (!s || !s->resume_pending || s->mode != InputMode::Pad)
        return false;
    s->resume_pending = false;
    if (x)
        *x = s->resume_x;
    if (y)
        *y = s->resume_y;
    return true;
}

void note_warp(Ctx &ctx) {
    ArbiterState *s = state(ctx);
    if (!s)
        return;
    load_tuning(ctx, *s);
    /* tick_count already counts the tick in progress once it ends, hence the extra poll */
    const int64_t lag = s->tuning.warp_echo_polls < 0 ? 0 : s->tuning.warp_echo_polls;
    s->echo_until_tick = ctx.tick_count + 1 + static_cast<uint64_t>(lag);
}

} // namespace pointer
} // namespace fgp
