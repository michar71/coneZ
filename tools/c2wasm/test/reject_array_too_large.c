/* Review R41: an array too large for the script memory. */
#include <conez_api.h>
int a[1000000000];
void setup(void) { a[0] = 1; }
