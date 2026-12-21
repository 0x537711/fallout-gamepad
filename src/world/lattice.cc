/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Hex lattice data loader. See lattice.h. */

#include "world/lattice.h"

#include "config/embedded.h"
#include "config/json.h"

#include "cJSON.h"

#include <cstring>

namespace fgp {
namespace world {
namespace {

const char kFile[] = "profiles/hex.json";

bool get_int(const cJSON *o, const char *key, const std::string &path, const char *origin,
             int32_t *out, std::string *err) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    if (!cJSON_IsNumber(v)) {
        *err = json::where(origin, json::member(path, key), "expected a number");
        return false;
    }
    *out = static_cast<int32_t>(v->valuedouble);
    return true;
}

bool get_step(const cJSON *o, const std::string &path, const char *origin, LatticeStep *out,
              std::string *err) {
    return get_int(o, "dx", path, origin, &out->dx, err) &&
           get_int(o, "dy", path, origin, &out->dy, err);
}

} // namespace

const LatticeDirection *Lattice::find(const char *n) const {
    for (const LatticeDirection &d : directions)
        if (d.name == n)
            return &d;
    return nullptr;
}

bool parse_lattice(const char *text, size_t len, const char *origin, const char *profile,
                   Lattice *out, std::string *err) {
    cJSON *root = json::parse(text, len, origin, err);
    if (!root)
        return false;
    bool ok = false;
    do {
        const cJSON *profiles = cJSON_GetObjectItemCaseSensitive(root, "profiles");
        const cJSON *pname = cJSON_GetObjectItemCaseSensitive(profiles, profile ? profile : "");
        if (!cJSON_IsString(pname)) {
            *err = json::where(origin,
                               json::member(json::member("$", "profiles"), profile ? profile : ""),
                               "no lattice for this profile");
            break;
        }
        const std::string base = json::member(json::member("$", "lattices"), pname->valuestring);
        const cJSON *lat = cJSON_GetObjectItemCaseSensitive(
            cJSON_GetObjectItemCaseSensitive(root, "lattices"), pname->valuestring);
        if (!cJSON_IsObject(lat)) {
            *err = json::where(origin, base, "missing lattice");
            break;
        }
        Lattice l;
        l.name = pname->valuestring;
        const cJSON *box = cJSON_GetObjectItemCaseSensitive(lat, "box");
        const cJSON *centre = cJSON_GetObjectItemCaseSensitive(lat, "centre");
        if (!get_int(box, "w", json::member(base, "box"), origin, &l.box_w, err) ||
            !get_int(box, "h", json::member(base, "box"), origin, &l.box_h, err) ||
            !get_int(centre, "x", json::member(base, "centre"), origin, &l.centre_x, err) ||
            !get_int(centre, "y", json::member(base, "centre"), origin, &l.centre_y, err))
            break;
        const cJSON *nb = cJSON_GetObjectItemCaseSensitive(lat, "neighbours");
        const cJSON *bw = cJSON_GetObjectItemCaseSensitive(lat, "between");
        const cJSON *order = cJSON_GetObjectItemCaseSensitive(lat, "order");
        if (!cJSON_IsArray(order)) {
            *err = json::where(origin, json::member(base, "order"), "expected an array");
            break;
        }
        bool bad = false;
        int i = 0;
        const cJSON *it = nullptr;
        cJSON_ArrayForEach(it, order) {
            const std::string at = json::index(json::member(base, "order"), i++);
            if (!cJSON_IsString(it)) {
                *err = json::where(origin, at, "expected a direction name");
                bad = true;
                break;
            }
            LatticeDirection d;
            d.name = it->valuestring;
            const cJSON *n = cJSON_GetObjectItemCaseSensitive(nb, d.name.c_str());
            const cJSON *b = cJSON_GetObjectItemCaseSensitive(bw, d.name.c_str());
            const cJSON *angle = cJSON_GetObjectItemCaseSensitive(n ? n : b, "angle_deg");
            d.angle_deg = cJSON_IsNumber(angle) ? angle->valuedouble : 0;
            if (n) {
                const std::string p =
                    json::member(json::member(base, "neighbours"), d.name.c_str());
                if (!get_step(n, p, origin, &d.first, err)) {
                    bad = true;
                    break;
                }
                d.second = d.net = d.first;
            } else if (b) {
                const std::string p = json::member(json::member(base, "between"), d.name.c_str());
                const cJSON *alt = cJSON_GetObjectItemCaseSensitive(b, "alternate");
                const cJSON *a0 = cJSON_GetArrayItem(alt, 0);
                const cJSON *a1 = cJSON_GetArrayItem(alt, 1);
                const cJSON *s0 = cJSON_IsString(a0)
                                      ? cJSON_GetObjectItemCaseSensitive(nb, a0->valuestring)
                                      : nullptr;
                const cJSON *s1 = cJSON_IsString(a1)
                                      ? cJSON_GetObjectItemCaseSensitive(nb, a1->valuestring)
                                      : nullptr;
                if (cJSON_GetArraySize(alt) != 2 || !s0 || !s1) {
                    *err = json::where(origin, json::member(p, "alternate"),
                                       "expected two neighbour names");
                    bad = true;
                    break;
                }
                d.between = true;
                if (!get_step(s0, p, origin, &d.first, err) ||
                    !get_step(s1, p, origin, &d.second, err)) {
                    bad = true;
                    break;
                }
                d.net.dx = d.first.dx + d.second.dx;
                d.net.dy = d.first.dy + d.second.dy;
            } else {
                *err =
                    json::where(origin, at, "'%s' is neither a neighbour nor a between direction",
                                d.name.c_str());
                bad = true;
                break;
            }
            l.directions.push_back(d);
        }
        if (bad)
            break;
        *out = l;
        ok = true;
    } while (false);
    cJSON_Delete(root);
    return ok;
}

bool load_lattice(const char *profile, Lattice *out, std::string *err) {
    const embedded::File *f = embedded::find(kFile);
    if (!f) {
        *err = std::string(kFile) + ": not embedded in this build";
        return false;
    }
    return parse_lattice(reinterpret_cast<const char *>(f->data), *f->len, kFile, profile, out,
                         err);
}

} // namespace world
} // namespace fgp
