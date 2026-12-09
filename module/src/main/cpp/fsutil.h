// Small file helpers used by the companion (root) and the dumper (game uid).
#ifndef ZYGISK_IL2CPPDUMPER_FSUTIL_H
#define ZYGISK_IL2CPPDUMPER_FSUTIL_H

#include <string>
#include <vector>

namespace fsu {

bool exists(const std::string &p);
bool is_dir(const std::string &p);
// mkdir -p. With like_parent, every directory created takes owner, group and SELinux label of its parent
// (root creating folders inside an app's data dir or inside /data/media must not leave root-owned folders).
bool mkdirs(const std::string &p, int mode, bool like_parent);
// Copy owner/group and the SELinux label of ref onto p (errors ignored: not every filesystem supports both).
void own_like(const std::string &p, const std::string &ref);
std::vector<std::string> list(const std::string &dir);       // names, without "." and ".."
bool copy_file(const std::string &from, const std::string &to, int mode);
bool remove_tree(const std::string &p);
bool write_text(const std::string &p, const std::string &text, int mode);
bool read_text(const std::string &p, std::string &out, size_t max = 1 << 20);
void append_log(const std::string &p, const std::string &line, size_t max_bytes);
std::string timestamp();                                       // 20261209_181530 (local time)

}  // namespace fsu

#endif
