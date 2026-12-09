// Memory-side helpers: safe reads, the metadata finder (pointer and magic paths, wiped magic), the library image,
// UTF-16 conversion, the struct header writer and the extra script.json sections.
#include "dump_writer.h"
#include "libinfo.h"
#include "memdump.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <elf.h>
#include <string>
#include <sys/mman.h>
#include <unistd.h>
#include <vector>
static int fails = 0;
static void check(bool c, const char *m) { printf("%s %s\n", c ? "ok  " : "FAIL", m); if (!c) fails++; }
volatile uintptr_t g_meta_ptr;   // (volatile: the store must really happen) like il2cpp's s_GlobalMetadata: lives in this binary's .bss

// A metadata-shaped buffer: header of (offset,size) pairs, string section with image names.
static std::vector<uint8_t> fake_metadata(uint32_t sanity) {
    const uint32_t header = 0x100, total = 0x30000;   // 31 sections of 0x1000 -> 0x1f100 bytes (finder wants >= 64 KB)
    std::vector<uint8_t> b(total, 0);
    uint32_t *h = reinterpret_cast<uint32_t *>(b.data());
    h[0] = sanity; h[1] = 31;
    uint32_t off = header;
    for (uint32_t i = 2; i < header / 4; i += 2) { h[i] = off; h[i + 1] = 0x1000; off += 0x1000; }
    h[6] = header + 0x2000; h[7] = 0x1000;   // string section
    memcpy(b.data() + h[6] + 5, "Assembly-CSharp\0mscorlib\0", 25);
    return b;
}
static std::string run(void (*fn)(FILE *)) {
    char *buf = nullptr; size_t len = 0; FILE *f = open_memstream(&buf, &len); fn(f); fclose(f);
    std::string s(buf, len); free(buf); return s;
}
int main() {
    // safe_read stops at an unmapped page instead of crashing
    long pg = sysconf(_SC_PAGESIZE);
    char *two = (char *) mmap(nullptr, 2 * pg, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    memset(two, 'x', pg);
    munmap(two + pg, pg);
    std::vector<char> out(2 * pg);
    check(md::safe_read((uintptr_t) two, out.data(), 2 * pg) == (size_t) pg, "safe_read stops at the hole");
    check(md::safe_read(0x10, out.data(), 16) == 0, "safe_read of address 0x10 returns 0");
    auto mm = md::maps();
    check(md::readable(mm, (uintptr_t) two, pg) && !md::readable(mm, (uintptr_t) two + pg, 8), "readable() matches the maps");

    // metadata: pointer path, with the magic wiped
    Dl_info info; dladdr((void *) &main, &info);
    li::LibInfo self = li::find((uintptr_t) info.dli_fbase, "");
    auto meta = fake_metadata(0);   // magic wiped
    g_meta_ptr = (uintptr_t) meta.data();
    md::Metadata m = md::find_metadata(self, md::maps());
    check(m.found && m.addr == (uintptr_t) meta.data() && m.how == "pointer in il2cpp data", "metadata found through a pointer");
    check(m.size == 0x100 + 31 * 0x1000 && m.version == 31 && m.sanity == 0, "metadata size / version / wiped magic");
    check(md::save_metadata(m, "/tmp/ofx_meta.dat"), "metadata saved");
    FILE *f = fopen("/tmp/ofx_meta.dat", "rb"); uint32_t magic = 0; check(fread(&magic, 4, 1, f) == 1, "read back"); fseek(f, 0, SEEK_END);
    long sz = ftell(f); fclose(f); unlink("/tmp/ofx_meta.dat");
    check(magic == md::kSanity && sz == (long) m.size, "saved file has the magic restored and the full size");
    // metadata: magic path (no pointer to it)
    g_meta_ptr = 0;
    auto meta2 = fake_metadata(md::kSanity);
    meta.assign(meta.size(), 0);
    md::Metadata m2 = md::find_metadata(self, md::maps());
    check(m2.found && m2.addr == (uintptr_t) meta2.data() && m2.how == "magic scan", "metadata found by magic scan");
    // not metadata: no "mscorlib" in the string section
    auto bad = fake_metadata(md::kSanity);
    memset(bad.data() + 0x2100, 0, 0x1000);
    md::Metadata m3;
    check(!md::check_metadata((uintptr_t) bad.data(), m3), "buffer without names is refused");

    // library image of libc: ELF header fixed, bytes at a code address equal memory
    void *h = dlopen("libc.so.6", RTLD_NOW); void *sym = dlsym(h, "printf"); Dl_info ci; dladdr(sym, &ci);
    li::LibInfo libc = li::find((uintptr_t) ci.dli_fbase, "");
    uint64_t n = 0;
    check(md::save_lib_image(libc, "/tmp/ofx_lib.so", n) && n > 0, "library image written");
    std::vector<uint8_t> img(n);
    f = fopen("/tmp/ofx_lib.so", "rb"); size_t rd = fread(img.data(), 1, n, f); fclose(f); unlink("/tmp/ofx_lib.so");
    auto *eh = reinterpret_cast<Elf64_Ehdr *>(img.data());
    auto *ph = reinterpret_cast<Elf64_Phdr *>(img.data() + eh->e_phoff);
    bool phok = eh->e_shnum == 0 && memcmp(img.data(), ELFMAG, 4) == 0;
    for (int i = 0; i < eh->e_phnum; i++) if (ph[i].p_type == PT_LOAD && (ph[i].p_offset != ph[i].p_vaddr || ph[i].p_filesz != ph[i].p_memsz)) phok = false;
    check(rd == n && phok, "image: no section headers, PT_LOAD offset == vaddr");
    uint64_t rva = (uintptr_t) sym - libc.bias;
    check(memcmp(img.data() + rva, sym, 64) == 0, "image bytes at printf equal memory");

    // utf8
    const uint16_t u[] = {'A', 0x00e9, 0x0915, 0xd83d, 0xde00};
    check(md::utf8(u, 5) == "A\xc3\xa9\xe0\xa4\x95\xf0\x9f\x98\x80", "UTF-16 to UTF-8 incl. surrogate pair");

    // struct header
    std::string hs = run([](FILE *f) {
        dw::HStruct s; s.cname = "COW_Player"; s.comment = "COW.Player (class)"; s.size = 0x40;
        s.fields = {{"float", "hp", "Single", 0x20, 4, 0}, {"void*", "klass", "", 0, 8, 0}, {"uint8_t", "pos", "Vector3", 0x28, 12, 12},
                    {"int32_t", "u", "Int32", 0x22, 4, 0}};
        dw::write_struct(f, s);
    });
    check(hs.find("uint8_t _pad_8[0x18];") != std::string::npos, "header: padding between fields");
    check(hs.find("// overlaps: int32_t u;") != std::string::npos, "header: overlapping field as comment");
    check(hs.find("uint8_t pos[0xc]; // 0x28") != std::string::npos && hs.find("uint8_t _pad_34[0xc];") != std::string::npos, "header: value type array + tail padding");
    check(dw::c_ident("COW.GamePlay.Player`1<T>") == "COW_GamePlay_Player_1_T_", "c_ident");

    // script sections
    std::string js = run([](FILE *f) {
        dw::ScriptWriter w(f, "Arm64");
        dw::Class c; c.name = "A"; dw::Method m; m.rva = 0x10; m.va = 0x10; m.ret = "Void"; m.name = "F"; w.method(c, m);
        w.begin_typeinfo(); w.typeinfo(0x100, "A");
        w.section("ScriptString"); w.string(0x200, "hi \"x\""); w.string(0x208, "b");
        w.section("ScriptMetadataMethod"); w.metadata_method(0x300, "A::F", 0x10);
        w.end("\"Generator\": \"t\"");
    });
    check(js.find("\"ScriptString\": [\n    {\n      \"Address\": 512,\n      \"Value\": \"hi \\\"x\\\"\"\n    },") != std::string::npos, "script: ScriptString entries");
    check(js.find("\"MethodAddress\": 16") != std::string::npos && js.find("\"TotalStrings\": 2") != std::string::npos, "script: MethodInfo section + totals");
    FILE *jf = fopen("/tmp/ofx_sections.json", "w"); fputs(js.c_str(), jf); fclose(jf);
    printf("%s\n", fails ? "FAILED" : "all ok");
    return fails != 0;
}
