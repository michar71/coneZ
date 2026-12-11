/* reject: missing hex digits after 0x prefix */

void setup(void) {
    int x = 0x;
    (void)x;
}

void loop(void) {
}
// ERROR: 4: invalid hex literal
