/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "overlay/glyphs.h"

#include "config/embedded.h"
#include "overlay/png.h"

#include <cJSON.h>

#include <cstring>

namespace fgp {
namespace overlay {

const char *const kGlyphFamilies[kGlyphFamilyCount] = {"xbox", "playstation", "nintendo", "deck",
                                                       "generic"};
const char *const kGlyphSets[2] = {"mono", "coloured"};

const char *family_key(int f) {
    switch (f) {
    case FGP_FAMILY_XBOX:
        return "xbox";
    case FGP_FAMILY_PLAYSTATION:
        return "playstation";
    case FGP_FAMILY_NINTENDO:
        return "nintendo";
    case FGP_FAMILY_STEAMDECK:
        return "deck";
    default:
        return "generic";
    }
}

std::string glyph_for_input(const std::string &in) {
    static const char *const kNoArt[] = {"guide",     "misc1",     "paddle_l4", "paddle_r4",
                                         "paddle_l5", "paddle_r5", "touchpad"};
    for (const char *n : kNoArt)
        if (in == n)
            return "";
    if (in == "l3")
        return "ls_click";
    if (in == "r3")
        return "rs_click";
    return in;
}

bool GlyphAtlas::load(const char *text, size_t len, std::string *err) {
    rects_.clear();
    w_ = h_ = 0;
    cJSON *root = cJSON_ParseWithLength(text, len);
    if (!root) {
        if (err)
            *err = "atlas.json: not JSON";
        return false;
    }
    bool ok = true;
    const cJSON *size = cJSON_GetObjectItemCaseSensitive(root, "size");
    const cJSON *sets = cJSON_GetObjectItemCaseSensitive(root, "sets");
    if (!cJSON_IsArray(size) || cJSON_GetArraySize(size) != 2 || !cJSON_IsObject(sets)) {
        if (err)
            *err = "atlas.json: needs size [w, h] and sets";
        ok = false;
    } else {
        w_ = cJSON_GetArrayItem(size, 0)->valueint;
        h_ = cJSON_GetArrayItem(size, 1)->valueint;
        for (const cJSON *s = sets->child; s && ok; s = s->next)
            for (const cJSON *f = s->child; f && ok; f = f->next)
                for (const cJSON *g = f->child; g; g = g->next) {
                    if (!cJSON_IsArray(g) || cJSON_GetArraySize(g) != 4) {
                        if (err)
                            *err = std::string("atlas.json: bad rect for ") + g->string;
                        ok = false;
                        break;
                    }
                    fgp_rect r = {
                        cJSON_GetArrayItem(g, 0)->valueint, cJSON_GetArrayItem(g, 1)->valueint,
                        cJSON_GetArrayItem(g, 2)->valueint, cJSON_GetArrayItem(g, 3)->valueint};
                    rects_[std::string(s->string) + "/" + f->string + "/" + g->string] = r;
                }
    }
    cJSON_Delete(root);
    if (!ok) {
        rects_.clear();
        w_ = h_ = 0;
    }
    return ok;
}

bool GlyphAtlas::find(const std::string &set, const std::string &family, const std::string &id,
                      fgp_rect *out) const {
    for (const std::string &fam : {family, std::string("common")}) {
        auto it = rects_.find(set + "/" + fam + "/" + id);
        if (it != rects_.end()) {
            if (out)
                *out = it->second;
            return true;
        }
    }
    return false;
}

bool GlyphAtlas::everywhere(const std::string &id) const {
    if (id.empty() || !loaded())
        return false;
    for (const char *s : kGlyphSets)
        for (const char *f : kGlyphFamilies)
            if (!find(s, f, id, nullptr))
                return false;
    return true;
}

const GlyphAtlas &embedded_atlas() {
    static const GlyphAtlas atlas = [] {
        GlyphAtlas a;
        if (const embedded::File *f = embedded::find("glyphs/atlas.json"))
            a.load(reinterpret_cast<const char *>(f->data), *f->len, nullptr);
        return a;
    }();
    return atlas;
}

namespace {

struct AtlasPixels {
    bool ok = false;
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
};

AtlasPixels decode_atlas(int scale) {
    AtlasPixels p;
    const std::string path = "glyphs/atlas@" + std::to_string(scale) + "x.png";
    if (const embedded::File *f = embedded::find(path.c_str()))
        p.ok = decode_png(f->data, *f->len, p.rgba, &p.w, &p.h);
    return p;
}

} // namespace

const std::vector<uint8_t> *embedded_atlas_pixels(int scale, int *w, int *h) {
    /* one function-local static per scale: decoded on first use only */
    const AtlasPixels *p = nullptr;
    switch (scale) {
    case 1: {
        static const AtlasPixels p1 = decode_atlas(1);
        p = &p1;
        break;
    }
    case 2: {
        static const AtlasPixels p2 = decode_atlas(2);
        p = &p2;
        break;
    }
    case 3: {
        static const AtlasPixels p3 = decode_atlas(3);
        p = &p3;
        break;
    }
    default:
        return nullptr;
    }
    if (!p->ok)
        return nullptr;
    *w = p->w;
    *h = p->h;
    return &p->rgba;
}

} // namespace overlay
} // namespace fgp
