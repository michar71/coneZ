/* Review R47: a void call has no value. */
#include <conez_api.h>
void nothing(void) {}
void setup(void) {
    int x = nothing();
    print_i32(x);
}
// ERROR: 5: a void expression has no value
