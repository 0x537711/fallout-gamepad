/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "fake_host/snapshot.h"

#include "cJSON.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace fgp_test {

namespace {

struct FlagName {
    const char *name;
    uint32_t bit;
};

const FlagName kWinFlags[] = {
    {"modal", FGP_WIN_MODAL}, {"hidden", FGP_WIN_HIDDEN}, {"transparent", FGP_WIN_TRANSPARENT}};

const FlagName kElFlags[] = {
    {"disabled", FGP_EL_DISABLED},       {"checkable", FGP_EL_CHECKABLE},
    {"checked", FGP_EL_CHECKED},         {"radio", FGP_EL_RADIO},
    {"transparent", FGP_EL_TRANSPARENT}, {"right_click", FGP_EL_RIGHT_CLICK},
    {"hovered", FGP_EL_HOVERED}};

struct Parser {
    std::string err;

    bool fail(const std::string &path, const char *msg) {
        if (err.empty())
            err = path + ": " + msg;
        return false;
    }

    bool get_int(const cJSON *obj, const char *key, const std::string &path, int32_t *out,
                 bool required, int32_t dflt) {
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
        if (!v || cJSON_IsNull(v)) {
            *out = dflt;
            return required ? fail(path + "." + key, "missing") : true;
        }
        if (!cJSON_IsNumber(v) || v->valuedouble != (double)(int32_t)v->valuedouble)
            return fail(path + "." + key, "expected an integer");
        *out = (int32_t)v->valuedouble;
        return true;
    }

    bool get_rect(const cJSON *obj, const char *key, const std::string &path, fgp_rect *out) {
        const cJSON *r = cJSON_GetObjectItemCaseSensitive(obj, key);
        std::string p = path + "." + key;
        if (!cJSON_IsObject(r))
            return fail(p, "expected a rect object {x,y,w,h}");
        return get_int(r, "x", p, &out->x, true, 0) && get_int(r, "y", p, &out->y, true, 0) &&
               get_int(r, "w", p, &out->w, true, 0) && get_int(r, "h", p, &out->h, true, 0);
    }

    bool get_flags(const cJSON *obj, const FlagName *names, size_t n, const std::string &path,
                   uint32_t *out) {
        *out = 0;
        const cJSON *arr = cJSON_GetObjectItemCaseSensitive(obj, "flags");
        if (!arr)
            return true;
        std::string p = path + ".flags";
        if (!cJSON_IsArray(arr))
            return fail(p, "expected an array of flag names");
        int i = 0;
        const cJSON *it;
        cJSON_ArrayForEach(it, arr) {
            std::string ip = p + "[" + std::to_string(i++) + "]";
            if (!cJSON_IsString(it))
                return fail(ip, "expected a string");
            bool found = false;
            for (size_t k = 0; k < n; k++)
                if (std::strcmp(it->valuestring, names[k].name) == 0) {
                    *out |= names[k].bit;
                    found = true;
                }
            if (!found)
                return fail(ip, "unknown flag name");
        }
        return true;
    }

    bool parse(const std::string &json, FakeHost &out) {
        cJSON *root = cJSON_ParseWithLength(json.data(), json.size());
        if (!root) {
            const char *ep = cJSON_GetErrorPtr();
            std::string at = ep ? std::to_string((long)(ep - json.data())) : "?";
            return fail("$", ("invalid JSON near offset " + at).c_str());
        }
        bool ok = parse_root(root, out);
        cJSON_Delete(root);
        return ok;
    }

    bool parse_root(const cJSON *root, FakeHost &out) {
        if (!cJSON_IsObject(root))
            return fail("$", "expected an object");
        const cJSON *fmt = cJSON_GetObjectItemCaseSensitive(root, "format");
        if (!cJSON_IsString(fmt) || std::strcmp(fmt->valuestring, "fgp-snapshot") != 0)
            return fail("$.format", "must be \"fgp-snapshot\"");
        int32_t ver = 0;
        if (!get_int(root, "version", "$", &ver, true, 0))
            return false;
        if (ver != 1)
            return fail("$.version", "unsupported version");

        FakeHost tmp; /* build aside, commit on success */
        tmp.state = out.state;

        const cJSON *prof = cJSON_GetObjectItemCaseSensitive(root, "profile");
        if (prof && !cJSON_IsNull(prof)) {
            if (!cJSON_IsString(prof))
                return fail("$.profile", "expected a string");
            tmp.profile = prof->valuestring;
        }

        const cJSON *scr = cJSON_GetObjectItemCaseSensitive(root, "screen");
        if (!cJSON_IsObject(scr))
            return fail("$.screen", "expected {w,h}");
        if (!get_int(scr, "w", "$.screen", &tmp.state.screen_w, true, 0) ||
            !get_int(scr, "h", "$.screen", &tmp.state.screen_h, true, 0))
            return false;

        const cJSON *tag = cJSON_GetObjectItemCaseSensitive(root, "screen_tag");
        if (!tag)
            return fail("$.screen_tag", "missing (use null for none)");
        if (cJSON_IsString(tag))
            tmp.screen_tag = tag->valuestring;
        else if (!cJSON_IsNull(tag))
            return fail("$.screen_tag", "expected a string or null");

        tmp.state.conditions = 0;
        const cJSON *conds = cJSON_GetObjectItemCaseSensitive(root, "conditions");
        if (!cJSON_IsArray(conds))
            return fail("$.conditions", "expected an array");
        int ci = 0;
        const cJSON *c;
        cJSON_ArrayForEach(c, conds) {
            std::string p = "$.conditions[" + std::to_string(ci++) + "]";
            const cJSON *nm = cJSON_GetObjectItemCaseSensitive(c, "name");
            if (!cJSON_IsString(nm))
                return fail(p + ".name", "expected a string");
            int32_t bit = 0;
            if (!get_int(c, "bit", p, &bit, true, 0))
                return false;
            if (bit < 0 || bit > 63)
                return fail(p + ".bit", "must be 0..63");
            tmp.state.conditions |= (uint64_t)1 << bit;
            tmp.condition_bits[nm->valuestring] = (uint32_t)bit;
        }

        const cJSON *wins = cJSON_GetObjectItemCaseSensitive(root, "windows");
        if (!cJSON_IsArray(wins))
            return fail("$.windows", "expected an array");
        int wi = 0;
        const cJSON *w;
        cJSON_ArrayForEach(w, wins) {
            std::string wp = "$.windows[" + std::to_string(wi++) + "]";
            if (!cJSON_IsObject(w))
                return fail(wp, "expected an object");
            FakeWindow fw;
            if (!get_int(w, "id", wp, &fw.id, true, 0) || !get_int(w, "z", wp, &fw.z, true, 0) ||
                !get_rect(w, "rect", wp, &fw.rect) ||
                !get_flags(w, kWinFlags, sizeof(kWinFlags) / sizeof(kWinFlags[0]), wp, &fw.flags))
                return false;
            const cJSON *wt = cJSON_GetObjectItemCaseSensitive(w, "tag");
            if (wt && cJSON_IsString(wt))
                fw.tag = wt->valuestring;
            else if (wt && !cJSON_IsNull(wt))
                return fail(wp + ".tag", "expected a string or null");
            const cJSON *els = cJSON_GetObjectItemCaseSensitive(w, "elements");
            if (!cJSON_IsArray(els))
                return fail(wp + ".elements", "expected an array");
            int ei = 0;
            const cJSON *e;
            cJSON_ArrayForEach(e, els) {
                std::string ep = wp + ".elements[" + std::to_string(ei++) + "]";
                if (!cJSON_IsObject(e))
                    return fail(ep, "expected an object");
                FakeElement fe;
                if (!get_int(e, "id", ep, &fe.id, true, 0) || !get_rect(e, "rect", ep, &fe.rect) ||
                    !get_flags(e, kElFlags, sizeof(kElFlags) / sizeof(kElFlags[0]), ep, &fe.flags))
                    return false;
                const cJSON *codes = cJSON_GetObjectItemCaseSensitive(e, "codes");
                if (!cJSON_IsObject(codes))
                    return fail(ep + ".codes", "expected an object");
                std::string cp = ep + ".codes";
                if (!get_int(codes, "enter", cp, &fe.code_enter, true, -1) ||
                    !get_int(codes, "exit", cp, &fe.code_exit, true, -1) ||
                    !get_int(codes, "down", cp, &fe.code_down, true, -1) ||
                    !get_int(codes, "up", cp, &fe.code_up, true, -1) ||
                    !get_int(codes, "rdown", cp, &fe.code_rdown, true, -1) ||
                    !get_int(codes, "rup", cp, &fe.code_rup, true, -1))
                    return false;
                fw.elements.push_back(fe);
            }
            tmp.windows.push_back(std::move(fw));
        }

        out.state.screen_w = tmp.state.screen_w;
        out.state.screen_h = tmp.state.screen_h;
        out.state.conditions = tmp.state.conditions;
        out.screen_tag = tmp.screen_tag;
        out.profile = tmp.profile;
        out.condition_bits = tmp.condition_bits;
        out.windows = std::move(tmp.windows);
        return true;
    }
};

cJSON *rect_json(const fgp_rect &r) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "x", r.x);
    cJSON_AddNumberToObject(o, "y", r.y);
    cJSON_AddNumberToObject(o, "w", r.w);
    cJSON_AddNumberToObject(o, "h", r.h);
    return o;
}

cJSON *flags_json(uint32_t flags, const FlagName *names, size_t n) {
    cJSON *a = cJSON_CreateArray();
    for (size_t i = 0; i < n; i++)
        if (flags & names[i].bit)
            cJSON_AddItemToArray(a, cJSON_CreateString(names[i].name));
    return a;
}

} // namespace

bool load_snapshot(FakeHost &host, const std::string &json, std::string *err) {
    Parser p;
    bool ok = p.parse(json, host);
    if (!ok && err)
        *err = p.err;
    return ok;
}

bool load_snapshot_file(FakeHost &host, const std::string &path, std::string *err) {
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) {
        if (err)
            *err = path + ": cannot open";
        return false;
    }
    std::string data;
    char buf[4096];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0)
        data.append(buf, n);
    std::fclose(f);
    bool ok = load_snapshot(host, data, err);
    if (!ok && err)
        *err = path + ": " + *err;
    return ok;
}

std::string write_snapshot(const FakeHost &host, const std::string &name) {
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "format", "fgp-snapshot");
    cJSON_AddNumberToObject(root, "version", 1);
    cJSON_AddStringToObject(root, "name", name.c_str());
    if (host.profile.empty())
        cJSON_AddNullToObject(root, "profile");
    else
        cJSON_AddStringToObject(root, "profile", host.profile.c_str());
    cJSON *scr = cJSON_AddObjectToObject(root, "screen");
    cJSON_AddNumberToObject(scr, "w", host.state.screen_w);
    cJSON_AddNumberToObject(scr, "h", host.state.screen_h);
    if (host.screen_tag.empty())
        cJSON_AddNullToObject(root, "screen_tag");
    else
        cJSON_AddStringToObject(root, "screen_tag", host.screen_tag.c_str());

    cJSON *conds = cJSON_AddArrayToObject(root, "conditions");
    for (const auto &kv : host.condition_bits) {
        if (!(host.state.conditions & ((uint64_t)1 << kv.second)))
            continue;
        cJSON *c = cJSON_CreateObject();
        cJSON_AddStringToObject(c, "name", kv.first.c_str());
        cJSON_AddNumberToObject(c, "bit", kv.second);
        cJSON_AddItemToArray(conds, c);
    }

    cJSON *wins = cJSON_AddArrayToObject(root, "windows");
    for (const FakeWindow &w : host.windows) {
        cJSON *wo = cJSON_CreateObject();
        cJSON_AddNumberToObject(wo, "id", w.id);
        cJSON_AddNumberToObject(wo, "z", w.z);
        cJSON_AddItemToObject(wo, "rect", rect_json(w.rect));
        if (w.tag.empty())
            cJSON_AddNullToObject(wo, "tag");
        else
            cJSON_AddStringToObject(wo, "tag", w.tag.c_str());
        cJSON_AddItemToObject(
            wo, "flags", flags_json(w.flags, kWinFlags, sizeof(kWinFlags) / sizeof(kWinFlags[0])));
        cJSON *els = cJSON_AddArrayToObject(wo, "elements");
        for (const FakeElement &e : w.elements) {
            cJSON *eo = cJSON_CreateObject();
            cJSON_AddNumberToObject(eo, "id", e.id);
            cJSON_AddItemToObject(eo, "rect", rect_json(e.rect));
            cJSON *codes = cJSON_AddObjectToObject(eo, "codes");
            cJSON_AddNumberToObject(codes, "enter", e.code_enter);
            cJSON_AddNumberToObject(codes, "exit", e.code_exit);
            cJSON_AddNumberToObject(codes, "down", e.code_down);
            cJSON_AddNumberToObject(codes, "up", e.code_up);
            cJSON_AddNumberToObject(codes, "rdown", e.code_rdown);
            cJSON_AddNumberToObject(codes, "rup", e.code_rup);
            cJSON_AddItemToObject(
                eo, "flags", flags_json(e.flags, kElFlags, sizeof(kElFlags) / sizeof(kElFlags[0])));
            cJSON_AddItemToArray(els, eo);
        }
        cJSON_AddItemToArray(wins, wo);
    }
    char *txt = cJSON_Print(root);
    std::string s = txt ? txt : "";
    std::free(txt);
    cJSON_Delete(root);
    s += "\n";
    return s;
}

} // namespace fgp_test
