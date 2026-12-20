#include "hooks.hpp"

#include "main.hpp"
#include "beatsaber-hook/binary.hpp"
#include "beatsaber-hook/stringw.hpp"

#include <mutex>

// hook abort and provide backtraces
MAKE_HOOK(Abort, (nullptr), void) {
    auto logger = Paper::ConstLoggerContext("abort_hook");
    logger.info("abort called");
    logger.Backtrace(40);

    Abort();
}

AUTO_HOOK_FUNCTION(Abort) {
    auto libc = dlopen("libc.so", RTLD_NOW);
    auto abort_address = dlsym(libc, "abort");
    INSTALL_HOOK(logger, Abort, abort_address);
}

bool nativeDestroy = false;
std::mutex destroyMutex;
std::unordered_map<int, std::function<void()>> onDestroys;

static void* FindDestroyStep() {
    constexpr auto pattern =
        "FF 83 00 D1 FE 4F 01 A9 ?? ?? ?? ?? F3 03 00 AA ?? ?? ?? F9 E0 07 00 F9 "
        "08 01 40 39 68 00 00 34 E0 03 13 AA ?? ?? ?? ?? 68 0A 40 F9 48 01 00 B4 "
        "?? ?? ?? ?? 60 0A 40 F9 E1 03 13 AA 42 00 80 52 ?? ?? ?? ?? ?? ?? ?? ?? "
        "61 0A 40 F9 ?? ?? ?? ?? 7F 0A 00 F9 ?? ?? ?? ?? ?? ?? ?? ?? 68 0A 40 B9";
    bool multiple = false;
    auto address = i2c::binary::libunity_unique_pattern(multiple, pattern, "delete_object_internal_step1");
    return multiple ? nullptr : reinterpret_cast<void*>(address);
}

bool RegisterDestroy(int instanceId, std::function<void()>& callback) {
    if (!nativeDestroy)
        return false;
    std::lock_guard lock(destroyMutex);
    auto& slot = onDestroys[instanceId];
    slot.swap(callback);
    if (!slot)
        onDestroys.erase(instanceId);
    return true;
}

// Unity skips MonoBehaviour.OnDestroy for components that were never active
// https://docs.unity.com/en-us/engine/6000.3/script-reference/unityengine/monobehaviour/ondestroy
MAKE_HOOK(delete_object_internal_step1, (nullptr), void, char* object) {
    int instanceId;
    std::memcpy(&instanceId, object + 8, sizeof(instanceId));
    auto entry = ({
        std::lock_guard lock(destroyMutex);
        onDestroys.extract(instanceId);
    });
    if (entry)
        entry.mapped()();
    delete_object_internal_step1(object);
}

AUTO_HOOK_FUNCTION(delete_object_internal_step1) {
    if (auto* target = FindDestroyStep()) {
        INSTALL_HOOK(logger, delete_object_internal_step1, target);
        nativeDestroy = true;
    } else
        logger.warn("Unknown Unity destruction code, falling back to ObjectSignal.OnDestroy");
}
