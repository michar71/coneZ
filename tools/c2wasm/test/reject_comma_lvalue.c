/* Review R80: a comma expression is not something that can be assigned. */
#include <conez_api.h>
void setup(void) { int x = 3, y = 5; (x, y) = 1; print_i32(y); }
// ERROR: 3: assignment needs a variable, array element, field or *pointer
