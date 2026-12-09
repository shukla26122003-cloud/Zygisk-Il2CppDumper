#ifndef ZYGISK_IL2CPPDUMPER_IL2CPP_DUMP_H
#define ZYGISK_IL2CPPDUMPER_IL2CPP_DUMP_H

#include <string>

struct DumpOptions {
    bool script = true;     // write script.json
    bool typeinfo = true;   // scan TypeInfo slots into script.json
};

// Resolves the il2cpp_* exports and waits until the VM is up. False when the library has no usable exports.
bool il2cpp_api_init(void *handle);

// Writes dump.cs (+ script.json) into dir. info gets a human-readable summary (also written as info.txt).
bool il2cpp_dump(const std::string &dir, const DumpOptions &opt, std::string &info);

#endif
