/* Review R61: letters after a number that are not a suffix. */
#include <conez_api.h>
void setup(void) { print_i32(12abc); }
// ERROR: 3: invalid integer suffix
