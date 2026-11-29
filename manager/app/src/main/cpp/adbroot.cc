#include <string>
#include <cerrno>
#include <cstdarg>
#include <cstring>
#include <dlfcn.h>
#include <cstdlib>
#include <unistd.h>
#include <sys/system_properties.h>

// Skip drop privileges
// https://cs.android.com/android/platform/superproject/+/android-latest-release:packages/modules/adb/daemon/main.cpp;l=123;drc=3b74954ec50836e0c8faeed1877fefb1dc2de006
extern "C"
[[gnu::visibility("default"), gnu::used]]
// NOLINTNEXTLINE(bugprone-reserved-identifier)
int __android_log_is_debuggable() {
    return 1;
}

struct prop_info {};

static struct prop_info g_adb_root_prop;

// Enable adb root by default, without run `adb root` command explicitly or setprop
// https://cs.android.com/android/platform/superproject/+/android-latest-release:packages/modules/adb/daemon/main.cpp;l=84;drc=3b74954ec50836e0c8faeed1877fefb1dc2de006
// https://cs.android.com/android/platform/superproject/+/android-latest-release:system/libbase/properties.cpp;l=159-175;drc=6d19b5c690fa4220c10e42c2326150bbd4d4b7bb
// android::base::GetProperty is from libbase.so, but some adbd are statically-linked to it, 
// so we replace these two underlying functions.

extern "C" [[gnu::visibility("default"), gnu::used]]
const prop_info* __system_property_find(const char* name) {
    static decltype(__system_property_find) *system_property_find_fn = nullptr;
    if (name && strcmp(name, "service.adb.root") == 0) {
        return &g_adb_root_prop;
    }
    auto fn = __atomic_load_n(&system_property_find_fn, __ATOMIC_ACQUIRE);
    if (!fn) {
        fn = (decltype(fn)) dlsym(RTLD_NEXT, "__system_property_find");
        if (fn) {
            __atomic_store_n(&system_property_find_fn, fn, __ATOMIC_RELEASE);
        }
    }
    return fn ? fn(name) : nullptr;
}

extern "C" [[gnu::visibility("default"), gnu::used]]
void __system_property_read_callback(const prop_info* pi,
    void (*callback)(void* cookie, const char* name, const char* value, uint32_t serial),
    void* cookie) {
    static decltype(__system_property_read_callback) *orig_fn = nullptr;
    if (pi == &g_adb_root_prop) {
        if (callback) {
            callback(cookie, "service.adb.root", "1", 0);
        }
        return;
    }
    auto fn = __atomic_load_n(&orig_fn, __ATOMIC_ACQUIRE);
    if (!fn) {
        fn = (decltype(fn)) dlsym(RTLD_NEXT, "__system_property_read_callback");
        if (fn) {
            __atomic_store_n(&orig_fn, fn, __ATOMIC_RELEASE);
        }
    }
    if (fn) {
        fn(pi, callback, cookie);
    }
}

// If the user creates ksurc, use ksurc instead of mkshrc
// https://cs.android.com/android/platform/superproject/+/android-latest-release:packages/modules/adb/daemon/shell_service.cpp;l=389-394
extern "C" [[gnu::visibility("default"), gnu::used]]
int execle(const char *pathname, const char *arg, ...) {
    constexpr size_t kMaxArgs = 256;
    constexpr size_t kMaxEnvs = 256;
    const char *argv_list[kMaxArgs];
    const char *env_list[kMaxEnvs];
    size_t argc = 0;
    size_t envc = 0;

    va_list va;
    va_start(va, arg);

    // Async-signal-safe post-fork argv collection (no heap allocation)
    if (arg != nullptr) {
        argv_list[argc++] = arg;
        const char *next;
        while ((next = va_arg(va, const char*)) != nullptr) {
            if (argc + 1 >= kMaxArgs) {
                va_end(va);
                errno = E2BIG;
                return -1;
            }
            argv_list[argc++] = next;
        }
    }
    argv_list[argc] = nullptr;

    char *const *old_envp = va_arg(va, char* const*);
    va_end(va);

    bool ksurc_exists = (access("/data/adb/ksu/.ksurc", F_OK) == 0);
    const char *ksu_env_str = "ENV=/data/adb/ksu/.ksurc";

    if (old_envp != nullptr) {
        for (size_t i = 0; old_envp[i] != nullptr; ++i) {
            // skip original ENV in envp
            // even there shouldn't exists in normal android, but let's still check it, avoid newer android/custom rom modify there
            if (ksurc_exists && strncmp(old_envp[i], "ENV=", 4) == 0) {
                continue;
            }
            if (envc + 2 >= kMaxEnvs) {
                errno = E2BIG;
                return -1;
            }
            env_list[envc++] = old_envp[i];
        }
    }

    if (ksurc_exists) {
        env_list[envc++] = ksu_env_str;
    }
    env_list[envc] = nullptr;

    // skip origin execle, because we already completed everything of execle
    return execve(pathname,
                  const_cast<char *const *>(argv_list),
                  const_cast<char *const *>(env_list));
}

// skip setcon
extern "C"
[[gnu::visibility("default"), gnu::used]]
int selinux_android_setcon(const char *con) {
    return 0;
}

[[gnu::used, gnu::constructor]]
void Init() {
    unsetenv("LD_PRELOAD");
    unsetenv("LD_LIBRARY_PATH");
    std::string path = getenv("PATH") ?: "";
    if (!path.empty()) {
        path += ":/data/adb/ksu/bin";
    } else {
        path += "/data/adb/ksu/bin";
    }
    setenv("PATH", path.c_str(), 1);
}
