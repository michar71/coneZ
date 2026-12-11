/* Review R95: extern is not supported, and says so. */
#include <conez_api.h>
extern int other;
void setup(void) { print_i32(1); }
// ERROR: 3: 'extern' is not supported: a program is one file and what it #includes
