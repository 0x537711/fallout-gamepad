/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Script device: timelines to fgp_device_state. See script.h. */

#include "device/script.h"

#include "device/device.h"

#include <cmath>
#include <cstring>

namespace fgp {
namespace device {

namespace {
float clamp01(float v) {
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}
} // namespace

void script_step(ScriptState &st, uint64_t now_us) {
    fgp_device_state &o = st.out;
    std::memset(&o, 0, sizeof o);
    o.struct_size = sizeof o;
    if (!st.active)
        return;
    o.connected = 1;
    o.family = st.family;
    ++st.polls;
    int keep = 0;
    for (int i = 0; i < st.count; ++i) {
        ScriptEntry e = st.entries[i];
        if (!e.anchored) { /* delays count from the first poll that sees the entry */
            e.start_us += now_us;
            e.end_us += now_us;
            e.anchored = true;
        }
        if (now_us < e.start_us) {
            st.entries[keep++] = e; /* not started */
            continue;
        }
        if (e.observed && now_us >= e.end_us)
            continue; /* finished */
        e.observed = true;
        switch (e.kind) {
        case ScriptKind::Button:
            o.buttons |= 1u << e.which;
            break;
        case ScriptKind::Stick:
            o.axes[e.which ? FGP_AXIS_RX : FGP_AXIS_LX] = e.x;
            o.axes[e.which ? FGP_AXIS_RY : FGP_AXIS_LY] = e.y;
            break;
        case ScriptKind::Trigger: {
            float &t = o.axes[e.which ? FGP_AXIS_RT : FGP_AXIS_LT];
            if (e.x > t)
                t = e.x;
            break;
        }
        }
        /* A zero-length entry is a one-poll tap: applied once, then retired. */
        if (e.end_us > e.start_us)
            st.entries[keep++] = e;
    }
    st.count = keep;
}

namespace script {
namespace {

bool add(Ctx &ctx, ScriptKind kind, int which, float x, float y, uint64_t hold_us,
         uint64_t delay_us) {
    ScriptState *s = script_state(ctx);
    if (!s || !s->active || s->count >= kScriptMaxEntries)
        return false;
    ScriptEntry e{};
    e.kind = kind;
    e.which = static_cast<uint8_t>(which);
    e.x = x;
    e.y = y;
    e.start_us = delay_us; /* relative until the next poll anchors it */
    e.end_us = e.start_us + hold_us;
    s->entries[s->count++] = e;
    return true;
}

} // namespace

bool active(Ctx &ctx) {
    const ScriptState *s = script_state(ctx);
    return s && s->active;
}

void begin(Ctx &ctx, int32_t family) {
    ScriptState *s = script_state(ctx);
    if (!s)
        return;
    s->active = true;
    s->family = family;
    s->count = 0;
    s->polls = 0;
    reset_all(ctx, ResetReason::ScriptBoundary);
}

void end(Ctx &ctx) {
    ScriptState *s = script_state(ctx);
    if (!s || !s->active)
        return;
    s->active = false;
    s->count = 0;
    /* the gate wrote the script pad into the shared slots; clear it so the pad disconnects */
    std::memset(ctx.devices, 0, sizeof ctx.devices);
    for (fgp_device_state &d : ctx.devices)
        d.struct_size = sizeof d;
    reset_all(ctx, ResetReason::ScriptBoundary);
}

void clear(Ctx &ctx) {
    if (ScriptState *s = script_state(ctx))
        s->count = 0;
}

int pending(Ctx &ctx) {
    const ScriptState *s = script_state(ctx);
    return s ? s->count : 0;
}

bool press(Ctx &ctx, fgp_button b, uint64_t delay_us) {
    return hold(ctx, b, 0, delay_us);
}

bool hold(Ctx &ctx, fgp_button b, uint64_t hold_us, uint64_t delay_us) {
    if (b < 0 || b >= FGP_BTN_COUNT)
        return false;
    return add(ctx, ScriptKind::Button, b, 0.0f, 0.0f, hold_us, delay_us);
}

bool stick(Ctx &ctx, int which, float x, float y, uint64_t hold_us, uint64_t delay_us) {
    if (which < 0 || which > 1)
        return false;
    const float m = std::sqrt(x * x + y * y);
    if (m > 1.0f) { /* a stick is a disc */
        x /= m;
        y /= m;
    }
    return add(ctx, ScriptKind::Stick, which, x, y, hold_us, delay_us);
}

bool trigger(Ctx &ctx, int which, float value, uint64_t hold_us, uint64_t delay_us) {
    if (which < 0 || which > 1)
        return false;
    return add(ctx, ScriptKind::Trigger, which, clamp01(value), 0.0f, hold_us, delay_us);
}

} // namespace script
} // namespace device
} // namespace fgp
