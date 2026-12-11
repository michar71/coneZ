/* Review R43: a function name is not a value. */
#include <conez_api.h>
int helper(void) { return 1; }
void setup(void) {
    int x = helper + 1;
    print_i32(x);
}
// ERROR: 5: 'helper' is a function, not a variable (function pointers are not supported)
