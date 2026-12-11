/* Review R41: an array too large for the script memory. */
#include <conez_api.h>
int a[1000000000];
void setup(void) { a[0] = 1; }
// ERROR: 3: array size 1000000000 is not valid (1 to 24576)
