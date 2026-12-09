#include "libinfo.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <elf.h>
#include <link.h>

namespace li {

namespace {

struct FindCtx {
    uintptr_t base;
    const std::string *name;
    LibInfo *out;
};

bool ends_with(const char *s, const std::string &suffix) {
    size_t n = strlen(s);
    return n >= suffix.size() && memcmp(s + n - suffix.size(), suffix.data(), suffix.size()) == 0;
}

void read_build_id(LibInfo &lib, const ElfW(Phdr) *ph, uintptr_t bias) {
    const char *p = reinterpret_cast<const char *>(bias + ph->p_vaddr);
    const char *end = p + ph->p_memsz;
    while (p + sizeof(ElfW(Nhdr)) <= end) {
        auto *nh = reinterpret_cast<const ElfW(Nhdr) *>(p);
        size_t name_sz = (nh->n_namesz + 3) & ~3u, desc_sz = (nh->n_descsz + 3) & ~3u;
        const char *name = p + sizeof(ElfW(Nhdr));
        const auto *desc = reinterpret_cast<const unsigned char *>(name + name_sz);
        if ((const char *) desc + nh->n_descsz > end) break;
        if (nh->n_type == NT_GNU_BUILD_ID && nh->n_namesz == 4 && memcmp(name, "GNU", 4) == 0) {
            char b[3];
            lib.build_id.clear();
            for (size_t i = 0; i < nh->n_descsz; i++) {
                snprintf(b, sizeof b, "%02x", desc[i]);
                lib.build_id += b;
            }
            return;
        }
        p = (const char *) desc + desc_sz;
    }
}

int on_lib(struct dl_phdr_info *info, size_t, void *data) {
    auto *ctx = static_cast<FindCtx *>(data);
    const char *nm = info->dlpi_name ? info->dlpi_name : "";
    bool match = ctx->base ? info->dlpi_addr == ctx->base : (*nm && ends_with(nm, *ctx->name));
    if (!match) return 0;
    LibInfo &lib = *ctx->out;
    lib.found = true;
    lib.bias = info->dlpi_addr;
    lib.path = nm;
    for (int i = 0; i < info->dlpi_phnum; i++) {
        const ElfW(Phdr) *ph = &info->dlpi_phdr[i];
        if (ph->p_type == PT_LOAD) {
            lib.segments.push_back({ph->p_vaddr, ph->p_memsz, ph->p_offset, ph->p_filesz, ph->p_flags});
        } else if (ph->p_type == PT_NOTE) {
            if (lib.build_id.empty()) read_build_id(lib, ph, info->dlpi_addr);
        }
    }
    return 1;
}

}  // namespace

LibInfo find(uintptr_t base, const std::string &name) {
    LibInfo lib;
    FindCtx ctx{base, &name, &lib};
    dl_iterate_phdr(on_lib, &ctx);
    return lib;
}

uint64_t file_offset(const LibInfo &lib, uint64_t rva) {
    for (const auto &s : lib.segments) {
        if ((s.flags & PF_X) && rva >= s.vaddr && rva < s.vaddr + s.filesz) return rva - s.vaddr + s.offset;
    }
    return UINT64_MAX;
}

std::vector<Range> readable_maps() {
    std::vector<Range> out;
    FILE *f = fopen("/proc/self/maps", "re");
    if (!f) return out;
    char line[1024];
    while (fgets(line, sizeof line, f)) {
        unsigned long long a, b;
        char perms[8] = {0};
        if (sscanf(line, "%llx-%llx %7s", &a, &b, perms) == 3 && perms[0] == 'r') {
            out.push_back({(uintptr_t) a, (uintptr_t) b});
        }
    }
    fclose(f);
    return out;
}

std::vector<Range> intersect(const std::vector<Range> &a, const std::vector<Range> &b) {
    std::vector<Range> out;
    for (const auto &x : a) {
        for (const auto &y : b) {
            uintptr_t s = std::max(x.start, y.start), e = std::min(x.end, y.end);
            if (s < e) out.push_back({s, e});
        }
    }
    std::sort(out.begin(), out.end(), [](const Range &l, const Range &r) { return l.start < r.start; });
    return out;
}

std::vector<Range> writable_ranges(const LibInfo &lib) {
    std::vector<Range> segs;
    for (const auto &s : lib.segments) {
        if (s.flags & PF_W) segs.push_back({lib.bias + (uintptr_t) s.vaddr, lib.bias + (uintptr_t) (s.vaddr + s.memsz)});
    }
    return intersect(segs, readable_maps());
}

ScanResult scan(const std::vector<Range> &ranges, uintptr_t bias, const std::unordered_map<uintptr_t, uint32_t> &classes) {
    ScanResult r;
    for (const auto &rg : ranges) {
        uintptr_t p = (rg.start + sizeof(uintptr_t) - 1) & ~(uintptr_t) (sizeof(uintptr_t) - 1);
        for (; p + sizeof(uintptr_t) <= rg.end; p += sizeof(uintptr_t)) {
            uintptr_t v;
            memcpy(&v, reinterpret_cast<const void *>(p), sizeof v);
            r.words++;
            auto it = classes.find(v);
            if (it != classes.end()) r.hits.emplace_back((uint64_t) (p - bias), it->second);
        }
    }
    return r;
}

size_t keep_main_region(std::vector<std::pair<uint64_t, uint32_t>> &hits, uint64_t gap) {
    if (hits.empty()) return 0;
    size_t best_start = 0, best_len = 0, start = 0;
    for (size_t i = 1; i <= hits.size(); i++) {
        if (i == hits.size() || hits[i].first - hits[i - 1].first > gap) {
            if (i - start > best_len) {
                best_start = start;
                best_len = i - start;
            }
            start = i;
        }
    }
    size_t dropped = hits.size() - best_len;
    std::vector<std::pair<uint64_t, uint32_t>> kept(hits.begin() + (long) best_start, hits.begin() + (long) (best_start + best_len));
    hits.swap(kept);
    return dropped;
}

}  // namespace li
