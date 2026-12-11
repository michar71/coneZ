/* Review R95: extern is not supported, and says so. */
#include <conez_api.h>
extern int other;
void setup(void) { print_i32(1); }
