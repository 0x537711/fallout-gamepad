/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Config module: owns the layered data documents (config.h) and fgp_load_data. */

#include "config/config.h"

#include "config/embedded.h"
#include "config/json.h"

#include "cJSON.h"

#include <cstdio>
#include <cstring>
#include <new>

namespace fgp {
namespace config {

const char kUserSettingsFile[] = "fallout-gamepad.json";
const char kUserTuningFile[] = "fallout-gamepad-tuning.json";

namespace {

/* Hot-reload poll interval of the tuning file (architecture §3.15). Not a feel value. */
constexpr uint64_t kTuningPollUs = 1000000;

struct State {
    std::vector<Doc> docs;
    uint32_t generation = 1;
    int mod_count = 0;
    bool polled = false;
    uint64_t last_poll_us = 0;
    int64_t tuning_mtime = -1;
};

const std::vector<Doc> kNoDocs;

State *state_of(Ctx &ctx);

void free_docs(std::vector<Doc> &docs) {
    for (Doc &d : docs)
        cJSON_Delete(d.root);
    docs.clear();
}

/* Insert after every document of the same or a lower layer. */
void insert_doc(State &st, Layer layer, const char *origin, cJSON *root) {
    size_t pos = st.docs.size();
    while (pos > 0 && static_cast<int>(st.docs[pos - 1].layer) > static_cast<int>(layer))
        --pos;
    st.docs.insert(st.docs.begin() + static_cast<std::ptrdiff_t>(pos),
                   Doc{layer, std::string(origin), root});
    ++st.generation;
}

void remove_layer(State &st, Layer layer) {
    for (size_t i = st.docs.size(); i-- > 0;) {
        if (st.docs[i].layer == layer) {
            cJSON_Delete(st.docs[i].root);
            st.docs.erase(st.docs.begin() + static_cast<std::ptrdiff_t>(i));
            ++st.generation;
        }
    }
}

bool add_embedded(Ctx &ctx, State &st, const embedded::File &f, Layer layer) {
    std::string err;
    cJSON *root = parse_object(reinterpret_cast<const char *>(f.data), *f.len, f.path, &err);
    if (!root) {
        fail(ctx, FGP_E_PARSE, "embedded data: %s", err.c_str());
        return false;
    }
    insert_doc(st, layer, f.path, root);
    return true;
}

/* Load a user file into `layer`. Errors are logged; a broken user file never stops the game. */
void load_user_file(Ctx &ctx, State &st, const char *name, Layer layer) {
    std::string text;
    if (!read_user_file(ctx, name, &text))
        return;
    std::string err;
    cJSON *root = parse_object(text.data(), text.size(), name, &err);
    if (!root) {
        logf(ctx, FGP_LOG_ERROR, "%s (file ignored)", err.c_str());
        return;
    }
    insert_doc(st, layer, name, root);
    logf(ctx, FGP_LOG_INFO, "config: loaded %s (%s layer)", name, layer_name(layer));
}

void poll_tuning(Ctx &ctx, State &st) {
    int64_t mtime = ctx.host.file_mtime(ctx.host.user, kUserTuningFile);
    if (mtime == st.tuning_mtime)
        return;
    st.tuning_mtime = mtime;
    if (mtime < 0) {
        bool had = false;
        for (const Doc &d : st.docs)
            had = had || d.layer == Layer::UserTuning;
        if (had) {
            remove_layer(st, Layer::UserTuning);
            logf(ctx, FGP_LOG_INFO, "config: %s removed; tuning diffs dropped", kUserTuningFile);
        }
        return;
    }
    std::string text;
    if (!read_user_file(ctx, kUserTuningFile, &text)) {
        logf(ctx, FGP_LOG_WARN, "config: %s changed but could not be read", kUserTuningFile);
        return;
    }
    std::string err;
    cJSON *root = parse_object(text.data(), text.size(), kUserTuningFile, &err);
    if (!root) {
        /* Keep the previous values; the next save of the file is picked up again. */
        logf(ctx, FGP_LOG_ERROR, "%s (reload skipped, previous values kept)", err.c_str());
        return;
    }
    remove_layer(st, Layer::UserTuning);
    insert_doc(st, Layer::UserTuning, kUserTuningFile, root);
    logf(ctx, FGP_LOG_INFO, "config: reloaded %s", kUserTuningFile);
}

bool cfg_init(Ctx &ctx, void **state) {
    State *st = new (std::nothrow) State();
    if (!st) {
        fail(ctx, FGP_E_NO_MEMORY, "config: out of memory");
        return false;
    }
    *state = st;

    if (!(ctx.init_flags & FGP_IF_NO_EMBEDDED_DATA)) {
        for (const embedded::File *f = embedded::kFiles; f->path; ++f) {
            if (std::strchr(f->path, '/'))
                continue; /* presets/, profiles/ ... are loaded on demand */
            if (!add_embedded(ctx, *st, *f, Layer::Embedded))
                return false;
        }
    }
    if (!ctx.profile.empty()) {
        std::string path = "profiles/" + ctx.profile + ".json";
        if (const embedded::File *f = embedded::find(path.c_str()))
            if (!add_embedded(ctx, *st, *f, Layer::Profile))
                return false;
    }
    load_user_file(ctx, *st, kUserSettingsFile, Layer::UserSettings);
    if (!ctx.user_dir.empty() && ctx.host.file_mtime)
        st->tuning_mtime = ctx.host.file_mtime(ctx.host.user, kUserTuningFile);
    load_user_file(ctx, *st, kUserTuningFile, Layer::UserTuning);
    return true;
}

void cfg_tick(Ctx &ctx, void *state, uint64_t now_us) {
    State &st = *static_cast<State *>(state);
    if (ctx.user_dir.empty() || !ctx.host.file_mtime)
        return;
    if (st.polled && now_us - st.last_poll_us < kTuningPollUs)
        return;
    st.polled = true;
    st.last_poll_us = now_us;
    poll_tuning(ctx, st);
}

void cfg_dump(Ctx &, void *state, cJSON *obj) {
    State &st = *static_cast<State *>(state);
    cJSON_AddNumberToObject(obj, "generation", st.generation);
    cJSON_AddNumberToObject(obj, "tuning_mtime", static_cast<double>(st.tuning_mtime));
    cJSON *arr = cJSON_AddArrayToObject(obj, "docs");
    for (const Doc &d : st.docs) {
        cJSON *o = cJSON_CreateObject();
        if (!o)
            break;
        cJSON_AddStringToObject(o, "layer", layer_name(d.layer));
        cJSON_AddStringToObject(o, "origin", d.origin.c_str());
        cJSON_AddItemToArray(arr, o);
    }
}

void cfg_shutdown(Ctx &, void *state) {
    State *st = static_cast<State *>(state);
    if (!st)
        return;
    free_docs(st->docs);
    delete st;
}

} // namespace

const char *layer_name(Layer l) {
    switch (l) {
    case Layer::Embedded:
        return "embedded";
    case Layer::Profile:
        return "profile";
    case Layer::Mod:
        return "mod";
    case Layer::UserSettings:
        return "user";
    case Layer::UserTuning:
        return "user-tuning";
    }
    return "?";
}

cJSON *parse_object(const char *text, size_t len, const char *origin, std::string *err) {
    cJSON *root = json::parse(text, len, origin, err);
    if (root && !cJSON_IsObject(root)) {
        if (err)
            *err = json::where(origin, "$", "expected an object, got %s", json::type_name(root));
        cJSON_Delete(root);
        return nullptr;
    }
    return root;
}

bool write_user_file(Ctx &ctx, const char *path, const std::string &text) {
    if (ctx.user_dir.empty() || !ctx.host.write_file)
        return false;
    return ctx.host.write_file(ctx.host.user, path, text.data(), text.size()) == 1;
}

const cJSON *user_settings(Ctx &ctx) {
    State *st = state_of(ctx);
    if (!st)
        return nullptr;
    for (const Doc &d : st->docs)
        if (d.layer == Layer::UserSettings)
            return d.root;
    return nullptr;
}

bool set_user_settings(Ctx &ctx, cJSON *root, bool write) {
    State *st = state_of(ctx);
    if (!st) {
        cJSON_Delete(root);
        return false;
    }
    bool ok = true;
    if (write && root) {
        char *out = cJSON_Print(root);
        ok = out && write_user_file(ctx, kUserSettingsFile, std::string(out) + "\n");
        if (out)
            cJSON_free(out);
        if (!ok)
            logf(ctx, FGP_LOG_WARN, "config: could not write %s", kUserSettingsFile);
    }
    remove_layer(*st, Layer::UserSettings);
    if (root)
        insert_doc(*st, Layer::UserSettings, kUserSettingsFile, root);
    return ok;
}

bool read_user_file(Ctx &ctx, const char *path, std::string *out) {
    if (ctx.user_dir.empty() || !ctx.host.read_file)
        return false;
    char *data = nullptr;
    size_t len = 0;
    if (ctx.host.read_file(ctx.host.user, path, &data, &len) != 1)
        return false;
    out->assign(data ? data : "", data ? len : 0);
    if (data && ctx.host.free_buffer)
        ctx.host.free_buffer(ctx.host.user, data);
    return true;
}

} // namespace config
} // namespace fgp

extern const fgp::Module fgp_module_config;
const fgp::Module fgp_module_config = {
    "config",
    fgp::config::cfg_init,
    nullptr,
    fgp::config::cfg_tick,
    nullptr,
    nullptr,
    nullptr,
    fgp::config::cfg_dump,
    fgp::config::cfg_shutdown,
};

namespace fgp {
namespace config {
namespace {
State *state_of(Ctx &ctx) {
    return module_state<State>(ctx, fgp_module_config);
}
} // namespace

const std::vector<Doc> &docs(Ctx &ctx) {
    State *st = state_of(ctx);
    return st ? st->docs : kNoDocs;
}

uint32_t generation(Ctx &ctx) {
    State *st = state_of(ctx);
    return st ? st->generation : 0;
}

} // namespace config
} // namespace fgp

/* ---- C API ---------------------------------------------------------------------------------- */

extern "C" int fgp_load_data(fgp_ctx *ctx, const char *json, size_t len, const char *origin) {
    if (!ctx)
        return FGP_E_INVALID_ARG;
    if (!json)
        return fgp::fail(*ctx, FGP_E_INVALID_ARG, "fgp_load_data: json is NULL");
    fgp::config::State *st = fgp::config::state_of(*ctx);
    if (!st)
        return fgp::fail(*ctx, FGP_E_UNSUPPORTED, "fgp_load_data: no config module");
    char fallback[32];
    if (!origin || !*origin) {
        std::snprintf(fallback, sizeof fallback, "mod#%d", st->mod_count + 1);
        origin = fallback;
    }
    std::string err;
    cJSON *root = fgp::config::parse_object(json, len, origin, &err);
    if (!root)
        return fgp::fail(*ctx, FGP_E_PARSE, "fgp_load_data: %s", err.c_str());
    ++st->mod_count;
    fgp::config::insert_doc(*st, fgp::config::Layer::Mod, origin, root);
    fgp::logf(*ctx, FGP_LOG_INFO, "config: loaded %s (mod layer)", origin);
    return FGP_OK;
}
