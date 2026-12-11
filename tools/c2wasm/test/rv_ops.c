/* Review R4, R26, R27, R29, R30, R44: assignments through elements,
 * dereferences and fields can be chained; a condition is compared with
 * zero in its own type; constants fold with the right signedness; && and
 * || give an int; pointer += and -= are scaled. */
// EXPECTED:
// 21
// 9
// 8
// 10
// 9
// 18
// 44
// 10
// 2.5
// 1
// 1
// 0
// 0
// 0
// 1
// 1
// 10
// 2
// 5
// 6
// 1
// 0
// 1
// 2
// 4294967296
// 4294967295
// -1
// 44
// -56
// 4.29497e+09
// 1
// -3
// -1
// 3
// 1
// 1
// 1
// 2
// 4
// 2
// 1
// 24
// 55
// 1
// 22
// 18
// 13
// 10
#include <conez_api.h>
struct S { int a; int b; };
int ga[4];
struct S gs;
int *gp;
int zero(void) { return 0; }

void setup(void) {
    int a[3];
    int x, y;
    a[0] = a[1] = a[2] = 7;
    print_i32(a[0] + a[1] + a[2]);  /* 21 */
    x = a[1] = 9;
    print_i32(x);                   /* 9 */
    int *p = &a[0];
    *p = y = 4;
    print_i32(a[0] + y);            /* 8 */
    y = *p = 5;
    print_i32(a[0] + y);            /* 10 */
    gs.a = gs.b = 3;
    print_i32(gs.a * gs.b);         /* 9 */
    ga[0] = ga[1] = gs.a = 6;
    print_i32(ga[0] + ga[1] + gs.a);    /* 18 */
    char cc[2];
    int wide = cc[0] = 300;         /* the value is what was stored */
    print_i32(wide);                /* 44 */
    x = (a[2] += 3);
    print_i32(x);                   /* 10 */
    float fv; double dv;
    dv = fv = 1.25f;
    print_f64(dv + fv);             /* 2.5 */

    long long high = 0x100000000LL;
    double half = 0.5;
    float tiny = 0.25f;
    if (high) print_i32(1); else print_i32(0);  /* 1 */
    if (half) print_i32(1); else print_i32(0);  /* 1 */
    print_i32(!high);
    print_i32(!half);
    print_i32(!tiny);               /* 0 0 0 */
    print_i32(high && 1);
    print_i32(half || 0);
    print_i32(tiny ? 10 : 20);      /* 1 1 10 */
    int n = 0;
    while (half) { half = half - 0.25; n++; }
    print_i32(n);                   /* 2 */
    for (high = 0x300000000LL; high; high -= 0x100000000LL) n++;
    print_i32(n);                   /* 5 */
    do { n++; tiny = tiny - 0.25f; } while (tiny);
    print_i32(n);                   /* 6 */

    print_i32(0xFFFFFFFFu / 2 == 0x7FFFFFFF);   /* 1 */
    print_i32(-1 < 1u);             /* 0 */
    print_i32((0x80000000u >> 31) == 1);        /* 1 */
    print_i32((int)(0xFFFFFFF0u % 7));
    print_i64(0xFFFFFFFFu + 1LL);   /* 4294967296 */
    print_i64((long long)0xFFFFFFFFu);          /* 4294967295 */
    print_i64((long long)-1);       /* -1 */
    print_i32((unsigned char)300);  /* 44 */
    print_i32((char)200);           /* -56 */
    print_f64((double)0xFFFFFFFFu); /* 4294967295 */
    print_i32(18446744073709551615ULL / 3 == 6148914691236517205ULL);   /* 1 */
    print_i32(-7 / 2);
    print_i32(-7 % 2);
    print_i32(7u / 2);              /* -3 -1 3 */
    print_i32(-2147483647 - 1 < 0); /* 1 */
    print_i32(2147483647u + 1u > 0);    /* 1 */

    int *q = a;
    int *r = 0;
    print_i32((q && r) + 1);        /* 1 */
    print_i32((q || r) + 1);        /* 2 */
    print_i32((q && q) * 4);        /* 4 */

    q = a;
    q += 2;
    print_i32((int)(q - a));        /* 2 */
    q -= 1;
    print_i32((int)(q - a));        /* 1 */
    double dd[4];
    double *dq = dd;
    dq += 3;
    print_i32((int)((char *)dq - (char *)dd));  /* 24 */
    gp = ga;
    gp += 3;
    *gp = 55;
    print_i32(ga[3]);               /* 55 */
    gp -= 2;
    print_i32((int)(gp - ga));      /* 1 */

    int k = zero();
    int t = k ? 10 + 1 : 20 + 2;
    print_i32(t);                   /* 22 */
    int acc = 0;
    for (int i = 0; i < 3; i = i + 1 + 0 * 2) acc += 2 * 3;
    print_i32(acc);                 /* 18 */
    print_i32(1 + (k ? 2 : 3) * 4); /* 13 */
    print_i32(2 * (k + 3) + 4);     /* 10 */
}
