/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * fgp-validate: the static "no dead corners" check over a data tree (architecture §3.5.2).
 *
 *   fgp-validate [--data DIR] [--profile P]... [--all] [--snapshots DIR]...
 *                [--contexts FILE] [--bindings FILE]... [--json]
 *
 *   --data DIR       data tree (default: ./data): screens/<profile>/<id>.json,
 *                    contexts.json and bindings/default.json when present
 *   --profile P      validate profile P (repeatable)
 *   --all            validate every profile under DIR/screens (the default without --profile)
 *   --snapshots DIR  snapshot files (*.json, searched recursively) for coverage and geometry;
 *                    a snapshot applies to its "profile" (any profile when null) and to the
 *                    screen named by "name" (else whichever screen matches it)
 *   --contexts FILE  context list (default DIR/contexts.json)
 *   --bindings FILE  extra bindings layer (preset or user diff) on top of
 *                    DIR/bindings/default.json; repeatable, later files override
 *   --json           machine-readable report on stdout
 *   --no-library     leave out the library-drawn screens (Controller settings, Tuning page)
 *
 * Glyph checks (G02) read DIR/glyphs/atlas.json, falling back to the copy built into the
 * library. Hints are glyph badges only (owner decision 2026-12-19): there is no hint data.
 *
 * The library-drawn screens are generated (widgets/libscreens.h): the Tuning page from the
 * tunables in DIR/tunables.json. They are validated with every profile unless --no-library.
 *
 * Exit: 0 no errors (warnings allowed), 1 errors, 2 usage or I/O problem.
 */

#include "focus/validate.h"
#include "widgets/libscreens.h"

#include <algorithm>
#include <climits>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace fgp::focus;

namespace {

bool read_file(const fs::path &p, std::string *out) {
    std::ifstream f(p, std::ios::binary);
    if (!f)
        return false;
    std::stringstream ss;
    ss << f.rdbuf();
    *out = ss.str();
    return true;
}

std::vector<fs::path> json_files(const fs::path &dir, bool recursive) {
    std::vector<fs::path> out;
    std::error_code ec;
    if (recursive) {
        for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
            if (it->is_regular_file() && it->path().extension() == ".json")
                out.push_back(it->path());
    } else {
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
            if (it->is_regular_file() && it->path().extension() == ".json")
                out.push_back(it->path());
    }
    std::sort(out.begin(), out.end());
    return out;
}

/* Key names the CLI can resolve without an engine: single printable characters are their
 * ASCII code (the engine's letter keys), plus a few control keys with ASCII codes. Anything
 * else gets a code that matches no element, and a key_unresolved warning. */
struct KeyCtx {
    Report *report;
    std::set<std::string> warned;
    ConditionNames conds; /* one name table shared by the screens and the snapshots */
};

bool condition_bit(void *user, const char *name, uint64_t *bit) {
    return ConditionNames::callback(&static_cast<KeyCtx *>(user)->conds, name, bit);
}

int32_t resolve_key(void *user, const char *name) {
    KeyCtx &k = *static_cast<KeyCtx *>(user);
    size_t n = std::strlen(name);
    if (n == 1 && name[0] > 32 && name[0] < 127)
        return static_cast<unsigned char>(name[0]);
    static const struct {
        const char *name;
        int32_t code;
    } kNamed[] = {{"backspace", 8}, {"tab", 9},  {"enter", 13}, {"return", 13},
                  {"escape", 27},   {"esc", 27}, {"space", 32}};
    for (const auto &e : kNamed)
        if (!std::strcmp(name, e.name))
            return e.code;
    if (k.warned.insert(name).second)
        k.report->add(Check::KeyUnresolved, "", "", "", "",
                      std::string("the CLI cannot resolve key '") + name +
                          "' without the engine; bind selectors by integer code instead");
    return INT32_MAX; /* never matches a real element */
}

/* A library context without an engine, to generate the library-drawn screens. */
struct LibCtx {
    fgp_ctx *ctx = nullptr;
    ~LibCtx() { fgp_destroy(ctx); }
};

void stub_state(void *, fgp_host_state *out) {
    std::memset(out, 0, sizeof *out);
    out->struct_size = sizeof *out;
}
int32_t stub_key(void *, const char *) {
    return -1;
}
void stub_inject(void *, int32_t, int32_t) {}
int stub_perform(void *, const fgp_command *) {
    return 0;
}
void stub_log(void *, int level, const char *msg) {
    if (level >= FGP_LOG_WARN)
        std::fprintf(stderr, "fgp-validate: library: %s\n", msg);
}

bool library_ctx(const fs::path &data, LibCtx *lc) {
    fgp_host h;
    fgp_host_defaults(&h);
    h.get_state = stub_state;
    h.resolve_key = stub_key;
    h.resolve_action = stub_key;
    h.inject_key = stub_inject;
    h.perform = stub_perform;
    h.log = stub_log;
    fgp_init in;
    fgp_init_defaults(&in);
    in.flags = FGP_IF_NO_EMBEDDED_DATA;
    lc->ctx = fgp_create(&h, &in);
    if (!lc->ctx)
        return false;
    std::string text;
    fs::path tun = data / "tunables.json";
    if (read_file(tun, &text) &&
        fgp_load_data(lc->ctx, text.data(), text.size(), "tunables.json") != FGP_OK)
        return false;
    return true;
}

int usage() {
    std::fputs(
        "usage: fgp-validate [--data DIR] [--profile P]... [--all] [--snapshots DIR]...\n"
        "                    [--contexts FILE] [--bindings FILE]... [--json] [--no-library]\n",
        stderr);
    return 2;
}

} // namespace

int main(int argc, char **argv) {
    fs::path data = "data";
    std::vector<std::string> profiles;
    std::vector<fs::path> snapshot_dirs, binding_files;
    fs::path contexts_file;
    bool all = false, as_json = false, library = true;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto value = [&](const char *opt) -> const char * {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "fgp-validate: %s needs a value\n", opt);
                return nullptr;
            }
            return argv[++i];
        };
        const char *v = nullptr;
        if (a == "--all") {
            all = true;
        } else if (a == "--json") {
            as_json = true;
        } else if (a == "--no-library") {
            library = false;
        } else if (a == "--data" || a == "--profile" || a == "--snapshots" || a == "--contexts" ||
                   a == "--bindings") {
            if (!(v = value(a.c_str())))
                return usage();
            if (a == "--data")
                data = v;
            else if (a == "--profile")
                profiles.push_back(v);
            else if (a == "--snapshots")
                snapshot_dirs.push_back(v);
            else if (a == "--contexts")
                contexts_file = v;
            else
                binding_files.push_back(v);
        } else if (a == "-h" || a == "--help") {
            usage();
            return 0;
        } else {
            std::fprintf(stderr, "fgp-validate: unknown argument '%s'\n", a.c_str());
            return usage();
        }
    }

    Report report;
    KeyCtx keys{&report, {}, {}};
    ConditionNames &conds = keys.conds;

    /* screens */
    SourceSet src;
    fs::path screens = data / "screens";
    std::vector<std::string> found;
    std::error_code ec;
    for (fs::directory_iterator it(screens, ec), end; !ec && it != end; it.increment(ec))
        if (it->is_directory())
            found.push_back(it->path().filename().string());
    std::sort(found.begin(), found.end());
    if (all || profiles.empty())
        for (const std::string &p : found)
            if (std::find(profiles.begin(), profiles.end(), p) == profiles.end())
                profiles.push_back(p);
    for (const std::string &p : found) {
        for (const fs::path &f : json_files(screens / p, false)) {
            std::string text;
            if (!read_file(f, &text)) {
                std::fprintf(stderr, "fgp-validate: cannot read %s\n", f.c_str());
                return 2;
            }
            std::vector<Diag> diags;
            std::string origin = "screens/" + p + "/" + f.filename().string();
            src.add_text(p, f.stem().string(), origin, text.data(), text.size(), &diags);
            report_compile_diags(diags, p, &report);
        }
    }
    LibCtx lib;
    if (library) {
        if (!library_ctx(data, &lib)) {
            std::fprintf(stderr, "fgp-validate: cannot generate the library screens: %s\n",
                         fgp_last_error(lib.ctx));
            return 2;
        }
        for (const std::string &p : found)
            fgp::libscreens::add_sources(*lib.ctx, src, p);
    }
    for (const std::string &p : profiles)
        if (std::find(found.begin(), found.end(), p) == found.end())
            report.add(Check::Data, p, "", (screens / p).string(), "",
                       "no screens directory for this profile");

    /* snapshots */
    ValidateInput in;
    for (const fs::path &dir : snapshot_dirs) {
        if (!fs::is_directory(dir, ec)) {
            std::fprintf(stderr, "fgp-validate: %s is not a directory\n", dir.c_str());
            return 2;
        }
        in.snapshots_given = true;
        for (const fs::path &f : json_files(dir, true)) {
            std::string text, err;
            if (!read_file(f, &text)) {
                std::fprintf(stderr, "fgp-validate: cannot read %s\n", f.c_str());
                return 2;
            }
            Snapshot sn;
            sn.origin = f.string();
            if (!parse_snapshot(text.data(), text.size(), &conds, &sn, &err)) {
                report.add(Check::Data, "", "", sn.origin, "", err);
                continue;
            }
            in.snapshots.push_back(std::move(sn));
        }
    }

    /* contexts and bindings (L06); absent files mean "skip those checks" */
    BindingData bd;
    bool contexts_given = !contexts_file.empty();
    if (!contexts_given)
        contexts_file = data / "contexts.json";
    std::string text;
    if (read_file(contexts_file, &text)) {
        load_contexts(&bd, text.data(), text.size(), contexts_file.string(), &report);
    } else if (contexts_given) {
        std::fprintf(stderr, "fgp-validate: cannot read %s\n", contexts_file.c_str());
        return 2;
    }
    fs::path def = data / "bindings" / "default.json";
    if (read_file(def, &text))
        load_bindings(&bd, text.data(), text.size(), def.string(), &report);
    for (const fs::path &f : binding_files) {
        if (!read_file(f, &text)) {
            std::fprintf(stderr, "fgp-validate: cannot read %s\n", f.c_str());
            return 2;
        }
        load_bindings(&bd, text.data(), text.size(), f.string(), &report);
    }

    /* glyph checks (G02): DIR/glyphs/atlas.json, falling back to the copy built into the
       library */
    fgp::overlay::GlyphAtlas atlas = fgp::overlay::embedded_atlas();
    {
        const fs::path ap = data / "glyphs" / "atlas.json";
        std::string err;
        if (read_file(ap, &text) && !atlas.load(text.data(), text.size(), &err))
            report.add(Check::Data, "", "", ap.string(), "", err);
    }
    in.atlas = atlas.loaded() ? &atlas : nullptr;
    if (!in.atlas)
        report.add(Check::CheckSkipped, "", "", "", "", "glyph checks skipped: no glyph atlas");

    in.sources = &src;
    in.profiles = profiles;
    in.bindings = &bd;
    in.compile.user = &keys;
    in.compile.resolve_key = resolve_key;
    in.compile.condition_bit = condition_bit;
    validate_set(in, &report);

    if (as_json)
        std::fputs(report.json().c_str(), stdout);
    else
        std::fputs(report.text().c_str(), report.errors() ? stderr : stdout);
    return report.errors() ? 1 : 0;
}
