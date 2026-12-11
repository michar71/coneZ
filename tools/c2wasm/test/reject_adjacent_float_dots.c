/* reject: malformed adjacent-dot float literal */

void setup(void) {
    double x = 1..2;
    (void)x;
}

void loop(void) {
}
// ERROR: 4: invalid float literal
