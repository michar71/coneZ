/* Review R75: a constant expression of any shape where the language needs a
 * constant -- array sizes, file-scope and static initializers, case labels. */
// EXPECTED:
// 15
// 15
// 21
// 55
// 1
// 15
// 34359738375
// 155
// 185
// 55
// 95
// 29
// 95
// 1
// 1
#include <conez_api.h>
int a[1 + 2 * (3 + 4)];
int g = 1 + 2 * (3 + 4);
int h = 1 + (2 + (3 + (4 + (5 + 6))));
int k = 100 - (2 + 3) * (4 + 5);
int m = (((6 - (1 * 0)) + ((5 || (4 + (int)sizeof(long long))) + ((3 + 4) - (1 + (int)sizeof(int))))) || 3);
int n = (1 + (2 * (3 + 4)) > 10) ? (1 + 2 * (3 + 4)) : -(1 + 2 * (3 + 4));
long long big = 1LL + 2LL * (3LL + (4LL << 32));
double d = 1.5 + 2.0 * (3.0 + 4.0);
float fl = 1 + 2.5f * (3 + 4);
double inf = 1.0 / 0.0;
void setup(void) {
    static int s = 1 + 2 * 3 * (4 + 5);
    const int K = 1 + 2 * (3 + (4 * (5 + 6)));
    int b[1 ? 2 + 3 * (4 + 5) : 0];
    char c[K];
    print_i32(sizeof(a) / sizeof(a[0])); print_i32(g); print_i32(h); print_i32(k); print_i32(m); print_i32(n);
    print_i64(big); print_i32((int)(d * 10)); print_i32((int)(fl * 10)); print_i32(s); print_i32(K);
    print_i32(sizeof(b) / sizeof(b[0])); print_i32(sizeof(c));
    switch (g) { case 1 + 2 * (3 + 4): print_i32(1); break; default: print_i32(0); }
    print_i32(inf > 1e300);
}
