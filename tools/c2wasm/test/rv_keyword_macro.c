/* Review R71: a macro is looked up before the keywords. */
// EXPECTED:
// 4
// 8
// 3
#include <conez_api.h>
#define double float
#define int long long
#define forever for (;;)
void setup(void) {
    print_i32(sizeof(double));
    print_i32(sizeof(int));
    int n = 0;
    forever { if (++n == 3) break; }
    print_i32(n);
}
