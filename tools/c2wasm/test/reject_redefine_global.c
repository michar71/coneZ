/* Review R48: a global defined twice. */
#include <conez_api.h>
int g = 1;
int g = 2;
void setup(void) { print_i32(g); }
// ERROR: 4: redefinition of 'g'
