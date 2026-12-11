/* Review R55, R60: \x takes every hex digit, \e \u \U, a char literal is a signed char. */
// EXPECTED:
// 65
// 66
// 67
// 126
// 0
// 65
// 65
// 0
// 127
// 91
// 50
// 27
// 4
// 3
// 195
// 169
// 5
// 255
// -1
// -1
// 266
#include <conez_api.h>
void setup(void) {
    const char *s = "\x41\x42" "C\x7e";
    print_i32(s[0]); print_i32(s[1]); print_i32(s[2]); print_i32(s[3]); print_i32(s[4]);
    print_i32('\x41');
    print_i32('\101');
    print_i32('\0');
    print_i32('\x7f');
    print_i32("\x1b[0m"[1]);        /* '[': the escape ends where the hex digits end */
    print_i32("\0012"[1]);          /* '2': an octal escape has at most three digits */
    print_i32("\e"[0]);
    print_i32(sizeof("\x41\x42\x43"));
    print_i32(sizeof("é"));    /* two bytes of UTF-8 and the terminator */
    print_i32((unsigned char)"é"[0]);
    print_i32((unsigned char)"é"[1]);
    print_i32(sizeof("\U0001F600"));
    print_i32((unsigned char)"\xff"[0]);
    print_i32('\xff');              /* -1 */
    print_i32('\377');
    print_i32('\a' + '\b' + '\f' + '\v' + '\?' + '\'' + '\"' + '\\');
}
