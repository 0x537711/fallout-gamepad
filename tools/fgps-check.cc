/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * fgps-check: syntax check of .fgps harness scripts with the runner's own parser
 * (src/harness/script.h), for CI and for authors before a live run.
 *
 *   fgps-check PATH...
 *
 * Each PATH is a script or a directory searched recursively for *.fgps. A script under a
 * directory named after a profile (harness-scripts/fo2/...) must declare that profile when it
 * has a `profile` line. Prints one line per problem ("<file>:<line>: <message>").
 *
 * Exit: 0 all scripts parse, 1 a script has errors, 2 usage or I/O problem (or no scripts).
 */

#include "harness/script.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

namespace fs = std::filesystem;
namespace h = fgp::harness;

namespace {

bool read(const fs::path &p, std::string *out) {
    std::ifstream f(p, std::ios::binary);
    if (!f)
        return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    *out = ss.str();
    return true;
}

} // namespace

int main(int argc, char **argv) {
    if (argc < 2 || std::string(argv[1]) == "-h" || std::string(argv[1]) == "--help") {
        std::fputs("usage: fgps-check PATH...  (scripts or directories of *.fgps)\n", stderr);
        return 2;
    }
    std::vector<fs::path> files;
    for (int i = 1; i < argc; ++i) {
        const fs::path p = argv[i];
        std::error_code ec;
        if (fs::is_directory(p, ec)) {
            for (fs::recursive_directory_iterator it(p, ec), end; !ec && it != end;
                 it.increment(ec))
                if (it->is_regular_file() && it->path().extension() == ".fgps")
                    files.push_back(it->path());
        } else if (fs::is_regular_file(p, ec)) {
            files.push_back(p);
        } else {
            std::fprintf(stderr, "fgps-check: %s: no such file or directory\n", argv[i]);
            return 2;
        }
    }
    std::sort(files.begin(), files.end());
    if (files.empty()) {
        std::fputs("fgps-check: no .fgps scripts found\n", stderr);
        return 2;
    }
    int bad = 0;
    for (const fs::path &f : files) {
        std::string text;
        if (!read(f, &text)) {
            std::fprintf(stderr, "fgps-check: %s: cannot read\n", f.string().c_str());
            return 2;
        }
        h::Script s;
        h::ParseError e;
        if (!h::parse(text.data(), text.size(), &s, &e)) {
            std::printf("%s:%d: %s\n", f.string().c_str(), e.line, e.message.c_str());
            ++bad;
            continue;
        }
        const std::string dir = f.parent_path().filename().string();
        for (const h::Command &c : s.cmds)
            if (c.op == h::Op::Profile && (dir == "fo2" || dir == "fo1in2") && c.name != dir) {
                std::printf("%s:%d: profile '%s' in a script under %s/\n", f.string().c_str(),
                            c.line, c.name.c_str(), dir.c_str());
                ++bad;
            }
    }
    std::printf("fgps-check: %zu script(s), %d with errors\n", files.size(), bad);
    return bad ? 1 : 0;
}
