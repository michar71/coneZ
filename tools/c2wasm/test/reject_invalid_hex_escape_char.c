/* reject: malformed hex escape in character literal */

void setup(void) {
    int c = '\x';
    (void)c;
}

void loop(void) {
}
// ERROR: 4: \x needs at least one hex digit
