/* Test: additional WASM-native math builtins */
// EXPECTED:
// 3
// 3
// 1
// 2
// 1
// 2
// 3
// 3
// -0.5
// -7.5
#include <conez_api.h>

void setup(void) {
    /* Single-arg builtins */
    float a = truncf(3.7f);
    double b = trunc(3.7);

    /* Two-arg builtins */
    float c = fminf(1.0f, 2.0f);
    float d = fmaxf(1.0f, 2.0f);
    double e = fmin(1.0, 2.0);
    double f = fmax(1.0, 2.0);

    /* With expressions */
    float g = fminf(a, truncf(5.5f));
    double h = fmax(b, trunc(-1.2));

    print_f32(a); print_f64(b);
    print_f32(c); print_f32(d); print_f64(e); print_f64(f);
    print_f32(g); print_f64(h);
    print_f32(fminf(-0.5f, 0.25f)); print_f64(fmax(-7.5, -8.0));
}
