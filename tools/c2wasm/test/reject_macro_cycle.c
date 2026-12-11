/* Review R1: a macro cycle ends in an undeclared name, not a crash. */
#include <conez_api.h>
#define WIDTH (2 * HEIGHT)
#define HEIGHT (WIDTH / 2)
void setup(void) {
    int x = WIDTH;
    print_i32(x);
}
// ERROR: 6: undefined variable 'WIDTH'
