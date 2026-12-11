/* Review R72: division by zero in an #if that is evaluated. */
#include <conez_api.h>
void setup(void) {
#if 1 / 0
    print_i32(1);
#endif
}
// ERROR: 4: division by zero in #if expression
