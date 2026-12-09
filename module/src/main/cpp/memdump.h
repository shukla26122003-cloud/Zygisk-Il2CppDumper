// Reading the game's own memory safely (an unmapped or truncated page gives an error, never a crash) and saving
// what tools on a PC need: the decrypted global-metadata.dat and an image of the loaded il2cpp library.
#ifndef ZYGISK_IL2CPPDUMPER_MEMDUMP_H
#define ZYGISK_IL2CPPDUMPER_MEMDUMP_H

#include <cstdint>
#include <string>
#include <vector>

#include "libinfo.h"

namespace md {

// Bytes copied from this process's address addr (stops at the first unreadable page).
size_t safe_read(uintptr_t addr, void *out, size_t len);

struct Mapping {
    uintptr_t start, end;
    std::string perms, path;
};
std::vector<Mapping> maps();
bool readable(const std::vector<Mapping> &m, uintptr_t addr, size_t len);   // m sorted by start

// ---- global-metadata.dat
struct Metadata {
    bool found = false;
    uintptr_t addr = 0;
    uint64_t size = 0;
    uint32_t sanity = 0, version = 0;
    std::string how;        // "pointer in il2cpp data" / "magic scan"
};
constexpr uint32_t kSanity = 0xFAB11BAF;
// Checks that addr holds a metadata header: plausible (offset,size) table and "mscorlib" in the string section
// (works when the magic number was wiped). Fills size/sanity/version.
bool check_metadata(uintptr_t addr, Metadata &out);
Metadata find_metadata(const li::LibInfo &lib, const std::vector<Mapping> &mm);
bool save_metadata(const Metadata &m, const std::string &path);

// ---- library image: memory from load address 0 up to the end of the last segment, ELF headers fixed so that
// file offsets equal addresses (load in IDA / Il2CppDumper with the base address written in the file name).
bool save_lib_image(const li::LibInfo &lib, const std::string &path, uint64_t &size_out);

// UTF-16 -> UTF-8
std::string utf8(const uint16_t *s, size_t n);

}  // namespace md

#endif
