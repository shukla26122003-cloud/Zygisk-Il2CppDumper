// Zygisk entry. For every app start, asks the root companion whether this package is a target; non-targets
// unload the module at once. Targets get a dumper thread after specialization.

#include <cstring>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

#include "hack.h"
#include "log.h"
#include "proto.h"
#include "zygisk.hpp"

using zygisk::Api;
using zygisk::AppSpecializeArgs;
using zygisk::ServerSpecializeArgs;

void companion_handler(int fd);   // companion.cpp

class MyModule : public zygisk::ModuleBase {
public:
    void onLoad(Api *a, JNIEnv *e) override {
        this->api = a;
        this->env = e;
    }

    void preAppSpecialize(AppSpecializeArgs *args) override {
        std::string pkg, dir;
        if (args->nice_name) {
            auto s = env->GetStringUTFChars(args->nice_name, nullptr);
            pkg = s;
            env->ReleaseStringUTFChars(args->nice_name, s);
        }
        if (args->app_data_dir) {
            auto s = env->GetStringUTFChars(args->app_data_dir, nullptr);
            dir = s;
            env->ReleaseStringUTFChars(args->app_data_dir, s);
        }
        std::string config;
        bool enabled = false;
        int fd = pkg.empty() || dir.empty() ? -1 : api->connectCompanion();
        if (fd >= 0) {
            uint32_t en = 0;
            if (proto::send_str(fd, pkg) && proto::send_str(fd, dir) && proto::send_u32(fd, (uint32_t) getpid())
                && proto::recv_u32(fd, en) && proto::recv_str(fd, config)) {
                enabled = en == 1;
            }
            close(fd);
        }
        if (!enabled) {
            api->setOption(zygisk::Option::DLCLOSE_MODULE_LIBRARY);
            return;
        }
        LOGI("target: %s", pkg.c_str());
        session = new Session{dir, config};
#if defined(__i386__) || defined(__x86_64__)
#if defined(__i386__)
        auto path = "zygisk/armeabi-v7a.so";
#else
        auto path = "zygisk/arm64-v8a.so";
#endif
        int dirfd = api->getModuleDir();
        int afd = openat(dirfd, path, O_RDONLY);
        if (afd != -1) {
            struct stat sb{};
            fstat(afd, &sb);
            arm_len = (size_t) sb.st_size;
            arm_lib = mmap(nullptr, arm_len, PROT_READ, MAP_PRIVATE, afd, 0);
            close(afd);
        } else {
            LOGW("Unable to open arm file");
        }
#endif
    }

    void postAppSpecialize(const AppSpecializeArgs *) override {
        if (session) std::thread(hack_prepare, session, arm_lib, arm_len).detach();
    }

private:
    Api *api = nullptr;
    JNIEnv *env = nullptr;
    Session *session = nullptr;
    void *arm_lib = nullptr;
    size_t arm_len = 0;
};

REGISTER_ZYGISK_MODULE(MyModule)
REGISTER_ZYGISK_COMPANION(companion_handler)
