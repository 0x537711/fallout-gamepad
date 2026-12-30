/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* C99 smoke test of the public API. Built with -std=c99 -pedantic -Werror (ctest and CI job 5).
 * Uses only what a plain C adopter would: the public headers and a minimal host. */

#include "fallout_gamepad/fallout_gamepad.h"
#include "fallout_gamepad/fallout_gamepad_sdl2.h"

#include <stdio.h>
#include <string.h>

static int failures = 0;

#define EXPECT(cond)                                                                               \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            fprintf(stderr, "%s:%d: EXPECT(%s) failed\n", __FILE__, __LINE__, #cond);              \
            ++failures;                                                                            \
        }                                                                                          \
    } while (0)

/* Compile-time checks that work in C99: a negative array size fails the build. */
typedef char check_struct_size_first[offsetof(fgp_host_state, struct_size) == 0 ? 1 : -1];
typedef char check_buttons_fit[FGP_BTN_COUNT <= 32 ? 1 : -1];

struct host_data {
    int ticks_seen;
    int log_lines;
};

static void get_state(void *u, fgp_host_state *out) {
    struct host_data *d = (struct host_data *)u;
    ++d->ticks_seen;
    out->screen_w = 640;
    out->screen_h = 480;
    out->screen_tag = "mainmenu";
    out->conditions = 1u;
}
static int32_t resolve_key(void *u, const char *name) {
    (void)u;
    return strcmp(name, "escape") == 0 ? 27 : -1;
}
static int32_t resolve_action(void *u, const char *name) {
    (void)u;
    (void)name;
    return -1;
}
static void inject_key(void *u, int32_t key, int32_t down) {
    (void)u;
    (void)key;
    (void)down;
}
static int perform(void *u, const fgp_command *cmd) {
    (void)u;
    (void)cmd;
    return 0;
}
static void log_line(void *u, int level, const char *msg) {
    struct host_data *d = (struct host_data *)u;
    ++d->log_lines;
    (void)level;
    (void)msg;
}

int main(void) {
    struct host_data data = {0, 0};
    fgp_host host;
    fgp_init init;
    fgp_ctx *ctx;
    fgp_pointer ptr;
    const fgp_draw_list *dl;
    char *json = NULL;
    double v = 0.0;

    fgp_host_defaults(&host);
    host.user = &data;
    host.get_state = get_state;
    host.resolve_key = resolve_key;
    host.resolve_action = resolve_action;
    host.inject_key = inject_key;
    host.perform = perform;
    host.log = log_line;

    fgp_init_defaults(&init);
    init.profile = "fo2";

    EXPECT(host.struct_size == sizeof(fgp_host));
    EXPECT(init.struct_size == sizeof(fgp_init));
    EXPECT(init.api_version == FGP_API_VERSION);
    EXPECT(fgp_api_version() == FGP_API_VERSION);
    EXPECT(FGP_API_VERSION == 6);
    EXPECT(FGP_CMD_SCROLL_PX == FGP_CMD_RADIAL_PICK + 1);
    EXPECT(offsetof(fgp_host_state, map_offset_x) > offsetof(fgp_host_state, palette_generation));

    /* A NULL required callback fails with a message. */
    host.perform = NULL;
    EXPECT(fgp_create(&host, &init) == NULL);
    EXPECT(strstr(fgp_last_error(NULL), "perform") != NULL);
    host.perform = perform;

    ctx = fgp_create(&host, &init);
    EXPECT(ctx != NULL);
    if (!ctx) {
        fprintf(stderr, "fgp_create: %s\n", fgp_last_error(NULL));
        return 1;
    }
    EXPECT(fgp_last_error(ctx)[0] == '\0');
    EXPECT(fgp_register_condition(ctx, "combat", 1u) == FGP_OK);
    EXPECT(fgp_register_condition(ctx, "combat", 2u) == FGP_E_INVALID_ARG);

    fgp_feed_device(ctx, 0, NULL);
    fgp_notify(ctx, FGP_N_MOUSE_MOTION, 4, NULL);
    fgp_tick(ctx, 16000);
    fgp_tick(ctx, 32000);
    EXPECT(data.ticks_seen == 2);
    fgp_safe_point(ctx, FGP_PHASE_WORLD);

    memset(&ptr, 0, sizeof ptr);
    ptr.struct_size = sizeof ptr;
    fgp_get_pointer(ctx, &ptr);
    EXPECT(ptr.owned == 0);

    dl = fgp_get_draw_list(ctx);
    EXPECT(dl != NULL && dl->cmd_count == 0 && dl->cmd_stride == sizeof(fgp_draw_cmd));

    EXPECT(fgp_tunable_get(ctx, "no.such.key", &v) == FGP_E_NOT_FOUND);

    EXPECT(fgp_debug_state_json(ctx, &json) == FGP_OK);
    EXPECT(json != NULL && strstr(json, "\"mainmenu\"") != NULL);
    fgp_free(json);

    fgp_destroy(ctx);
    EXPECT(data.log_lines > 0);

    if (failures)
        fprintf(stderr, "%d failure(s)\n", failures);
    else
        printf("c_api_smoke: ok\n");
    return failures ? 1 : 0;
}
