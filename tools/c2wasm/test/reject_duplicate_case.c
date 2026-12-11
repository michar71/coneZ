/* Review R48: two case labels with the same value in one switch. */
#include <conez_api.h>
void setup(void) {
    int x = 2;
    switch (x) {
    case 1: print_i32(1); break;
    case 2: print_i32(2); break;
    case 1 + 1: print_i32(3); break;
    default: print_i32(9);
    }
}
// ERROR: 8: duplicate case value 2
