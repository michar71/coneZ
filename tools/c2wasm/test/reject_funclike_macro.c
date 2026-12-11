/* Review R68: function-like macros are not supported, and say so. */
#include <conez_api.h>
int twice(int x) { return x + x; }
#define twice(x) ((x) * 3)
void setup(void) { print_i32(twice(5)); }
// ERROR: 4: function-like macros are not supported: #define twice(...) (write a function instead)
