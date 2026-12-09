#include "fsutil.h"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/xattr.h>
#include <unistd.h>

namespace fsu {

static const char *kSelinux = "security.selinux";

bool exists(const std::string &p) {
    struct stat st{};
    return lstat(p.c_str(), &st) == 0;
}

bool is_dir(const std::string &p) {
    struct stat st{};
    return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

void own_like(const std::string &p, const std::string &ref) {
    struct stat st{};
    if (stat(ref.c_str(), &st) == 0) {
        if (lchown(p.c_str(), st.st_uid, st.st_gid) != 0) { /* not owner-capable here: keep going */ }
    }
    char ctx[512];
    ssize_t n = lgetxattr(ref.c_str(), kSelinux, ctx, sizeof ctx - 1);
    if (n > 0) {
        if (lsetxattr(p.c_str(), kSelinux, ctx, (size_t) n, 0) != 0) { /* FUSE or no SELinux: label not needed */ }
    }
}

bool mkdirs(const std::string &p, int mode, bool like_parent) {
    if (p.empty()) return false;
    if (is_dir(p)) return true;
    size_t cut = p.find_last_of('/');
    std::string parent = cut == 0 ? "/" : (cut == std::string::npos ? "." : p.substr(0, cut));
    if (!mkdirs(parent, mode, like_parent)) return false;
    if (mkdir(p.c_str(), (mode_t) mode) != 0 && errno != EEXIST) return false;
    chmod(p.c_str(), (mode_t) mode);
    if (like_parent) own_like(p, parent);
    return is_dir(p);
}

std::vector<std::string> list(const std::string &dir) {
    std::vector<std::string> out;
    DIR *d = opendir(dir.c_str());
    if (!d) return out;
    while (dirent *e = readdir(d)) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        out.emplace_back(e->d_name);
    }
    closedir(d);
    return out;
}

bool copy_file(const std::string &from, const std::string &to, int mode) {
    int in = open(from.c_str(), O_RDONLY | O_CLOEXEC);
    if (in < 0) return false;
    std::string part = to + ".part";
    int out = open(part.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, mode);
    if (out < 0) {
        close(in);
        return false;
    }
    std::vector<char> storage(1 << 20);
    char *buf = storage.data();
    const size_t buf_size = storage.size();
    bool ok = true;
    for (;;) {
        ssize_t r = read(in, buf, buf_size);
        if (r < 0 && errno == EINTR) continue;
        if (r < 0) {
            ok = false;
            break;
        }
        if (r == 0) break;
        char *b = buf;
        while (r > 0) {
            ssize_t w = write(out, b, (size_t) r);
            if (w < 0 && errno == EINTR) continue;
            if (w <= 0) {
                ok = false;
                break;
            }
            b += w;
            r -= w;
        }
        if (!ok) break;
    }
    if (fsync(out) != 0) { /* FUSE may not support fsync; the close below still flushes */ }
    if (close(out) != 0) ok = false;
    close(in);
    if (ok && rename(part.c_str(), to.c_str()) != 0) ok = false;
    if (!ok) unlink(part.c_str());
    return ok;
}

bool remove_tree(const std::string &p) {
    struct stat st{};
    if (lstat(p.c_str(), &st) != 0) return errno == ENOENT;
    if (S_ISDIR(st.st_mode)) {
        for (const auto &n : list(p)) remove_tree(p + "/" + n);
        return rmdir(p.c_str()) == 0;
    }
    return unlink(p.c_str()) == 0;
}

bool write_text(const std::string &p, const std::string &text, int mode) {
    std::string part = p + ".part";
    int fd = open(part.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, mode);
    if (fd < 0) return false;
    bool ok = write(fd, text.data(), text.size()) == (ssize_t) text.size();
    ok = close(fd) == 0 && ok;
    if (ok && rename(part.c_str(), p.c_str()) != 0) ok = false;
    if (!ok) unlink(part.c_str());
    return ok;
}

bool read_text(const std::string &p, std::string &out, size_t max) {
    FILE *f = fopen(p.c_str(), "re");
    if (!f) return false;
    out.clear();
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0 && out.size() < max) out.append(buf, n);
    fclose(f);
    return true;
}

void append_log(const std::string &p, const std::string &line, size_t max_bytes) {
    struct stat st{};
    if (stat(p.c_str(), &st) == 0 && (size_t) st.st_size > max_bytes) {
        std::string old;
        if (read_text(p, old, max_bytes * 2)) write_text(p, old.substr(old.size() / 2), 0644);
    }
    FILE *f = fopen(p.c_str(), "ae");
    if (!f) return;
    fprintf(f, "%s %s\n", timestamp().c_str(), line.c_str());
    fclose(f);
}

std::string timestamp() {
    time_t t = time(nullptr);
    struct tm tmv{};
    localtime_r(&t, &tmv);
    char b[32];
    strftime(b, sizeof b, "%Y%m%d_%H%M%S", &tmv);
    return b;
}

}  // namespace fsu
