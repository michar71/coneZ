/* A case label must be inside a switch. */
#include <conez_api.h>
void setup(void) {
    int a = 1;
    case 1: a = 2;
    print_i32(a);
}
// ERROR: 5: case/default label must be directly inside a switch body
