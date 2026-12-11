/* Test: address-of global scalar variables */
// EXPECTED:
// 43
// 43
#include <conez_api.h>

int g;
int gp;

void setup(void) {
    int *p = &g;
    *p = 42;

    int **pp = &p;
    **pp = **pp + 1;

    int *pgp = &gp;
    *pgp = g;
    print_i32(g);
    print_i32(gp);
}

void loop(void) {
}
