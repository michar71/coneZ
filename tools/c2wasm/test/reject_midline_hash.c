/* Review R71: a directive has to start its line. */
#include <conez_api.h>
void setup(void) { print_i32(1); } #define X 2
// ERROR: 3: '#' in the middle of a line (a directive must start its own line)
