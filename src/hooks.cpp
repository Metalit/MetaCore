#include "hooks.hpp"

#include "main.hpp"
#include "beatsaber-hook/stringw.hpp"

#include <dlfcn.h>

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
