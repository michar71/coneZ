/* Review R41: local arrays that do not fit below the heap. */
#include <conez_api.h>
void f(void) { int a[4000]; a[0] = 1; }
void g(void) { int b[4000]; b[0] = 2; }
void setup(void) { f(); g(); }
// ERROR: globals and local arrays need 32008 bytes of memory, the limit is 28672
