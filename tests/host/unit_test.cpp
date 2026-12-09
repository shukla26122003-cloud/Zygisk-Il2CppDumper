#include "config.h"
#include "fsutil.h"
#include "libinfo.h"
#include "dump_writer.h"
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <elf.h>
#include <sys/stat.h>
#include <unistd.h>
static int fails = 0, passes = 0;
#define CHECK(c, msg) do { if (c) passes++; else { fails++; printf("FAIL %s (line %d)\n", msg, __LINE__); } } while (0)
static uintptr_t g_slots[6];   // pretend metadata-usage slots in .bss
int main() {
    // config
    cfg::Config c;
    cfg::parse("# c\npackage=com.dts.freefiremax\npackage=com.dts.freefiremax\npackage=bad;rm -rf\npackage=../x\n"
               "auto_dump=0\ndelay=99999\nscript=yes\nlib=../evil.so\nlib=libgame.so\nout_dir=/sdcard/../x\nwait_lib=1\n junk\n", c);
    CHECK(c.packages.size() == 1 && c.packages[0] == "com.dts.freefiremax", "package dedupe and validation");
    CHECK(!c.auto_dump && c.delay == 3600 && c.script && c.wait_lib == 5, "bool/int parse and clamp");
    CHECK(c.lib == "libgame.so", "lib with a slash refused");
    CHECK(c.out_dir == "/storage/emulated/0/Download/dumps-zygisk", "out_dir with .. refused");
    cfg::Config r;
    cfg::parse(cfg::serialize(c), r);
    CHECK(cfg::serialize(r) == cfg::serialize(c), "config round trip");
    // scan: class pointers in our own writable data are found at the right RVA, nothing else matches
    int k1, k2, k3;
    std::unordered_map<uintptr_t, uint32_t> classes{{(uintptr_t) &k1, 0}, {(uintptr_t) &k2, 1}, {(uintptr_t) &k3, 2}};
    g_slots[1] = (uintptr_t) &k1; g_slots[3] = (uintptr_t) &k2; g_slots[4] = (uintptr_t) &k2; g_slots[5] = 0x55;
    Dl_info info;
    dladdr((void *) &main, &info);
    li::LibInfo self = li::find((uintptr_t) info.dli_fbase, "");
    CHECK(self.found && !self.segments.empty(), "find the test executable by base");
    auto ranges = li::writable_ranges(self);
    auto res = li::scan(ranges, self.bias, classes);
    int got1 = 0, got2 = 0, got3 = 0;
    for (auto &h : res.hits) {
        uintptr_t addr = self.bias + h.first;
        if (h.second == 0 && addr == (uintptr_t) &g_slots[1]) got1++;
        if (h.second == 1 && (addr == (uintptr_t) &g_slots[3] || addr == (uintptr_t) &g_slots[4])) got2++;
        if (h.second == 2) got3++;
    }
    CHECK(got1 == 1 && got2 == 2 && got3 == 0, "scan finds slot RVAs, both duplicates, and no unused class");
    CHECK(res.words > 0, "scan looked at words");
    // ELF info of libc: build-id read, file offset maps inside an executable segment
    void *h = dlopen("libc.so.6", RTLD_NOW);
    void *sym = dlsym(h, "printf");
    Dl_info ci;
    dladdr(sym, &ci);
    li::LibInfo libc = li::find((uintptr_t) ci.dli_fbase, "");
    CHECK(libc.found && libc.build_id.size() == 40, "libc build-id read (20 bytes)");
    uint64_t rva = (uintptr_t) sym - libc.bias;
    uint64_t off = li::file_offset(libc, rva);
    bool in_x = false;
    for (auto &s : libc.segments) if ((s.flags & PF_X) && rva >= s.vaddr && rva < s.vaddr + s.filesz && off == rva - s.vaddr + s.offset) in_x = true;
    CHECK(off != UINT64_MAX && in_x, "file offset of printf");
    CHECK(li::file_offset(libc, 0xFFFFFFFFFFull) == UINT64_MAX, "rva outside segments gives no offset");
    CHECK(li::find(0, "libc.so.6").found, "find by name");
    // fs helpers used by the companion
    std::string t = "/tmp/ofx_dumper_fs";
    fsu::remove_tree(t);
    CHECK(fsu::mkdirs(t + "/a/b/c", 0755, true), "mkdirs nested with like_parent");
    CHECK(fsu::write_text(t + "/a/x.txt", "hello\n", 0644), "write_text");
    std::string back;
    CHECK(fsu::read_text(t + "/a/x.txt", back) && back == "hello\n", "read_text");
    { std::string big(8 << 20, (char) 0x5a); CHECK(fsu::write_text(t + "/big.bin", big, 0644), "write 8 MB"); }
    CHECK(fsu::copy_file(t + "/big.bin", t + "/a/b/c/dump.cs", 0664), "copy 8 MB file");
    struct stat s1{}, s2{};
    stat((t + "/big.bin").c_str(), &s1); stat((t + "/a/b/c/dump.cs").c_str(), &s2);
    CHECK(s1.st_size == s2.st_size && !fsu::exists(t + "/a/b/c/dump.cs.part"), "copy complete, no .part left");
    CHECK(!fsu::copy_file("/nonexistent", t + "/z", 0644) && !fsu::exists(t + "/z.part"), "failed copy leaves nothing");
    auto names = fsu::list(t + "/a");
    CHECK(names.size() == 2, "list without dot entries");
    CHECK(fsu::remove_tree(t) && !fsu::exists(t), "remove_tree");
    CHECK(fsu::timestamp().size() == 15, "timestamp format");
    CHECK(dw::json_escape(std::string("a\"b\\c\n\x01")) == "a\\\"b\\\\c\\n\\u0001", "json escape");
    printf("%d passed, %d failed\n", passes, fails);
    return fails != 0;
}
