/* Review R20, R21, R24, R25, R45, R46: ++/-- on char wrap, local arrays of
 * every element type, global initialisers are converted, sizeof gives the
 * operand's type and does not evaluate it, a shift has the type of its
 * left operand. */
// EXPECTED:
// 2
// 3
// 7
// 5
// 200
// -128
// 0
// 255
// 127
// 127
// -128
// 0
// 255
// -56
// 4
// 0.75
// 1099511627777
// 4
// 4
// 0
// 4
// 3
// 40
// 10
// 8
// 4
// 8
// 4
// 1
// 4
// 0
// 0
// 1099511627776
// 1099511627776
// 4
// 8
// 1
// -4
// 400
// 4294967296
// -4
#include <conez_api.h>
int gi = 2.9;
float gf = 3;
double gd = 7;
long long gl = 5.99;
unsigned char guc = 200;
int side;
int bump(void) { side++; return 1; }

void setup(void) {
    print_i32(gi);
    print_f32(gf);
    print_f64(gd);
    print_i64(gl);
    print_i32(guc);                 /* 2 3 7 5 200 */
    char c = 127;
    c++;
    print_i32(c);                   /* -128 */
    unsigned char uc = 255;
    uc++;
    print_i32(uc);                  /* 0 */
    uc--;
    print_i32(uc);                  /* 255 */
    char c2 = -128;
    --c2;
    print_i32(c2);                  /* 127 */
    char c3 = 127;
    print_i32(c3++);                /* 127 */
    print_i32(c3);                  /* -128 */
    unsigned char arr[2];
    arr[0] = 255; arr[1] = 0;
    arr[0]++;
    print_i32(arr[0]);              /* 0 */
    --arr[1];
    print_i32(arr[1]);              /* 255 */
    c = 100;
    c += 100;
    print_i32(c);                   /* -56 */
    float fa[3];
    fa[0] = 1.5f; fa[1] = 2.5f; fa[2] = fa[0] + fa[1];
    print_f32(fa[2]);               /* 4 */
    double da[2] = {0.25, 0.5};
    print_f64(da[0] + da[1]);       /* 0.75 */
    long long la[2];
    la[0] = 1LL << 40; la[1] = la[0] + 1;
    print_i64(la[1]);               /* 1099511627777 */
    int x = 3;
    print_i32(sizeof(&x));          /* 4 */
    print_i32(sizeof(bump()));      /* 4 */
    print_i32(side);                /* 0 */
    print_i32(sizeof(x++));         /* 4 */
    print_i32(x);                   /* 3 */
    int big[10];
    print_i32(sizeof(big));         /* 40 */
    print_i32(sizeof(big) / sizeof(big[0]));    /* 10 */
    print_i32(sizeof(big[0] + 1LL));            /* 8 */
    print_i32(sizeof(1.0f + 1));    /* 4 */
    print_i32(sizeof(1.0 + 1));     /* 8 */
    print_i32(sizeof("abc"));       /* 4 */
    print_i32(sizeof(c));           /* 1 */
    print_i32(sizeof(c + c));       /* 4 */
    print_i32(sizeof(int) - 5 < 0); /* 0: sizeof is unsigned */
    print_i32(-1 < sizeof(int));    /* 0 */
    long long one = 1;
    int sh = 40;
    print_i64(one << sh);           /* 1099511627776 */
    print_i64(1LL << sh);
    int small = 1;
    long long count = 3;
    print_i32(sizeof(small << count));  /* 4 */
    print_i32(small << count);      /* 8 */
    unsigned int u = 0x80000000u;
    print_i32((u >> 31) == 1);      /* 1 */
    int neg = -8;
    print_i32(neg >> 1);            /* -4 */
    unsigned char ucs = 200;
    print_i32(ucs << 1);            /* 400 */
    print_i64((long long)u << 1);   /* 4294967296 */
    long long lsh = -16;
    print_i64(lsh >> 2);            /* -4 */
}
