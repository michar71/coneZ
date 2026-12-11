/* Review R95: goto and labels are not supported, and say so. */
#include <conez_api.h>
void setup(void) { int i = 0;
again:
    i++;
    if (i < 3) goto again;
    print_i32(i); }
// ERROR: 4: labels and goto are not supported ('again:')
