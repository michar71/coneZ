/* reject: malformed hex escape in #if character literal */

#if '\x'
int x = 1;
#endif

void setup(void) {
}

void loop(void) {
}
// ERROR: 3: \x needs at least one hex digit
