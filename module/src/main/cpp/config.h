// Settings shared by the menu (WebUI / action.sh), the root companion and the game-side dumper.
// Stored as plain "key=value" lines in /data/adb/il2cppdumper/config.conf so a shell script can edit it.
#ifndef ZYGISK_IL2CPPDUMPER_CONFIG_H
#define ZYGISK_IL2CPPDUMPER_CONFIG_H

#include <string>
#include <vector>

namespace cfg {

constexpr const char *kRoot = "/data/adb/il2cppdumper";
constexpr const char *kConfigFile = "/data/adb/il2cppdumper/config.conf";

struct Config {
    std::vector<std::string> packages;   // games to dump ("package=" may repeat)
    bool auto_dump = true;               // dump once every time the game starts
    int delay = 20;                      // seconds after the il2cpp VM is ready before the automatic dump
    bool script = true;                  // write script.json
    bool typeinfo = true;                // scan TypeInfo slots into script.json
    bool strings = true;                 // string literal + MethodInfo slots into script.json
    bool header = true;                  // il2cpp_structs.h (struct layouts)
    bool metadata = true;                // decrypted global-metadata.dat from memory
    bool lib_image = true;               // libil2cpp image from memory
    bool unity_version = true;           // read Application.unityVersion
    int wait_lib = 60;                   // seconds to wait for the il2cpp library to load
    std::string lib = "libil2cpp.so";
    std::string out_dir = "/storage/emulated/0/Download/dumps-zygisk";
};

// Unknown keys and malformed lines are ignored; values out of range are clamped.
void parse(const std::string &text, Config &c);
std::string serialize(const Config &c);
bool has_package(const Config &c, const std::string &pkg);
bool load(const char *path, Config &c);   // false when the file is missing (c keeps its defaults)

}  // namespace cfg

#endif
