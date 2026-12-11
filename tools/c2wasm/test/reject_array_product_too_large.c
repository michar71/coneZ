/* Review R41: dimensions whose product overflows. */
#include <conez_api.h>
char grid[20000][20000];
void setup(void) { grid[0][0] = 1; }
