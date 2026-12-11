/* Review R106: an array field needs its size. */
#include <conez_api.h>
struct S { int n; int a[]; };
void setup(void) { print_i32(1); }
