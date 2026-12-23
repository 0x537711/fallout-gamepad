/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Device model: slot merging, deadzones, hysteresis, family, disconnect. See device.h. */

#include "device/device.h"

#include "device/script.h"
#include "tuning/tunables.h"

#include "cJSON.h"

#include <cmath>
#include <cstring>
#include <new>
#include <string>
#include <vector>

namespace fgp {
namespace device {
namespace {

struct DeviceTuning {
    double dz_l, dz_r, outer_l, outer_r, curve_l, curve_r, menu_engage, menu_release, trig_engage,
        trig_release;
};

struct SlotMemory {
    bool connected = false;
    uint32_t buttons = 0;
    bool trig_down[2] = {false, false}; /* activity edge detection, per slot */
};

struct DeviceState {
    DeviceTuning tuning{};
    bool tuning_loaded = false;
    uint32_t tuning_generation = 0;
    SlotMemory slots[FGP_MAX_DEVICE_SLOTS];
    Input in;
    uint32_t pressed = 0, released = 0;
    uint32_t prev_buttons = 0;
    uint32_t disconnects = 0;
    std::vector<std::string> unmapped_guids;
    uint32_t unmapped = 0;
    bool family_set = false;
    ScriptState script;
};

DeviceState *state(Ctx &ctx);

void load_tuning(Ctx &ctx, DeviceState &s) {
    const uint32_t gen = tunables::generation(ctx);
    if (s.tuning_loaded && gen == s.tuning_generation)
        return;
    DeviceTuning &t = s.tuning;
    t.dz_l = tunables::get(ctx, "stick.l.deadzone", 0.0);
    t.dz_r = tunables::get(ctx, "stick.r.deadzone", 0.0);
    t.outer_l = tunables::get(ctx, "stick.l.outer_deadzone", 1.0);
    t.outer_r = tunables::get(ctx, "stick.r.outer_deadzone", 1.0);
    t.curve_l = tunables::get(ctx, "stick.l.curve", 1.0);
    t.curve_r = tunables::get(ctx, "stick.r.curve", 1.0);
    t.menu_engage = tunables::get(ctx, "stick.menu_engage", 1.0);
    t.menu_release = tunables::get(ctx, "stick.menu_release", 1.0);
    t.trig_engage = tunables::get(ctx, "trigger.engage", 1.0);
    t.trig_release = tunables::get(ctx, "trigger.release", 1.0);
    s.tuning_generation = gen;
    s.tuning_loaded = true;
}

float mag(float x, float y) {
    return std::sqrt(x * x + y * y);
}

bool device_init(Ctx &, void **out) {
    DeviceState *s = new (std::nothrow) DeviceState();
    if (!s)
        return false;
    *out = s;
    return true;
}

/* Replace the real slots with the script device's state. */
void gate_in_script(Ctx &ctx, DeviceState &s, uint64_t now_us) {
    std::memset(ctx.devices, 0, sizeof ctx.devices);
    for (fgp_device_state &d : ctx.devices)
        d.struct_size = sizeof d;
    script_step(s.script, now_us);
    ctx.devices[0] = s.script.out;
}

void device_tick(Ctx &ctx, void *p, uint64_t now_us) {
    DeviceState &s = *static_cast<DeviceState *>(p);
    load_tuning(ctx, s);
    const DeviceTuning &t = s.tuning;

    if (s.script.active)
        gate_in_script(ctx, s, now_us);

    Input next;
    next.family = s.in.family;
    bool disconnected = false;
    float best_l = 0, best_r = 0;
    bool any_activity = false;

    for (int i = 0; i < FGP_MAX_DEVICE_SLOTS; ++i) {
        const fgp_device_state &d = ctx.devices[i];
        SlotMemory &m = s.slots[i];
        const bool conn = d.connected != 0;
        if (m.connected && !conn)
            disconnected = true;
        if (!conn) {
            m = SlotMemory();
            continue;
        }
        const bool fresh = !m.connected;

        const float lx = d.axes[FGP_AXIS_LX], ly = d.axes[FGP_AXIS_LY];
        const float rx = d.axes[FGP_AXIS_RX], ry = d.axes[FGP_AXIS_RY];
        const float lt = d.axes[FGP_AXIS_LT], rt = d.axes[FGP_AXIS_RT];

        /* Activity: press edges, a stick outside its deadzone, a trigger engaging. Input inside
           the deadzone (drift) never counts. */
        bool act = (d.buttons & ~m.buttons) != 0;
        if (mag(lx, ly) > t.dz_l || mag(rx, ry) > t.dz_r)
            act = true;
        const bool trig[2] = {lt >= t.trig_engage, rt >= t.trig_engage};
        if ((trig[0] && !m.trig_down[0]) || (trig[1] && !m.trig_down[1]))
            act = true;
        m.trig_down[0] = hysteresis(m.trig_down[0], lt, t.trig_engage, t.trig_release);
        m.trig_down[1] = hysteresis(m.trig_down[1], rt, t.trig_engage, t.trig_release);
        m.buttons = d.buttons;
        m.connected = true;

        if (act || (fresh && !s.family_set)) {
            next.family = d.family;
            s.family_set = true;
        }
        if (act)
            any_activity = true;

        /* Merge: OR buttons, the larger deflection per stick, the larger trigger. */
        next.connected = true;
        next.buttons |= d.buttons;
        float ox, oy;
        radial_deadzone(lx, ly, static_cast<float>(t.dz_l), static_cast<float>(t.outer_l), &ox,
                        &oy);
        response_curve(&ox, &oy, static_cast<float>(t.curve_l));
        if (mag(ox, oy) >= best_l) {
            best_l = mag(ox, oy);
            next.lx = ox;
            next.ly = oy;
        }
        radial_deadzone(rx, ry, static_cast<float>(t.dz_r), static_cast<float>(t.outer_r), &ox,
                        &oy);
        response_curve(&ox, &oy, static_cast<float>(t.curve_r));
        if (mag(ox, oy) >= best_r) {
            best_r = mag(ox, oy);
            next.rx = ox;
            next.ry = oy;
        }
        if (lt > next.lt)
            next.lt = lt;
        if (rt > next.rt)
            next.rt = rt;
    }

    /* Digital views of the merged analog state. */
    next.lt_down = hysteresis(s.in.lt_down, next.lt, static_cast<float>(t.trig_engage),
                              static_cast<float>(t.trig_release));
    next.rt_down = hysteresis(s.in.rt_down, next.rt, static_cast<float>(t.trig_engage),
                              static_cast<float>(t.trig_release));
    const float eng = static_cast<float>(t.menu_engage), rel = static_cast<float>(t.menu_release);
    const float ax = std::fabs(next.lx), ay = std::fabs(next.ly);
    const uint32_t prev = s.in.menu_dirs;
    struct Dir {
        uint32_t bit;
        float v;
        bool dominant;
    };
    const Dir dirs[4] = {{kMenuUp, -next.ly, ay >= ax},
                         {kMenuDown, next.ly, ay >= ax},
                         {kMenuLeft, -next.lx, ax > ay},
                         {kMenuRight, next.lx, ax > ay}};
    for (const Dir &dir : dirs) {
        const bool was = (prev & dir.bit) != 0;
        bool on = hysteresis(was, dir.v, eng, rel);
        if (!was && on && !dir.dominant)
            on = false; /* only the dominant axis engages: a diagonal is one direction */
        if (on)
            next.menu_dirs |= dir.bit;
    }
    const float rax = std::fabs(next.rx), ray = std::fabs(next.ry);
    const Dir rdirs[2] = {{kMenuUp, -next.ry, ray >= rax}, {kMenuDown, next.ry, ray >= rax}};
    for (const Dir &dir : rdirs) {
        const bool was = (s.in.rs_menu_dirs & dir.bit) != 0;
        bool on = hysteresis(was, dir.v, eng, rel);
        if (!was && on && !dir.dominant)
            on = false;
        if (on)
            next.rs_menu_dirs |= dir.bit;
    }
    next.activity = any_activity;

    s.pressed = next.buttons & ~s.prev_buttons;
    s.released = s.prev_buttons & ~next.buttons;
    s.prev_buttons = next.buttons;
    s.in = next;

    if (disconnected) {
        ++s.disconnects;
        emit_event(ctx, "{\"event\":\"release_all\",\"reason\":\"disconnect\"}");
        reset_all(ctx, ResetReason::Disconnect);
    }
}

void device_dump(Ctx &, void *p, cJSON *obj) {
    const DeviceState &s = *static_cast<DeviceState *>(p);
    cJSON_AddBoolToObject(obj, "connected", s.in.connected);
    cJSON_AddNumberToObject(obj, "family", s.in.family);
    cJSON_AddNumberToObject(obj, "buttons", s.in.buttons);
    cJSON_AddNumberToObject(obj, "menu_dirs", s.in.menu_dirs);
    cJSON_AddBoolToObject(obj, "lt_down", s.in.lt_down);
    cJSON_AddBoolToObject(obj, "rt_down", s.in.rt_down);
    cJSON_AddNumberToObject(obj, "disconnects", s.disconnects);
    cJSON_AddNumberToObject(obj, "unmapped", s.unmapped);
    cJSON_AddBoolToObject(obj, "script_active", s.script.active);
    cJSON_AddNumberToObject(obj, "script_pending", s.script.count);
}

void device_shutdown(Ctx &, void *p) {
    delete static_cast<DeviceState *>(p);
}

} // namespace

void radial_deadzone(float x, float y, float inner, float outer, float *ox, float *oy) {
    const float m = mag(x, y);
    if (m <= inner || m <= 0.0f) {
        *ox = 0.0f;
        *oy = 0.0f;
        return;
    }
    float scaled = 1.0f;
    if (outer > inner && m < outer)
        scaled = (m - inner) / (outer - inner);
    *ox = x / m * scaled;
    *oy = y / m * scaled;
}

void response_curve(float *x, float *y, float exponent) {
    if (exponent == 1.0f)
        return;
    const float m = mag(*x, *y);
    if (m <= 0.0f)
        return;
    const float k = std::pow(m, exponent) / m;
    *x *= k;
    *y *= k;
}

bool hysteresis(bool on, float v, float engage, float release) {
    if (on)
        return v >= release;
    return v >= engage;
}

} // namespace device
} // namespace fgp

extern const fgp::Module fgp_module_device = {"device",
                                              fgp::device::device_init,
                                              nullptr,
                                              fgp::device::device_tick,
                                              nullptr,
                                              nullptr,
                                              nullptr,
                                              fgp::device::device_dump,
                                              fgp::device::device_shutdown};

namespace fgp {
namespace device {
namespace {
DeviceState *state(Ctx &ctx) {
    return module_state<DeviceState>(ctx, fgp_module_device);
}
} // namespace

const Input &input(Ctx &ctx) {
    static const Input kNone;
    const DeviceState *s = state(ctx);
    return s ? s->in : kNone;
}

uint32_t buttons_pressed(Ctx &ctx) {
    const DeviceState *s = state(ctx);
    return s ? s->pressed : 0;
}

uint32_t buttons_released(Ctx &ctx) {
    const DeviceState *s = state(ctx);
    return s ? s->released : 0;
}

uint32_t disconnect_count(Ctx &ctx) {
    const DeviceState *s = state(ctx);
    return s ? s->disconnects : 0;
}

bool note_unmapped(Ctx &ctx, const char *guid, const char *name, uint16_t vid, uint16_t pid) {
    DeviceState *s = state(ctx);
    if (!s || !guid)
        return false;
    for (const std::string &g : s->unmapped_guids)
        if (g == guid)
            return false;
    s->unmapped_guids.emplace_back(guid);
    ++s->unmapped;
    cJSON *o = cJSON_CreateObject();
    if (!o)
        return true;
    cJSON_AddStringToObject(o, "event", "device.unmapped");
    cJSON_AddStringToObject(o, "guid", guid);
    cJSON_AddStringToObject(o, "name", name ? name : "");
    cJSON_AddNumberToObject(o, "vendor_id", vid);
    cJSON_AddNumberToObject(o, "product_id", pid);
    char *j = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    if (j) {
        emit_event(ctx, j);
        cJSON_free(j);
    }
    return true;
}

uint32_t unmapped_count(Ctx &ctx) {
    const DeviceState *s = state(ctx);
    return s ? s->unmapped : 0;
}

ScriptState *script_state(Ctx &ctx) {
    DeviceState *s = state(ctx);
    return s ? &s->script : nullptr;
}

} // namespace device
} // namespace fgp
