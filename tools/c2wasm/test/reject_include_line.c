/* Error after #include must report correct line number.
 * The #include is on line 6, struct_header.h is 10 lines.
 * Without line tracking, the error on line 9 would be reported as ~19.
 * With line tracking, it is reported as line 9. */
#include <conez_api.h>
#include "struct_header.h"

void setup(void) {
    undefined_var = 1;
}
// ERROR: 9: undefined variable 'undefined_var'
