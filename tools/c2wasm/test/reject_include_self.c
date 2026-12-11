/* Review R14: a header that includes itself. */
#include <conez_api.h>
#include "include_self.h"
void setup(void) { print_i32(1); }
// ERROR: include_self.h:1: error: #include nested too deeply (limit 8) at "
