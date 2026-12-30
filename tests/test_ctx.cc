/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "doctest.h"

#include "core/ctx_internal.h"
#include "fallout_gamepad/fallout_gamepad.h"

#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

/* ---- a minimal recording host ---- */

struct Rec {
    std::vector<std::string> log;
    int get_state_calls = 0;
    const char *screen_tag = nullptr;
    uint64_t conditions = 0;
    uint32_t map_generation = 0;
    uint32_t seen_struct_size = 0;
    int32_t seen_player_tile = 0;
};

void h_get_state(void *u, fgp_host_state *out) {
    Rec *r = static_cast<Rec *>(u);
    ++r->get_state_calls;
    r->seen_struct_size = out->struct_size;
    r->seen_player_tile = out->player_tile;
    out->screen_w = 640;
    out->screen_h = 480;
    out->screen_tag = r->screen_tag;
    out->conditions = r->conditions;
    out->map_generation = r->map_generation;
}
int32_t h_resolve_key(void *, const char *) {
    return -1;
}
int32_t h_resolve_action(void *, const char *) {
    return -1;
}
void h_inject_key(void *, int32_t, int32_t) {}
int h_perform(void *, const fgp_command *) {
    return 0;
}
void h_log(void *u, int, const char *msg) {
    static_cast<Rec *>(u)->log.push_back(msg);
}

fgp_host make_host(Rec *rec) {
    fgp_host h;
    fgp_host_defaults(&h);
    h.user = rec;
    h.get_state = h_get_state;
    h.resolve_key = h_resolve_key;
    h.resolve_action = h_resolve_action;
    h.inject_key = h_inject_key;
    h.perform = h_perform;
    h.log = h_log;
    return h;
}

fgp_init make_init() {
    fgp_init i;
    fgp_init_defaults(&i);
    i.profile = "fo2";
    return i;
}

bool contains(const std::string &hay, const char *needle) {
    return hay.find(needle) != std::string::npos;
}

/* ---- test modules that record hook calls into a shared trace ---- */

std::vector<std::string> g_trace;
bool g_fail_init_b = false;

struct ModState {
    const char *name;
    int ticks = 0;
};

template <int N> struct TestMod {
    static const char *name() { return N == 0 ? "a" : "b"; }
    static bool init(fgp::Ctx &ctx, void **state) {
        g_trace.push_back(std::string("init:") + name());
        if (N == 1 && g_fail_init_b) {
            fgp::fail(ctx, FGP_E_INVALID_ARG, "module b refuses");
            return false;
        }
        ModState *s = new ModState;
        s->name = name();
        *state = s;
        return true;
    }
    static void start(fgp::Ctx &, void *) { g_trace.push_back(std::string("start:") + name()); }
    static void tick(fgp::Ctx &, void *state, uint64_t) {
        ++static_cast<ModState *>(state)->ticks;
        g_trace.push_back(std::string("tick:") + name());
    }
    static void notify(fgp::Ctx &, void *, fgp_notify_kind, int32_t, const fgp_rect *) {
        g_trace.push_back(std::string("notify:") + name());
    }
    static void safe_point(fgp::Ctx &, void *, fgp_phase) {
        g_trace.push_back(std::string("safe:") + name());
    }
    static void reset(fgp::Ctx &, void *, fgp::ResetReason why) {
        g_trace.push_back(std::string("reset:") + name() + ":" + fgp::reset_reason_name(why));
    }
    static void shutdown(fgp::Ctx &, void *state) {
        g_trace.push_back(std::string("shutdown:") + name());
        delete static_cast<ModState *>(state);
    }
};

const fgp::Module kModA = {"a",
                           TestMod<0>::init,
                           TestMod<0>::start,
                           TestMod<0>::tick,
                           TestMod<0>::notify,
                           TestMod<0>::safe_point,
                           TestMod<0>::reset,
                           nullptr,
                           TestMod<0>::shutdown};
const fgp::Module kModB = {"b",
                           TestMod<1>::init,
                           TestMod<1>::start,
                           TestMod<1>::tick,
                           TestMod<1>::notify,
                           TestMod<1>::safe_point,
                           TestMod<1>::reset,
                           nullptr,
                           TestMod<1>::shutdown};
const fgp::Module kModEmpty = {"empty", nullptr, nullptr, nullptr, nullptr,
                               nullptr, nullptr, nullptr, nullptr};
const fgp::Module *const kTestModules[] = {&kModA, &kModB, &kModEmpty, nullptr};

} // namespace

TEST_CASE("create and destroy with a minimal host") {
    Rec rec;
    fgp_host host = make_host(&rec);
    fgp_init init = make_init();
    fgp_ctx *ctx = fgp_create(&host, &init);
    REQUIRE(ctx != nullptr);
    CHECK(std::string(fgp_last_error(ctx)).empty());
    CHECK(fgp_api_version() == FGP_API_VERSION);
    fgp_destroy(ctx);
    fgp_destroy(nullptr);
}

TEST_CASE("fgp_create rejects a NULL required callback, naming it") {
    const char *names[] = {"get_state",  "resolve_key", "resolve_action",
                           "inject_key", "perform",     "log"};
    for (int i = 0; i < 6; ++i) {
        CAPTURE(names[i]);
        Rec rec;
        fgp_host host = make_host(&rec);
        switch (i) {
        case 0:
            host.get_state = nullptr;
            break;
        case 1:
            host.resolve_key = nullptr;
            break;
        case 2:
            host.resolve_action = nullptr;
            break;
        case 3:
            host.inject_key = nullptr;
            break;
        case 4:
            host.perform = nullptr;
            break;
        case 5:
            host.log = nullptr;
            break;
        }
        fgp_init init = make_init();
        CHECK(fgp_create(&host, &init) == nullptr);
        std::string err = fgp_last_error(nullptr);
        CHECK(contains(err, names[i]));
        CHECK(contains(err, "NULL"));
        if (i != 5) { /* with a log callback, the error is also logged */
            REQUIRE(!rec.log.empty());
            CHECK(contains(rec.log.back(), names[i]));
        }
    }
}

TEST_CASE("fgp_create rejects bad arguments and versions") {
    Rec rec;
    fgp_host host = make_host(&rec);
    fgp_init init = make_init();

    CHECK(fgp_create(nullptr, &init) == nullptr);
    CHECK(contains(fgp_last_error(nullptr), "host is NULL"));

    CHECK(fgp_create(&host, nullptr) == nullptr);
    CHECK(contains(fgp_last_error(nullptr), "init is NULL"));

    fgp_host small = host;
    small.struct_size = 8;
    CHECK(fgp_create(&small, &init) == nullptr);
    CHECK(contains(fgp_last_error(nullptr), "struct_size"));

    fgp_init bad = init;
    bad.struct_size = 0;
    CHECK(fgp_create(&host, &bad) == nullptr);
    CHECK(contains(fgp_last_error(nullptr), "struct_size"));

    bad = init;
    bad.api_version = 0;
    CHECK(fgp_create(&host, &bad) == nullptr);
    CHECK(contains(fgp_last_error(nullptr), "api_version"));

    bad.api_version = FGP_API_VERSION + 1;
    CHECK(fgp_create(&host, &bad) == nullptr);
    CHECK(contains(fgp_last_error(nullptr), "api_version"));

    /* a successful create clears the thread's create error */
    fgp_ctx *ctx = fgp_create(&host, &init);
    REQUIRE(ctx);
    CHECK(std::string(fgp_last_error(nullptr)).empty());
    fgp_destroy(ctx);
}

TEST_CASE("an older host struct: callbacks past its struct_size are ignored") {
    Rec rec;
    fgp_host host = make_host(&rec);
    /* pretend the adopter's fgp_host ended right after `log` */
    host.struct_size = static_cast<uint32_t>(offsetof(fgp_host, query_int));
    /* garbage past the declared size must not be copied */
    host.query_int = reinterpret_cast<int (*)(void *, const char *, int32_t, int32_t *)>(
        static_cast<uintptr_t>(0x1));
    fgp_init init = make_init();
    fgp_ctx *ctx = fgp_create(&host, &init);
    REQUIRE(ctx);
    CHECK(ctx->host.query_int == nullptr);
    CHECK(ctx->host.log == h_log);
    CHECK(ctx->host_struct_size == host.struct_size);
    fgp_destroy(ctx);
}

TEST_CASE("struct sizes are self-consistent") {
    /* every struct_size-carrying struct starts with it */
    CHECK(offsetof(fgp_host, struct_size) == 0);
    CHECK(offsetof(fgp_init, struct_size) == 0);
    CHECK(offsetof(fgp_host_state, struct_size) == 0);
    CHECK(offsetof(fgp_device_state, struct_size) == 0);
    CHECK(offsetof(fgp_command, struct_size) == 0);
    CHECK(offsetof(fgp_pointer, struct_size) == 0);
    CHECK(offsetof(fgp_draw_list, struct_size) == 0);
    CHECK(FGP_BTN_COUNT <= 32);

    fgp_host h;
    fgp_host_defaults(&h);
    CHECK(h.struct_size == sizeof(fgp_host));
    CHECK(h.get_state == nullptr);
    fgp_init i;
    fgp_init_defaults(&i);
    CHECK(i.struct_size == sizeof(fgp_init));
    CHECK(i.api_version == FGP_API_VERSION);
}

/* ABI lock for LP64 (Linux x86-64 / arm64). Fields may only be appended: appending grows a
 * size (update the number here and mention it in the commit); any change to an existing offset
 * is an ABI break. */
TEST_CASE("public struct layout is locked (LP64)") {
    if (sizeof(void *) != 8)
        return;
    CHECK(sizeof(fgp_rect) == 16);
    CHECK(sizeof(fgp_device_state) == 48);
    CHECK(offsetof(fgp_device_state, axes) == 12);
    CHECK(offsetof(fgp_device_state, caps) == 44);
    CHECK(sizeof(fgp_host_state) == 120);
    CHECK(offsetof(fgp_host_state, conditions) == 40);
    CHECK(offsetof(fgp_host_state, screen_tag) == 48);
    CHECK(offsetof(fgp_host_state, palette_generation) == 108);
    CHECK(offsetof(fgp_host_state, map_offset_x) == 112);
    CHECK(offsetof(fgp_host_state, map_offset_y) == 116);
    CHECK(sizeof(fgp_ui_window) == 40);
    CHECK(sizeof(fgp_ui_element) == 52);
    CHECK(sizeof(fgp_object) == 96);
    CHECK(sizeof(fgp_target_info) == 108);
    CHECK(sizeof(fgp_tile_info) == 32);
    CHECK(sizeof(fgp_path) == 272);
    CHECK(sizeof(fgp_worldmap_info) == 48);
    CHECK(sizeof(fgp_map_point) == 64);
    CHECK(sizeof(fgp_radial_item) == 68);
    CHECK(sizeof(fgp_command) == 32);
    CHECK(offsetof(fgp_command, target) == 8);
    CHECK(sizeof(fgp_host) == 8 + 8 + 34 * 8);
    CHECK(offsetof(fgp_host, get_state) == 16);
    CHECK(offsetof(fgp_host, log) == 16 + 5 * 8);
    CHECK(offsetof(fgp_host, intercept_actions) == 8 + 8 + 33 * 8);
    CHECK(sizeof(fgp_init) == 48);
    CHECK(sizeof(fgp_pointer) == 28);
    CHECK(sizeof(fgp_draw_cmd) == 60);
    CHECK(sizeof(fgp_image_info) == 24);
    CHECK(sizeof(fgp_draw_list) == 64);
}

TEST_CASE("fgp_tick pulls host state once per tick and copies the screen tag") {
    Rec rec;
    fgp_host host = make_host(&rec);
    fgp_init init = make_init();
    fgp_ctx *ctx = fgp_create(&host, &init);
    REQUIRE(ctx);

    char tag[16];
    std::strcpy(tag, "mainmenu");
    rec.screen_tag = tag;
    fgp_tick(ctx, 1000);
    CHECK(rec.get_state_calls == 1);
    CHECK(rec.seen_struct_size == sizeof(fgp_host_state));
    CHECK(rec.seen_player_tile == -1); /* pre-filled "unknown" */
    REQUIRE(ctx->host_state.screen_tag != nullptr);
    std::strcpy(tag, "clobbered"); /* the host's buffer may change after get_state */
    CHECK(std::string(ctx->host_state.screen_tag) == "mainmenu");
    CHECK(ctx->host_state.screen_w == 640);

    rec.screen_tag = nullptr;
    fgp_tick(ctx, 2000);
    CHECK(rec.get_state_calls == 2);
    CHECK(ctx->host_state.screen_tag == nullptr);
    CHECK(ctx->tick_count == 2);

    /* time never goes backwards */
    fgp_tick(ctx, 1500);
    CHECK(ctx->now_us == 2000);
    fgp_destroy(ctx);
}

TEST_CASE("fgp_register_condition") {
    Rec rec;
    fgp_host host = make_host(&rec);
    fgp_init init = make_init();
    fgp_ctx *ctx = fgp_create(&host, &init);
    REQUIRE(ctx);

    CHECK(fgp_register_condition(ctx, "combat", 1ull << 0) == FGP_OK);
    CHECK(fgp_register_condition(ctx, "dialog", 1ull << 63) == FGP_OK);
    CHECK(fgp_register_condition(ctx, "combat", 1ull << 0) == FGP_OK); /* idempotent */

    CHECK(fgp_register_condition(ctx, "combat", 1ull << 1) == FGP_E_INVALID_ARG);
    CHECK(contains(fgp_last_error(ctx), "combat"));
    CHECK(fgp_register_condition(ctx, "barter", 1ull << 0) == FGP_E_INVALID_ARG);
    CHECK(contains(fgp_last_error(ctx), "already 'combat'"));
    CHECK(fgp_register_condition(ctx, "two", 3) == FGP_E_INVALID_ARG);
    CHECK(fgp_register_condition(ctx, "zero", 0) == FGP_E_INVALID_ARG);
    CHECK(fgp_register_condition(ctx, "", 1ull << 2) == FGP_E_INVALID_ARG);
    CHECK(fgp_register_condition(ctx, "Upper", 1ull << 2) == FGP_E_INVALID_ARG);
    CHECK(fgp_register_condition(ctx, nullptr, 1ull << 2) == FGP_E_INVALID_ARG);
    CHECK(fgp_register_condition(nullptr, "x", 1ull << 2) == FGP_E_INVALID_ARG);
    std::string longname(64, 'a');
    CHECK(fgp_register_condition(ctx, longname.c_str(), 1ull << 2) == FGP_E_INVALID_ARG);
    longname.resize(63);
    CHECK(fgp_register_condition(ctx, longname.c_str(), 1ull << 2) == FGP_OK);

    uint64_t bit = 0;
    CHECK(fgp::condition_bit(*ctx, "dialog", &bit));
    CHECK(bit == (1ull << 63));
    CHECK_FALSE(fgp::condition_bit(*ctx, "barter", &bit));

    fgp_tick(ctx, 0);
    CHECK(fgp_register_condition(ctx, "late", 1ull << 5) == FGP_E_STATE);
    CHECK(contains(fgp_last_error(ctx), "first fgp_tick"));
    fgp_destroy(ctx);
}

TEST_CASE("module registry: hook order, start once, release-all, reverse shutdown") {
    g_trace.clear();
    g_fail_init_b = false;
    Rec rec;
    fgp_host host = make_host(&rec);
    fgp_init init = make_init();
    fgp::Ctx *ctx = fgp::create_with_modules(&host, &init, kTestModules);
    REQUIRE(ctx);
    CHECK(g_trace == std::vector<std::string>{"init:a", "init:b"});

    ModState *a = fgp::module_state<ModState>(*ctx, kModA);
    REQUIRE(a);
    CHECK(std::string(a->name) == "a");
    CHECK(fgp::module_state(*ctx, kModEmpty) == nullptr);

    g_trace.clear();
    fgp_tick(ctx, 10);
    fgp_tick(ctx, 20);
    CHECK(g_trace ==
          std::vector<std::string>{"start:a", "start:b", "tick:a", "tick:b", "tick:a", "tick:b"});
    CHECK(a->ticks == 2);

    g_trace.clear();
    fgp_notify(ctx, FGP_N_MOUSE_MOTION, 5, nullptr);
    CHECK(g_trace == std::vector<std::string>{"notify:a", "notify:b"});

    g_trace.clear();
    fgp_notify(ctx, FGP_N_FOCUS_LOST, 0, nullptr);
    CHECK(g_trace == std::vector<std::string>{"notify:a", "notify:b", "reset:a:focus_lost",
                                              "reset:b:focus_lost"});

    g_trace.clear();
    fgp_notify(ctx, 99, 0, nullptr);
    CHECK(g_trace.empty());

    g_trace.clear();
    rec.map_generation = 7;
    fgp_tick(ctx, 30);
    CHECK(g_trace ==
          std::vector<std::string>{"reset:a:map_change", "reset:b:map_change", "tick:a", "tick:b"});

    g_trace.clear();
    fgp_safe_point(ctx, FGP_PHASE_WORLD);
    fgp_safe_point(ctx, 3); /* not a single phase: ignored */
    CHECK(g_trace == std::vector<std::string>{"safe:a", "safe:b"});

    g_trace.clear();
    fgp_safe_point(ctx, FGP_PHASE_COMBAT_WAIT); /* F1: the other combatants' turns */
    fgp_safe_point(ctx, 16);                    /* no such phase: ignored */
    CHECK(g_trace == std::vector<std::string>{"safe:a", "safe:b"});

    g_trace.clear();
    fgp_destroy(ctx);
    CHECK(g_trace == std::vector<std::string>{"shutdown:b", "shutdown:a"});
}

TEST_CASE("module registry: a failing init aborts create and unwinds") {
    g_trace.clear();
    g_fail_init_b = true;
    Rec rec;
    fgp_host host = make_host(&rec);
    fgp_init init = make_init();
    CHECK(fgp::create_with_modules(&host, &init, kTestModules) == nullptr);
    CHECK(g_trace == std::vector<std::string>{"init:a", "init:b", "shutdown:a"});
    CHECK(contains(fgp_last_error(nullptr), "module b refuses"));
    g_fail_init_b = false;
}

TEST_CASE("stubs answer with defaults") {
    Rec rec;
    fgp_host host = make_host(&rec);
    fgp_init init = make_init();
    fgp_ctx *ctx = fgp_create(&host, &init);
    REQUIRE(ctx);

    fgp_pointer p;
    std::memset(&p, 0xAB, sizeof p);
    p.struct_size = sizeof p;
    fgp_get_pointer(ctx, &p);
    CHECK(p.struct_size == sizeof p);
    CHECK(p.owned == 0);
    CHECK(p.buttons == 0);

    /* an older, shorter fgp_pointer: nothing past its size is written */
    unsigned char buf[sizeof(fgp_pointer)];
    std::memset(buf, 0xCD, sizeof buf);
    fgp_pointer *small = reinterpret_cast<fgp_pointer *>(buf);
    small->struct_size = static_cast<uint32_t>(offsetof(fgp_pointer, x));
    fgp_get_pointer(ctx, small);
    CHECK(small->owned == 0);
    CHECK(buf[offsetof(fgp_pointer, x)] == 0xCD);

    const fgp_draw_list *dl = fgp_get_draw_list(ctx);
    REQUIRE(dl);
    CHECK(dl->struct_size == sizeof(fgp_draw_list));
    CHECK(dl->cmd_count == 0);
    CHECK(dl->image_count == 0);
    CHECK(dl->cmd_stride == sizeof(fgp_draw_cmd));
    CHECK(dl->image_stride == sizeof(fgp_image_info));

    double v = 1.0;
    CHECK(fgp_tunable_get(ctx, "walk.speed", &v) == FGP_E_NOT_FOUND);
    CHECK(contains(fgp_last_error(ctx), "walk.speed"));
    CHECK(fgp_tunable_set(ctx, "walk.speed", 2.0) == FGP_E_NOT_FOUND);
    CHECK(fgp_preset_apply(ctx, "no-such-preset") == FGP_E_NOT_FOUND);
    CHECK(fgp_harness_running(ctx) == 0);

    char *json = reinterpret_cast<char *>(1);
    CHECK(fgp_debug_dump_screen(ctx, &json) == FGP_E_UNSUPPORTED);
    CHECK(json == nullptr);
    CHECK(fgp_debug_dump_scene(ctx, &json) == FGP_E_UNSUPPORTED);
    CHECK(json == nullptr);

    fgp_register_condition(ctx, "combat", 1);
    rec.conditions = 1;
    rec.screen_tag = "main\"menu";
    fgp_tick(ctx, 5);
    CHECK(fgp_debug_state_json(ctx, &json) == FGP_OK);
    REQUIRE(json);
    std::string s = json;
    CHECK(contains(s, "\"api_version\":6"));
    CHECK(contains(s, "\"screen_tag\":\"main\\\"menu\""));
    CHECK(contains(s, "\"combat\":true"));
    CHECK(contains(s, "\"tick\":1"));
    fgp_free(json);
    fgp_free(nullptr);

    fgp_destroy(ctx);
}

namespace {
std::vector<std::string> g_events;
void sink(void *user, const char *ev) {
    CHECK(user == &g_events);
    g_events.push_back(ev);
}
} // namespace

TEST_CASE("event sink and device feed") {
    Rec rec;
    fgp_host host = make_host(&rec);
    fgp_init init = make_init();
    fgp_ctx *ctx = fgp_create(&host, &init);
    REQUIRE(ctx);

    g_events.clear();
    fgp_set_event_sink(ctx, sink, &g_events);
    fgp::emit_event(*ctx, "{\"event\":\"test\"}");
    fgp_set_event_sink(ctx, nullptr, nullptr);
    fgp::emit_event(*ctx, "{\"event\":\"dropped\"}");
    CHECK(g_events == std::vector<std::string>{"{\"event\":\"test\"}"});

    fgp_device_state st;
    std::memset(&st, 0, sizeof st);
    st.struct_size = sizeof st;
    st.connected = 1;
    st.buttons = 1u << FGP_BTN_SOUTH;
    st.axes[FGP_AXIS_LX] = 0.5f;
    fgp_feed_device(ctx, 1, &st);
    CHECK(ctx->devices[1].connected == 1);
    CHECK(ctx->devices[1].buttons == (1u << FGP_BTN_SOUTH));
    CHECK(ctx->devices[1].axes[FGP_AXIS_LX] == 0.5f);
    fgp_feed_device(ctx, 1, nullptr);
    CHECK(ctx->devices[1].connected == 0);

    size_t before = rec.log.size();
    fgp_feed_device(ctx, FGP_MAX_DEVICE_SLOTS, &st);
    fgp_feed_device(ctx, -1, &st);
    CHECK(rec.log.size() == before + 2);
    fgp_destroy(ctx);
}

TEST_CASE("FGP_IF_DISABLE_REAL_DEVICES ignores fed pads") {
    Rec rec;
    fgp_host host = make_host(&rec);
    fgp_init init = make_init();
    init.flags = FGP_IF_DISABLE_REAL_DEVICES;
    fgp_ctx *ctx = fgp_create(&host, &init);
    REQUIRE(ctx);
    fgp_device_state st;
    std::memset(&st, 0, sizeof st);
    st.struct_size = sizeof st;
    st.connected = 1;
    fgp_feed_device(ctx, 0, &st);
    CHECK(ctx->devices[0].connected == 0);
    fgp_destroy(ctx);
}

TEST_CASE("NULL contexts are harmless") {
    fgp_tick(nullptr, 0);
    fgp_notify(nullptr, FGP_N_FOCUS_LOST, 0, nullptr);
    fgp_feed_device(nullptr, 0, nullptr);
    fgp_safe_point(nullptr, FGP_PHASE_WORLD);
    fgp_set_event_sink(nullptr, nullptr, nullptr);
    fgp_debug_set_overlay(nullptr, 0);
    CHECK(fgp_get_draw_list(nullptr) == nullptr);
    CHECK(fgp_tunable_get(nullptr, "x", nullptr) == FGP_E_INVALID_ARG);
    char *json = nullptr;
    CHECK(fgp_debug_state_json(nullptr, &json) == FGP_E_INVALID_ARG);
    fgp_pointer p;
    p.struct_size = sizeof p;
    p.owned = 1;
    fgp_get_pointer(nullptr, &p);
    CHECK(p.owned == 0);
}
