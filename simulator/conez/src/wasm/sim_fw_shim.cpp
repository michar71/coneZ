// What the firmware files compiled into the simulator need from the platform.
// See fwshim/printManager.h and the fw-wasm-shared library in CMakeLists.txt.

#include "fwshim/printManager.h"
#include "sim_wasm_runtime.h"

#include <cstdarg>
#include <cstdio>
#include <string>

// The firmware's printfnl() goes to the console; here that is the console of
// the WASM program running on this thread.
void printfnl(source_e, const char *format, ...)
{
    va_list ap, ap2;
    va_start(ap, format);
    va_copy(ap2, ap);
    int n = vsnprintf(nullptr, 0, format, ap);
    va_end(ap);
    if (n > 0) {
        std::string s((size_t)n + 1, '\0');
        vsnprintf(&s[0], s.size(), format, ap2);
        s.resize((size_t)n);
        if (auto *rt = currentRuntime()) rt->emitOutput(s);
    }
    va_end(ap2);
}
