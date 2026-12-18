#include "hooks.hpp"

#include "main.hpp"
#include "beatsaber-hook/stringw.hpp"

#include <cstring>
#include <dlfcn.h>
#include <link.h>
#include <mutex>
#include <string_view>
#include <unordered_map>

static void raise_exc_lol() {
    auto parse = i2c::find_method({"System", "Int32"}, {"Parse", {}, {i2c::type_of<StringW>()}});
    auto str = StringW("notanint");
    auto cvt = str.convert();
    Il2CppException* exc;
    i2c::functions::runtime_invoke(parse, nullptr, &cvt, &exc);
    if (exc) {
        logger.debug("raise");
        i2c::functions::raise_exception(exc);
    } else {
        logger.debug("no exc??");
    }
}

// hook abort and provide backtraces
MAKE_HOOK(Abort, (nullptr), void) {
    auto logger = Paper::ConstLoggerContext("abort_hook");
    logger.info("abort called");
    logger.Backtrace(40);
    // raise_exc_lol();

    Abort();
}

AUTO_HOOK_FUNCTION(Abort) {
    auto libc = dlopen("libc.so", RTLD_NOW);
    auto abort_address = dlsym(libc, "abort");
    INSTALL_HOOK(logger, Abort, abort_address);
}

namespace {
    bool nativeDestroy = false;
    std::mutex destroyMutex;
    std::unordered_map<int, std::function<void()>> onDestroys;

    // Unity 6000.3.19f1 ARM64. Check the executable mapping, prologue and instance ID load.
    void* FindDestroyStep() {
        void* result = nullptr;
        dl_iterate_phdr([](dl_phdr_info* info, size_t, void* out) {
            if (!info->dlpi_name || !std::string_view(info->dlpi_name).ends_with("/libunity.so"))
                return 0;
            struct Target {
                uintptr_t offset;
                uint32_t prologue[6];
            };
            constexpr Target targets[] = {
                {0x62bb28, {0xd10083ff, 0xa9014ffe, 0x900088e8, 0xaa0003f3, 0xf945e108, 0xf90007e0}}, // 1.47.0
                {0x85d04c, {0xd10083ff, 0xa9014ffe, 0xb0009bc8, 0xaa0003f3, 0xf9453908, 0xf90007e0}}, // unstripped
            };
            for (int i = 0; i < info->dlpi_phnum; ++i) {
                auto const& ph = info->dlpi_phdr[i];
                if (ph.p_type != PT_LOAD || (ph.p_flags & (PF_R | PF_X)) != (PF_R | PF_X))
                    continue;
                for (auto const& target : targets) {
                    if (target.offset < ph.p_vaddr || target.offset + 0xf8 > ph.p_vaddr + ph.p_memsz)
                        continue;
                    auto* code = reinterpret_cast<uint32_t*>(info->dlpi_addr + target.offset);
                    if (std::memcmp(code, target.prologue, sizeof(target.prologue)) == 0 && code[0x5c / 4] == 0xb9400a68) {
                        *static_cast<void**>(out) = code;
                        return 1;
                    }
                }
            }
            return 1;
        }, &result);
        return result;
    }
}

bool Hooks::RegisterDestroy(int instanceId, std::function<void()>& callback) {
    if (!nativeDestroy)
        return false;
    std::lock_guard lock(destroyMutex);
    // Release any previous capture in the caller, outside the lock.
    auto& slot = onDestroys[instanceId];
    slot.swap(callback);
    if (!slot)
        onDestroys.erase(instanceId);
    return true;
}

// Unity skips MonoBehaviour.OnDestroy for components that were never active.
MAKE_HOOK(delete_object_internal_step1, (nullptr), void, char* object) {
    int instanceId;
    std::memcpy(&instanceId, object + 8, sizeof(instanceId));
    decltype(onDestroys)::node_type entry;
    {
        std::lock_guard lock(destroyMutex);
        entry = onDestroys.extract(instanceId);
    }
    if (entry)
        entry.mapped()();
    delete_object_internal_step1(object);
}

AUTO_HOOK_FUNCTION(delete_object_internal_step1) {
    if (auto* target = FindDestroyStep()) {
        INSTALL_HOOK(logger, delete_object_internal_step1, target);
        nativeDestroy = true;
    } else {
        logger.warn("Unknown Unity destruction code, falling back to ObjectSignal.OnDestroy");
    }
}
