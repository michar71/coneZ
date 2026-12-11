/* Pointer comparison, array parameters, struct initialisers, pointers to
 * globals and string walking: checked against clang. */
// EXPECTED:
// 1
// 0
// 1
// 1
// 1
// 10
// 5
// 6
// 5
// 10
// 7
// 7
// 2.5
// 1
// 2
// 3
// 4
// 198
// 1
// 6
// 3
// 2
// 1
// 1500000000
// 4
// 4
// 1
#include <conez_api.h>
struct P { int x; int y; };
int total(int a[], int n) { int s = 0; for (int i = 0; i < n; i++) s += a[i]; return s; }
int total2(int a[4]) { return a[0] + a[3]; }
int rows(int m[2][3]) { return m[1][2]; }
int len(const char *s) { const char *e = s; while (*e) e++; return (int)(e - s); }
int g1 = 3;
int *gp = &g1;
float gf = 1.5f;
void setup(void) {
    int v[4] = {1, 2, 3, 4};
    int *a = v, *b = v + 2;
    print_i32(a < b); print_i32(a > b); print_i32(a <= a); print_i32(a != b); print_i32(b >= a);
    print_i32(total(v, 4)); print_i32(total2(v));
    int m[2][3] = {{1,2,3},{4,5,6}};
    print_i32(rows(m));
    print_i32(len("hello"));
    struct P p = {.x = 1, .y = 2};
    struct P q = {3, 4};
    print_i32(p.x + p.y + q.x + q.y);
    int *gq = &g1; *gq += 4; print_i32(g1); print_i32(*gp);
    float *fp = &gf; *fp += 1; print_f32(gf);
    for (int *it = v; it < v + 4; it++) print_i32(*it);
    char s[] = "abc"; char *c = s; while (*c) { *c = *c - 32; c++; } print_i32(s[0] + s[1] + s[2]);
    if (a && !0) print_i32(1);
    int idx = 2; print_i32(v[idx] + v[idx]);
    print_i32((a + 1)[1]);
    print_i32(*(b - 1));
    unsigned int u = 3000000000u; print_i32(u > 2000000000u); print_i32((int)(u / 2));
    print_i32(sizeof(v) / sizeof(v[0]));
    void *vp = v; int *back = (int *)vp; print_i32(back[3]);
    print_i32(v == &v[0]);
}
