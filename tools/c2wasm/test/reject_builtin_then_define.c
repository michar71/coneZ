/* Review R100: a built-in function that was already called cannot be replaced
 * further down. */
#include <conez_api.h>
void setup(void) { print_f64(trunc(300.7)); }
int trunc(int v) { if (v > 255) return 255; return v; }
