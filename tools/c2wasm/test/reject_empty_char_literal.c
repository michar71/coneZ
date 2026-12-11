/* reject: empty character literal */

void setup(void) {
    int c = '';
    (void)c;
}

void loop(void) {
}
// ERROR: 4: empty character literal
