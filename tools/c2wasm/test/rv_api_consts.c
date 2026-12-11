/* Review R87: the constants of conez_api.h and of the standard headers are known
 * (true, false, NULL, M_PI, the FILE_ and WAIT_ values), in code and in #if. */
// EXPECTED:
// 2
// 3141592
// 0
// 3210
// 543210
// 210
// -90
// 1
// 2
// 3
#include <conez_api.h>
#include <stdbool.h>
#include <stddef.h>
void setup(void) {
    bool t = true, f = false;
    int *np = NULL;
    print_i32(t + f + (np == NULL));
    print_i32((int)(M_PI * 1000000));
    print_i32(CONEZ_API_VERSION);
    print_i32(WAIT_GT + WAIT_LT * 10 + WAIT_EQ * 100 + WAIT_NEQ * 1000);
    print_i32(FILE_MODE_READ + FILE_MODE_WRITE * 10 + FILE_MODE_APPEND * 100 + FILE_MODE_RW * 1000 + FILE_MODE_RW_TRUNC * 10000 + FILE_MODE_RW_APPEND * 100000);
    print_i32(FILE_SEEK_SET + FILE_SEEK_CUR * 10 + FILE_SEEK_END * 100);
    print_i32(FILE_TYPE_FILE + FILE_TYPE_DIR * 10 + FILE_TYPE_UNKNOWN * 100);
#ifdef M_PI
    print_i32(1);
#endif
#if defined(true) && defined(NULL) && FILE_MODE_RW == 3 && CONEZ_API_VERSION == 0
    print_i32(2);
#endif
#ifdef __C2WASM__
    print_i32(__C2WASM__ + 2);
#else
    print_i32(3);
#endif
}
