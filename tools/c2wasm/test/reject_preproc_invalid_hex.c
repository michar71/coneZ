/* reject: missing hex digits after 0x in #if */

#if 0x
int x = 1;
#endif

void setup(void) {
}

void loop(void) {
}
// ERROR: 3: invalid hex literal
