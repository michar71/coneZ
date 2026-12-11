/* reject: multi-character literal not supported */

void setup(void) {
    int c = 'ab';
    (void)c;
}

void loop(void) {
}
// ERROR: 4: multi-character character literal not supported
