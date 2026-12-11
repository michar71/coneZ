/* Review R60: \x without a hex digit. */
#include <conez_api.h>
void setup(void) { print("a\xZZ\n"); }
// ERROR: 3: \x needs at least one hex digit
