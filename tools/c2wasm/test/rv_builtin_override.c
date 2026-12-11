/* Review R100: a function of the program's own with the name of a built-in
 * (print, sqrtf, trunc, ...) replaces it. */
// EXPECTED:
// 255
// 7
// 255
#include <conez_api.h>
int trunc(int v);
int sq(int v) { return trunc(v * v); }
void setup(void) {
    print_i32(trunc(300));
    print_i32(trunc(7));
    print_i32(sq(20));
}
int trunc(int v) { if (v > 255) return 255; return v; }
