/* Review R14: a header that includes itself. */
#include <conez_api.h>
#include "include_self.h"
void setup(void) { print_i32(1); }
