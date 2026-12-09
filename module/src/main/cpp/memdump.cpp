#include "memdump.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <elf.h>
#include <sys/uio.h>
#include <unistd.h>
#include <unordered_set>

namespace md {

size_t safe_read(uintptr_t addr, void *out, size_t len) {
    size_t done = 0;
    while (done < len) {
        struct iovec local{static_cast<char *>(out) + done, len - done};
        struct iovec remote{reinterpret_cast<void *>(addr + done), len - done};
        ssize_t n = process_vm_readv(getpid(), &local, 1, &remote, 1, 0);
        if (n > 0) {
            done += (size_t) n;
            continue;
        }
        if (n < 0 && errno == EINTR) continue;
        // partial failure: retry page by page so a hole in the middle only stops at the hole
        size_t page = 4096 - ((addr + done) & 4095);
        if (page >= len - done) break;
        local = {static_cast<char *>(out) + done, page};
        remote = {reinterpret_cast<void *>(addr + done), page};
        if (process_vm_readv(getpid(), &local, 1, &remote, 1, 0) != (ssize_t) page) break;
        done += page;
    }
    return done;
}

std::vector<Mapping> maps() {
    std::vector<Mapping> out;
    FILE *f = fopen("/proc/self/maps", "re");
    if (!f) return out;
    char line[4096];
    while (fgets(line, sizeof line, f)) {
        unsigned long long a, b;
        char perms[8] = {0};
        int path_at = 0;
        if (sscanf(line, "%llx-%llx %7s %*s %*s %*s %n", &a, &b, perms, &path_at) < 3) continue;
        std::string path = path_at > 0 ? std::string(line + path_at) : "";
        while (!path.empty() && (path.back() == '\n' || path.back() == ' ')) path.pop_back();
        out.push_back({(uintptr_t) a, (uintptr_t) b, perms, path});
    }
    fclose(f);
    std::sort(out.begin(), out.end(), [](const Mapping &x, const Mapping &y) { return x.start < y.start; });
    return out;
}

bool readable(const std::vector<Mapping> &m, uintptr_t addr, size_t len) {
    auto it = std::upper_bound(m.begin(), m.end(), addr, [](uintptr_t a, const Mapping &x) { return a < x.start; });
    if (it == m.begin()) return false;
    --it;
    return it->perms[0] == 'r' && addr >= it->start && addr + len <= it->end;
}

static bool contains(uintptr_t addr, size_t len, const char *needle) {
    const size_t chunk = 1 << 20, nlen = strlen(needle);
    std::vector<char> buf(chunk + nlen);
    for (size_t off = 0; off < len; off += chunk) {
        size_t want = std::min(chunk + nlen, len - off);
        size_t got = safe_read(addr + off, buf.data(), want);
        if (got >= nlen && memmem(buf.data(), got, needle, nlen)) return true;
        if (got < want) return false;
    }
    return false;
}

bool check_metadata(uintptr_t addr, Metadata &out) {
    uint32_t h[0x200];
    if (safe_read(addr, h, sizeof h) != sizeof h) return false;
    uint32_t first = h[2];   // stringLiteralOffset = size of the header in every version since 16
    if (first < 0x40 || first > sizeof h || first % 4 != 0) return false;
    uint64_t total = 0;
    int pairs = 0;
    for (uint32_t i = 2; i + 1 < first / 4; i += 2) {
        uint32_t off = h[i], size = h[i + 1];
        if (size == 0) continue;
        if (off < first || (uint64_t) off + size > (1ull << 30)) return false;
        total = std::max<uint64_t>(total, (uint64_t) off + size);
        pairs++;
    }
    if (pairs < 8 || total < (1 << 16)) return false;
    uint32_t str_off = h[6], str_size = h[7];   // stringOffset / stringSize: image, type and member names
    if (str_off < first || str_size < 16 || (uint64_t) str_off + str_size > total) return false;
    if (!contains(addr + str_off, std::min<uint64_t>(str_size, 64u << 20), "mscorlib")) return false;
    out.found = true;
    out.addr = addr;
    out.size = total;
    out.sanity = h[0];
    out.version = h[1];
    return true;
}

static bool scannable(const Mapping &m) {
    if (m.perms[0] != 'r' || m.end - m.start < (64u << 10)) return false;
    if (m.path.rfind("/dev/", 0) == 0 && m.path.find("ashmem") == std::string::npos) return false;
    if (m.path == "[vvar]" || m.path == "[vectors]" || m.path == "[vsyscall]") return false;
    if (m.path.rfind("/system/", 0) == 0 || m.path.rfind("/apex/", 0) == 0 || m.path.rfind("/vendor/", 0) == 0) return false;
    return true;
}

Metadata find_metadata(const li::LibInfo &lib, const std::vector<Mapping> &mm) {
    Metadata best;
    // A: the runtime keeps a pointer to the loaded metadata in its own data (holds even when the magic is wiped)
    std::unordered_set<uintptr_t> tried;
    for (const auto &r : li::writable_ranges(lib)) {
        for (uintptr_t p = (r.start + 7) & ~(uintptr_t) 7; p + 8 <= r.end; p += 8) {
            uintptr_t v;
            memcpy(&v, reinterpret_cast<const void *>(p), sizeof v);
            if (v & 3 || !readable(mm, v, 0x800) || !tried.insert(v).second) continue;
            auto it = std::upper_bound(mm.begin(), mm.end(), v, [](uintptr_t a, const Mapping &x) { return a < x.start; });
            --it;
            if (it->end - v < (1u << 16) || !scannable(*it)) continue;
            Metadata m;
            if (check_metadata(v, m) && m.size > best.size) {
                best = m;
                best.how = "pointer in il2cpp data";
            }
        }
    }
    if (best.found) return best;
    // B: the magic number anywhere in readable memory
    const size_t chunk = 4u << 20;
    std::vector<uint8_t> buf(chunk);
    for (const auto &m : mm) {
        if (!scannable(m)) continue;
        for (uintptr_t a = m.start; a < m.end; a += chunk) {
            size_t want = std::min<size_t>(chunk, m.end - a);
            size_t got = safe_read(a, buf.data(), want);
            for (size_t i = 0; i + 8 <= got; i += 4) {
                uint32_t s, v;
                memcpy(&s, &buf[i], 4);
                if (s != kSanity) continue;
                memcpy(&v, &buf[i + 4], 4);
                if (v < 16 || v > 40) continue;
                Metadata cand;
                if (check_metadata(a + i, cand) && cand.size > best.size) {
                    best = cand;
                    best.how = "magic scan";
                }
            }
            if (got < want) break;
        }
    }
    return best;
}

bool save_metadata(const Metadata &m, const std::string &path) {
    FILE *f = fopen(path.c_str(), "we");
    if (!f) return false;
    const size_t chunk = 4u << 20;
    std::vector<char> buf(chunk);
    bool ok = true;
    for (uint64_t off = 0; off < m.size && ok; off += chunk) {
        size_t want = (size_t) std::min<uint64_t>(chunk, m.size - off);
        size_t got = safe_read(m.addr + off, buf.data(), want);
        if (got < want) memset(buf.data() + got, 0, want - got);
        if (off == 0 && m.sanity != kSanity) memcpy(buf.data(), &kSanity, 4);   // wiped magic restored for tools
        ok = fwrite(buf.data(), 1, want, f) == want;
    }
    ok = fclose(f) == 0 && ok;
    return ok;
}

template <class Ehdr, class Phdr>
static void fix_elf(std::vector<char> &first, uint64_t image_size) {
    if (first.size() < sizeof(Ehdr)) return;
    auto *eh = reinterpret_cast<Ehdr *>(first.data());
    eh->e_shoff = 0;   // section headers point at file offsets that no longer exist
    eh->e_shnum = 0;
    eh->e_shstrndx = 0;
    if (eh->e_phoff + (uint64_t) eh->e_phnum * sizeof(Phdr) > first.size()) return;
    auto *ph = reinterpret_cast<Phdr *>(first.data() + eh->e_phoff);
    for (int i = 0; i < eh->e_phnum; i++) {
        if (ph[i].p_vaddr + ph[i].p_memsz > image_size) continue;
        ph[i].p_offset = ph[i].p_vaddr;
        if (ph[i].p_type == PT_LOAD) ph[i].p_filesz = ph[i].p_memsz;
    }
}

bool save_lib_image(const li::LibInfo &lib, const std::string &path, uint64_t &size_out) {
    uint64_t end = 0;
    for (const auto &s : lib.segments) end = std::max<uint64_t>(end, s.vaddr + s.memsz);
    end = (end + 4095) & ~4095ull;
    if (!lib.found || end == 0) return false;
    FILE *f = fopen(path.c_str(), "we");
    if (!f) return false;
    const size_t chunk = 4u << 20;
    std::vector<char> buf(chunk);
    bool ok = true;
    for (uint64_t off = 0; off < end && ok; off += chunk) {
        size_t want = (size_t) std::min<uint64_t>(chunk, end - off);
        memset(buf.data(), 0, want);
        // read page by page inside segments only; gaps between segments stay zero
        for (const auto &s : lib.segments) {
            uint64_t a = std::max<uint64_t>(off, s.vaddr & ~4095ull), b = std::min<uint64_t>(off + want, s.vaddr + s.memsz);
            for (uint64_t p = a; p < b; p += 4096) {
                size_t n = (size_t) std::min<uint64_t>(4096 - (p & 4095), b - p);
                safe_read(lib.bias + p, buf.data() + (p - off), n);
            }
        }
        if (off == 0) {
            std::vector<char> head(buf.begin(), buf.begin() + std::min<size_t>(want, 65536));
            if (head.size() > EI_CLASS && head[EI_CLASS] == ELFCLASS64) fix_elf<Elf64_Ehdr, Elf64_Phdr>(head, end);
            else fix_elf<Elf32_Ehdr, Elf32_Phdr>(head, end);
            memcpy(buf.data(), head.data(), head.size());
        }
        ok = fwrite(buf.data(), 1, want, f) == want;
    }
    ok = fclose(f) == 0 && ok;
    size_out = end;
    return ok;
}

std::string utf8(const uint16_t *s, size_t n) {
    std::string o;
    o.reserve(n);
    for (size_t i = 0; i < n; i++) {
        uint32_t c = s[i];
        if (c >= 0xD800 && c <= 0xDBFF && i + 1 < n && s[i + 1] >= 0xDC00 && s[i + 1] <= 0xDFFF) {
            c = 0x10000 + ((c - 0xD800) << 10) + (s[i + 1] - 0xDC00);
            i++;
        } else if (c >= 0xD800 && c <= 0xDFFF) {
            c = 0xFFFD;
        }
        if (c < 0x80) o += (char) c;
        else if (c < 0x800) { o += (char) (0xC0 | (c >> 6)); o += (char) (0x80 | (c & 0x3F)); }
        else if (c < 0x10000) { o += (char) (0xE0 | (c >> 12)); o += (char) (0x80 | ((c >> 6) & 0x3F)); o += (char) (0x80 | (c & 0x3F)); }
        else { o += (char) (0xF0 | (c >> 18)); o += (char) (0x80 | ((c >> 12) & 0x3F)); o += (char) (0x80 | ((c >> 6) & 0x3F)); o += (char) (0x80 | (c & 0x3F)); }
    }
    return o;
}

}  // namespace md
