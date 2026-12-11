/* Reject test: unterminated block comment */
#include <conez_api.h>

void setup(void) {
    /* this comment is never closed
    print_i32(1);
}
// ERROR: 5: unterminated block comment
