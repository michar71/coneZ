// The C-facing format imports: host_printf, host_snprintf, host_sscanf.
//
// BASIC cannot reach snprintf or sscanf, so the bas2wasm runtime tests do not
// cover them. This module is built with clang against tools/wasm/conez_api.h
// (the way hand-written C modules are) and run on the firmware's own code by
// `make test` here; the output must match format.expected exactly, on
// fwhost-dram, fwhost-psram and the simulator's conez-wasm-run.
//
// Left out on purpose because the answer depends on the host: integers that
// overflow an int (the C library's sscanf saturates at a 32-bit long on the
// device and a 64-bit one here) and NaN (its sign is the compiler's choice).
#include "conez_api.h"

static char buf[600];
static char big[400];
static char w1[64], w2[64];

static void show(const char *tag, int r) { printf("%s -> r=%d [%s]\n", tag, r, buf); }

void setup(void) {
    int r;
    /* ---- calls clang rewrites as puts()/putchar() imports without
            -fno-builtin; with it they stay printf() and the header's inline
            puts()/putchar() ---- */
    printf("constant line\n");
    printf("\n");
    printf("x");
    printf("\n");
    puts("puts line");
    putchar('p'); putchar('\n');

    /* ---- printf ---- */
    printf("d:%d i:%i u:%u x:%x X:%X o:%o c:%c s:%s pct:%%\n", -42, 77, 3000000000u, 255, 255, 8, 'A', "str");
    printf("[%5d] [%-5d] [%05d] [%+d] [% d] [%#x] [%#o]\n", 42, 42, 42, 42, 42, 255, 8);
    printf("[%10s] [%-10s] [%.3s] [%10.2s]\n", "abc", "abc", "abcdef", "abcdef");
    printf("ll:%lld llu:%llu llx:%llx ld:%ld\n", -1234567890123LL, 18446744073709551615ULL, 0xdeadbeefcafeLL, 123456L);
    printf("f:%f .2f:%.2f e:%e g:%g G:%G 10.3f:[%10.3f] -10.1f:[%-10.1f]\n", 3.14159, 2.71828, 12345.678, 0.0001234, 1e20, 3.14159, 2.5);
    printf("mix %d %f %d %lld %d %s %f\n", 1, 2.5, 3, 4LL, 5, "six", 7.25);
    printf("star [%*d] [%-*d] [%.*f]\n", 6, 42, 6, 42, 2, 3.14159);
    printf("odd [%q] [%5] end\n", 1, 2);
    printf("hh:%hhd h:%hd hhu:%hhu\n", 300, 70000, 300);
    printf("neg0:%f inf:%f\n", -0.0, 1.0/0.0);
    printf("null:%s\n", (char *)0);
    printf("bad:%s\n", (char *)0x7fffff00);
    printf("p-free line with trailing pct %");
    printf("\n");
    for (int i = 0; i < 399; i++) big[i] = 'a' + (i % 26);
    big[399] = 0;
    r = printf("%s\n", big);
    printf("\nlong printf r=%d\n", r);
    r = printf("%.300s|%d\n", big, 7);
    printf("\nlong printf2 r=%d\n", r);

    /* ---- snprintf ---- */
    r = snprintf(buf, sizeof(buf), "%d-%s-%.1f", 5, "x", 1.25);            show("sn basic", r);
    r = snprintf(buf, 8, "%s", "0123456789");                              show("sn trunc8", r);
    buf[0] = 'Z'; buf[1] = 0;
    r = snprintf(buf, 1, "%s", "abc");                                      show("sn size1", r);
    buf[0] = 'Z'; buf[1] = 0;
    r = snprintf(buf, 0, "%s", "abc");                                      show("sn size0", r);
    r = snprintf(buf, sizeof(buf), "%s", big);
    printf("sn big r=%d len=%d\n", r, (int)strlen(buf));
    /* 798 characters: the length comes back in full, 511 are stored */
    r = snprintf(buf, sizeof(buf), "%s%s", big, big);
    printf("sn bigbig r=%d len=%d\n", r, (int)strlen(buf));
    r = sprintf(buf, "%05d|%x|%c", 42, 48879, 'q');                         show("sprintf", r);
    r = snprintf(buf, sizeof(buf), "%100d|", 1);
    printf("sn wide r=%d len=%d\n", r, (int)strlen(buf));
    r = snprintf(buf, sizeof(buf), "%.50f", 1.0/3.0);
    printf("sn prec r=%d len=%d [%s]\n", r, (int)strlen(buf), buf);
    r = snprintf(buf, sizeof(buf), "%500d|", 1);
    printf("sn wide500 r=%d len=%d\n", r, (int)strlen(buf));
    r = snprintf(buf, sizeof(buf), "");                                     show("sn empty", r);

    /* ---- sscanf ---- */
    int a = -1, b = -1, c = -1, n = -1; unsigned u = 0; float f = -1; double d = -1;
    long long ll = -1; signed char hh = -1; short h = -1; char ch = '?', ch2 = '?';
    r = sscanf("42 3.5 hello", "%d %f %s", &a, &f, w1);
    printf("sc1 r=%d a=%d f=%.3f w=%s\n", r, a, (double)f, w1);
    r = sscanf("ff 0x1A 017 99", "%x %i %i %u", &a, &b, &c, &u);
    printf("sc2 r=%d %d %d %d %u\n", r, a, b, c, u);
    r = sscanf("777 -5", "%o %d", &a, &b);
    printf("sc3 r=%d %d %d\n", r, a, b);
    r = sscanf("xy", "%c%c", &ch, &ch2);
    printf("sc4 r=%d %c %c\n", r, ch, ch2);
    r = sscanf("12345678", "%3d%2d%n", &a, &b, &n);
    printf("sc5 r=%d %d %d n=%d\n", r, a, b, n);
    r = sscanf("skip 9 keep 8", "skip %*d keep %d", &a);
    printf("sc6 r=%d %d\n", r, a);
    r = sscanf("300 70000 9999999999", "%hhd %hd %lld", &hh, &h, &ll);
    printf("sc7 r=%d %d %d %lld\n", r, (int)hh, (int)h, ll);
    r = sscanf("2.5e3 1e-2", "%lf %e", &d, &f);
    printf("sc8 r=%d %.3f %.4f\n", r, d, (double)f);
    r = sscanf("abcdefghij rest", "%4s %s", w1, w2);
    printf("sc9 r=%d [%s] [%s]\n", r, w1, w2);
    a = b = -1;
    r = sscanf("12 abc", "%d %d", &a, &b);
    printf("sc10 r=%d %d %d\n", r, a, b);
    a = -1;
    r = sscanf("", "%d", &a);
    printf("sc11 r=%d %d\n", r, a);
    r = sscanf("   ", "%d", &a);
    printf("sc12 r=%d %d\n", r, a);
    r = sscanf("50%", "%d%%", &a);
    printf("sc13 r=%d %d\n", r, a);
    r = sscanf("a=1,b=2", "a=%d,b=%d", &a, &b);
    printf("sc14 r=%d %d %d\n", r, a, b);
    r = sscanf("a=1;b=2", "a=%d,b=%d", &a, &b);
    printf("sc15 r=%d %d %d\n", r, a, b);
    r = sscanf("-0x10 +7", "%i %d", &a, &b);
    printf("sc16 r=%d %d %d\n", r, a, b);
    r = sscanf("3.25abc", "%g%s", &f, w1);
    printf("sc17 r=%d %.2f [%s]\n", r, (double)f, w1);
    r = sscanf("  lead", " %s", w1);
    printf("sc18 r=%d [%s]\n", r, w1);
    r = sscanf("4294967295 -1", "%u %u", &u, (unsigned *)&a);
    printf("sc19 r=%d %u %u\n", r, u, (unsigned)a);
    r = sscanf("abc", "%5c", w1);
    printf("sc21 r=%d %c%c%c\n", r, w1[0], w1[1], w1[2]);
    r = sscanf("x", "%q", &a);
    printf("sc22 r=%d\n", r);
    r = sscanf(big, "%s", buf);
    printf("sc23 r=%d len=%d\n", r, (int)strlen(buf));
    r = sscanf((char *)0x7fffff00, "%d", &a);
    printf("sc24 r=%d\n", r);
    r = sscanf("1", (char *)0x7fffff00, &a);
    printf("sc25 r=%d\n", r);
    r = sscanf("7", "%d", (int *)0x7fffff00);
    printf("sc26 r=%d\n", r);
    print("done\n");
}
