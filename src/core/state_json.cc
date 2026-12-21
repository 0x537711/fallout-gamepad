/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* fgp_debug_state_json: core fields plus one section per module (Module::dump_state). */

#include "core/state_json.h"

#include "cJSON.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

char *dup_malloc(const char *s) {
    size_t n = std::strlen(s) + 1;
    char *p = static_cast<char *>(std::malloc(n));
    if (p)
        std::memcpy(p, s, n);
    return p;
}

void add_hex(cJSON *obj, const char *key, uint64_t v) {
    char buf[24];
    std::snprintf(buf, sizeof buf, "0x%llx", static_cast<unsigned long long>(v));
    cJSON_AddStringToObject(obj, key, buf);
}

} // namespace

namespace fgp {

cJSON *state_json_tree(Ctx &ctx) {
    cJSON *root = cJSON_CreateObject();
    if (!root)
        return nullptr;
    cJSON_AddNumberToObject(root, "api_version", FGP_API_VERSION);
    cJSON_AddStringToObject(root, "profile", ctx.profile.c_str());
    cJSON_AddNumberToObject(root, "tick", static_cast<double>(ctx.tick_count));
    cJSON_AddNumberToObject(root, "now_us", static_cast<double>(ctx.now_us));
    cJSON_AddBoolToObject(root, "started", ctx.started);

    const fgp_host_state &hs = ctx.host_state;
    cJSON *host = cJSON_AddObjectToObject(root, "host");
    if (host) {
        if (hs.screen_tag)
            cJSON_AddStringToObject(host, "screen_tag", hs.screen_tag);
        else
            cJSON_AddNullToObject(host, "screen_tag");
        add_hex(host, "conditions", hs.conditions);
        cJSON_AddNumberToObject(host, "map_generation", hs.map_generation);
        cJSON_AddNumberToObject(host, "cursor_x", hs.cursor_x);
        cJSON_AddNumberToObject(host, "cursor_y", hs.cursor_y);
        cJSON_AddBoolToObject(host, "cursor_hidden", hs.cursor_hidden != 0);
        cJSON_AddNumberToObject(host, "cursor_mode", hs.cursor_mode);
        cJSON_AddBoolToObject(host, "overlay_suppressed", hs.overlay_suppressed != 0);
        cJSON_AddNumberToObject(host, "player_tile", hs.player_tile);
        cJSON_AddNumberToObject(host, "player_x", hs.player_x);
        cJSON_AddNumberToObject(host, "player_y", hs.player_y);
        cJSON_AddNumberToObject(host, "player_flags", hs.player_flags);
        cJSON_AddBoolToObject(host, "player_moving", (hs.player_flags & FGP_PF_MOVING) != 0);
        cJSON_AddNumberToObject(host, "camera_center_tile", hs.camera_center_tile);
        cJSON_AddNumberToObject(host, "ap", hs.ap);
        cJSON_AddNumberToObject(host, "ap_max", hs.ap_max);
    }

    cJSON *render = cJSON_AddObjectToObject(root, "render");
    if (render) {
        cJSON_AddNumberToObject(render, "frames", ctx.sdl2_render.frames);
        cJSON_AddNumberToObject(render, "resets", ctx.sdl2_render.resets);
        cJSON_AddNumberToObject(render, "uploads", ctx.sdl2_render.uploads);
        cJSON_AddNumberToObject(render, "images_drawn", ctx.sdl2_render.images_drawn);
        cJSON_AddNumberToObject(render, "image_failures", ctx.sdl2_render.image_failures);
    }

    cJSON *conds = cJSON_AddObjectToObject(root, "conditions");
    for (int i = 0; conds && i < ctx.condition_count; ++i)
        cJSON_AddBoolToObject(conds, ctx.conditions[i].name,
                              (hs.conditions & ctx.conditions[i].bit) != 0);

    cJSON *tail = cJSON_AddArrayToObject(root, "log_tail");
    const int first = (ctx.log_tail_next - ctx.log_tail_count + kLogTail) % kLogTail;
    for (int i = 0; tail && i < ctx.log_tail_count; ++i)
        cJSON_AddItemToArray(tail,
                             cJSON_CreateString(ctx.log_tail[(first + i) % kLogTail].c_str()));

    cJSON *mods = cJSON_AddObjectToObject(root, "modules");
    for (int i = 0; mods && i < ctx.module_count; ++i) {
        const Module *m = ctx.modules[i];
        cJSON *section = cJSON_AddObjectToObject(mods, m->name);
        if (section && m->dump_state)
            m->dump_state(ctx, ctx.module_states[i], section);
    }
    return root;
}

char *print_json_malloc(const cJSON *tree, bool pretty) {
    char *printed = pretty ? cJSON_Print(tree) : cJSON_PrintUnformatted(tree);
    if (!printed)
        return nullptr;
    /* Re-allocate with malloc so fgp_free (free) is always the right deallocator, whatever
       allocator cJSON is configured with. */
    char *out = dup_malloc(printed);
    cJSON_free(printed);
    return out;
}

} // namespace fgp

extern "C" int fgp_debug_state_json(fgp_ctx *ctx, char **json) {
    if (json)
        *json = nullptr;
    if (!ctx || !json)
        return FGP_E_INVALID_ARG;
    cJSON *root = fgp::state_json_tree(*ctx);
    if (!root)
        return fgp::fail(*ctx, FGP_E_NO_MEMORY, "fgp_debug_state_json: out of memory");
    *json = fgp::print_json_malloc(root, false);
    cJSON_Delete(root);
    if (!*json)
        return fgp::fail(*ctx, FGP_E_NO_MEMORY, "fgp_debug_state_json: out of memory");
    return FGP_OK;
}
