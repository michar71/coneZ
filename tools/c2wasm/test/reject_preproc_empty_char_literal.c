/* reject: empty character literal in #if */

#if ''
int x = 1;
#endif

void setup(void) {
}

void loop(void) {
}
// ERROR: 3: empty character literal
