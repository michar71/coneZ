/*
 * emb_driver.c -- the compiler as the firmware builds it, on the desktop.
 *
 * Compiles c2wasm with C2WASM_EMBEDDED (one translation unit, the device's
 * table sizes and nesting limits, messages through callbacks, errors by
 * longjmp) and calls it the way cmd_compile() in the firmware does. Used
 * by `make test-emb`; nothing here is part of the firmware.
 *
 *   c2wasm-emb in.c [-o out.wasm] [-n N] [-f name] [-r root]
 *
 *   -n N   compile the source N times in one process: what a second
 *          `compile` command on a cone sees after the first
 *   -f name  the file name given to the compiler, if not the path read
 *          (the firmware passes "/demo.c", the simulator "demo.c")
 *   -r root  cw_include_root: what the embedder puts in front of the
 *          files #include opens (the firmware: its LittleFS mount point)
 *   CW_FAKE_STACK=bytes (environment)
 *          pretend the task stack ends that far below main()'s frame
 */
#define C2WASM_EMBEDDED
#include "../../c2wasm_platform.c"
#include "../../c2wasm_all.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void diag(const char *msg, void *ctx) { (void)ctx; fputs(msg, stderr); }

int main(int argc, char **argv) {
    const char *volatile in = NULL, *volatile out = NULL;
    const char *volatile name = NULL, *volatile root = NULL;
    volatile int reps = 1, rc = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-o") && i + 1 < argc) out = argv[++i];
        else if (!strcmp(argv[i], "-n") && i + 1 < argc) reps = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-f") && i + 1 < argc) name = argv[++i];
        else if (!strcmp(argv[i], "-r") && i + 1 < argc) root = argv[++i];
        else in = argv[i];
    }
    if (!in) { fprintf(stderr, "usage: c2wasm-emb in.c [-o out.wasm] [-n reps] [-f name] [-r root]\n"); return 2; }
    if (!name) name = in;

    FILE *f = fopen(in, "rb");
    if (!f) { perror(in); return 2; }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *volatile src = malloc((size_t)sz + 1);
    if (!src || fread(src, 1, (size_t)sz, f) != (size_t)sz) return 2;
    src[sz] = 0;
    fclose(f);

    for (volatile int r = 0; r < reps; r++) {
        Buf result;
        buf_init(&result);
        cw_on_error = diag; cw_on_info = diag; cw_cb_ctx = NULL;
        if (getenv("CW_FAKE_STACK"))
            cw_stack_floor = (char *)__builtin_frame_address(0) - atoi(getenv("CW_FAKE_STACK"));
        cw_include_root = root;
        if (setjmp(cw_bail) == 0)
            result = c2wasm_compile_buffer(src, (int)sz, name);
        cw_stack_floor = NULL;
        cw_include_root = NULL;
        if (result.len == 0) {
            fprintf(stderr, "Compilation failed\n");
            c2wasm_reset();
            rc = 1;
            continue;
        }
        uint8_t *data = result.data;
        int len = result.len;
        c2wasm_reset();
        if (out) {
            FILE *o = fopen(out, "wb");
            if (!o || (int)fwrite(data, 1, (size_t)len, o) != len) { perror(out); return 2; }
            fclose(o);
        }
        free(data);
        rc = 0;
    }
    free(src);
    return rc;
}
