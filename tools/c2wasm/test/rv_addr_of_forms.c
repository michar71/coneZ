/* Review R5, R22: address-of in its various forms; structs and arrays in
 * recursive functions; recursion 40 deep with a frame. */
// EXPECTED:
// 1
// 3
// 12
// 9
// 24
// 7
// 6
// 3
// 77
// 4
// 36
// 41
// 1
// 3
// 6
// 6
// 3
// 209
// 2
#include <conez_api.h>
struct P { int x; int y; };
int g = 5;
int garr[3] = {1, 2, 3};
#define ADDR_OF_G (&g)
void inc(int *p) { (*p)++; }
void setp(struct P *p, int v) { p->x = v; p->y = v * 2; }
int sum3(int *a) { return a[0] + a[1] + a[2]; }
int deep(int n) {
    struct P p;
    int a[3];
    setp(&p, n);
    a[0] = n; a[1] = p.x; a[2] = p.y;
    if (n <= 0) return sum3(a);
    return deep(n - 1) + sum3(a) + p.y;
}
int count_down(int n) {     /* recursion deeper than a few levels, with a frame */
    int v = n;
    inc(&v);
    if (n == 0) return v;
    return count_down(n - 1) + (v - n);
}
void setup(void) {
    for (int i = 0; i < 3; i++) { inc(&i); print_i32(i); }
    struct P s;
    setp(&s, 4);
    print_i32(s.x + s.y);
    struct P *sp = &s;
    sp->x = 9;
    print_i32(s.x);
    int arr[3] = {7, 8, 9};
    print_i32(sum3(&arr[0]));
    int *p0 = &*arr;
    print_i32(*p0);
    inc(ADDR_OF_G);
    print_i32(g);
    inc(&garr[1]);
    print_i32(garr[1]);
    int v = 1;
    int *pv = &v, **ppv = &pv;
    **ppv = 77;
    print_i32(v);
    print_i32(sizeof(&v));
    print_i32(deep(3));
    print_i32(count_down(40));
    for (int k = 0; k < 2; k++) { int z[4] = {k}; z[3] += k + 1; print_i32(z[0] + z[1] + z[2] + z[3]); }
    int w = 3; { int w2 = w; int *q = &w2; *q += w; w = *q; } print_i32(w);
    long long ll = 5; long long *pl = &ll; inc((int *)pl); print_i64(ll);
    float f = 1.5f; float *pf = &f; *pf = *pf * 2; print_f32(f);
    char buf[8]; char *b = buf; *b++ = 'h'; *b++ = 'i'; *b = 0; print_i32(buf[0] + buf[1] + buf[2]);
    char *end = &buf[2]; print_i32((int)(end - buf));
}
