/* Review R90: an array of void. */
#include <conez_api.h>
void setup(void) { void a[1] = {1.5f}; }
// ERROR: 3: an array cannot have elements of type void
