/* Review R48: a parameter and a local of the same name. */
#include <conez_api.h>
int f(int v) { int v = 2; return v; }
void setup(void) { print_i32(f(1)); }
// ERROR: 3: redeclaration of 'v'
