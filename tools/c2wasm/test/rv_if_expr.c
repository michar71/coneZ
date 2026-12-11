/* Review R72: #if has ?:, evaluates only what C evaluates, substitutes a macro as
 * text, and knows the predefined names. */
// EXPECTED:
// 1
// 1
// 11
// 21
// 31
// 41
// 51
// 61
// 71
// 80
// 91
// 101
#include <conez_api.h>
#define BASE 10
#define OFFSET BASE - 4
#define E 1 + 2
#define A 1
void setup(void) {
#if 20 - OFFSET == 6
    print_i32(1);
#else
    print_i32(0);
#endif
    print_i32(20 - OFFSET == 6);
#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 199901L
    print_i32(11);
#else
    print_i32(10);
#endif
#ifdef __STDC__
    print_i32(21);
#else
    print_i32(20);
#endif
#if E * 2 == 5
    print_i32(31);
#else
    print_i32(30);
#endif
#if A ? 4 : 5
    print_i32(41);
#else
    print_i32(40);
#endif
#if (A ? 0 : 1) || (0 ? 1/0 : 2) == 2
    print_i32(51);
#else
    print_i32(50);
#endif
#if defined(A) && \
    A == 1
    print_i32(61);
#else
    print_i32(60);
#endif
#if defined __LINE__ && defined(__FILE__) && defined A && !defined(NOPE)
    print_i32(71);
#else
    print_i32(70);
#endif
#if 0 && 1/0
    print_i32(81);
#else
    print_i32(80);
#endif
#if 1 || UNDEFINED_NAME / 0
    print_i32(91);
#else
    print_i32(90);
#endif
#if UNDEFINED_NAME == 0 && not_defined_either == 0
    print_i32(101);
#else
    print_i32(100);
#endif
}
