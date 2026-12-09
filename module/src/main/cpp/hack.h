#ifndef ZYGISK_IL2CPPDUMPER_HACK_H
#define ZYGISK_IL2CPPDUMPER_HACK_H

#include <cstddef>
#include <string>

// Everything the game-side thread needs, handed over from preAppSpecialize.
struct Session {
    std::string data_dir;   // /data/user/0/<package>
    std::string config;     // cfg::serialize() text from the companion
};

// Starts the dumper thread work (on x86 emulators first tries to load the ARM build through the native bridge).
void hack_prepare(Session *s, void *arm_lib, size_t arm_lib_len);

#endif
