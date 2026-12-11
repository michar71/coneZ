/* Review R38: cue_elapsed() returns a 64-bit count. */
// EXPECTED:
// 0
// 1
#include <conez_api.h>
void setup(void) {
    long long ms = cue_elapsed();
    print_i64(ms);
    print_i32(cue_elapsed() / 1000 < 5);
}
