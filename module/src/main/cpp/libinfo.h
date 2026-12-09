// What the dumper needs to know about the loaded il2cpp library: segments (for file offsets and the TypeInfo
// scan), its GNU build-id (to tell builds apart) and which of its pages are readable right now.
#ifndef ZYGISK_IL2CPPDUMPER_LIBINFO_H
#define ZYGISK_IL2CPPDUMPER_LIBINFO_H

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace li {

struct Segment {
    uint64_t vaddr, memsz, offset, filesz;
    uint32_t flags;   // PF_R / PF_W / PF_X
};

struct LibInfo {
    bool found = false;
    uintptr_t bias = 0;            // dlpi_addr: runtime address = bias + vaddr
    std::string path;
    std::vector<Segment> segments; // PT_LOAD only
    std::string build_id;          // hex, empty when the library has no NT_GNU_BUILD_ID note
};

// Finds the loaded library whose bias equals base (or, when base is 0, whose path ends with name).
LibInfo find(uintptr_t base, const std::string &name);

// File offset of an RVA inside an executable PT_LOAD segment, or UINT64_MAX.
uint64_t file_offset(const LibInfo &lib, uint64_t rva);

struct Range {
    uintptr_t start, end;
};

// Readable [start,end) pieces of the writable PT_LOAD segments (includes .bss), cut to what /proc/self/maps
// says is readable so the scan never touches an unmapped page.
std::vector<Range> writable_ranges(const LibInfo &lib);
std::vector<Range> readable_maps();   // all readable mappings of this process
std::vector<Range> intersect(const std::vector<Range> &a, const std::vector<Range> &b);

struct ScanResult {
    std::vector<std::pair<uint64_t, uint32_t>> hits;   // (slot RVA, class index), in address order
    uint64_t words = 0;                                  // 8-byte words looked at
};

// Every aligned pointer-sized word in ranges whose value is a key of classes. bias turns addresses into RVAs.
ScanResult scan(const std::vector<Range> &ranges, uintptr_t bias,
                const std::unordered_map<uintptr_t, uint32_t> &classes);

// Metadata-usage slots sit together in one region of the library's data. Pointers to classes elsewhere (the
// il2cpp_defaults table, other runtime caches) are not TypeInfo slots. Hits are split where neighbours are more
// than gap bytes apart and only the group with the most hits is kept. hits must be in address order.
// Returns how many hits were dropped.
size_t keep_main_region(std::vector<std::pair<uint64_t, uint32_t>> &hits, uint64_t gap = 0x10000);

}  // namespace li

#endif
