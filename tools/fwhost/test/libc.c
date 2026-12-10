// The helpers conez_api.h compiles INTO a module: math, memory, string,
// parsing and colour/range utilities. None of them may turn into an import the
// host does not provide -- that is how fminf()/fmaxf() were broken (clang
// compiled __builtin_fminf to a call to the C library) -- so this module calls
// every one of them with values the compiler cannot fold away, and must load
// and print libc.expected on fwhost-dram, fwhost-psram and conez-wasm-run.
#include "conez_api.h"

static char a[64], b[64];
static volatile int vn = 20;
static volatile float vf = 2.25f, vzero = 0.0f;
static volatile double vd = -7.5, vdzero = 0.0;

void setup(void) {
    int n = vn;
    float f = vf, fnan = vzero / vzero;
    double d = vd, dnan = vdzero / vdzero;

    /* ---- math: single WASM instructions ---- */
    printf("%.3f %.3f %.3f %.3f %.3f\n", (double)sqrtf(f), (double)fabsf(-f),
           (double)floorf(f), (double)ceilf(f), (double)truncf(-f));
    printf("%.3f %.3f %.3f %.3f %.3f\n", sqrt(-d), fabs(d), floor(d), ceil(d), trunc(d));
    printf("fminf %.2f %.2f fmaxf %.2f %.2f\n", (double)fminf(f, 1.0f), (double)fminf(-3.0f, f),
           (double)fmaxf(f, 1.0f), (double)fmaxf(-3.0f, f));
    printf("fmin %.2f %.2f fmax %.2f %.2f\n", fmin(d, 1.0), fmin(-9.0, d), fmax(d, 1.0), fmax(-9.0, d));
    /* NaN in, NaN out (unlike C's fmin, which returns the other argument) */
    float r1 = fminf(fnan, 1.0f), r2 = fmaxf(1.0f, fnan);
    double r3 = fmin(dnan, 1.0), r4 = fmax(1.0, dnan);
    printf("nan %d %d %d %d\n", r1 != r1, r2 != r2, r3 != r3, r4 != r4);
    /* -0 is less than +0 */
    printf("zero %d %d\n", 1.0f / fminf(vzero, -vzero) < 0, 1.0f / fmaxf(-vzero, vzero) > 0);

    /* ---- memory ---- */
    for (int i = 0; i < n; i++) a[i] = 'a' + i;
    for (int i = 0; i < n; i++) b[i] = 0;
    memcpy(b, a, n); b[n] = 0; puts(b);
    memmove(b + 2, b, n - 2); puts(b);
    memset(b, 'z', n / 2); puts(b);
    printf("memcmp %d %d\n", memcmp(a, b, n) != 0, memcmp(a, a, n));

    /* ---- strings ---- */
    printf("%d %d %d %d\n", (int)strlen(b), strcmp("abc", "abd") < 0, strncmp("abcx", "abcy", 3),
           (int)(strchr("hello", 'l') - "hello"));

    /* ---- parsing ---- */
    char *end;
    long v = strtol("  -0x1fz", &end, 0);
    printf("%d %d %c\n", atoi(" 123abc"), (int)v, *end);
    printf("%.2f %.2f\n", (double)atof("2.5"), (double)strtof("-1.25e1q", &end));
    printf("%c\n", *end);

    /* ---- colour and range helpers ---- */
    int rgb = 0x123456;
    printf("%d %d %d %d %d %d\n", rgb_r(rgb), rgb_g(rgb), rgb_b(rgb), hsv_h(rgb), hsv_s(rgb), hsv_v(rgb));
    printf("%d %d %d %d %d\n", clamp(n, 0, 10), clamp(-n, -5, 5), clamp255(n * 20), clamp255(-n), abs_i(-n));
    printf("%d %d %d\n", map_range(n, 0, 40, 0, 1000), abs(-n), sin256(0));
    printf("%d\n", file_exists("/no-such-file"));
    puts("done");
}
