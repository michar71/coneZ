/* reject: invalid octal digit in #if expression */

#if 09
int x = 1;
#endif

void setup(void) {
}

void loop(void) {
}
// ERROR: 3: invalid octal literal
