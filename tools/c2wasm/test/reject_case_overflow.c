/* Review R35: a case label that overflows is an error, not a crash. */
#include <conez_api.h>
void setup(void) {
    int x = get_param(0);
    switch (x) {
    case (-2147483647 - 1) / -1: print_i32(1); break;
    }
}
// ERROR: 6: case label must be a constant expression
