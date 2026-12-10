// Simulator stand-in for firmware/src/console/printManager.h.
//
// The simulator compiles some of the firmware's WASM import files unchanged
// (see the fw-wasm-shared library in CMakeLists.txt). Those files include
// "printManager.h" and print through printfnl(); this is the header they get
// here. printfnl() itself is in ../sim_fw_shim.cpp and writes to the running
// program's console.
//
// Only what the shared files use is declared. This directory is on the include
// path of the shared files only, not of the simulator's own sources.
#ifndef SIM_FWSHIM_PRINTMANAGER_H
#define SIM_FWSHIM_PRINTMANAGER_H

typedef enum {
    SOURCE_NONE   = 0x00000000,
    SOURCE_BASIC  = 0x00000001,
    SOURCE_WASM   = 0x00000002,
    SOURCE_SYSTEM = 0x00000080,
} source_e;

void printfnl(source_e source, const char *format, ...) __attribute__((format(printf, 2, 3)));

#endif
