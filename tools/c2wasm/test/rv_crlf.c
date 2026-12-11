/* Review R62: a source file with CR LF line endings (this file has them; see
 * .gitattributes). */
// EXPECTED:
// 5
// 7
// 1
// 3
// xy
#include <conez_api.h>
#define A 5
#define B (A + \
   2)
#if A == 5
#define C 1
#else
#define C 0
#endif
#ifdef A
int g = 3;
#endif
void setup(void) {
    print_i32(A);
    print_i32(B);
    print_i32(C);
    print_i32(g);
    print("x\
y\n");
    // comment \
    print_i32(99);
}
