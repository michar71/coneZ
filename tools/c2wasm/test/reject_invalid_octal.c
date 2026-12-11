/* reject: invalid octal digit in integer literal */

void setup(void) {
    int x = 08;
    (void)x;
}

void loop(void) {
}
// ERROR: 4: invalid octal literal
