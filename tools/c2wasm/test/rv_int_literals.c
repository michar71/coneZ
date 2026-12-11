/* Review R61: integer literal suffixes, widths and leading zeros. */
// EXPECTED:
// 1
// 9223372036854775807
// 9223372036854775807
// 511
// 36
// 1095
// 501
// 2147483647
// 4294967295
// 4294967296
// 2147483648
// 8
// 4
// 4
// 15
#include <conez_api.h>
void setup(void) {
    print_i64(18446744073709551615ULL == 0xFFFFFFFFFFFFFFFFull);
    print_i64(9223372036854775807LL);
    print_i64(0x7FFFFFFFFFFFFFFF);
    print_i32(0777);
    print_i64(1uLL + 2llU + 3Ul + 4lu + 5l + 6L + 7u + 8U);
    print_i32((int)((1.5f + 2.5F + 1e2f + .5f + 5.f) * 10.0f));
    print_i32((int)((1.5 + 1e-2 + 1.5L + 2.l) * 100.0));
    print_i32(0x7fffffff);
    print_i64(0xffffffff);
    print_i64(4294967296);
    print_i64(2147483648);
    print_i32(sizeof(2147483648));      /* does not fit an int: long long */
    print_i32(sizeof(0x80000000));      /* hex: unsigned int */
    print_i32(sizeof(00000000000000000000000000000017));
    print_i32(00000000000000000000000000000017);
}
