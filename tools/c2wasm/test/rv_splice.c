/* Review R59: backslash-newline joins lines anywhere -- in a directive name, an
 * identifier, a number, a string, an operator, a comment. */
// EXPECTED:
// 1234
// 2
// 7
// 38629
// 15
// 16
// 65
// 22
#include <conez_api.h>
int hash(const char *s) { int h = 0; while (*s) h = (h * 31 + *s++) % 65521; return h; }
#define LONG_VALUE 12\
34
#def\
ine TWO 2
int glo\
bal = 7;
// a line comment that continues \
   print_i32(999);
void setup(void) {
    print_i32(LONG_VALUE);
    print_i32(TWO);
    print_i32(global);
    print_i32(hash("ab\
cd"));
    int x = 10 +\
            5;
    print_i32(x);
    /* comment with a backslash at the end of a line \
     */
    print_i32(1 <\
< 4);
    print_i32('\
A');
#if defined(TWO) && \
    TWO == 2
    print_i32(22);
#else
    print_i32(23);
#endif
}
