/* Review R69: in #if every integer is 64 bits wide, and only a U suffix (or a
 * value past INT64_MAX) makes it unsigned. */
// EXPECTED:
// 11
// 21
// 31
// 41
// 51
// 60
// 70
// 81
// 91
// 101
// 111
#include <conez_api.h>
#define MASK   0xFF000000
#define OFFSET -5
void setup(void) {
#if 0xFFFFFFFF > -1
    print_i32(11);
#else
    print_i32(10);
#endif
#if -0x80000000 < 0
    print_i32(21);
#else
    print_i32(20);
#endif
#if MASK > OFFSET
    print_i32(31);
#else
    print_i32(30);
#endif
#if 4294967295 > -1
    print_i32(41);
#else
    print_i32(40);
#endif
#if 0xFFFFFFFFL > -1
    print_i32(51);
#else
    print_i32(50);
#endif
#if 0xFFFFFFFFU > -1
    print_i32(61);
#else
    print_i32(60);
#endif
#if -1 < 0u
    print_i32(71);
#else
    print_i32(70);
#endif
#if 0xFFFFFFFFFFFFFFFF > 0
    print_i32(81);
#else
    print_i32(80);
#endif
#if -1 >> 1 == -1
    print_i32(91);
#else
    print_i32(90);
#endif
#if (-7) / 2 == -3 && (-7) % 2 == -1
    print_i32(101);
#else
    print_i32(100);
#endif
#if 'A' == 65 && '\n' == 10 && '\x41' == 65
    print_i32(111);
#else
    print_i32(110);
#endif
}
