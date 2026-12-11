/* reject: malformed float exponent */

void setup(void) {
    double x = 1e+;
    (void)x;
}

void loop(void) {
}
// ERROR: 4: invalid float exponent
