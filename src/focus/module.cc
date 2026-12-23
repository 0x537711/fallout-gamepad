/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* focus_graph module (module.h) and fgp_debug_dump_screen. */

#include "focus/module.h"

#include "config/config.h"
#include "focus/ui.h"
#include "widgets/libscreens.h"

#include "cJSON.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <new>

namespace fgp {
namespace focus {

namespace {

struct State {
    std::unique_ptr<const GraphSet> set;
    std::vector<Diag> diags;
    uint32_t config_generation = 0;
    uint32_t lib_generation = 0; /* libscreens::sources_generation at the last compile */
    uint32_t generation = 0;
    std::vector<std::string> disabled; /* screen ids left out (set_screen_enabled) */
    bool dirty = false;                /* disabled changed: recompile at the next tick */
};

const std::vector<Diag> kNoDiags;

int32_t resolve_key_cb(void *u, const char *name) {
    Ctx &ctx = *static_cast<Ctx *>(u);
    return ctx.host.resolve_key(ctx.host.user, name);
}

bool condition_cb(void *u, const char *name, uint64_t *bit) {
    return condition_bit(*static_cast<Ctx *>(u), name, bit);
}

void compile(Ctx &ctx, State &st) {
    SourceSet src;
    std::vector<Diag> diags;
    if (!(ctx.init_flags & FGP_IF_NO_EMBEDDED_DATA))
        src.add_embedded(&diags);
    for (const config::Doc &d : config::docs(ctx)) {
        const cJSON *screens = cJSON_GetObjectItemCaseSensitive(d.root, "screens");
        if (!screens)
            continue;
        if (!cJSON_IsObject(screens)) {
            diags.push_back(Diag{DiagCode::Type, d.origin, "$.screens",
                                 "expected an object of screen id -> screen document"});
            continue;
        }
        for (const cJSON *s = screens->child; s; s = s->next) {
            if (!cJSON_IsObject(s)) {
                diags.push_back(Diag{DiagCode::Type, d.origin,
                                     std::string("$.screens.") + s->string,
                                     "expected a screen document"});
                continue;
            }
            src.add_patch(s->string, d.origin + " (screens." + s->string + ")",
                          cJSON_Duplicate(s, 1));
        }
    }
    libscreens::add_sources(ctx, src, ctx.profile); /* Controller settings, Tuning, help */
    st.lib_generation = libscreens::sources_generation(ctx);
    CompileOptions opt;
    opt.user = &ctx;
    opt.resolve_key = resolve_key_cb;
    opt.condition_bit = condition_cb;
    opt.skip = st.disabled;
    st.set = compile_profile(src, ctx.profile, opt, &diags);
    st.diags.swap(diags);
    st.config_generation = config::generation(ctx);
    st.dirty = false;
    ++st.generation;
    for (const Diag &d : st.diags)
        logf(ctx, FGP_LOG_ERROR, "focus graph: %s", d.str().c_str());
    logf(ctx, FGP_LOG_INFO, "focus graph: profile '%s': %d screen(s), %d error(s)",
         ctx.profile.c_str(), static_cast<int>(st.set->screens.size()),
         static_cast<int>(st.diags.size()));
}

bool fg_init(Ctx &ctx, void **state) {
    State *st = new (std::nothrow) State();
    if (!st)
        return fail(ctx, FGP_E_NO_MEMORY, "focus_graph: out of memory") == FGP_OK;
    *state = st;
    return true;
}

void fg_start(Ctx &ctx, void *state) {
    compile(ctx, *static_cast<State *>(state));
}

void fg_tick(Ctx &ctx, void *state, uint64_t) {
    State &st = *static_cast<State *>(state);
    /* libscreens: Controls help is rebuilt from the bindings, which change without a config
       change (session preset, a Tuning-page variant) */
    if (st.generation && (st.dirty || config::generation(ctx) != st.config_generation ||
                          libscreens::sources_generation(ctx) != st.lib_generation))
        compile(ctx, st);
}

void fg_dump(Ctx &, void *state, cJSON *obj) {
    State &st = *static_cast<State *>(state);
    cJSON_AddNumberToObject(obj, "generation", st.generation);
    cJSON_AddNumberToObject(obj, "errors", static_cast<double>(st.diags.size()));
    cJSON *ids = cJSON_AddArrayToObject(obj, "screens");
    if (st.set)
        for (const auto &s : st.set->screens)
            cJSON_AddItemToArray(ids, cJSON_CreateString(s->id.c_str()));
    cJSON *off = cJSON_AddArrayToObject(obj, "disabled");
    for (const std::string &id : st.disabled)
        cJSON_AddItemToArray(off, cJSON_CreateString(id.c_str()));
}

void fg_shutdown(Ctx &, void *state) {
    delete static_cast<State *>(state);
}

} // namespace

} // namespace focus
} // namespace fgp

extern const fgp::Module fgp_module_focus_graph;
const fgp::Module fgp_module_focus_graph = {
    "focus_graph",
    fgp::focus::fg_init,
    fgp::focus::fg_start,
    fgp::focus::fg_tick,
    nullptr,
    nullptr,
    nullptr,
    fgp::focus::fg_dump,
    fgp::focus::fg_shutdown,
};

namespace fgp {
namespace focus {

const GraphSet *graphs(Ctx &ctx) {
    State *st = module_state<State>(ctx, fgp_module_focus_graph);
    return st ? st->set.get() : nullptr;
}

const std::vector<Diag> &graph_diagnostics(Ctx &ctx) {
    State *st = module_state<State>(ctx, fgp_module_focus_graph);
    return st ? st->diags : kNoDiags;
}

uint32_t graph_generation(Ctx &ctx) {
    State *st = module_state<State>(ctx, fgp_module_focus_graph);
    return st ? st->generation : 0;
}

bool set_screen_enabled(Ctx &ctx, const std::string &id, bool enabled) {
    State *st = module_state<State>(ctx, fgp_module_focus_graph);
    if (!st)
        return false;
    auto it = std::find(st->disabled.begin(), st->disabled.end(), id);
    if (enabled) {
        if (it == st->disabled.end())
            return false;
        st->disabled.erase(it);
    } else {
        if (it != st->disabled.end())
            return true;
        if (!st->set || !st->set->find(id.c_str()))
            return false;
        st->disabled.push_back(id);
    }
    /* Not now: the running tick's modules may hold the current set's screens. */
    st->dirty = true;
    logf(ctx, FGP_LOG_INFO, "focus graph: screen '%s' %s", id.c_str(),
         enabled ? "enabled" : "disabled (fallback ladder)");
    return true;
}

std::vector<std::string> disabled_screens(Ctx &ctx) {
    State *st = module_state<State>(ctx, fgp_module_focus_graph);
    return st ? st->disabled : std::vector<std::string>();
}

} // namespace focus
} // namespace fgp

extern "C" int fgp_debug_dump_screen(fgp_ctx *ctx, char **json) {
    if (json)
        *json = nullptr;
    if (!ctx || !json)
        return FGP_E_INVALID_ARG;
    fgp::focus::UiState ui;
    if (!fgp::focus::enumerate_ui(*ctx, &ui))
        return fgp::fail(*ctx, FGP_E_UNSUPPORTED,
                         "fgp_debug_dump_screen: the host has no UI enumeration");
    const fgp::focus::Screen *screen = nullptr;
    int window = -1;
    std::vector<fgp::focus::Resolved> resolved;
    if (const fgp::focus::GraphSet *set = fgp::focus::graphs(*ctx)) {
        screen = fgp::focus::find_screen(*set, ui, &window);
        if (screen)
            fgp::focus::resolve_nodes(*screen, ui, window, ctx->host.query_int, ctx->host.user,
                                      &resolved);
    }
    std::string text =
        fgp::focus::snapshot_json(ui, ctx->profile.c_str(), ctx, screen, window, resolved);
    char *out = static_cast<char *>(std::malloc(text.size() + 1));
    if (!out)
        return fgp::fail(*ctx, FGP_E_NO_MEMORY, "fgp_debug_dump_screen: out of memory");
    std::memcpy(out, text.c_str(), text.size() + 1);
    *json = out;
    return FGP_OK;
}
