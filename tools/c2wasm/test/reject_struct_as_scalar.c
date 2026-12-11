/* Review R47: a struct is not a number. */
#include <conez_api.h>
struct S { int a; int b; };
struct S g;
void setup(void) {
    int x = g + 1;
    print_i32(x);
}
// ERROR: 6: a struct cannot be an operand (use its fields)
