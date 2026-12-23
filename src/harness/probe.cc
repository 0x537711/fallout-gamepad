/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* World probes for harness scripts. See probe.h. */

#include "harness/probe.h"

#include "overlay/drawlist.h"
#include "pointer/driver.h"
#include "world/candidates.h"

#include "cJSON.h"

#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace fgp {
namespace harness {
namespace {

constexpr uint32_t kOutlineRgba = 0x00FFFFFFu; /* debug cyan, opaque */

bool resolve(Ctx &ctx, const TileSpec &spec, ProbePoint *out, std::string *err) {
    if (!ctx.host.query_tile) {
        *err = "the host has no query_tile";
        return false;
    }
    int32_t tile = spec.tile;
    if (spec.kind == TileSpec::Player) {
        tile = ctx.host_state.player_tile;
        if (tile < 0) {
            *err = "the player is not on the hex map";
            return false;
        }
        if (spec.dx != 0 || spec.dy != 0) {
            fgp_tile_info base;
            std::memset(&base, 0, sizeof base);
            if (!ctx.host.query_tile(ctx.host.user, tile, &base) || !base.valid ||
                !ctx.host.screen_to_tile) {
                *err = "cannot resolve the player's tile centre";
                return false;
            }
            tile = ctx.host.screen_to_tile(ctx.host.user, base.x + spec.dx, base.y + spec.dy);
        }
    }
    fgp_tile_info info;
    std::memset(&info, 0, sizeof info);
    if (tile < 0 || !ctx.host.query_tile(ctx.host.user, tile, &info) || !info.valid) {
        char buf[64];
        std::snprintf(buf, sizeof buf, "tile %d is not valid", static_cast<int>(tile));
        *err = buf;
        return false;
    }
    out->tile = tile;
    out->x = info.x;
    out->y = info.y;
    return true;
}

cJSON *point_json(const ProbePoint &p) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "tile", p.tile);
    cJSON_AddNumberToObject(o, "x", p.x);
    cJSON_AddNumberToObject(o, "y", p.y);
    return o;
}

} // namespace

bool probe_start(Ctx &ctx, Probe &p, const TileSpec &cursor, const TileSpec &outline,
                 std::string *err) {
    ProbePoint c, o;
    if (cursor.kind != TileSpec::None && !resolve(ctx, cursor, &c, err))
        return false;
    if (outline.kind != TileSpec::None && !resolve(ctx, outline, &o, err))
        return false;
    p.active = true;
    p.want_cursor = cursor.kind != TileSpec::None;
    p.want_outline = outline.kind != TileSpec::None;
    p.cursor = c;
    p.outline = o;
    p.cursor_requested = false;
    return true;
}

bool probe_click(Ctx &ctx, Probe &p, const TileSpec &tile, std::string *err) {
    ProbePoint c;
    if (!resolve(ctx, tile, &c, err))
        return false;
    if (ctx.host.set_engine_cursor) {
        ctx.host.set_engine_cursor(ctx.host.user, 1, FGP_CURSOR_MOVE);
        p.cursor_requested = true;
    }
    if (!pointer::click(ctx, c.x, c.y, pointer::Space::World, pointer::Button::Left)) {
        *err = "the pointer driver refused the click (pad mode? a click still queued?)";
        return false;
    }
    p.clicks++;
    p.last_click = c;
    return true;
}

void probe_stop(Ctx &ctx, Probe &p) {
    if (p.cursor_requested && ctx.host.set_engine_cursor)
        ctx.host.set_engine_cursor(ctx.host.user, 0, FGP_CURSOR_MOVE);
    p.active = p.want_cursor = p.want_outline = p.cursor_requested = false;
}

bool probe_pin(Ctx &ctx, Probe &p, const std::string &name, std::string *err) {
    world::refresh(ctx);
    for (const fgp_object &o : world::candidates(ctx, world::Set::All)) { /* nearest first */
        if (name == std::string(o.name, strnlen(o.name, sizeof o.name))) {
            p.pinned = true;
            p.pin_name = name;
            p.pin = o.handle;
            p.pin_valid = true;
            p.pin_generation = ctx.host_state.map_generation;
            return true;
        }
    }
    *err = "no candidate named '" + name + "' on screen";
    return false;
}

void probe_tick(Ctx &ctx, Probe &p) {
    if (p.pinned && p.pin_valid) {
        fgp_object o;
        std::memset(&o, 0, sizeof o);
        p.pin_valid = ctx.host.query_object && ctx.host.query_object(ctx.host.user, p.pin, &o);
    }
    if (!p.active)
        return;
    if (p.want_cursor) {
        pointer::place(ctx, p.cursor.x, p.cursor.y, pointer::Space::World);
        if (!p.cursor_requested && ctx.host.set_engine_cursor) {
            ctx.host.set_engine_cursor(ctx.host.user, 1, FGP_CURSOR_MOVE);
            p.cursor_requested = true;
        }
    }
    if (p.want_outline) {
        if (overlay::OverlayState *ov = overlay::state(ctx))
            ov->list.hex_outline_at(FGP_SPACE_LOGICAL, p.outline.x, p.outline.y, kOutlineRgba, 1);
    }
}

void probe_dump(const Probe &p, cJSON *obj) {
    cJSON *hp = cJSON_AddObjectToObject(obj, "hex_probe");
    cJSON_AddBoolToObject(hp, "active", p.active);
    if (p.want_cursor)
        cJSON_AddItemToObject(hp, "cursor", point_json(p.cursor));
    if (p.want_outline)
        cJSON_AddItemToObject(hp, "outline", point_json(p.outline));
    cJSON_AddNumberToObject(hp, "clicks", p.clicks);
    if (p.clicks > 0)
        cJSON_AddItemToObject(hp, "last_click", point_json(p.last_click));
    if (p.pinned) {
        cJSON *pin = cJSON_AddObjectToObject(obj, "pin");
        cJSON_AddStringToObject(pin, "name", p.pin_name.c_str());
        char buf[24];
        std::snprintf(buf, sizeof buf, "0x%" PRIx64, static_cast<uint64_t>(p.pin));
        cJSON_AddStringToObject(pin, "handle", buf);
        cJSON_AddNumberToObject(pin, "valid", p.pin_valid ? 1 : 0);
        cJSON_AddNumberToObject(pin, "map_generation", p.pin_generation);
    }
}

} // namespace harness
} // namespace fgp
