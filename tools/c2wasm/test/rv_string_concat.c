/* Review R67: adjacent string literals are joined when they come from macros too. */
// EXPECTED:
// 36764
// 1
// 1
// 1
// 9
// 21
// 298
// 15
#include <conez_api.h>
int hash(const char *s) { int h = 0; while (*s) h = (h * 31 + *s++) % 65521; return h; }
#define NAME "cone"
#define VER "1" "." "2"
#define EMPTY
#define PRE "pre-" NAME
void setup(void) {
    print_i32(hash("hello " NAME "!"));
    print_i32(hash(NAME " v" VER) == hash("cone v1.2"));
    print_i32(hash(PRE EMPTY "-post") == hash("pre-cone-post"));
    const char *f = __FILE__ ":x";
    print_i32(f[0] != 0);
    print_i32(sizeof("ab" "cd" NAME));
    print_i32(sizeof(__DATE__ " " __TIME__));
    char buf[16] = "ab" NAME;
    print_i32(buf[1] + buf[2] + buf[5]);
    print_i32(sizeof("x" NAME) + sizeof(NAME NAME));
}
