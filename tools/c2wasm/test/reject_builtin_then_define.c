/* Review R100: a built-in function that was already called cannot be replaced
 * further down. */
#include <conez_api.h>
void setup(void) { print_f64(trunc(300.7)); }
int trunc(int v) { if (v > 255) return 255; return v; }
// ERROR: 5: 'trunc' was called as the built-in function above: declare your own 'trunc' before its first use, or give it another name
