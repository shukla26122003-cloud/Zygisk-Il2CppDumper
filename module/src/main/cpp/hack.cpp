// Game-side thread: waits for il2cpp, dumps once (if auto dump is on), then dumps again whenever the menu asks.
// Output goes to <app data>/files/il2cppdumper/out/<time>/ ; the root companion moves finished folders (those with
// a DONE file) to Download/dumps-zygisk. The game process itself never needs storage permission.

#include "hack.h"

#include <array>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <jni.h>
#include <linux/unistd.h>
#include <sys/mman.h>
#include <sys/system_properties.h>
#include <thread>
#include <unistd.h>

#include "config.h"
#include "fsutil.h"
#include "il2cpp_dump.h"
#include "log.h"
#include "xdl.h"

static void run_dump(const std::string &work, const cfg::Config &c) {
    std::string ts = fsu::timestamp();
    std::string tmp = work + "/out/." + ts, fin = work + "/out/" + ts;
    if (!fsu::mkdirs(tmp, 0700, false)) {
        LOGE("cannot create %s", tmp.c_str());
        return;
    }
    DumpOptions opt;
    opt.script = c.script;
    opt.typeinfo = c.typeinfo;
    opt.strings = c.strings;
    opt.header = c.header;
    opt.metadata = c.metadata;
    opt.lib_image = c.lib_image;
    opt.unity_version = c.unity_version;
    std::string info;
    bool ok = il2cpp_dump(tmp, opt, info);
    info = std::string("result         ") + (ok ? "ok" : "FAILED (see logcat tag Il2CppDumper)") + "\ntime           " + ts + "\n" + info;
    fsu::write_text(tmp + "/info.txt", info, 0600);
    if (rename(tmp.c_str(), fin.c_str()) != 0) {
        LOGE("cannot rename %s", tmp.c_str());
        return;
    }
    fsu::write_text(fin + "/DONE", ok ? "ok\n" : "failed\n", 0600);   // written last: the companion copies only now
}

static void hack_start(const std::string &data_dir, const std::string &config_text) {
    cfg::Config c;
    cfg::parse(config_text, c);
    void *handle = nullptr;
    for (int i = 0; i < c.wait_lib && !handle; i++) {
        handle = xdl_open(c.lib.c_str(), XDL_DEFAULT);
        if (!handle) sleep(1);
    }
    if (!handle) {
        LOGE("%s not loaded after %d s in thread %d", c.lib.c_str(), c.wait_lib, gettid());
        return;
    }
    if (!il2cpp_api_init(handle)) return;
    std::string work = data_dir + "/files/il2cppdumper";
    if (!fsu::mkdirs(work + "/out", 0700, false)) {
        LOGE("cannot create %s", work.c_str());
        return;
    }
    std::string trigger = work + "/trigger";
    unlink(trigger.c_str());   // a request left from an earlier run is not a request for this one
    if (c.auto_dump) {
        LOGI("automatic dump in %d s", c.delay);
        sleep((unsigned) c.delay);
        run_dump(work, c);
    }
    for (;;) {   // "Dump now" from the menu: the companion drops a trigger file into our folder
        if (fsu::exists(trigger)) {
            unlink(trigger.c_str());
            LOGI("dump requested from the menu");
            run_dump(work, c);
        }
        sleep(1);
    }
}

static std::string GetLibDir(JavaVM *vms) {
    JNIEnv *env = nullptr;
    vms->AttachCurrentThread(&env, nullptr);
    jclass activity_thread_clz = env->FindClass("android/app/ActivityThread");
    if (!activity_thread_clz) return {};
    jmethodID current = env->GetStaticMethodID(activity_thread_clz, "currentApplication", "()Landroid/app/Application;");
    if (!current) return {};
    jobject application = env->CallStaticObjectMethod(activity_thread_clz, current);
    if (!application) return {};
    jclass application_clazz = env->GetObjectClass(application);
    jmethodID get_info = env->GetMethodID(application_clazz, "getApplicationInfo", "()Landroid/content/pm/ApplicationInfo;");
    if (!get_info) return {};
    jobject info = env->CallObjectMethod(application, get_info);
    jfieldID dir_id = env->GetFieldID(env->GetObjectClass(info), "nativeLibraryDir", "Ljava/lang/String;");
    if (!dir_id) return {};
    auto js = (jstring) env->GetObjectField(info, dir_id);
    auto path = env->GetStringUTFChars(js, nullptr);
    std::string lib_dir(path);
    env->ReleaseStringUTFChars(js, path);
    LOGI("lib dir %s", lib_dir.c_str());
    return lib_dir;
}

static std::string GetNativeBridgeLibrary() {
    auto value = std::array<char, PROP_VALUE_MAX>();
    __system_property_get("ro.dalvik.vm.native.bridge", value.data());
    return {value.data()};
}

struct NativeBridgeCallbacks {
    uint32_t version;
    void *initialize;
    void *(*loadLibrary)(const char *libpath, int flag);
    void *(*getTrampoline)(void *handle, const char *name, const char *shorty, uint32_t len);
    void *isSupported;
    void *getAppEnv;
    void *isCompatibleWith;
    void *getSignalHandler;
    void *unloadLibrary;
    void *getError;
    void *isPathSupported;
    void *initAnonymousNamespace;
    void *createNamespace;
    void *linkNamespaces;
    void *(*loadLibraryExt)(const char *libpath, int flag, void *ns);
};

// x86 emulators running an ARM game: load our ARM build through houdini and start it there.
// The ARM side receives "<data dir>\n<config text>" through JNI_OnLoad's reserved pointer.
static bool NativeBridgeLoad(Session *s, int api_level, void *data, size_t length) {
    sleep(5);   // let the native bridge initialise
    auto libart = dlopen("libart.so", RTLD_NOW);
    auto JNI_GetCreatedJavaVMs = (jint (*)(JavaVM **, jsize, jsize *)) dlsym(libart, "JNI_GetCreatedJavaVMs");
    JavaVM *vms_buf[1];
    jsize num_vms;
    if (!JNI_GetCreatedJavaVMs || JNI_GetCreatedJavaVMs(vms_buf, 1, &num_vms) != JNI_OK || num_vms <= 0) {
        LOGE("GetCreatedJavaVMs error");
        return false;
    }
    JavaVM *vms = vms_buf[0];
    auto lib_dir = GetLibDir(vms);
    if (lib_dir.empty()) return false;
    if (lib_dir.find("/lib/x86") != std::string::npos) {
        LOGI("no need NativeBridge");
        munmap(data, length);
        return false;
    }
    auto nb = dlopen("libhoudini.so", RTLD_NOW);
    if (!nb) nb = dlopen(GetNativeBridgeLibrary().data(), RTLD_NOW);
    if (!nb) return false;
    auto callbacks = (NativeBridgeCallbacks *) dlsym(nb, "NativeBridgeItf");
    if (!callbacks) return false;
    int fd = (int) syscall(__NR_memfd_create, "anon", MFD_CLOEXEC);
    ftruncate(fd, (off_t) length);
    void *mem = mmap(nullptr, length, PROT_WRITE, MAP_SHARED, fd, 0);
    memcpy(mem, data, length);
    munmap(mem, length);
    munmap(data, length);
    char path[PATH_MAX];
    snprintf(path, PATH_MAX, "/proc/self/fd/%d", fd);
    void *arm_handle = api_level >= 26 ? callbacks->loadLibraryExt(path, RTLD_NOW, (void *) 3)
                                       : callbacks->loadLibrary(path, RTLD_NOW);
    if (!arm_handle) {
        close(fd);
        return false;
    }
    auto init = (void (*)(JavaVM *, void *)) callbacks->getTrampoline(arm_handle, "JNI_OnLoad", nullptr, 0);
    auto *arg = new std::string(s->data_dir + "\n" + s->config);   // lives for the process lifetime
    init(vms, (void *) arg->c_str());
    return true;
}

void hack_prepare(Session *s, void *arm_lib, size_t arm_lib_len) {
    LOGI("hack thread: %d", gettid());
#if defined(__i386__) || defined(__x86_64__)
    if (NativeBridgeLoad(s, android_get_device_api_level(), arm_lib, arm_lib_len)) return;
#else
    (void) arm_lib;
    (void) arm_lib_len;
#endif
    hack_start(s->data_dir, s->config);
}

#if defined(__arm__) || defined(__aarch64__)

JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM *, void *reserved) {
    // Only called through the native bridge on x86 hosts; reserved = "<data dir>\n<config text>".
    if (!reserved) return JNI_VERSION_1_6;
    std::string arg((const char *) reserved);
    size_t nl = arg.find('\n');
    std::string dir = arg.substr(0, nl), conf = nl == std::string::npos ? "" : arg.substr(nl + 1);
    std::thread(hack_start, dir, conf).detach();
    return JNI_VERSION_1_6;
}

#endif
