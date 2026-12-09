#include "config.h"
#include "fsutil.h"
#include "proto.h"
#include <cstdio>
#include <cstdlib>
#include <signal.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
void companion_handler(int fd);
static int fails = 0;
#define CHECK(c, m) do { if (!(c)) { fails++; printf("FAIL %s\n", m); } else printf("ok   %s\n", m); } while (0)
static bool wait_for(const std::string &p, int secs) { for (int i = 0; i < secs * 10; i++) { if (fsu::exists(p)) return true; usleep(100000); } return false; }
static int ask(const std::string &pkg, const std::string &dir, uint32_t pid, std::string &conf) {
    int sv[2]; socketpair(AF_UNIX, SOCK_STREAM, 0, sv);
    proto::send_str(sv[0], pkg); proto::send_str(sv[0], dir); proto::send_u32(sv[0], pid);
    companion_handler(sv[1]); close(sv[1]);
    uint32_t en = 9; proto::recv_u32(sv[0], en); proto::recv_str(sv[0], conf); close(sv[0]);
    return (int) en;
}
int main() {
    const std::string root = "/data/adb/il2cppdumper", app = "/tmp/ofx_dumper_app", dl = "/tmp/ofx_dumper_dl/dumps-zygisk";
    fsu::remove_tree(root); fsu::remove_tree(app); fsu::remove_tree("/tmp/ofx_dumper_dl");
    fsu::mkdirs(root + "/trigger", 0755, false);
    fsu::write_text(cfg::kConfigFile, "package=com.test.game\nout_dir=" + dl + "\n", 0644);
    pid_t game = fork();
    if (game == 0) { execl("/bin/bash", "bash", "-c", "exec -a com.test.game sleep 60", (char *) nullptr); _exit(1); }
    usleep(300000);
    std::string conf;
    CHECK(ask("com.other.app", app, game, conf) == 0, "non-target package answered 0");
    CHECK(ask("com.test.game", app, game, conf) == 1, "target package answered 1");
    CHECK(conf.find("out_dir=" + dl) != std::string::npos, "config sent to the game");
    std::string work = app + "/files/il2cppdumper";
    fsu::mkdirs(work + "/out", 0700, false);
    // a finished dump appears in the game's folder
    std::string d = work + "/out/20261209_120000";
    fsu::mkdirs(d, 0700, false);
    fsu::write_text(d + "/dump.cs", "// Image 0: a.dll\n", 0600);
    fsu::write_text(d + "/script.json", "{}\n", 0600);
    fsu::write_text(d + "/info.txt", "result ok\n", 0600);
    // one still being written must not be copied
    fsu::mkdirs(work + "/out/.20261209_120500", 0700, false);
    fsu::write_text(d + "/DONE", "ok\n", 0600);
    std::string dest = dl + "/com.test.game/unknown_20261209_120000";
    CHECK(wait_for(dest + "/dump.cs", 5) && wait_for(dest + "/info.txt", 2), "finished dump copied to Download/dumps-zygisk/<pkg>/");
    usleep(500000);
    CHECK(!fsu::exists(dest + "/DONE"), "DONE marker not copied");
    CHECK(!fsu::exists(d), "source folder removed after copy");
    CHECK(fsu::exists(work + "/out/.20261209_120500"), "folder still being written left alone");
    std::string st; fsu::read_text(root + "/status/com.test.game", st);
    CHECK(st.find("result=ok") != std::string::npos && st.find("state=saved") != std::string::npos && st.find(dest) != std::string::npos, "status says saved + path");
    // Dump now from the menu
    fsu::write_text(root + "/trigger/com.test.game", "1\n", 0644);
    CHECK(wait_for(work + "/trigger", 5), "menu trigger passed into the game folder");
    CHECK(!fsu::exists(root + "/trigger/com.test.game"), "menu trigger consumed");
    // game closes
    kill(game, SIGKILL); waitpid(game, nullptr, 0);
    sleep(2);
    std::string log; fsu::read_text(root + "/log.txt", log);
    CHECK(log.find("com.test.game: game closed") != std::string::npos, "watcher ends when the game process is gone");
    printf("%s\n", fails ? "FAILED" : "all ok");
    return fails != 0;
}
