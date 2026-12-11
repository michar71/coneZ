/* Test: double (f64) type support — arithmetic, comparisons, globals, casts */
// EXPECTED:
// 13 7 30 3.333333333
// 15 3 31.40000105
// 1 0 1 1 1
// 3.75 10 10 10 -1
#include <conez_api.h>

double global_d = 3.14f;
static double offset = -1.0f;

static double add_doubles(double a, double b) {
    return a + b;
}

static double multiply(double x, int factor) {
    return x * (double)factor;
}

static int compare_doubles(double a, double b) {
    if (a < b) return -1;
    if (a > b) return 1;
    return 0;
}

void setup(void) {
    /* Arithmetic */
    double x = 10.0f;
    double y = 3.0f;
    double sum = x + y;
    double diff = x - y;
    double prod = x * y;
    double quot = x / y;

    /* Mixed int/double */
    int n = 5;
    double mixed = x + (double)n;

    /* Function calls */
    double r = add_doubles(1.0f, 2.0f);
    double m = multiply(global_d, 10);

    /* Comparisons */
    int cmp = compare_doubles(x, y);
    int eq = (x == y);
    int ne = (x != y);
    int le = (x <= 10.0f);
    int ge = (x >= 10.0f);

    /* Compound assignment */
    double acc = 1.0f;
    acc += 2.0f;
    acc -= 0.5f;
    acc *= 3.0f;
    acc /= 2.0f;

    /* Cast to/from double */
    int i = (int)x;
    float f = (float)x;
    double d = (double)i;

    printf("%g %g %g %.10g\n", sum, diff, prod, quot);
    printf("%g %g %.10g\n", mixed, r, m);
    printf("%d %d %d %d %d\n", cmp, eq, ne, le, ge);
    printf("%g %d %g %g %g\n", acc, i, (double)f, d, offset);
}
