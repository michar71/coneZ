/* Test: host-backed malloc/free/calloc/realloc imports */
// EXPECTED:
// 7
// 9
// 16
// 1
// 3
// 4
// 12
// 0
#include <conez_api.h>

void setup(void) {
    int *p = (int *)malloc(2 * (int)sizeof(int));
    if (p) {
        p[0] = 7;
        p[1] = 9;
        p = (int *)realloc(p, 4 * (int)sizeof(int));
        if (p) {
            p[2] = p[0] + p[1];
            p[3] = 1;
        }
    }

    int *q = (int *)calloc(4, (int)sizeof(int));
    if (q) {
        q[0] = 3;
        q[1] = 4;
        q[2] = q[0] * q[1];
    }

    if (p) { print_i32(p[0]); print_i32(p[1]); print_i32(p[2]); print_i32(p[3]); }
    if (q) { print_i32(q[0]); print_i32(q[1]); print_i32(q[2]); print_i32(q[3]); }

    if (p) free(p);
    if (q) free(q);
}

void loop(void) {
}
