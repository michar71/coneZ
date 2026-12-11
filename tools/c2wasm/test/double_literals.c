/* Test: unsuffixed float literals are double (f64), f-suffixed are float (f32) */
// EXPECTED:
// 3.14159265358979 3 6.28318530717958
// 3.1400001 3 3.1400001
// 5
#include <conez_api.h>

void setup(void) {
    /* Unsuffixed = double (f64) — should preserve full precision */
    double pi = 3.14159265358979;
    double x = 1.0 + 2.0;
    double y = pi * 2.0;

    /* f-suffixed = float (f32) */
    float a = 3.14f;
    float b = 1.0f + 2.0f;

    /* Mixed: unsuffixed literal with float var → promoted */
    float c = 3.14;

    /* Trailing dot = double */
    double d = 5.;

    printf("%.15g %.15g %.15g\n", pi, x, y);
    printf("%.9g %.9g %.9g\n", (double)a, (double)b, (double)c);
    print_f64(d);
}
