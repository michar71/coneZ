/* Review R2, R10, R36: parameters end with their function, a #define
 * inside a block does not keep the block's variables alive, a switch body
 * is a scope. */
// EXPECTED:
// 8
// 3
// 105
// 42
// 1
// 40
// 7
// 100
// 9
// 11
// 0
// 10
// 1
#include <conez_api.h>
int n = 100;
int total = 5;

int twice(int n) { return n * 2; }              /* the parameter hides the global */
int add(int total, int b) { return total + b; }
int uses_globals(void) { return n + total; }    /* not the parameters above */

void setup(void) {
    print_i32(twice(4));            /* 8 */
    print_i32(add(1, 2));           /* 3 */
    print_i32(uses_globals());      /* 105 */
    int a = 1;
    {
        int a = 2;
#define INNER 40
        print_i32(a + INNER);       /* 42 */
    }
    print_i32(a);                   /* 1 */
    print_i32(INNER);               /* 40: a macro has no scope */
    int k = 3;
    switch (k) {
    case 3: {
        int n = 7;
        print_i32(n);               /* 7 */
        break;
    }
    }
    print_i32(n);                   /* 100 */
    switch (k) {
    case 1:;
        int t = 5;
        print_i32(t);
        break;
    case 3:
        t = 9;
        print_i32(t);               /* 9 */
        break;
    }
    int t = 11;                     /* the switch's t went with its body */
    print_i32(t);                   /* 11 */
    for (int i = 0; i < 2; i++) { int a = i * 10; print_i32(a); }
    print_i32(a);                   /* 1 */
}
