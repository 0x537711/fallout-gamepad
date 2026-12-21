/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "config/json.h"

#include "cJSON.h"

#include <cstdarg>
#include <cstdio>
#include <vector>

namespace fgp {
namespace json {

namespace {

bool plain_identifier(const char *s) {
    if (!s || !*s)
        return false;
    for (const char *p = s; *p; ++p) {
        char c = *p;
        bool alpha = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
        bool digit = c >= '0' && c <= '9';
        if (!(alpha || (digit && p != s)))
            return false;
    }
    return true;
}

struct Frame {
    bool object;
    bool expect_key;
    int idx;
    std::string key;
};

} // namespace

std::string member(const std::string &base, const char *key) {
    if (plain_identifier(key))
        return base + "." + key;
    std::string out = base + "[\"";
    for (const char *p = key ? key : ""; *p; ++p) {
        if (*p == '"' || *p == '\\')
            out += '\\';
        out += *p;
    }
    return out + "\"]";
}

std::string index(const std::string &base, int i) {
    char buf[24];
    std::snprintf(buf, sizeof buf, "[%d]", i);
    return base + buf;
}

const char *type_name(const cJSON *v) {
    if (!v)
        return "nothing";
    if (cJSON_IsNull(v))
        return "null";
    if (cJSON_IsBool(v))
        return "boolean";
    if (cJSON_IsNumber(v))
        return "number";
    if (cJSON_IsString(v))
        return "string";
    if (cJSON_IsArray(v))
        return "array";
    if (cJSON_IsObject(v))
        return "object";
    return "invalid";
}

std::string where(const char *origin, const std::string &path, const char *fmt, ...) {
    char msg[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    std::string out = origin ? origin : "(data)";
    out += ": ";
    out += path;
    out += ": ";
    out += msg;
    return out;
}

std::string path_at(const char *text, size_t len, size_t off, int *line, int *col) {
    if (off > len)
        off = len;
    std::vector<Frame> stack;
    int ln = 1, cl = 1;
    std::string str;
    for (size_t i = 0; i < off; ++i) {
        char c = text[i];
        if (c == '\n') {
            ++ln;
            cl = 1;
        } else {
            ++cl;
        }
        if (c == '"') {
            /* read a whole string; it may run past off when the error is inside it */
            str.clear();
            size_t j = i + 1;
            for (; j < len && text[j] != '"'; ++j) {
                if (text[j] == '\\' && j + 1 < len)
                    ++j;
                str += text[j];
            }
            if (!stack.empty() && stack.back().object && stack.back().expect_key) {
                stack.back().key = str;
                stack.back().expect_key = false;
            }
            for (size_t k = i + 1; k <= j && k < off; ++k) {
                if (text[k] == '\n') {
                    ++ln;
                    cl = 1;
                } else {
                    ++cl;
                }
            }
            i = j;
            continue;
        }
        switch (c) {
        case '{':
            stack.push_back(Frame{true, true, 0, std::string()});
            break;
        case '[':
            stack.push_back(Frame{false, false, 0, std::string()});
            break;
        case '}':
        case ']':
            if (!stack.empty())
                stack.pop_back();
            break;
        case ',':
            if (!stack.empty()) {
                if (stack.back().object) {
                    stack.back().expect_key = true;
                    stack.back().key.clear();
                } else {
                    ++stack.back().idx;
                }
            }
            break;
        default:
            break;
        }
    }
    if (line)
        *line = ln;
    if (col)
        *col = cl;
    std::string path = "$";
    for (const Frame &f : stack) {
        if (f.object) {
            if (f.key.empty())
                break;
            path = member(path, f.key.c_str());
        } else {
            path = index(path, f.idx);
        }
    }
    return path;
}

cJSON *parse(const char *text, size_t len, const char *origin, std::string *err) {
    const char *org = origin ? origin : "(data)";
    if (!text) {
        if (err)
            *err = std::string(org) + ": no data";
        return nullptr;
    }
    size_t start = 0;
    while (start < len && (text[start] == ' ' || text[start] == '\t' || text[start] == '\n' ||
                           text[start] == '\r'))
        ++start;
    if (start == len) {
        if (err)
            *err = std::string(org) + ": empty document";
        return nullptr;
    }
    const char *end = nullptr;
    cJSON *root = cJSON_ParseWithLengthOpts(text, len, &end, 0);
    size_t off = end ? static_cast<size_t>(end - text) : 0;
    if (root) {
        while (off < len && (text[off] == ' ' || text[off] == '\t' || text[off] == '\n' ||
                             text[off] == '\r' || text[off] == '\0'))
            ++off;
        if (off == len)
            return root;
        cJSON_Delete(root);
        root = nullptr;
    }
    if (err) {
        int line = 0, col = 0;
        std::string path = path_at(text, len, off, &line, &col);
        char buf[64];
        std::snprintf(buf, sizeof buf, ":%d:%d: ", line, col);
        *err = std::string(org) + buf + path + ": JSON syntax error";
    }
    return nullptr;
}

} // namespace json
} // namespace fgp
