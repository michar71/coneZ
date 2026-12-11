/* Review R11, R37: a const global is a real object of its own type, not
 * text pasted as a 32-bit int; no object or string has address 0. */
// EXPECTED:
// 12
// 5000000000
// 0.125
// 0.5
// 1
// 4000000000
// 5000000001
// -13
// 11
// 122
// 52
// 12
// 6
// 24
// 10000000000
// 9
// -12
// 48
// 0
// -13
// 1
// 1
// 1
// 1
#include <conez_api.h>
const int SMALL = 12;
const unsigned int UBIG = 4000000000u;
const long long WIDE = 5000000000LL;
const double RATIO = 0.125;
const float HALF = 0.5f;
const int NEG = -40;
const int SUM = 3 + 4 * 2;
const char LETTER = 'z';
const int table[3] = {1, 2, 3};
char first_object;

void setup(void) {
    print_i32(SMALL);
    print_i64(WIDE);
    print_f64(RATIO);
    print_f32(HALF);
    print_i32(UBIG > 3000000000u);  /* 1: still unsigned */
    print_i64(UBIG);                /* 4000000000 */
    print_i64(WIDE + 1);
    print_i32(NEG / 3);             /* -13 */
    print_i32(SUM);                 /* 11 */
    print_i32(LETTER);              /* 122 */
    print_i32(SMALL - NEG);         /* 52 */
    const int *p = &SMALL;          /* it has an address */
    print_i32(*p);                  /* 12 */
    print_i32(table[1] + sizeof(SMALL));    /* 6 */
    const int local = SMALL * 2;
    print_i32(local);               /* 24 */
    const long long lbig = WIDE * 2;
    print_i64(lbig);                /* 10000000000 */
    int arr[4];
    arr[SMALL - 10] = 9;
    print_i32(arr[2]);              /* 9 */
    print_i32(-SMALL);
    print_i32(SMALL << 2);
    print_i32(!SMALL);
    print_i32(~SMALL);              /* -12 48 0 -13 */
    print_f64(RATIO * 8);           /* 1 */
    print_i32(SMALL / 5.0 > 2.3);   /* 1 */
    print_i32(&first_object != 0);  /* 1 */
    char *s = "";
    print_i32(s != 0);              /* 1 */
}
