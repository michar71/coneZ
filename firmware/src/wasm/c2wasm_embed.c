/*
 * c2wasm_embed.c — single-TU wrapper for c2wasm compiler in firmware
 *
 * All c2wasm .c files are included here so that static variables and
 * functions remain internal.  Buf symbols are prefixed to cw_buf_* via
 * c2wasm_platform.h to avoid collisions with bas2wasm.
 *
 * Compiled as C (not C++) — symbols have C linkage by default.
 *
 * Note: c2wasm_all.c lives in tools/c2wasm/ so its #include directives
 * resolve to that directory first, avoiding ambiguity with identically-
 * named files in tools/bas2wasm/.
 */
#ifdef INCLUDE_C_COMPILER

#define C2WASM_EMBEDDED

// Diagnostics are formatted into fixed buffers and may be cut short there;
// that is intended, so -Wformat-truncation (an error in the IDF build) is off
// for the compiler sources.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-truncation"

// Platform implementation (callbacks, memory wrappers)
#include "c2wasm_platform.c"

// All compiler sources via directory-anchored wrapper
#include "c2wasm_all.c"

#pragma GCC diagnostic pop

// The compiler refuses a function that wasm3 could not compile on this
// device (m3_check() in assemble.c). That only works with wasm3's own
// limits, so the two sets of numbers have to be the same.
#include "m3_config.h"
_Static_assert(CW_M3_STACK_HEIGHT == d_m3MaxFunctionStackHeight,
               "CW_M3_STACK_HEIGHT (tools/c2wasm/c2wasm.h) must equal d_m3MaxFunctionStackHeight (platformio.ini)");
_Static_assert(CW_M3_CONST_TABLE == d_m3MaxConstantTableSize,
               "CW_M3_CONST_TABLE (tools/c2wasm/c2wasm.h) must equal d_m3MaxConstantTableSize (wasm3 m3_config_platforms.h)");

#endif /* INCLUDE_C_COMPILER */
