/* Review R5, R6, R22: the address of a local or a parameter, before and
 * after other uses, in loops and in recursive functions; &p[i] through a
 * pointer variable. */
// EXPECTED:
// 7
// 3
// 21
// 3
// 2
// 20
// 10
// 18
// 10
// 42
// 2.5
// 6
// 3
// 1099511627776
// 98
// 30
#include <conez_api.h>
void bump(int *p) { *p = *p + 1; }
void set3(int *p) { p[0] = 1; p[1] = 2; p[2] = 3; }
void swap(int *a, int *b) { int t = *a; *a = *b; *b = t; }
int sum_to(int n) {             /* every activation has its own acc */
    int acc = n;
    if (n > 0) {
        int below = sum_to(n - 1);
        int *p = &acc;
        *p += below;
    }
    return acc;
}
int depth_array(int n) {        /* ...and its own array */
    int a[4];
    a[0] = n; a[1] = n * 2; a[2] = 0; a[3] = 0;
    if (n > 0) a[2] = depth_array(n - 1);
    return a[0] + a[1] + a[2];
}
int is_even(int n);
int is_odd(int n) { int r = 0; int *p = &r; if (n == 0) return 0; *p = is_even(n - 1); return r; }
int is_even(int n) { int r = 1; int *p = &r; if (n == 0) return 1; *p = is_odd(n - 1); return r; }
int param_addr(int v) { bump(&v); bump(&v); return v; }
double halve(double d) { double *p = &d; *p = *p / 2; return d; }
int early(int n) {
    int v = n;
    int *p = &v;
    if (n < 0) return -1;       /* every return gives the frame back */
    if (n == 0) return *p;
    return early(n - 1) + *p;
}

void setup(void) {
    int x = 5;
    x = x + 1;                  /* used before its address is taken */
    bump(&x);
    print_i32(x);               /* 7 */
    int i;
    for (i = 0; i < 3; i++) { if (i == 1) bump(&i); }
    print_i32(i);               /* 3 */
    int a = 1, b = 2;
    swap(&a, &b);
    print_i32(a * 10 + b);      /* 21 */
    int arr[5];
    set3(arr);
    int *p = arr;
    int *q = &p[2];             /* element address through a pointer variable */
    print_i32(*q);              /* 3 */
    print_i32((int)(q - p));    /* 2 */
    *(&p[1]) = 20;
    print_i32(arr[1]);          /* 20 */
    print_i32(sum_to(4));       /* 10 */
    print_i32(depth_array(3));  /* 18 */
    print_i32(is_even(6) * 10 + is_odd(6));   /* 10 */
    print_i32(param_addr(40));  /* 42 */
    print_f64(halve(5.0));      /* 2.5 */
    print_i32(early(3));        /* 6 */
    double d = 1.5;
    double *dp = &d;
    *dp *= 2;
    print_f64(d);               /* 3 */
    long long big = 1;
    long long *bp = &big;
    *bp <<= 40;
    print_i64(big);             /* 1099511627776 */
    char c = 'a';
    char *cp = &c;
    (*cp)++;
    print_i32(c);               /* 98 */
    int *px = &(x);
    *px = 30;
    print_i32(x);               /* 30 */
}
