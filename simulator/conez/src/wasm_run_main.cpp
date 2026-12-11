// conez-wasm-run -- the simulator's WASM runtime and host imports without the
// GUI: run one .wasm module and print what it prints.
//
//   conez-wasm-run [--loops N] <sandbox-dir> </path/inside/sandbox.wasm>
//
// Same command line as tools/fwhost (the firmware's host code built for this
// machine), so the compilers' runtime tests can run on either: see
// `make test-host` in tools/bas2wasm. <sandbox-dir> is the script's filesystem,
// as --sandbox is for the GUI. Output is between the runtime's own
// "wasm: running ..." and "wasm: DONE" lines. --loops N stops a module after
// loop() has returned N times (the run then ends with "wasm: stopped").

#include <QCoreApplication>
#include <clocale>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "sim_config.h"
#include "sim_wasm_runtime.h"

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);       // the cue engine is a QObject
    // Qt switches the process to the user's locale. The compilers and the
    // script runtime read and print numbers with the C library (strtod,
    // printf): with a comma-decimal locale "0.75" would be read as 0.
    setlocale(LC_NUMERIC, "C");
    int loops = 0;
    int a = 1;              // (QCoreApplication holds argc by reference: leave it alone)
    if (argc == 5 && strcmp(argv[1], "--loops") == 0) {
        loops = atoi(argv[2]);
        a = 3;
    }
    if (argc - a != 2) {
        fprintf(stderr, "usage: %s [--loops N] <sandbox-dir> </path/inside/sandbox.wasm>\n", argv[0]);
        return 2;
    }
    simConfig().sandbox_path = argv[a];

    SimWasmRuntime rt;
    rt.setLoopLimit(loops);
    rt.setOutputBatching(false);            // every line, in order, at once
    rt.setOutputCallback([](const std::string &s) { fwrite(s.data(), 1, s.size(), stdout); });
    rt.run(std::string(argv[a]) + argv[a + 1]);
    fflush(stdout);
    return 0;
}
