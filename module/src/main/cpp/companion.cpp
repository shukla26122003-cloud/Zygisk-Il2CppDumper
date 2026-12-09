// Root companion. Runs once per device boot (spawned by Zygisk) and answers every app start:
//   in : package name, app data dir, pid
//   out: 1/0 (is it a target?) and the config text
// For a target it keeps a watcher thread while that game process lives: finished dumps are moved from the game's
// private folder to Download/dumps-zygisk/<package>/<version>_<time>/, and "Dump now" requests from the menu
// (/data/adb/il2cppdumper/trigger/<package>) are passed into the game's folder.

#include <cstdio>
#include <cstring>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

#include "config.h"
#include "fsutil.h"
#include "proto.h"

namespace {

const std::string kRoot = cfg::kRoot;
const std::string kLog = kRoot + "/log.txt";
const std::string kTools = "/data/adb/modules/zygisk_il2cppdumper/tools";   // IDA / Ghidra scripts shipped in the zip

// Puts the IDA / Ghidra scripts next to the dumps (once per delivery; small files).
void copy_tools(const std::string &base) {
    if (!fsu::is_dir(kTools)) return;
    std::string to = base + "/tools";
    if (!fsu::mkdirs(to, 0775, true)) return;
    for (const auto &f : fsu::list(kTools)) {
        if (fsu::copy_file(kTools + "/" + f, to + "/" + f, 0664)) fsu::own_like(to + "/" + f, to);
    }
}

void log(const std::string &line) { fsu::append_log(kLog, line, 256 * 1024); }

bool alive(pid_t pid, const std::string &pkg) {
    std::string cmd;
    if (!fsu::read_text("/proc/" + std::to_string(pid) + "/cmdline", cmd, 4096)) return false;
    return cmd.compare(0, pkg.size(), pkg) == 0 && (cmd.size() == pkg.size() || cmd[pkg.size()] == '\0');
}

// "<versionName>_<versionCode>" from dumpsys, or "unknown". pkg was validated by cfg::parse (no shell characters).
std::string app_version(const std::string &pkg) {
    std::string cmd = "/system/bin/dumpsys package " + pkg + " 2>/dev/null";
    FILE *p = popen(cmd.c_str(), "r");
    if (!p) return "unknown";
    char line[1024];
    std::string name, code;
    while (fgets(line, sizeof line, p)) {
        const char *n = strstr(line, "versionName=");
        if (n && name.empty()) {
            n += 12;
            while (*n && *n != '\n' && *n != ' ') name += *n++;
        }
        const char *c = strstr(line, "versionCode=");
        if (c && code.empty()) {
            c += 12;
            while (*c >= '0' && *c <= '9') code += *c++;
        }
    }
    pclose(p);
    std::string v;
    for (char ch : name) v += ((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '.' || ch == '-') ? ch : '_';
    if (v.empty()) v = "unknown";
    if (!code.empty()) v += "_" + code;
    return v;
}

void set_status(const std::string &pkg, const std::string &text) {
    fsu::mkdirs(kRoot + "/status", 0755, false);
    fsu::write_text(kRoot + "/status/" + pkg, "time=" + fsu::timestamp() + "\n" + text, 0644);
}

// Copies one finished dump folder. Tries the configured folder (FUSE view of shared storage) first; when root
// cannot create files there, writes the same folder through /data/media with the owner and label of Download.
bool deliver(const std::string &src, const std::string &pkg, const std::string &version, const std::string &name,
             const cfg::Config &c, std::string &dest_out) {
    std::vector<std::string> bases{c.out_dir};
    const std::string sd = "/storage/emulated/0/";
    if (c.out_dir.compare(0, sd.size(), sd) == 0) bases.push_back("/data/media/0/" + c.out_dir.substr(sd.size()));
    for (const auto &base : bases) {
        std::string dest = base + "/" + pkg + "/" + version + "_" + name;
        if (!fsu::mkdirs(dest, 0775, true)) continue;
        bool ok = true;
        for (const auto &f : fsu::list(src)) {
            if (f == "DONE") continue;
            std::string to = dest + "/" + f;
            if (!fsu::copy_file(src + "/" + f, to, 0664)) {
                ok = false;
                break;
            }
            fsu::own_like(to, dest);
        }
        if (ok) {
            dest_out = dest;
            copy_tools(base);
            return true;
        }
        fsu::remove_tree(dest);
    }
    return false;
}

void deliver_finished(const std::string &work, const std::string &pkg, const std::string &version, const cfg::Config &c) {
    for (const auto &name : fsu::list(work + "/out")) {
        if (name.empty() || name[0] == '.') continue;           // still being written
        std::string src = work + "/out/" + name;
        std::string done;
        if (!fsu::read_text(src + "/DONE", done)) continue;
        std::string dest, info;
        fsu::read_text(src + "/info.txt", info, 64 * 1024);
        if (deliver(src, pkg, version, name, c, dest)) {
            fsu::remove_tree(src);
            log(pkg + ": saved " + dest);
            std::string result = done.compare(0, 2, "ok") == 0 ? "ok" : "failed";
            set_status(pkg, "state=saved\nresult=" + result + "\nlast=" + dest + "\n" + info);
        } else {
            log(pkg + ": could not copy " + src + " to " + c.out_dir + " (will retry)");
            set_status(pkg, "state=copy_failed\nsource=" + src + "\n" + info);
            sleep(5);
        }
    }
}

void watch(std::string pkg, std::string dir, pid_t pid, cfg::Config c) {
    const std::string work = dir + "/files/il2cppdumper";
    const std::string trig = kRoot + "/trigger/" + pkg;
    const std::string version = app_version(pkg);
    log(pkg + ": started, pid " + std::to_string(pid) + ", version " + version);
    set_status(pkg, "state=running\npid=" + std::to_string(pid) + "\nversion=" + version + "\n");
    unlink(trig.c_str());   // a request made while the game was closed is not acted on later by surprise
    while (alive(pid, pkg)) {
        if (fsu::exists(trig) && fsu::is_dir(work)) {
            std::string t = work + "/trigger";
            if (fsu::write_text(t, "1\n", 0600)) {
                fsu::own_like(t, work);
                log(pkg + ": dump requested");
                set_status(pkg, "state=dump_requested\npid=" + std::to_string(pid) + "\nversion=" + version + "\n");
            }
            unlink(trig.c_str());
        }
        deliver_finished(work, pkg, version, c);
        sleep(1);
    }
    deliver_finished(work, pkg, version, c);   // a dump finished just before the game was closed
    log(pkg + ": game closed");
    std::string st;
    fsu::read_text(kRoot + "/status/" + pkg, st);
    if (st.find("state=running") != std::string::npos || st.find("state=dump_requested") != std::string::npos) {
        set_status(pkg, "state=closed_without_dump\nversion=" + version + "\n");
    }
}

}  // namespace

void companion_handler(int fd) {
    std::string pkg, dir;
    uint32_t pid = 0;
    if (!proto::recv_str(fd, pkg, 512) || !proto::recv_str(fd, dir, 4096) || !proto::recv_u32(fd, pid)) return;
    cfg::Config c;
    cfg::load(cfg::kConfigFile, c);
    bool en = !dir.empty() && dir[0] == '/' && dir.find("..") == std::string::npos && cfg::has_package(c, pkg);
    proto::send_u32(fd, en ? 1 : 0);
    proto::send_str(fd, cfg::serialize(c));
    if (en) std::thread(watch, pkg, dir, (pid_t) pid, c).detach();
}
