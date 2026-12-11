/* Review R61: an integer literal no integer type can hold. */
#include <conez_api.h>
void setup(void) { long long a = 99999999999999999999999; print_i64(a); }
// ERROR: 3: integer literal is too large for any integer type
