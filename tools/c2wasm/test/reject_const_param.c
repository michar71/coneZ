/* Review R74: a const parameter cannot be assigned. */
#include <conez_api.h>
int f(const int x) { x = 9; return x; }
void setup(void) { print_i32(f(1)); }
// ERROR: 3: assignment to const variable 'x'
