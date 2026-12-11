/* Review R48: one name declared twice in the same block. */
#include <conez_api.h>
void setup(void) {
    int a = 1;
    int a = 2;
    print_i32(a);
}
// ERROR: 5: redeclaration of 'a'
