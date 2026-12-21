/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* A minimal host with an in-memory user directory (read_file / file_mtime), for the config and
 * tunables tests. */
#ifndef FGP_TESTS_CONFIG_HOST_H
#define FGP_TESTS_CONFIG_HOST_H

#include "fallout_gamepad/fallout_gamepad.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <map>
#include <string>
#include <vector>

namespace cfgtest {

struct File {
    std::string text;
    int64_t mtime;
};

struct Host {
    std::map<std::string, File> files;
    std::vector<std::string> log;
    int reads = 0;
    int frees = 0;

    void put(const std::string &path, const std::string &text, int64_t mtime) {
        files[path] = File{text, mtime};
    }
    bool logged(const char *needle) const {
        for (const std::string &l : log)
            if (l.find(needle) != std::string::npos)
                return true;
        return false;
    }
    /* true when one log line contains every needle */
    bool logged_all(std::initializer_list<const char *> needles) const {
        for (const std::string &l : log) {
            bool all = true;
            for (const char *n : needles)
                all = all && l.find(n) != std::string::npos;
            if (all)
                return true;
        }
        return false;
    }
    std::string dump_log() const {
        std::string s;
        for (const std::string &l : log)
            s += l + "\n";
        return s;
    }
};

inline void h_get_state(void *, fgp_host_state *out) {
    out->screen_w = 640;
    out->screen_h = 480;
}
inline int32_t h_resolve(void *, const char *) {
    return -1;
}
inline void h_inject_key(void *, int32_t, int32_t) {}
inline int h_perform(void *, const fgp_command *) {
    return 0;
}
inline void h_log(void *u, int, const char *msg) {
    static_cast<Host *>(u)->log.push_back(msg);
}
inline int h_read_file(void *u, const char *path, char **data, size_t *len) {
    Host *h = static_cast<Host *>(u);
    auto it = h->files.find(path);
    if (it == h->files.end())
        return 0;
    ++h->reads;
    *len = it->second.text.size();
    *data = static_cast<char *>(std::malloc(*len + 1));
    std::memcpy(*data, it->second.text.c_str(), *len + 1);
    return 1;
}
inline int64_t h_file_mtime(void *u, const char *path) {
    Host *h = static_cast<Host *>(u);
    auto it = h->files.find(path);
    return it == h->files.end() ? -1 : it->second.mtime;
}
inline void h_free_buffer(void *u, void *p) {
    ++static_cast<Host *>(u)->frees;
    std::free(p);
}

inline fgp_host make_host(Host *h) {
    fgp_host host;
    fgp_host_defaults(&host);
    host.user = h;
    host.get_state = h_get_state;
    host.resolve_key = h_resolve;
    host.resolve_action = h_resolve;
    host.inject_key = h_inject_key;
    host.perform = h_perform;
    host.log = h_log;
    host.read_file = h_read_file;
    host.file_mtime = h_file_mtime;
    host.free_buffer = h_free_buffer;
    return host;
}

/* Create a context; user_dir is set so the user files are consulted. */
inline fgp_ctx *create(Host *h, uint32_t flags = 0, const char *user_dir = "/fake/user") {
    fgp_host host = make_host(h);
    fgp_init init;
    fgp_init_defaults(&init);
    init.profile = "fo2";
    init.user_dir = user_dir;
    init.flags = flags;
    return fgp_create(&host, &init);
}

inline double tget(fgp_ctx *ctx, const char *key) {
    double v = -12345;
    fgp_tunable_get(ctx, key, &v);
    return v;
}

} // namespace cfgtest

#endif
