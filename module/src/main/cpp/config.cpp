#include "config.h"

#include <cstdio>
#include <cstdlib>

namespace cfg {

static std::string trim(const std::string &s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r')) a++;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r')) b--;
    return s.substr(a, b - a);
}

static bool to_bool(const std::string &v) {
    return v == "1" || v == "true" || v == "yes" || v == "on";
}

static int to_int(const std::string &v, int def, int lo, int hi) {
    if (v.empty()) return def;
    char *end = nullptr;
    long n = strtol(v.c_str(), &end, 10);
    if (end == v.c_str() || *end != '\0') return def;
    if (n < lo) return lo;
    if (n > hi) return hi;
    return (int) n;
}

// Package names: letters, digits, '.', '_' (Android rules); anything else is refused so it can never reach a path.
static bool valid_package(const std::string &p) {
    if (p.empty() || p.size() > 255 || p[0] == '.') return false;
    for (char ch : p) {
        bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '.' || ch == '_';
        if (!ok) return false;
    }
    return p.find("..") == std::string::npos;
}

void parse(const std::string &text, Config &c) {
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t nl = text.find('\n', pos);
        if (nl == std::string::npos) nl = text.size();
        std::string line = trim(text.substr(pos, nl - pos));
        pos = nl + 1;
        if (line.empty() || line[0] == '#') continue;
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = trim(line.substr(0, eq)), v = trim(line.substr(eq + 1));
        if (k == "package") {
            if (valid_package(v) && !has_package(c, v)) c.packages.push_back(v);
        } else if (k == "auto_dump") {
            c.auto_dump = to_bool(v);
        } else if (k == "delay") {
            c.delay = to_int(v, c.delay, 0, 3600);
        } else if (k == "script") {
            c.script = to_bool(v);
        } else if (k == "typeinfo") {
            c.typeinfo = to_bool(v);
        } else if (k == "strings") {
            c.strings = to_bool(v);
        } else if (k == "header") {
            c.header = to_bool(v);
        } else if (k == "metadata") {
            c.metadata = to_bool(v);
        } else if (k == "lib_image") {
            c.lib_image = to_bool(v);
        } else if (k == "unity_version") {
            c.unity_version = to_bool(v);
        } else if (k == "wait_lib") {
            c.wait_lib = to_int(v, c.wait_lib, 5, 600);
        } else if (k == "lib") {
            if (!v.empty() && v.find('/') == std::string::npos) c.lib = v;
        } else if (k == "out_dir") {
            if (v.size() > 1 && v[0] == '/' && v.find("..") == std::string::npos) c.out_dir = v;
        }
    }
}

std::string serialize(const Config &c) {
    std::string s;
    for (const auto &p : c.packages) s += "package=" + p + "\n";
    s += std::string("auto_dump=") + (c.auto_dump ? "1" : "0") + "\n";
    s += "delay=" + std::to_string(c.delay) + "\n";
    s += std::string("script=") + (c.script ? "1" : "0") + "\n";
    s += std::string("typeinfo=") + (c.typeinfo ? "1" : "0") + "\n";
    s += std::string("strings=") + (c.strings ? "1" : "0") + "\n";
    s += std::string("header=") + (c.header ? "1" : "0") + "\n";
    s += std::string("metadata=") + (c.metadata ? "1" : "0") + "\n";
    s += std::string("lib_image=") + (c.lib_image ? "1" : "0") + "\n";
    s += std::string("unity_version=") + (c.unity_version ? "1" : "0") + "\n";
    s += "wait_lib=" + std::to_string(c.wait_lib) + "\n";
    s += "lib=" + c.lib + "\n";
    s += "out_dir=" + c.out_dir + "\n";
    return s;
}

bool has_package(const Config &c, const std::string &pkg) {
    for (const auto &p : c.packages)
        if (p == pkg) return true;
    return false;
}

bool load(const char *path, Config &c) {
    FILE *f = fopen(path, "re");
    if (!f) return false;
    std::string text;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) text.append(buf, n);
    fclose(f);
    parse(text, c);
    return true;
}

}  // namespace cfg
