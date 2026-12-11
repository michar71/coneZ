/* Review R114: loop() is called with no arguments too. */
#include <conez_api.h>
void setup(void) {}
void loop(float t, int n) {
    (void)t; (void)n;
}
// ERROR: 4: loop() is called with no arguments: declare it as void loop(void)
