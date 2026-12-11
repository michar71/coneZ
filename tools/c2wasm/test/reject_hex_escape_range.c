/* Review R55, R60: a hex escape that does not fit a char. */
#include <conez_api.h>
void setup(void) { print("a\x1234\n"); }
// ERROR: 3: hex escape sequence out of range (a char holds up to \xFF)
