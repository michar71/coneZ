/* reject: malformed integer suffix */

void setup(void) {
    int x = 1uu;
    (void)x;
}

void loop(void) {
}
// ERROR: 4: invalid integer suffix
