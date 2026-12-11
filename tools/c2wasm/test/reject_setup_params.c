/* Review R114: the host calls setup() and loop() with no arguments, so a
 * parameter would hold whatever the host stack held. */
#include <conez_api.h>
void setup(int brightness) {
    print_i32(brightness);
}
void loop(void) {}
// ERROR: 4: setup() is called with no arguments: declare it as void setup(void)
