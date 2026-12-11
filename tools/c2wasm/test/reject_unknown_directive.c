/* Review R71: a directive that does not exist. */
#include <conez_api.h>
#elseif 1
void setup(void) { print_i32(1); }
// ERROR: 3: unknown preprocessing directive #elseif
