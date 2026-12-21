/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Pointer driver: placement and per-poll click sequencing. See driver.h. */

#include "pointer/driver.h"

#include "pointer/arbiter.h"
#include "tuning/tunables.h"

#include "cJSON.h"

#include <cmath>
#include <new>

namespace fgp {
namespace pointer {
namespace {

enum class StepKind : uint8_t { Move, Yield, Down, Up };

struct Step {
    StepKind kind;
    Space space;
    uint32_t button; /* FGP_PTR_* for Down/Up */
    int32_t x, y;
    bool leave; /* Move of a click: when it changes the spot, wait click_leave_polls more */
};

constexpr int kMaxSteps = 64; /* a click is 3 + hover + hold steps; room for a few queued */

/* Values from the tunables registry (see driver.h), refreshed when its generation moves. */
struct DriverTuning {
    int32_t click_hover_polls, click_leave_polls, click_hold_polls, world_inset_px;
};

struct DriverState {
    DriverTuning tuning{};
    bool tuning_loaded = false;
    uint32_t tuning_generation = 0;
    Step steps[kMaxSteps];
    int head = 0, count = 0;

    bool placed = false; /* placed since pad mode began */
    int32_t x = 0, y = 0;
    uint32_t buttons = 0;
    uint32_t held_after_queue = 0; /* button held once the queue drains (hold_click) */
    int32_t stall = 0;             /* polls to publish unchanged before the queue goes on */

    /* engine-move adoption */
    bool published = false;
    int32_t pub_x = 0, pub_y = 0, prev_pub_x = 0, prev_pub_y = 0;
    bool engine_seen = false;
    int32_t engine_x = 0, engine_y = 0;
    uint32_t adoptions = 0;
    uint32_t warps = 0;
    uint32_t clicks = 0;
};

DriverState *state(Ctx &ctx);

int32_t tunable_int(Ctx &ctx, const char *key, int32_t current) {
    return static_cast<int32_t>(std::lround(tunables::get(ctx, key, current)));
}

void load_tuning(Ctx &ctx, DriverState &s) {
    uint32_t gen = tunables::generation(ctx);
    if (s.tuning_loaded && gen == s.tuning_generation)
        return;
    DriverTuning &t = s.tuning;
    t.click_hover_polls = tunable_int(ctx, "pointer.click_hover_polls", t.click_hover_polls);
    t.click_leave_polls = tunable_int(ctx, "pointer.click_leave_polls", t.click_leave_polls);
    t.click_hold_polls = tunable_int(ctx, "pointer.click_hold_polls", t.click_hold_polls);
    t.world_inset_px = tunable_int(ctx, "pointer.world_inset_px", t.world_inset_px);
    s.tuning_generation = gen;
    s.tuning_loaded = true;
}

int32_t clamp(int32_t v, int32_t lo, int32_t hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

void clamp_to_screen(const Ctx &ctx, const DriverTuning &t, Space space, int32_t &x, int32_t &y) {
    const fgp_host_state &hs = ctx.host_state;
    int32_t inset = space == Space::World ? t.world_inset_px : 0;
    if (hs.screen_w > 2 * inset)
        x = clamp(x, inset, hs.screen_w - 1 - inset);
    if (hs.screen_h > 2 * inset)
        y = clamp(y, inset, hs.screen_h - 1 - inset);
}

void clear_queue(DriverState &s) {
    s.head = 0;
    s.count = 0;
    s.held_after_queue = 0;
    s.stall = 0;
}

bool room(const DriverState &s, int n) {
    return s.count + n <= kMaxSteps;
}

void push(DriverState &s, StepKind kind, Space space = Space::Ui, uint32_t button = 0,
          int32_t x = 0, int32_t y = 0, bool leave = false) {
    Step &st = s.steps[(s.head + s.count) % kMaxSteps];
    st.kind = kind;
    st.space = space;
    st.button = button;
    st.x = x;
    st.y = y;
    st.leave = leave;
    ++s.count;
}

void push_yields(DriverState &s, int32_t n) {
    for (int32_t i = 0; i < n; ++i)
        push(s, StepKind::Yield);
}

int32_t polls(int32_t v) {
    return v < 0 ? 0 : v;
}

uint32_t button_bit(Button b) {
    return b == Button::Right ? FGP_PTR_RIGHT : FGP_PTR_LEFT;
}

/* Accepting a request needs the driver running and the pad owning the pointer. */
DriverState *accepting(Ctx &ctx) {
    DriverState *s = state(ctx);
    if (!s)
        return nullptr;
    load_tuning(ctx, *s);
    if (input_mode(ctx) != InputMode::Pad) {
        logf(ctx, FGP_LOG_DEBUG, "pointer: request ignored in mouse mode");
        return nullptr;
    }
    return s;
}

void publish(Ctx &ctx, DriverState &s) {
    fgp_pointer &p = ctx.pointer;
    p.owned = s.placed ? 1u : 0u;
    p.x = s.placed ? s.x : 0;
    p.y = s.placed ? s.y : 0;
    p.buttons = s.placed ? s.buttons : 0u;
    p.wheel_x = 0;
    p.wheel_y = 0;
}

void drop_all(DriverState &s) {
    clear_queue(s);
    s.buttons = 0;
}

bool driver_init(Ctx &, void **out) {
    DriverState *s = new (std::nothrow) DriverState();
    if (!s)
        return false;
    *out = s;
    return true;
}

/* Runs queued steps up to the next Yield (the end of this poll). */
void run_queue(Ctx &ctx, DriverState &s) {
    while (s.count > 0) {
        Step st = s.steps[s.head];
        s.head = (s.head + 1) % kMaxSteps;
        --s.count;
        if (st.kind == StepKind::Yield)
            break;
        switch (st.kind) {
        case StepKind::Move: {
            int32_t x = st.x, y = st.y;
            clamp_to_screen(ctx, s.tuning, st.space, x, y);
            /* Compared with what the engine last saw: the published spot. Unpublished, the
               engine cursor sits wherever the mouse left it, maybe on a button. */
            const bool moved = !s.published || x != s.pub_x || y != s.pub_y;
            s.x = x;
            s.y = y;
            s.placed = true;
            if (st.leave && moved)
                s.stall += polls(s.tuning.click_leave_polls);
            break;
        }
        case StepKind::Down:
            s.buttons |= st.button;
            break;
        case StepKind::Up:
            s.buttons &= ~st.button;
            break;
        case StepKind::Yield:
            break;
        }
    }
}

void driver_tick(Ctx &ctx, void *p, uint64_t) {
    DriverState &s = *static_cast<DriverState *>(p);
    load_tuning(ctx, s);
    const int32_t ex = ctx.host_state.cursor_x, ey = ctx.host_state.cursor_y;
    const bool engine_moved = s.engine_seen && (ex != s.engine_x || ey != s.engine_y);
    s.engine_seen = true;
    s.engine_x = ex;
    s.engine_y = ey;

    if (input_mode(ctx) != InputMode::Pad) {
        drop_all(s);
        s.placed = false;
        s.published = false;
        publish(ctx, s);
        return;
    }

    /* Engine-move adoption: the engine cursor moved by itself, to somewhere we never put it
       (neither the last published spot nor the one before, which it may still be catching up
       from). Only while idle, so a click in flight keeps its spot. */
    if (engine_moved && s.placed && s.published && s.count == 0 && s.buttons == 0 &&
        !(ex == s.pub_x && ey == s.pub_y) && !(ex == s.prev_pub_x && ey == s.prev_pub_y)) {
        s.x = ex;
        s.y = ey;
        s.prev_pub_x = s.pub_x = ex;
        s.prev_pub_y = s.pub_y = ey;
        ++s.adoptions;
        logf(ctx, FGP_LOG_DEBUG, "pointer: adopted engine cursor at %d,%d", ex, ey);
    }

    /* A click that moved the pointer off its spot waits here (see driver.h: the engine leaves
       the old button on one poll and enters the new one on the next). */
    if (s.stall > 0)
        --s.stall;
    else
        run_queue(ctx, s);
    if (s.count == 0)
        s.held_after_queue = s.buttons;

    publish(ctx, s);
    if (!s.placed)
        return;
    if (!s.published || s.x != s.pub_x || s.y != s.pub_y) {
        s.prev_pub_x = s.published ? s.pub_x : s.x;
        s.prev_pub_y = s.published ? s.pub_y : s.y;
        s.pub_x = s.x;
        s.pub_y = s.y;
        s.published = true;
        if (ctx.host.warp_os_cursor) {
            ctx.host.warp_os_cursor(ctx.host.user, s.x, s.y);
            ++s.warps;
            note_warp(ctx);
        }
    }
}

void driver_reset(Ctx &ctx, void *p, ResetReason) {
    DriverState &s = *static_cast<DriverState *>(p);
    drop_all(s);
    publish(ctx, s);
}

void driver_dump(Ctx &, void *p, cJSON *obj) {
    DriverState &s = *static_cast<DriverState *>(p);
    cJSON_AddBoolToObject(obj, "owned", s.placed);
    cJSON_AddNumberToObject(obj, "x", s.x);
    cJSON_AddNumberToObject(obj, "y", s.y);
    cJSON_AddNumberToObject(obj, "buttons", s.buttons);
    cJSON_AddNumberToObject(obj, "queued_steps", s.count);
    cJSON_AddNumberToObject(obj, "clicks", s.clicks);
    cJSON_AddNumberToObject(obj, "warps", s.warps);
    cJSON_AddNumberToObject(obj, "adoptions", s.adoptions);
}

void driver_shutdown(Ctx &, void *p) {
    delete static_cast<DriverState *>(p);
}

} // namespace
} // namespace pointer
} // namespace fgp

extern const fgp::Module fgp_module_pointer_driver = {"pointer_driver",
                                                      fgp::pointer::driver_init,
                                                      nullptr,
                                                      fgp::pointer::driver_tick,
                                                      nullptr,
                                                      nullptr,
                                                      fgp::pointer::driver_reset,
                                                      fgp::pointer::driver_dump,
                                                      fgp::pointer::driver_shutdown};

namespace fgp {
namespace pointer {
namespace {
DriverState *state(Ctx &ctx) {
    return module_state<DriverState>(ctx, fgp_module_pointer_driver);
}
} // namespace

bool place(Ctx &ctx, int32_t x, int32_t y, Space space) {
    DriverState *s = accepting(ctx);
    if (!s || !room(*s, 1))
        return false;
    push(*s, StepKind::Move, space, 0, x, y);
    return true;
}

bool click(Ctx &ctx, int32_t x, int32_t y, Space space, Button b) {
    DriverState *s = accepting(ctx);
    if (!s || s->held_after_queue)
        return false;
    const int32_t hover = polls(s->tuning.click_hover_polls);
    const int32_t hold = polls(s->tuning.click_hold_polls);
    if (!room(*s, 4 + hover + hold))
        return false;
    const uint32_t bit = button_bit(b);
    push(*s, StepKind::Move, space, 0, x, y, true);
    push_yields(*s, hover);
    push(*s, StepKind::Down, space, bit);
    push_yields(*s, hold);
    push(*s, StepKind::Up, space, bit);
    push(*s, StepKind::Yield); /* the release is seen where the press was */
    ++s->clicks;
    return true;
}

bool hold_click(Ctx &ctx, int32_t x, int32_t y, Space space, Button b) {
    DriverState *s = accepting(ctx);
    if (!s || s->held_after_queue)
        return false;
    const int32_t hover = polls(s->tuning.click_hover_polls);
    if (!room(*s, 3 + hover))
        return false;
    const uint32_t bit = button_bit(b);
    push(*s, StepKind::Move, space, 0, x, y, true);
    push_yields(*s, hover);
    push(*s, StepKind::Down, space, bit);
    push(*s, StepKind::Yield);
    s->held_after_queue = bit;
    return true;
}

bool drag_to(Ctx &ctx, int32_t x, int32_t y, Space space) {
    DriverState *s = accepting(ctx);
    if (!s || !s->held_after_queue || !room(*s, 2))
        return false;
    push(*s, StepKind::Move, space, 0, x, y);
    push(*s, StepKind::Yield);
    return true;
}

bool release(Ctx &ctx) {
    DriverState *s = accepting(ctx);
    if (!s || !s->held_after_queue || !room(*s, 2))
        return false;
    push(*s, StepKind::Up, Space::Ui, s->held_after_queue);
    push(*s, StepKind::Yield);
    s->held_after_queue = 0;
    return true;
}

bool busy(Ctx &ctx) {
    DriverState *s = state(ctx);
    return s && (s->count > 0 || s->buttons != 0);
}

bool queued(Ctx &ctx) {
    DriverState *s = state(ctx);
    return s && s->count > 0;
}

void abandon(Ctx &ctx) {
    DriverState *s = state(ctx);
    if (!s)
        return;
    drop_all(*s);
    s->placed = false;
    s->published = false;
    publish(ctx, *s);
}

} // namespace pointer
} // namespace fgp
