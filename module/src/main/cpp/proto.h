// Length-prefixed messages over the companion socket.
#ifndef ZYGISK_IL2CPPDUMPER_PROTO_H
#define ZYGISK_IL2CPPDUMPER_PROTO_H

#include <cerrno>
#include <cstdint>
#include <string>
#include <unistd.h>

namespace proto {

inline bool write_all(int fd, const void *p, size_t n) {
    auto *b = static_cast<const char *>(p);
    while (n > 0) {
        ssize_t w = write(fd, b, n);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) return false;
        b += w;
        n -= (size_t) w;
    }
    return true;
}

inline bool read_all(int fd, void *p, size_t n) {
    auto *b = static_cast<char *>(p);
    while (n > 0) {
        ssize_t r = read(fd, b, n);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return false;
        b += r;
        n -= (size_t) r;
    }
    return true;
}

inline bool send_u32(int fd, uint32_t v) { return write_all(fd, &v, sizeof v); }

inline bool recv_u32(int fd, uint32_t &v) { return read_all(fd, &v, sizeof v); }

inline bool send_str(int fd, const std::string &s) {
    return send_u32(fd, (uint32_t) s.size()) && write_all(fd, s.data(), s.size());
}

inline bool recv_str(int fd, std::string &s, uint32_t max = 1 << 20) {
    uint32_t n;
    if (!recv_u32(fd, n) || n > max) return false;
    s.resize(n);
    return n == 0 || read_all(fd, &s[0], n);
}

}  // namespace proto

#endif
